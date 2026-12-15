// ============================================================================ collision world (N8)
//
// Port of the reference's src/world/Colliders.js + the collider registrations scattered through
// Village.js / village/Buildings.js / Pier.js / FishStand.js / Props.js. Boxes are yaw-rotated in
// the ground plane, walkable boxes act as ground, solid boxes push a vertical capsule out.
//
// Frames: this file works in the RENDER-LOCAL frame of the demo (x = -x_ref, y = z_ref, z = y_ref)
// because that is the frame player.inc and the rest of the app use. Convenience constructors take
// REFERENCE coordinates (the same numbers as WorldLayout.js / Village.js / Pier.js) so the tables
// below can be read side by side with the reference source:
//   addBoxR(refX, refZ, yawRef, refY, hx, hyDepth, hzVert, ...)
// A reference-frame house box with half extents (hx along the house width, hz along its depth) is
// mapped with the axes  Ax = (-cos yaw, -sin yaw),  Ay = (-sin yaw, cos yaw)  in local (x, y).
//
// TW_COLLIDERS=0 restores the pre-N8 walkable surface (terrain + boardwalk + pier only) and turns
// capsule resolution into a no-op, so the old behaviour can be A/B'd and regressed against.
#ifndef TW_COLLIDERS_INC
#define TW_COLLIDERS_INC

#include <osg/Notify>
#include <osg/Vec3>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace twColliders
{
struct Box
{
    float cx, cy, cz;          // local center: cx, cy horizontal; cz vertical
    float hx, hy, hz;          // half extents along Ax, Ay and vertically
    float ax, ay, bx, by;      // unit axes in the local (x, y) plane
    bool walkable, solid;
    const char* tag;
};
struct Cyl
{
    float x, y;                // local horizontal center
    float r, z0, z1;
    const char* tag;
};

static std::vector<Box> g_boxes;
static std::vector<Cyl> g_cyls;
static bool g_built = false;
static bool g_enabled = true;
static bool g_envRead = false;

static bool enabled()
{
    if (!g_envRead)
    {
        g_envRead = true;
        const char* e = std::getenv("TW_COLLIDERS");
        g_enabled = !(e && e[0] == '0');
    }
    return g_enabled;
}

// reference (x, z) + yaw -> local center + axes
static void addBoxR(float refX, float refZ, float yaw, float cz, float hx, float hy, float hz,
                    bool walkable = false, bool solid = true, const char* tag = "")
{
    Box b;
    b.cx = -refX; b.cy = refZ; b.cz = cz;
    b.hx = hx; b.hy = hy; b.hz = hz;
    const float c = std::cos(yaw), s = std::sin(yaw);
    b.ax = -c; b.ay = -s;      // house +x (width) in local
    b.bx = -s; b.by = c;       // house +z (depth, door side) in local
    b.walkable = walkable; b.solid = solid; b.tag = tag;
    g_boxes.push_back(b);
}
static void addCylR(float refX, float refZ, float r, float z0, float z1, const char* tag = "")
{
    Cyl c; c.x = -refX; c.y = refZ; c.r = r; c.z0 = z0; c.z1 = z1; c.tag = tag;
    g_cyls.push_back(c);
}

// offset (lx, lz) in a reference-frame building whose center is (refX, refZ) and yaw is yaw
static inline void localToRef(float refX, float refZ, float yaw, float lx, float lz,
                              float& outX, float& outZ)
{
    const float c = std::cos(yaw), s = std::sin(yaw);
    outX = refX + lx * c + lz * s;
    outZ = refZ - lx * s + lz * c;
}

// Highest walkable box top under local (x, y), not above maxZ. Returns -1e9 when none.
static float groundHeightAt(float x, float y, float maxZ)
{
    float best = -1e9f;
    for (size_t i = 0; i < g_boxes.size(); ++i)
    {
        const Box& b = g_boxes[i];
        if (!b.walkable) continue;
        const float top = b.cz + b.hz;
        if (top > maxZ + 1e-4f) continue;
        const float dx = x - b.cx, dy = y - b.cy;
        const float lx = dx * b.ax + dy * b.ay;
        const float ly = dx * b.bx + dy * b.by;
        if (std::fabs(lx) <= b.hx + 1e-4f && std::fabs(ly) <= b.hy + 1e-4f)
            if (top > best) best = top;
    }
    return best;
}

// Push a vertical capsule (feet at local p.z()) out of solid boxes and cylinders. Returns true if
// it moved the capsule. Mirrors Colliders.resolveCapsule (Player.js:240 / :341).
static bool resolveCapsule(osg::Vec3& p, float radius, float height, float step = 0.0f)
{
    bool hit = false;
    for (size_t i = 0; i < g_boxes.size(); ++i)
    {
        const Box& b = g_boxes[i];
        if (!b.solid) continue;
        if (p.z() + height < b.cz - b.hz || p.z() + step > b.cz + b.hz) continue;
        const float dx = p.x() - b.cx, dy = p.y() - b.cy;
        const float reach = std::sqrt(b.hx * b.hx + b.hy * b.hy) + radius;
        if (dx * dx + dy * dy > reach * reach) continue;
        const float lx = dx * b.ax + dy * b.ay;
        const float ly = dx * b.bx + dy * b.by;
        const float clx = std::max(-b.hx, std::min(b.hx, lx));
        const float cly = std::max(-b.hy, std::min(b.hy, ly));
        float ex = lx - clx, ey = ly - cly;
        const float d2 = ex * ex + ey * ey;
        if (d2 >= radius * radius) continue;
        float nx, ny, pen;
        if (d2 > 1e-8f)
        {
            const float d = std::sqrt(d2);
            nx = ex / d; ny = ey / d; pen = radius - d;
        }
        else
        {
            // center inside the box: leave along the shallowest local axis
            const float px = b.hx - std::fabs(lx), py = b.hy - std::fabs(ly);
            if (px < py) { nx = (lx < 0.0f ? -1.0f : 1.0f); ny = 0.0f; pen = px + radius; }
            else { nx = 0.0f; ny = (ly < 0.0f ? -1.0f : 1.0f); pen = py + radius; }
        }
        // local normal -> local world direction
        const float wx = nx * b.ax + ny * b.bx;
        const float wy = nx * b.ay + ny * b.by;
        p.x() += wx * pen;
        p.y() += wy * pen;
        hit = true;
    }
    for (size_t i = 0; i < g_cyls.size(); ++i)
    {
        const Cyl& c = g_cyls[i];
        if (p.z() + height < c.z0 || p.z() + step > c.z1) continue;
        const float dx = p.x() - c.x, dy = p.y() - c.y;
        const float rr = c.r + radius;
        const float d2 = dx * dx + dy * dy;
        if (d2 >= rr * rr) continue;
        const float d = std::sqrt(d2);
        const float ux = d > 1e-4f ? dx / d : 1.0f, uy = d > 1e-4f ? dy / d : 0.0f;
        const float pen = rr - d;
        p.x() += ux * pen;
        p.y() += uy * pen;
        hit = true;
    }
    return hit;
}

// ---------------------------------------------------------------------------- world build
static void ensureBuilt()
{
    if (g_built) return;
    g_built = true;
    if (!enabled()) return;

    // ---- houses + stilt huts: Village.js:141-192 (x, z, yaw, w, d, porch)
    struct HouseDef
    {
        const char* name; float x, z, yaw, w, d;
        float porchD, porchW, porchOff, doorX; // porch 0 = none
        float floorY;                          // > 0: absolute floor (stilt huts)
    };
    static const HouseDef kHouses[] = {
        { "A", 13.5f, -106.5f, 0.12f, 6.2f, 5.0f, 2.1f, 6.2f, 0.0f, 0.0f, 0.0f },
        { "B", 26.5f, -112.0f, -0.08f, 5.2f, 4.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { "C", 62.5f, -106.0f, -0.10f, 7.0f, 5.8f, 2.2f, 7.0f, 0.0f, 0.0f, 0.0f },
        { "D", 79.0f, -110.5f, -0.18f, 6.0f, 5.0f, 1.9f, 4.4f, -0.6f, -0.6f, 0.0f },
        { "E", 96.0f, -115.5f, -0.30f, 5.4f, 4.6f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { "F", -3.0f, -125.0f, 0.22f, 5.6f, 5.0f, 1.9f, 5.6f, 0.0f, 0.0f, 0.0f },
        { "G", 16.5f, -130.0f, 0.10f, 6.6f, 5.6f, 2.2f, 6.6f, 0.0f, 0.0f, 0.0f },
        { "H", 57.5f, -128.5f, -0.05f, 6.0f, 5.2f, 2.0f, 6.0f, 0.0f, 0.0f, 0.0f },
        { "I", 75.5f, -132.5f, -0.20f, 5.4f, 4.6f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { "J", 96.5f, -135.0f, -0.32f, 6.2f, 5.0f, 1.9f, 6.2f, 0.0f, 0.0f, 0.0f },
        { "K", 3.5f, -151.0f, 0.18f, 6.0f, 5.2f, 2.0f, 6.0f, 0.0f, 0.0f, 0.0f },
        { "L", 30.5f, -149.0f, 0.04f, 7.4f, 5.6f, 2.3f, 7.4f, 0.0f, 0.0f, 0.0f },
        { "M", 55.0f, -152.5f, -0.06f, 5.2f, 4.8f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { "N", 78.5f, -156.0f, -0.22f, 6.0f, 5.0f, 1.9f, 6.0f, 0.0f, 0.0f, 0.0f },
        // stilt fishing huts (S1 is not part of the port's bake; S2/S3 are)
        { "S2", 79.8f, -70.4f, -0.12f, 4.4f, 4.0f, 0.0f, 0.0f, 0.0f, 0.0f, 3.05f },
        { "S3", 37.2f, -72.4f, 0.18f, 4.0f, 4.0f, 0.0f, 0.0f, 0.0f, 0.0f, 3.15f },
    };
    for (size_t i = 0; i < sizeof(kHouses) / sizeof(kHouses[0]); ++i)
    {
        const HouseDef& h = kHouses[i];
        const float g = islandHeight(-h.x, h.z);           // local (x, y) = (-refX, refZ)
        const bool stilts = h.floorY > 0.0f;
        const float floorY = stilts ? h.floorY : g + 0.55f;
        // main body (Buildings.js:1020): w/2 + 0.06, d/2 + 0.06, from below the pad to the roof
        const float bot = stilts ? std::min(g, h.floorY) - 0.8f : g - 0.8f;
        const float top = g + 6.2f;
        addBoxR(h.x, h.z, h.yaw, 0.5f * (bot + top), h.w * 0.5f + 0.06f, h.d * 0.5f + 0.06f,
                0.5f * (top - bot), false, true, "house");
        if (h.porchD <= 0.0f || stilts) continue;
        // porch floor (Buildings.js:837): center at (pcx, d/2 + pd/2) in the house frame
        const float pw = std::min(h.w, h.porchW > 0.0f ? h.porchW : h.w);
        float pxR, pzR;
        localToRef(h.x, h.z, h.yaw, h.porchOff, h.d * 0.5f + h.porchD * 0.5f, pxR, pzR);
        addBoxR(pxR, pzR, h.yaw, floorY - 0.5f, pw * 0.5f, h.porchD * 0.5f, 0.5f, true, true, "porch");
        // front steps: 6 shallow treads from the porch lip down to about pad height (max 1.08 m)
        for (int k = 0; k < 6; ++k)
        {
            const float topY = floorY - 0.18f * (float)(k + 1);
            float sxR, szR;
            localToRef(h.x, h.z, h.yaw, h.doorX, h.d * 0.5f + h.porchD + 0.13f + 0.26f * (float)k,
                       sxR, szR);
            addBoxR(sxR, szR, h.yaw, topY - 0.06f, 0.68f, 0.13f, 0.06f, true, false, "step");
        }
    }

    // ---- sheds: Buildings.js:1336 (w 1.9, d 1.7, h 2.3 over base = gMax + 0.22)
    struct ShedDef { float x, z, yaw; };
    static const ShedDef kSheds[] = {
        { 21.5f, -119.5f, 0.10f }, { 68.0f, -124.0f, -0.20f },
        { 89.0f, -146.0f, -0.30f }, { 43.5f, -155.5f, 0.0f },
    };
    for (size_t i = 0; i < sizeof(kSheds) / sizeof(kSheds[0]); ++i)
    {
        const ShedDef& s = kSheds[i];
        const float g = islandHeight(-s.x, s.z);
        const float bot = g - 0.6f, top = g + 0.22f + 2.42f;
        addBoxR(s.x, s.z, s.yaw, 0.5f * (bot + top), 0.95f + 0.05f, 0.85f + 0.05f,
                0.5f * (top - bot), false, true, "shed");
    }

    // ---- boathouse: Buildings.js:1042-1088, w 5.4 d 7.2, back wall + two side walls (open front)
    {
        const float bx = 92.5f, bz = -57.5f, yaw = -0.08f, w = 5.4f, d = 7.2f;
        const float g = islandHeight(-bx, bz);
        const float bot = g - 0.8f, top = g + 3.4f;
        const float cz = 0.5f * (bot + top), hz = 0.5f * (top - bot);
        float wx, wz;
        localToRef(bx, bz, yaw, 0.0f, -d * 0.5f + 0.05f, wx, wz);
        addBoxR(wx, wz, yaw, cz, w * 0.5f, 0.08f, hz, false, true, "boathouse");
        for (int s = -1; s <= 1; s += 2)
        {
            localToRef(bx, bz, yaw, (float)s * (w * 0.5f - 0.05f), 0.0f, wx, wz);
            addBoxR(wx, wz, yaw, cz, 0.08f, d * 0.5f, hz, false, true, "boathouse");
        }
    }

    // ---- market stall: Buildings.js:1174 (3.4 x 2.4, thatch roof to ~g+2.8) at (40.2, -113.2)
    {
        const float sx = 40.2f, sz = -113.2f, yaw = 0.05f;
        const float g = islandHeight(-sx, sz);
        const float bot = g - 0.5f, top = g + 2.8f;
        addBoxR(sx, sz, yaw, 0.5f * (bot + top), 1.7f, 1.2f, 0.5f * (top - bot), false, true, "stall");
    }

    // ---- Joe's fish stand: FishStand.js:21 STAND { x: 49.9, z: -74.6, yaw: 1.45 }
    {
        const float sx = 49.9f, sz = -74.6f, yaw = 1.45f;
        const float g = islandHeight(-sx, sz);
        addBoxR(sx, sz, yaw, g + 1.2f, 1.45f, 0.95f, 1.2f, false, true, "fishStand");
        static const float kProps[][5] = {
            { -1.85f, 0.25f, 0.45f, 0.25f, 0.35f }, { 1.80f, -0.20f, 0.30f, 0.60f, 0.23f },
            { 1.55f, 1.05f, 0.20f, 0.20f, 0.28f }, { 1.95f, 1.45f, 0.35f, 0.25f, 0.42f },
        };
        for (size_t i = 0; i < sizeof(kProps) / sizeof(kProps[0]); ++i)
        {
            const float* p = kProps[i];
            float wx, wz;
            localToRef(sx, sz, yaw, p[0], p[1], wx, wz);
            addBoxR(wx, wz, yaw, g + p[4], p[2], p[3], p[4], false, true, "fishStandProps");
        }
    }

    // ---- pier railings: Pier.js:274-300 (run), :485-497 (T-head). East edge is open (the boat side).
    {
        const float X = 55.0f, DK = 2.30f, Y0 = -64.0f, Y1 = 40.0f, HEAD0 = 33.0f, HH = 7.0f;
        for (int s = -1; s <= 1; s += 2)
        {
            const float rx = X + (float)s * 1.20f;
            addBoxR(rx, 0.5f * (Y0 + HEAD0), 0.0f, DK + 0.55f, 0.09f, 0.5f * (HEAD0 - Y0), 0.55f,
                    false, true, "pierRail");
        }
        addBoxR(X, Y1 - 0.05f, 0.0f, DK + 0.55f, HH, 0.09f, 0.55f, false, true, "pierRail");
        // west edge of the head (reference x = 48): full length
        addBoxR(X - HH + 0.05f, 0.5f * (HEAD0 + Y1), 0.0f, DK + 0.55f, 0.09f, 0.5f * (Y1 - HEAD0),
                0.55f, false, true, "pierRail");
        // north edge of the head: both sides of the walkway (gap = 53.6 .. 56.4)
        addBoxR(0.5f * (X - HH + X - 1.40f), HEAD0 + 0.05f, 0.0f, DK + 0.55f,
                0.5f * (1.40f + HH), 0.09f, 0.55f, false, true, "pierRail");
        addBoxR(0.5f * (X + 1.40f + X + HH), HEAD0 + 0.05f, 0.0f, DK + 0.55f,
                0.5f * (HH - 1.40f), 0.09f, 0.55f, false, true, "pierRail");
    }

    // ---- pier piles: run bents both sides + the T-head pile rows (Pier.js:159-190, :455-480)
    {
        const float DK = 2.30f;
        for (float z = -63.0f; z <= 32.0f; z += 4.1f)
            for (int s = -1; s <= 1; s += 2)
                addCylR(55.0f + (float)s * 1.47f, z, 0.17f, -4.0f, DK, "pile");
        static const float kCols[] = { 48.2f, 51.6f, 55.0f, 58.4f, 61.8f };
        static const float kRows[] = { 33.2f, 36.0f, 39.6f };
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 5; ++c)
                addCylR(kCols[c], kRows[r], 0.17f, -4.0f, DK, "pile");
        // mooring bollards on the boat side of the head (Pier.js:510-519)
        for (int k = 0; k < 2; ++k)
            addCylR(61.55f, k == 0 ? 34.3f : 38.7f, 0.22f, DK, DK + 0.5f, "bollard");
    }

    // ---- village props (Village.js:249-330, 345, 382, 420, 432, 480) --------------------------
    {
        // plaza benches
        const float b1g = islandHeight(-36.2f, -108.2f);
        addBoxR(36.2f, -108.2f, 0.9f, b1g + 0.45f, 0.85f, 0.30f, 0.45f, false, true, "bench");
        const float b2g = islandHeight(-45.8f, -108.6f);
        addBoxR(45.8f, -108.6f, -0.85f, b2g + 0.45f, 0.85f, 0.30f, 0.45f, false, true, "bench");
        // plaza lamp post and barrels
        {
            const float g = islandHeight(-44.3f, -106.2f);
            addCylR(44.3f, -106.2f, 0.10f, g, g + 3.4f, "lampPost");
        }
        static const float kBarrels[][2] = { { 37.4f, -115.6f }, { 38.1f, -116.1f } };
        for (int k = 0; k < 2; ++k)
        {
            const float g = islandHeight(-kBarrels[k][0], kBarrels[k][1]);
            addCylR(kBarrels[k][0], kBarrels[k][1], 0.32f, g, g + 0.9f, "barrel");
        }
        // fish drying rack between the huts (Village.js:432)
        {
            const float g = islandHeight(-73.8f, -69.5f);
            addBoxR(73.8f, -69.5f, 0.2f, g + 1.0f, 1.45f, 0.75f, 1.0f, false, true, "rack");
        }
        // net drying racks: two posts each (Village.js:317-320)
        static const float kRacks[][3] = {
            { 41.8f, -64.2f, 0.25f }, { 74.6f, -58.6f, -0.12f }, { 86.4f, -64.0f, 0.30f },
        };
        for (int r = 0; r < 3; ++r)
        {
            const float x = kRacks[r][0], z = kRacks[r][1], yaw = kRacks[r][2];
            for (int s = -1; s <= 1; s += 2)
            {
                const float px = x + (float)s * 1.6f * std::cos(yaw);
                const float pz = z - (float)s * 1.6f * std::sin(yaw);
                const float g = islandHeight(-px, pz);
                addCylR(px, pz, 0.10f, g - 0.4f, g + 2.0f, "rack");
            }
        }
        // rowboats pulled up on the beach + the wreck (Village.js:278-306)
        static const float kBoats[][3] = {
            { 20.8f, -57.2f, 0.35f }, { 17.9f, -59.8f, 0.55f }, { 63.5f, -55.6f, -0.35f },
            { 84.6f, -53.2f, 0.45f },
        };
        for (int k = 0; k < 4; ++k)
        {
            const float g = islandHeight(-kBoats[k][0], kBoats[k][1]);
            addBoxR(kBoats[k][0], kBoats[k][1], kBoats[k][2], g + 0.4f, 0.72f, 2.0f, 0.45f,
                    false, true, "rowboat");
        }
        {
            const float g = islandHeight(-102.5f, -49.8f);
            addBoxR(102.5f, -49.8f, 0.95f, g + 0.4f, 1.3f, 3.6f, 0.6f, false, true, "wreck");
        }
    }

    // ---- pier deck props: crates, traps, bench, table (Pier.js:574-644) ------------------------
    {
        const float DK = 2.30f;
        const float c1g = islandHeight(-49.55f, -34.6f);
        addBoxR(49.55f, 34.6f, 0.0f, DK + 0.4f, 0.55f, 0.45f, 0.4f, false, true, "crates");
        addBoxR(50.55f, 38.8f, 0.0f, DK + 0.35f, 0.75f, 0.5f, 0.35f, false, true, "traps");
        addBoxR(52.4f, 39.0f, 0.0f, DK + 0.45f, 0.85f, 0.3f, 0.45f, false, true, "bench");
        addBoxR(58.3f, 39.1f, 0.0f, DK + 0.45f, 0.7f, 0.35f, 0.45f, false, true, "table");
        (void)c1g;
        // crate and trap on the run (Pier.js:639-644)
        addBoxR(54.05f, -3.1f, 0.0f, DK + 0.4f, 0.3f, 0.35f, 0.4f, false, true, "crate");
        addBoxR(55.8f, 30.4f, 0.05f, DK + 0.25f, 0.48f, 0.28f, 0.3f, false, true, "trap");
        addBoxR(55.95f, -40.2f, 0.10f, DK + 0.2f, 0.33f, 0.24f, 0.2f, false, true, "crate");
    }

    OSG_NOTICE << "[Tidewater] colliders: " << g_boxes.size() << " boxes, " << g_cyls.size()
               << " cylinders (TW_COLLIDERS=" << (enabled() ? 1 : 0) << ")" << std::endl;
}

static inline void ensure() { if (!g_built) ensureBuilt(); }
static inline int boxCount() { ensure(); return (int)g_boxes.size(); }
static inline int cylinderCount() { ensure(); return (int)g_cyls.size(); }
static inline bool ready() { ensure(); return enabled(); }
} // namespace twColliders
#endif // TW_COLLIDERS_INC
