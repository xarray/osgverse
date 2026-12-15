// Procedural texture generators ported from the reference project's compute kernels.
//
// The port used to load these from the 226 MB asset drop. The reference builds them on the GPU with
// a WGSL compute shader (ocean/FoamTexture.js, sky/Clouds.js); the math is pure and tileable, so it
// is re-expressed here on the CPU. Output layout is byte-identical to the .raw files the loaders
// read, which keeps every material and shader untouched.
#ifndef TW_GEN_TEX_INC
#define TW_GEN_TEX_INC

#include <cmath>
#include <cstdint>
#include <vector>

namespace twGen
{
struct TexResult
{
    int w = 0, h = 0;
    std::vector<unsigned char> rgba;   // RGBA8, row-major, v = 0 first (the loader's file order)
};

namespace texdetail
{
inline double fract(double x) { return x - std::floor(x); }
inline double sat(double x) { return x < 0.0 ? 0.0 : (x > 1.0 ? 1.0 : x); }

// WGSL smoothstep(edge0, edge1, x); edge0 > edge1 inverts it, which several of these kernels rely on.
inline double sstep(double e0, double e1, double x)
{
    const double t = sat((x - e0) / (e1 - e0));
    return t * t * (3.0 - 2.0 * t);
}

// WGSL hash2( p ) -> vec2f: fract( sin( vec2f( dot( p, (127.1, 311.7) ), dot( p, (269.5, 183.3) ) ) ) * 43758.5453 )
inline void hash2(double x, double y, double& o0, double& o1)
{
    o0 = fract(std::sin(x * 127.1 + y * 311.7) * 43758.5453);
    o1 = fract(std::sin(x * 269.5 + y * 183.3) * 43758.5453);
}

// GLSL/WGSL-style mod: x - y * floor( x / y )
inline double fmod1(double x, double y) { return x - y * std::floor(x / y); }

// Periodic worley F1 (FoamTexture.js: periodic worley with jittered cell sizes).
inline double worley(double u, double v, double cells)
{
    const double px = u * cells, py = v * cells;
    const double ipx = std::floor(px), ipy = std::floor(py);
    const double fpx = px - ipx, fpy = py - ipy;
    double f1 = 8.0;
    for (int j = -1; j <= 1; ++j)
        for (int i = -1; i <= 1; ++i)
        {
            const double cx = fmod1(ipx + i, cells), cy = fmod1(ipy + j, cells);
            double h0, h1; hash2(cx, cy, h0, h1);
            const double dx = i + h0 - fpx, dy = j + h1 - fpy;
            const double d = std::sqrt(dx * dx + dy * dy);
            if (d < f1) f1 = d;
        }
    return f1;
}

// Periodic value noise (FoamTexture.js: vnoise).
inline double vnoise(double u, double v, double cells)
{
    const double px = u * cells, py = v * cells;
    const double ix = std::floor(px), iy = std::floor(py);
    const double fx = px - ix, fy = py - iy;
    const double ux = fx * fx * (3.0 - 2.0 * fx), uy = fy * fy * (3.0 - 2.0 * fy);
    double a0, a1, b0, b1, c0, c1, d0, d1, e0e, e1e;
    hash2(fmod1(ix, cells), fmod1(iy, cells), a0, a1);
    hash2(fmod1(ix + 1.0, cells), fmod1(iy, cells), b0, b1);
    hash2(fmod1(ix, cells), fmod1(iy + 1.0, cells), c0, c1);
    hash2(fmod1(ix + 1.0, cells), fmod1(iy + 1.0, cells), d0, d1);
    (void)a1; (void)b1; (void)c1; (void)d1; (void)e0e; (void)e1e;
    const double ab = a0 + (b0 - a0) * ux, cd = c0 + (d0 - c0) * ux;
    return ab + (cd - ab) * uy;
}

// fbm( uv, base, oct ) with the constant octave weights the reference unrolls (0.5, 0.25, ...).
inline double fbm(double u, double v, double base, int oct)
{
    double s = 0.0, amp = 0.5, n = 0.0;
    for (int o = 0; o < oct; ++o)
    {
        s += vnoise(u, v, base * std::pow(2.0, (double)o)) * amp;
        n += amp;
        amp *= 0.5;
    }
    return s / n;
}
}  // namespace texdetail

// Tileable foam atlas: R foam density, G fine bubbles, B large-scale mottling, A streaks.
// Same composition as the reference's FoamTexture.js compute kernel, pixel for pixel.
inline TexResult generateFoamPattern(int size = 1024, double* seconds = 0)
{
    using namespace texdetail;
    TexResult out; out.w = size; out.h = size;
    out.rgba.assign((size_t)size * size * 4, 0);
#if defined(_OPENMP)
#pragma omp parallel for schedule(dynamic, 4)
#endif
    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            const double u = (x + 0.5) / (double)size, v = (y + 0.5) / (double)size;

            // domain warp (organic, flowing shapes)
            const double w1x = (fbm(u, v, 3.0, 4) - 0.5) * 0.14;
            const double w1y = (fbm(u + 0.43, v + 0.43, 3.0, 4) - 0.5) * 0.14;
            const double wu = u + w1x, wv = v + w1y;

            // density: ragged rafts
            const double dens = fbm(wu, wv, 4.0, 6);

            // holes of many sizes punched through the mat
            const double holeA = sstep(0.28, 0.12, worley(wu, wv, 7.0) + (fbm(u, v, 16.0, 3) - 0.5) * 0.25);
            const double holeB = sstep(0.30, 0.16, worley(wu + 0.17, wv + 0.17, 19.0) + (fbm(u, v, 32.0, 2) - 0.5) * 0.3);
            const double holeC = sstep(0.32, 0.18, worley(wu + 0.61, wv + 0.61, 47.0));
            const double holes = sat(holeA * 0.9 + holeB * 0.7 + holeC * 0.45);

            // fine bubbles: small bright dots
            const double bub = sstep(0.24, 0.08, worley(u + 0.33, v + 0.33, 140.0)) * 0.8
                             + sstep(0.20, 0.05, worley(u + 0.71, v + 0.71, 260.0)) * 0.5;

            // streaks drawn out by flow
            const double steak = fbm(u + w1x * 2.0, v + w1y * 2.0, 12.0, 4);

            const double foam = sat(dens * 1.35 - holes * 0.55 + bub * 0.08);
            const double mottle = fbm(u, v, 2.0, 3);

            const size_t o = ((size_t)y * size + x) * 4;
            out.rgba[o + 0] = (unsigned char)std::lround(sat(foam) * 255.0);
            out.rgba[o + 1] = (unsigned char)std::lround(sat(bub) * 255.0);
            out.rgba[o + 2] = (unsigned char)std::lround(sat(mottle) * 255.0);
            out.rgba[o + 3] = (unsigned char)std::lround(sat(steak) * 255.0);
        }
    }
    (void)seconds;
    return out;
}
}  // namespace twGen

#endif
