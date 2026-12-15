// Leaf-cluster atlas, ported from the reference's LeafTextures.js (a WGSL rosette SDF evaluated per
// pixel with 2x2 supersampling). 1024^2 RGBA8, four 512^2 tiles:
//   tile 0 tree broad, 1 tree narrow, 2 shrub round, 3 shrub narrow
//   R coverage / alpha, G brightness structure (values the shader divides by 1.4), B per-leaf cell, A 1
#ifndef TW_GEN_LEAF_INC
#define TW_GEN_LEAF_INC

#include <cmath>
#include <cstdint>
#include <vector>

namespace twGen
{
namespace leafdetail
{
inline double fract(double x) { return x - std::floor(x); }
inline double sat(double x) { return x < 0.0 ? 0.0 : (x > 1.0 ? 1.0 : x); }
inline double mixd(double a, double b, double t) { return a + (b - a) * t; }
inline double sstep(double e0, double e1, double x)
{
    const double t = sat((x - e0) / (e1 - e0));
    return t * t * (3.0 - 2.0 * t);
}

// Dave Hoskins' sine-free hash, [0, 1) -- VegNodes.js vegHash12.
inline double hash12(double px, double py)
{
    double x = fract(px * 0.1031), y = fract(py * 0.1031), z = fract(px * 0.1031);
    const double d = x * (y + 33.33) + y * (z + 33.33) + z * (x + 33.33);
    x += d; y += d; z += d;
    return fract((x + y) * z);
}

struct Rosette { double d, bright, cell; };

// Leaf rosettes tiled G x G over a card; each cell holds one rosette with its own rotation and
// size, leaves have a short petiole gap at the centre. Same expressions as ROSETTE in
// LeafTextures.js, including the evaluation order.
inline Rosette rosette(double stx, double sty, double G, double nLeaves, double width, double rot)
{
    const double cuvx = stx * G, cuvy = sty * G;
    const double cellx = std::floor(cuvx), celly = std::floor(cuvy);
    const double h1 = hash12(cellx + rot * 17.3, celly + rot * 17.3);
    const double h2 = hash12(cellx * 1.7 + rot * 31.1 + 5.2, celly * 1.7 + rot * 31.1 + 5.2);
    const double h3 = hash12(cellx * 2.3 + rot * 7.7 + 1.9, celly * 2.3 + rot * 7.7 + 1.9);
    // whorls of different sizes, off the cell centres; some cells stay empty (sky holes)
    const double sc = mixd(0.62, 1.05, h2) * (h3 < 0.2 ? 0.001 : 1.0);
    const double offx = (h1 - 0.5) * 0.34, offy = (h3 - 0.5) * 0.34;
    const double px = (fract(cuvx) - 0.5 - offx) * 2.0 / sc;
    const double py = (fract(cuvy) - 0.5 - offy) * 2.0 / sc;
    const double r = std::sqrt(px * px + py * py);
    const double ang = std::atan2(py, px) + rot + h1 * 6.2832;
    const double sector = ang * (nLeaves / 6.2832);
    const double k = std::floor(sector + 0.5);
    // irregular leaf spacing and lengths so clusters do not read as flowers
    const double lr = hash12(k, h1 * 13.7);
    const double jit = (lr - 0.5) * 0.8;
    const double L = mixd(0.5, 1.0, fract(lr * 7.13));
    // each blade curves a little to one side (leaves, not a star)
    const double curve = (fract(lr * 3.31) - 0.5) * 0.9;
    const double rr = r / L;
    const double da = (sector - k - jit) * (6.2832 / nLeaves) - curve * (rr * rr) * 0.35;
    const double along = r * std::cos(da);
    const double across = std::fabs(r * std::sin(da));
    const double x = along / L;
    const double bx = sat((x - 0.18) / 0.82);   // blade after a short petiole
    // obovate (widest beyond the middle) with a short pointed tip
    const double shape = std::pow(std::max(std::sin(std::pow(bx, 0.62) * 3.14159), 0.0), 0.8)
                       * (sstep(1.0, 0.86, bx) * 0.25 + 0.75);
    const double hw = shape * width * L;
    const bool inBlade = x > 0.16 && x < 1.0;
    const double dBlade = inBlade ? (hw - across) : -1.0;
    const double dPet = (x < 0.2) ? (0.012 - across) : -1.0;

    Rosette o;
    o.d = std::max(dBlade, dPet);
    const double vein = sstep(0.03, 0.0, across) * sstep(0.05, 0.25, bx) * sstep(1.0, 0.7, bx);
    o.bright = ((h1 * 0.7 + lr * 0.3) * 0.22 + 0.88) * mixd(0.82, 1.08, bx) * (vein * 0.09 + 1.0);
    o.cell = h1 * 0.7 + lr * 0.3;
    return o;
}
}  // namespace leafdetail

// 1024^2, four 512^2 tiles laid out as the reference bake writes them: tile row = y / 512,
// tile column = x / 512 (the port's loader flips the image once, which matches the bake).
inline std::vector<unsigned char> generateLeafAtlas(int size = 1024, double* seconds = 0)
{
    using namespace leafdetail;
    const int T = size / 2;                 // tile edge
    const double pxTile = 1.0 / (double)T;  // one texel in tile uv
    std::vector<unsigned char> out((size_t)size * size * 4, 0);

    struct Tile { double grid, leaves, width; };
    const Tile tiles[4] = { { 4.0, 6.0, 0.34 }, { 4.0, 8.0, 0.20 }, { 3.0, 6.0, 0.45 }, { 3.0, 8.0, 0.22 } };

#if defined(_OPENMP)
#pragma omp parallel for schedule(dynamic, 8)
#endif
    for (int y = 0; y < size; ++y)
    {
        const int ty = y / T;                       // tile row
        const int ly = y - ty * T;
        for (int x = 0; x < size; ++x)
        {
            const int tx = x / T;                   // tile column
            const int lx = x - tx * T;
            const Tile& tl = tiles[tx + ty * 2];
            const double stx = (lx + 0.5) * pxTile;
            const double sty = (ly + 0.5) * pxTile;

            double cov = 0.0, bright = 0.0, cellR = 0.0;
            for (int s = 0; s < 4; ++s)
            {
                const double ox = ((s % 2) - 0.5) * pxTile * 0.5;
                const double oy = ((s / 2) - 0.5) * pxTile * 0.5;
                const double qx = stx + ox, qy = sty + oy;
                const Rosette A = rosette(qx, qy, tl.grid, tl.leaves, tl.width, 0.0);
                const Rosette B = rosette(qx + 0.5 / tl.grid, qy + 0.5 / tl.grid, tl.grid, tl.leaves, tl.width, 2.1);
                const bool inA = A.d > 0.0, inB = B.d > 0.0;
                if (inA || inB)
                {
                    cov += 0.25;
                    bright += (inA ? A.bright : B.bright) * 0.25;
                    cellR += (inA ? A.cell : B.cell) * 0.25;
                }
            }
            const double inv = 1.0 / std::max(cov, 1e-3);
            const size_t o = ((size_t)y * size + x) * 4;
            out[o + 0] = (unsigned char)std::lround(sat(cov) * 255.0);
            out[o + 1] = (unsigned char)std::lround(sat(bright * inv / 1.4) * 255.0);
            out[o + 2] = (unsigned char)std::lround(sat(cellR * inv) * 255.0);
            out[o + 3] = 255;
        }
    }
    (void)seconds;
    return out;
}
}  // namespace twGen

#endif
