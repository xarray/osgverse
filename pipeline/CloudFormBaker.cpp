#include "CloudFormBaker.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <thread>
#include <vector>
using namespace osgVerse;

namespace
{
    const float PI = 3.14159265358979323846f;
    const float FORM_WIDTH = 112.0f, FORM_HEIGHT = 80.0f, FORM_DEPTH = 112.0f;

    inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
    inline float mixf(float a, float b, float t) { return a + (b - a) * t; }
    inline float sat(float v) { return clampf(v, 0.0f, 1.0f); }
    inline float smoothstepf(float e0, float e1, float x)
    {
        float t = sat((x - e0) / (e1 - e0));
        return t * t * (3.0f - 2.0f * t);
    }
    inline int wrapIndex(int v, int n, bool repeat)
    {
        if (repeat) { int r = v % n; return (r < 0) ? (r + n) : r; }
        return v < 0 ? 0 : (v >= n ? (n - 1) : v);
    }
    inline float mirrorCoord(float c)
    {
        float f = std::floor(c);
        float t = c - f;
        int fi = (int)f;
        return (fi & 1) ? (1.0f - t) : t;
    }

    template<typename Func>
    void parallelFor(int count, Func func)
    {
#if defined(__EMSCRIPTEN__)
        func(0, count);
#else
        unsigned int threadCount = std::min(std::max(1u, std::thread::hardware_concurrency()), 16u);
        if (threadCount <= 1 || count < 4) { func(0, count); return; }
        std::vector<std::thread> threads;
        threads.reserve(threadCount);
        for (unsigned int t = 0; t < threadCount; ++t)
        {
            int begin = count * (int)t / (int)threadCount;
            int end = count * (int)(t + 1) / (int)threadCount;
            threads.push_back(std::thread(func, begin, end));
        }
        for (size_t i = 0; i < threads.size(); ++i) threads[i].join();
#endif
    }

    // ---- small vector helpers ---------------------------------------------------------
    struct F2
    {
        float x, y;
        F2() : x(0.0f), y(0.0f) {}
        F2(float a, float b) : x(a), y(b) {}
        F2 operator+(const F2& o) const { return F2(x + o.x, y + o.y); }
        F2 operator-(const F2& o) const { return F2(x - o.x, y - o.y); }
        F2 operator*(float s) const { return F2(x * s, y * s); }
        F2 mul(const F2& o) const { return F2(x * o.x, y * o.y); }
    };
    struct F3
    {
        float x, y, z;
        F3() : x(0.0f), y(0.0f), z(0.0f) {}
        F3(float a, float b, float c) : x(a), y(b), z(c) {}
        F3 operator+(const F3& o) const { return F3(x + o.x, y + o.y, z + o.z); }
        F3 operator-(const F3& o) const { return F3(x - o.x, y - o.y, z - o.z); }
        F3 operator*(float s) const { return F3(x * s, y * s, z * s); }
        F3 mul(const F3& o) const { return F3(x * o.x, y * o.y, z * o.z); }
    };
    static inline F3 operator*(float s, const F3& v) { return v * s; }
    struct F4
    {
        float r, g, b, a;
        F4() : r(0.0f), g(0.0f), b(0.0f), a(0.0f) {}
        F4(float x, float y, float z, float w) : r(x), g(y), b(z), a(w) {}
    };
    inline float lengthF2(const F2& v) { return std::sqrt(v.x * v.x + v.y * v.y); }
    inline F3 normalizeF3(const F3& v)
    {
        float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
        return l > 1e-8f ? F3(v.x / l, v.y / l, v.z / l) : F3(0.0f, 1.0f, 0.0f);
    }
    inline float fracf(float v) { return v - std::floor(v); }

    // ---- repeatable cell noise (same construction as cloud-lab noise.mjs) -------------
    struct Lattice1
    {
        int n; std::vector<float> a;
        float value(float x, float y, float z) const
        {
            x *= n; y *= n; z *= n;
            int i = (int)std::floor(x), j = (int)std::floor(y), k = (int)std::floor(z);
            float u = smoothstepf(0.0f, 1.0f, x - i), v = smoothstepf(0.0f, 1.0f, y - j),
                  w = smoothstepf(0.0f, 1.0f, z - k);
            const int ni = n;
            auto idx = [&](int px, int py, int pz) -> int
            {
                px = ((px % ni) + ni) % ni; py = ((py % ni) + ni) % ni; pz = ((pz % ni) + ni) % ni;
                return px + ni * (py + ni * pz);
            };
            auto lerpAt = [&](int jj, int kk)
            {
                float l0 = mixf(a[idx(i, jj, kk)], a[idx(i + 1, jj, kk)], u);
                return l0;
            };
            float l00 = lerpAt(j, k), l10 = lerpAt(j + 1, k);
            float l01 = lerpAt(j, k + 1), l11 = lerpAt(j + 1, k + 1);
            float l0 = mixf(l00, l10, v), l1 = mixf(l01, l11, v);
            return mixf(l0, l1, w);
        }
    };
    struct Lattice3
    {
        int n; std::vector<float> a;
        float worley(float x, float y, float z) const
        {
            x *= n; y *= n; z *= n;
            int i = (int)std::floor(x), j = (int)std::floor(y), k = (int)std::floor(z);
            float best = 1.0f;
            const int ni = n;
            auto idx = [&](int px, int py, int pz) -> int
            {
                px = ((px % ni) + ni) % ni; py = ((py % ni) + ni) % ni; pz = ((pz % ni) + ni) % ni;
                return 3 * (px + ni * (py + ni * pz));
            };
            for (int c = k - 1; c <= k + 1; ++c)
            {
                for (int b = j - 1; b <= j + 1; ++b)
                {
                    for (int d = i - 1; d <= i + 1; ++d)
                    {
                        int q = idx(d, b, c);
                        float px = (float)d - x + a[q];
                        float py = (float)b - y + a[q + 1];
                        float pz = (float)c - z + a[q + 2];
                        best = std::min(best, px * px + py * py + pz * pz);
                    }
                }
            }
            return 1.0f - std::sqrt(best);
        }
    };

    // ---- seeded ellipsoid recipes (ported from cloud-lab forms.mjs) -------------------
    struct FormRandom
    {
        uint32_t n;
        explicit FormRandom(uint32_t seed) : n(seed) {}
        float next()
        {
            n = n + 0x6D2B79F5u;
            uint32_t v = (n ^ (n >> 15)) * (1u | n);
            uint32_t m = (v ^ (v >> 7)) * (61u | v);
            v = v ^ (v + m);
            return (float)((double)((v ^ (v >> 14)) / 4294967296.0));
        }
    };

    struct Scaffold
    {
        int nx, ny, nz;
        float sx, sy, sz, center;
        std::vector<unsigned char>& data;
        std::vector<float>& lobes;

        Scaffold(const CloudFormDesc& d, std::vector<unsigned char>& out, std::vector<float>& lob)
        :   nx((int)FORM_WIDTH), ny((int)FORM_HEIGHT), nz((int)FORM_DEPTH),
            sx(FORM_WIDTH / d.span[0]), sy(FORM_HEIGHT / d.span[1]), sz(FORM_DEPTH / d.span[2]),
            center(d.center), data(out), lobes(lob) {}

        void puff(float x, float y, float z, float rx, float ry, float rz, float k)
        {
            lobes.push_back(x); lobes.push_back(y); lobes.push_back(z);
            lobes.push_back(rx); lobes.push_back(ry); lobes.push_back(rz); lobes.push_back(k);

            float r = std::min(rx, std::min(ry, rz));
            float gain = 127.5f / 0.84f;
            float rel = 1.0f + std::min(0.86f, 0.49f / r);
            float cx = x * sx + nx * 0.5f - 0.5f;
            float cy = (y - center) * sy + ny * 0.5f - 0.5f;
            float cz = z * sz + nz * 0.5f - 0.5f;
            float ax = rx * sx, ay = ry * sy, az = rz * sz;
            int x0 = std::max(0, (int)std::floor(cx - ax * rel));
            int x1 = std::min(nx, (int)std::ceil(cx + ax * rel) + 1);
            int y0 = std::max(0, (int)std::floor(cy - ay * rel));
            int y1 = std::min(ny, (int)std::ceil(cy + ay * rel) + 1);
            int z0 = std::max(0, (int)std::floor(cz - az * rel));
            int z1 = std::min(nz, (int)std::ceil(cz + az * rel) + 1);
            float width = k * gain;
            if (width <= 1e-5f) width = 1e-5f;

            for (int l = z0; l < z1; ++l)
            {
                float dz = (l - cz) / az; float dz2 = dz * dz;
                for (int j = y0; j < y1; ++j)
                {
                    float dy = (j - cy) / ay;
                    float d = dz2 + dy * dy;
                    if (d > rel * rel) continue;
                    size_t rowBase = ((size_t)l * ny + j) * nx;
                    for (int m = x0; m < x1; ++m)
                    {
                        float dx = (m - cx) / ax;
                        float dist = d + dx * dx;
                        if (dist > rel * rel) continue;
                        float v = 127.5f + gain * r * (1.0f - std::sqrt(dist));
                        size_t i = rowBase + m;
                        float b = data[i];
                        float t = std::max(0.0f, width - std::fabs(b - v));
                        float value = std::max(v, b) + 0.25f * t * t / width + 0.5f;
                        int iv = (int)value;
                        if (iv < 0) iv = 0; if (iv > 255) iv = 255;
                        data[i] = (unsigned char)iv;
                    }
                }
            }
        }
    };

    // ---- structure evaluation (ported from cloud-lab volume.glsl) ---------------------
    struct FormSampler
    {
        const CloudFormVolume* form;
        const CloudFormCellNoise* cells;
        float span[3], origin[3], offset[3];
        int kind;
        float erosion;

        F4 sampleCells(const F3& p) const
        {
            const int N = cells->size;
            float u = p.x + offset[0], v = p.y + offset[1], w = p.z + offset[2];
            float x = u * N - 0.5f, y = v * N - 0.5f, z = w * N - 0.5f;
            int ix = (int)std::floor(x), iy = (int)std::floor(y), iz = (int)std::floor(z);
            float fx = x - ix, fy = y - iy, fz = z - iz;
            int ix0 = wrapIndex(ix, N, true), ix1 = wrapIndex(ix + 1, N, true);
            int iy0 = wrapIndex(iy, N, true), iy1 = wrapIndex(iy + 1, N, true);
            int iz0 = wrapIndex(iz, N, true), iz1 = wrapIndex(iz + 1, N, true);
            const unsigned char* d = cells->data.data();
            auto at = [&](int px, int py, int pz, int c) -> float
            { return (float)d[(((size_t)pz * N + py) * N + px) * 4 + c]; };
            F4 out;
            float* oc = &out.r;
            for (int c = 0; c < 4; ++c)
            {
                float v000 = at(ix0, iy0, iz0, c), v100 = at(ix1, iy0, iz0, c);
                float v010 = at(ix0, iy1, iz0, c), v110 = at(ix1, iy1, iz0, c);
                float v001 = at(ix0, iy0, iz1, c), v101 = at(ix1, iy0, iz1, c);
                float v011 = at(ix0, iy1, iz1, c), v111 = at(ix1, iy1, iz1, c);
                float v00 = mixf(v000, v100, fx), v10 = mixf(v010, v110, fx);
                float v01 = mixf(v001, v101, fx), v11 = mixf(v011, v111, fx);
                oc[c] = mixf(mixf(v00, v10, fy), mixf(v01, v11, fy), fz) / 255.0f;
            }
            return out;
        }

        float sampleForm(const F3& uv) const
        {
            const int W = form->width, H = form->height, D = form->depth;
            float x = uv.x * W - 0.5f, y = uv.y * H - 0.5f, z = uv.z * D - 0.5f;
            int ix = (int)std::floor(x), iy = (int)std::floor(y), iz = (int)std::floor(z);
            float fx = x - ix, fy = y - iy, fz = z - iz;
            int ix0 = wrapIndex(ix, W, false), ix1 = wrapIndex(ix + 1, W, false);
            int iy0 = wrapIndex(iy, H, false), iy1 = wrapIndex(iy + 1, H, false);
            int iz0 = wrapIndex(iz, D, false), iz1 = wrapIndex(iz + 1, D, false);
            const unsigned char* d = form->data.data();
            auto at = [&](int px, int py, int pz) -> float
            { return (float)d[((size_t)pz * H + py) * W + px] / 255.0f; };
            float v000 = at(ix0, iy0, iz0), v100 = at(ix1, iy0, iz0);
            float v010 = at(ix0, iy1, iz0), v110 = at(ix1, iy1, iz0);
            float v001 = at(ix0, iy0, iz1), v101 = at(ix1, iy0, iz1);
            float v011 = at(ix0, iy1, iz1), v111 = at(ix1, iy1, iz1);
            float v00 = mixf(v000, v100, fx), v10 = mixf(v010, v110, fx);
            float v01 = mixf(v001, v101, fx), v11 = mixf(v011, v111, fx);
            return mixf(mixf(v00, v10, fy), mixf(v01, v11, fy), fz);
        }

        bool blanket() const { return kind == 5 || kind == 7; }
        float textureStrength() const
        {
            if (kind == 3) return 0.132f;
            if (kind == 2) return 0.55f;
            if (kind == 4) return 0.305f;
            return 1.0f;
        }
        F3 coord(const F3& p) const
        {
            return F3((p.x - origin[0]) / span[0] + 0.5f,
                      (p.y - origin[1]) / span[1] + 0.5f,
                      (p.z - origin[2]) / span[2] + 0.5f);
        }
        float mask(float d) const { return smoothstepf(-0.018f, 0.181f, d); }
        float cell(const F4& a) const { return a.g * 0.64f + a.b * 0.265f + a.a * 0.095f - 0.485f; }
        float macro(const F3& p) const
        {
            F3 uv = coord(p);
            return (sampleForm(uv) - 0.5f) * 1.68f;
        }

        float structure(const F3& p) const
        {
            float base = macro(p);
            if (base < -0.61f && kind != 7 && kind != 6 && kind != 2 && kind != 3) return -0.5f;
            F4 m = sampleCells(p * 0.077f);
            F4 a = sampleCells(F3(0.147f * p.x, 0.147f * p.y, 0.147f * p.z) +
                               F3(0.064f * (m.b - 0.5f), 0.064f * (m.r - 0.5f), 0.064f * (m.g - 0.5f)));
            F4 b = sampleCells(F3(0.359f * p.x, 0.359f * p.y, 0.359f * p.z) +
                               F3(0.046f * (a.r - 0.5f), 0.046f * (a.a - 0.5f), 0.046f * (a.b - 0.5f)));
            F4 c = sampleCells(F3(0.782f * p.x, 0.782f * p.y, 0.782f * p.z) +
                               F3(0.041f * (b.r - 0.5f), 0.041f * (b.g - 0.5f), 0.041f * (b.a - 0.5f)));

            if (kind == 2)
            {
                float curve = 0.24f * std::sin(0.75f * p.x + 0.48f * p.z + offset[2] * 4.0f) +
                              0.27f * std::sin(p.z * 0.8f);
                F3 pos = p - F3(0.0f, curve + 0.13f * p.x - 0.019f * p.x * p.x, 0.21f * p.x);
                F4 tails = sampleCells(F3(pos.x * 0.052f, pos.y * 0.61f, pos.z * 0.239f) +
                                       F3(0.069f * (m.r - 0.5f), 0.069f * (m.g - 0.5f), 0.069f * (m.a - 0.5f)));
                F4 fibres = sampleCells(F3(pos.x * 0.076f, pos.y * 1.41f, pos.z * 0.61f) +
                                        F3(0.041f * (tails.r - 0.5f), 0.041f * (tails.g - 0.5f), 0.041f * (tails.b - 0.5f)));
                float lines = 0.48f * (tails.r - 0.5f) + 0.26f * cell(tails) +
                              0.18f * cell(fibres) + 0.16f * (fibres.r - 0.5f);
                F3 mp = pos + F3(0.31f * (m.b - 0.5f), 0.31f * (m.r - 0.5f), 0.31f * (m.g - 0.5f));
                return 0.44f * macro(mp) + erosion * lines - 0.131f;
            }
            if (kind == 3)
            {
                F3 q = p;
                q.y += 0.019f * p.x * p.x + 0.01f * p.z * p.z +
                       0.032f * std::sin(p.x * 1.72f + offset[1] * 6.0f);
                F3 qo = q + F3(0.09f * (a.r - 0.5f), 0.09f * (a.g - 0.5f), 0.09f * (a.b - 0.5f));
                float d = macro(qo);
                return d + erosion * (0.079f * (m.r - 0.5f) + 0.049f * cell(b) + 0.033f * cell(c));
            }
            if (kind == 4)
            {
                F3 mpo = F3(0.235f * (m.g - 0.5f), 0.235f * (m.b - 0.5f), 0.235f * (m.r - 0.5f));
                F3 apo = F3(0.133f * (a.r - 0.5f), 0.133f * (a.g - 0.5f), 0.133f * (a.b - 0.5f));
                return macro(p + mpo + apo) + 0.25f * (m.r - 0.5f) +
                       erosion * (0.106f * cell(a) + 0.06f * cell(b) + 0.053f * cell(c));
            }

            F3 q = p + F3(0.49f * (a.r - 0.5f), 0.49f * (a.b - 0.5f), 0.49f * (a.g - 0.5f)) +
                       F3(0.28f * (m.g - 0.5f), 0.28f * (m.b - 0.5f), 0.28f * (m.r - 0.5f));
            float d = macro(q);
            if (kind == 6)
            {
                F2 axis(p.x - (-1.04f + p.y * 0.24f), p.z - (-0.23f));
                axis = axis + F2(0.44f * (m.g - 0.5f), 0.44f * (m.b - 0.5f));
                F2 scaled = axis.mul(F2(0.96f, 1.14f));
                float radius = lengthF2(scaled);
                float spin = std::atan2(axis.y, axis.x) + offset[0] * 6.28f;
                float band = p.y + 0.17f * radius + 0.39f * std::sin(spin * 2.0f + radius * 0.61f) +
                             0.49f * (m.r - 0.5f);
                float shelf = 0.32f - std::fabs(fracf(0.81f * band + 0.13f * std::sin(spin)) - 0.5f);
                float wall = 1.67f + 0.96f * p.y + 0.79f * std::sin(band * 4.9f) +
                             0.63f * std::sin(spin * 3.0f - p.y) + 0.53f * (a.g - 0.5f) - radius;
                float lathe = std::min(std::min(wall, 0.65f * shelf),
                                       std::min(p.y - 1.27f, 6.2f - p.y));
                d = std::max(d - 0.28f, lathe * 2.32f);
                return d + 0.38f * (a.r - 0.5f) +
                       erosion * (0.28f * cell(b) + 0.182f * cell(c) + 0.21f * (b.r - 0.5f) - 0.018f);
            }
            if (kind == 7)
            {
                float sea = 1.26f + 1.22f * (m.r - 0.5f) + 0.91f * cell(a) - p.y;
                d = std::max(d, std::min(sea, p.y + 0.6f));
            }
            if (kind == 1 && p.y > 7.0f)
            {
                F4 ice = sampleCells(F3(p.x * 0.038f, p.y * 0.58f, p.z * 0.21f) +
                                     F3(0.044f * (a.g - 0.5f), 0.044f * (a.r - 0.5f), 0.044f * (a.b - 0.5f)));
                d += smoothstepf(7.0f, 8.3f, p.y) * (0.53f * (ice.r - 0.5f) + 0.39f * cell(ice));
            }
            d += 0.58f * (m.r - 0.5f) + 0.52f * cell(a) + 0.23f * (a.r - 0.5f);
            d += erosion * (0.43f * cell(b) + 0.275f * cell(c) + 0.24f * (b.r - 0.5f) - 0.045f);
            if (kind != 0)
                return std::min(d, p.y + 0.08f + 0.14f * (m.g - 0.5f) + 0.15f * cell(b));

            // Dry air entrained between rising columns leaves irregular pockets
            F3 axis(0.48f + 0.27f * std::sin(1.8f * p.z + offset[1] * 5.0f),
                    1.99f + 0.24f * std::sin(1.47f * p.z + 0.3f) + 0.15f * p.x, 0.0f);
            F2 gap(p.x - axis.x + 0.57f * (m.b - 0.5f) + 0.33f * (a.r - 0.5f),
                   p.y - axis.y + 0.57f * (m.r - 0.5f) + 0.33f * (a.b - 0.5f));
            gap = gap.mul(F2(0.91f, 1.24f));
            float ch = lengthF2(gap) - 0.54f - 0.18f * std::sin(p.z * 2.1f + offset[0] * 6.0f);
            F2 cl(p.y - axis.y + 0.26f * (a.g - 0.5f),
                  p.z - 0.6f * p.x + 0.34f * (m.r - 0.5f));
            float cleft = lengthF2(cl) - 0.48f;
            float cleftD = std::min(ch, cleft) + 0.56f * (a.r - 0.5f) +
                           0.31f * cell(b) + 0.17f * cell(c);
            d = std::min(d, cleftD);
            d = std::min(d, p.y + 0.095f + 0.18f * (m.g - 0.5f) + 0.11f * cell(b));
            return d;
        }
    };

    void buildScaffold(unsigned int seed, const CloudFormDesc& desc, CloudFormVolume& out)
    {
        out.width = (int)FORM_WIDTH; out.height = (int)FORM_HEIGHT; out.depth = (int)FORM_DEPTH;
        out.data.assign((size_t)out.width * out.height * out.depth, 0);
        out.lobes.clear();
        Scaffold sc(desc, out.data, out.lobes);
        FormRandom rng(seed);

        out.offset[0] = rng.next(); out.offset[1] = rng.next(); out.offset[2] = rng.next();
        auto R = [&]() -> float { return rng.next(); };
        auto J = [&](float amount) -> float { return (2.0f * rng.next() - 1.0f) * amount; };

        switch (desc.recipe)
        {
        case 0:  // cumulus
        {
            float tilt = J(0.17f), crown = J(0.42f);
            struct Head { float x, y, z, r, h, d; int n; };
            const Head heads[] = {
                { -2.47f, 0.84f, 0.07f, 0.83f, 0.68f, 0.83f, 13 },
                { -1.84f, 1.27f, 0.35f, 0.85f, 0.84f, 0.89f, 12 },
                { -1.25f, 1.18f, -0.61f, 0.77f, 0.90f, 0.83f, 13 },
                { -0.72f, 1.87f, 0.11f, 1.16f, 1.46f, 1.15f, 19 },
                { -0.58f, 3.00f, 0.22f, 1.02f, 1.12f, 0.97f, 18 },
                { 0.47f, 1.85f, 0.43f, 1.27f, 1.54f, 1.34f, 18 },
                { 0.75f, 2.78f, 0.53f, 0.86f, 0.91f, 0.98f, 15 },
                { 0.17f, 1.21f, -1.03f, 1.03f, 1.14f, 0.89f, 17 },
                { 1.51f, 1.50f, -0.44f, 1.06f, 1.11f, 0.96f, 17 },
                { 2.30f, 1.00f, 0.30f, 0.88f, 0.89f, 0.72f, 14 },
                { 3.10f, 0.60f, 0.25f, 0.62f, 0.48f, 0.57f, 8 }
            };
            sc.puff(0.0f, 0.48f, 0.05f, 2.9f, 0.63f, 1.63f, 0.095f);
            for (int i = 0; i < 23; ++i)
            {
                float x = J(3.12f);
                float r = 0.38f + R() * 0.65f;
                float z = J(1.35f) * std::sqrt(std::max(0.0f, 1.0f - (x / 3.5f) * (x / 3.5f)));
                sc.puff(x, 0.32f + R() * 0.28f, z, r * 1.33f, 0.36f + r * 0.25f, r * 0.96f, 0.095f);
            }
            for (size_t h = 0; h < sizeof(heads) / sizeof(heads[0]); ++h)
            {
                const Head& hd = heads[h];
                float s = 1.0f + J(0.135f);
                float px = hd.x + J(0.23f) + tilt * hd.y;
                float py = hd.y + J(0.15f) + crown * std::max(0.0f, hd.y - 1.0f) * 0.5f;
                float pz = hd.z + J(0.26f);
                float rr = hd.r * s, rh = hd.h * s, rd = hd.d * s;
                sc.puff(px, py, pz, rr, rh, rd, 0.095f);
                for (int i = 0; i < hd.n; ++i)
                {
                    float ang = R() * PI * 2.0f;
                    float v = R() * 1.44f - 0.52f;
                    float u = std::sqrt(std::max(0.0f, 1.0f - v * v));
                    float size = 0.19f + R() * 0.34f;
                    float spread = 1.0f - size * 0.67f + R() * 0.23f;
                    float b = rr * size;
                    float bx = px + rr * spread * u * std::cos(ang);
                    float by = py + rh * v * spread;
                    float bz = pz + rd * u * std::sin(ang) * spread;
                    float b1 = b * (0.78f + R() * 0.51f);
                    float b2 = b * (0.84f + R() * 0.30f);
                    sc.puff(bx, by, bz, b, b1, b2, 0.063f);
                }
            }
            for (int i = 0; i < 26; ++i)
            {
                float ang = R() * PI * 2.0f;
                float b = 0.16f + 0.43f * R();
                float px = 3.57f * std::cos(ang) + J(0.46f);
                float py = R() * 0.76f;
                float pz = 1.92f * std::sin(ang) + J(0.32f);
                sc.puff(px, py, pz, b, 0.47f * b, b * 0.7f, 0.095f);
            }
            break;
        }
        case 1:  // cumulonimbus
        {
            float shear = 0.86f + J(0.58f);
            sc.puff(-0.72f, 0.91f, 0.0f, 5.08f, 1.19f, 3.02f, 0.095f);
            for (int i = 0; i < 34; ++i)
            {
                float x = J(4.6f), z = J(1.96f);
                float rr0 = R(), rr1 = R();
                float h = 0.75f + rr0 * rr0 * 3.57f;
                float rx = 0.72f + rr1, rz = 0.67f + R();
                sc.puff(x, 0.61f * h, z, rx, 0.63f * h, rz, 0.095f);
            }
            for (int i = 0; i < 17; ++i)
            {
                float ang = i * 2.399f, w = R() * 2.37f;
                float x = -1.9f + w * std::cos(ang), z = w * std::sin(ang);
                float h = 8.69f - w * 0.84f + J(1.26f);
                float r = 1.03f + J(0.34f);
                sc.puff(x + shear * 0.5f, h * 0.51f, z, r, h * 0.51f, r, 0.095f);
                for (int j = 0; j < 14; ++j)
                {
                    float y = 1.06f + R() * (h - 0.72f);
                    float b = 0.46f + R() * 0.69f;
                    float px = x + shear * y * 0.137f + J(r);
                    float pz = z + J(r);
                    sc.puff(px, y, pz, b, b * 1.21f, b, 0.17f);
                }
            }
            sc.puff(0.67f, 8.3f, 0.49f, 7.12f, 1.07f, 3.6f, 0.2f);
            for (int i = 0; i < 26; ++i)
            {
                float x = J(5.86f) + 0.78f;
                float r = R() * 0.91f + 0.53f;
                float py = 8.26f + J(0.42f);
                float pz = J(2.18f);
                sc.puff(x, py, pz, r * 2.0f, r * 0.58f, r, 0.14f);
            }
            sc.puff(-1.33f, 9.03f, -0.35f, 2.3f, 1.23f, 1.74f, 0.095f);
            break;
        }
        case 2:  // cirrus
        {
            for (int i = 0; i < 17; ++i)
            {
                float x = J(4.1f), y = 3.0f + J(1.51f), z = J(4.2f);
                float l = 2.24f + R() * 3.7f;
                float ry = 0.27f + R() * 0.24f;
                float rz = 0.57f + R() * 1.51f;
                sc.puff(x, y, z, l, ry, rz, 0.095f);
                sc.puff(x - l * 0.64f, y - 0.04f, z, l * 0.62f, 0.24f, 0.6f, 0.095f);
            }
            break;
        }
        case 3:  // lenticular
        {
            int layers = 4 + (int)std::floor(2.0f * R());
            float shift = J(0.62f);
            for (int i = 0; i < layers; ++i)
            {
                float t = (float)i / (float)(layers - 1);
                float r = 4.2f - t * 1.17f + 0.79f * std::sin(t * 4.64f) + J(0.31f);
                float y = 1.02f + 2.41f * t;
                float x = shift * (i - 1) + J(0.28f);
                float gy = J(0.24f);
                sc.puff(x, y, gy, r, 0.25f + (1.0f - t) * 0.16f, r * 0.67f, 0.095f);
                float gz = J(0.15f);
                sc.puff(x + 0.12f, y - 0.12f, gz, r * 0.84f, 0.21f, r * 0.56f, 0.095f);
            }
            break;
        }
        case 4:  // mammatus
        {
            sc.puff(0.0f, 4.23f, 1.44f, 8.82f, 1.10f, 7.42f, 0.095f);
            for (int j = -3; j <= 6; ++j)
            {
                for (int i = -5; i <= 5; ++i)
                {
                    float x = 1.57f * ((float)i + 0.5f * (float)(j & 1)) + J(0.34f);
                    float z = (float)j * 1.42f + J(0.39f);
                    float dist = std::sqrt(x * 0.93f * x * 0.93f + (z - 1.7f) * (z - 1.7f));
                    float limit = 7.95f + J(0.8f);
                    if (dist > limit) continue;
                    float r = 0.70f + R() * 0.4f;
                    float h = 1.17f + R() * 1.09f + 0.18f * std::sin(i * 0.9f + j * 0.64f);
                    float py = 3.29f + J(0.23f);
                    sc.puff(x, py, z, r, h, r * 0.96f, 0.14f);
                    if (R() < 0.32f)
                        sc.puff(x + 0.57f, 3.18f, z - 0.51f, r * 0.58f, h * 0.78f, r * 0.52f, 0.15f);
                }
            }
            break;
        }
        case 5:  // stratocumulus
        {
            for (int i = -5; i <= 5; ++i)
            {
                for (int j = -6; j <= 6; ++j)
                {
                    if (R() < 0.21f) continue;
                    float x = (float)i * 2.12f + J(0.73f);
                    float z = (float)j * 1.86f + 0.48f * std::sin(x * 0.92f + j * 0.8f) + J(0.23f);
                    float r = 0.66f + R() * 0.84f;
                    float py = 0.83f + J(0.13f);
                    sc.puff(x, py, z, 1.36f * r, 0.54f * r, 0.75f * r, 0.14f);
                    float py2 = 0.94f + J(0.24f);
                    sc.puff(x - 0.63f, py2, z + 0.16f, r, 0.47f * r, 0.57f * r, 0.095f);
                }
            }
            break;
        }
        case 6:  // supercell
        {
            sc.puff(-0.53f, 3.7f, 0.0f, 3.9f, 3.0f, 3.7f, 0.095f);
            sc.puff(0.24f, 6.3f, 0.34f, 8.64f, 1.45f, 6.23f, 0.095f);
            sc.puff(-1.21f, 1.23f, -0.6f, 2.07f, 1.14f, 1.86f, 0.095f);
            for (int i = 0; i < 90; ++i)
            {
                float ang = i * 0.37f;
                float h = 0.5f + R() * 5.32f;
                float w = 1.19f + h * 0.9f + J(0.43f);
                float b = 0.51f + R() * 1.04f;
                sc.puff(-1.0f + h * 0.22f + std::cos(ang) * w, h, std::sin(ang) * w * 0.83f,
                        b * 1.36f, b * 0.53f, b * 1.23f, 0.12f);
            }
            for (int i = 0; i < 22; ++i)
            {
                float ang = i * 0.22f;
                float py = 1.15f + J(0.43f);
                float ry = 0.46f + R() * 0.51f;
                sc.puff(-0.48f + 2.97f * std::cos(ang), py, 2.67f * std::sin(ang),
                        0.77f, ry, 0.81f, 0.095f);
            }
            break;
        }
        case 7:  // sea of clouds
        {
            for (int i = 0; i < 138; ++i)
            {
                float x = J(12.0f), z = J(12.0f);
                float r = 0.34f + R() * 1.42f;
                float rr = R();
                float h = 0.52f + rr * rr * rr * 1.74f;
                sc.puff(x, 1.05f, z, r, h, r, 0.21f);
                sc.puff(x + 0.59f, 1.08f + h * 0.35f, z + 0.34f, r * 0.61f, h * 0.59f, r * 0.6f, 0.095f);
            }
            break;
        }
        case 8:  // stratus deck (flat overcast, rendered with the blanket kind 5)
        default:
        {
            for (int i = -6; i <= 6; ++i)
            {
                for (int j = -6; j <= 6; ++j)
                {
                    if (R() < 0.08f) continue;
                    float x = i * 2.4f + J(0.8f);
                    float z = j * 2.2f + 0.5f * std::sin(x * 0.6f) + J(0.4f);
                    float r = 1.2f + R() * 0.9f;
                    sc.puff(x, 0.72f + J(0.1f), z, r * 1.8f, 0.32f * r, r * 1.25f, 0.15f);
                }
            }
            break;
        }
        }
    }

    void generateFieldMips(std::vector<CloudFormFieldLevel>& levels)
    {
        while (true)
        {
            const CloudFormFieldLevel& prev = levels.back();
            if (prev.width <= 1 && prev.height <= 1 && prev.depth <= 1) break;
            CloudFormFieldLevel next;
            next.width = std::max(1, prev.width / 2);
            next.height = std::max(1, prev.height / 2);
            next.depth = std::max(1, prev.depth / 2);
            next.data.resize((size_t)next.width * next.height * next.depth * 2);
            for (int z = 0; z < next.depth; ++z)
            {
                for (int y = 0; y < next.height; ++y)
                {
                    for (int x = 0; x < next.width; ++x)
                    {
                        float sum[2] = { 0.0f, 0.0f }; int count = 0;
                        for (int dz = 0; dz < 2; ++dz)
                        for (int dy = 0; dy < 2; ++dy)
                        for (int dx = 0; dx < 2; ++dx)
                        {
                            int sx = std::min(prev.width - 1, x * 2 + dx);
                            int sy = std::min(prev.height - 1, y * 2 + dy);
                            int sz = std::min(prev.depth - 1, z * 2 + dz);
                            const unsigned char* src = prev.data.data() +
                                (((size_t)sz * prev.height + sy) * prev.width + sx) * 2;
                            sum[0] += src[0]; sum[1] += src[1]; ++count;
                        }
                        unsigned char* dst = next.data.data() +
                            (((size_t)z * next.height + y) * next.width + x) * 2;
                        for (int c = 0; c < 2; ++c)
                            dst[c] = (unsigned char)clampf(sum[c] / count + 0.5f, 0.0f, 255.0f);
                    }
                }
            }
            levels.push_back(next);
        }
    }

    void generateLightMips(std::vector<CloudFormLightLevel>& levels)
    {
        while (true)
        {
            const CloudFormLightLevel& prev = levels.back();
            if (prev.width <= 1 && prev.height <= 1 && prev.depth <= 1) break;
            CloudFormLightLevel next;
            next.width = std::max(1, prev.width / 2);
            next.height = std::max(1, prev.height / 2);
            next.depth = std::max(1, prev.depth / 2);
            next.data.resize((size_t)next.width * next.height * next.depth * 4);
            for (int z = 0; z < next.depth; ++z)
            {
                for (int y = 0; y < next.height; ++y)
                {
                    for (int x = 0; x < next.width; ++x)
                    {
                        float sum[4] = { 0.0f, 0.0f, 0.0f, 0.0f }; int count = 0;
                        for (int dz = 0; dz < 2; ++dz)
                        for (int dy = 0; dy < 2; ++dy)
                        for (int dx = 0; dx < 2; ++dx)
                        {
                            int sx = std::min(prev.width - 1, x * 2 + dx);
                            int sy = std::min(prev.height - 1, y * 2 + dy);
                            int sz = std::min(prev.depth - 1, z * 2 + dz);
                            const unsigned char* src = prev.data.data() +
                                (((size_t)sz * prev.height + sy) * prev.width + sx) * 4;
                            for (int c = 0; c < 4; ++c) sum[c] += src[c];
                            ++count;
                        }
                        unsigned char* dst = next.data.data() +
                            (((size_t)z * next.height + y) * next.width + x) * 4;
                        for (int c = 0; c < 4; ++c)
                            dst[c] = (unsigned char)clampf(sum[c] / count + 0.5f, 0.0f, 255.0f);
                    }
                }
            }
            levels.push_back(next);
        }
    }

    // Sample the G channel (density mask) of a field mip level.
    float sampleFieldDensity(const CloudFormFieldLevel& level, float u, float v, float w, bool mirrorXZ)
    {
        if (mirrorXZ) { u = mirrorCoord(u); w = mirrorCoord(w); }
        int W = level.width, H = level.height, D = level.depth;
        float x = u * W - 0.5f, y = v * H - 0.5f, z = w * D - 0.5f;
        int ix = (int)std::floor(x), iy = (int)std::floor(y), iz = (int)std::floor(z);
        float fx = x - ix, fy = y - iy, fz = z - iz;
        int ix0 = wrapIndex(ix, W, false), ix1 = wrapIndex(ix + 1, W, false);
        int iy0 = wrapIndex(iy, H, false), iy1 = wrapIndex(iy + 1, H, false);
        int iz0 = wrapIndex(iz, D, false), iz1 = wrapIndex(iz + 1, D, false);
        const unsigned char* d = level.data.data();
        auto at = [&](int px, int py, int pz) -> float
        { return (float)d[(((size_t)pz * H + py) * W + px) * 2 + 1] / 255.0f; };
        float v000 = at(ix0, iy0, iz0), v100 = at(ix1, iy0, iz0);
        float v010 = at(ix0, iy1, iz0), v110 = at(ix1, iy1, iz0);
        float v001 = at(ix0, iy0, iz1), v101 = at(ix1, iy0, iz1);
        float v011 = at(ix0, iy1, iz1), v111 = at(ix1, iy1, iz1);
        float v00 = mixf(v000, v100, fx), v10 = mixf(v010, v110, fx);
        float v01 = mixf(v001, v101, fx), v11 = mixf(v011, v111, fx);
        return mixf(mixf(v00, v10, fy), mixf(v01, v11, fy), fz);
    }

    float densityAtLod(const std::vector<CloudFormFieldLevel>& levels,
                       float u, float v, float w, float lod, bool mirrorXZ)
    {
        int maxLevel = (int)levels.size() - 1;
        float l = clampf(lod, 0.0f, (float)maxLevel);
        int l0 = (int)std::floor(l);
        int l1 = std::min(l0 + 1, maxLevel);
        float t = l - (float)l0;
        float d0 = sampleFieldDensity(levels[l0], u, v, w, mirrorXZ);
        if (l1 == l0) return d0;
        float d1 = sampleFieldDensity(levels[l1], u, v, w, mirrorXZ);
        return mixf(d0, d1, t);
    }
}

namespace osgVerse
{
    CloudFormDesc::CloudFormDesc()
    :   kind(0), recipe(0), center(2.0f), extinction(36.0f), erosion(1.38f),
        distance(9.27f), pitch(0.035f), fov(40.5f), name("Cumulus")
    {
        span[0] = 11.6f; span[1] = 7.5f; span[2] = 11.6f;
        focus[0] = 0.17f; focus[1] = 1.94f; focus[2] = 0.0f;
    }

    CloudFormDesc getCloudFormDesc(int type)
    {
        CloudFormDesc d;
        switch (type)
        {
        case 0:  // Stratus (flat blanket rendered with the stratocumulus kind)
            d.kind = 5; d.recipe = 8; d.span[0] = 30.0f; d.span[1] = 3.6f; d.span[2] = 30.0f;
            d.center = 0.9f; d.extinction = 18.0f; d.erosion = 1.4f;
            d.focus[0] = 0.0f; d.focus[1] = 1.0f; d.focus[2] = 0.0f;
            d.distance = 16.0f; d.pitch = 0.12f; d.fov = 46.0f; d.name = "Stratus"; break;
        case 1:  // Stratocumulus
            d.kind = 5; d.recipe = 5; d.span[0] = 21.0f; d.span[1] = 6.0f; d.span[2] = 21.0f;
            d.center = 1.1f; d.extinction = 20.0f; d.erosion = 1.38f;
            d.focus[0] = 0.0f; d.focus[1] = 1.25f; d.focus[2] = 0.0f;
            d.distance = 7.6f; d.pitch = -0.39f; d.fov = 51.0f; d.name = "Stratocumulus"; break;
        case 2:  // Cumulus (default preset)
            d.kind = 0; d.recipe = 0; d.span[0] = 11.6f; d.span[1] = 7.5f; d.span[2] = 11.6f;
            d.center = 2.0f; d.extinction = 36.0f; d.erosion = 1.38f;
            d.focus[0] = 0.17f; d.focus[1] = 1.94f; d.focus[2] = 0.0f;
            d.distance = 9.27f; d.pitch = 0.035f; d.fov = 40.5f; d.name = "Cumulus"; break;
        case 3:  // Cumulonimbus
            d.kind = 1; d.recipe = 1; d.span[0] = 21.0f; d.span[1] = 14.0f; d.span[2] = 17.0f;
            d.center = 5.0f; d.extinction = 24.0f; d.erosion = 1.38f;
            d.focus[0] = -0.35f; d.focus[1] = 5.18f; d.focus[2] = 0.0f;
            d.distance = 20.0f; d.pitch = 0.025f; d.fov = 40.0f; d.name = "Cumulonimbus"; break;
        case 4:  // Cirrus
            d.kind = 2; d.recipe = 2; d.span[0] = 24.0f; d.span[1] = 9.0f; d.span[2] = 17.0f;
            d.center = 3.0f; d.extinction = 2.25f; d.erosion = 1.38f;
            d.focus[0] = 0.0f; d.focus[1] = 2.86f; d.focus[2] = 0.0f;
            d.distance = 13.1f; d.pitch = 0.25f; d.fov = 42.0f; d.name = "Cirrus"; break;
        case 5:  // Lenticular
            d.kind = 3; d.recipe = 3; d.span[0] = 16.0f; d.span[1] = 8.0f; d.span[2] = 12.0f;
            d.center = 2.0f; d.extinction = 19.0f; d.erosion = 1.38f;
            d.focus[0] = 0.0f; d.focus[1] = 2.12f; d.focus[2] = 0.0f;
            d.distance = 11.5f; d.pitch = 0.16f; d.fov = 36.0f; d.name = "Lenticular"; break;
        case 6:  // Mammatus
            d.kind = 4; d.recipe = 4; d.span[0] = 21.0f; d.span[1] = 9.0f; d.span[2] = 21.0f;
            d.center = 2.2f; d.extinction = 19.0f; d.erosion = 1.38f;
            d.focus[0] = 0.0f; d.focus[1] = 2.13f; d.focus[2] = -1.97f;
            d.distance = 6.45f; d.pitch = 0.48f; d.fov = 59.0f; d.name = "Mammatus"; break;
        case 7:  // Supercell
            d.kind = 6; d.recipe = 6; d.span[0] = 23.0f; d.span[1] = 12.0f; d.span[2] = 21.0f;
            d.center = 3.3f; d.extinction = 27.0f; d.erosion = 1.38f;
            d.focus[0] = 0.0f; d.focus[1] = 3.85f; d.focus[2] = 0.0f;
            d.distance = 17.1f; d.pitch = 0.079f; d.fov = 42.0f; d.name = "Supercell"; break;
        case 8:  // Sea of clouds
            d.kind = 7; d.recipe = 7; d.span[0] = 24.0f; d.span[1] = 7.0f; d.span[2] = 24.0f;
            d.center = 1.3f; d.extinction = 21.0f; d.erosion = 1.38f;
            d.focus[0] = 0.0f; d.focus[1] = 1.94f; d.focus[2] = 0.0f;
            d.distance = 6.9f; d.pitch = -0.17f; d.fov = 50.0f; d.name = "SeaOfClouds"; break;
        default:
            break;
        }
        return d;
    }

    void getCloudFormFieldSize(int quality, int& width, int& height, int& depth)
    {
        switch (quality)
        {
        case 0: width = 96; height = 68; depth = 96; break;
        case 1: width = 128; height = 90; depth = 128; break;
        default: width = 160; height = 112; depth = 160; break;
        }
    }

    void getCloudFormLightSize(int quality, int& width, int& height, int& depth)
    {
        switch (quality)
        {
        case 0: width = 48; height = 36; depth = 48; break;
        case 1: width = 64; height = 48; depth = 64; break;
        default: width = 96; height = 72; depth = 96; break;
        }
    }

    void generateCloudFormCellNoise(CloudFormCellNoise& noise, int size)
    {
        noise.size = size;
        noise.data.assign((size_t)size * size * size * 4, 0);
        uint32_t seed = 773134u;
        auto rnd = [&]() -> float
        {
            seed = 1664525u * seed + 1013904223u;
            return (float)((double)seed / 4294967296.0);
        };
        const int fSizes[4] = { 4, 8, 16, 32 };
        const int wSizes[3] = { 5, 11, 23 };
        Lattice1 f[4]; Lattice3 w[3];
        for (int i = 0; i < 4; ++i)
        {
            f[i].n = fSizes[i]; f[i].a.resize((size_t)fSizes[i] * fSizes[i] * fSizes[i]);
            for (size_t k = 0; k < f[i].a.size(); ++k) f[i].a[k] = rnd();
        }
        for (int i = 0; i < 3; ++i)
        {
            w[i].n = wSizes[i]; w[i].a.resize((size_t)wSizes[i] * wSizes[i] * wSizes[i] * 3);
            for (size_t k = 0; k < w[i].a.size(); ++k) w[i].a[k] = rnd();
        }

        parallelFor(size, [&](int z0, int z1)
        {
            for (int z = z0; z < z1; ++z)
            {
                for (int y = 0; y < size; ++y)
                {
                    for (int x = 0; x < size; ++x)
                    {
                        float q = (x + 0.5f) / size, r = (y + 0.5f) / size, s = (z + 0.5f) / size;
                        float perlin = 0.58f * f[0].value(q, r, s) + 0.25f * f[1].value(q, r, s) +
                                       0.12f * f[2].value(q, r, s) + 0.05f * f[3].value(q, r, s);
                        unsigned char* dst = noise.data.data() +
                            (((size_t)z * size + y) * size + x) * 4;
                        dst[0] = (unsigned char)clampf(perlin * 255.0f + 0.5f, 0.0f, 255.0f);
                        for (int c = 0; c < 3; ++c)
                            dst[c + 1] = (unsigned char)clampf(w[c].worley(q, r, s) * 255.0f + 0.5f,
                                                               0.0f, 255.0f);
                    }
                }
            }
        });
    }

    void bakeCloudFormScaffold(unsigned int seed, const CloudFormDesc& desc,
                               CloudFormVolume& out)
    {
        buildScaffold(seed, desc, out);
    }

    void bakeCloudFormField(const CloudFormVolume& form, const CloudFormCellNoise& cells,
                            const CloudFormDesc& desc, float erosion,
                            int width, int height, int depth,
                            std::vector<CloudFormFieldLevel>& out)
    {
        FormSampler sampler;
        sampler.form = &form; sampler.cells = &cells;
        sampler.span[0] = desc.span[0]; sampler.span[1] = desc.span[1]; sampler.span[2] = desc.span[2];
        sampler.origin[0] = 0.0f; sampler.origin[1] = desc.center; sampler.origin[2] = 0.0f;
        sampler.offset[0] = form.offset[0]; sampler.offset[1] = form.offset[1];
        sampler.offset[2] = form.offset[2];
        sampler.kind = desc.kind; sampler.erosion = erosion;
        const bool blanket = (desc.kind == 5 || desc.kind == 7);

        CloudFormFieldLevel base;
        base.width = width; base.height = height; base.depth = depth;
        base.data.resize((size_t)width * height * depth * 2);
        parallelFor(depth, [&](int z0, int z1)
        {
            for (int z = z0; z < z1; ++z)
            {
                float w = (z + 0.5f) / depth;
                for (int y = 0; y < height; ++y)
                {
                    float v = (y + 0.5f) / height;
                    for (int x = 0; x < width; ++x)
                    {
                        float u = (x + 0.5f) / width;
                        F3 p((u - 0.5f) * sampler.span[0] + sampler.origin[0],
                             (v - 0.5f) * sampler.span[1] + sampler.origin[1],
                             (w - 0.5f) * sampler.span[2] + sampler.origin[2]);
                        float f = sampler.structure(p);
                        float ex = std::fabs(u - 0.5f), ey = std::fabs(v - 0.5f), ez = std::fabs(w - 0.5f);
                        float wall = blanket ? ey : std::max(ex, std::max(ey, ez));
                        f = mixf(f, -0.5f, smoothstepf(0.456f, 0.498f, wall));
                        float rVal = sat(f + 0.5f), gVal = sampler.mask(f);
                        unsigned char* dst = base.data.data() +
                            (((size_t)z * height + y) * width + x) * 2;
                        dst[0] = (unsigned char)(rVal * 255.0f + 0.5f);
                        dst[1] = (unsigned char)(gVal * 255.0f + 0.5f);
                    }
                }
            }
        });
        out.clear();
        out.push_back(base);
        generateFieldMips(out);
    }

    void bakeCloudFormLight(const std::vector<CloudFormFieldLevel>& fieldLevels,
                            const CloudFormDesc& desc, float erosion, float extinction,
                            const float sunDir[3], int width, int height, int depth,
                            std::vector<CloudFormLightLevel>& out)
    {
        (void)erosion;
        const bool blanket = (desc.kind == 5 || desc.kind == 7);
        const float spanX = desc.span[0], spanY = desc.span[1], spanZ = desc.span[2];
        const float ext = std::max(0.0f, extinction);
        float sunX = sunDir[0], sunY = sunDir[1], sunZ = sunDir[2];
        float sunLen = std::sqrt(sunX * sunX + sunY * sunY + sunZ * sunZ);
        if (sunLen > 1e-6f) { sunX /= sunLen; sunY /= sunLen; sunZ /= sunLen; }
        else { sunX = 0.0f; sunY = 1.0f; sunZ = 0.0f; }
        const float dirX = sunX / spanX, dirY = sunY / spanY, dirZ = sunZ / spanZ;
        const float upX = 0.0f, upY = 1.0f / spanY, upZ = 0.0f;
        float sideX = sunX, sideY = 0.001f, sideZ = sunZ;
        float sideLen = std::sqrt(sideX * sideX + sideY * sideY + sideZ * sideZ);
        sideX = sideX / sideLen / spanX; sideY = sideY / sideLen / spanY; sideZ = sideZ / sideLen / spanZ;

        out.clear();
        CloudFormLightLevel base;
        base.width = width; base.height = height; base.depth = depth;
        base.data.resize((size_t)width * height * depth * 4);

        parallelFor(depth, [&](int z0, int z1)
        {
            for (int z = z0; z < z1; ++z)
            {
                float w = (z + 0.5f) / depth;
                for (int y = 0; y < height; ++y)
                {
                    float v = (y + 0.5f) / height;
                    for (int x = 0; x < width; ++x)
                    {
                        float u = (x + 0.5f) / width;
                        // from bake.glsl sampleVolume()
                        float vx = u, vy = v, vz = w;
                        float tau = 0.0f, s = 0.063f;
                        for (int i = 0; i < 15; ++i)
                        {
                            float lod = std::max(0.0f, (float)i * 0.28f - 0.8f);
                            float qx = vx + dirX * (0.49f * s);
                            float qy = vy + dirY * (0.49f * s);
                            float qz = vz + dirZ * (0.49f * s);
                            tau += s * densityAtLod(fieldLevels, qx, qy, qz, lod, blanket);
                            if (tau * ext > 85.0f) break;
                            vx += dirX * s; vy += dirY * s; vz += dirZ * s;
                            s *= 1.304f;
                        }
                        tau *= ext;

                        float cover =
                            0.31f * densityAtLod(fieldLevels, vx + upX * 0.11f, vy + upY * 0.11f, vz + upZ * 0.11f, 1.0f, blanket) +
                            0.30f * densityAtLod(fieldLevels, vx + upX * 0.32f, vy + upY * 0.32f, vz + upZ * 0.32f, 2.0f, blanket) +
                            0.23f * densityAtLod(fieldLevels, vx + upX * 0.74f, vy + upY * 0.74f, vz + upZ * 0.74f, 3.0f, blanket) +
                            0.16f * densityAtLod(fieldLevels, vx + upX * 1.54f, vy + upY * 1.54f, vz + upZ * 1.54f, 4.0f, blanket);
                        float openSky = std::exp(-3.8f * cover);
                        float mass = densityAtLod(fieldLevels, vx, vy, vz, 1.0f, blanket);
                        float reflected = mass * (std::exp(-0.21f * tau) * 0.67f + 0.33f * std::exp(-0.047f * tau));

                        float lower =
                            0.26f * densityAtLod(fieldLevels, vx - upX * 0.12f, vy - upY * 0.12f, vz - upZ * 0.12f, 1.0f, blanket) +
                            0.28f * densityAtLod(fieldLevels, vx - upX * 0.29f, vy - upY * 0.29f, vz - upZ * 0.29f, 2.0f, blanket) +
                            0.24f * densityAtLod(fieldLevels, vx + sideX * 0.38f - upX * 0.16f, vy + sideY * 0.38f - upY * 0.16f, vz + sideZ * 0.38f - upZ * 0.16f, 2.0f, blanket) +
                            0.22f * densityAtLod(fieldLevels, vx + sideX * 0.89f - upX * 0.30f, vy + sideY * 0.89f - upY * 0.30f, vz + sideZ * 0.89f - upZ * 0.30f, 3.0f, blanket);

                        float outR = 1.0f / (1.0f + 0.24f * tau);
                        float outG = openSky;
                        float outB = reflected;
                        float outA = std::exp(-4.15f * lower);
                        unsigned char* dst = base.data.data() +
                            (((size_t)z * height + y) * width + x) * 4;
                        dst[0] = (unsigned char)clampf(outR * 255.0f + 0.5f, 0.0f, 255.0f);
                        dst[1] = (unsigned char)clampf(outG * 255.0f + 0.5f, 0.0f, 255.0f);
                        dst[2] = (unsigned char)clampf(outB * 255.0f + 0.5f, 0.0f, 255.0f);
                        dst[3] = (unsigned char)clampf(outA * 255.0f + 0.5f, 0.0f, 255.0f);
                    }
                }
            }
        });
        out.push_back(base);
        generateLightMips(out);
    }
}
