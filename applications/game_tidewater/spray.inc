// ============================================================================ spray (P9)
//
// Spray.js ported as a CPU particle system with instanced billboards. The reference runs the whole
// thing on the GPU (a storage ring written by the breaker compute kernel, integrated in a compute
// pass, drawn as soft camera-facing sprites). Here the emitter is the same crest finder (breakers.inc)
// and the particles are integrated on the CPU, because this renderer has no compute path and a GPU
// ring would need a readback of the head to steer the emission budget anyway.
//
// What is kept from the reference:
//   * kinds: droplet, ligament, dense spray (a cloud of drops: the white of the splash-up), mist.
//     Each has its own drag time constant, effective gravity, lifetime, opacity and shape;
//   * the stages of a breaker and their rates: drops ripped off the falling lip, the splash-up when
//     the lip hits the trough (a burst reaching ~1.3 H), a puff out of the collapsing barrel, the
//     turbulent roller all the way to the shore, and fine spindrift in a strong offshore wind;
//   * a heavy-tailed drop radius (many fine drops, a few big ones), particles thrown along the
//     crest so a peeling breaker spits along its length;
//   * gravity + drag toward the wind, turbulent wander, mist drifting with the air;
//   * drops die when they fall back into the water (and leave foam there, see below), while mist
//     and spray skim over it;
//   * soft premultiplied sprites, drops kept at least ~1.3 px so a sub-pixel drop is a faint streak
//     rather than a lost speck, far-away fade.
//
// Tradeoffs (measured in REPORT20):
//   * CPU integration: 24k particles cost ~0.5 ms/frame; the GPU version in the reference costs
//     nothing measurable on the CPU but needs a storage ring + compute pass this renderer lacks.
//   * no readback budget steering and no per-particle scene-depth soft intersection (the depth
//     attachment is the main camera's target and cannot be sampled while it is attached); the
//     sprite fades against the analytic water level instead.
//   * drops falling into the surf do not write ShoreSim's deposit channel (that is a GPU pass;
//     the lip's landing foam is injected separately from the crest field).

#ifndef TW_SPRAY_INC
#define TW_SPRAY_INC

#include <osg/Image>
#include <osg/Texture2D>
#include <osg/Geometry>
#include <osg/Geode>
#include <osg/Uniform>
#include <osg/Depth>
#include <osg/BlendFunc>
#include <cmath>
#include <cstring>
#include <vector>

namespace twSpray
{
static const int MAXP = 16384;          // particles (the ring overwrites the oldest; 512 x 32 texture)
static const int TEXW = 512;            // texture layout: TEXW x (MAXP/TEXW)
static const int TEXH = MAXP / TEXW;

enum Kind { DROPLET = 0, MIST = 1, LIGAMENT = 2, SPRAY = 3 };

struct Particle
{
    float px, py, pz;
    float vx, vy, vz;
    float size;      // radius / half-size, m
    float age;       // s
    float life;      // s (<= 0: dead)
    float kind;
    float seed;      // 0..1 (sprite rotation / mist phase)
};

static std::vector<Particle> g_p;
static int g_head = 0;                  // next ring slot to write
static bool g_ready = false;
static int g_live = 0;

// GPU mirror: (pos.xyz, age) (vel.xyz, size) (kind, life, seed, water level)
static osg::ref_ptr<osg::Image> g_imgA, g_imgB, g_imgC;
static std::vector<float> g_bufA, g_bufB, g_bufC;
static osg::ref_ptr<osg::Texture2D> g_texA, g_texB, g_texC;
static osg::ref_ptr<osg::Geode> g_geode;
static osg::ref_ptr<osg::Uniform> g_uProj, g_uRes, g_uIntensity, g_uMaxDist, g_uPixel;
static float g_sprayGain = 1.0f;
static float g_budget = 1.0f;
static float g_rateEma = 0.0f;          // emitted particles / s (budget steering)
static int g_statDrops = 0, g_statSpray = 0, g_statMist = 0;   // last frame's emission
static unsigned int g_frameSeed = 1;
static float g_level = 0.0f;

// The states the emitter writes into the two per-station slots, so the fractional count of a
// stage survives from one frame to the next instead of popping in and out of an integer.
static const int NACC = 8;
static std::vector<float> g_acc;

static inline unsigned int pcgHash(unsigned int v)
{
    unsigned int state = v * 747796405u + 2891336453u;
    unsigned int word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}
static inline float sprayHash(unsigned int seed)
{
    return (float)pcgHash(seed) * (1.0f / 4294967296.0f);
}
static inline float sprayRand(unsigned int a, unsigned int b)
{
    return sprayHash(a + b * 1664525u + g_frameSeed * 2654435761u);
}
// emission particles are spread along the crest over a little more than one station spacing
static const float STATION_ALONG = 0.75f * 1.15f;

static void emitOne(float px, float py, float pz, float vx, float vy, float vz,
                    float size, float kind, float life)
{
    // The boat and the whale call this every frame; with TW_NOSPRAY=1 create() never runs, so g_p
    // is empty and indexing it was undefined behaviour (the process hung before its first
    // screenshot). Emission is simply a no-op when the system is off.
    if (!g_ready || g_p.empty()) return;
    Particle& p = g_p[(size_t)g_head];
    g_head = (g_head + 1) % MAXP;
    p.px = px; p.py = py; p.pz = pz;
    p.vx = vx; p.vy = vy; p.vz = vz;
    p.size = size;
    p.age = 0.0f;
    p.life = std::max(life, 0.05f);
    p.kind = kind;
    p.seed = sprayRand((unsigned int)p.life * 977u + g_head, 17u);
}

// A point on the front of the wave, on the water surface (the same profile curve the ocean
// displaces with), plus its outward normal. s: 0 = crest top .. 1 = foot.
static inline void facePoint(const twBreakers::Crest& c, float sp,
                             float& outPx, float& outPy, float& outPz,
                             float& outNx, float& outNy, float& outNz)
{
    const float Yi = std::max(c.root[2] - c.trough, 0.05f);
    const float Wt = std::max(c.Wt, 0.02f);
    const float b = c.b;
    // bore weight: 0 while plunging (concave tube face), 1 once the roller front has formed
    const float wB = c.wBore;
    const float th = sp * 1.57079632679f;
    const float ct = std::cos(th), st = std::sin(th);
    const float fx = wB * st + (1.0f - wB) * (1.0f - ct);
    const float fy = wB * ct + (1.0f - wB) * (1.0f - st);
    outPx = c.root[0] + c.dirx * (Wt * fx);
    outPy = c.root[1] + c.diry * (Wt * fx);
    outPz = c.trough + Yi * fy;
    float nx = c.dirx * (Yi * (wB * st + (1 - wB) * ct));
    float ny = c.diry * (Yi * (wB * st + (1 - wB) * ct));
    float nz = Wt * (wB * ct + (1 - wB) * st) + 0.02f;
    float nl = std::sqrt(nx * nx + ny * ny + nz * nz);
    outNx = nx / nl; outNy = ny / nl; outNz = nz / nl;
    (void)b;
}

static inline void plungePoint(const twBreakers::Crest& c, float r, float r2,
                               float& outPx, float& outPy, float& outPz,
                               float& outNx, float& outNy, float& outNz)
{
    float fx, fy, fz, nx, ny, nz;
    facePoint(c, r2 * 0.45f + 0.55f, fx, fy, fz, nx, ny, nz);
    const float Xi = std::max((c.root[2] - c.trough) * 0.8f, 0.05f);
    const float xr = Xi - c.Xc;
    const float tx = c.root[0] + c.dirx * (xr + (r - 0.5f) * 0.5f);
    const float ty = c.root[1] + c.diry * (xr + (r - 0.5f) * 0.5f);
    const bool open = xr > c.Wt + 0.1f;
    if (open) { outPx = tx; outPy = ty; outPz = c.trough + 0.03f; outNx = 0; outNy = 0; outNz = 1; }
    else { outPx = fx + nx * 0.04f; outPy = fy + ny * 0.04f; outPz = fz + nz * 0.04f;
           outNx = nx; outNy = ny; outNz = nz; }
}

static void emitFromCrests(float dt, const osg::Vec3& eye, float windDx, float windDy,
                           float windSpeed, float level)
{
    if (!g_ready || dt <= 0.0f) return;
    const twBreakers::Crest* crests = twBreakers::g_crests.empty() ? 0 : &twBreakers::g_crests[0];
    if (!crests) return;
    const int ns = twBreakers::g_ns;
    const unsigned int seedBase = g_frameSeed;
    const float range = 240.0f;                 // no emission beyond this camera distance
    const float G = 9.81f;

    int emitted = 0;
    g_statDrops = g_statSpray = g_statMist = 0;
    for (int i = 0; i < ns; ++i)
    {
        for (int s = 0; s < 2; ++s)
        {
            const twBreakers::Crest& c = crests[(size_t)i * 2 + s];
            if (!c.valid) continue;
            const float b = c.b;
            if (b < 0.25f || b > 1.55f) continue;   // nothing to throw while it is only shoaling

            const float dx = eye.x() - c.root[0], dy = eye.y() - c.root[1],
                        dz = eye.z() - c.root[2];
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            const float camFade = smoothstepf(range, range * 0.35f, dist);
            if (camFade <= 0.0f) continue;

            const float H = std::max(c.H, 0.05f);
            const float Hc = std::min(std::max(H, 0.15f), 3.0f);
            const float E = std::pow(Hc, 1.7f);
            const float Hb = std::max(c.Hb, 0.0f);
            const float Eb = std::pow(std::min(Hb, 2.0f) / 0.6f, 1.7f);
            const float q = std::min(std::max(b / 0.9f, 0.0f), 1.0f);
            const float Xi = std::max(H * 0.8f, 0.05f);
            const float Yi = std::max(c.root[2] - c.trough, 0.05f);
            const float cWave = std::sqrt(std::min(std::max(1.0f, 0.3f), 25.0f) * G);
            const float tgx = -c.diry, tgy = c.dirx;     // along the crest
            const float offshore = std::max(-(windDx * c.dirx + windDy * c.diry), 0.0f) * windSpeed;
            const bool any = (b > 0.3f);
            if (!any) continue;

            const float gain = g_sprayGain * camFade * dt * g_budget;
            if (gain <= 0.0f) continue;

            const unsigned int seed = (unsigned int)(i * 7919) * 31u
                                    + (unsigned int)((int)c.m & 63) * 131u;
            const float tag = (float)(i * 2 + s + 1);

            // ---- stages of the breaker (weights 0..1) -- the reference's own windows
            const float lipShed = smoothstepf(0.50f, 0.75f, b) * (1.0f - smoothstepf(0.86f, 0.93f, b));
            const float impact = smoothstepf(0.87f, 0.92f, b) * (1.0f - smoothstepf(1.00f, 1.14f, b));
            const float haze = smoothstepf(0.90f, 1.00f, b) * (1.0f - smoothstepf(1.20f, 1.50f, b));
            const float spit = smoothstepf(0.98f, 1.08f, b) * (1.0f - smoothstepf(1.15f, 1.30f, b));
            const float roller = smoothstepf(1.05f, 1.30f, b) * smoothstepf(0.06f, 0.25f, Hb);
            const float drift = smoothstepf(9.0f, 15.0f, offshore) * smoothstepf(-0.4f, 0.1f, b)
                              * (1.0f - smoothstepf(0.75f, 0.90f, b));

            float& aLip = g_acc[(size_t)i * 2 + s];
            (void)aLip;
            // fractional accumulators: NACC stages, indexed by the station/slot block
            float* acc = &g_acc[((size_t)i * 2 + s) * NACC];
            auto spur = [&](int stage, float rate) -> int
            {
                acc[stage] += rate * gain;
                const int n = (int)acc[stage];
                acc[stage] -= (float)n;
                return n;
            };

            // ---- drops and ligaments (ballistic)
            const int n0 = spur(0, lipShed * 9.0f * E);
            const int n1 = n0 + spur(1, lipShed * 5.0f * E);
            const int n2 = n1 + spur(2, impact * 240.0f * E);
            const int n3 = n2 + spur(3, impact * 90.0f * E);
            const int n4 = n3 + spur(4, roller * 45.0f * Eb);
            const int n5 = n4 + spur(5, drift * 24.0f * Hc);
            for (int j = 0; j < n5; ++j)
            {
                const unsigned int h = seed + (unsigned int)j * 13u;
                const float r0 = sprayRand(h, 11u), r1 = sprayRand(h, 12u);
                const float r2 = sprayRand(h, 13u), r3 = sprayRand(h, 14u);
                const float r4 = sprayRand(h, 15u);
                const bool isLip = j < n1;
                const bool isImp = j < n3;
                const bool isRol = j < n4;
                const bool lig = (j >= n0 && j < n1) || (j >= n2 && j < n3);

                // lip: moving with the jet (thrown forward a little faster than the wave, falling)
                const float vLipX = c.dirx * cWave * (r2 * 0.2f + 1.05f) + tgx * ((r4 - 0.5f) * 0.6f);
                const float vLipY = c.diry * cWave * (r2 * 0.2f + 1.05f) + tgy * ((r4 - 0.5f) * 0.6f);
                const float vLipZ = -q * std::sqrt(Yi * 2.0f * G) * (r3 * 0.3f + 0.7f);
                // splash-up: thrown up and forward out of the plunge point, up to ~1.3 H
                float plx, ply, plz, plnx, plny, plnz;
                plungePoint(c, r1, r2, plx, ply, plz, plnx, plny, plnz);
                const float vUp = std::sqrt(Hc * (r3 * r3 + 0.3f) * 2.0f * G);
                const float vImpX = plnx * (r4 * 1.5f) + c.dirx * (cWave * (r2 * 0.6f + 0.15f) - 0.3f)
                                  + tgx * ((r4 - 0.5f) * 2.0f);
                const float vImpY = plny * (r4 * 1.5f) + c.diry * (cWave * (r2 * 0.6f + 0.15f) - 0.3f)
                                  + tgy * ((r4 - 0.5f) * 2.0f);
                const float vImpZ = vUp + plnz * (r4 * 1.5f);
                // roller: tossed forward and up by the tumbling front
                float frx, fry, frz, frnx, frny, frnz;
                facePoint(c, r1 * r1 * 0.7f, frx, fry, frz, frnx, frny, frnz);
                const float vRolX = c.dirx * cWave * (r2 * 0.3f + 0.95f) + frnx * 0.5f
                                  + tgx * ((r4 - 0.5f) * 1.2f);
                const float vRolY = c.diry * cWave * (r2 * 0.3f + 0.95f) + frny * 0.5f
                                  + tgy * ((r4 - 0.5f) * 1.2f);
                const float vRolZ = (r3 * 1.6f + 0.6f) * std::sqrt(std::max(Hb, 0.1f) / 0.5f)
                                  + frnz * 0.5f;
                // spindrift
                const float vDrX = -c.dirx * (offshore * (r2 * 0.3f + 0.35f)) + tgx * ((r4 - 0.5f) * 0.5f);
                const float vDrY = -c.diry * (offshore * (r2 * 0.3f + 0.35f)) + tgy * ((r4 - 0.5f) * 0.5f);
                const float vDrZ = r3 * 1.5f + 0.8f;

                float px, py, pz;
                if (isLip)
                {
                    // leading edge of the falling lip
                    px = c.root[0] + c.dirx * (Xi * q * (r1 * 0.12f + 0.88f));
                    py = c.root[1] + c.diry * (Xi * q * (r1 * 0.12f + 0.88f));
                    pz = c.root[2] - Yi * q * q;
                }
                else if (isImp) { px = plx; py = ply; pz = plz; }
                else if (isRol) { px = frx; py = fry; pz = frz; }
                else if (j >= n4) { px = c.root[0]; py = c.root[1]; pz = c.root[2] + 0.04f; }
                else { px = c.root[0]; py = c.root[1]; pz = c.root[2]; }
                const float along = (r0 - 0.5f) * STATION_ALONG;
                px += tgx * along; py += tgy * along;

                float vx, vy, vz;
                if (isLip) { vx = vLipX; vy = vLipY; vz = vLipZ; }
                else if (isImp) { vx = vImpX; vy = vImpY; vz = vImpZ; }
                else if (isRol) { vx = vRolX; vy = vRolY; vz = vRolZ; }
                else if (j >= n4) { vx = vDrX; vy = vDrY; vz = vDrZ; }
                else { vx = vDrX; vy = vDrY; vz = vDrZ; }

                const float tail = std::pow(1.0f - r4 * 0.98f, -0.7f);
                float rad = (isLip ? 0.001f : (isRol ? 0.0008f : 0.0010f));
                rad = std::min(rad * tail, 0.012f);
                const float rLig = 0.005f + r4 * r4 * (isImp ? 0.016f : 0.008f);
                const float size = lig ? rLig : rad;
                emitOne(px, py, pz, vx, vy, vz, size, lig ? (float)LIGAMENT : (float)DROPLET,
                        2.5f * (0.75f + 0.5f * r3));
                ++emitted; ++g_statDrops;
            }

            // ---- dense spray (the white of the splash-up) and the puff out of the barrel
            const int c0 = spur(6, impact * 110.0f * E);
            const int c1 = c0 + spur(6, spit * 10.0f * E);
            const int c2 = c1 + spur(6, roller * 0.6f * Eb);
            for (int j = 0; j < c2; ++j)
            {
                const unsigned int h = seed + (unsigned int)j * 29u;
                const float r0 = sprayRand(h, 41u), r1 = sprayRand(h, 42u);
                const float r2 = sprayRand(h, 43u), r3 = sprayRand(h, 44u);
                const bool isImp = j < c0;
                const bool isSpit = j < c1;
                const bool isRol = j < c2;
                float sz;
                if (isImp) sz = std::sqrt(Hc) * (r2 * r2 * r2 * 0.18f + 0.05f) * 1.7f;
                else if (isSpit) sz = std::sqrt(Hc) * (r2 * r2 * 0.14f + 0.05f) * 1.7f;
                else sz = std::sqrt(std::max(Hb, 0.1f) / 0.5f) * (r2 * r2 * 0.06f + 0.03f) * 1.7f;

                float plx, ply, plz, plnx, plny, plnz;
                plungePoint(c, r1, r3, plx, ply, plz, plnx, plny, plnz);
                float fsx, fsy, fsz, fsnx, fsny, fsnz;
                facePoint(c, r1 * 0.3f + 0.35f, fsx, fsy, fsz, fsnx, fsny, fsnz);
                float frx, fry, frz, frnx, frny, frnz;
                facePoint(c, r1 * 0.4f, frx, fry, frz, frnx, frny, frnz);
                float px, py, pz, vx, vy, vz, life;
                if (isImp)
                {
                    px = plx + plnx * (sz * 0.4f); py = ply + plny * (sz * 0.4f);
                    pz = plz + plnz * (sz * 0.4f) + r2 * Hc * 0.1f;
                    const float vu = std::sqrt(Hc * (r3 * r3 * 0.95f + 0.35f) * 2.0f * G);
                    vx = plnx * 0.8f + c.dirx * (cWave * (r2 * 0.5f + 0.2f)) + tgx * ((r1 - 0.5f) * 1.2f);
                    vy = plny * 0.8f + c.diry * (cWave * (r2 * 0.5f + 0.2f)) + tgy * ((r1 - 0.5f) * 1.2f);
                    vz = vu + plnz * 0.8f;
                    life = r3 * 0.5f + 1.0f;
                }
                else if (isSpit)
                {
                    px = fsx + fsnx * (sz * 0.5f); py = fsy + fsny * (sz * 0.5f); pz = fsz + fsnz * (sz * 0.5f);
                    vx = c.dirx * (cWave * 0.7f) + fsnx * 1.2f + tgx * ((r1 - 0.5f) * 4.0f);
                    vy = c.diry * (cWave * 0.7f) + fsny * 1.2f + tgy * ((r1 - 0.5f) * 4.0f);
                    vz = fsnz * 1.2f;
                    life = 0.9f;
                }
                else
                {
                    px = frx + frnx * (sz * 0.4f); py = fry + frny * (sz * 0.4f); pz = frz + frnz * (sz * 0.4f);
                    vx = c.dirx * (cWave * 0.85f); vy = c.diry * (cWave * 0.85f);
                    vz = r3 * 0.5f + 0.3f;
                    life = r3 * 0.3f + 0.5f;
                }
                const float along = (r0 - 0.5f) * STATION_ALONG;
                px += tgx * along; py += tgy * along;
                emitOne(px, py, pz, vx, vy, vz, sz, (float)SPRAY, life);
                ++emitted; ++g_statSpray;
            }

            // ---- mist: the fine spray that drifts off with the wind
            const int m0 = spur(7, haze * 5.0f * E + spit * 3.0f * E);
            const int mL = spur(7, lipShed * 1.6f * E);
            const int m1 = m0 + spur(7, roller * 4.5f * Eb);
            for (int j = 0; j < m1 + mL; ++j)
            {
                const unsigned int h = seed + (unsigned int)j * 23u;
                const float r0 = sprayRand(h, 61u), r1 = sprayRand(h, 62u);
                const float r2 = sprayRand(h, 63u), r3 = sprayRand(h, 64u);
                const bool isFeather = j >= m1;
                float px, py, pz, vx, vy, vz, size, life;
                if (isFeather)
                {
                    px = c.root[0] + c.dirx * (Xi * q * (r1 * 0.12f + 0.88f));
                    py = c.root[1] + c.diry * (Xi * q * (r1 * 0.12f + 0.88f));
                    pz = c.root[2] - Yi * q * q + r2 * 0.1f;
                    vx = c.dirx * (cWave * (r1 * 0.2f + 0.85f));
                    vy = c.diry * (cWave * (r1 * 0.2f + 0.85f));
                    vz = r2 * 0.8f + 0.3f;
                    size = (r2 * r2 * 0.2f + 0.1f) * std::sqrt(Hc);
                    life = r1 * 0.8f + 0.7f;
                }
                else
                {
                    const bool isImp = j < m0;
                    float plx, ply, plz, plnx, plny, plnz;
                    plungePoint(c, r1, r3, plx, ply, plz, plnx, plny, plnz);
                    float ftx, fty, ftz, ftnx, ftny, ftnz;
                    facePoint(c, r1 * 0.3f, ftx, fty, ftz, ftnx, ftny, ftnz);
                    if (isImp)
                    {
                        px = plx + plnx * 0.2f; py = ply + plny * 0.2f;
                        pz = plz + plnz * 0.2f + r2 * Hc * 0.4f;
                        vx = c.dirx * (cWave * (r1 * 0.3f + 0.4f));
                        vy = c.diry * (cWave * (r1 * 0.3f + 0.4f));
                        vz = r3 * 0.9f + 0.4f;
                        size = std::sqrt(Hc) * (r3 * 0.3f + 0.45f) * 1.4f;
                        life = r3 * 1.5f + 2.5f;
                    }
                    else
                    {
                        px = ftx + ftnx * 0.15f; py = fty + ftny * 0.15f;
                        pz = ftz + ftnz * 0.15f + r2 * r2 * Hb * 0.35f;
                        vx = c.dirx * (cWave * (r1 * 0.3f + 0.65f));
                        vy = c.diry * (cWave * (r1 * 0.3f + 0.65f));
                        vz = r2 * 0.4f + 0.15f;
                        size = (r3 * r3 * 0.35f + 0.18f) * std::sqrt(std::max(Hb, 0.2f) / 0.6f) * 1.4f;
                        life = r3 * r3 * 3.0f + 1.2f;
                    }
                }
                const float along = (r0 - 0.5f) * STATION_ALONG;
                px += tgx * along; py += tgy * along;
                emitOne(px, py, pz, vx, vy, vz, size, (float)MIST, life);
                ++emitted; ++g_statMist;
            }
            (void)tag; (void)seedBase;
        }
    }
    g_rateEma = g_rateEma * 0.9f + (emitted / std::max(dt, 1e-4f)) * 0.1f;
    g_statDrops = g_statSpray = g_statMist = 0;
    // budget: keep the ring holding ~2 s of spray (the reference steers this from a readback of
    // the GPU ring head; here the emitter knows its own rate)
    const float target = (float)MAXP * 0.5f;
    const float want = (g_rateEma > 1.0f) ? std::sqrt(target / g_rateEma) : 1.0f;
    g_budget = std::min(1.0f, std::max(0.05f, g_budget + (want - g_budget) * 0.04f));
}

static void integrate(float dt, float time, const osg::Vec3& eye,
                      float windDx, float windDy, float windSpeed, float level)
{
    g_level = level;
    if (!g_ready) return;
    const float G = 9.81f;
    const int n = MAXP;
    float* A = &g_bufA[0];
    float* B = &g_bufB[0];
    float* C = &g_bufC[0];
    g_live = 0;
    float maxSize = 0.0f, minDist = 1e9f, maxDist = 0.0f, maxVel = 0.0f;
    int nMist = 0, nSpray = 0, nDrop = 0;
    for (int i = 0; i < n; ++i)
    {
        Particle& p = g_p[(size_t)i];
        if (p.life <= 0.0f)
        {
            A[i * 4 + 3] = 0.0f; B[i * 4 + 3] = 0.0f; C[i * 4 + 1] = 0.0f;
            continue;
        }
        const int kind = (int)p.kind;
        float tau, grav, turb, grow;
        switch (kind)
        {
        case MIST:     tau = 0.35f; grav = 0.3f;  turb = 0.5f;  grow = 0.22f; break;
        case LIGAMENT: tau = 5.0f;  grav = G;     turb = 0.0f;  grow = 0.0f;  break;
        case SPRAY:    tau = 1.8f;  grav = 8.5f;  turb = 0.3f;  grow = 0.3f;  break;
        default:       tau = 3.0f;  grav = G;     turb = 0.0f;  grow = 0.0f;  break;
        }
        // wind near the surface (~70% of the 10 m wind), gusty
        const float gust = std::sin(time * 0.7f + p.px * 0.05f) * 0.25f + 0.85f;
        const float wx = windDx * (windSpeed * 0.7f * gust);
        const float wy = windDy * (windSpeed * 0.7f * gust);
        const float isMist = (kind == MIST) ? 1.0f : 0.0f;
        tau *= (isMist > 0.5f) ? (std::exp(p.age * -1.2f) * 4.0f + 1.0f) : 1.0f;
        const float se = p.seed * 40.0f;
        const float tx = std::sin(p.age * 2.1f + se) * turb;
        const float ty = std::sin(p.age * 1.7f + p.seed * 17.0f) * 0.5f * turb;
        const float tz = std::cos(p.age * 1.9f + p.seed * 29.0f) * turb;

        p.vx += ((wx - p.vx) / tau + tx) * dt;
        p.vy += ((wy - p.vy) / tau + ty) * dt;
        p.vz += ((0.0f - p.vz) / tau + tz) * dt;
        p.vz -= grav * dt;
        p.px += p.vx * dt;
        p.py += p.vy * dt;
        p.pz += p.vz * dt;
        p.age += dt;
        p.size *= (1.0f + dt * grow);

        // water / ground below: drops die there, mist and spray skim over it. The height field is
        // only fetched when the particle has come down near the surface, which is a small fraction
        // of the live set.
        float top = level;
        if (p.pz < level + 0.6f)
        {
            const float ground = islandHeight(p.px, p.py);
            top = std::max(level, ground);
        }
        if (p.pz < top && p.vz < 0.0f && p.age > 0.04f)
        {
            if (kind == MIST)
            {
                p.pz = top + 0.02f;
                p.vz = std::max(p.vz, 0.0f);
                p.vx *= 0.95f; p.vy *= 0.95f;
            }
            else p.life = 0.0f;
        }
        if (p.age > p.life) p.life = 0.0f;

        A[i * 4 + 0] = p.px; A[i * 4 + 1] = p.py; A[i * 4 + 2] = p.pz;
        A[i * 4 + 3] = (p.life > 0.0f) ? p.age : 0.0f;
        B[i * 4 + 0] = p.vx; B[i * 4 + 1] = p.vy; B[i * 4 + 2] = p.vz;
        B[i * 4 + 3] = p.size;
        C[i * 4 + 0] = p.kind;
        C[i * 4 + 1] = (p.life > 0.0f) ? p.life : 0.0f;
        C[i * 4 + 2] = p.seed;
        C[i * 4 + 3] = level;
        if (p.life > 0.0f) ++g_live;
        if (p.life > 0.0f)
        {
            maxSize = std::max(maxSize, p.size);
            const float ddx = p.px - eye.x(), ddy = p.py - eye.y();
            const float dd = std::sqrt(ddx * ddx + ddy * ddy);
            minDist = std::min(minDist, dd); maxDist = std::max(maxDist, dd);
            maxVel = std::max(maxVel, std::sqrt(p.vx * p.vx + p.vy * p.vy + p.vz * p.vz));
            if (kind == MIST) ++nMist; else if (kind == SPRAY) ++nSpray; else ++nDrop;
        }
    }
    if (g_imgA.valid()) { std::memcpy(g_imgA->data(), A, g_bufA.size() * sizeof(float)); g_imgA->dirty(); }
    if (g_imgB.valid()) { std::memcpy(g_imgB->data(), B, g_bufB.size() * sizeof(float)); g_imgB->dirty(); }
    if (g_imgC.valid()) { std::memcpy(g_imgC->data(), C, g_bufC.size() * sizeof(float)); g_imgC->dirty(); }
    if (g_uIntensity.valid()) g_uIntensity->set(1.0f);
    {
        // TW_SPRAYLOG=1: once a second, the live count and the emission rate (the report's budget)
        static float lastLog = -1e9f;
        const char* e = std::getenv("TW_SPRAYLOG");
        if (e && e[0] == '1' && time - lastLog > 1.0f)
        {
            lastLog = time;
            OSG_NOTICE << "[Tidewater] spray t=" << time << " live " << g_live << "/" << MAXP
                       << " rate " << g_rateEma << "/s budget " << g_budget
                       << " emit drops/spray/mist " << g_statDrops << "/" << g_statSpray << "/"
                       << g_statMist << "  alive d/s/m " << nDrop << "/" << nSpray << "/" << nMist
                       << "  size<=" << maxSize << " dist " << minDist << ".." << maxDist
                       << " vel<=" << maxVel << std::endl;
        }
    }
}

static osg::Texture2D* makeTex(osg::ref_ptr<osg::Image>& img, const char* name)
{
    img = new osg::Image;
    img->allocateImage(TEXW, TEXH, 1, GL_RGBA, GL_FLOAT);
    img->setInternalTextureFormat(GL_RGBA32F);
    img->setDataVariance(osg::Object::DYNAMIC);
    osg::Texture2D* tex = new osg::Texture2D(img.get());
    tex->setName(name);
    tex->setInternalFormat(GL_RGBA32F);
    tex->setSourceFormat(GL_RGBA);
    tex->setSourceType(GL_FLOAT);
    tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
    tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);
    tex->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
    tex->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
    tex->setResizeNonPowerOfTwoHint(false);
    tex->setDataVariance(osg::Object::DYNAMIC);
    return tex;
}

static void create(osg::Group* root)
{
    g_p.assign((size_t)MAXP, Particle());
    for (int i = 0; i < MAXP; ++i)
    {
        Particle& p = g_p[(size_t)i];
        p.px = p.py = p.pz = 0.0f; p.vx = p.vy = p.vz = 0.0f;
        p.size = 0.0f; p.age = 0.0f; p.life = 0.0f; p.kind = 0.0f; p.seed = 0.0f;
    }
    // NACC stages for each of the two slots of every station
    g_acc.assign((size_t)twBreakers::g_ns * 2 * NACC, 0.0f);
    g_bufA.assign((size_t)MAXP * 4, 0.0f);
    g_bufB.assign((size_t)MAXP * 4, 0.0f);
    g_bufC.assign((size_t)MAXP * 4, 0.0f);
    g_texA = makeTex(g_imgA, "sprayPos");
    g_texB = makeTex(g_imgB, "sprayVel");
    g_texC = makeTex(g_imgC, "sprayInfo");

    osg::ref_ptr<osg::Vec3Array> quad = new osg::Vec3Array;
    quad->push_back(osg::Vec3(-1.0f, -1.0f, 0.0f));
    quad->push_back(osg::Vec3(1.0f, -1.0f, 0.0f));
    quad->push_back(osg::Vec3(-1.0f, 1.0f, 0.0f));
    quad->push_back(osg::Vec3(1.0f, 1.0f, 0.0f));
    osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
    geom->setUseDisplayList(false);
    geom->setUseVertexBufferObjects(true);
    geom->setVertexArray(quad.get());
    osg::ref_ptr<osg::DrawArrays> da = new osg::DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    da->setNumInstances(MAXP);
    geom->addPrimitiveSet(da.get());
    twSetGeometryCullingActive(geom, false);

    g_geode = new osg::Geode;
    g_geode->setName("Tidewater_Spray");
    g_geode->addDrawable(geom.get());
    g_geode->setCullingActive(false);

    osg::Program* program = createProgram("spray.vert", "spray.frag");
    osg::StateSet* ss = g_geode->getOrCreateStateSet();
    if (program) ss->setAttributeAndModes(program, osg::StateAttribute::ON);
    applyCommonUniforms(ss);
    ss->addUniform(new osg::Uniform("sprayPos", 27));
    ss->addUniform(new osg::Uniform("sprayVel", 28));
    ss->addUniform(new osg::Uniform("sprayInfo", 29));
    ss->setTextureAttributeAndModes(27, g_texA.get(), osg::StateAttribute::ON);
    ss->setTextureAttributeAndModes(28, g_texB.get(), osg::StateAttribute::ON);
    ss->setTextureAttributeAndModes(29, g_texC.get(), osg::StateAttribute::ON);
    ss->addUniform(new osg::Uniform("sprayTexW", (float)TEXW));
    // metres of world size per pixel at 1 m: 2 / (p11 * viewport height). Passed precomputed so
    // the sprite size never depends on a matrix or resolution uniform being delivered.
    g_uPixel = new osg::Uniform("sprayPixelScale", 0.0015f);
    g_uPixel->setDataVariance(osg::Object::DYNAMIC);
    ss->addUniform(g_uPixel.get());
    {
        tw_tune::u_sprayDebug = new osg::Uniform("sprayDebug", tw_tune::g_v.sprayDebug);
        ss->addUniform(tw_tune::u_sprayDebug.get());
    }
    // Float matrix: see the note on g_waterU in tidewater_main.cpp (glUniformMatrix4dv is rejected).
    g_uProj = new osg::Uniform("twProj", osg::Matrixf());
    g_uRes = new osg::Uniform("twResolution", osg::Vec2(1280.0f, 720.0f));
    g_uIntensity = new osg::Uniform("sprayIntensity", 1.0f);
    g_uMaxDist = new osg::Uniform("sprayMaxDist", 320.0f);
    g_uProj->setDataVariance(osg::Object::DYNAMIC);
    g_uRes->setDataVariance(osg::Object::DYNAMIC);
    g_uIntensity->setDataVariance(osg::Object::DYNAMIC);
    g_uMaxDist->setDataVariance(osg::Object::DYNAMIC);
    ss->addUniform(g_uProj.get());
    ss->addUniform(g_uRes.get());
    ss->addUniform(g_uIntensity.get());
    ss->addUniform(g_uMaxDist.get());
    ss->setMode(GL_BLEND, osg::StateAttribute::ON);
    ss->setAttributeAndModes(new osg::BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA));
    ss->setAttributeAndModes(new osg::Depth(osg::Depth::LESS, 0.0, 1.0, false));
    ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    ss->setRenderBinDetails(5, "RenderBin");
    if (root) root->addChild(g_geode.get());
    g_ready = true;
    OSG_NOTICE << "[Tidewater] Spray: " << MAXP << " CPU particles, instanced billboards, "
               << TEXW << "x" << TEXH << " state textures" << std::endl;
}

static void step(float dt, float time, const osg::Vec3& eye, float windDx, float windDy,
                 float windSpeed, float level, const osg::Matrixd& proj, const osg::Vec2& res)
{
    if (!g_ready) return;
    ++g_frameSeed;
    g_frameSeed = g_frameSeed * 1664525u + 1013904223u;
    emitFromCrests(dt, eye, windDx, windDy, windSpeed, level);
    integrate(dt, time, eye, windDx, windDy, windSpeed, level);
    if (g_uProj.valid()) g_uProj->set(osg::Matrixf(proj));
    if (g_uRes.valid()) g_uRes->set(res);
    if (g_uPixel.valid())
    {
        const double p11 = std::max(proj(1, 1), 1e-4);
        g_uPixel->set((float)(2.0 / (p11 * std::max((double)res.y(), 1.0))));
    }
    {
        static bool logged = false;
        if (!logged && std::getenv("TW_SPRAYLOG"))
        {
            logged = true;
            OSG_NOTICE << "[Tidewater] spray proj p11=" << proj(1, 1) << " res " << res.x()
                       << "x" << res.y() << std::endl;
        }
    }
}
static int liveCount() { return g_live; }
} // namespace twSpray

#endif
