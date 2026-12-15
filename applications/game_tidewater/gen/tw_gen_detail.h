// Tileable procedural detail heights, ported from the reference project's
// reference/src/world/terrain/DetailTextures.js (MIT). One 512^2 RGBA8 map, mipmapped and repeat
// wrapped, four height fields:
//   R  rock:  fractured plates (warped Voronoi cracks) with chipped facets and grain
//   G  soil:  leaf litter / clumps / small stones
//   B  sand:  grains, shell grit and scattered pebbles
//   A  fbm:   smooth multi-octave noise (macro variation when sampled at large scales)
// The reference generates it once on the CPU and samples it at several scales / rotations for its
// per-pixel terrain material; the port used to bake a 4 m sand tile instead, which left a visible
// 4 m repeat and no multi-scale structure. This is the same math, same seeds, same layout as the
// reference so the sand/rock/soil layers can be evaluated per pixel without any tile period.
#ifndef TW_GEN_DETAIL_INC
#define TW_GEN_DETAIL_INC

#include <cmath>
#include <cstdint>
#include <vector>
#include <algorithm>

namespace twGen
{
struct DetailResult
{
    int w = 0, h = 0;
    std::vector<unsigned char> rgba;   // RGBA8, row-major, row = v * h
};

namespace detailgen
{
inline double smooth(double a, double b, double x)
{
    const double t = std::min(1.0, std::max(0.0, (x - a) / (b - a)));
    return t * t * (3.0 - 2.0 * t);
}
inline double sat(double x) { return x < 0.0 ? 0.0 : (x > 1.0 ? 1.0 : x); }

// TerrainNoise.js hash2( i, j, s ) -> [0, 1). 32-bit wrapping arithmetic, identical to the JS
// Math.imul chain.
inline double hash2(int i, int j, int s)
{
    uint32_t h = (uint32_t)i * 374761393u + (uint32_t)j * 668265263u
               + (uint32_t)s * 1274126177u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (double)h / 4294967296.0;
}

// periodic gradient noise over a P x P lattice (precomputed gradients), roughly [-1, 1]
struct Noise
{
    int P;
    std::vector<float> gx, gy;
    Noise(int p, int seed) : P(p), gx((size_t)p * p), gy((size_t)p * p)
    {
        for (int j = 0; j < P; ++j)
            for (int i = 0; i < P; ++i)
            {
                const double a = hash2(i, j, seed) * 6.2831853;
                gx[(size_t)j * P + i] = (float)std::cos(a);
                gy[(size_t)j * P + i] = (float)std::sin(a);
            }
    }
    double operator()(double x, double y) const
    {
        const int xi = (int)std::floor(x), yi = (int)std::floor(y);
        const double xf = x - xi, yf = y - yi;
        int x0 = xi % P; if (x0 < 0) x0 += P;
        int y0 = yi % P; if (y0 < 0) y0 += P;
        const int x1 = (x0 + 1 == P) ? 0 : x0 + 1;
        const int y1 = (y0 + 1 == P) ? 0 : y0 + 1;
        const int k00 = y0 * P + x0, k10 = y0 * P + x1;
        const int k01 = y1 * P + x0, k11 = y1 * P + x1;
        const double a = gx[k00] * xf + gy[k00] * yf;
        const double b = gx[k10] * (xf - 1) + gy[k10] * yf;
        const double c = gx[k01] * xf + gy[k01] * (yf - 1);
        const double d = gx[k11] * (xf - 1) + gy[k11] * (yf - 1);
        const double u = xf * xf * xf * (xf * (xf * 6 - 15) + 10);
        const double v = yf * yf * yf * (yf * (yf * 6 - 15) + 10);
        return (a + (b - a) * u + (c - a + (a - b - c + d) * u) * v) * 1.414;
    }
};

struct Fbm
{
    std::vector<Noise> oct;
    Fbm(int P, int octaves, int seed)
    {
        for (int o = 0; o < octaves; ++o) oct.emplace_back(P << o, seed + o * 17);
    }
    double operator()(double x, double y) const
    {
        double s = 0.0, amp = 1.0, norm = 0.0, f = 1.0;
        for (size_t o = 0; o < oct.size(); ++o)
        {
            s += oct[o](x * f, y * f) * amp;
            norm += amp;
            amp *= 0.5;
            f *= 2.0;
        }
        return s / norm;
    }
};

// periodic Voronoi over P x P cells. Feature points are stored with a 2-cell apron so the search
// never wraps indices; the 5x5 search (R = 2) makes F2 exact, R = 1 is enough for F1.
struct Worley
{
    int P, Q;
    std::vector<float> px, py, pid;
    Worley(int p, int seed) : P(p), Q(p + 4), px((size_t)(p + 4) * (p + 4)),
                              py((size_t)(p + 4) * (p + 4)), pid((size_t)(p + 4) * (p + 4))
    {
        for (int j = 0; j < Q; ++j)
            for (int i = 0; i < Q; ++i)
            {
                int wi = (i - 2 + P) % P; if (wi < 0) wi += P;
                int wj = (j - 2 + P) % P; if (wj < 0) wj += P;
                const size_t k = (size_t)j * Q + i;
                px[k] = (float)(hash2(wi, wj, seed) + i - 2);
                py[k] = (float)(hash2(wi, wj, seed + 1) + j - 2);
                pid[k] = (float)hash2(wi, wj, seed + 2);
            }
    }

    struct Out { double f1, edge, id, dx, dy; };

    // x, y in [0, P)
    Out operator()(double x, double y, int R = 2) const
    {
        const int xi = (int)std::floor(x), yi = (int)std::floor(y);
        double f1 = 99.0, id = 0.0;
        int kn = 0;
        for (int j = -1; j <= 1; ++j)
        {
            const int row = (yi + j + 2) * Q + 2 + xi;
            for (int i = -1; i <= 1; ++i)
            {
                const int k = row + i;
                const double dx = px[k] - x, dy = py[k] - y;
                const double d = dx * dx + dy * dy;
                if (d < f1) { f1 = d; id = pid[k]; kn = k; }
            }
        }
        double edge = 99.0;
        if (R > 1)
        {
            const double ax = px[kn], ay = py[kn];
            for (int j = -2; j <= 2; ++j)
            {
                const int row = (yi + j + 2) * Q + 2 + xi;
                for (int i = -2; i <= 2; ++i)
                {
                    const int k = row + i;
                    if (k == kn) continue;
                    const double bx = px[k], by = py[k];
                    const double ex = bx - ax, ey = by - ay;
                    const double el = std::sqrt(ex * ex + ey * ey);
                    const double e = ((ax + bx) * 0.5 - x) * ex / el
                                   + ((ay + by) * 0.5 - y) * ey / el;
                    if (e < edge) edge = e;
                }
            }
        }
        Out o;
        o.f1 = std::sqrt(f1); o.edge = edge; o.id = id;
        o.dx = x - px[kn]; o.dy = y - py[kn];
        return o;
    }
};
}  // namespace detailgen

inline DetailResult generateDetail(int S = 512)
{
    using namespace detailgen;
    DetailResult out;
    out.w = S; out.h = S;
    out.rgba.assign((size_t)S * S * 4, 0);

    const Fbm warpA(4, 2, 11), warpB(4, 2, 23);
    const Worley rockCells(7, 101), rockChips(23, 211);
    const Fbm rockGrain(16, 3, 307);
    const Worley leafCells(26, 401), stoneCells(12, 601);
    const Fbm soilFbm(10, 3, 503);
    const Noise grainA(180, 701), grainB(90, 709);
    const Worley pebbles(18, 801);
    const Fbm macro(4, 5, 907);

    for (int j = 0; j < S; ++j)
    {
        const double v = (double)j / S;
        for (int i = 0; i < S; ++i)
        {
            const double u = (double)i / S;
            const size_t o = ((size_t)j * S + i) * 4;

            // ---- rock: plates split by warped cracks, each plate offset, chipped edges, grain
            double wu = u + warpA(u * 4, v * 4) * 0.035;
            double wv = v + warpB(u * 4, v * 4) * 0.035;
            wu -= std::floor(wu);
            wv -= std::floor(wv);
            Worley::Out w = rockCells(wu * 7, wv * 7);
            const double ta = w.id * 40.0;
            const double bevel = smooth(0.0, 0.2, w.edge);
            const double facet = ((w.dx * std::cos(ta) + w.dy * std::sin(ta)) * 0.5
                                  + (w.id - 0.5) * 0.22) * bevel;
            const double joint = smooth(0.0, 0.1 + 0.08 * w.id, w.edge);
            Worley::Out chips = rockChips(wu * 23, wv * 23);
            const double tb = chips.id * 40.0;
            const double chipB = smooth(0.0, 0.14, chips.edge);
            const double chip = ((chips.dx * std::cos(tb) + chips.dy * std::sin(tb)) * 0.22
                                 + (chips.id - 0.5) * 0.1) * chipB;
            const double rg = rockGrain(u * 16, v * 16);
            double r = (0.45 + facet + chip * 0.6 + 0.16 * rg)
                     * (0.66 + 0.34 * joint) * (0.94 + 0.06 * chipB);

            // ---- soil / litter: flat leaf blobs, clumps and a few stones
            w = leafCells(u * 26, v * 26, 1);
            const double leaf = w.id < 0.6
                ? (1.0 - smooth(0.1 + 0.15 * w.id, 0.45, w.f1)) * (0.4 + 0.6 * w.id) : 0.0;
            const double clump = soilFbm(u * 10, v * 10);
            const Worley::Out st = stoneCells(u * 12, v * 12, 1);
            const double stone = st.id < 0.15 ? (1.0 - smooth(0.06, 0.28, st.f1)) : 0.0;
            double g = 0.34 + 0.3 * clump + 0.26 * leaf + 0.45 * stone;

            // ---- sand: fine grains, grit and sparse pebbles
            const double grain = grainA(u * 180, v * 180) * 0.55 + grainB(u * 90, v * 90) * 0.45;
            const Worley::Out pw = pebbles(u * 18, v * 18, 1);
            double pebble = 0.0;
            if (pw.id < 0.2)
            {
                const double rr = pw.f1 / (0.14 + 0.12 * pw.id * 5.0);
                pebble = std::max(0.0, 1.0 - rr * rr);
            }
            double b = 0.45 + 0.2 * grain + 0.5 * std::sqrt(pebble);

            // ---- generic fbm
            double a = 0.5 + 0.55 * macro(u * 4, v * 4);

            r = sat(r); g = sat(g); b = sat(b); a = sat(a);
            out.rgba[o + 0] = (unsigned char)std::lround(r * 255.0);
            out.rgba[o + 1] = (unsigned char)std::lround(g * 255.0);
            out.rgba[o + 2] = (unsigned char)std::lround(b * 255.0);
            out.rgba[o + 3] = (unsigned char)std::lround(a * 255.0);
        }
    }
    return out;
}
}  // namespace twGen

#endif
