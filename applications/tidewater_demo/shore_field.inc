// Shore wave field: arrival time and propagation direction for the surf zone.
//
// This is a straight port of the reference project's src/world/ShoreField.js, which solves the
// eikonal equation |grad T| = 1 / c(x) with the Fast Marching Method on a 512^2 grid over the
// island, c = sqrt(g * depth) being the shallow-water phase speed. Sources are the domain borders,
// initialised with a plane wave travelling along the swell direction, so the fronts refract around
// the headlands and line up with the depth contours as they come in -- which is the difference
// between waves that peel along a real beach and waves that march in parallel rows.
//
// The 512^2 result is uploaded as one RGBA32F texture:
//   r = arrival time T (s), gb = propagation direction * exposure (length = exposure 0..1),
//   a = arrival time at the nearest shoreline (extended onto land, for swash timing)
// The water shader phase-advances this field with the panel's period, so every breaking crest,
// foam band and swash excursion in the scene comes out of these four floats.

#ifndef TW_SHORE_FIELD_INC
#define TW_SHORE_FIELD_INC

#include <osg/Image>
#include <osg/Texture2D>
#include <cmath>
#include <vector>

namespace twShoreField
{
static const int RES = 512;
static const float GRAVITY = 9.81f;
// The swell that drives the field. Fixed, exactly like the reference: the sea state sliders move
// the local wind waves and the surf, not the direction the ocean swell arrives from.
static const float SWELL_X = 0.0f, SWELL_Z = -1.0f;

static float g_min = -1024.0f;
static float g_size = 2048.0f;
static osg::ref_ptr<osg::Texture2D> g_tex;
// P9: the field is also kept on the CPU. The breakers' crest finder (Breakers.js marches every
// station's transect through the surf zone on the GPU) runs here on the CPU instead, so the same
// arrival times / directions the water shader reads have to be readable without a readback.
static std::vector<float> g_data;   // RES*RES*4: r = T, gb = dir*exposure, a = Tshore

// Binary min-heap keyed by arrival time. The reference uses the same structure; a std::priority
// queue of pairs would do, but the FMM pushes several times per node and this stays allocation-free.
struct MinHeap
{
    std::vector<float> keys;
    std::vector<int> vals;
    int size;
    void init(int cap) { keys.assign(cap, 0.0f); vals.assign(cap, 0); size = 0; }
    void push(float k, int v)
    {
        int i = size++;
        while (i > 0)
        {
            const int p = (i - 1) >> 1;
            if (keys[p] <= k) break;
            keys[i] = keys[p]; vals[i] = vals[p];
            i = p;
        }
        keys[i] = k; vals[i] = v;
    }
    int pop()
    {
        const int top = vals[0];
        --size;
        const float k = keys[size];
        const int v = vals[size];
        int i = 0;
        for (;;)
        {
            int c = 2 * i + 1;
            if (c >= size) break;
            if (c + 1 < size && keys[c + 1] < keys[c]) ++c;
            if (keys[c] >= k) break;
            keys[i] = keys[c]; vals[i] = vals[c];
            i = c;
        }
        keys[i] = k; vals[i] = v;
        return top;
    }
};

static void build(float mapMin, float mapSize)
{
    g_min = mapMin;
    g_size = mapSize;
    const int res = RES;
    const int N = res * res;
    const float h = mapSize / res;

    // --- wave speed from the bathymetry -----------------------------------------------------
    std::vector<float> speed(N, 0.0f);
    for (int j = 0; j < res; ++j)
    {
        const float z = mapMin + (j + 0.5f) * h;
        for (int i = 0; i < res; ++i)
        {
            const float x = mapMin + (i + 0.5f) * h;
            const float d = -islandHeight(x, z);            // metres of water, sea level = 0
            // 25 m cap: past that the phase speed stops growing, which keeps the offshore arrival
            // times from spreading into a fan that the 512 grid cannot resolve.
            speed[j * res + i] = (d > 0.0f) ? std::sqrt(GRAVITY * std::min(std::max(d, 0.25f), 25.0f))
                                            : 0.0f;
        }
    }

    // --- Fast Marching ---------------------------------------------------------------------
    std::vector<float> T(N, 1e30f);
    std::vector<unsigned char> state(N, 0);   // 0 far, 1 trial, 2 known
    MinHeap heap;
    heap.init(N * 4);

    const float c0 = std::sqrt(GRAVITY * 25.0f);
    for (int j = 0; j < res; ++j)
        for (int i = 0; i < res; ++i)
        {
            if (i != 0 && j != 0 && i != res - 1 && j != res - 1) continue;
            const int k = j * res + i;
            if (speed[k] <= 0.0f) continue;
            const float x = mapMin + (i + 0.5f) * h, z = mapMin + (j + 0.5f) * h;
            T[k] = (x * SWELL_X + z * SWELL_Z) / c0 + mapSize;   // offset keeps T positive
            state[k] = 1;
            heap.push(T[k], k);
        }

    auto solve = [&](int i, int j) -> float
    {
        const int k = j * res + i;
        const float c = speed[k];
        if (c <= 0.0f) return 1e30f;
        const float f = h / c;
        const float tx = std::min((i > 0 && state[k - 1] == 2) ? T[k - 1] : 1e30f,
                                  (i < res - 1 && state[k + 1] == 2) ? T[k + 1] : 1e30f);
        const float tz = std::min((j > 0 && state[k - res] == 2) ? T[k - res] : 1e30f,
                                  (j < res - 1 && state[k + res] == 2) ? T[k + res] : 1e30f);
        const float a = std::min(tx, tz), b = std::max(tx, tz);
        if (b >= 1e29f) return (a >= 1e29f) ? 1e30f : a + f;
        if (b - a >= f) return a + f;
        return 0.5f * (a + b + std::sqrt(std::max(2.0f * f * f - (a - b) * (a - b), 0.0f)));
    };

    while (heap.size > 0)
    {
        const int k = heap.pop();
        if (state[k] == 2) continue;
        state[k] = 2;
        const int i = k % res, j = k / res;
        static const int di[4] = { -1, 1, 0, 0 };
        static const int dj[4] = { 0, 0, -1, 1 };
        for (int n = 0; n < 4; ++n)
        {
            const int ni = i + di[n], nj = j + dj[n];
            if (ni < 0 || nj < 0 || ni >= res || nj >= res) continue;
            const int nk = nj * res + ni;
            if (state[nk] == 2 || speed[nk] <= 0.0f) continue;
            const float t = solve(ni, nj);
            if (t < T[nk]) { T[nk] = t; state[nk] = 1; heap.push(t, nk); }
        }
    }

    // --- extend a field onto land ---------------------------------------------------------
    // One ring of cells per pass, each pass reading only the previous one. Filling in place while
    // scanning would let values from the far side of the island sweep across the land in a single
    // pass and the swash would run up the wrong beach.
    auto extend = [&](std::vector<float>& F, int passes, float inc)
    {
        std::vector<float> prev(N);
        for (int pass = 0; pass < passes; ++pass)
        {
            prev = F;
            bool changed = false;
            for (int j = 0; j < res; ++j)
                for (int i = 0; i < res; ++i)
                {
                    const int k = j * res + i;
                    if (F[k] < 1e29f) continue;
                    float s = 0.0f; int n = 0;
                    if (i > 0 && prev[k - 1] < 1e29f) { s += prev[k - 1]; ++n; }
                    if (i < res - 1 && prev[k + 1] < 1e29f) { s += prev[k + 1]; ++n; }
                    if (j > 0 && prev[k - res] < 1e29f) { s += prev[k - res]; ++n; }
                    if (j < res - 1 && prev[k + res] < 1e29f) { s += prev[k + res]; ++n; }
                    if (n > 0) { F[k] = s / n + inc; changed = true; }
                }
            if (!changed) break;
        }
    };

    std::vector<float> Tshore = T;
    extend(Tshore, 40, 0.0f);              // swash timing: the bore's arrival at the beach
    std::vector<float> Tfilled = T;
    extend(Tfilled, 24, h / 1.5f);         // phase continues (slowly) up the sand

    // Three smoothing passes, or the first-order FMM kinks show up as straight creases in the
    // crest lines where the front turns a corner.
    std::vector<float> Ts = Tfilled, tmp(N);
    for (int it = 0; it < 3; ++it)
    {
        for (int j = 0; j < res; ++j)
            for (int i = 0; i < res; ++i)
            {
                const int k = j * res + i;
                if (Ts[k] >= 1e29f) { tmp[k] = Ts[k]; continue; }
                float s = Ts[k] * 4.0f, w = 4.0f;
                if (i > 0 && Ts[k - 1] < 1e29f) { s += Ts[k - 1]; w += 1.0f; }
                if (i < res - 1 && Ts[k + 1] < 1e29f) { s += Ts[k + 1]; w += 1.0f; }
                if (j > 0 && Ts[k - res] < 1e29f) { s += Ts[k - res]; w += 1.0f; }
                if (j < res - 1 && Ts[k + res] < 1e29f) { s += Ts[k + res]; w += 1.0f; }
                tmp[k] = s / w;
            }
        Ts.swap(tmp);
    }

    // --- directions, exposure, texture -----------------------------------------------------
    osg::ref_ptr<osg::Image> image = new osg::Image;
    image->allocateImage(res, res, 1, GL_RGBA, GL_FLOAT);
    image->setInternalTextureFormat(GL_RGBA32F);
    float* out = (float*)image->data();
    const float sl = std::sqrt(SWELL_X * SWELL_X + SWELL_Z * SWELL_Z);
    float tMin = 1e30f, tMax = -1e30f;
    for (int j = 0; j < res; ++j)
        for (int i = 0; i < res; ++i)
        {
            const int k = j * res + i;
            const float t = Ts[k];
            const float tl = (i > 0) ? Ts[k - 1] : t, tr = (i < res - 1) ? Ts[k + 1] : t;
            const float td = (j > 0) ? Ts[k - res] : t, tu = (j < res - 1) ? Ts[k + res] : t;
            float gx = (tr < 1e29f && tl < 1e29f) ? (tr - tl) : 0.0f;
            float gz = (tu < 1e29f && td < 1e29f) ? (tu - td) : 0.0f;
            if (gx == 0.0f && tr < 1e29f && t < 1e29f) gx = tr - t;
            if (gz == 0.0f && tu < 1e29f && t < 1e29f) gz = tu - t;
            const float len = std::sqrt(gx * gx + gz * gz);
            const float dx = (len > 1e-9f) ? gx / len : 0.0f;
            const float dz = (len > 1e-9f) ? gz / len : 0.0f;
            // Exposure: how squarely this stretch of coast faces the incoming swell. A bay turned
            // away from it gets a fraction of the wave height, which is what stops the surf from
            // wrapping uniformly around the whole island.
            const float align = (dx * SWELL_X + dz * SWELL_Z) / sl;
            const float exposure = std::min(1.0f, std::max(0.02f, align * 1.4f + 0.1f));

            out[k * 4 + 0] = (t < 1e29f) ? t : 1e5f;
            out[k * 4 + 1] = dx * exposure;
            out[k * 4 + 2] = dz * exposure;
            out[k * 4 + 3] = (Tshore[k] < 1e29f) ? Tshore[k] : ((t < 1e29f) ? t : 1e5f);
            if (t < 1e29f) { tMin = std::min(tMin, t); tMax = std::max(tMax, t); }
        }

    g_tex = new osg::Texture2D(image.get());
    g_tex->setInternalFormat(GL_RGBA32F);
    g_tex->setSourceFormat(GL_RGBA);
    g_tex->setSourceType(GL_FLOAT);
    g_tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
    g_tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
    g_tex->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
    g_tex->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
    g_data.assign(out, out + (size_t)N * 4);

    int wet = 0;
    for (int k = 0; k < N; ++k) if (T[k] < 1e29f) ++wet;
    OSG_NOTICE << "[Tidewater] shore field " << res << "^2, " << wet << " wet cells, T "
               << tMin << " .. " << tMax << " s" << std::endl;
}

// Bilinear lookup of one field value exactly as the shader's textureLod() would sample it.
// Texture coordinates: uv = (xz - g_min) / g_size; a LINEAR sampler centres texel i on i + 0.5.
static inline void sampleCpu(float x, float y, float out4[4])
{
    const float res = (float)RES;
    const float u = (x - g_min) / g_size;
    const float v = (y - g_min) / g_size;
    float fu = u * res - 0.5f, fv = v * res - 0.5f;
    int iu = (int)std::floor(fu), iv = (int)std::floor(fv);
    const float tu = fu - (float)iu, tv = fv - (float)iv;
    const int ua = std::min(std::max(iu, 0), RES - 1), ub = std::min(std::max(iu + 1, 0), RES - 1);
    const int va = std::min(std::max(iv, 0), RES - 1), vb = std::min(std::max(iv + 1, 0), RES - 1);
    const float* d = g_data.empty() ? 0 : &g_data[0];
    // The crest finder only needs T (r) and the direction (gb); the fourth channel is the swash
    // arrival time, which the CPU never reads. Three channels instead of four is 25% of the
    // sampler's inner loop.
    for (int c = 0; c < 3; ++c)
    {
        float a = d ? d[((size_t)va * RES + ua) * 4 + c] : 0.0f;
        float b = d ? d[((size_t)va * RES + ub) * 4 + c] : 0.0f;
        float e = d ? d[((size_t)vb * RES + ua) * 4 + c] : 0.0f;
        float f = d ? d[((size_t)vb * RES + ub) * 4 + c] : 0.0f;
        out4[c] = (a * (1.0f - tu) + b * tu) * (1.0f - tv) + (e * (1.0f - tu) + f * tu) * tv;
    }
    out4[3] = 1e5f;
}

// P10: the water query needs the fourth channel too (Tshore, the bore's arrival time at the
// shoreline) to evaluate the swash sheet. Kept separate from sampleCpu -- the crest finder calls
// that one 64+ times per station, and a fourth fetch there is 25% of its inner loop.
static inline void sampleCpu4(float x, float y, float out4[4])
{
    const float res = (float)RES;
    const float u = (x - g_min) / g_size;
    const float v = (y - g_min) / g_size;
    float fu = u * res - 0.5f, fv = v * res - 0.5f;
    int iu = (int)std::floor(fu), iv = (int)std::floor(fv);
    const float tu = fu - (float)iu, tv = fv - (float)iv;
    const int ua = std::min(std::max(iu, 0), RES - 1), ub = std::min(std::max(iu + 1, 0), RES - 1);
    const int va = std::min(std::max(iv, 0), RES - 1), vb = std::min(std::max(iv + 1, 0), RES - 1);
    const float* d = g_data.empty() ? 0 : &g_data[0];
    for (int c = 0; c < 4; ++c)
    {
        float a = d ? d[((size_t)va * RES + ua) * 4 + c] : 0.0f;
        float b = d ? d[((size_t)va * RES + ub) * 4 + c] : 0.0f;
        float e = d ? d[((size_t)vb * RES + ua) * 4 + c] : 0.0f;
        float f = d ? d[((size_t)vb * RES + ub) * 4 + c] : 0.0f;
        out4[c] = (a * (1.0f - tu) + b * tu) * (1.0f - tv) + (e * (1.0f - tu) + f * tu) * tv;
    }
}
} // namespace twShoreField

#endif
