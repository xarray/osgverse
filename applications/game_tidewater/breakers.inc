// ============================================================================ breakers (P9)
//
// Breakers.js (src/ocean/Breakers.js) ported in structure, not in shading-only form:
//
//   * stations every ~0.75 m along the main beach (CPU, once): the reference builds the same
//     shoreline polyline from the terrain (buildStations, 0.6 m, x -175..195).
//   * every frame each station's transect is marched 2 m at a time 128 m out through the surf zone
//     (the reference does exactly this in a compute kernel). A crest is a place where the wave
//     phase s = (time - T)/period + wobble crosses an integer -- the SAME analytic field the water
//     surface is displaced by (shaderlib.inc twShoreEvaluate), so the crest found here is exactly the
//     crest of the rendered surface. Two slots per station (wave parity) hold the two most shoreward
//     waves of each parity, with the lip root, the back of the crest, the trough, the breaking
//     progress b and the bore parameters.
//   * the lip sheet is a real ribbon: (NS-1)*2 strips of 20 profile points. k = 0,1 lie on the back
//     of the crest (-1, -0.45), k = 2..19 along a ballistic curtain: horizontally out of the crest
//     by Xi*q*pv and DOWN by Yi*(fl^2), where q = b/0.9. That is an overhang -- the water of the
//     throwing lip hangs over the hollow face and falls in front of it -- not an arc on the surface.
//     Neighbouring stations write their own crest, so a wave whose b grows along the beach peels:
//     the curtain appears in one stretch, fades where the lip has already landed, and the strip
//     between them is the shoulder.
//   * the landing point of the lip feeds the shore simulation's foam field (breakersPlungeFoam in
//     shore_sim.frag), so a breaking wave leaves its own foam, not just the analytic whitewater.
//
// The crest state is uploaded as one RGBA32F texture (width = stations, height = 8): readiness for
// the water surface, the sand, the spray and (below, in spray.inc) the particle emitter.

#ifndef TW_BREAKERS_INC
#define TW_BREAKERS_INC

#include <osg/Image>
#include <osg/Texture2D>
#include <osg/Geometry>
#include <osg/Geode>
#include <osg/Camera>
#include <osg/Uniform>
#include <osg/Depth>
#include <osg/BlendFunc>
#include <cmath>
#include <cstring>
#include <vector>

namespace twBreakers
{
static const int   NV = 20;                  // profile vertices across the lip (reference NV)
static const float STATION_SPACING = 0.75f;  // m of shoreline per station
static const float GRAVITY = 9.81f;
static const int   CREST_ROWS = 8;           // 2 slots x 4 vec4
static const int   TRANSECT_K = 48;          // samples per transect
static const float TRANSECT_STEP = 3.0f;    // m between samples (144 m of surf zone)

struct Station
{
    float x, y;      // world position of the waterline
    float nx, ny;    // unit normal toward the sea
    float along;     // arc coordinate used by the shore phase (dot(xz, perp(dir)))
};
struct Crest
{
    float root[3];   // lip root on the crest of the water surface
    float b;         // breaking progress: <0 shoaling, 0..1 plunging, >1 bore
    float back[3];   // a point 0.4 m behind the crest (the cap of the lip)
    float H;         // wave height at the crest
    float dirx, diry;   // wave direction (shoreward)
    float trough;    // trough level relative to mean sea level
    float m;         // wave index (0 = no crest)
    float Hb, Wt, Xc, wBore;   // bore parameters (roller height / width / crest shift / weight)
    float score;    // how close to the plunging phase this crest is (smaller = preferred)
    bool  valid;
};

static std::vector<Station> g_stations;
static std::vector<Crest> g_crests;          // station * 2 + slot
static int   g_ns = 0;
static float g_along0 = 0.0f, g_along1 = 1.0f;
static float g_level = 0.0f;                 // this frame's tide (waterLevel uniform)
static osg::ref_ptr<osg::Image> g_crestImage;
static std::vector<float> g_crestData;
static osg::ref_ptr<osg::Texture2D> g_crestTex;
static osg::ref_ptr<osg::Geode> g_ribbon;
static osg::ref_ptr<osg::Uniform> g_uSheet, g_uTime;
static osg::ref_ptr<osg::Uniform> g_uCrestUnit, g_uCrestTexel, g_uSpacing;
static bool g_ready = false;
static int  g_sheets = 0;                    // strips with a live curtain (debug)
static int  g_frame = 0;
static int  g_stride = 3;                    // stations marched per frame = ns / stride

// Revert the transect cost further: 48 samples x 3 m (144 m of surf zone).

// ---------------------------------------------------------------- GLSL-equivalent shore math
// These are the same formulas as shaderlib.inc's twShoreBar/twShoreAmp/twBreakParams/
// twShoreProfile. They are duplicated here on purpose: the crest has to be the crest of the
// analytic surface, and the surface lives in GLSL while the crest finder (which also drives the
// CPU spray emitter) has to be readable on the CPU. If the GLSL changes, these must change with it.
static inline float sat(float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }
static inline float mixf(float a, float b, float t) { return a + (b - a) * t; }
static inline float fractf(float x) { return x - std::floor(x); }
// P10: must stay bit-identical to shaderlib.inc's twShoreHash1 (integer hash, see the note there).
static inline float hash1(float x)
{
    unsigned int u = (unsigned int)(int)std::floor(x) * 747796405u + 2654435769u;
    u = (((u >> ((u >> 28) + 4)) ^ u)) * 277803737u;
    u = (u >> 22) ^ u;
    return (float)(u & 0xFFFFFFu) * (1.0f / 16777216.0f);
}
struct Bar { float k, rip; };
static Bar bar(float along)
{
    Bar o;
    float w = std::sin(along * 0.021f + 1.9f) * 1.4f + std::sin(along * 0.009f + 0.3f) * 0.9f;
    float r = std::sin(along * 0.059f + w);
    float width = 0.8f + std::sin(along * 0.017f + 4.1f) * 0.08f;
    o.rip = smoothstepf(width, 0.985f, r);
    float b = 0.9f + (std::sin(along * 0.031f + 7.3f) * 0.6f
                    + std::sin(along * 0.083f + 1.1f) * 0.4f) * 0.14f;
    o.k = b * (1.0f - o.rip * 0.58f);
    return o;
}
static float wobble(float along)
{
    return std::sin(along * 0.029f + 0.7f) * 0.07f + std::sin(along * 0.083f + 2.1f) * 0.035f
         + std::sin(along * 0.19f + 0.4f) * 0.022f + std::sin(along * 0.37f + 2.6f) * 0.011f
         + bar(along).rip * 0.045f;
}

// The wobble is time-independent and the crest finder evaluates it 64+ times per station per
// frame, so the sines are baked into one table (0.25 m spacing: the shortest term is a 17 m
// sine, whose linear-interpolation error is < 1e-4 of its amplitude).
static const int WOB_N = 4096;
static const float WOB_MIN = -512.0f, WOB_MAX = 512.0f;
static float g_wobLut[WOB_N + 1];
static bool g_wobReady = false;
static void buildWobbleLut()
{
    const float step = (WOB_MAX - WOB_MIN) / (float)WOB_N;
    for (int i = 0; i <= WOB_N; ++i) g_wobLut[i] = wobble(WOB_MIN + step * (float)i);
    g_wobReady = true;
}
static inline float wobbleFast(float along)
{
    if (!g_wobReady) return wobble(along);
    const float step = (WOB_MAX - WOB_MIN) / (float)WOB_N;
    float f = (along - WOB_MIN) / step;
    if (f <= 0.0f) return g_wobLut[0];
    if (f >= (float)WOB_N) return g_wobLut[WOB_N];
    const int i = (int)f;
    const float t = f - (float)i;
    return g_wobLut[i] + (g_wobLut[i + 1] - g_wobLut[i]) * t;
}
static float waveAmp(float m, float along)
{
    const float SHORE_PI = 3.14159265359f;
    const float VARIATION = 0.55f;
    float waveSet = std::fabs(std::sin(m * (SHORE_PI / 7.0f))) * 0.6f + 0.55f;
    float rnd = (hash1(m) - 0.5f) * 2.0f;
    float warp = std::sin(along * 0.016f + m * 0.9f) * 1.6f;
    float a1 = std::sin(along * 0.062f + m * 1.7f + warp);
    float a2 = std::sin(along * 0.13f + m * 4.1f + 1.3f - warp * 0.7f);
    float a3 = std::sin(along * 0.29f + m * 2.3f + warp * 0.5f) * 0.6f
             + std::sin(along * 0.47f + m * 5.9f + 0.8f) * 0.4f;
    float alongV = a1 * 0.6f + a2 * 0.4f + a3 * 0.28f;
    return std::max(tw_tune::g_v.waveHeight * waveSet
                    * (1.0f + rnd * VARIATION * 0.5f + alongV * VARIATION * 0.7f)
                    * bar(along).k, 0.02f);
}

struct BreakP
{
    float db, b, Ash, p, meanP, crestPeak, yc, yt, H, wBore, Xi, Hb, ycB, ytB, Xc, Wt;
};
static BreakP breakParams(float A, float d)
{
    BreakP P;
    const float gamma = std::max(tw_tune::g_v.breakGamma, 0.1f);
    const float span = 0.13f;                       // twBreakSpan in the ocean's state set
    const float sheet = tw_tune::g_v.lipSheet;
    const float PI = 3.14159265359f;
    P.db = std::pow(A * 3.556f / gamma, 0.8f);
    P.b = (P.db - d) / (P.db * span);
    float shoal = std::pow(10.0f / std::min(std::max(d, 0.35f), 10.0f), 0.25f);
    P.Ash = A * shoal;
    P.p = mixf(1.0f, 3.0f, smoothstepf(-2.5f, 0.0f, P.b));
    P.meanP = 1.0f / std::sqrt((P.p + 0.25f) * PI);
    P.crestPeak = 1.0f + smoothstepf(-1.0f, 0.3f, P.b) * 0.22f;
    P.yc = P.Ash * 2.0f * (1.0f - P.meanP) * P.crestPeak;
    P.yt = P.Ash * -2.0f * P.meanP * P.crestPeak;
    P.H = P.yc - P.yt;
    P.wBore = smoothstepf(0.85f, 1.35f, P.b);
    P.Xi = P.H * 0.8f;
    P.Hb = std::min(P.H * 0.6f, std::max(d, 0.0f) * 0.75f)
         * (smoothstepf(0.0f, 0.3f, d) * 0.7f + 0.3f);
    P.ycB = mixf(P.yc, P.yt * 0.6f + P.Hb, P.wBore);
    P.ytB = mixf(P.yt, P.yt * 0.6f, P.wBore);
    P.Xc = mixf(0.0f, P.Xi - P.Hb * 0.55f, P.wBore) * smoothstepf(0.03f, 0.3f, P.Hb);
    P.Wt = mixf(P.H * mixf(0.25f, 0.55f, smoothstepf(0.1f, 0.9f, P.b)), P.Hb * 0.6f + 0.08f, P.wBore)
         * mixf(0.72f, 1.35f, std::min(std::max(tw_tune::g_v.lipSheet, 0.0f), 1.5f));
    return P;
}

// The cross-section: u in [-0.5, 0.5], crest at 0, u < 0 in front. Returns x (shoreward) and y.
// Mirrors shaderlib.inc::twShoreProfile, including the P6 fold (the arc runs past 90 deg while the
// wave plunges) -- the ribbon's root has to sit on the surface the water mesh draws.
static void profile(float u, float lam, const BreakP& P, float& rx, float& ry)
{
    const float PI = 3.14159265359f, TAU = 6.28318530718f;
    const float curl = tw_tune::g_v.curl;
    float skew = smoothstepf(-3.0f, 0.0f, P.b) * 0.55f;
    float phi = u - skew * (1.0f - std::cos(u * TAU)) / TAU;
    float c = std::max((std::cos(phi * TAU) + 1.0f) * 0.5f, 0.0f);
    float yPre = P.Ash * 2.0f * (std::pow(c, P.p) - P.meanP) * P.crestPeak;
    float Q = smoothstepf(-3.0f, 0.0f, P.b) * 0.25f + 0.1f;
    float xPre = std::sin(u * TAU) * P.Ash * Q;

    const float uf = 0.09f;
    bool inFace = u > -uf;
    float arc = mixf(0.5f, 0.86f, std::min(std::max(curl, 0.0f), 1.5f) / 1.5f);
    arc = mixf(0.5f, arc, smoothstepf(-0.6f, 0.2f, P.b) * (1.0f - smoothstepf(1.0f, 1.6f, P.b)));
    float th = std::min(std::max(-u / uf, 0.0f), 1.0f) * (PI * arc);
    float fx = mixf(1.0f - std::cos(th), std::sin(th), P.wBore);
    float fy = mixf(1.0f - std::sin(th), std::cos(th), P.wBore);
    float sTr = std::min(std::max((-u - uf) / (0.5f - uf), 0.0f), 1.0f);
    float ul = u * lam;
    float xFront = (inFace ? P.Xc + P.Wt * fx : mixf(P.Xc + P.Wt, lam * 0.5f, sTr)) + ul;
    float yFront = inFace ? P.ytB + (P.ycB - P.ytB) * fy : P.ytB;
    float cb = std::pow(std::max((std::cos(u * (TAU * 0.85f)) + 1.0f) * 0.5f, 0.0f), P.p);
    float yBack = P.ytB + (P.ycB - P.ytB) * mixf(cb, std::exp(u * -7.0f), P.wBore);
    float xBack = P.Xc * std::exp(u * -6.0f) * smoothstepf(0.5f, 0.35f, u) + xPre * (1.0f - P.wBore);
    bool front = u < 0.0f;
    float wC = smoothstepf(-0.35f, 0.25f, P.b) * curl;
    rx = mixf(xPre, front ? xFront : xBack, wC);
    ry = mixf(yPre, front ? yFront : yBack, wC);
}

struct Phase
{
    float dirx, diry, exposure, along, s, tshore;
};
static Phase phaseAt(float x, float y, float time)
{
    Phase ph;
    float f[4];
    twShoreField::sampleCpu(x, y, f);
    float len = std::sqrt(f[1] * f[1] + f[2] * f[2]);
    ph.dirx = (len > 1e-5f) ? f[1] / len : 0.0f;
    ph.diry = (len > 1e-5f) ? f[2] / len : -1.0f;
    ph.exposure = std::min(1.0f, len);
    ph.along = x * (-ph.diry) + y * ph.dirx;
    ph.s = (time - f[0]) / std::max(tw_tune::g_v.wavePeriod, 0.5f) + wobbleFast(ph.along);
    ph.tshore = f[3];
    return ph;
}

// ---------------------------------------------------------------- station layout
static void buildStations()
{
    buildWobbleLut();
    struct Pt { float x, y; };
    std::vector<Pt> all;
    for (float xr = -175.0f; xr <= 195.0f; xr += 0.5f)
    {
        const float xl = twWorldX(xr);
        if (islandHeight(xl, 12.0f) > -0.3f) continue;      // no open water in front of this x
        float y = 12.0f, zs = 0.0f;
        bool found = false;
        for (; y > -110.0f; y -= 0.5f)
        {
            if (islandHeight(xl, y) > 0.0f)
            {
                float lo = y, hi = y + 0.5f;                // land at lo, water at hi
                for (int k = 0; k < 16; ++k)
                {
                    const float mid = (lo + hi) * 0.5f;
                    if (islandHeight(xl, mid) > 0.0f) lo = mid; else hi = mid;
                }
                zs = (lo + hi) * 0.5f;
                found = true;
                break;
            }
        }
        if (found) all.push_back(Pt{ xl, zs });
    }
    // break into continuous runs, keep the longest (the main beach)
    std::vector<Pt> pts, run;
    for (size_t k = 0; k < all.size(); ++k)
    {
        if (!run.empty() && (std::fabs(all[k].y - run.back().y) > 3.0f
                             || std::fabs(all[k].x - run.back().x) > 1.01f))
        {
            if (run.size() > pts.size()) pts = run;
            run.clear();
        }
        run.push_back(all[k]);
    }
    if (run.size() > pts.size()) pts = run;
    if (pts.size() < 2) { OSG_WARN << "[Tidewater] breakers: no beach stations" << std::endl; return; }

    // smooth the polyline (the transects should not follow every wiggle of the waterline)
    for (int it = 0; it < 30; ++it)
    {
        std::vector<Pt> nx = pts;
        for (size_t k = 1; k + 1 < pts.size(); ++k)
            nx[k].y = (pts[k - 1].y + 2.0f * pts[k].y + pts[k + 1].y) * 0.25f;
        pts.swap(nx);
    }

    // resample by arc length
    g_stations.clear();
    float acc = 0.0f, next = 0.0f;
    for (size_t k = 1; k < pts.size(); ++k)
    {
        const float ax = pts[k - 1].x, ay = pts[k - 1].y;
        const float bx = pts[k].x, by = pts[k].y;
        const float seg = std::sqrt((bx - ax) * (bx - ax) + (by - ay) * (by - ay));
        if (seg < 1e-5f) continue;
        while (next <= acc + seg && (int)g_stations.size() < 1200)
        {
            const float t = (next - acc) / seg;
            Station st;
            st.x = ax + (bx - ax) * t;
            st.y = ay + (by - ay) * t;
            // seaward = downhill: the terrain gradient points inland, so negate it
            const float e = 1.5f;
            float gx = islandHeight(st.x + e, st.y) - islandHeight(st.x - e, st.y);
            float gy = islandHeight(st.x, st.y + e) - islandHeight(st.x, st.y - e);
            float gl = std::sqrt(gx * gx + gy * gy);
            if (gl > 1e-5f) { st.nx = -gx / gl; st.ny = -gy / gl; }
            else { st.nx = 0.0f; st.ny = 1.0f; }
            st.along = 0.0f;
            g_stations.push_back(st);
            next += STATION_SPACING;
        }
        acc += seg;
    }
    g_ns = (int)g_stations.size();
    if (g_ns < 2) { OSG_WARN << "[Tidewater] breakers: station resample failed" << std::endl; return; }

    // along coordinate (shore field's own definition) for the foam injection mapping
    for (int i = 0; i < g_ns; ++i)
    {
        Phase ph = phaseAt(g_stations[i].x, g_stations[i].y, 0.0f);
        g_stations[i].along = ph.along;
    }
    g_along0 = g_stations[0].along;
    g_along1 = g_stations[g_ns - 1].along;
    if (std::fabs(g_along1 - g_along0) < 1e-3f) g_along1 = g_along0 + 1.0f;
    g_crests.assign((size_t)g_ns * 2, Crest());
    for (size_t i = 0; i < g_crests.size(); ++i)
    {
        Crest& c = g_crests[i];
        c.b = 0.0f; c.H = 0.0f; c.dirx = 0.0f; c.diry = 1.0f; c.trough = 0.0f; c.m = 0.0f;
        c.Hb = c.Wt = c.Xc = c.wBore = 0.0f; c.valid = false;
        c.root[0] = c.root[1] = c.root[2] = 0.0f;
        c.back[0] = c.back[1] = c.back[2] = 0.0f;
    }

    // crest texture: width = stations, height 8 (slot 0 rows 0-3, slot 1 rows 4-7)
    g_crestData.assign((size_t)g_ns * CREST_ROWS * 4, 0.0f);
    g_crestImage = new osg::Image;
    g_crestImage->allocateImage(g_ns, CREST_ROWS, 1, GL_RGBA, GL_FLOAT);
    g_crestImage->setInternalTextureFormat(GL_RGBA32F);
    std::memcpy(g_crestImage->data(), &g_crestData[0], g_crestData.size() * sizeof(float));
    g_crestTex = new osg::Texture2D(g_crestImage.get());
    g_crestTex->setInternalFormat(GL_RGBA32F);
    g_crestTex->setSourceFormat(GL_RGBA);
    g_crestTex->setSourceType(GL_FLOAT);
    g_crestTex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
    g_crestTex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);
    g_crestTex->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
    g_crestTex->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
    // The station count is not a power of two; without this OSG "scales" the image to 512x8 on
    // every apply (and reports an invalid operation), which both costs time and resamples the
    // wave ids that the ribbon's segment validity test compares exactly.
    g_crestTex->setResizeNonPowerOfTwoHint(false);
    g_crestTex->setDataVariance(osg::Object::DYNAMIC);
    g_crestImage->setDataVariance(osg::Object::DYNAMIC);

    OSG_NOTICE << "[Tidewater] Breakers: " << g_ns << " stations every " << STATION_SPACING
               << " m, transect " << TRANSECT_K << " x " << TRANSECT_STEP << " m, along "
               << g_along0 << " .. " << g_along1 << std::endl;
}

// ---------------------------------------------------------------- crest finder
static inline int slotOf(float m)
{
    int mi = (int)std::floor(m);
    return mi & 1;
}
static void processCrest(int station, float px, float py, float m, float time)
{
    Phase ph = phaseAt(px, py, time);
    const float ground = islandHeight(px, py);
    const float depth = g_level - ground;
    const float A = waveAmp(m, ph.along);
    BreakP P = breakParams(A, depth);
    const float env = smoothstepf(26.0f, 13.0f, depth) * sat(ph.exposure * 1.4f);
    if (!(P.b > -0.6f && env > 0.3f && depth > 0.12f)) return;

    // A transect can cross several crests of the same wave parity, and marching seaward they go
    // from the already-collapsed bore (b large) to the still-shoaling wave (b < 0). The reference
    // keeps whichever qualifying crest the loop saw last; here the most interesting one is kept
    // instead -- the crest closest to the plunging phase (b ~ 0.9), because that is the crest whose
    // lip is in the air. Without this the slot ends up holding the bore, whose curtain is already
    // gone (vFade = 0) and the ribbon never draws.
    const int slot = slotOf(m);
    Crest& cr = g_crests[(size_t)station * 2 + slot];
    const float score = std::fabs(P.b - 0.9f);
    if (cr.valid && cr.score <= score) return;

    const float c = std::sqrt(std::min(std::max(depth, 0.3f), 25.0f) * GRAVITY);
    const float lam = c * std::max(tw_tune::g_v.wavePeriod, 0.5f);
    float s0x, s0y, s1x, s1y;
    profile(0.0f, lam, P, s0x, s0y);
    profile(0.4f / lam, lam, P, s1x, s1y);

    cr.valid = true;
    cr.score = score;
    cr.root[0] = px + ph.dirx * (s0x * env);
    cr.root[1] = py + ph.diry * (s0x * env);
    cr.root[2] = g_level + s0y * env;
    cr.b = P.b;
    cr.back[0] = px + ph.dirx * (s1x * env - 0.4f);
    cr.back[1] = py + ph.diry * (s1x * env - 0.4f);
    cr.back[2] = g_level + s1y * env;
    cr.H = (P.yc - P.yt) * env;
    cr.dirx = ph.dirx;
    cr.diry = ph.diry;
    cr.trough = g_level + P.ytB * env;
    // The wave id is kept in [1, 1024] (the reference's `id = m mod 1024 + 1`), not raw: the shore
    // field's arrival times carry a large offset (T ~ 2000 s) and this app's clock starts at 0, so
    // the raw index is negative -- and the ribbon's "this slot holds a crest" test is id > 0.5.
    cr.m = m - std::floor(m / 1024.0f) * 1024.0f + 1.0f;
    cr.Hb = P.Hb * env;
    cr.Wt = P.Wt * env;
    cr.Xc = P.Xc * env;
    cr.wBore = P.wBore;
    cr.valid = true;
}

static void step(float time, float level)
{
    if (!g_ready) return;
    g_level = level;
    ++g_frame;
    // The transects are the one CPU cost that matters (about 2 ms/frame at 60 fps for the whole
    // beach). A crest lives for a second and moves a decimetre in three frames, so stations are
    // marched on a rotating stride instead of every frame; the stored crest of the stations that
    // are skipped is simply reused for those frames (their lip moves at most ~0.15 m).
    const int stride = std::max(1, g_stride);
    for (int i = 0; i < g_ns; ++i)
    {
        if (stride > 1 && ((i + g_frame) % stride) != 0) continue;
        // clear both slots of this station, then march its transect
        g_crests[(size_t)i * 2 + 0].valid = false;
        g_crests[(size_t)i * 2 + 1].valid = false;
        g_crests[(size_t)i * 2 + 0].m = 0.0f;
        g_crests[(size_t)i * 2 + 1].m = 0.0f;
        const Station& st = g_stations[i];
        const float ox = st.x, oy = st.y, nx = st.nx, ny = st.ny;
        float sPrev = phaseAt(ox, oy, time).s;
        for (int k = 1; k < TRANSECT_K; ++k)
        {
            const float dist = (float)k * TRANSECT_STEP;
            const float s = phaseAt(ox + nx * dist, oy + ny * dist, time).s;
            if (std::floor(s) > std::floor(sPrev))
            {
                const float m = std::floor(s);
                // secant refinement on the exact phase
                float lo = dist - TRANSECT_STEP, hi = dist, sLo = sPrev, sHi = s;
                float x = lo + (m - sLo) / std::max(sHi - sLo, 1e-5f) * TRANSECT_STEP;
                for (int it = 0; it < 2; ++it)
                {
                    const float sx = phaseAt(ox + nx * x, oy + ny * x, time).s;
                    if (sx < m) { lo = x; sLo = sx; } else { hi = x; sHi = sx; }
                    x = lo + (m - sLo) / std::max(sHi - sLo, 1e-5f) * (hi - lo);
                }
                processCrest(i, ox + nx * x, oy + ny * x, m, time);
            }
            sPrev = s;
        }
    }
    g_sheets = 0;
    for (int i = 0; i < g_ns * 2; ++i)
        if (g_crests[i].valid && g_crests[i].b > 0.02f && g_crests[i].b < 1.2f) ++g_sheets;

    // TW_BREAKLOG=1: once a second, what the crest finder actually holds. The peak of the b
    // histogram is where the waves are in their life, and the count of curtains is what the ribbon
    // should be drawing.
    {
        static int lastLogFrame = -1000;
        const char* e = std::getenv("TW_BREAKLOG");
        // frame-based, not time-based: a still with TW_T0 pins the clock, so "once a second" would
        // only ever fire on frame 0 (before the rotating transects have filled every station).
        if (e && e[0] == '1' && g_frame >= 30 && g_frame - lastLogFrame >= 60)
        {
            lastLogFrame = g_frame;
            int nValid = 0, nCurtain = 0, nImpact = 0;
            int bucket[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
            float bMin = 1e9f, bMax = -1e9f, bSum = 0.0f;
            for (int i = 0; i < g_ns * 2; ++i)
            {
                const Crest& c = g_crests[i];
                if (!c.valid) continue;
                ++nValid;
                bMin = std::min(bMin, c.b); bMax = std::max(bMax, c.b); bSum += c.b;
                if (c.b > 0.02f && c.b < 1.2f) ++nCurtain;
                if (c.b > 0.86f && c.b < 1.15f) ++nImpact;
                if (c.b < 0.5f) ++bucket[0];
                else if (c.b < 0.86f) ++bucket[1];
                else if (c.b < 0.92f) ++bucket[2];
                else if (c.b < 1.0f) ++bucket[3];
                else if (c.b < 1.15f) ++bucket[4];
                else if (c.b < 1.55f) ++bucket[5];
                else if (c.b < 3.0f) ++bucket[6];
                else ++bucket[7];
            }
            // what the ribbon's own validity test would accept
            int stripsValid = 0, stripsVanish = 0;
            for (int i = 0; i + 1 < g_ns; ++i)
                for (int s = 0; s < 2; ++s)
                {
                    const Crest& a = g_crests[(size_t)i * 2 + s];
                    const Crest& b2 = g_crests[(size_t)(i + 1) * 2 + s];
                    if (a.valid && b2.valid && std::fabs(a.m - b2.m) < 0.5f
                        && a.b < 1.25f && b2.b < 1.25f)
                    {
                        ++stripsValid;
                        if (a.b > 0.12f && b2.b > 0.12f && a.b < 1.0f && b2.b < 1.0f) ++stripsVanish;
                    }
                }
            OSG_NOTICE << "[Tidewater] breakers t=" << time << " valid " << nValid << "/"
                       << g_ns * 2 << " curtains " << nCurtain << " impact " << nImpact
                       << " b " << (nValid ? bMin : 0.0f) << " .. " << (nValid ? bMax : 0.0f)
                       << " mean " << (nValid ? bSum / (float)nValid : 0.0f)
                       << " strips " << stripsValid << " visible " << stripsVanish
                       << " b-buckets " << bucket[0] << " " << bucket[1] << " " << bucket[2]
                       << " " << bucket[3] << " " << bucket[4] << " " << bucket[5] << " "
                       << bucket[6] << " " << bucket[7] << std::endl;
            // the first few curtains that are actually in their plunging phase, so a close-up can
            // be aimed at one (report figure of the overhang)
            int shown = 0;
            for (int i = 0; i < g_ns * 2 && shown < 4; ++i)
            {
                const Crest& c = g_crests[i];
                if (!c.valid || c.b < 0.3f || c.b > 1.1f) continue;
                OSG_NOTICE << "[Tidewater]   curtain st=" << i / 2 << " slot " << (i & 1)
                           << " b " << c.b << " H " << c.H << " root " << c.root[0] << ","
                           << c.root[1] << "," << c.root[2] << " dir " << c.dirx << ","
                           << c.diry << std::endl;
                ++shown;
            }
        }
    }

    // upload (row-major: row r starts at r * NS * 4)
    float* d = &g_crestData[0];
    const int ns = g_ns;
    for (int s = 0; s < 2; ++s)
    {
        float* r0 = d + (size_t)(s * 4 + 0) * ns * 4;
        float* r1 = d + (size_t)(s * 4 + 1) * ns * 4;
        float* r2 = d + (size_t)(s * 4 + 2) * ns * 4;
        float* r3 = d + (size_t)(s * 4 + 3) * ns * 4;
        for (int i = 0; i < ns; ++i)
        {
            const Crest& c = g_crests[(size_t)i * 2 + s];
            const float* root = c.root;
            r0[i * 4 + 0] = root[0]; r0[i * 4 + 1] = root[1];
            r0[i * 4 + 2] = root[2]; r0[i * 4 + 3] = c.valid ? c.b : 0.0f;
            r1[i * 4 + 0] = c.back[0]; r1[i * 4 + 1] = c.back[1];
            r1[i * 4 + 2] = c.back[2]; r1[i * 4 + 3] = c.H;
            r2[i * 4 + 0] = c.dirx; r2[i * 4 + 1] = c.diry;
            r2[i * 4 + 2] = c.trough; r2[i * 4 + 3] = c.valid ? c.m : 0.0f;
            r3[i * 4 + 0] = c.Hb; r3[i * 4 + 1] = c.Wt;
            r3[i * 4 + 2] = c.Xc; r3[i * 4 + 3] = c.wBore;
        }
    }
    if (g_crestImage.valid())
    {
        std::memcpy(g_crestImage->data(), d, g_crestData.size() * sizeof(float));
        g_crestImage->dirty();
    }
    if (g_uSheet.valid()) g_uSheet->set(tw_tune::g_v.lipSheet);
}

// Give any state set the crest field (unit 31: 0-4, 9-10, 15, 17, 21-22, 26-30 are taken).
static void attachCrest(osg::StateSet* ss)
{
    if (!ss || !g_crestTex.valid()) return;
    ss->addUniform(new osg::Uniform("brkCrest", 31));
    ss->setTextureAttributeAndModes(31, g_crestTex.get(), osg::StateAttribute::ON);
    ss->addUniform(new osg::Uniform("brkTexel", osg::Vec2(1.0f / (float)g_ns,
                                                         1.0f / (float)CREST_ROWS)));
    ss->addUniform(new osg::Uniform("brkNS", (float)g_ns));
    ss->addUniform(new osg::Uniform("brkAlong0", g_along0));
    ss->addUniform(new osg::Uniform("brkAlong1", g_along1));
    ss->addUniform(new osg::Uniform("brkSpacing", STATION_SPACING));
}

// ---------------------------------------------------------------- the lip sheet mesh
static void createMesh(osg::Group* root)
{
    if (g_ns < 2)
    {
        OSG_WARN << "[Tidewater] breakers: no ribbon (no stations)" << std::endl;
        return;
    }
    const int nSeg = g_ns - 1;
    const int vertsPerStrip = NV * 2;
    const int nStrips = nSeg * 2;
    const int nVerts = nStrips * vertsPerStrip;

    osg::ref_ptr<osg::Vec3Array> verts = new osg::Vec3Array(nVerts);
    osg::ref_ptr<osg::Vec4Array> stat = new osg::Vec4Array(nVerts);
    osg::ref_ptr<osg::Vec4Array> meta = new osg::Vec4Array(nVerts);
    for (int seg = 0; seg < nSeg; ++seg)
        for (int slot = 0; slot < 2; ++slot)
        {
            const int base = (seg * 2 + slot) * vertsPerStrip;
            for (int side = 0; side < 2; ++side)
            {
                const Station& a = g_stations[seg + side];
                for (int k = 0; k < NV; ++k)
                {
                    const int idx = base + side * NV + k;
                    (*verts)[idx] = osg::Vec3(a.x, a.y, 0.0f);
                    (*stat)[idx] = osg::Vec4(a.x, a.y, a.nx, a.ny);
                    (*meta)[idx] = osg::Vec4((float)seg, (float)slot, (float)side, (float)k);
                }
            }
        }

    osg::ref_ptr<osg::DrawElementsUInt> index = new osg::DrawElementsUInt(GL_TRIANGLES);
    index->reserve((size_t)nStrips * (NV - 1) * 6);
    for (int seg = 0; seg < nSeg; ++seg)
        for (int slot = 0; slot < 2; ++slot)
        {
            const unsigned int v0 = (unsigned int)((seg * 2 + slot) * vertsPerStrip);
            for (int k = 0; k < NV - 1; ++k)
            {
                const unsigned int a = v0 + k, b = v0 + k + 1;
                const unsigned int c = v0 + NV + k, d = v0 + NV + k + 1;
                index->push_back(a); index->push_back(c); index->push_back(b);
                index->push_back(b); index->push_back(c); index->push_back(d);
            }
        }

    osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
    geom->setUseDisplayList(false);
    geom->setUseVertexBufferObjects(true);
    geom->setVertexArray(verts.get());
    geom->setVertexAttribArray(6, stat.get(), osg::Array::BIND_PER_VERTEX);
    geom->setVertexAttribArray(7, meta.get(), osg::Array::BIND_PER_VERTEX);
    geom->addPrimitiveSet(index.get());
    twSetGeometryCullingActive(geom, false);

    g_ribbon = new osg::Geode;
    g_ribbon->setName("Tidewater_BreakerLips");
    g_ribbon->addDrawable(geom.get());
    g_ribbon->setCullingActive(false);

    osg::Program* program = createProgram("breakers.vert", "breakers.frag");
    osg::StateSet* ss = g_ribbon->getOrCreateStateSet();
    if (program)
    {
        program->addBindAttribLocation("aStation", 6);
        program->addBindAttribLocation("aMeta", 7);
        ss->setAttributeAndModes(program, osg::StateAttribute::ON);
    }
    applyCommonUniforms(ss);
    applyShadowUniforms(ss);
    attachCrest(ss);
    // the panel's lip-sheet slider writes this object every frame; share it with the ocean
    if (tw_tune::u_sheet.valid()) ss->addUniform(tw_tune::u_sheet.get());
    else
    {
        g_uSheet = new osg::Uniform("twSheet", tw_tune::g_v.lipSheet);
        g_uSheet->setDataVariance(osg::Object::DYNAMIC);
        ss->addUniform(g_uSheet.get());
    }
    // the SurfFoam lace (density / bubbles / mottle / streaks) stretched down the curtain. Unit 25:
    // the ocean's baked foam pattern lives there too, but this is a different state set (unit 32+
    // is past GL_MAX_TEXTURE_IMAGE_UNITS on this driver).
    ss->addUniform(new osg::Uniform("brkLace", 25));
    if (g_tex.foamPattern.valid())
        ss->setTextureAttributeAndModes(25, g_tex.foamPattern.get(), osg::StateAttribute::ON);
    ss->setMode(GL_BLEND, osg::StateAttribute::ON);
    ss->setAttributeAndModes(new osg::BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA));
    ss->setAttributeAndModes(new osg::Depth(osg::Depth::LESS, 0.0, 1.0, false));
    ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    {
        // TW_BRK_DEBUG / TW_BRK_PUSH, live from the panel's 调试通道 and 岸线 pages.
        const float dv = tw_tune::g_v.brkDebug;
        // debug 1: magenta curtains with the depth test off (tells "hidden behind the water" from
        // "alpha/shape makes it invisible")
        if (dv > 0.5f && dv < 1.5f) ss->setMode(GL_DEPTH_TEST, osg::StateAttribute::OFF);
        tw_tune::u_brkDebug = new osg::Uniform("twBrkDebug", dv);
        ss->addUniform(tw_tune::u_brkDebug.get());
        tw_tune::u_brkPush = new osg::Uniform("twBrkPush", tw_tune::g_v.brkPush);
        ss->addUniform(tw_tune::u_brkPush.get());
    }
    ss->setRenderBinDetails(4, "RenderBin");
    if (root) root->addChild(g_ribbon.get());

    OSG_NOTICE << "[Tidewater] Breaker lips: " << nStrips << " strips, " << nVerts
               << " verts, " << index->size() / 3 << " tris" << std::endl;
}

static void build()
{
    buildStations();
    if (const char* e = std::getenv("TW_BRK_STRIDE")) g_stride = std::max(1, std::atoi(e));
    g_ready = (g_ns >= 2);
}

// TW_BRKLOG2=1: one readback of the uploaded crest texture at frame 60, next to the CPU copy. The
// ribbon's validity test compares the wave id in row 2, so a mismatch between upload and CPU data
// would silently drop every strip.
struct TwCrestProbe : public osg::Camera::DrawCallback
{
    void operator()(osg::RenderInfo& renderInfo) const override
    {
#if defined(OSG_GLES1_AVAILABLE) || defined(OSG_GLES2_AVAILABLE) || defined(OSG_GLES3_AVAILABLE)
        // TW_BRKLOG2 reads the crest texture back with glGetTexImage, which GLES does not provide.
        // It is a debugging aid only, so the whole probe is compiled out on GLES.
        (void)renderInfo;
#else
        if (!g_ready) return;
        static int frame = 0;
        if (++frame != 60) return;
        const char* e = std::getenv("TW_BRKLOG2");
        if (!e || !e[0]) return;
        osg::State* state = renderInfo.getState();
        if (!state || !g_crestTex.valid()) return;
        osg::Texture::TextureObject* to = g_crestTex->getTextureObject(state->getContextID());
        if (!to) { OSG_NOTICE << "[Tidewater] crest probe: no texture object" << std::endl; return; }
        std::vector<float> buf((size_t)g_ns * CREST_ROWS * 4);
        GLint prev = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev);
        glBindTexture(GL_TEXTURE_2D, to->id());
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_FLOAT, &buf[0]);
        glBindTexture(GL_TEXTURE_2D, (GLuint)prev);
        for (int i = 10; i < g_ns; i += 97)
        {
            OSG_NOTICE << "[Tidewater] crest st=" << i << " cpu root " << g_crests[i * 2].root[0]
                       << "," << g_crests[i * 2].root[1] << "," << g_crests[i * 2].root[2]
                       << " b " << g_crests[i * 2].b << " m " << g_crests[i * 2].m << std::endl;
            for (int r = 0; r < 8; ++r)
            {
                const float* p = &buf[((size_t)r * g_ns + i) * 4];
                OSG_NOTICE << "[Tidewater]   gpu row" << r << " = " << p[0] << " " << p[1]
                           << " " << p[2] << " " << p[3] << std::endl;
            }
        }
#endif
    }
};
static void installProbe(osg::Camera* post)
{
#if OSG_VERSION_GREATER_THAN(3, 5, 9)
    if (post) post->addFinalDrawCallback(new TwCrestProbe);
#else
    if (post) { post->setFinalDrawCallback(new TwCrestProbe);
        OSG_WARN << "[Tidewater] chaining final draw callbacks requires OSG 3.6.0+" << std::endl; }
#endif
}
} // namespace twBreakers

#endif

