// ============================================================================ shorebirds (P10)
//
// Port of the reference's src/world/wildlife/Shorebirds.js: sanderlings working the swash. Two
// flocks (12 + 9 birds, the reference's own counts) chase the backwash down the wet sand, probing
// as they go and scurrying back up ahead of every uprush; they run from a walker within ~15 m and
// flush at ~8 m, bursting up low over the surf to land further along the beach.
//
// Difference from the reference: SwashProbe (a GPU read-back of the run-up at each bird) is not
// ported. The water's edge comes from the P10 water query instead -- `heightAt(x, y) - ground` is
// the depth of the sheet at the bird's own feet, i.e. exactly the water the eye can see there -- so
// the flock reacts to the real uprush rather than to a cached probe. That is also cheaper: 21
// queries every 4th frame at ~4 us each.
//
// Rendering: one instanced draw, per-bird state in uniform arrays indexed by gl_InstanceID (this
// OSG build has no BIND_PER_INSTANCE attributes). The mesh is a ~0.16 m sanderling: grey-brown
// mantle, white belly, dark bill and legs, folded wings that open and beat during a flush.
#ifndef TW_SHOREBIRDS_INC
#define TW_SHOREBIRDS_INC

#include <osg/Geometry>
#include <osg/Geode>
#include <osg/Uniform>

namespace twShorebirds
{
static const int MAX_BIRDS = 64;
static const int NF = 2;
static const float WARY = 15.0f, FLUSH = 8.0f;

struct Flock
{
    float x;          // flock centre along the beach
    float range0, range1;
    int first, n;
    int state;        // 0 feed, 1 fly
    float drift, alarm, away, cx;
    float sx, sy, dx, dy;   // flush path
    float flightT, flightDur, height;
};

struct Bird
{
    int flock, index;
    float x, y, z, yaw, vx, vy, speed;
    float offset, margin, phase, peckT, head, stop, hop, flap;
    int flying;
    float t;
    float sx, sy, sz, lx, ly, yaw0, arc;
    int fetchTick;
    float depth;     // last queried depth at the feet
};

static Flock g_flocks[NF];
static std::vector<Bird> g_birds;
static osg::ref_ptr<osg::Uniform> g_uA, g_uB;
static osg::ref_ptr<osg::DrawElementsUInt> g_idx;
static float g_time = 0.0f;

static unsigned int g_rng = 17u;
static float frand()
{
    g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5;
    return (float)(g_rng & 0xFFFFFF) / 16777216.0f;
}
static inline float approachRate(float rate, float dt) { return 1.0f - std::exp(-rate * dt); }

// ---------------------------------------------------------------- mesh
// role: 0 body/tail/wing-cover, 1 wing (span along uv.y, side uv.x), 2 legs (uv.y: 0 hip .. 1 foot),
//       3 head/bill (uv.y: 0 neck .. 1 bill tip)
static void pushTri(osg::DrawElementsUInt* idx, unsigned a, unsigned b, unsigned c)
{
    idx->push_back(a); idx->push_back(b); idx->push_back(c);
}

static void buildMesh(osg::Vec3Array* v, osg::Vec4Array* c, osg::Vec4Array* uv,
                      osg::DrawElementsUInt* idx)
{
    const osg::Vec4 mantle(0.40f, 0.35f, 0.28f, 1.0f);
    const osg::Vec4 mantle2(0.52f, 0.46f, 0.37f, 1.0f);
    const osg::Vec4 belly(0.86f, 0.85f, 0.81f, 1.0f);
    const osg::Vec4 dark(0.10f, 0.09f, 0.085f, 1.0f);
    const osg::Vec4 bill(0.08f, 0.07f, 0.065f, 1.0f);

    auto put = [&](float x, float y, float z, const osg::Vec4& col, float side, float param,
                   float role)
    {
        v->push_back(osg::Vec3(x, y, z));
        c->push_back(col);
        uv->push_back(osg::Vec4(side, param, role, 0.0f));
        return (unsigned)(v->size() - 1);
    };

    // body: 6 rings x 8 segments, long axis forward (y), belly white / mantle brown above
    const int RINGS = 6, SEG = 8;
    const float cy = 0.0f, cz = 0.050f;
    unsigned body[6][8];
    for (int r = 0; r < RINGS; ++r)
    {
        const float t = (float)r / (float)(RINGS - 1);
        const float yy = cy - 0.062f + 0.125f * t;                 // tail .. chest
        const float rad = 0.028f * std::sqrt(std::max(0.06f, 1.0f - (2.0f * t - 1.0f) * (2.0f * t - 1.0f)));
        for (int s = 0; s < SEG; ++s)
        {
            const float a = 6.2831853f * (float)s / (float)SEG;
            const float x = std::cos(a) * rad;
            const float z = cz + std::sin(a) * rad * 1.05f;
            const osg::Vec4 col = (std::sin(a) > 0.15f) ? ((std::sin(a) > 0.6f) ? mantle2 : mantle) : belly;
            body[r][s] = put(x, yy, z, col, 0.0f, 0.0f, 0.0f);
        }
    }
    for (int r = 0; r < RINGS - 1; ++r)
        for (int s = 0; s < SEG; ++s)
        {
            const int s2 = (s + 1) % SEG;
            pushTri(idx, body[r][s], body[r][s2], body[r + 1][s]);
            pushTri(idx, body[r + 1][s], body[r][s2], body[r + 1][s2]);
        }

    // tail: a flat wedge behind the body
    {
        const unsigned a = put(-0.012f, -0.062f, 0.050f, mantle, 0, 0, 0);
        const unsigned b = put(0.012f, -0.062f, 0.050f, mantle, 0, 0, 0);
        const unsigned t1 = put(-0.020f, -0.095f, 0.046f, mantle, 0, 0, 0);
        const unsigned t2 = put(0.020f, -0.095f, 0.046f, mantle, 0, 0, 0);
        pushTri(idx, a, b, t1); pushTri(idx, t1, b, t2);
        pushTri(idx, b, a, t1); pushTri(idx, b, t1, t2);
    }

    // head: small sphere + bill, role 3 (peck pivot at the neck)
    {
        const float hx = 0.0f, hy = 0.062f, hz = 0.083f, hr = 0.019f;
        unsigned ring[2][6];
        for (int r = 0; r < 2; ++r)
        {
            const float dy = (r == 0) ? -hr : hr;
            for (int s = 0; s < 6; ++s)
            {
                const float a = 6.2831853f * (float)s / 6.0f;
                const float rr = hr * ((r == 0) ? 0.92f : 0.78f);
                ring[r][s] = put(hx + std::cos(a) * rr, hy + dy * 0.8f, hz + std::sin(a) * rr,
                                 belly, 0.0f, 1.0f, 3.0f);
            }
        }
        for (int s = 0; s < 6; ++s)
        {
            const int s2 = (s + 1) % 6;
            pushTri(idx, ring[0][s], ring[0][s2], ring[1][s]);
            pushTri(idx, ring[1][s], ring[0][s2], ring[1][s2]);
        }
        const unsigned back = put(hx, hy - hr, hz, belly, 0, 0.5f, 3);
        const unsigned tip = put(hx, hy + hr * 1.05f, hz, bill, 0, 1.0f, 3);
        for (int s = 0; s < 6; ++s)
        {
            const int s2 = (s + 1) % 6;
            pushTri(idx, ring[0][s], ring[0][s2], back);
            pushTri(idx, ring[1][s2], ring[1][s], tip);
        }
    }

    // legs: two thin boxes, role 2
    for (int s = -1; s <= 1; s += 2)
    {
        const float x = 0.011f * (float)s;
        const unsigned a0 = put(x - 0.0022f, 0.004f, 0.032f, dark, (float)s, 0.0f, 2.0f);
        const unsigned a1 = put(x + 0.0022f, 0.004f, 0.032f, dark, (float)s, 0.0f, 2.0f);
        const unsigned b0 = put(x - 0.0022f, 0.004f, 0.001f, dark, (float)s, 1.0f, 2.0f);
        const unsigned b1 = put(x + 0.0022f, 0.004f, 0.001f, dark, (float)s, 1.0f, 2.0f);
        const unsigned f0 = put(x - 0.0026f, 0.016f, 0.001f, dark, (float)s, 1.0f, 2.0f);
        const unsigned f1 = put(x + 0.0026f, 0.016f, 0.001f, dark, (float)s, 1.0f, 2.0f);
        pushTri(idx, a0, a1, b0); pushTri(idx, b0, a1, b1);
        pushTri(idx, b0, b1, f0); pushTri(idx, f0, b1, f1);
    }

    // wings: folded along the body when standing, role 1 (span = uv.y)
    for (int s = -1; s <= 1; s += 2)
    {
        const float fs = (float)s;
        const unsigned a = put(fs * 0.024f, 0.030f, 0.058f, mantle, fs, 0.0f, 1.0f);
        const unsigned b = put(fs * 0.024f, -0.030f, 0.054f, mantle, fs, 0.25f, 1.0f);
        const unsigned c1 = put(fs * 0.040f, 0.010f, 0.050f, mantle, fs, 0.6f, 1.0f);
        const unsigned d = put(fs * 0.038f, -0.050f, 0.048f, mantle2, fs, 0.75f, 1.0f);
        const unsigned tip = put(fs * 0.052f, -0.070f, 0.046f, dark, fs, 1.0f, 1.0f);
        pushTri(idx, a, b, c1); pushTri(idx, b, d, c1); pushTri(idx, d, tip, c1);
        // underside
        pushTri(idx, c1, b, a); pushTri(idx, c1, d, b); pushTri(idx, c1, tip, d);
    }
}

// ---------------------------------------------------------------- behaviour
static void placeBird(Bird& b, float x, float z)
{
    b.x = x; b.z = z;
    b.y = islandHeight(x, z);
    b.t = 0.0f;
    b.flying = 0;
}

static void flushFlock(Flock& F, float viewerX, float viewerZ, bool haveViewer)
{
    F.state = 1;
    F.dx = haveViewer ? (F.cx >= viewerX ? 1.0f : -1.0f) : F.drift;
    float dest = F.cx + F.dx * (45.0f + frand() * 45.0f);
    if (dest < F.range0 + 10.0f || dest > F.range1 - 10.0f)
    {
        F.dx = -F.dx;
        dest = F.cx + F.dx * (45.0f + frand() * 45.0f);
    }
    dest = std::min(std::max(dest, F.range0 + 10.0f), F.range1 - 10.0f);
    F.sx = F.cx; F.sy = islandHeight(F.cx, -42.0f);
    F.flightDur = 3.2f + frand() * 1.4f;
    F.flightT = 0.0f;
    F.height = 2.2f + frand() * 1.6f;
    for (size_t i = 0; i < g_birds.size(); ++i)
    {
        Bird& b = g_birds[i];
        if (b.flock != (int)(&F - g_flocks)) continue;
        b.flying = 1;
        b.t = 0.0f;
        b.sx = b.x; b.sy = b.y; b.sz = b.z;
        b.yaw0 = b.yaw;
        b.lx = dest + b.offset * 0.8f;
        b.ly = -42.0f - 0.5f - b.margin * 2.0f;
        b.arc = 1.0f + frand() * 0.7f;
    }
}

static void step(float dt, bool haveViewer, float viewerX, float viewerZ, float viewerSpeed)
{
    if (!g_uA.valid()) return;      // TW_NOBIRDS
    g_time += dt;
    const float sinkZ = -1e4f;

    // ---- flock level
    for (int fi = 0; fi < NF; ++fi)
    {
        Flock& F = g_flocks[fi];
        float cx = 0.0f;
        for (size_t i = 0; i < g_birds.size(); ++i)
            if (g_birds[i].flock == fi) cx += g_birds[i].x;
        cx /= (float)F.n;
        F.cx = cx;

        float threat = 1e9f;
        if (haveViewer)
            for (size_t i = 0; i < g_birds.size(); ++i)
                if (g_birds[i].flock == fi && !g_birds[i].flying)
                    threat = std::min(threat, std::hypot(g_birds[i].x - viewerX,
                                                        g_birds[i].z - viewerZ));
        const bool running = haveViewer && viewerSpeed > 3.5f;
        F.away = haveViewer ? ((cx >= viewerX) ? 1.0f : -1.0f) : F.drift;

        if (F.state == 0)
        {
            if (threat < FLUSH || (running && threat < FLUSH * 1.7f))
            {
                F.alarm += dt;
                if (F.alarm > 0.15f) flushFlock(F, viewerX, viewerZ, haveViewer);
            }
            else F.alarm = std::max(0.0f, F.alarm - dt);
            if (frand() < dt / 25.0f) F.drift = -F.drift;
            F.x += F.drift * 0.25f * dt;
            F.x = std::min(std::max(F.x, F.range0 + 8.0f), F.range1 - 8.0f);
        }
        else
        {
            F.flightT += dt;
            if (F.flightT > F.flightDur)
            {
                bool allDown = true;
                for (size_t i = 0; i < g_birds.size(); ++i)
                    if (g_birds[i].flock == fi && g_birds[i].flying) allDown = false;
                if (allDown) { F.state = 0; F.x = F.cx; F.alarm = 0.0f; }
            }
        }
    }

    // ---- per bird
    for (size_t i = 0; i < g_birds.size(); ++i)
    {
        Bird& b = g_birds[i];
        Flock& F = g_flocks[b.flock];

        if (b.flying)
        {
            b.t += dt;
            const float T = std::min(b.t / (g_flocks[b.flock].flightDur * 0.8f), 1.0f);
            // quadratic arc from the take-off point to the landing point, 2-4 m up
            const float mx = (b.sx + b.lx) * 0.5f;
            const float my = (b.sy + b.ly) * 0.5f + 6.0f;
            const float u = 1.0f - T;
            b.x = u * u * b.sx + 2.0f * u * T * mx + T * T * b.lx;
            b.z = u * u * b.sy + 2.0f * u * T * my + T * T * b.ly;
            b.y = islandHeight(b.x, b.z) + 4.0f * b.arc * T * (1.0f - T) + 0.04f;
            // heading along the path
            const float tx = (mx - b.sx) * 2.0f * u + (b.lx - mx) * 2.0f * T;
            const float ty = (my - b.sy) * 2.0f * u + (b.ly - my) * 2.0f * T;
            if (tx * tx + ty * ty > 1e-6f) b.yaw += (std::atan2(tx, ty) - b.yaw) * approachRate(8.0f, dt);
            b.flap = std::min(1.0f, b.flap + dt * 6.0f);
            b.head = 0.0f; b.hop = 0.0f;
            b.phase += dt * 6.2831853f * 9.0f;
            if (b.t >= F.flightDur * 0.8f)
            {
                b.flying = 0;
                b.x = b.lx; b.z = b.ly;
                b.y = islandHeight(b.x, b.z);
                b.flap = 0.0f;
                b.stop = 0.0f;
            }
            continue;
        }

        // ---- on the sand: chase the water's edge
        const float e = 0.6f;
        const float gx = (islandHeight(b.x + e, b.z) - islandHeight(b.x - e, b.z)) / (2.0f * e);
        const float gz = (islandHeight(b.x, b.z + e) - islandHeight(b.x, b.z - e)) / (2.0f * e);
        const float gl = std::sqrt(gx * gx + gz * gz);
        const float ux = (gl > 1e-4f) ? gx / gl : 0.0f;
        const float uz = (gl > 1e-4f) ? gz / gl : (b.z < -40.0f ? -1.0f : 1.0f);
        const float tx = -uz, tz = ux;
        (void)gl;

        // The water's edge: depth of the sheet at the bird's feet, queried every 4 frames
        // (staggered) -- the CPU query is ~4 us and 21 birds x every frame would show up.
        if ((b.fetchTick++ & 3) == 0)
            b.depth = twWaterQuery::heightAt(b.x, b.z) - islandHeight(b.x, b.z);

        const float F_ = 0.0f;
        (void)F_;
        float vUp = std::min(std::max((-0.06f - b.margin * 0.14f - b.depth) * 5.0f, -1.3f), 2.4f);
        // keep the flock together along the beach
        float vAl = std::min(std::max((F.x + b.offset - b.x) * 0.6f, -0.9f), 0.9f);
        const bool wary = haveViewer && std::hypot(b.x - viewerX, b.z - viewerZ) < WARY;
        if (wary) vAl = F.away * (1.3f + b.margin * 0.5f);

        // stop-and-go: run, stop, probe the sand, run again
        b.stop = std::max(0.0f, b.stop - dt);
        const bool caught = b.depth > 0.02f;
        if (b.stop > 0.0f)
        {
            if (caught || wary || std::fabs(vAl) > 0.7f) b.stop = 0.0f;
        }
        else if (!caught && !wary && std::fabs(vAl) < 0.55f && b.depth < -0.02f && frand() < dt * 0.6f)
            b.stop = 0.5f + frand() * 1.6f;

        const float go = (b.stop > 0.0f) ? 0.0f : 1.0f;
        const float wx = (ux * vUp + tx * vAl) * go;
        const float wz = (uz * vUp + tz * vAl) * go;
        const float k = approachRate(14.0f, dt);
        b.vx += (wx - b.vx) * k;
        b.vy += (wz - b.vy) * k;
        b.speed = std::sqrt(b.vx * b.vx + b.vy * b.vy);
        b.x += b.vx * dt;
        b.z += b.vy * dt;
        b.x = std::min(std::max(b.x, F.range0), F.range1);
        if (b.speed > 0.15f)
        {
            float want = std::atan2(b.vx, b.vy);
            float d = want - b.yaw;
            while (d > 3.14159265f) d -= 6.2831853f;
            while (d < -3.14159265f) d += 6.2831853f;
            b.yaw += d * approachRate(16.0f, dt);
        }
        // caught by the water: a flutter hop up the beach
        if (caught && b.hop <= 0.0f && frand() < dt * 6.0f) b.hop = 0.45f;
        b.hop = std::max(0.0f, b.hop - dt);
        if (b.hop > 0.0f) b.flap = std::max(b.flap, 0.35f);
        else b.flap = std::max(0.0f, b.flap - dt * 4.0f);

        // probing: quick jabs of the bill while stopped
        b.peckT += dt * ((b.stop > 0.0f) ? 4.5f : 0.0f);
        const float jab = (b.stop > 0.0f)
                        ? std::pow(std::max(0.0f, std::sin(b.peckT * 3.14159265f)), 0.6f) : 0.0f;
        b.head += (jab - b.head) * approachRate(30.0f, dt);

        const float f = (b.speed > 0.05f) ? std::min(std::max(5.0f + b.speed * 5.0f, 5.0f), 14.0f) : 0.0f;
        b.phase = std::fmod(b.phase + 6.2831853f * f * dt, 6.2831853f);
        b.y = islandHeight(b.x, b.z) + std::sin(3.14159265f * b.hop / 0.45f) * 0.08f;
    }

    // ---- upload
    int n = 0;
    for (size_t i = 0; i < g_birds.size() && n < MAX_BIRDS; ++i, ++n)
    {
        const Bird& b = g_birds[i];
        float scale = 1.0f;
        // fade out with distance (the reference's DRAW fade), so the far flock is not a row of dots
        if (haveViewer)
        {
            const float d = std::hypot(b.x - viewerX, b.z - viewerZ);
            scale *= std::min(std::max((240.0f - d) / 40.0f, 0.0f), 1.0f);
        }
        const float z = (scale > 0.01f) ? b.y : sinkZ;
        g_uA->setElement(n, osg::Vec4(b.x, b.z, z, scale * (tw_tune::g_v.lifeBig ? 25.0f : 1.0f)));
        g_uB->setElement(n, osg::Vec4(b.yaw, b.phase, b.flap, b.head));
        // M2 contact shadow (reference Shorebirds.js:118-122): a 0.06 m blob under every standing
        // sanderling; fliers cast none. The reference passes the un-faded base scale, so the blob
        // does not shrink with distance (the shader's own distance fade retires it far away).
        if (!b.flying)
        {
            const float k = tw_tune::g_v.lifeBig ? 25.0f : 1.0f;
            twShadowBlobs::add(b.x, b.z, 0.06f * k, 0.06f * k, 0.85f, 2);
        }
    }
    for (; n < MAX_BIRDS; ++n)
    {
        g_uA->setElement(n, osg::Vec4(0.0f, 0.0f, sinkZ, 0.0f));
        g_uB->setElement(n, osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f));
    }
    g_idx->setNumInstances(n);
}

static void create(osg::Group* parent)
{
    if (!parent) return;
    if (!tw_tune::g_v.showShorebirds) return;
    g_rng = 17u;
    // The reference's two flocks (Shorebirds.js:33-35), mapped to the local mirrored frame.
    g_flocks[0].x = twWorldX(22.0f);   g_flocks[0].range0 = twWorldX(46.0f);  g_flocks[0].range1 = 135.0f;
    g_flocks[1].x = twWorldX(115.0f);  g_flocks[1].range0 = -162.0f;         g_flocks[1].range1 = -64.0f;
    g_flocks[0].n = 12; g_flocks[1].n = 9;
    int first = 0;
    for (int fi = 0; fi < NF; ++fi)
    {
        Flock& F = g_flocks[fi];
        F.first = first; first += F.n;
        F.state = 0; F.drift = (frand() < 0.5f) ? -1.0f : 1.0f; F.alarm = 0.0f;
        for (int i = 0; i < F.n; ++i)
        {
            Bird b;
            b.flock = fi; b.index = (int)g_birds.size();
            b.offset = (frand() - 0.5f) * 11.0f;
            b.margin = frand();
            b.phase = frand() * 6.2831853f;
            b.peckT = frand() * 3.0f; b.head = 0.0f; b.stop = 0.0f; b.hop = 0.0f; b.flap = 0.0f;
            b.vx = b.vy = 0.0f; b.speed = 0.0f; b.fetchTick = (int)(frand() * 4.0f);
            b.depth = -0.2f; b.flying = 0; b.t = 0.0f;
            b.sx = b.sy = b.sz = 0.0f; b.lx = b.ly = b.arc = 0.0f; b.yaw0 = 0.0f;
            b.yaw = frand() * 6.2831853f;
            // start on the wet sand just above the waterline
            float z = -44.0f;
            for (; z < -38.0f; z += 0.4f) if (islandHeight(F.x, z) > 0.10f) break;
            placeBird(b, F.x + (frand() - 0.5f) * 9.0f, z - 0.5f - frand() * 2.5f);
            g_birds.push_back(b);
        }
    }

    osg::ref_ptr<osg::Vec3Array> v = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec4Array> c = new osg::Vec4Array;
    osg::ref_ptr<osg::Vec4Array> uv = new osg::Vec4Array;
    g_idx = new osg::DrawElementsUInt(GL_TRIANGLES);
    buildMesh(v.get(), c.get(), uv.get(), g_idx.get());
    g_idx->setNumInstances((GLsizei)g_birds.size());

    osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
    geom->setUseDisplayList(false);
    geom->setUseVertexBufferObjects(true);
    geom->setVertexArray(v.get());
    geom->setColorArray(c.get(), osg::Array::BIND_PER_VERTEX);
    geom->setTexCoordArray(0, uv.get());
    geom->addPrimitiveSet(g_idx.get());
    twSetGeometryCullingActive(geom, false);

    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->setName("Tidewater_Shorebirds");
    geode->addDrawable(geom.get());
    osg::Program* p = createProgram("bird.vert", "bird.frag");
    osg::StateSet* ss = geode->getOrCreateStateSet();
    if (p) ss->setAttributeAndModes(p, osg::StateAttribute::ON);
    applyCommonUniforms(ss);
    ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    g_uA = new osg::Uniform(osg::Uniform::FLOAT_VEC4, "aInst", MAX_BIRDS);
    g_uB = new osg::Uniform(osg::Uniform::FLOAT_VEC4, "bInst", MAX_BIRDS);
    ss->addUniform(g_uA.get());
    ss->addUniform(g_uB.get());
    parent->addChild(geode.get());
    OSG_NOTICE << "[Tidewater] P10 shorebirds: " << g_birds.size() << " birds in " << NF
               << " flocks, " << v->size() << " verts, one instanced draw" << std::endl;
}

// Debug: the birds' world positions, for the round's count list.
static void logBirds(FILE* f)
{
    if (!f) return;
    fprintf(f, "# shorebirds at t=%.2f\n", g_time);
    for (size_t i = 0; i < g_birds.size(); ++i)
    {
        const Bird& b = g_birds[i];
        // x, y (world), z (height), body length 0.16 m, flock, flying
        fprintf(f, "bird,%d,%.2f,%.2f,%.2f,%.3f,%d,%d\n", (int)i, b.x, b.z, b.y, 0.16f,
                b.flock, b.flying);
    }
}
static int count() { return (int)g_birds.size(); }

} // namespace twShorebirds
#endif
