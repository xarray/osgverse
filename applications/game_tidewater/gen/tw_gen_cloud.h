// tw_gen_cloud.h
//
// Procedural cloud maps, ported to C++17 from the Tidewater reference compute kernels.
//
// ---------------------------------------------------------------------------- reference sources
// reference/src/sky/Clouds.js        -- NOISE_WGSL: clHash2/clHash3 (sin hash), clWorley3 (tileable
//                                       worley F1), clGnoise/clGrad3 (tileable gradient noise),
//                                       clBillows, clPerlinFbm, clVnoise2; plus the "Cloud Shape
//                                       Noise" and "Cloud Weather" compute kernels.
// reference/src/sky/SkyProClouds.js  -- WEATHER_WGSL (scHash33 integer hash, scPerlin, scFbm) and the
//                                       Cloud Weather kernel that bakes the map the cloud deck samples.
//                                       This file is NOT in the checkout (only Clouds.js is); it was
//                                       fetched from the upstream project the demo documents,
//                                       github.com/dgreenheck/tidewater src/sky/SkyProClouds.js,
//                                       MIT (c) DRG Software Solutions LLC. See the port report.
//
// ---------------------------------------------------------------------------- what each map is
// osgverse/applications/tidewater_demo/textures.inc reads three files at start-up:
//   clouds/cloudmap_2048.raw    2048^2 RGBA8   twLoadCloudMap      (twCloudMap: no shader in this
//                                                                  build samples it; loader comment
//                                                                  calls it a baked 48 km cumulus
//                                                                  field)
//   clouds/weather_1024.raw     1024^2 RGBA8   twLoadCloudWeather  (twCloudWeather.r, the coverage
//                                                                  field twCloudDensityAt floors on)
//   clouds/cloudshape64.raw     64^3   RGBA8   twLoadCloudShape    (twCloudShape.rgb, the
//                                                                  perlin-worley base shape)
//
// cloudmap  <- Clouds.js "Cloud Weather" kernel, evaluated at 2048^2 instead of the reference 512^2
//              (same continuous field on the same tile, higher sampling). Channels are the kernel
//              output: R = small cell profile, G = cell top, B = turrets, A = big cell profile.
// weather   <- SkyProClouds.js WEATHER_WGSL verbatim:
//              mass   = clamp((scFbm(uv, (4,5,0,1.32)) - 0.5) * 1.32 + 0.5)
//              detail = (scFbm(uv, (6,6,1,0.13)) * 2 - 1) * 0.13
//              R = clamp(mass + detail + 0.26 - 0.5)   (the PRESET weather.coverage 0.26 folded in)
//              G/B = 0, A = 1; uv = pixel / size, NO half-texel offset (that is what the kernel does).
// shape     <- Clouds.js "Cloud Shape Noise" perlin-worley base shape (clBillows dilated by
//              clPerlinFbm, remapped by sat((pw - 0.42) / 0.5)), at the loader 64^3.
//
// ---------------------------------------------------------------------------- deviations (read me)
// 1. weather: the reference ships this map pre-baked and its generator is SkyProClouds.js, not
//    Clouds.js. The port is exact for the kernel above; only f32 -> double differs (see 4).
// 2. shape: the reference ships the volume as a gzip NZZ1 blob (public/clouds/baseShape64.bin) and
//    no WGSL in the checkout generates it. The loader contract documented in textures.inc is
//    "R/G/B = three octaves of gradient noise" (Perlin-Worley base), and the deck weights are
//    dot(rgb,(0.7,0.41,0.23)) for the top dilation and dot(rgb,(0.113,0.04,0.02)) for the erosion.
//    The volume is therefore built from the Clouds.js shape kernel formula evaluated at cell counts
//    4, 8 and 16: R/G/B are three Perlin-Worley octaves of the same base shape. Their internal
//    harmonics reach 16 / 32 / 64 cells per volume edge, i.e. 4 / 2 / 1 voxels per cell: the third
//    octave is the finest grain a 64^3 volume can carry (that is what its small erosion weight is
//    for). The newer Clouds.js kernel instead stores base + low frequency swirl in G/B for its
//    Nubis detail lookups, which this loader does not use.
// 3. cloudmap: the reference build has no 2048^2 cloud-cover kernel any more (Clouds.js is the
//    newer Nubis deck); the loader binding is dead in this build. The map uses the reference
//    project's own 2D cumulus composition kernel (Clouds.js Cloud Weather), the only tileable
//    cumulus field generator in the checkout.
// 4. Numerics: every WGSL f32 intermediate is computed as double here (the brief asks for double
//    intermediates). The sin-hash values on a GPU are f32 and lose precision for large arguments,
//    so the generated pattern is statistically identical but not bit-identical to a GPU bake.
//    Quantisation is exactly the storage-texture behaviour: round(saturate(v) * 255) with lround,
//    half away from zero, shared by this port and the independent Node cross-check script.
//
// ---------------------------------------------------------------------------- integration
// Header-only, no state: include it from textures.inc next to gen/tw_gen_tex.h (it pulls that
// header in itself, so the order does not matter). Every loop is OpenMP-parallel when _OPENMP is
// defined, single threaded otherwise.

#ifndef TW_GEN_CLOUD_H
#define TW_GEN_CLOUD_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// TexResult (and the foam generator) live in the sibling port header; including it unconditionally
// keeps this header self-sufficient and makes the include order irrelevant. textures.inc already
// includes it first, and both headers are guarded.
#include "tw_gen_tex.h"

namespace twGen
{

// Guarded counters for the acceptance harness: every unquantised value is checked with isfinite
// before it is saturated and rounded, so a NaN can never reach the byte buffer.
struct CloudStats
{
    long long nonFinite = 0;   // intermediate values that were not finite (filled as 0)
};

namespace clouddetail
{
// ---- WGSL scalar helpers

inline double fractd(double x) { return x - std::floor(x); }
inline double satd(double x) { return x < 0.0 ? 0.0 : (x > 1.0 ? 1.0 : x); }
inline double mixd(double a, double b, double t) { return a + (b - a) * t; }

// WGSL smoothstep(edge0, edge1, x): t = clamp((x - edge0) / (edge1 - edge0)), 3t^2 - 2t^3.
// edge0 > edge1 inverts the ramp, which both materials below rely on.
inline double sstep(double e0, double e1, double x)
{
    const double t = satd((x - e0) / (e1 - e0));
    return t * t * (3.0 - 2.0 * t);
}

// WGSL fract(sin(dot(p, k)) * 43758.5453): the reference sin hash (Clouds.js clHash2 / clHash3).
inline double hash2d(double x, double y)
{
    return fractd(std::sin(x * 127.1 + y * 311.7) * 43758.5453);
}
inline double hash3d(double x, double y, double z)
{
    return fractd(std::sin(x * 127.1 + y * 311.7 + z * 74.7) * 43758.5453);
}

// Positive modulo for the periodic lattice lookup (cells counts are integers).
inline int wrapi(int v, int m)
{
    const int r = v % m;
    return r < 0 ? r + m : r;
}

// ---- tabulated lattice hashes
//
// Every hash in the kernels is evaluated at an INTEGER lattice cell (plus a constant seed), and the
// cell counts are small (<= 192 for weather, <= 64 for shape). Tabulating the lattice once turns the
// 100+ transcendental calls per pixel of the WGSL kernels into array reads, which is what makes a
// 2048^2 bake finish in about a second instead of a minute. The tabulated value is bit-identical to
// calling the hash on the spot: the inputs are exact integers plus an exact double seed.

struct Hash2Table
{
    int cx = 0, cy = 0;
    std::vector<double> v;

    void init(int sx, int sy, double seed)
    {
        cx = sx; cy = sy;
        v.assign((size_t)sx * (size_t)sy, 0.0);
        for (int j = 0; j < sy; ++j)
            for (int i = 0; i < sx; ++i)
                v[(size_t)j * sx + i] = hash2d((double)i + seed, (double)j + seed);
    }

    double at(int i, int j) const { return v[(size_t)wrapi(j, cy) * cx + wrapi(i, cx)]; }
};

struct Hash3Table
{
    int c = 0;
    std::vector<double> v;

    void init(int n, double seed)
    {
        c = n;
        v.assign((size_t)n * (size_t)n * (size_t)n, 0.0);
        for (int k = 0; k < n; ++k)
            for (int j = 0; j < n; ++j)
                for (int i = 0; i < n; ++i)
                    v[((size_t)k * n + j) * n + i] = hash3d((double)i + seed, (double)j + seed,
                                                              (double)k + seed);
    }

    double at(int i, int j, int k) const
    {
        return v[((size_t)wrapi(k, c) * c + wrapi(j, c)) * c + wrapi(i, c)];
    }
};

// ---- 2D value noise (Clouds.js clVnoise2: hash2 of the periodic lattice, quintic fade)
struct ValueNoise2
{
    Hash2Table h;
    int cx = 0, cy = 0;

    void init(int sx, int sy) { cx = sx; cy = sy; h.init(sx, sy, 0.0); }

    double sample(double u, double v) const
    {
        const double qx = u * (double)cx, qy = v * (double)cy;
        const double ix = std::floor(qx), iy = std::floor(qy);
        const double fx = qx - ix, fy = qy - iy;
        const double ux = fx * fx * (fx * (fx * 6.0 - 15.0) + 10.0);
        const double uy = fy * fy * (fy * (fy * 6.0 - 15.0) + 10.0);
        const int i = (int)ix, j = (int)iy;
        return mixd(mixd(h.at(i, j), h.at(i + 1, j), ux),
                    mixd(h.at(i, j + 1), h.at(i + 1, j + 1), ux), uy);
    }
};

// ---- Clouds.js blobs(): one blob per cell, max over the 3x3 neighbourhood, gated by a mesoscale
// field; returns (blob value, the cell random radius used for it).
struct BlobField2
{
    Hash2Table h0, h19, h41, h7;
    int cx = 0, cy = 0;

    void init(int sx, int sy, double seed)
    {
        cx = sx; cy = sy;
        h0.init(sx, sy, seed);
        h19.init(sx, sy, seed + 19.7);
        h41.init(sx, sy, seed + 41.3);
        h7.init(sx, sy, seed + 7.1);
    }

    void sample(double u, double v, double meso, double& blob, double& size) const
    {
        const double qx = u * (double)cx, qy = v * (double)cy;
        const double ix = std::floor(qx), iy = std::floor(qy);
        const double fx = qx - ix, fy = qy - iy;
        const int i = (int)ix, j = (int)iy;
        blob = 0.0; size = 0.0;
        for (int oy = -1; oy <= 1; ++oy)
        {
            for (int ox = -1; ox <= 1; ++ox)
            {
                const double hx = h0.at(i + ox, j + oy);
                const double hy = h19.at(i + ox, j + oy);
                const double hr = h41.at(i + ox, j + oy);
                const double hp = h7.at(i + ox, j + oy);
                const double dx = (double)ox + hx * 0.6 + 0.2 - fx;
                const double dy = (double)oy + hy * 0.6 + 0.2 - fy;
                const double d = std::sqrt(dx * dx + dy * dy);
                const double rad = hr * hr * 0.4 + 0.34;
                const double on = sstep(hp - 0.15, hp + 0.15, meso + 0.12);
                const double val = satd(1.0 - d / rad) * on;
                if (val > blob) { blob = val; size = hr; }
            }
        }
    }
};

// ---- 3D worley F1 (Clouds.js clWorley3, tileable: the cell index wraps modulo the cell count)
struct Worley3
{
    Hash3Table t0, t19, t41;
    int cells = 0;

    void init(int c) { cells = c; t0.init(c, 0.0); t19.init(c, 19.7); t41.init(c, 41.3); }

    double sample(double px, double py, double pz) const
    {
        const double qx = px * (double)cells, qy = py * (double)cells, qz = pz * (double)cells;
        const double ix = std::floor(qx), iy = std::floor(qy), iz = std::floor(qz);
        const double fx = qx - ix, fy = qy - iy, fz = qz - iz;
        const int i = (int)ix, j = (int)iy, k = (int)iz;
        double d = 1e3;
        for (int oz = -1; oz <= 1; ++oz)
        {
            for (int oy = -1; oy <= 1; ++oy)
            {
                for (int ox = -1; ox <= 1; ++ox)
                {
                    const double hx = t0.at(i + ox, j + oy, k + oz);
                    const double hy = t19.at(i + ox, j + oy, k + oz);
                    const double hz = t41.at(i + ox, j + oy, k + oz);
                    const double dx = (double)ox + hx - fx;
                    const double dy = (double)oy + hy - fy;
                    const double dz = (double)oz + hz - fz;
                    const double dd = std::sqrt(dx * dx + dy * dy + dz * dz);
                    if (dd < d) d = dd;
                }
            }
        }
        return d;
    }
};

// ---- 3D gradient noise (Clouds.js clGnoise / clGrad3; the fade is the reference f*f*f*(...),
// i.e. the quintic curve, on the fractional cell position)
struct GradNoise3
{
    Hash3Table t0, t13, t27;
    int cells = 0;

    void init(int c) { cells = c; t0.init(c, 0.0); t13.init(c, 13.1); t27.init(c, 27.7); }

    // clGrad3( i, f, o, cells ): gradient of the wrapped cell (i + o), dotted with (f - o)
    double grad(int i, int j, int k, int ox, int oy, int oz,
                double fx, double fy, double fz) const
    {
        const int a = i + ox, b = j + oy, c = k + oz;
        const double gx = 2.0 * t0.at(a, b, c) - 1.0;
        const double gy = 2.0 * t13.at(a, b, c) - 1.0;
        const double gz = 2.0 * t27.at(a, b, c) - 1.0;
        return gx * fx + gy * fy + gz * fz;
    }

    double sample(double px, double py, double pz) const
    {
        const double qx = px * (double)cells, qy = py * (double)cells, qz = pz * (double)cells;
        const double ix = std::floor(qx), iy = std::floor(qy), iz = std::floor(qz);
        const double fx = qx - ix, fy = qy - iy, fz = qz - iz;
        const double ux = fx * fx * (fx * (fx * 6.0 - 15.0) + 10.0);
        const double uy = fy * fy * (fy * (fy * 6.0 - 15.0) + 10.0);
        const double uz = fz * fz * (fz * (fz * 6.0 - 15.0) + 10.0);
        const int i = (int)ix, j = (int)iy, k = (int)iz;
        const double x00 = mixd(grad(i, j, k, 0, 0, 0, fx, fy, fz),
                                grad(i, j, k, 1, 0, 0, fx - 1.0, fy, fz), ux);
        const double x10 = mixd(grad(i, j, k, 0, 1, 0, fx, fy - 1.0, fz),
                                grad(i, j, k, 1, 1, 0, fx - 1.0, fy - 1.0, fz), ux);
        const double x01 = mixd(grad(i, j, k, 0, 0, 1, fx, fy, fz - 1.0),
                                grad(i, j, k, 1, 0, 1, fx - 1.0, fy, fz - 1.0), ux);
        const double x11 = mixd(grad(i, j, k, 0, 1, 1, fx, fy - 1.0, fz - 1.0),
                                grad(i, j, k, 1, 1, 1, fx - 1.0, fy - 1.0, fz - 1.0), ux);
        return mixd(mixd(x00, x10, uy), mixd(x01, x11, uy), uz);
    }
};

// ---- storage-texture quantisation: round(saturate(v) * 255), half away from zero
inline unsigned char quantize(double v, long long& nonFinite)
{
    if (!std::isfinite(v)) { ++nonFinite; return 0; }
    return (unsigned char)std::lround(satd(v) * 255.0);
}

// ---- SkyProClouds.js WEATHER_WGSL: uint hash, perlin, fbm
//
// scHash33 is a uint32 hash; every add/multiply wraps modulo 2^32 and the three component updates
// are sequential (p.x is written before p.y reads it), which is exactly what the WGSL does.
inline uint32_t scHash33x(uint32_t x, uint32_t y, uint32_t z)
{
    uint32_t px = x * 1664525u + 1013904223u;
    uint32_t py = y * 1664525u + 1013904223u;
    uint32_t pz = z * 1664525u + 1013904223u;
    px += py * pz; py += pz * px; pz += px * py;
    px ^= (px >> 16u); py ^= (py >> 16u); pz ^= (pz >> 16u);
    px += py * pz; py += pz * px; pz += px * py;
    return (px >> 24u) & 15u;   // scGradient only uses the top nibble of hash.x
}

// One octave of the periodic perlin noise used by the weather map. The lattice hash is tabulated per
// z slice (the z coordinate is constant for an octave across the whole map), so a sample is eight
// table reads plus the gradient dot products.
struct WeatherOctave
{
    int period = 1;
    std::vector<uint32_t> tz0, tz1;   // top nibble of scHash33 at (x, y, zcell) and (x, y, zcell + 1)
    double freq = 1.0, weight = 0.0, fz = 0.0;

    void init(double frequency, double zbase, double w)
    {
        freq = frequency;
        period = (int)frequency;
        weight = w;
        const double z = zbase * frequency;
        const int cz = (int)std::floor(z);
        fz = z - (double)cz;
        tz0.assign((size_t)period * period, 0u);
        tz1.assign((size_t)period * period, 0u);
        for (int j = 0; j < period; ++j)
            for (int i = 0; i < period; ++i)
            {
                tz0[(size_t)j * period + i] = scHash33x((uint32_t)i, (uint32_t)j, (uint32_t)wrapi(cz, period));
                tz1[(size_t)j * period + i] = scHash33x((uint32_t)i, (uint32_t)j, (uint32_t)wrapi(cz + 1, period));
            }
    }

    // scGradient( cell, period, offset ): 4 gradient vectors selected by the hash nibble, one axis
    // pair each, classic perlin. h is the pre-masked hash nibble.
    static double gradValue(uint32_t h, double ox, double oy, double oz)
    {
        const double u = (h < 8u) ? ox : oy;
        const double v = (h < 4u) ? oy : ((h == 12u || h == 14u) ? ox : oz);
        return ((h & 1u) == 0u ? u : -u) + ((h & 2u) == 0u ? v : -v);
    }

    double h0(int i, int j) const { return (double)tz0[(size_t)wrapi(j, period) * period + wrapi(i, period)]; }
    double h1(int i, int j) const { return (double)tz1[(size_t)wrapi(j, period) * period + wrapi(i, period)]; }

    double sample(double u, double v) const
    {
        const double qx = u * freq, qy = v * freq;
        const double ix = std::floor(qx), iy = std::floor(qy);
        const double fx = qx - ix, fy = qy - iy;
        const double wx = fx * fx * fx * (fx * (fx * 6.0 - 15.0) + 10.0);
        const double wy = fy * fy * fy * (fy * (fy * 6.0 - 15.0) + 10.0);
        const double wz = fz * fz * fz * (fz * (fz * 6.0 - 15.0) + 10.0);
        const int i = (int)ix, j = (int)iy;
        // corner gradients, offset = (fx - ox, fy - oy, fz - oz)
        const double g000 = gradValue((uint32_t)h0(i, j),     fx,        fy,        fz);
        const double g100 = gradValue((uint32_t)h0(i + 1, j), fx - 1.0,  fy,        fz);
        const double g010 = gradValue((uint32_t)h0(i, j + 1), fx,        fy - 1.0,  fz);
        const double g110 = gradValue((uint32_t)h0(i + 1, j + 1), fx - 1.0, fy - 1.0, fz);
        const double g001 = gradValue((uint32_t)h1(i, j),     fx,        fy,        fz - 1.0);
        const double g101 = gradValue((uint32_t)h1(i + 1, j), fx - 1.0,  fy,        fz - 1.0);
        const double g011 = gradValue((uint32_t)h1(i, j + 1), fx,        fy - 1.0,  fz - 1.0);
        const double g111 = gradValue((uint32_t)h1(i + 1, j + 1), fx - 1.0, fy - 1.0, fz - 1.0);
        const double r0 = mixd(mixd(g000, g100, wx), mixd(g010, g110, wx), wy);
        const double r1 = mixd(mixd(g001, g101, wx), mixd(g011, g111, wx), wy);
        return mixd(r0, r1, wz);
    }
};

// scFbm( uv, profile ): sum of octaves normalised by the weight sum, remapped to 0..1
struct WeatherFbm
{
    std::vector<WeatherOctave> octs;
    double weightSum = 0.0;

    void init(double baseFrequency, int octaves, double zprofile)
    {
        octs.clear();
        double frequency = std::max(1.0, std::round(baseFrequency));
        double weight = 0.5;
        weightSum = 0.0;
        const double zbase = zprofile * 13.37 + 0.5;
        for (int o = 0; o < octaves; ++o)
        {
            WeatherOctave oc;
            oc.init(frequency, zbase, weight);
            octs.push_back(oc);
            weightSum += weight;
            weight *= 0.5;
            frequency *= 2.0;
        }
    }

    double sample(double u, double v) const
    {
        double sum = 0.0;
        for (size_t o = 0; o < octs.size(); ++o) sum += octs[o].sample(u, v) * octs[o].weight;
        return sum / std::max(weightSum, 0.001) * 0.5 + 0.5;
    }
};

// ---- Clouds.js shape kernel primitives
//
// clBillows( p, c ) = 1 - ( worley(p, c) * 0.625 + worley(p, 2c) * 0.25 + worley(p, 4c) * 0.125 )
// clPerlinFbm( p, c ) = gnoise(p, c) * 0.5 + gnoise(p, 2c) * 0.25 + gnoise(p, 4c) * 0.125
// The cell counts 4, 8, 16, 32, 64 cover the three base octaves the volume stores (4, 8, 16).
struct ShapeNoiseSet
{
    static const int kCount = 5;
    Worley3 worley[kCount];
    GradNoise3 grad[kCount];

    static int indexOf(int cells)
    {
        switch (cells)
        {
        case 4: return 0;
        case 8: return 1;
        case 16: return 2;
        case 32: return 3;
        default: return 4;
        }
    }

    void init()
    {
        const int cells[kCount] = { 4, 8, 16, 32, 64 };
        for (int i = 0; i < kCount; ++i) { worley[i].init(cells[i]); grad[i].init(cells[i]); }
    }

    double billows(double cells, double x, double y, double z) const
    {
        const int i = indexOf((int)cells);
        return 1.0 - (worley[i].sample(x, y, z) * 0.625
                    + worley[i + 1].sample(x, y, z) * 0.25
                    + worley[i + 2].sample(x, y, z) * 0.125);
    }

    double perlinFbm(double cells, double x, double y, double z) const
    {
        const int i = indexOf((int)cells);
        return grad[i].sample(x, y, z) * 0.5
             + grad[i + 1].sample(x, y, z) * 0.25
             + grad[i + 2].sample(x, y, z) * 0.125;
    }

    // Clouds.js Cloud Shape Noise: perlin-worley remap of one octave
    //   b  = billows( p, cells )
    //   pn = perlinFbm( p, cells ) * 0.9 + 0.5
    //   pw = b + sat( pn ) * (1 - b) * 0.5          (keeps the billows, breaks their regularity)
    //   base = sat( (pw - 0.42) / 0.5 )
    double baseShape(double cells, double x, double y, double z) const
    {
        const double b = billows(cells, x, y, z);
        const double pn = perlinFbm(cells, x, y, z) * 0.9 + 0.5;
        const double pw = b + satd(pn) * (1.0 - b) * 0.5;
        return satd((pw - 0.42) / 0.5);
    }
};
}  // namespace clouddetail

// ---------------------------------------------------------------------------- cloud map (2048^2)
//
// Clouds.js Cloud Weather kernel, verbatim composition, evaluated at any square size (the loader
// wants 2048; the reference dispatches 512 for the same continuous field):
//   meso   = vnoise(p,4) * 0.6 + vnoise(p,8) * 0.3 + vnoise(p,16) * 0.1
//   pw     = p + (vnoise(p,24), vnoise(p + 0.37,24)) - 0.5 ) * 0.03      (low frequency warp)
//   street = sin(pw.y * 2pi * 11 + vnoise(p,3) * 6.0) * 0.5 + 0.5        (streets along the wind)
//   small  = blobs(pw, (15,19), meso * 0.7 + street * 0.22 - 0.16, 0.0)
//   big    = blobs(pw, (6,8),  meso - 0.1, 3.7)
//   lump   = vnoise(pw,80) * 0.65 + vnoise(pw + 0.5,160) * 0.35
//   top    = (small.y * 0.35 + 0.4) * (vnoise(p,12) * 0.5 + 0.75)
//   store  = vec4( small.x, sat(top), lump, big.x )
// 2pi * 11 = 69.11503837897544 (the reference interpolates it into the shader as a decimal literal).
namespace clouddetail
{
struct CloudMapCaches
{
    ValueNoise2 n4, n8, n16, n24, n3, n80, n160, n12;
    BlobField2 small, big;

    void init()
    {
        n4.init(4, 4); n8.init(8, 8); n16.init(16, 16); n24.init(24, 24); n3.init(3, 3);
        n80.init(80, 80); n160.init(160, 160); n12.init(12, 12);
        small.init(15, 19, 0.0);
        big.init(6, 8, 3.7);
    }
};
}  // namespace clouddetail

inline TexResult generateCloudMap(int size = 2048, CloudStats* stats = 0)
{
    using namespace clouddetail;
    CloudMapCaches c;
    c.init();
    TexResult out;
    out.w = size; out.h = size;
    out.rgba.assign((size_t)size * (size_t)size * 4u, 0);
    long long nonFinite = 0;
#if defined(_OPENMP)
#pragma omp parallel for schedule(dynamic, 8) reduction(+:nonFinite)
#endif
    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            const double u = ((double)x + 0.5) / (double)size;
            const double v = ((double)y + 0.5) / (double)size;
            const double meso = c.n4.sample(u, v) * 0.6 + c.n8.sample(u, v) * 0.3
                              + c.n16.sample(u, v) * 0.1;
            const double wu = c.n24.sample(u, v);
            const double wv = c.n24.sample(u + 0.37, v + 0.37);
            const double pu = u + (wu - 0.5) * 0.03;
            const double pv = v + (wv - 0.5) * 0.03;
            const double street = std::sin(pv * 69.11503837897544 + c.n3.sample(u, v) * 6.0) * 0.5 + 0.5;
            double smallBlob = 0.0, smallSize = 0.0, bigBlob = 0.0, bigSize = 0.0;
            c.small.sample(pu, pv, meso * 0.7 + street * 0.22 - 0.16, smallBlob, smallSize);
            c.big.sample(pu, pv, meso - 0.1, bigBlob, bigSize);
            const double lump = c.n80.sample(pu, pv) * 0.65 + c.n160.sample(pu + 0.5, pv + 0.5) * 0.35;
            const double top = (smallSize * 0.35 + 0.4) * (c.n12.sample(u, v) * 0.5 + 0.75);
            const size_t o = ((size_t)y * (size_t)size + (size_t)x) * 4u;
            out.rgba[o + 0] = quantize(smallBlob, nonFinite);
            out.rgba[o + 1] = quantize(top, nonFinite);
            out.rgba[o + 2] = quantize(lump, nonFinite);
            out.rgba[o + 3] = quantize(bigBlob, nonFinite);
        }
    }
    if (stats) stats->nonFinite += nonFinite;
    return out;
}

// ---------------------------------------------------------------------------- weather map (1024^2)
//
// SkyProClouds.js Cloud Weather kernel (PRESET.weather):
//   mass   = clamp((scFbm(uv, (4,5,0,1.32)) - 0.5) * 1.32 + 0.5, 0, 1)
//   detail = (scFbm(uv, (6,6,1,0.13)) * 2 - 1) * 0.13
//   R      = clamp(mass + detail + 0.26 - 0.5, 0, 1)      (weather.coverage 0.26 folded in)
//   G = 0, B = 0, A = 1
// uv is pixel / size, without a half-texel offset: the WGSL divides the integer id by the size.
inline TexResult generateCloudWeather(int size = 1024, CloudStats* stats = 0)
{
    using namespace clouddetail;
    WeatherFbm massFbm;
    WeatherFbm detailFbm;
    massFbm.init(4.0, 5, 0.0);
    detailFbm.init(6.0, 6, 1.0);
    TexResult out;
    out.w = size; out.h = size;
    out.rgba.assign((size_t)size * (size_t)size * 4u, 0);
    long long nonFinite = 0;
#if defined(_OPENMP)
#pragma omp parallel for schedule(dynamic, 8) reduction(+:nonFinite)
#endif
    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            const double u = (double)x / (double)size;
            const double v = (double)y / (double)size;
            const double mass = satd((massFbm.sample(u, v) - 0.5) * 1.32 + 0.5);
            const double detail = (detailFbm.sample(u, v) * 2.0 - 1.0) * 0.13;
            const double r = satd(mass + detail + 0.26 - 0.5);
            const size_t o = ((size_t)y * (size_t)size + (size_t)x) * 4u;
            out.rgba[o + 0] = quantize(r, nonFinite);
            out.rgba[o + 1] = 0;
            out.rgba[o + 2] = 0;
            out.rgba[o + 3] = 255;
        }
    }
    if (stats) stats->nonFinite += nonFinite;
    return out;
}

// ---------------------------------------------------------------------------- shape volume (64^3)
//
// Clouds.js Cloud Shape Noise, three octaves (R/G/B at cell counts 4, 8, 16), 64^3 RGBA8. This is
// what the loader documents (R/G/B = three octaves of gradient noise, perlin-worley base) and what
// the deck weights in shaderlib.inc were tuned for. The reference ships the volume pre-baked
// (public/clouds/baseShape64.bin, gzip NZZ1); see deviation 2 at the top of this file.
// Layout: x fastest, then y, then the z slice, matching how an osg::Image of 64x64x64 is filled.
inline std::vector<unsigned char> generateCloudShape64(CloudStats* stats = 0)
{
    using namespace clouddetail;
    const int N = 64;
    ShapeNoiseSet n;
    n.init();
    std::vector<unsigned char> out((size_t)N * N * N * 4u, 0);
    long long nonFinite = 0;
#if defined(_OPENMP)
#pragma omp parallel for schedule(dynamic, 2) reduction(+:nonFinite)
#endif
    for (int z = 0; z < N; ++z)
    {
        for (int y = 0; y < N; ++y)
        {
            for (int x = 0; x < N; ++x)
            {
                const double px = ((double)x + 0.5) / (double)N;
                const double py = ((double)y + 0.5) / (double)N;
                const double pz = ((double)z + 0.5) / (double)N;
                const double base = n.baseShape(4.0, px, py, pz);
                const double oct1 = n.baseShape(8.0, px, py, pz);
                const double oct2 = n.baseShape(16.0, px, py, pz);
                const size_t o = (((size_t)z * N + (size_t)y) * N + (size_t)x) * 4u;
                out[o + 0] = quantize(base, nonFinite);
                out[o + 1] = quantize(oct1, nonFinite);
                out[o + 2] = quantize(oct2, nonFinite);
                out[o + 3] = 255;
            }
        }
    }
    if (stats) stats->nonFinite += nonFinite;
    return out;
}
}  // namespace twGen

#endif  // TW_GEN_CLOUD_H
