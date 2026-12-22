// ============================================================================ water query (P10)
//
// Port of the reference's src/ocean/WaterQuery.js. The reference allocates MAX_QUERIES slots on the
// GPU: slot 0 is the camera, the rest are gameplay points (swimmer, boat hull samples, floats).
// A compute kernel evaluates the SAME height module the water surface is drawn with -- the FFT
// cascades, the shore cross-section and the swash sheet -- and solves the Eulerian problem
// x0 + D(x0) = xz with a couple of fixed-point iterations, because the FFT displacement is
// Lagrangian. The result (height, nx, nz, sea floor) is read back 1-3 frames later for the CPU
// physics.
//
// This build has no compute path, so the query exists twice:
//   * `sample()` -- the CPU equivalent, reading the very arrays that were just uploaded to the GPU
//     (fft_ocean.inc keeps cas.dx/dy/dz on the CPU), plus the CPU copy of the shore arrival-time
//     field (shore_field.inc) and C++ mirrors of the GLSL shore section (breakers.inc). It is issued
//     for the player every frame, before the ocean is uploaded, exactly the one-frame latency the
//     reference's read-back has.
//   * a real GPU query pass (`createGpuProbe`, TW_WQLOG only): 64 points through the same GLSL the
//     ocean.vert uses, rendered into an 8x8 RGBA32F target and read back with glGetTexImage. The
//     acceptance table (round21/water_error.csv) is the difference between the two, i.e. proof that
//     the CPU mirror really samples the surface the shader draws.
//
// One deliberate difference from the reference: the reference samples cascade 3 at mip level 2
// (textureSampleLevel(..., 2.0)). The CPU mirror reproduces that with 4x4 box averages of level 0,
// which is what glGenerateMipmap produces.
#ifndef TW_WATER_QUERY_INC
#define TW_WATER_QUERY_INC

#include <osg/Geometry>
#include <osg/Geode>
#include <osg/Texture2D>

namespace twWaterQuery
{
static const int MAX_QUERIES = 64;
static const float SHORE_G = 9.81f;
static const float SHORE_SLOPE = 0.066f;   // shaderlib.inc SHORE_SLOPE
static const float SHORE_UP = 0.4f;
static const float SHORE_DOWN = 0.55f;
static const float SHORE_RUNUP = 1.0f;
static const float SHORE_OVERSHOOT = 1.2f;

// The frame the query is evaluated at. Set by setFrame() right after updateFftOcean(), so the CPU
// samples the same arrays/phase the GPU texture holds for this frame.
static float g_time = 0.0f;
// The shore wave phase clock: g_time + the ocean clock offset (TW_OCEAN_OFF), matching
// shaderlib.inc twShorePhase. The swash timing (runupAt) keeps g_time.
static float g_waveTime = 0.0f;
static float g_level = 0.0f;
static osg::Texture2D* g_heightTex = 0;      // R32F bathymetry, the HeightMap sampler
static const float* g_heightPtr = 0;         // its CPU copy (same values, same filtering)
static int g_heightSize = 0;
static double g_queryMs = 0.0;               // accumulated time inside sampleAt (TW_PROFLOG)
static int g_queryCount = 0;

struct QSample
{
    float height;   // water surface z (world)
    float nx, nz;   // surface normal (the reference's (h-hx)/e, 1, (h-hz)/e, normalised)
    float floor;    // sea/beach floor z at the query point
    float depth;    // height - floor
};

// ------------------------------------------------------------------ bathymetry, exactly as sampled
// The shader samples HeightMap with uv = (xz - mapCenter)/mapSize + 0.5, CLA TE, LINEAR. Doing the
// same bilinear here (instead of calling islandHeight()) keeps the CPU and the GPU looking at the
// same bed: the texture is a 1 m resample of the height field, and on a 1:11 beach a half-texel
// shift is already 5 cm of water.
static inline float heightTexel(const float* d, int size, int x, int y)
{
    x = std::min(std::max(x, 0), size - 1);
    y = std::min(std::max(y, 0), size - 1);
    return d[(size_t)y * size + x];
}

static float floorAt(float x, float y)
{
    if (!g_heightPtr || g_heightSize <= 0) return islandHeight(x, y);
    const float u = x / ISLAND_MAP_SIZE + 0.5f;     // mapCenter = 0
    const float v = y / ISLAND_MAP_SIZE + 0.5f;
    const float fx = u * (float)g_heightSize - 0.5f, fy = v * (float)g_heightSize - 0.5f;
    const int i = (int)std::floor(fx), j = (int)std::floor(fy);
    const float tx = fx - (float)i, ty = fy - (float)j;
    const float* d = g_heightPtr;
    const float a = heightTexel(d, g_heightSize, i, j), b = heightTexel(d, g_heightSize, i + 1, j);
    const float c = heightTexel(d, g_heightSize, i, j + 1);
    const float e = heightTexel(d, g_heightSize, i + 1, j + 1);
    return (a * (1.0f - tx) + b * tx) * (1.0f - ty) + (c * (1.0f - tx) + e * tx) * ty;
}

// ------------------------------------------------------------------ FFT displacement (CPU)
// One texel of cascade i at mip `lod`. dx/dy/dz are the arrays fft_ocean.inc uploaded this frame.
static inline void cascadeTexel(const FftCascade& cas, int lod, int ix, int iy, float o[3])
{
    const int N = FFT_N;
    const int m = N >> lod;                          // mip edge
    ix &= (m - 1); iy &= (m - 1);                    // REPEAT
    o[0] = o[1] = o[2] = 0.0f;
    if (lod == 0)
    {
        const size_t k = (size_t)iy * N + ix;
        o[0] = cas.dx[k]; o[1] = cas.dy[k]; o[2] = cas.dz[k];
        return;
    }
    // glGenerateMipmap is a box filter: level lod texel = mean of its 2^lod x 2^lod block of level 0.
    const int s = 1 << lod, n = s * s;
    for (int y = 0; y < s; ++y)
        for (int x = 0; x < s; ++x)
        {
            const size_t k = (size_t)(iy * s + y) * N + (ix * s + x);
            o[0] += cas.dx[k]; o[1] += cas.dy[k]; o[2] += cas.dz[k];
        }
    const float inv = 1.0f / (float)n;
    o[0] *= inv; o[1] *= inv; o[2] *= inv;
}

// OceanFFT/WaterSurface: sampleWave(i, lag) -- uv = lag / tile, LINEAR, explicit LOD.
// The reference's query uses level 0 for cascades 0..2 and level 2 for the last one.
static inline void sampleWave(int i, float x, float y, float o[3])
{
    const FftCascade& cas = g_ocean.cascades[i];
    const int lod = (i == 3) ? 2 : 0;
    const int N = FFT_N, m = N >> lod;
    const float fx = x / cas.size * (float)m - 0.5f;
    const float fy = y / cas.size * (float)m - 0.5f;
    const int ix = (int)std::floor(fx), iy = (int)std::floor(fy);
    const float tx = fx - (float)ix, ty = fy - (float)iy;
    float a[3], b[3], c[3], d[3];
    cascadeTexel(cas, lod, ix, iy, a);
    cascadeTexel(cas, lod, ix + 1, iy, b);
    cascadeTexel(cas, lod, ix, iy + 1, c);
    cascadeTexel(cas, lod, ix + 1, iy + 1, d);
    for (int k = 0; k < 3; ++k)
        o[k] = (a[k] * (1.0f - tx) + b[k] * tx) * (1.0f - ty)
             + (c[k] * (1.0f - tx) + d[k] * tx) * ty;
}

// WaterSurface.attenuationModule / ocean.vert cascadeAtten: long waves vanish in shallow water.
static inline float cascadeAtten(int i, float depth)
{
    const float size = g_ocean.cascades[i].size;
    const float d0 = std::min(40.0f, size * 0.08f);
    const float floorAmt = (i == 0) ? 0.0f : ((i == 1) ? 0.05f : ((i == 2) ? 0.25f : 0.50f));
    const float a = smoothstepf(0.0f, d0, depth);
    return floorAmt * smoothstepf(0.0f, 0.6f, depth) + (1.0f - floorAmt * smoothstepf(0.0f, 0.6f, depth)) * a;
}

// ocean.vert: displacement at the UNDISPLACED point (x, y), given the local water depth.
static inline void fftDispAt(float x, float y, float depth, float o[3])
{
    o[0] = o[1] = o[2] = 0.0f;
    for (int i = 0; i < FFT_CASCADES; ++i)
    {
        const float att = cascadeAtten(i, depth);
        if (att <= 0.0f) continue;
        float s[3];
        sampleWave(i, x, y, s);
        o[0] += s[0] * att; o[1] += s[1] * att; o[2] += s[2] * att;
    }
}

// ocean.vert: only the horizontal displacement is flattened near the shore; the crest height is
// clamped by the depth instead (a wave cannot stand much taller than ~0.75x the water under it).
static inline float hGeomOf(float dz, float depth, float& outShoal)
{
    outShoal = smoothstepf(0.0f, 2.6f, depth);
    float h = dz;
    const float crestCap = 0.05f + 0.75f * depth;
    h = std::min(std::max(h, -0.85f * depth), crestCap);
    h *= smoothstepf(0.0f, 0.55f, depth);
    return h;
}

// ------------------------------------------------------------------ shore cross-section (CPU)
// shaderlib.inc twShorePhase, but reading all four channels: the CPU copy of the shore state hands
// the crest finder only three (T, dir*exposure, -), while the swash needs the fourth (Tshore).
struct Phase4
{
    float dirx, diry, exposure, along, s, tshore;
};
static Phase4 phaseAt4(float x, float y, float time)
{
    Phase4 ph;
    float f[4];
    twShoreField::sampleCpu4(x, y, f);
    const float len = std::sqrt(f[1] * f[1] + f[2] * f[2]);
    ph.dirx = (len > 1e-5f) ? f[1] / len : 0.0f;
    ph.diry = (len > 1e-5f) ? f[2] / len : -1.0f;
    ph.exposure = std::min(1.0f, len);
    ph.along = x * (-ph.diry) + y * ph.dirx;
    ph.s = (time - f[0]) / std::max(tw_tune::g_v.wavePeriod, 0.5f) + twBreakers::wobbleFast(ph.along);
    ph.tshore = f[3];
    return ph;
}

// shaderlib.inc twShoreEvaluate, reduced to the surface displacement (foam/roller are shading only).
// The normal is not taken from the analytic section here: WaterQuery computes it from finite
// differences of the height function (e = 0.35 m), exactly like the reference's kernel.
struct ShoreParts
{
    float u, lam, dB, A, beachSlope, env;
};
static void shoreDispAt(float x, float y, float depth, float groundH, float beachSlope,
                        float outDisp[3], ShoreParts* sp = 0)
{
    outDisp[0] = outDisp[1] = outDisp[2] = 0.0f;
    if (sp) { sp->u = 0.0f; sp->lam = 0.0f; sp->dB = 0.0f; sp->A = 0.0f;
              sp->beachSlope = beachSlope; sp->env = 0.0f; }
    float env = smoothstepf(26.0f, 13.0f, depth) * smoothstepf(-0.25f, 0.05f, depth);
    if (env <= 0.0f) return;
    const Phase4 ph = phaseAt4(x, y, g_waveTime);
    env *= std::min(std::max(ph.exposure * 1.4f, 0.0f), 1.0f);
    if (env <= 0.0f) return;

    const float d = depth;
    const float c = std::sqrt(std::min(std::max(d, 0.3f), 25.0f) * SHORE_G);
    const float lam = c * std::max(tw_tune::g_v.wavePeriod, 0.5f);
    const float m = std::floor(ph.s + 0.5f);
    const float u = ph.s - m;
    const float A0 = twBreakers::waveAmp(m, ph.along);
    const float An = twBreakers::waveAmp(m + (u >= 0.0f ? 1.0f : -1.0f), ph.along);
    const float A = A0 + (An - A0) * (smoothstepf(0.32f, 0.5f, std::fabs(u)) * 0.5f);
    const float dB = std::min(std::max(d + (-u * lam) * beachSlope, 0.02f), 30.0f);
    const twBreakers::BreakP P = twBreakers::breakParams(A, dB);
    float rx = 0.0f, ry = 0.0f;
    twBreakers::profile(u, lam, P, rx, ry);
    outDisp[0] = ph.dirx * rx * env;
    outDisp[1] = ph.diry * rx * env;
    outDisp[2] = ry * env;
    if (sp) { sp->u = u; sp->lam = lam; sp->dB = dB; sp->A = A; sp->env = env; }
}

// shaderlib.inc twShoreRunup R struct
struct Runup
{
    float tau, Rt, inland, RhMax, su, sb;
    bool isUp;
};
static Runup runupAt(float tShore, float exposure, float along, float groundH)
{
    Runup r;
    const float Tp = std::max(tw_tune::g_v.wavePeriod, 0.5f);
    r.inland = std::max(groundH, 0.0f) / SHORE_SLOPE;
    const float ss = (g_time - tShore) / Tp + twBreakers::wobbleFast(along);
    const float ms = std::floor(ss);
    r.tau = ss - ms;
    const float Am = twBreakers::waveAmp(ms, along);
    r.RhMax = Am * 2.1f * SHORE_RUNUP * std::min(std::max(exposure * 1.4f, 0.0f), 1.0f) / SHORE_SLOPE
            * std::max(twShoreSwashGain(), 0.05f);
    r.su = std::min(std::max(r.tau / SHORE_UP, 0.0f), 1.0f);
    r.sb = std::min(std::max((r.tau - SHORE_UP) / SHORE_DOWN, 0.0f), 1.0f);
    r.isUp = r.tau < SHORE_UP;
    const float Rh = ((r.isUp ? 1.0f - std::pow(1.0f - r.su, 1.5f)
                              : 1.0f - std::pow(r.sb, 1.6f)) * r.RhMax) - 0.3f;
    const float lobes = std::sin(along * 0.61f + ms * 2.3f) * 0.5f
                      + std::sin(along * 1.73f + ms * 5.1f) * 0.3f
                      + std::sin(along * 4.3f + ms * 1.7f) * 0.2f;
    r.Rt = std::max(Rh + lobes * (std::max(Rh, 0.0f) * 0.07f + 0.35f), 0.35f);
    return r;
}

// shaderlib.inc twSwashSheetLevel: the absolute level of the run-up sheet where it covers the
// point (ground + film thickness), -1e4 where it does not. The water mesh takes a smooth max of
// this and the wave height (WaterSurface.js:198-209); the CPU mirror does the same in partsAtLag.
static float swashLevelAt(const Phase4& ph, float groundH)
{
    const Runup r = runupAt(ph.tshore, ph.exposure, ph.along, groundH);
    const float front = r.Rt - r.inland;
    if (front <= 0.0f) return -1e4f;
    const float fm = front + SHORE_OVERSHOOT;
    const float thick = std::min(std::max(std::min(fm * 0.3f,
                                   std::max(fm - 0.1f, 0.0f) * (SHORE_SLOPE * 0.22f) + 0.03f),
                                   -0.1f), 0.12f);
    return groundH + std::max(thick, 0.02f);
}

// ------------------------------------------------------------------ the surface at (x, z)
// The mesh is displaced by D(lag): world = lag + D.xy, height = H(lag). To answer "what is the
// water height above this world point", invert the horizontal part. Three fixed-point steps (the
// reference stops at two; the shore displacement is a few metres at most, so the third is free).
// The pieces of one (frozen) evaluation, kept so the probe can bisect a CPU/GPU disagreement.
struct SurfaceParts
{
    float floorH, depthW, fft[3], shoal, hGeom, shore[3], swash, weight, hmx, height;
    ShoreParts dbg;
};
static SurfaceParts partsAtLag(float lx, float ly)
{
    SurfaceParts p;
    p.floorH = floorAt(lx, ly);
    p.depthW = std::max(0.0f, -p.floorH);
    fftDispAt(lx, ly, p.depthW, p.fft);
    p.hGeom = hGeomOf(p.fft[2], p.depthW, p.shoal);
    // shore direction / slope of the beach (ocean.vert, e = 3 m)
    float hl = floorAt(lx - 3.0f, ly), hr = floorAt(lx + 3.0f, ly);
    float hd = floorAt(lx, ly - 3.0f), hu = floorAt(lx, ly + 3.0f);
    const float gl = std::sqrt((hr - hl) * (hr - hl) + (hu - hd) * (hu - hd));
    const float beachSlope = gl / 6.0f;
    shoreDispAt(lx, ly, p.depthW, p.floorH, beachSlope, p.shore, &p.dbg);
    p.swash = -1e4f;
    p.weight = 1.0f - smoothstepf(0.0f, 7.0f, p.depthW);
    p.hmx = 0.0f;
    const float yW = p.hGeom + p.shore[2];
    if (p.weight > 0.0f)
    {
        const Phase4 ph = phaseAt4(lx, ly, g_waveTime);
        p.swash = swashLevelAt(ph, p.floorH);
        const float k = 0.04f;
        p.hmx = std::min(std::max((p.swash - yW) / k * 0.5f + 0.5f, 0.0f), 1.0f) * p.weight;
    }
    p.height = (yW + (p.swash - yW) * p.hmx) + p.hmx * (1.0f - p.hmx) * 0.04f;
    return p;
}

static inline void surfaceAtLag(float lx, float ly, float& ox, float& oy, float& height,
                                float& floorH, float& depthW)
{
    const SurfaceParts p = partsAtLag(lx, ly);
    ox = (p.fft[0] * p.shoal + p.shore[0]) * (1.0f - p.hmx);
    oy = (p.fft[1] * p.shoal + p.shore[1]) * (1.0f - p.hmx);
    height = p.height;
    floorH = p.floorH;
    depthW = p.depthW;
}

static QSample sampleAt(float x, float y)
{
    if (g_ocean.cascades.empty()) { QSample q = { g_level, 0.0f, 0.0f, islandHeight(x, y), 0.0f }; q.depth = q.height - q.floor; return q; }
    osg::Timer tIn;
    const double t0 = tIn.time_m();
    float lx = x, ly = y, h = g_level, fl = 0.0f, dw = 0.0f;
    for (int it = 0; it < 3; ++it)
    {
        float ox = 0.0f, oy = 0.0f;
        surfaceAtLag(lx, ly, ox, oy, h, fl, dw);
        lx = x - ox;
        ly = y - oy;
    }
    QSample q;
    q.height = h;
    q.floor = fl;
    q.depth = h - fl;
    q.nx = 0.0f; q.nz = 0.0f;
    g_queryMs += tIn.time_m() - t0;
    g_queryCount++;
    return q;
}

static float heightAt(float x, float y) { return sampleAt(x, y).height; }
static float depthAt(float x, float y) { return sampleAt(x, y).depth; }
static float floorHeightAt(float x, float y) { return floorAt(x, y); }

// WaterQuery.js kernel normal: e = 0.35 m central differences of the height, y up in the reference.
static osg::Vec3 normalAt(float x, float y)
{
    const float e = 0.35f;
    const float h = heightAt(x, y);
    const float hx = heightAt(x + e, y);
    const float hz = heightAt(x, y + e);
    osg::Vec3 n((h - hx) / e, (h - hz) / e, 1.0f);
    n.normalize();
    return n;
}

static void setFrame(float time, float level)
{
    g_time = time;
    g_waveTime = time + tw_tune::g_v.shoreOff;
    g_level = level;
    if (!g_heightTex) g_heightTex = g_heightMapTex.get();
    if (g_heightTex && g_heightTex->getImage() && !g_heightPtr)
    {
        g_heightPtr = (const float*)g_heightTex->getImage()->data();
        g_heightSize = g_heightTex->getImage()->s();
    }
    // TW_PROFLOG: the CPU mirror's cost per frame (it is the only per-frame query work; the GPU
    // probe only exists for validation runs).
    if (std::getenv("TW_PROFLOG") && g_queryCount > 0)
    {
        static double msSum = 0.0; static int calls = 0, frames = 0;
        msSum += g_queryMs; calls += g_queryCount; ++frames;
        g_queryMs = 0.0; g_queryCount = 0;
        if (frames == 120)
        {
            OSG_NOTICE << "[Tidewater] P10 water query cpu: " << (msSum * 1000.0 / frames)
                       << " us/frame (" << calls / frames << " samples/frame, "
                       << (msSum * 1000.0 / (double)calls) << " us/sample)" << std::endl;
            msSum = 0.0; calls = 0; frames = 0;
        }
    }
}

// ------------------------------------------------------------------ floating body
// A weathered barrel moored in the shallows in front of the beach camera: it rides the query's own
// height, tips with the query's own normal, and lags a touch (a floating body does not follow every
// capillary wave). This is the "at least one float" the round asks for; the same `sampleAt()` drives
// the swimmer, so if the two ever disagree it is visible in one frame.
static osg::ref_ptr<osg::MatrixTransform> g_floatNode;
static osg::Vec3 g_floatAnchor(0.0f, 0.0f, 0.0f);
static float g_floatPhase = 0.0f;
static float g_floatZ = 0.0f;
static bool g_floatReady = false;
static int g_floatFrames = 0;
static float g_floatMinZ = 1e9f, g_floatMaxZ = -1e9f;
static FILE* g_floatLog = 0;

static osg::Geometry* makeBarrel()
{
    // A staved barrel: 12-sided cylinder, three iron hoops, closed ends. 1.0 m tall, 0.62 m across.
    const int S = 12;
    osg::ref_ptr<osg::Vec3Array> v = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec3Array> n = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec4Array> c = new osg::Vec4Array;
    osg::ref_ptr<osg::DrawElementsUInt> idx = new osg::DrawElementsUInt(GL_TRIANGLES);
    const float r = 0.31f, hh = 0.5f;
    for (int ring = 0; ring < 5; ++ring)
    {
        const float t = (float)ring / 4.0f;
        const float z = -hh + 2.0f * hh * t;
        // barrel bulge: 0.93 at the ends, 1.0 in the middle
        const float rr = r * (0.90f + 0.10f * std::sin(t * (float)M_PI));
        for (int k = 0; k < S; ++k)
        {
            const float a = 2.0f * (float)M_PI * (float)k / (float)S;
            v->push_back(osg::Vec3(std::cos(a) * rr, std::sin(a) * rr, z));
            n->push_back(osg::Vec3(std::cos(a), std::sin(a), 0.0f));
            const bool hoop = (ring == 1 || ring == 3) || (ring == 0) || (ring == 4);
            c->push_back(hoop ? osg::Vec4(0.055f, 0.045f, 0.038f, 1.0f)
                              : osg::Vec4(0.16f, 0.115f, 0.075f, 1.0f));
        }
    }
    for (int ring = 0; ring < 4; ++ring)
        for (int k = 0; k < S; ++k)
        {
            const int k2 = (k + 1) % S;
            const unsigned a = ring * S + k, b = ring * S + k2;
            const unsigned cc = (ring + 1) * S + k, d = (ring + 1) * S + k2;
            idx->push_back(a); idx->push_back(b); idx->push_back(cc);
            idx->push_back(cc); idx->push_back(b); idx->push_back(d);
        }
    const unsigned top = v->size();
    v->push_back(osg::Vec3(0.0f, 0.0f, hh)); n->push_back(osg::Vec3(0, 0, 1));
    c->push_back(osg::Vec4(0.12f, 0.09f, 0.06f, 1.0f));
    for (int k = 0; k < S; ++k)
    {
        const unsigned a = 4 * S + k, b = 4 * S + (k + 1) % S;
        idx->push_back(a); idx->push_back(b); idx->push_back(top);
    }
    osg::Geometry* g = new osg::Geometry;
    g->setUseDisplayList(false);
    g->setVertexArray(v.get());
    g->setNormalArray(n.get(), osg::Array::BIND_PER_VERTEX);
    g->setColorArray(c.get(), osg::Array::BIND_PER_VERTEX);
    g->addPrimitiveSet(idx.get());
    return g;
}

static void createFloat(osg::Group* parent)
{
    if (!parent) return;
    if (!tw_tune::g_v.floatBody) return;
    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->setName("Tidewater_FloatingBarrel");
    geode->addDrawable(makeBarrel());
    osg::Program* p = createProgram("buoy.vert", "buoy.frag");
    const char* fmode = std::getenv("TW_FLOATMODE");
    if (fmode && std::strcmp(fmode, "dbg") == 0) p = createProgram("dbg.vert", "dbg.frag");
    osg::StateSet* ss = geode->getOrCreateStateSet();
    if (p) ss->setAttributeAndModes(p, osg::StateAttribute::ON);
    applyCommonUniforms(ss);
    g_floatNode = new osg::MatrixTransform;
    if (!fmode || std::strcmp(fmode, "nogeo") != 0) g_floatNode->addChild(geode.get());
    parent->addChild(g_floatNode.get());

    // Anchor: 22 m off the beach camera's x, in the shallow surf (found by probing the bed).
    const char* env = std::getenv("TW_FLOAT");
    float ax = twWorldX(6.0f) + 3.0f, ay = -30.0f;
    if (env) std::sscanf(env, "%f,%f", &ax, &ay);
    // Walk seaward until the water is ~1 m deep, then stand the barrel there.
    for (float t = 0.0f; t < 40.0f; t += 0.5f)
    {
        const float y = -58.0f + t;
        const float d = -islandHeight(ax, y);
        if (d > 0.9f) { ay = y; break; }
    }
    g_floatAnchor.set(ax, ay, 0.0f);
    g_floatPhase = 1.7f;
    OSG_NOTICE << "[Tidewater] P10 floating barrel at (" << ax << ", " << ay << ") bed "
               << islandHeight(ax, ay) << " m" << std::endl;
}

static void stepFloat(float dt, float time)
{
    if (!g_floatNode.valid()) return;
    if (std::getenv("TW_NOSTEP")) return;
    const QSample q = sampleAt(g_floatAnchor.x(), g_floatAnchor.y());
    const osg::Vec3 n = normalAt(g_floatAnchor.x(), g_floatAnchor.y());
    // A barrel of 1 m draft follows the surface with a slight lag and only half the normal: a
    // 0.5 m wave does not pitch a heavy cask through 30 degrees.
    const float target = q.height;
    if (!g_floatReady) { g_floatZ = target; g_floatReady = true; }
    g_floatZ += (target - g_floatZ) * (1.0f - std::exp(-dt * 6.0f));
    g_floatMinZ = std::min(g_floatMinZ, g_floatZ);
    g_floatMaxZ = std::max(g_floatMaxZ, g_floatZ);
    g_floatPhase += dt * 0.55f;
    const osg::Vec3 up = n * 0.55f + osg::Vec3(0, 0, 1) * 0.45f;
    osg::Vec3 fwd(-n.y(), n.x(), 0.0f);
    if (fwd.length2() < 1e-6f) fwd.set(1.0f, 0.0f, 0.0f);
    fwd.normalize();
    // slow yaw around the surface normal so the cask is not frozen
    const float ca = std::cos(g_floatPhase * 0.15f), sa = std::sin(g_floatPhase * 0.15f);
    const osg::Vec3 f2 = fwd * ca + (up ^ fwd) * sa;
    const osg::Vec3 s2 = up ^ f2;
    // OSG matrices are row-vector (v * M): the basis goes in rows 0..2, the translation in row 3.
    osg::Matrixd m;
    m(0, 0) = s2.x(); m(0, 1) = s2.y(); m(0, 2) = s2.z(); m(0, 3) = 0.0;
    m(1, 0) = f2.x(); m(1, 1) = f2.y(); m(1, 2) = f2.z(); m(1, 3) = 0.0;
    m(2, 0) = up.x(); m(2, 1) = up.y(); m(2, 2) = up.z(); m(2, 3) = 0.0;
    m(3, 0) = g_floatAnchor.x(); m(3, 1) = g_floatAnchor.y();
    m(3, 2) = g_floatZ - 0.28f; m(3, 3) = 1.0;
    g_floatNode->setMatrix(m);
    g_floatFrames++;
    // TW_FLOATLOG=<path>: the bobbing record (frame, time, query height, barrel z) for the
    // round's "the float's period and amplitude follow the local sea" check.
    if (!g_floatLog && std::getenv("TW_FLOATLOG"))
    {
        const char* p = std::getenv("TW_FLOATLOG");
        if (p && p[0] && std::strcmp(p, "1") != 0) g_floatLog = std::fopen(p, "w");
        if (g_floatLog) std::fprintf(g_floatLog, "frame,time,query_h,barrel_z,n\n");
    }
    if (g_floatLog)
        std::fprintf(g_floatLog, "%d,%.4f,%.5f,%.5f,%.4f\n", g_floatFrames, time, target,
                     g_floatZ, n.z());
    {
        static int bad = 0;
        bool ok = std::isfinite(m(0, 0)) && std::isfinite(m(1, 1)) && std::isfinite(m(2, 3))
               && std::fabs(m(0, 3)) < 1e5f && std::fabs(m(2, 3)) < 1e5f;
        if (!ok && bad++ < 3)
            OSG_NOTICE << "[Tidewater] float matrix NOT finite, frame " << g_floatFrames
                       << " anchor " << g_floatAnchor << " z " << g_floatZ << " n " << n << std::endl;
        if ((g_floatFrames % 60) == 0 && std::getenv("TW_FLOATLOG"))
            OSG_NOTICE << "[Tidewater] float t=" << g_floatFrames << " z=" << g_floatZ
                       << " bed=" << sampleAt(g_floatAnchor.x(), g_floatAnchor.y()).floor
                       << " n=" << n << " m2=" << m(2, 0) << "," << m(2, 1) << "," << m(2, 2)
                       << " m2t=" << m(2, 3) << std::endl;
    }
}

static void logFloat()
{
    if (!g_floatNode.valid() || g_floatFrames < 120 || (g_floatFrames % 120) != 0) return;
    OSG_NOTICE << "[Tidewater] P10 float: z range over last window " << g_floatMinZ << " .. "
               << g_floatMaxZ << " (query height " << sampleAt(g_floatAnchor.x(), g_floatAnchor.y()).height
               << ")" << std::endl;
    g_floatMinZ = 1e9f; g_floatMaxZ = -1e9f;
}

// ------------------------------------------------------------------ GPU query (validation)
// A real equivalent of the reference's compute kernel: 64 points through the same GLSL surface
// module, rendered into an 8x8 RGBA32F target and read back with glGetTexImage. Only created when
// TW_WQLOG is set, so the shipped frame loop pays nothing for it.
struct GpuProbe
{
    osg::ref_ptr<osg::Camera> camera;
    osg::ref_ptr<osg::Texture2D> texture;
    osg::ref_ptr<osg::Uniform> points;
    std::vector<osg::Vec2> pts;
    float cpu[64 * 4];
    bool valid = false;
    bool cpuValid = false;
    int raw = 0;   // 0 = normal, 1 = raw surface, 2 = shore phase (see water_query.frag)
    int frame = 0;
    FILE* log = 0;
    float maxErr = 0.0f; double sumErr = 0.0; int nErr = 0;
};
static GpuProbe g_probe;

// Default sample set: the swimmer's path out from the beach camera (x = -15), the barrel, the
// waterline, and a handful of open-water points. Overridable with TW_WQPOINTS="x,y;x,y;...".
static void buildProbePoints()
{
    g_probe.pts.clear();
    const char* env = std::getenv("TW_WQPOINTS");
    if (env && env[0])
    {
        const char* p = env;
        while (*p && (int)g_probe.pts.size() < MAX_QUERIES)
        {
            float x = 0, y = 0;
            int used = 0;
            if (std::sscanf(p, "%f,%f%n", &x, &y, &used) == 2)
            {
                g_probe.pts.push_back(osg::Vec2(x, y));
                p += used;
                while (*p == ';' || *p == ' ') ++p;
            }
            else break;
        }
    }
    if (g_probe.pts.empty())
    {
        // 0..19: the camera x, walking out to sea across the waterline (y = -58 .. +40)
        for (int i = 0; i < 20; ++i)
            g_probe.pts.push_back(osg::Vec2(-15.0f, -58.0f + (float)i * 5.0f));
        // 20..27: along the beach at the waterline
        for (int i = 0; i < 8; ++i)
            g_probe.pts.push_back(osg::Vec2(-60.0f + (float)i * 14.0f, -43.0f));
        // 28..31: the floating barrel's neighbourhood
        g_probe.pts.push_back(osg::Vec2(g_floatAnchor.x(), g_floatAnchor.y()));
        g_probe.pts.push_back(osg::Vec2(g_floatAnchor.x() + 1.0f, g_floatAnchor.y()));
        g_probe.pts.push_back(osg::Vec2(g_floatAnchor.x(), g_floatAnchor.y() + 1.0f));
        g_probe.pts.push_back(osg::Vec2(g_floatAnchor.x() - 1.0f, g_floatAnchor.y() - 1.0f));
        // 32..35: deep water
        for (int i = 0; i < 4; ++i)
            g_probe.pts.push_back(osg::Vec2(-120.0f + (float)i * 60.0f, 60.0f + (float)i * 10.0f));
    }
}

struct ProbeReadback : public osg::Camera::DrawCallback
{
    void operator()(osg::RenderInfo& ri) const override
    {
        if (!g_probe.texture.valid()) return;
        osg::State* state = ri.getState();
        if (!state) return;
        osg::Texture::TextureObject* to =
            g_probe.texture->getTextureObject(state->getContextID());
        if (!to) return;
#if !defined(OSG_GLES1_AVAILABLE) && !defined(OSG_GLES2_AVAILABLE) && !defined(OSG_GLES3_AVAILABLE)
        GLint prev = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev);
        glBindTexture(GL_TEXTURE_2D, to->id());
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_FLOAT, g_probe.cpu);
        glBindTexture(GL_TEXTURE_2D, (GLuint)prev);
        g_probe.valid = true;
#else
        // glGetTexImage is desktop-GL only. This GPU acceptance probe (TW_WQLOG) is not the
        // gameplay path (sample() is), so on GLES it stays invalid and probeTick() does nothing.
        (void)to;
#endif
    }
};

static osg::Node* createGpuProbe()
{
    buildProbePoints();
    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->allocateImage(8, 8, 1, GL_RGBA, GL_FLOAT);
    img->setInternalTextureFormat(GL_RGBA32F);
    std::memset(img->data(), 0, 8 * 8 * 4 * sizeof(float));
    g_probe.texture = new osg::Texture2D(img.get());
    g_probe.texture->setInternalFormat(GL_RGBA32F);
    g_probe.texture->setSourceFormat(GL_RGBA);
    g_probe.texture->setSourceType(GL_FLOAT);
    g_probe.texture->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
    g_probe.texture->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);
    g_probe.texture->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
    g_probe.texture->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
    g_probe.texture->setResizeNonPowerOfTwoHint(false);
    g_probe.texture->setUnRefImageDataAfterApply(false);

    osg::ref_ptr<osg::Vec3Array> v = new osg::Vec3Array;
    v->push_back(osg::Vec3(-1, -1, 0)); v->push_back(osg::Vec3(1, -1, 0));
    v->push_back(osg::Vec3(1, 1, 0)); v->push_back(osg::Vec3(-1, 1, 0));
    osg::ref_ptr<osg::DrawElementsUInt> idx = new osg::DrawElementsUInt(GL_TRIANGLES);
    idx->push_back(0); idx->push_back(1); idx->push_back(2);
    idx->push_back(0); idx->push_back(2); idx->push_back(3);
    osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
    geom->setUseDisplayList(false);
    geom->setVertexArray(v.get());
    geom->addPrimitiveSet(idx.get());
    twSetGeometryCullingActive(geom, false);
    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->addDrawable(geom.get());
    geode->setCullingActive(false);

    osg::Program* p = createProgram("water_query.vert", "water_query.frag");
    osg::StateSet* ss = geode->getOrCreateStateSet();
    if (p) ss->setAttributeAndModes(p, osg::StateAttribute::ON);
    applyCommonUniforms(ss);
    ss->setMode(GL_DEPTH_TEST, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
    ss->setMode(GL_BLEND, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
    // Reuse the sea's own inputs by reference, so this probe can never drift from the surface.
    if (g_oceanSS.valid())
    {
        const osg::StateSet::UniformList& ul = g_oceanSS->getUniformList();
        static const char* keep[] = { "WaveTex", "cascadeSize", "HeightMap", "mapCenter", "mapSize",
                                      "shoreField", "shoreFieldMin", "shoreFieldSize", "twPeriod",
                                      "twShoreAmplitude", "twShoreGamma", "twShoreCurl",
                                      "twBreakSpan", "twSheet", "twSwashGain", "choppiness" };
        for (osg::StateSet::UniformList::const_iterator it = ul.begin(); it != ul.end(); ++it)
        {
            for (size_t k = 0; k < sizeof(keep) / sizeof(keep[0]); ++k)
                if (it->first == keep[k]) { ss->addUniform(it->second.first.get()); break; }
        }
        static const unsigned units[3] = { 0, 1, 23 };
        for (int k = 0; k < 3; ++k)
            if (const osg::Texture2D* t = dynamic_cast<const osg::Texture2D*>(
                    g_oceanSS->getTextureAttribute(units[k], osg::StateAttribute::TEXTURE)))
                ss->setTextureAttributeAndModes(units[k], const_cast<osg::Texture2D*>(t),
                                                osg::StateAttribute::ON);
            else if (const osg::Texture2DArray* ta = dynamic_cast<const osg::Texture2DArray*>(
                    g_oceanSS->getTextureAttribute(units[k], osg::StateAttribute::TEXTURE)))
                ss->setTextureAttributeAndModes(units[k], const_cast<osg::Texture2DArray*>(ta),
                                                osg::StateAttribute::ON);
    }
    g_probe.points = new osg::Uniform(osg::Uniform::FLOAT_VEC2, "wqPoints", MAX_QUERIES);
    for (int i = 0; i < MAX_QUERIES; ++i)
        g_probe.points->setElement(i, (i < (int)g_probe.pts.size()) ? g_probe.pts[i]
                                                                    : osg::Vec2(0, 0));
    ss->addUniform(g_probe.points.get());
    ss->addUniform(new osg::Uniform("wqCount", (int)g_probe.pts.size()));
    // TW_WQRAW=1: the probe returns the raw (un-solved) surface at the query point so the CPU and
    // the GPU can be bisected component by component (FFT / shore / swash / Eulerian solve).
    // TW_WQRAW=2 returns the shore phase instead (s, along, exposure, Tshore).
    const char* raw = std::getenv("TW_WQRAW");
    g_probe.raw = (raw && raw[0]) ? std::atoi(raw) : 0;
    ss->addUniform(new osg::Uniform("wqDebug", g_probe.raw));

    osg::ref_ptr<osg::Camera> cam = new osg::Camera;
    cam->setName("Tidewater_WaterQuery");
    cam->setReferenceFrame(osg::Camera::ABSOLUTE_RF);
    cam->setViewMatrix(osg::Matrix::identity());
    cam->setProjectionMatrix(osg::Matrix::identity());
    cam->setViewport(0, 0, 8, 8);
    cam->setRenderOrder(osg::Camera::POST_RENDER, 0);
    cam->setRenderTargetImplementation(osg::Camera::FRAME_BUFFER_OBJECT);
    cam->attach(osg::Camera::COLOR_BUFFER, g_probe.texture.get());
    cam->setClearMask(GL_COLOR_BUFFER_BIT);
    cam->setClearColor(osg::Vec4(0, 0, 0, 0));
    {
        osg::ref_ptr<osg::DisplaySettings> ds =
            new osg::DisplaySettings(*osg::DisplaySettings::instance());
        ds->setNumMultiSamples(0);
        cam->setDisplaySettings(ds.get());
    }
    cam->setCullingActive(false);
    cam->setAllowEventFocus(false);
    cam->addChild(geode.get());
    g_probe.camera = cam;
    const char* path = std::getenv("TW_WQLOG");
    if (path && path[0] && std::strcmp(path, "1") != 0) g_probe.log = std::fopen(path, "w");
    if (g_probe.log)
    {
        std::fprintf(g_probe.log, "frame,time,index,x,y,cpu_h,gpu_h,err_h,cpu_nx,gpu_nx,cpu_nz,gpu_nz,"
                                  "cpu_floor,gpu_floor,cpu_depth,gpu_depth\n");
    }
    OSG_NOTICE << "[Tidewater] P10 water query: " << g_probe.pts.size()
               << " GPU probe points, 8x8 RGBA32F, read back every frame"
               << (g_probe.log ? " -> log" : "") << std::endl;
    return cam.release();
}

// glReadPixels inside a nested FBO camera reads the default framebuffer, so the query target is
// fetched by texture after the final post camera has drawn (the same trick the exposure meter uses).
static void installProbeReadback(osg::Camera* post)
{
#if OSG_VERSION_GREATER_THAN(3, 5, 9)
    if (post && g_probe.camera.valid()) post->addFinalDrawCallback(new ProbeReadback);
#else
    if (post && g_probe.camera.valid()) { post->setFinalDrawCallback(new ProbeReadback);
        OSG_WARN << "[Tidewater] chaining final draw callbacks requires OSG 3.6.0+" << std::endl; }
#endif
}

// Compare the last GPU read-back with the CPU mirror for the same points; one CSV row per point.
static void probeTick(int frame)
{
    if (!g_probe.valid || !g_probe.texture.valid()) return;
    g_probe.frame = frame;
    const int n = (int)g_probe.pts.size();
    float frameMax = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const float* g = &g_probe.cpu[i * 4];
        QSample c;
        osg::Vec3 cn;
        if (g_probe.raw == 1)
        {
            float ox = 0.0f, oy = 0.0f, fl = 0.0f, dw = 0.0f;
            surfaceAtLag(g_probe.pts[i].x(), g_probe.pts[i].y(), ox, oy, c.height, fl, dw);
            c.floor = fl; c.depth = c.height - fl; c.nx = c.nz = 0.0f;
            c.height = c.height;    // height compared against g[0]
            cn.set(ox, oy, 0.0f);   // horizontal displacement compared against g[1], g[2]
        }
        else if (g_probe.raw == 2)
        {
            const Phase4 ph = phaseAt4(g_probe.pts[i].x(), g_probe.pts[i].y(), g_waveTime);
            c.height = ph.s; c.floor = ph.tshore;
            cn.set(ph.along, ph.exposure, 0.0f);
        }
        else if (g_probe.raw == 3)
        {
            const SurfaceParts p = partsAtLag(g_probe.pts[i].x(), g_probe.pts[i].y());
            c.height = p.hGeom; c.floor = p.fft[2];
            cn.set(p.shore[2], p.swash * p.weight, 0.0f);
        }
        else if (g_probe.raw == 4)
        {
            const SurfaceParts p = partsAtLag(g_probe.pts[i].x(), g_probe.pts[i].y());
            c.height = p.dbg.u; c.floor = p.dbg.dB;
            cn.set(p.dbg.beachSlope, p.dbg.A, 0.0f);
        }
        else
        {
            c = sampleAt(g_probe.pts[i].x(), g_probe.pts[i].y());
            cn = normalAt(g_probe.pts[i].x(), g_probe.pts[i].y());
        }
        const float eh = std::fabs(c.height - g[0]);
        frameMax = std::max(frameMax, eh);
        g_probe.maxErr = std::max(g_probe.maxErr, eh);
        g_probe.sumErr += eh; g_probe.nErr++;
        if (g_probe.log && frame >= 30)
            std::fprintf(g_probe.log,
                         "%d,%.3f,%d,%.3f,%.3f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f\n",
                         frame, g_time, i, g_probe.pts[i].x(), g_probe.pts[i].y(),
                         c.height, g[0], eh, cn.x(), g[1], cn.y(), g[2], c.floor, g[3],
                         c.depth, g[0] - g[3]);
    }
    static float worst = 0.0f;
    worst = std::max(worst, frameMax);
    if ((frame % 60) == 0)
        OSG_NOTICE << "[Tidewater] P10 water query: frame " << frame << " max |cpu-gpu| "
                   << frameMax << " m (worst seen " << g_probe.maxErr << ")" << std::endl;
}
static void closeProbe()
{
    if (g_probe.log)
    {
        std::fprintf(g_probe.log, "# mean |cpu-gpu| over all samples: %.6f m, max: %.6f m, n=%d\n",
                     g_probe.nErr ? g_probe.sumErr / g_probe.nErr : 0.0f, g_probe.maxErr,
                     g_probe.nErr);
        std::fclose(g_probe.log); g_probe.log = 0;
    }
}

} // namespace twWaterQuery
#endif
