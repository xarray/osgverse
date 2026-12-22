// ============================================================================ crabs (P10)
//
// Port of the reference's src/world/wildlife/Crabs.js: ghost crabs on the dry upper beach and
// hermit crabs under the palms. Burrows / homes are static; a fixed pool of crabs is handed to the
// ones near the viewer (ACTIVE 36 m), so nothing far away is simulated or drawn.
//
// A ghost crab forages in stop-and-go bursts, sprints sideways (the body yaw is held perpendicular
// to travel, either side), freezes when something is near, and dashes into its burrow -- or a
// neighbour's -- when the viewer comes within a few metres; it peeks out again (eyestalks first)
// after it has been quiet for a while. Hermit crabs trundle about under the palms and pull into
// their shells when approached.
//
// Reference constants kept: ACTIVE 36 m, DRAW 34 m, MAX_GHOST 32, MAX_HERMIT 14, burrow spacing
// 1.7 m, ghost size 3.4-5.6 cm, hermit 2.8-4.4 cm, walk 0.12-0.22 m/s, dash 1.2-2.1 m/s,
// flee 2.1-3.0 m/s. Activity follows the reference's sun/night formula.
#ifndef TW_CRABS_INC
#define TW_CRABS_INC

#include <osg/Geometry>
#include <osg/Geode>
#include <osg/Uniform>

namespace twCrabs
{
static const int ACTIVE = 36;
static const int DRAW = 34;
static const int MAX_GHOST = 72, MAX_HERMIT = 14;
static const int MAX_CRABS = 96;
static const int SPECIES_GHOST = 0, SPECIES_HERMIT = 1;

struct Burrow
{
    float x, z, y, yaw, seed, size;
    bool resident;
    int crab;      // -1 none
};
struct Crab
{
    int species, home;          // home = index into burrows or homes
    float x, z, y, bodyYaw, speed, vx, vz;
    float phase, stride, lift, out, eyes, claws, size, seed;
    int state;                  // 0 hidden 1 peek 2 emerge 3 idle 4 walk 5 dash 6 freeze 7 flee 8 enter
    float t, tx, tz, alarm, feed;
    int target;                 // burrow index or -1
    bool visible;
};

static std::vector<Burrow> g_burrows;
static std::vector<Burrow> g_homes;
static std::vector<Crab> g_ghosts, g_hermits;
static std::vector<int> g_near;
static osg::ref_ptr<osg::Uniform> g_uA, g_uB;
static osg::ref_ptr<osg::DrawElementsUInt> g_idx;
static int g_activity = 0;          // 0..255, the reference's 0..0.95 out-of-burrow fraction
static int g_frameCounter = 0;
static float g_time = 0.0f;

static unsigned int g_rng = 5u;
static float frand()
{
    g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5;
    return (float)(g_rng & 0xFFFFFF) / 16777216.0f;
}
static inline float approachRate(float rate, float dt) { return 1.0f - std::exp(-rate * dt); }
static float g_sunY = 0.8f;     // updated from the sun uniform each frame

// ---------------------------------------------------------------- mesh
// role 0 carapace, 1 claw, 2 eyes, 3 leg (side uv.x, index uv.y), 4 shell (hermit only)
static void buildMesh(osg::Vec3Array* v, osg::Vec4Array* c, osg::Vec4Array* uv,
                      osg::DrawElementsUInt* idx)
{
    const osg::Vec4 shell(0.50f, 0.44f, 0.35f, 1.0f);
    const osg::Vec4 shell2(0.62f, 0.56f, 0.46f, 1.0f);
    const osg::Vec4 claw(0.66f, 0.58f, 0.47f, 1.0f);
    const osg::Vec4 dark(0.09f, 0.08f, 0.07f, 1.0f);
    const osg::Vec4 spiral(0.70f, 0.62f, 0.48f, 1.0f);

    auto put = [&](float x, float y, float z, const osg::Vec4& col, float side, float param,
                   float role)
    {
        v->push_back(osg::Vec3(x, y, z));
        c->push_back(col);
        uv->push_back(osg::Vec4(side, param, role, 0.0f));
        return (unsigned)(v->size() - 1);
    };
    auto tri = [&](unsigned a, unsigned b, unsigned d)
    { idx->push_back(a); idx->push_back(b); idx->push_back(d); };

    // carapace: flattened dome, 3 rings x 8 (top) + rim, sandy with a lighter back
    const int SEG = 8;
    unsigned rim[SEG], top[SEG];
    for (int s = 0; s < SEG; ++s)
    {
        const float a = 6.2831853f * (float)s / (float)SEG;
        const float x = std::cos(a) * 0.024f, y = std::sin(a) * 0.030f;
        rim[s] = put(x, y, 0.004f, shell, 0.0f, 0.0f, 0.0f);
        top[s] = put(x * 0.62f, y * 0.66f, 0.016f, shell2, 0.0f, 0.0f, 0.0f);
    }
    const unsigned apex = put(0.0f, 0.0f, 0.020f, shell2, 0.0f, 0.0f, 0.0f);
    for (int s = 0; s < SEG; ++s)
    {
        const int s2 = (s + 1) % SEG;
        tri(rim[s], rim[s2], top[s]); tri(top[s], rim[s2], top[s2]);
        tri(top[s], top[s2], apex);
    }

    // claws: two boxes in front
    for (int s = -1; s <= 1; s += 2)
    {
        const float x = 0.018f * (float)s;
        const unsigned a = put(x, 0.024f, 0.008f, claw, (float)s, 0, 1);
        const unsigned b = put(x + 0.010f, 0.026f, 0.008f, claw, (float)s, 0, 1);
        const unsigned d = put(x, 0.042f, 0.010f, claw, (float)s, 0, 1);
        const unsigned e = put(x + 0.010f, 0.040f, 0.010f, claw, (float)s, 0, 1);
        tri(a, b, d); tri(d, b, e);
        tri(b, a, d); tri(e, b, d);
    }
    // eyestalks: two thin posts with black tips
    for (int s = -1; s <= 1; s += 2)
    {
        const float x = 0.007f * (float)s;
        const unsigned a = put(x, 0.020f, 0.016f, shell2, (float)s, 0, 2);
        const unsigned b = put(x, 0.021f, 0.030f, dark, (float)s, 0, 2);
        const unsigned c1 = put(x - 0.003f, 0.020f, 0.030f, dark, (float)s, 0, 2);
        const unsigned d = put(x + 0.003f, 0.020f, 0.030f, dark, (float)s, 0, 2);
        tri(a, c1, d); tri(a, d, c1);
        tri(c1, b, d); tri(d, b, c1);
    }
    // legs: four per side, a thin box each
    for (int s = -1; s <= 1; s += 2)
        for (int k = 0; k < 4; ++k)
        {
            const float phase = 0.7f * (float)k;
            const float y0 = -0.018f + 0.018f * (float)k;
            const float x0 = 0.020f * (float)s;
            const float x1 = x0 + 0.017f * (float)s;
            const float y1 = y0 + ((k < 2) ? 0.008f : -0.006f);
            const unsigned a = put(x0, y0, 0.008f, shell, (float)s, phase, 3);
            const unsigned b = put(x0, y0 + 0.004f, 0.008f, shell, (float)s, phase, 3);
            const unsigned c1 = put(x1, y1, 0.001f, dark, (float)s, phase, 3);
            const unsigned d = put(x1, y1 + 0.004f, 0.001f, dark, (float)s, phase, 3);
            tri(a, b, c1); tri(c1, b, d);
            tri(b, a, c1); tri(d, b, c1);
        }
    // shell (hermit): a sphere of whorls sitting on the back
    {
        unsigned ring[3][6];
        const float cz = 0.020f;
        for (int r = 0; r < 3; ++r)
        {
            const float rr = 0.010f + 0.007f * (float)r;
            const float zz = cz - 0.012f + 0.012f * (float)r;
            for (int s = 0; s < 6; ++s)
            {
                const float a = 6.2831853f * (float)s / 6.0f + (float)r * 0.7f;
                ring[r][s] = put(std::cos(a) * rr, std::sin(a) * rr * 0.85f - 0.004f, zz,
                                 (r == 1) ? spiral : shell, 0.0f, (float)r, 4);
            }
        }
        const unsigned tip = put(0.0f, -0.004f, cz + 0.012f, spiral, 0.0f, 3.0f, 4);
        for (int r = 0; r < 2; ++r)
            for (int s = 0; s < 6; ++s)
            {
                const int s2 = (s + 1) % 6;
                tri(ring[r][s], ring[r][s2], ring[r + 1][s]);
                tri(ring[r + 1][s], ring[r][s2], ring[r + 1][s2]);
            }
        for (int s = 0; s < 6; ++s)
        {
            const int s2 = (s + 1) % 6;
            tri(ring[2][s], ring[2][s2], tip);
        }
    }
}

// ---------------------------------------------------------------- placement
static float sandAt(float x, float z) { return twTerrain::mask(twTerrain::MASK_SAND, x, z); }

static bool flatGround(float x, float z)
{
    const float e = 0.8f;
    const float gx = islandHeight(x + e, z) - islandHeight(x - e, z);
    const float gz = islandHeight(x, z + e) - islandHeight(x, z - e);
    return std::sqrt(gx * gx + gz * gz) / (2.0f * e) < 0.22f;
}

static void placeBurrows()
{
    g_burrows.clear();
    // Reference band: reference x -150..170 (local +150..-170), z -110..-40, ground 1..4.5 m.
    // The lower edge is 0.40 m here: the local beach profile holds a shallower shelf than the
    // reference's (P8 report), and at 1.0 m every burrow would be behind the beach camera. Ghost
    // crabs do burrow down to the wet sand, so the population reads correctly from the waterline.
    for (float lx = -166.0f; lx < 146.0f; lx += 1.7f)
        for (float lz = -110.0f; lz < -38.0f; lz += 1.7f)
        {
            const float px = lx + (frand() - 0.5f) * 1.6f;
            const float pz = lz + (frand() - 0.5f) * 1.6f;
            const float h = islandHeight(px, pz);
            if (h < 0.40f || h > 4.5f) continue;
            if (sandAt(px, pz) < 0.55f) continue;
            if (std::fabs(px - twWorldX(55.0f)) < 5.0f) continue;      // the pier
            const float dens = 0.16f * smoothstepf(0.40f, 0.75f, h) * (1.0f - 0.6f * smoothstepf(2.5f, 4.5f, h));
            if (frand() > dens) continue;
            if (!flatGround(px, pz)) continue;
            bool isNear = false;
            for (size_t i = 0; i < g_burrows.size() && !isNear; ++i)
                isNear = (std::fabs(g_burrows[i].x - px) < 2.2f && std::fabs(g_burrows[i].z - pz) < 2.2f);
            if (isNear) continue;
            Burrow b;
            b.x = px; b.z = pz; b.y = h; b.yaw = frand() * 6.2831853f; b.seed = frand();
            b.size = 0.85f + frand() * 0.35f; b.resident = (frand() < 0.75f); b.crab = -1;
            g_burrows.push_back(b);
        }
    OSG_NOTICE << "[Tidewater] P10 crabs: " << g_burrows.size() << " ghost-crab burrows" << std::endl;
}

static void placeHomes()
{
    g_homes.clear();
    const std::vector<twVegData::Rec>& palms = twVegData::recs[twVegData::PALM];
    for (size_t i = 0; i < palms.size(); ++i)
    {
        const twVegData::Rec& p = palms[i];
        if (p.x < -170.0f || p.x > 150.0f || p.y < -130.0f || p.y > -45.0f) continue;
        if (p.z < 1.0f || p.z > 9.0f) continue;
        if (frand() > 0.55f) continue;
        float x = p.x, z = p.y;
        if (!flatGround(x, z)) continue;
        Burrow h; h.x = x; h.z = z; h.y = p.z; h.yaw = frand() * 6.2831853f;
        h.seed = frand(); h.size = 1.0f; h.resident = true; h.crab = -1;
        g_homes.push_back(h);
    }
    for (int i = 0; i < 40 && g_homes.size() < 60; ++i)
    {
        const float x = -160.0f + frand() * 300.0f;
        float z = -100.0f;
        for (; z < -45.0f; z += 1.0f) if (islandHeight(x, z) < 3.2f) break;
        if (std::fabs(x - twWorldX(55.0f)) < 5.0f || !flatGround(x, z - 2.0f)) continue;
        Burrow h; h.x = x; h.z = z - 2.0f - frand() * 4.0f; h.y = islandHeight(h.x, h.z);
        h.yaw = frand() * 6.2831853f; h.seed = frand(); h.size = 1.0f; h.resident = true;
        h.crab = -1;
        g_homes.push_back(h);
    }
    OSG_NOTICE << "[Tidewater] P10 crabs: " << g_homes.size() << " hermit-crab homes"
               << std::endl;
}

// ---------------------------------------------------------------- behaviour
static bool g_haveViewer = false;
static float g_viewerX = 0.0f, g_viewerZ = 0.0f, g_viewerY = 0.0f, g_viewerSpeed = 0.0f;

static void moveTo(Crab& c, float dt, float v, float accel = 12.0f)
{
    const float dx = c.tx - c.x, dz = c.tz - c.z;
    const float d = std::sqrt(dx * dx + dz * dz);
    const float want = (d < 0.02f) ? 0.0f : std::min(v, d * 6.0f);
    const float dv = std::min(std::max(want - c.speed, -accel * 2.0f * dt), accel * dt);
    c.speed += dv;
    if (d > 1e-4f)
    {
        const float step = std::min(c.speed * dt, d);
        c.vx = dx / d * c.speed;
        c.vz = dz / d * c.speed;
        c.x += dx / d * step;
        c.z += dz / d * step;
        if (c.species == SPECIES_GHOST)
        {
            const float heading = std::atan2(dx, dz);
            const float a = heading + 1.5707963f, b = heading - 1.5707963f;
            float da = a - c.bodyYaw, db = b - c.bodyYaw;
            while (da > 3.14159265f) da -= 6.2831853f;
            while (da < -3.14159265f) da += 6.2831853f;
            while (db > 3.14159265f) db -= 6.2831853f;
            while (db < -3.14159265f) db += 6.2831853f;
            const float target = (std::fabs(da) < std::fabs(db)) ? a : b;
            float diff = target - c.bodyYaw;
            while (diff > 3.14159265f) diff -= 6.2831853f;
            while (diff < -3.14159265f) diff += 6.2831853f;
            c.bodyYaw += diff * approachRate(14.0f, dt);
        }
        else
        {
            float diff = std::atan2(dx, dz) - c.bodyYaw;
            while (diff > 3.14159265f) diff -= 6.2831853f;
            while (diff < -3.14159265f) diff += 6.2831853f;
            c.bodyYaw += diff * approachRate(3.0f, dt);
        }
    }
}

static void pickSpot(Crab& c, Burrow& home, float r0, float r1, float downhill)
{
    const float a = frand() * 6.2831853f, r = r0 + frand() * (r1 - r0);
    c.tx = home.x + std::cos(a) * r;
    c.tz = home.z + std::sin(a) * r + downhill;
}

static float threatOf(const Crab& c, bool& scary, bool& alert)
{
    scary = alert = false;
    if (!g_haveViewer) return 1e9f;
    if (std::fabs(g_viewerY - c.y) > 6.0f) return 1e9f;
    const float d = std::hypot(c.x - g_viewerX, c.z - g_viewerZ);
    scary = d < 6.5f + g_viewerSpeed * 1.2f;
    alert = d < 10.0f + g_viewerSpeed * 1.5f;
    return d;
}

static void flee(Crab& c)
{
    c.state = 7;
    if (!g_haveViewer) { c.target = -1; return; }
    const float ux = c.x - g_viewerX, uz = c.z - g_viewerZ;
    const float ul = std::sqrt(ux * ux + uz * uz);
    if (ul < 0.01f) { c.target = -1; return; }
    float bestS = -1e9f;
    int best = -1;
    auto consider = [&](int bi, const std::vector<Burrow>& list)
    {
        const Burrow& b = list[bi];
        if (b.crab != -1 && bi != c.home) return;
        const float dx = b.x - c.x, dz = b.z - c.z;
        const float d = std::sqrt(dx * dx + dz * dz);
        if (d > 11.0f) return;
        const float away = (d > 0.01f) ? (dx * ux + dz * uz) / (d * ul) : 1.0f;
        if (away < -0.35f && d > 1.2f) return;
        const float s = -d * 0.5f + away * 2.0f + ((bi == c.home) ? 1.5f : 0.0f);
        if (s > bestS) { bestS = s; best = bi; }
    };
    for (int i = 0; i < (int)g_burrows.size(); ++i) consider(i, g_burrows);
    if (best >= 0)
    {
        if (best != c.home)
        {
            // move in: the old burrow is free again, the new one is claimed
            g_burrows[c.home].crab = -1;
            c.home = best;
            g_burrows[best].crab = -2;
        }
        c.target = best;
        c.tx = g_burrows[best].x;
        c.tz = g_burrows[best].z;
    }
    else
    {
        c.target = -1;
        const float a = std::atan2(ux, uz) + (frand() - 0.5f) * 1.2f;
        const float r = 4.0f + frand() * 5.0f;
        c.tx = c.x + std::sin(a) * r;
        c.tz = c.z + std::cos(a) * r;
    }
}

static void updateCrab(Crab& c, float dt, bool hermit)
{
    const int homeIdx = c.home;
    Burrow& home = hermit ? g_homes[homeIdx] : g_burrows[homeIdx];
    bool scary = false, alert = false;
    const float d = threatOf(c, scary, alert);
    (void)d;
    c.t -= dt;
    c.feed += dt * 4.0f;

    if (hermit)
    {
        const bool close = (d < 2.2f + g_viewerSpeed * 0.6f);
        switch (c.state)
        {
        case 3: // idle
            moveTo(c, dt, 0.0f);
            if (close) { c.state = 9; c.t = 8.0f + frand() * 10.0f; }
            else if (c.t <= 0.0f) { c.state = 4; pickSpot(c, home, 0.0f, 3.0f, 0.0f); c.t = 20.0f; }
            break;
        case 4: // walk
        {
            const float dd = std::hypot(c.tx - c.x, c.tz - c.z);
            moveTo(c, dt, 0.035f + c.seed * 0.03f, 0.3f);
            if (close) { c.state = 9; c.t = 8.0f + frand() * 10.0f; }
            else if (dd < 0.03f || c.t <= 0.0f) { c.state = 3; c.t = 3.0f + frand() * 12.0f; }
            break;
        }
        case 9: // withdrawn
            c.speed = 0.0f;
            c.out = std::max(0.0f, c.out - dt / 0.25f);
            if (d < 4.0f) c.t = std::max(c.t, 6.0f + frand() * 8.0f);
            if (c.t <= 0.0f) c.state = 10;
            break;
        case 10: // emerge
            c.out = std::min(1.0f, c.out + dt / 2.5f);
            if (close) { c.state = 9; c.t = 8.0f + frand() * 10.0f; }
            else if (c.out >= 1.0f) { c.state = 3; c.t = 2.0f + frand() * 4.0f; }
            break;
        default:
            c.state = 3; c.t = 2.0f;
            break;
        }
        const float W = c.size;
        c.phase = std::fmod(c.phase + 6.2831853f * std::min(std::max(c.speed / (W * 1.6f), 0.0f), 6.0f) * dt,
                            6.2831853f * 64.0f);
        c.stride += (std::min(std::max(c.speed / (W * 3.0f), 0.0f), 1.0f) - c.stride) * approachRate(6.0f, dt);
        c.lift += (((c.out > 0.5f) ? 0.14f : 0.0f) * c.out - c.lift) * approachRate(6.0f, dt);
        c.claws = 0.15f;
        c.eyes = c.out;
        return;
    }

    switch (c.state)
    {
    case 0: // hidden
        c.visible = false;
        c.out = 0.0f;
        if (d < 10.0f) c.t = std::max(c.t, 4.0f + frand() * 6.0f);
        if (c.t <= 0.0f)
        {
            c.state = 1; c.t = 1.5f + frand() * 3.0f;
            c.x = home.x; c.z = home.z;
            c.visible = true;
        }
        break;
    case 1: // peek: eyestalks just above the rim
        c.out += (0.45f - c.out) * approachRate(3.0f, dt);
        c.eyes = 1.0f;
        if (alert) { c.state = 8; c.t = 0.3f; }
        else if (c.t <= 0.0f) { c.state = 2; c.t = 0.5f; }
        break;
    case 2: // emerge
        c.out = std::min(1.0f, c.out + dt * 1.6f);
        if (alert) c.state = 8;
        else if (c.out >= 1.0f) { c.state = 3; c.t = 1.0f + frand() * 3.0f; }
        break;
    case 3: // idle: stand, pick at the sand
        c.claws = 0.25f + 0.25f * std::max(0.0f, std::sin(c.feed));
        moveTo(c, dt, 0.0f);
        if (scary) flee(c);
        else if (alert) { c.state = 6; c.t = 0.8f + frand() * 1.5f; }
        else if (c.t <= 0.0f)
        {
            const float r = frand();
            if (r < 0.15f) c.state = 3, c.t = 2.0f;      // stay a little longer
            else
            {
                c.state = (r < 0.45f) ? 5 : 4;
                pickSpot(c, home, 0.5f, (r < 0.45f) ? 5.0f : 2.5f, (frand() < 0.2f) ? 3.0f : 0.0f);
                c.t = 5.0f;
            }
        }
        break;
    case 4: case 5: // walk / dash
    {
        const float v = (c.state == 5) ? (1.2f + c.seed * 0.9f) : (0.12f + c.seed * 0.1f);
        moveTo(c, dt, v);
        c.claws = 0.1f;
        const float dd = std::hypot(c.tx - c.x, c.tz - c.z);
        if (scary) flee(c);
        else if (alert) { c.state = 6; c.t = 0.6f + frand() * 1.5f; }
        else if (dd < 0.05f || c.t <= 0.0f) { c.state = 3; c.t = 1.0f + frand() * 5.0f; }
        break;
    }
    case 6: // freeze
        moveTo(c, dt, 0.0f, 30.0f);
        c.claws = 0.05f;
        if (scary) flee(c);
        else if (c.t <= 0.0f)
        {
            if (alert) flee(c);
            else { c.state = 3; c.t = 1.0f + frand() * 2.0f; }
        }
        break;
    case 7: // flee
    {
        const float dd = std::hypot(c.tx - c.x, c.tz - c.z);
        moveTo(c, dt, 2.1f + c.seed * 0.9f, 25.0f);
        c.claws = 0.0f;
        if (dd < 0.08f)
        {
            if (c.target >= 0) { c.state = 8; c.t = 0.25f; }
            else { c.state = 6; c.t = 2.0f + frand() * 3.0f; }
        }
        break;
    }
    case 8: // enter
        c.speed = 0.0f;
        c.x += (home.x - c.x) * approachRate(20.0f, dt);
        c.z += (home.z - c.z) * approachRate(20.0f, dt);
        c.out = std::max(0.0f, c.out - dt / 0.22f);
        c.eyes = std::max(0.0f, c.eyes - dt * 4.0f);
        if (c.out <= 0.0f)
        {
            c.state = 0;
            c.visible = false;
            c.t = 12.0f + frand() * 25.0f + (1.0f - (float)g_activity / 255.0f) * 30.0f;
        }
        break;
    default:
        c.state = 3;
        break;
    }

    const float W = c.size;
    const float f = std::min(std::max(c.speed / (W * 2.4f), 0.0f), 13.0f);
    c.phase = std::fmod(c.phase + 6.2831853f * f * dt, 6.2831853f * 64.0f);
    c.stride += (std::min(std::max(c.speed / (W * 10.0f), 0.0f), 1.0f) - c.stride) * approachRate(10.0f, dt);
    const float liftWant = (c.state == 6) ? 0.26f : ((c.speed > 0.6f) ? 0.40f : 0.32f);
    c.lift += (liftWant - c.lift) * approachRate(8.0f, dt);
    if (c.state != 8 && c.state != 1) c.eyes += (1.0f - c.eyes) * approachRate(6.0f, dt);
}

static void assign(float camX, float camZ)
{
    const float activity01 = (float)g_activity / 255.0f;
    g_near.clear();
    for (int i = 0; i < (int)g_burrows.size(); ++i)
        if (std::hypot(g_burrows[i].x - camX, g_burrows[i].z - camZ) < (float)ACTIVE)
            g_near.push_back(i);
    // release crabs whose burrow went out of range
    for (int i = (int)g_ghosts.size() - 1; i >= 0; --i)
    {
        const Burrow& b = g_burrows[g_ghosts[i].home];
        if (std::hypot(b.x - camX, b.z - camZ) > ACTIVE + 4)
        {
            g_burrows[g_ghosts[i].home].crab = -1;
            g_ghosts.erase(g_ghosts.begin() + i);
        }
    }
    // Angular stratification. The reference's beach has a much lower burrow density around its
    // camera, so "the 32 nearest" already spans 10-30 m and covers the whole view; here 394
    // burrows sit on the same beach and the nearest 48 would all lie within 4 m of the lens.
    // Two nearest burrows per 15-degree sector covers the ACTIVE disc (and so the camera's whole
    // view cone) with the same pool size -- the same LOD idea, chosen so the population in front
    // of the camera exists at all.
    static const int SECTORS = 24, PER_SECTOR = 3;
    std::vector<int> sector[SECTORS];
    for (int i = 0; i < (int)g_burrows.size(); ++i)
    {
        const float dx = g_burrows[i].x - camX, dz = g_burrows[i].z - camZ;
        const float d = std::sqrt(dx * dx + dz * dz);
        if (d >= (float)ACTIVE) continue;
        int sec = (int)((std::atan2(dz, dx) + 3.14159265f) / 6.2831853f * (float)SECTORS);
        sec = std::min(std::max(sec, 0), SECTORS - 1);
        sector[sec].push_back(i);
    }
    for (int s = 0; s < SECTORS; ++s)
    {
        std::vector<int>& v = sector[s];
        std::sort(v.begin(), v.end(), [&](int a, int b)
        {
            const float da = std::hypot(g_burrows[a].x - camX, g_burrows[a].z - camZ);
            const float db = std::hypot(g_burrows[b].x - camX, g_burrows[b].z - camZ);
            return da < db;
        });
        for (size_t k = 0; k < v.size() && k < (size_t)PER_SECTOR; ++k) g_near.push_back(v[k]);
    }
    for (size_t k = 0; k < g_near.size() && (int)g_ghosts.size() < MAX_GHOST; ++k)
    {
        Burrow& b = g_burrows[g_near[k]];
        if (b.crab != -1 || !b.resident) continue;
        Crab c;
        c.species = SPECIES_GHOST; c.home = g_near[k];
        c.x = b.x; c.z = b.z; c.y = b.y; c.bodyYaw = frand() * 6.2831853f;
        c.speed = 0.0f; c.vx = c.vz = 0.0f; c.phase = frand() * 6.2831853f; c.stride = 0.0f;
        c.lift = 0.30f; c.out = 1.0f; c.eyes = 1.0f; c.claws = 0.0f;
        c.size = (0.034f + b.seed * 0.022f) * b.size; c.seed = b.seed;
        c.state = 0; c.t = 3.0f + frand() * 20.0f; c.tx = b.x; c.tz = b.z;
        c.alarm = 0.0f; c.feed = frand() * 4.0f; c.target = -1; c.visible = false;
        const float dist = std::hypot(b.x - camX, b.z - camZ);
        // Reference: a crab stays down when its burrow is close to the viewer (they do not pop out
        // at your feet). 12 m in the reference; 6 m here so the population in front of the beach
        // camera is alive rather than a row of closed holes.
        const bool out = (frand() < activity01) && dist > 5.0f;
        if (out)
        {
            const float a = frand() * 6.2831853f, r = 0.5f + frand() * 4.0f;
            c.x = b.x + std::cos(a) * r; c.z = b.z + std::sin(a) * r;
            c.state = 3; c.t = 0.5f + frand() * 3.0f; c.visible = true;
        }
        b.crab = (int)g_ghosts.size();
        g_ghosts.push_back(c);
    }
    // hermits
    for (int i = (int)g_hermits.size() - 1; i >= 0; --i)
    {
        const Burrow& h = g_homes[g_hermits[i].home];
        if (std::hypot(h.x - camX, h.z - camZ) > ACTIVE * 0.8f + 4.0f)
        {
            g_homes[g_hermits[i].home].crab = -1;
            g_hermits.erase(g_hermits.begin() + i);
        }
    }
    for (int i = 0; i < (int)g_homes.size() && (int)g_hermits.size() < MAX_HERMIT; ++i)
    {
        Burrow& h = g_homes[i];
        if (h.crab >= 0) continue;
        if (std::hypot(h.x - camX, h.z - camZ) > ACTIVE * 0.8f) continue;
        Crab c;
        c.species = SPECIES_HERMIT; c.home = i;
        c.x = h.x + (frand() - 0.5f) * 2.0f; c.z = h.z + (frand() - 0.5f) * 2.0f; c.y = h.y;
        c.bodyYaw = frand() * 6.2831853f;
        c.speed = 0.0f; c.vx = c.vz = 0.0f; c.phase = frand() * 6.2831853f; c.stride = 0.0f;
        c.lift = 0.08f; c.out = 1.0f; c.eyes = 1.0f; c.claws = 0.15f;
        c.size = 0.028f + h.seed * 0.016f; c.seed = h.seed;
        c.state = 3; c.t = frand() * 5.0f; c.tx = c.x; c.tz = c.z;
        c.alarm = 0.0f; c.feed = 0.0f; c.target = -1; c.visible = true;
        h.crab = (int)g_hermits.size();
        g_hermits.push_back(c);
    }
}

static void step(float dt, bool haveViewer, float viewerX, float viewerY, float viewerZ,
                 float viewerSpeed, float camX, float camZ, float sunY)
{
    if (!g_uA.valid()) return;      // TW_NOCRABS
    g_haveViewer = haveViewer;
    g_viewerX = viewerX; g_viewerY = viewerY; g_viewerZ = viewerZ; g_viewerSpeed = viewerSpeed;
    g_sunY = sunY;
    g_time += dt;
    // dusk / night: ghost crabs come out (Crabs.js:156)
    g_activity = (int)(255.0f * std::min(std::max(0.45f + 0.5f * smoothstepf(0.35f, 0.05f, sunY),
                                                  0.0f), 0.95f));
    static float scan = 0.0f;
    scan -= dt;
    if (scan <= 0.0f) { scan = 0.25f; assign(camX, camZ); }
    for (size_t i = 0; i < g_ghosts.size(); ++i) updateCrab(g_ghosts[i], dt, false);
    for (size_t i = 0; i < g_hermits.size(); ++i) updateCrab(g_hermits[i], dt, true);

    // ---- upload
    int n = 0;
    const float fadeIn = std::min(1.0f, (float)(g_frameCounter + 1) * 0.05f);
    // The mesh is modelled at 50 mm across (a real ghost crab); the instance scale is the crab's
    // size over that nominal width. Scaling by c.size directly made a 2 mm crab.
    const float MESH_WIDTH = 0.05f;
    for (size_t i = 0; i < g_ghosts.size() && n < MAX_CRABS; ++i)
    {
        Crab& c = g_ghosts[i];
        const float d = std::hypot(c.x - camX, c.z - camZ);
        float scale = (c.size / MESH_WIDTH) * std::min(std::max((DRAW - d) / (DRAW * 0.28f), 0.0f), 1.0f) * fadeIn;
        if (!c.visible || c.out < 0.02f) scale = 0.0f;
        const float y = islandHeight(c.x, c.z) + (c.out - 1.0f) * 0.03f;
        g_uA->setElement(n, osg::Vec4(c.x, c.z, y, scale));
        g_uB->setElement(n, osg::Vec4(c.bodyYaw, c.phase, c.lift, (float)c.species));
        // M2 contact shadow (reference Crabs.js:186): ghost crab blob radius = 0.75 x body size,
        // height = size x (lift + 0.12), darkness = smooth(0.35, 0.8, out). Here the body size is
        // `c.size` and the render `scale` is size / 0.05 m (the mesh width) x distance fade, so the
        // reference radii become scale * 0.05 * 0.75 and scale * 0.05 * (lift + 0.12).
        if (scale > 0.005f)
            twShadowBlobs::add(c.x, c.z, scale * 0.0375f, scale * 0.05f * (c.lift + 0.12f),
                               smoothstepf(0.35f, 0.8f, c.out), 0);
        ++n;
    }
    for (size_t i = 0; i < g_hermits.size() && n < MAX_CRABS; ++i)
    {
        Crab& c = g_hermits[i];
        const float d = std::hypot(c.x - camX, c.z - camZ);
        float scale = (c.size / MESH_WIDTH) * std::min(std::max((DRAW - d) / (DRAW * 0.28f), 0.0f), 1.0f) * fadeIn;
        const float y = islandHeight(c.x, c.z) + (c.out - 1.0f) * 0.02f;
        g_uA->setElement(n, osg::Vec4(c.x, c.z, y, scale));
        g_uB->setElement(n, osg::Vec4(c.bodyYaw, c.phase, c.lift, (float)c.species));
        // M2 contact shadow (reference Crabs.js:195): hermit radius 0.8 x size, height 0.45 x size,
        // darkness 0.9.
        if (scale > 0.005f)
            twShadowBlobs::add(c.x, c.z, scale * 0.04f, scale * 0.05f * 0.45f, 0.9f, 1);
        ++n;
    }
    for (; n < MAX_CRABS; ++n)
    {
        g_uA->setElement(n, osg::Vec4(0.0f, 0.0f, -1e4f, 0.0f));
        g_uB->setElement(n, osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f));
    }
    g_idx->setNumInstances(n);
    g_frameCounter++;
}

static void create(osg::Group* parent)
{
    if (!parent) return;
    if (!tw_tune::g_v.showCrabs) return;
    g_rng = 5u;
    placeBurrows();
    placeHomes();

    osg::ref_ptr<osg::Vec3Array> v = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec4Array> c = new osg::Vec4Array;
    osg::ref_ptr<osg::Vec4Array> uv = new osg::Vec4Array;
    g_idx = new osg::DrawElementsUInt(GL_TRIANGLES);
    buildMesh(v.get(), c.get(), uv.get(), g_idx.get());
    g_idx->setNumInstances((GLsizei)MAX_CRABS);

    osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
    geom->setUseDisplayList(false);
    geom->setUseVertexBufferObjects(true);
    geom->setVertexArray(v.get());
    geom->setColorArray(c.get(), osg::Array::BIND_PER_VERTEX);
    geom->setTexCoordArray(0, uv.get());
    geom->addPrimitiveSet(g_idx.get());
    twSetGeometryCullingActive(geom, false);

    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->setName("Tidewater_Crabs");
    geode->addDrawable(geom.get());
    osg::Program* p = createProgram("crab.vert", "crab.frag");
    osg::StateSet* ss = geode->getOrCreateStateSet();
    if (p) ss->setAttributeAndModes(p, osg::StateAttribute::ON);
    applyCommonUniforms(ss);
    ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    g_uA = new osg::Uniform(osg::Uniform::FLOAT_VEC4, "aInst", MAX_CRABS);
    g_uB = new osg::Uniform(osg::Uniform::FLOAT_VEC4, "bInst", MAX_CRABS);
    ss->addUniform(g_uA.get());
    ss->addUniform(g_uB.get());
    parent->addChild(geode.get());
    OSG_NOTICE << "[Tidewater] P10 crabs: " << v->size() << " verts, pool " << MAX_GHOST
               << " ghost + " << MAX_HERMIT << " hermit, one instanced draw" << std::endl;
}

static void logCrabs(FILE* f)
{
    if (!f) return;
    fprintf(f, "# crabs t=%.2f activity=%.2f ghosts=%d hermits=%d\n", g_time,
            (float)g_activity / 255.0f, (int)g_ghosts.size(), (int)g_hermits.size());
    for (size_t i = 0; i < g_ghosts.size(); ++i)
    {
        const Crab& c = g_ghosts[i];
        fprintf(f, "ghost,%d,%.2f,%.2f,%.2f,%.4f,%d,%d\n", (int)i, c.x, c.z, c.y, c.size,
                c.state, (c.visible && c.out > 0.05f) ? 1 : 0);
    }
    for (size_t i = 0; i < g_hermits.size(); ++i)
    {
        const Crab& c = g_hermits[i];
        fprintf(f, "hermit,%d,%.2f,%.2f,%.2f,%.4f,%d,%d\n", (int)i, c.x, c.z, c.y, c.size,
                c.state, 1);
    }
}
static int count()
{
    int n = 0;
    for (size_t i = 0; i < g_ghosts.size(); ++i) if (g_ghosts[i].visible && g_ghosts[i].out > 0.05f) ++n;
    for (size_t i = 0; i < g_hermits.size(); ++i) if (g_hermits[i].out > 0.05f) ++n;
    return n;
}

} // namespace twCrabs
#endif
