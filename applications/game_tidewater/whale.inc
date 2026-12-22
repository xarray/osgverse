// ============================================================================ P14: humpback whale
//
// Port of the reference's src/world/marine/WhaleBrain.js + Whale.js rig for the humpback
// (Megaptera novaeangliae, ~14.5 m): the route through the bay mouth, the surfacing sequence
// (3-6 breaths: rise -> blow -> roll back under), the occasional breach and the fluke-up dive are
// the reference's own keyframe table, and the body is posed on the CPU with the same 40-frame spine
// chain the reference poses in its vertex shader.
//
// Geometry: the reference's baked model public/models/whale/humpback.bin is copied unmodified
// (3 469 416 B; three LODs, 40 212 / 5 898 / 908 vertices, 79 870 / 11 602 / 1 734 triangles), and
// the manifest numbers the rig needs (centerline, snout/notch, blowhole, pectoral pivots) are
// flattened to twwhale_rig.txt. The baked albedo PNG (4096x2048, 4 289 686 B) is box-downsampled to
// 1024x512 RGBA (2 097 152 B) and the 12 896 017 B height map is decoded into a tangent-space
// normal + height/AO map (P16); all four files are built from reference/public/models/whale by
// tools/assets/make_whale_assets.mjs (see the P16 block in create() and whale.frag).
//
// Coordinates: WhaleBrain.js and Whale._pose() are ported 1:1 in the REFERENCE frame (x east, y up,
// z south) and the posed vertex is mapped to this build's frame only on write,
//     P_local = (-x_ref, z_ref, y_ref),
// with the winding reversed because that mapping mirrors x. The brain's `water` is the local ocean
// height at the whale's position (twWaterQuery), the same quantity the reference reads back from its
// GPU query.
//
// Water: WhaleWater.js is simplified. The churned white water is a small ring of foam patches drawn
// on the surface (whalewake.vert/frag) plus the reference's spray bursts (blow, flipper slap, breach
// splash, fluke drips) through the P9 particle system. The "fluke print" slick -- in the reference a
// modification of the ocean's own foam and normal -- is not done; see the gaps in REPORT25.

#ifndef TW_WHALE_INC
#define TW_WHALE_INC

#include <osg/Geometry>
#include <osg/Geode>
#include <osg/BlendFunc>
#include <cmath>
#include <vector>

namespace twWhale
{

static const int K = 40;                      // spine frames (Whale.js K)
static const float SURFACE_AT = 0.25f;        // route fraction where the surfacing sequence starts
static const float CRUISE_SPEED = 2.6f;       // m/s underwater
static const float SURFACE_SPEED = 1.5f;
static const float PI_F = 3.14159265358979f;
static const float TAU_F = 6.28318530717959f;
static const float LOD_DIST[2] = { 48.0f, 170.0f };   // lod0 -> lod1 -> lod2
static const float MAX_DIST = 1800.0f;

// ------------------------------------------------------------------------------------------------
static inline osg::Quat qAxis(const osg::Vec3& axis, float ang) { return osg::Quat(ang, axis); }
static inline float wrapPi(float a)
{
    while (a > PI_F) a -= TAU_F;
    while (a < -PI_F) a += TAU_F;
    return a;
}
static inline osg::Vec3 cross3(const osg::Vec3& a, const osg::Vec3& b)
{
    return osg::Vec3(a.y() * b.z() - a.z() * b.y(),
                     a.z() * b.x() - a.x() * b.z(),
                     a.x() * b.y() - a.y() * b.x());
}
static inline float dot3(const osg::Vec3& a, const osg::Vec3& b)
{
    return a.x() * b.x() + a.y() * b.y() + a.z() * b.z();
}
// the shader's whaleRotAxis() (Rodrigues)
static inline osg::Vec3 rotAxis(const osg::Vec3& ax, float ang, const osg::Vec3& v)
{
    const float c = std::cos(ang), s = std::sin(ang);
    return v * c + cross3(ax, v) * s + ax * (dot3(ax, v) * (1.0f - c));
}
static inline osg::Quat qMul(const osg::Quat& a, const osg::Quat& b)
{
    return a * b;
}

// ------------------------------------------------------------------------------------------------
struct Fin
{
    float sweep, lift, twist, vs, vl, vt;
};

struct Key
{
    float t, depth, pitch, arch, follow, speed, stroke;
    int blow, fluke, breach;   // blow / fluke flags; breach 0 none, 1 launch, 2 air
    bool splashed;
    Key()
        : t(1e9f), depth(9.5f), pitch(0), arch(0), follow(0.85f), speed(CRUISE_SPEED),
          stroke(0.13f), blow(0), fluke(0), breach(0), splashed(false) {}
};

struct Brain
{
    // route (arc-length table, 0.25 m)
    float length;
    int rN;
    std::vector<float> rPos;    // 2 per sample (x, z) in the reference frame
    std::vector<float> rYaw;    // unwrapped heading
    float yawWrap;
    std::vector<float> arcLen;  // 4001 samples of the raw curve

    // pose
    osg::Vec3 position;         // reference frame (x, y up, z)
    osg::Quat quaternion;
    float y, vy, water;
    float yaw, pitch, roll, rollV, breachRoll, bob;
    float speed, u, arc, time;
    float strokePhase, strokeAmp, arch, headPitch, follow, blow, flukeUp, wetAge;
    float yawRate, slapTimer;
    int breaches, splashes, slaps;
    bool slapActive, slapHit;
    int slapSide;
    float slapT;
    Fin fin[2];

    // path history (ring, one entry per update)
    // constexpr (not plain const): it is odr-used via std::min(...), which binds a reference, so a
    // non-inline static const would need an out-of-class definition (GCC link error otherwise).
    static constexpr int HN = 2048;
    std::vector<double> hArc;
    std::vector<float> hQ;      // 4 per entry
    int hHead, hCount;

    // sequencer
    std::vector<Key> keys;
    int seqI;
    float seqT;
    bool seqActive, seqBlown, lastWrap, forceBreach;
    int state;                  // 0 cruise, 1 surface

    unsigned int rng;           // mulberry32 state (WhaleBrain.js seed 1)

    float rootDepth() const { return water - position.y(); }
    float backDepth() const { return water - (y + 1.25f); }

    Brain()
        : length(0), rN(0), yawWrap(0), y(-9), vy(0), water(0), yaw(0), pitch(0), roll(0),
          rollV(0), breachRoll(0), bob(0), speed(CRUISE_SPEED), u(0), arc(0), time(0),
          strokePhase(0), strokeAmp(0.13f), arch(0), headPitch(0), follow(0.85f), blow(0),
          flukeUp(0), wetAge(100), yawRate(0), slapTimer(12), breaches(0), splashes(0), slaps(0),
          slapActive(false), slapHit(false), slapSide(0), slapT(0), hHead(-1), hCount(0),
          seqI(0), seqT(0), seqActive(false), seqBlown(false), lastWrap(false), forceBreach(false),
          state(0), rng(1)
    {
        hArc.resize(HN, 0.0);
        hQ.resize(HN * 4, 0.0f);
        for (int i = 0; i < 2; ++i)
        {
            fin[i].sweep = fin[i].lift = fin[i].twist = 0;
            fin[i].vs = fin[i].vl = fin[i].vt = 0;
        }
    }
};

// mulberry32, exactly the reference's arithmetic (Math.imul = 32-bit signed multiply)
static inline int imul32(int a, int b) { return (int)((unsigned int)a * (unsigned int)b); }
static inline float wrand(Brain& b)
{
    unsigned int a = b.rng + 0x6D2B79F5u;
    b.rng = a;
    unsigned int t = (unsigned int)imul32((int)(a ^ (a >> 15)), (int)(1u | a));
    t = (unsigned int)((int)(t + (unsigned int)imul32((int)(t ^ (t >> 7)), (int)(61u | t)))
                       ^ (int)t);
    // WhaleBrain.js mulberry(): ((t ^ t >>> 14) >>> 0) / 2^32. Returning the plain t >> 14 made every
    // draw ~0 (always 3 breaths, d = 7 s, breach always chosen, slaps always on the left every 18 s);
    // with the XOR restored seed 1 gives the reference's 5 breaths / 26 keys and the same d values.
    return (float)((double)(unsigned int)(t ^ (t >> 14)) * (1.0 / 4294967296.0));
}

// ------------------------------------------------------------------------------------------------
// route: CatmullRomCurve3(points, closed = true, 'centripetal', 0.5), 4000 arc-length divisions
static const float ROUTE[9][2] = {
    { 70.0f, 300.0f }, { 60.0f, 200.0f }, { 35.0f, 120.0f }, { 5.0f, 88.0f },
    { - 25.0f, 100.0f }, { - 52.0f, 128.0f }, { - 75.0f, 178.0f }, { - 52.0f, 262.0f },
    { - 10.0f, 330.0f }
};
static const int NPTS = 9;

static void crPoint(float t, float& ox, float& oz)
{
    const int l = NPTS;
    const float p = (float)l * t;
    int i = (int)std::floor(p);
    const float w = p - (float)i;
    if (i < 0) i += (int)(std::floor(std::fabs((float)i) / l) + 1.0f) * l;
    const int i0 = ((i - 1) % l + l) % l, i1 = (i % l + l) % l;
    const int i2 = ((i + 1) % l + l) % l, i3 = ((i + 2) % l + l) % l;
    const float x0 = ROUTE[i0][0], z0 = ROUTE[i0][1];
    const float x1 = ROUTE[i1][0], z1 = ROUTE[i1][1];
    const float x2 = ROUTE[i2][0], z2 = ROUTE[i2][1];
    const float x3 = ROUTE[i3][0], z3 = ROUTE[i3][1];
    const float pw = 0.25f;
    float dt0 = std::pow((x0 - x1) * (x0 - x1) + (z0 - z1) * (z0 - z1), pw);
    float dt1 = std::pow((x1 - x2) * (x1 - x2) + (z1 - z2) * (z1 - z2), pw);
    float dt2 = std::pow((x2 - x3) * (x2 - x3) + (z2 - z3) * (z2 - z3), pw);
    if (dt1 < 1e-4f) dt1 = 1.0f;
    if (dt0 < 1e-4f) dt0 = dt1;
    if (dt2 < 1e-4f) dt2 = dt1;
    float t1 = (x1 - x0) / dt0 - (x2 - x0) / (dt0 + dt1) + (x2 - x1) / dt1;
    float t2 = (x2 - x1) / dt1 - (x3 - x1) / (dt1 + dt2) + (x3 - x2) / dt2;
    t1 *= dt1; t2 *= dt1;
    float c0 = x1, c1 = t1;
    const float c2 = -3 * x1 + 3 * x2 - 2 * t1 - t2;
    const float c3 = 2 * x1 - 2 * x2 + t1 + t2;
    ox = c0 + w * (c1 + w * (c2 + w * c3));
    t1 = (z1 - z0) / dt0 - (z2 - z0) / (dt0 + dt1) + (z2 - z1) / dt1;
    t2 = (z2 - z1) / dt1 - (z3 - z1) / (dt1 + dt2) + (z3 - z2) / dt2;
    t1 *= dt1; t2 *= dt1;
    c0 = z1; c1 = t1;
    const float d2 = -3 * z1 + 3 * z2 - 2 * t1 - t2;
    const float d3 = 2 * z1 - 2 * z2 + t1 + t2;
    oz = c0 + w * (c1 + w * (d2 + w * d3));
}

static void crTangent(float t, float& tx, float& tz)
{
    const float d = 0.0001f;
    const float t1 = std::max(0.0f, t - d), t2 = std::min(1.0f, t + d);
    float ax, az, bx, bz;
    crPoint(t1, ax, az);
    crPoint(t2, bx, bz);
    float x = bx - ax, z = bz - az;
    const float n = std::sqrt(x * x + z * z);
    if (n > 1e-9f) { x /= n; z /= n; }
    tx = x; tz = z;
}

static float uToT(Brain& b, float u)
{
    const int n = (int)b.arcLen.size();
    const float total = b.arcLen[(size_t)n - 1];
    const float target = u * total;
    int lo = 0, hi = n - 1;
    while (lo <= hi)
    {
        const int i = (lo + hi) >> 1;
        const float c = b.arcLen[i] - target;
        if (c < 0) lo = i + 1;
        else if (c > 0) hi = i - 1;
        else { hi = i; break; }
    }
    int i = hi;
    if (i < 0) i = 0;
    if (i >= n - 1) i = n - 2;
    if (b.arcLen[i] == target) return (float)i / (float)(n - 1);
    const float before = b.arcLen[i], after = b.arcLen[(size_t)i + 1];
    return ((float)i + (target - before) / (after - before)) / (float)(n - 1);
}

static void buildRoute(Brain& b)
{
    const int DIV = 4000;
    b.arcLen.resize(DIV + 1);
    b.arcLen[0] = 0.0f;
    float lx, lz, cx, cz;
    crPoint(0.0f, lx, lz);
    float sum = 0.0f;
    for (int p = 1; p <= DIV; ++p)
    {
        crPoint((float)p / (float)DIV, cx, cz);
        const float dx = cx - lx, dz = cz - lz;
        sum += std::sqrt(dx * dx + dz * dz);
        b.arcLen[p] = sum;
        lx = cx; lz = cz;
    }
    b.length = sum;
    const int n = (int)std::ceil(b.length / 0.25f);
    b.rN = n;
    b.rPos.assign((size_t)(n + 1) * 2, 0.0f);
    b.rYaw.assign((size_t)n + 1, 0.0f);
    float prevYaw = 0.0f;
    for (int i = 0; i <= n; ++i)
    {
        const float u = (float)i / (float)n;
        const float t = uToT(b, u);
        float px, pz, tx, tz;
        crPoint(t, px, pz);
        crTangent(t, tx, tz);
        b.rPos[(size_t)i * 2] = px;
        b.rPos[(size_t)i * 2 + 1] = pz;
        float yaw = std::atan2(tx, tz);
        if (i > 0) yaw = prevYaw + std::atan2(std::sin(yaw - prevYaw), std::cos(yaw - prevYaw));
        b.rYaw[i] = prevYaw = yaw;
    }
    b.yawWrap = b.rYaw[n] - b.rYaw[0];
    OSG_NOTICE << "[Tidewater] whale route: " << b.length << " m, " << n
               << " samples, yawWrap " << b.yawWrap << " rad" << std::endl;
}

struct RouteIndex { int i; float t; int loops; };
static RouteIndex routeIndex(Brain& b, float u)
{
    RouteIndex r;
    r.loops = (int)std::floor(u / b.length);
    const float f = (u - (float)r.loops * b.length) / b.length * (float)b.rN;
    r.i = std::min((int)std::floor(f), b.rN - 1);
    r.t = f - (float)r.i;
    return r;
}
static void routeAt(Brain& b, float u, osg::Vec3& out)
{
    const RouteIndex r = routeIndex(b, u);
    const float* P = &b.rPos[0];
    const float x = P[(size_t)r.i * 2] + (P[(size_t)r.i * 2 + 2] - P[(size_t)r.i * 2]) * r.t;
    const float z = P[(size_t)r.i * 2 + 1] + (P[(size_t)r.i * 2 + 3] - P[(size_t)r.i * 2 + 1]) * r.t;
    out.set(x, 0.0f, z);
}
static float routeYaw(Brain& b, float u)
{
    float s = 0.0f;
    for (int k = -2; k <= 2; ++k)
    {
        const RouteIndex r = routeIndex(b, u + (float)k);
        s += b.rYaw[r.i] + (b.rYaw[r.i + 1] - b.rYaw[r.i]) * r.t + (float)r.loops * b.yawWrap;
    }
    return s / 5.0f;
}

static void historyRecord(Brain& b, float arc)
{
    const int h = b.hHead = (b.hHead + 1) % Brain::HN;
    b.hArc[h] = (double)arc;
    b.hQ[(size_t)h * 4] = b.quaternion.x();
    b.hQ[(size_t)h * 4 + 1] = b.quaternion.y();
    b.hQ[(size_t)h * 4 + 2] = b.quaternion.z();
    b.hQ[(size_t)h * 4 + 3] = b.quaternion.w();
    b.hCount = std::min(b.hCount + 1, Brain::HN);
}
static void histAt(Brain& b, int k, osg::Quat& out)   // k = 0 newest
{
    const int idx = ((b.hHead - k) % Brain::HN + Brain::HN) % Brain::HN;
    out.set(b.hQ[(size_t)idx * 4], b.hQ[(size_t)idx * 4 + 1],
            b.hQ[(size_t)idx * 4 + 2], b.hQ[(size_t)idx * 4 + 3]);
}
// orientation the root had when it was `d` metres of travel behind its current position
static void pathRotation(Brain& b, float d, osg::Quat& out)
{
    const double target = (double)b.arc - (double)d;
    const int N = Brain::HN;
    if (b.hCount <= 0) { out.set(b.hQ[0], b.hQ[1], b.hQ[2], b.hQ[3]); return; }
    auto arcAt = [&](int k) { return b.hArc[(size_t)(((b.hHead - k) % N + N) % N)]; };
    const int newest = 0, oldest = b.hCount - 1;
    if (target >= arcAt(newest)) { histAt(b, newest, out); return; }
    if (target <= arcAt(oldest)) { histAt(b, oldest, out); return; }
    int lo = newest, hi = oldest;
    while (hi - lo > 1)
    {
        const int m = (lo + hi) >> 1;
        if (arcAt(m) > target) lo = m; else hi = m;
    }
    const double a0 = arcAt(lo), a1 = arcAt(hi);
    const float t = (float)((a0 - target) / std::max(a0 - a1, 1e-9));
    osg::Quat qa, qb;
    histAt(b, lo, qa);
    histAt(b, hi, qb);
    out.slerp(t, qa, qb);
}

// ------------------------------------------------------------------------------------------------
static float g_waterLevel = 0.0f;
static inline float floorAtRef(float x, float z)
{
    // M2: x is a REFERENCE-frame coordinate (the route and the brain live in the reference frame),
    // while islandHeight() takes a LOCAL-frame x and maps it with twWorldX internally. Passing the
    // reference x straight in mirrored the query across the island: at the breach the whale sampled
    // the shallow east shelf (floor -7.5 m) instead of the 10 m deep bay, so the depth spring clamped
    // it at floor + 5.2 = -2.4 m, the launch key tripped "already above water" one frame in and the
    // breach never cleared the surface. Convert reference -> local here (local x = twWorldX(ref x)).
    return islandHeight(twWorldX(x), z);
}
static inline float waterAtRef(float x, float z)
{
    return twWaterQuery::heightAt(-x, z);  // the query works in local coordinates
}

// ------------------------------------------------------------------------------------------------
static void startSequence(Brain& b)
{
    const int n = 3 + (int)std::floor(wrand(b) * 4.0f);
    b.keys.clear();
    {
        Key k; k.t = 9; k.depth = 1.3f; k.pitch = 0.08f; k.arch = 0; k.follow = 0.85f;
        k.speed = SURFACE_SPEED; k.stroke = 0.07f; b.keys.push_back(k);
    }
    for (int i = 0; i < n; ++i)
    {
        Key k; k.t = 3.5f; k.depth = 1.12f; k.pitch = 0.1f; k.arch = 0.02f; k.follow = 0.85f;
        k.speed = SURFACE_SPEED; k.stroke = 0.03f; k.blow = 1; b.keys.push_back(k);
        if (i < n - 1)
        {
            Key a; a.t = 4; a.depth = 2.2f; a.pitch = -0.14f; a.arch = -0.05f; a.follow = 0.92f;
            a.speed = SURFACE_SPEED; a.stroke = 0.04f; b.keys.push_back(a);
            Key d; d.t = 7.0f + wrand(b) * 6.0f; d.depth = 3.4f; d.pitch = 0; d.arch = 0;
            d.follow = 0.85f; d.speed = SURFACE_SPEED; d.stroke = 0.06f; b.keys.push_back(d);
            Key r; r.t = 5; r.depth = 1.3f; r.pitch = 0.08f; r.arch = 0; r.follow = 0.85f;
            r.speed = SURFACE_SPEED; r.stroke = 0.06f; b.keys.push_back(r);
        }
    }
    if (wrand(b) < (b.forceBreach ? 1.0f : 0.5f))
    {
        Key a; a.t = 7; a.depth = 9; a.pitch = -0.2f; a.arch = 0; a.follow = 0.6f;
        a.speed = 2.4f; a.stroke = 0.1f; b.keys.push_back(a);
        Key l; l.t = 6; l.depth = 9; l.pitch = 0.45f; l.arch = 0; l.follow = 0.3f;
        l.speed = 3.5f; l.stroke = 0.14f; l.breach = 1; b.keys.push_back(l);
        Key air; air.t = 6; air.depth = 2; air.pitch = 0; air.arch = 0; air.follow = 0.3f;
        air.speed = 2.5f; air.stroke = 0.05f; air.breach = 2; b.keys.push_back(air);
        Key f; f.t = 6; f.depth = 2.4f; f.pitch = 0.05f; f.arch = 0; f.follow = 0.85f;
        f.speed = SURFACE_SPEED; f.stroke = 0.05f; b.keys.push_back(f);
    }
    {
        Key k; k.t = 3; k.depth = 1.25f; k.pitch = -0.12f; k.arch = -0.14f; k.follow = 0.85f;
        k.speed = 1.8f; k.stroke = 0.02f; b.keys.push_back(k);
        Key f; f.t = 4.5f; f.depth = 5.5f; f.pitch = -0.95f; f.arch = -0.12f; f.follow = 0.12f;
        f.speed = 1.9f; f.stroke = 0.0f; f.fluke = 2; b.keys.push_back(f);
        Key d; d.t = 6; d.depth = 11; d.pitch = -0.45f; d.arch = 0; d.follow = 0.6f;
        d.speed = 2.2f; d.stroke = 0.08f; b.keys.push_back(d);
        Key c; c.t = 8; c.depth = 10; c.pitch = 0; c.arch = 0; c.follow = 0.85f;
        c.speed = CRUISE_SPEED; c.stroke = 0.1f; b.keys.push_back(c);
    }
    b.seqI = 0; b.seqT = 0; b.seqBlown = false;
    b.seqActive = true;
    b.state = 1;
    OSG_NOTICE << "[Tidewater] whale surfacing: " << n << " breaths, " << b.keys.size()
               << " keys" << std::endl;
}

static void nextKey(Brain& b, int expect)
{
    if (!b.seqActive) return;
    const size_t nxt = (size_t)b.seqI + 1;
    if (nxt >= b.keys.size() || b.keys[nxt].breach != expect) return;
    b.seqI++;
    b.seqT = 0;
    b.breaches++;
}

static void flippers(Brain& b, float dt, const Key& target)
{
    const bool surface = (b.state == 1) && (b.water - b.y < 2.5f);
    const float turn = std::max(-1.0f, std::min(1.0f, b.yawRate * 25.0f));
    const float row = b.time * TAU_F / 11.0f;
    const bool air = (target.breach == 2);
    if (surface && (b.water - b.y < 1.35f) && !b.slapActive && !air)
    {
        b.slapTimer -= dt;
        if (b.slapTimer < 0)
        {
            b.slapActive = true;
            b.slapSide = (wrand(b) < 0.5f) ? 0 : 1;
            b.slapT = 0;
            b.slapHit = false;
            b.slapTimer = 18.0f + wrand(b) * 25.0f;
        }
    }
    for (int s = 0; s < 2; ++s)
    {
        Fin& f = b.fin[s];
        const float sg = (s == 0) ? 1.0f : -1.0f;
        const float ph = row + (float)s * 0.35f;
        float sweep = 0.18f * std::sin(ph) + 0.1f + (surface ? 0.12f : 0.0f);
        float lift = 0.1f * std::sin(ph + 0.8f) - sg * turn * 0.45f + (surface ? 0.08f : 0.0f);
        float twist = 0.3f * std::cos(ph) + b.pitch * 0.6f;
        sweep += std::max(0.0f, sg * turn) * 0.25f;
        float stiff = 0.45f;
        if (air)
        {
            sweep = 0.45f; lift = 0.7f; twist = 0.3f; stiff = 2.5f;
        }
        else if (b.slapActive && b.slapSide == s)
        {
            const float t = b.slapT;
            if (t < 3.5f) { lift = 1.55f; sweep = 0.35f; twist = -0.2f; stiff = 0.9f; }
            else
            {
                lift = -0.45f; twist = 0.35f; stiff = 9.0f;
                if (t > 3.8f && !b.slapHit) { b.slapHit = true; b.slaps++; }
            }
        }
        const float k = stiff, c = 2.0f * std::sqrt(stiff) * 0.9f;
        f.vs += ((sweep - f.sweep) * k - f.vs * c) * dt;
        f.vl += ((lift - f.lift) * k - f.vl * c) * dt;
        f.vt += ((twist - f.twist) * k - f.vt * c) * dt;
        f.sweep += f.vs * dt;
        f.lift += f.vl * dt;
        f.twist += f.vt * dt;
    }
    if (b.slapActive)
    {
        b.slapT += dt;
        if (b.slapT > 6.0f) b.slapActive = false;
    }
}

static void place(Brain& b, float dt)
{
    osg::Vec3 p;
    routeAt(b, b.u, p);
    const float yaw0 = b.yaw;
    b.yaw = routeYaw(b, b.u);
    if (dt > 0)
        b.yawRate += (wrapPi(b.yaw - yaw0) / dt - b.yawRate) * std::min(1.0f, dt * 1.2f);
    const float curv = (routeYaw(b, b.u + 3.0f) - routeYaw(b, b.u - 3.0f)) / 6.0f;
    const float rollT = std::max(-0.22f, std::min(0.22f, -curv * b.speed * 1.6f));
    b.rollV += ((rollT - b.roll) * 0.6f - b.rollV * 1.4f) * dt;
    b.roll += b.rollV * dt;
    b.position.set(p.x(), b.y, p.z());
    // THREE Euler(-(pitch + bob), yaw, roll + breachRoll, 'YXZ')  ->  qY * qX * qZ
    const osg::Quat qy = qAxis(osg::Vec3(0, 1, 0), b.yaw);
    const osg::Quat qx = qAxis(osg::Vec3(1, 0, 0), -(b.pitch + b.bob));
    const osg::Quat qz = qAxis(osg::Vec3(0, 0, 1), b.roll + b.breachRoll);
    b.quaternion = qy * qx * qz;
}

static void brainUpdate(Brain& b, float dt)
{
    dt = std::min(dt, 0.1f);
    b.time += dt;
    {
        const float hx = b.position.x() + std::sin(b.yaw) * 3.0f;
        const float hz = b.position.z() + std::cos(b.yaw) * 3.0f;
        const float h = waterAtRef(hx, hz);
        if (std::isfinite(h)) b.water += (h - b.water) * std::min(1.0f, dt * 4.0f);
    }
    b.wetAge = (b.backDepth() < 0.05f) ? b.wetAge + dt : 0.0f;

    // ---- sequencer
    const float frac = (float)std::fmod((float)std::fmod(b.u / b.length, 1.0f) + 1.0f, 1.0f);
    if (b.state == 0 && frac > SURFACE_AT && frac < SURFACE_AT + 0.05f && !b.lastWrap)
    {
        startSequence(b);
        b.lastWrap = true;
    }
    if (frac < SURFACE_AT - 0.1f || frac > SURFACE_AT + 0.3f) b.lastWrap = false;

    Key target;               // default cruise: depth 9.5, pitch 0, arch 0, follow .85, speed 2.6
    Key* keyp = 0;
    b.blow = 0;
    b.flukeUp = 0;
    if (b.seqActive)
    {
        if (b.seqI < (int)b.keys.size())
        {
            keyp = &b.keys[(size_t)b.seqI];
            target = *keyp;
            target.t = keyp->t;
            b.seqT += dt;
            if (target.blow)
            {
                const float tb = b.seqT - 0.6f;
                b.blow = (tb > 0 && tb < 1.4f)
                       ? std::pow(std::sin(PI_F * std::min(tb / 1.4f, 1.0f)), 0.5f) : 0.0f;
                if (tb > 0 && !b.seqBlown) b.seqBlown = true;
            }
            if (target.fluke) b.flukeUp = std::min(1.0f, b.seqT / std::max(target.t, 1e-3f));
            if (b.seqT >= target.t)
            {
                b.seqI++;
                b.seqT = 0;
                b.seqBlown = false;
                if (b.seqI >= (int)b.keys.size()) { b.seqActive = false; b.state = 0; }
            }
        }
        else { b.seqActive = false; b.state = 0; }
    }

    // ---- depth: critically damped toward the target, never near the seafloor
    const float x = b.position.x(), z = b.position.z();
    const float sy = std::sin(b.yaw), cy = std::cos(b.yaw);
    float floorz = -1e9f;
    static const float LA[7] = { -9, -5, 0, 5, 10, 16, 24 };
    for (int i = 0; i < 7; ++i)
        floorz = std::max(floorz, floorAtRef(x + sy * LA[i], z + cy * LA[i]));
    const float yT = std::max(b.water - target.depth, floorz + 5.2f);
    const float w = target.fluke ? 1.0f : 0.7f;
    float ay = (yT - b.y) * w * w - 2.0f * w * b.vy;
    if (target.breach == 1)
    {
        ay = 14.0f;
        if (b.y > b.water - 2.5f) nextKey(b, 2);
    }
    else if (target.breach == 2)
    {
        ay = (b.vy > 0 || b.y > b.water - 1.0f) ? -9.81f
                                              : (yT - b.y) * 0.5f - 1.5f * b.vy;
        b.breachRoll += (1.9f - b.breachRoll) * std::min(1.0f, dt * 1.2f);
        if (b.vy < 0 && b.y < b.water - 1.5f && keyp && !keyp->splashed)
        {
            keyp->splashed = true;
            b.splashes++;
        }
    }
    if (target.breach != 2)
        b.breachRoll += (0.0f - b.breachRoll) * std::min(1.0f, dt * 0.6f);
    b.vy += ay * dt;
    b.y += b.vy * dt;
    const float hard = floorz + 4.6f;
    if (b.y < hard) { b.y = hard; b.vy = std::max(b.vy, 0.0f); }

    const float k = std::min(1.0f, dt * 1.2f);
    b.speed += (target.speed - b.speed) * std::min(1.0f, dt * 0.5f);
    const float pitchT = std::atan2(b.vy, std::max(b.speed, 0.5f)) * 0.8f + target.pitch;
    b.pitch += (pitchT - b.pitch) *
               std::min(1.0f, dt * (target.breach ? 2.5f : (target.fluke ? 1.1f : 0.9f)));
    b.arch += (target.arch - b.arch) * k;
    b.follow += (target.follow - b.follow) * std::min(1.0f, dt * (target.fluke ? 1.5f : 0.8f));
    b.strokeAmp += (target.stroke - b.strokeAmp) * std::min(1.0f, dt * 0.6f);
    b.headPitch += ((target.blow ? 0.03f : 0.0f) - b.headPitch) * k;
    b.strokePhase += TAU_F * (0.09f + 0.042f * b.speed) * dt;
    b.bob = -b.strokeAmp * 0.12f * std::sin(b.strokePhase + 0.5f);
    flippers(b, dt, target);

    // ---- advance along the route
    const float du = b.speed * std::cos(b.pitch) * dt;
    b.u += du;
    place(b, dt);
    b.arc += du;
    historyRecord(b, b.arc);
}

// ================================================================================================
// spine rig (Whale.js _setupRig / _pose), in the reference frame
struct Rig
{
    float zHead, dz;
    int rootIndex;
    float restY[K], restZ[K];
    osg::Vec3 pos[K];
    osg::Quat rot[K];
    osg::Vec4 P[2 * K];       // xyz = frame position, w = rest y of that frame
    osg::Quat R[2 * K];
    osg::Vec4 flip[4];
    osg::Vec3 pecRoot[2];
    osg::Vec3 blowLocal;
    bool hasPrev;

    Rig() : zHead(0), dz(0), rootIndex(0), hasPrev(false)
    {
        for (int i = 0; i < K; ++i)
        {
            restY[i] = restZ[i] = 0;
            pos[i].set(0, 0, 0);
            rot[i].set(0.0, 0.0, 0.0, 1.0);
            P[i].set(0, 0, 0, 0);
            P[K + i].set(0, 0, 0, 0);
            R[i].set(0.0, 0.0, 0.0, 1.0);
            R[K + i].set(0.0, 0.0, 0.0, 1.0);
        }
        for (int i = 0; i < 4; ++i) flip[i].set(1, 0, 0, 0);
        pecRoot[0].set(0, 0, 0);
        pecRoot[1].set(0, 0, 0);
        blowLocal.set(0, 0, 0);
    }
};

struct Centerline
{
    std::vector<float> cz, cy;
    float ycAt(float z) const
    {
        if (cz.empty()) return 0.0f;
        if (z >= cz[0]) return cy[0];
        for (size_t i = 1; i < cz.size(); ++i)
            if (z >= cz[i])
                return cy[i - 1] + (cy[i] - cy[i - 1]) * (z - cz[i - 1]) / (cz[i] - cz[i - 1]);
        return cy[cy.size() - 1];
    }
};

static void setupRig(Rig& r, const Centerline& cl, float snoutZ, float notchZ,
                     const osg::Vec3& blowhole, const osg::Vec3& pl, const osg::Vec3& pr)
{
    r.zHead = snoutZ + 0.15f;
    const float zTail = notchZ - 1.2f;        // past the fluke tips
    r.dz = (r.zHead - zTail) / (float)(K - 1);
    for (int k = 0; k < K; ++k)
    {
        const float z = r.zHead - (float)k * r.dz;
        r.restZ[k] = z;
        r.restY[k] = cl.ycAt(z);
    }
    r.rootIndex = (int)std::floor(r.zHead / r.dz + 0.5f);
    r.pecRoot[0] = pl;
    r.pecRoot[1] = pr;
    r.blowLocal = blowhole;
    OSG_NOTICE << "[Tidewater] whale rig: zHead " << r.zHead << " dz " << r.dz
               << " root frame " << r.rootIndex << std::endl;
}

static void rigPose(Rig& r, Brain& b)
{
    const osg::Vec3 X(1, 0, 0);
    for (int k = 0; k < K; ++k) { r.P[K + k] = r.P[k]; r.R[K + k] = r.R[k]; }

    const osg::Quat Qr = b.quaternion;
    for (int k = 0; k < K; ++k)
    {
        const float z = r.restZ[k];
        osg::Quat q;
        if (z >= 0.0f)
        {
            const float recoil = -b.strokeAmp * 0.1f * std::sin(b.strokePhase + 0.6f)
                               * std::min(1.0f, z / 5.0f);
            q = Qr * qAxis(X, recoil + b.headPitch * std::min(1.0f, z / 4.0f));
        }
        else
        {
            const float d = -z;
            osg::Quat qp;
            pathRotation(b, d, qp);
            q.slerp(b.follow, Qr, qp);
            const float L = 9.6f;
            const float u = std::min(d / L, 1.15f);
            const float env = u * u * 1.1f + 0.05f * u;
            const float ph = b.strokePhase - d * 0.52f;
            float beta = b.strokeAmp * env * (std::sin(ph) + 0.22f * std::sin(2.0f * ph));
            if (d > 7.6f)
                beta += b.strokeAmp * 2.0f * std::sin(ph + 1.35f) * std::min(1.0f, (d - 7.6f) / 1.2f);
            beta += b.arch * 3.0f * std::min(d / 6.0f, 1.0f);
            q = q * qAxis(X, beta);
        }
        r.rot[k] = q;
    }

    // positions: integrate the chain outward from the root
    const int ri = r.rootIndex;
    r.pos[ri] = b.position + r.rot[ri] * osg::Vec3(0, r.restY[ri], r.restZ[ri]);
    for (int k = ri - 1; k >= 0; --k)
    {
        osg::Quat q;
        q.slerp(0.5f, r.rot[k], r.rot[k + 1]);
        const osg::Vec3 v(0, r.restY[k] - r.restY[k + 1], r.restZ[k] - r.restZ[k + 1]);
        r.pos[k] = r.pos[k + 1] + q * v;
    }
    for (int k = ri + 1; k < K; ++k)
    {
        osg::Quat q;
        q.slerp(0.5f, r.rot[k], r.rot[k - 1]);
        const osg::Vec3 v(0, r.restY[k] - r.restY[k - 1], r.restZ[k] - r.restZ[k - 1]);
        r.pos[k] = r.pos[k - 1] + q * v;
    }

    for (int k = 0; k < K; ++k)
    {
        r.P[k].set(r.pos[k].x(), r.pos[k].y(), r.pos[k].z(), r.restY[k]);
        const osg::Quat& q = r.rot[k];
        if (k > 0 && (q.x() * r.R[k - 1].x() + q.y() * r.R[k - 1].y()
                    + q.z() * r.R[k - 1].z() + q.w() * r.R[k - 1].w()) < 0.0f)
            r.R[k] = osg::Quat(-q.x(), -q.y(), -q.z(), -q.w());
        else
            r.R[k] = q;
    }

    // flippers: axis-angle relative to the bind pose (Whale.flipperRotation -> Whale._pose)
    for (int s = 0; s < 2; ++s)
    {
        const float sg = (s == 0) ? 1.0f : -1.0f;
        const Fin& f = b.fin[s];
        // THREE Euler(f.twist, sg*(0.12+sweep), sg*(-0.28+lift), 'YZX') -> qY * qZ * qX
        const osg::Quat qy = qAxis(osg::Vec3(0, 1, 0), sg * (0.12f + f.sweep));
        const osg::Quat qz = qAxis(osg::Vec3(0, 0, 1), sg * (-0.28f + f.lift));
        const osg::Quat qx = qAxis(osg::Vec3(1, 0, 0), f.twist);
        const osg::Quat q = qy * qz * qx;
        const float w = (float)std::min(1.0, std::fabs((double)q.w()));
        const float ang = 2.0f * std::acos(w);
        const float sgn = (q.w() < 0.0f) ? -1.0f : 1.0f;
        const float sn = std::sqrt(std::max((double)1e-12, 1.0 - (double)q.w() * (double)q.w()));
        if (ang < 1e-5f) r.flip[s].set(1, 0, 0, 0);
        else r.flip[s].set(q.x() / sn * sgn, q.y() / sn * sgn, q.z() / sn * sgn, ang);
    }
    r.flip[2] = r.flip[0];
    r.flip[3] = r.flip[1];
    if (!r.hasPrev)
    {
        for (int k = 0; k < K; ++k) { r.P[K + k] = r.P[k]; r.R[K + k] = r.R[k]; }
        r.hasPrev = true;
    }
}

// world position of a rest-frame point (CPU copy of Whale.toWorld)
static osg::Vec3 toWorld(Rig& r, const osg::Vec3& local)
{
    float fi = (r.zHead - local.z()) / r.dz;
    fi = std::max(0.0f, std::min((float)(K - 1) - 0.001f, fi));
    const int i = (int)std::floor(fi);
    const float t = fi - (float)i;
    const float yc = r.restY[i] + (r.restY[i + 1] - r.restY[i]) * t;
    osg::Quat q;
    q.slerp(t, r.rot[i], r.rot[i + 1]);
    osg::Vec3 out(local.x(), local.y() - yc, 0.0f);
    out = q * out;
    const osg::Vec3 p0(r.P[i].x(), r.P[i].y(), r.P[i].z());
    const osg::Vec3 p1(r.P[i + 1].x(), r.P[i + 1].y(), r.P[i + 1].z());
    return out + p0 * (1.0f - t) + p1 * t;
}

// ================================================================================================
// model
struct Lod
{
    int nv, ni;
    const float* pos;
    const short* nrm;
    const float* uv;
    const float* rig;
    const unsigned int* idx;
};

struct Mark
{
    float x, z, r, age, life, peak, yaw;
    int kind;         // 0 foam, 1 slick (the flat "fluke print", WhaleWater.js kind: 'slick')
};

struct Ctx
{
    bool ready;
    Brain brain;
    Rig rig;
    Centerline cl;
    float clSnoutZ, clNotchZ;
    osg::Vec3 clBlow, clPecL, clPecR;
    std::vector<unsigned char> bin;
    Lod lod[3];
    int curLod, maxLod;

    osg::ref_ptr<osg::Vec3Array> vpos;
    osg::ref_ptr<osg::Vec3Array> vnrm;
    osg::ref_ptr<osg::Vec2Array> vuv;
    osg::ref_ptr<osg::Geode> geode[3];
    osg::ref_ptr<osg::Geometry> geo[3];
    osg::BoundingBox box;

    osg::ref_ptr<osg::Group> group;
    osg::ref_ptr<osg::Uniform> uWater, uWet;

    // water marks (simplified WhaleWater.js)
    std::vector<Mark> marks;
    float foamTimer, blowAcc, blowH;
    int wakeEmit;
    bool slickDone;
    bool slickNew;    // Wave 7 fluke-print slick (TW_WHALESLICK=0: old flat decal)
    int prevBreaches, prevSplashes, prevSlaps;
    osg::ref_ptr<osg::Geode> wakeGeode;
    osg::ref_ptr<osg::Geometry> wakeGeo;
    osg::ref_ptr<osg::Vec3Array> wakePos;
    osg::ref_ptr<osg::Vec2Array> wakeUV;
    osg::ref_ptr<osg::Vec4Array> wakeCol;
    osg::ref_ptr<osg::DrawArrays> wakeDraw;
    int wakeVerts;

    // telemetry
    FILE* log;
    float lastLodDist;
    float visibleDist;
    int visibleFlag;
    int triangles;
    int dbgCount;

    Ctx()
        : ready(false), clSnoutZ(5.95f), clNotchZ(-8.7f), curLod(0), maxLod(0), foamTimer(0), blowAcc(0), blowH(0), wakeEmit(0),
          slickDone(false), slickNew(true), prevBreaches(0), prevSplashes(0), prevSlaps(0), wakeVerts(0), log(0),
          lastLodDist(0), visibleDist(0), visibleFlag(0), triangles(0), dbgCount(0)
    {
        clBlow.set(0, 1.1506f, 3.016f);
        clPecL.set(1.09739f, -0.29017f, 1.189f);
        clPecR.set(-1.09739f, -0.29017f, 1.189f);
        box = osg::BoundingBox(osg::Vec3(-1, -1, -1), osg::Vec3(1, 1, 1));
        for (int i = 0; i < 3; ++i)
        {
            lod[i].nv = lod[i].ni = 0;
            lod[i].pos = 0; lod[i].nrm = 0; lod[i].uv = 0; lod[i].rig = 0; lod[i].idx = 0;
        }
    }
};
static Ctx g_w;

// the three LOD blocks of humpback.bin (humpback.json "levels", byte offsets of each attribute)
struct LodDesc { int nv, ni, pos, nrm, uv, rig, index; };
static const LodDesc LODS[3] = {
    { 40212, 239610, 0, 482544, 723824, 1367216, 2010608 },
    { 5898, 34806, 2969056, 3039840, 3075232, 3169600, 3263968 },
    { 908, 5202, 3403200, 3414096, 3419552, 3434080, 3448608 }
};

// dynamic bound around the posed whale
struct TwWhaleGeometry : public osg::Geometry
{
    TwWhaleGeometry() {}
    TwWhaleGeometry(const TwWhaleGeometry& rhs, const osg::CopyOp& op = osg::CopyOp::SHALLOW_COPY)
        : osg::Geometry(rhs, op) {}
    osg::Object* cloneType() const { return new TwWhaleGeometry(); }
    osg::Object* clone(const osg::CopyOp& op) const { return new TwWhaleGeometry(*this, op); }
    osg::BoundingBox computeBoundingBox() const { return g_w.box; }
#if OSG_VERSION_GREATER_THAN(3, 3, 0)
    osg::BoundingSphere computeBound() const
    {
        return osg::BoundingSphere(g_w.box.center(), g_w.box.radius());
    }
#else
    osg::BoundingBox computeBound() const { return g_w.box; }
#endif
};

static bool readRigFile(const std::string& path, Centerline& cl, float& snoutZ, float& notchZ,
                        osg::Vec3& blowhole, osg::Vec3& pecL, osg::Vec3& pecR)
{
    FILE* f = std::fopen(path.c_str(), "r");
    if (!f) { OSG_WARN << "[Tidewater] whale rig file missing: " << path << std::endl; return false; }
    char line[512];
    snoutZ = 5.95f; notchZ = -8.7f;
    blowhole.set(0, 1.1506f, 3.016f);
    pecL.set(1.09739f, -0.29017f, 1.189f);
    pecR.set(-1.09739f, -0.29017f, 1.189f);
    while (std::fgets(line, sizeof(line), f))
    {
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
        if (!std::strncmp(line, "snoutZ ", 7)) snoutZ = (float)std::atof(line + 7);
        else if (!std::strncmp(line, "notchZ ", 7)) notchZ = (float)std::atof(line + 7);
        else if (!std::strncmp(line, "blowhole ", 9))
            std::sscanf(line + 9, "%f %f %f", &blowhole[0], &blowhole[1], &blowhole[2]);
        else if (!std::strncmp(line, "pecL ", 5))
            std::sscanf(line + 5, "%f %f %f", &pecL[0], &pecL[1], &pecL[2]);
        else if (!std::strncmp(line, "pecR ", 5))
            std::sscanf(line + 5, "%f %f %f", &pecR[0], &pecR[1], &pecR[2]);
        else if (!std::strncmp(line, "c ", 2))
        {
            float z = 0, y = 0;
            if (std::sscanf(line + 2, "%f %f", &z, &y) == 2) { cl.cz.push_back(z); cl.cy.push_back(y); }
        }
    }
    std::fclose(f);
    return cl.cz.size() > 8;
}

// ------------------------------------------------------------------------------------------------
// skin the active LOD (CPU copy of the reference's whalePose() vertex shader)
static void poseVerts(int li)
{
    const Lod& L = g_w.lod[li];
    if (!g_w.vpos.valid() || L.nv <= 0) return;
    osg::Vec3* P = &(*g_w.vpos)[0];
    osg::Vec3* N = &(*g_w.vnrm)[0];
    osg::Vec2* T = &(*g_w.vuv)[0];
    const Rig& r = g_w.rig;
    const float invDz = 1.0f / r.dz;
    const osg::Vec3 pecL = r.pecRoot[0], pecR = r.pecRoot[1];
    const osg::Vec3 axL(r.flip[0].x(), r.flip[0].y(), r.flip[0].z());
    const osg::Vec3 axR(r.flip[1].x(), r.flip[1].y(), r.flip[1].z());
    const float angL = r.flip[0].w(), angR = r.flip[1].w();
    const float fiMax = (float)(K - 1) - 0.001f;
    for (int i = 0; i < L.nv; ++i)
    {
        const float* p = L.pos + (size_t)i * 3;
        const short* n = L.nrm + (size_t)i * 3;
        const float* rg = L.rig + (size_t)i * 4;
        const float* uv = L.uv + (size_t)i * 2;
        osg::Vec3 pp(p[0], p[1], p[2]);
        osg::Vec3 nv(n[0] * (1.0f / 32767.0f), n[1] * (1.0f / 32767.0f),
                     n[2] * (1.0f / 32767.0f));
        const float part = rg[1];
        const bool isL = (part > 0.5f && part < 1.5f);
        const bool isR = (part > 1.5f && part < 2.5f);
        if (isL || isR)
        {
            const osg::Vec3& root = isL ? pecL : pecR;
            const osg::Vec3& ax = isL ? axL : axR;
            const float ang = (isL ? angL : angR) * (rg[2] * 0.35f + 0.8f);
            pp = root + rotAxis(ax, ang, pp - root);
            nv = rotAxis(ax, ang, nv);
        }
        float fi = (r.zHead - rg[0]) * invDz;
        fi = std::max(0.0f, std::min(fiMax, fi));
        const int i0 = (int)fi;
        const float t = fi - (float)i0;
        const osg::Vec4& P0 = r.P[i0];
        const osg::Vec4& P1 = r.P[i0 + 1];
        const osg::Quat& Q0 = r.R[i0];
        const osg::Quat& Q1 = r.R[i0 + 1];
        float qx = Q0.x() + (Q1.x() - Q0.x()) * t;
        float qy = Q0.y() + (Q1.y() - Q0.y()) * t;
        float qz = Q0.z() + (Q1.z() - Q0.z()) * t;
        float qw = Q0.w() + (Q1.w() - Q0.w()) * t;
        const float qn = 1.0f / std::sqrt(std::max(1e-12f, qx * qx + qy * qy + qz * qz + qw * qw));
        qx *= qn; qy *= qn; qz *= qn; qw *= qn;
        const float yc = P0.w() + (P1.w() - P0.w()) * t;
        const osg::Vec3 off(pp.x(), pp.y() - yc, pp.z() - rg[0]);
        // q * v  (t = 2 * cross(q.xyz, cross(q.xyz, v) + v * q.w))
        const float cx = qy * off.z() - qz * off.y();
        const float cyy = qz * off.x() - qx * off.z();
        const float cz = qx * off.y() - qy * off.x();
        const float ix = cx + off.x() * qw, iy = cyy + off.y() * qw, iz = cz + off.z() * qw;
        const float rx = qy * iz - qz * iy, ry = qz * ix - qx * iz, rz = qx * iy - qy * ix;
        const float wx = off.x() + 2.0f * rx, wy = off.y() + 2.0f * ry, wz = off.z() + 2.0f * rz;
        const float bx = P0.x() + (P1.x() - P0.x()) * t + wx;
        const float by = P0.y() + (P1.y() - P0.y()) * t + wy;
        const float bz = P0.z() + (P1.z() - P0.z()) * t + wz;
        // normals through the same quaternion
        const float ncx = qy * nv.z() - qz * nv.y();
        const float ncy = qz * nv.x() - qx * nv.z();
        const float ncz = qx * nv.y() - qy * nv.x();
        const float nix = ncx + nv.x() * qw, niy = ncy + nv.y() * qw, niz = ncz + nv.z() * qw;
        const float nrx = qy * niz - qz * niy, nry = qz * nix - qx * niz, nrz = qx * niy - qy * nix;
        const float nnx = nv.x() + 2.0f * nrx, nny = nv.y() + 2.0f * nry,
                    nnz = nv.z() + 2.0f * nrz;
        // reference frame -> local frame: (-x, z, y)
        P[i].set(-bx, bz, by);
        N[i].set(-nnx, nnz, nny);
        T[i].set(uv[0], uv[1]);
    }
    g_w.vpos->dirty();
    g_w.vnrm->dirty();
    g_w.vuv->dirty();
}

static unsigned int g_wakeSeed = 0x1234567u;
static inline float wakeRand()
{
    g_wakeSeed ^= g_wakeSeed << 13;
    g_wakeSeed ^= g_wakeSeed >> 17;
    g_wakeSeed ^= g_wakeSeed << 5;
    return (float)(g_wakeSeed >> 8) * (1.0f / 16777216.0f);
}

// ------------------------------------------------------------------------------------------------
// water marks (simplified WhaleWater.js): churned foam patches + the reference's spray bursts
static void markPush(float x, float z, float r, float life, float peak, int kind = 0, float yaw = 0.0f)
{
    Mark m;
    m.x = x; m.z = z; m.r = r; m.age = 0; m.life = life; m.peak = peak; m.yaw = yaw; m.kind = kind;
    g_w.marks.push_back(m);
    if (g_w.marks.size() > 6) g_w.marks.erase(g_w.marks.begin());
}

static void wakeMarks(Brain& b, float dt)
{
    g_w.wakeEmit = 0;
    if (std::getenv("TW_WHALE_PUFF"))
    {
        // diagnostic: a tall, wide puff at the blowhole every frame (isolates the spray path)
        const osg::Vec3 bp = toWorld(g_w.rig, g_w.rig.blowLocal);
        for (int k = 0; k < 6; ++k)
        {
            twSpray::emitOne(-bp.x() + (wakeRand() - 0.5f) * 2.0f, bp.z() + (wakeRand() - 0.5f) * 2.0f,
                             std::max(bp.y(), b.water) + 0.3f,
                             (wakeRand() - 0.5f) * 2.0f, (wakeRand() - 0.5f) * 2.0f,
                             8.0f + wakeRand() * 3.0f, 0.8f, 1.0f, 4.0f);
        }
    }
    // the churn while the back is out of the water (WhaleWater: a patch every ~1.2 s at mid-body)
    const float d = b.rootDepth();
    const bool breaking = (b.state == 1) && d < 1.6f;
    if (breaking)
    {
        g_w.foamTimer -= dt;
        if (g_w.foamTimer <= 0.0f)
        {
            g_w.foamTimer = 1.2f;
            const osg::Vec3 p = toWorld(g_w.rig,
                osg::Vec3(0, g_w.rig.restY[8], g_w.rig.zHead - 5.0f));
            markPush(p.x(), p.z(), 5.5f, 16.0f, 0.9f);
        }
        // white water along the flanks at the waterline
        if (wakeRand() < dt * 30.0f)
        {
            const float side = (wakeRand() < 0.5f) ? -1.0f : 1.0f;
            osg::Vec3 p = toWorld(g_w.rig,
                osg::Vec3(side * 1.6f, g_w.rig.restY[8],
                          g_w.rig.zHead - 2.0f - wakeRand() * 8.0f));
            twSpray::emitOne(-p.x(), p.z(), b.water + 0.05f,
                             (wakeRand() - 0.5f) * 1.5f, (wakeRand() - 0.5f) * 1.5f,
                             1.6f + wakeRand() * 1.6f, 0.05f, 3.0f, 1.4f);
        }
    }
    // breach: white water where it bursts out, spray where it falls back
    if (b.breaches != g_w.prevBreaches)
    {
        g_w.prevBreaches = b.breaches;
        const osg::Vec3 p = toWorld(g_w.rig, osg::Vec3(0, g_w.rig.restY[2], g_w.rig.zHead - 2.0f));
        markPush(p.x(), p.z(), 6.0f, 14.0f, 1.0f);
        for (int k = 0; k < 9; ++k)
        {
            const float a = (float)k / 9.0f * TAU_F + wakeRand() * 0.5f;
            const float qx = p.x() + std::cos(a) * 5.0f * (0.4f + wakeRand() * 0.6f);
            const float qz = p.z() + std::sin(a) * 5.0f * (0.4f + wakeRand() * 0.6f);
            twSpray::emitOne(-qx, qz, b.water + 0.2f, std::cos(a) * 2.5f, std::sin(a) * 2.5f,
                             4.5f * (0.6f + wakeRand() * 0.5f), 0.3f, 3.0f, 2.8f);
        }
    }
    if (b.splashes != g_w.prevSplashes)
    {
        g_w.prevSplashes = b.splashes;
        const osg::Vec3 p = toWorld(g_w.rig, osg::Vec3(0, g_w.rig.restY[8], g_w.rig.zHead - 5.0f));
        markPush(p.x(), p.z(), 11.0f, 20.0f, 1.0f);
        markPush(p.x() + 3.0f, p.z() - 2.0f, 7.0f, 12.0f, 0.9f);
        for (int k = 0; k < 9; ++k)
        {
            const float a = (float)k / 9.0f * TAU_F + wakeRand() * 0.5f;
            const float qx = p.x() + std::cos(a) * 9.0f * (0.4f + wakeRand() * 0.6f);
            const float qz = p.z() + std::sin(a) * 9.0f * (0.4f + wakeRand() * 0.6f);
            twSpray::emitOne(-qx, qz, b.water + 0.2f, std::cos(a) * 2.5f, std::sin(a) * 2.5f,
                             8.0f * (0.6f + wakeRand() * 0.5f), 0.3f, 3.0f, 2.8f);
        }
    }
    // M2: flipper slap -- a sheet of spray where the flipper comes down on the water. The reference
    // (Whale.js:337-351) emits 4 bursts of 18 SPRAY + 30 DROPLET at the flipper root, 3.2 m outboard
    // and 1.2 m aft of the body. The brain already counts these hits in b.slaps; this branch used to
    // be missing (prevSlaps was written once and never read), so the slap was silent.
    if (b.slaps != g_w.prevSlaps)
    {
        g_w.prevSlaps = b.slaps;
        const int side = b.slapSide;
        const osg::Vec3 r = (side == 0) ? g_w.clPecL : g_w.clPecR;
        const osg::Vec3 p = toWorld(g_w.rig,
            osg::Vec3(r.x() + (side == 0 ? 3.2f : -3.2f), r.y(), r.z() - 1.2f));
        const float px = -p.x(), py = p.z();
        for (int k = 0; k < 4; ++k)
        {
            const float vx = (wakeRand() - 0.5f) * 3.0f;
            const float vz = (wakeRand() - 0.5f) * 3.0f;
            const float vy = 4.5f + wakeRand() * 3.0f;
            // 18 SPRAY: size 0.25, spread 2.4, jitter 0.6, life 2.2
            for (int j = 0; j < 18; ++j)
                twSpray::emitOne(px + (wakeRand() - 0.5f) * 0.6f, py + (wakeRand() - 0.5f) * 0.6f,
                                 b.water + 0.1f, vx + (wakeRand() - 0.5f) * 2.4f,
                                 vz + (wakeRand() - 0.5f) * 2.4f,
                                 vy * (0.75f + 0.5f * wakeRand()), 0.25f, 3.0f, 2.2f);
            // 30 DROPLET: size 0.022, spread 3.0, jitter 0.5, life 2.0
            for (int j = 0; j < 30; ++j)
                twSpray::emitOne(px + (wakeRand() - 0.5f) * 0.5f, py + (wakeRand() - 0.5f) * 0.5f,
                                 b.water + 0.1f, vx + (wakeRand() - 0.5f) * 3.0f,
                                 vz + (wakeRand() - 0.5f) * 3.0f,
                                 vy * (0.8f + 0.4f * wakeRand()), 0.022f, 0.0f, 2.0f);
        }
        markPush(p.x(), p.z(), 3.0f, 8.0f, 0.75f);
        g_w.wakeEmit += 4 * 48;
    }
    // the fluke-up dive leaves a flat "fluke print" slick where the flukes went under (WhaleWater.js
    // kind: 'slick', r 6, life 24, negative strength) plus a small white-water patch for 7 s.
    if (b.flukeUp > 0.6f && !g_w.slickDone)
    {
        g_w.slickDone = true;
        const osg::Vec3 p = toWorld(g_w.rig,
            osg::Vec3(0, g_w.rig.restY[K - 1], g_w.clNotchZ));
        // Wave 7: a subdivided, elongated water-film patch that follows the local swell (r 5.0 ->
        // ~6.8 x 3.1 m ellipse along the heading) with a foam-lace rim/trailing edge in the shader.
        // TW_WHALESLICK=0 builds the old 4.6 m flat quad and uses the old shader branch instead.
        markPush(p.x(), p.z(), 5.0f, 24.0f, 1.0f, 1, b.yaw);
        markPush(p.x(), p.z(), 3.5f, 7.0f, 0.7f, 0);
    }
    if (b.state != 1) g_w.slickDone = false;

    g_w.blowH = 0.0f;
    {
        const osg::Vec3 bp = toWorld(g_w.rig, g_w.rig.blowLocal);
        g_w.blowH = bp.y() - b.water;
    }
    // blow: the reference's column of drops/mist above the blowholes (Whale._effects: 7 spray +
    // 10 mist + 12 droplets per 1/60 s at full blow, launched at 7.5-10 m/s)
    if (b.blow > 0.0f)
    {
        const osg::Vec3 p = toWorld(g_w.rig, g_w.rig.blowLocal);
        // The reference gates the spout on the blowholes clearing the water by 0.3 m. In the ported
        // model the blowhole is 0.85 m above the root axis (humpback.json blowhole [0,1.15,3.02]
        // minus the centreline 0.30), i.e. ~0.4 m lower than Whale.js's 1.25 m "back" estimate, and
        // the depth spring still sits ~0.4 m below the keyframe target 1.7 s into the hold, so the
        // reference's -0.3 m gate never opens. It is widened to -1.1 m; the emitter is clamped to
        // the waterline exactly as the reference does, so the spout still starts at the surface.
        if (p.y() > b.water - 1.1f)
        {
            const float px = -p.x(), py = p.z();
            const float pz = std::max(p.y(), b.water) + 0.15f;
            const float fwdX = -std::sin(b.yaw) * 0.8f, fwdZ = std::cos(b.yaw) * 0.8f;
            const float vUp = 7.5f + 2.5f * b.blow;
            g_w.blowAcc += dt * 60.0f * b.blow;
            int n = (int)g_w.blowAcc;
            if (n > 0)
            {
                g_w.blowAcc -= (float)n;
                if (n > 4) n = 4;
                for (int k = 0; k < 7 * n; ++k)
                    twSpray::emitOne(px + (wakeRand() - 0.5f) * 2.0f, py + (wakeRand() - 0.5f) * 2.0f,
                                     pz, fwdX + (wakeRand() - 0.5f) * 3.2f,
                                     fwdZ + (wakeRand() - 0.5f) * 3.2f,
                                     vUp * (0.85f + 0.30f * wakeRand()), 0.30f, 3.0f, 2.2f);
                for (int k = 0; k < 5 * n; ++k)
                    twSpray::emitOne(px + (wakeRand() - 0.5f) * 1.6f, py + (wakeRand() - 0.5f) * 1.6f,
                                     pz, fwdX * 0.75f + (wakeRand() - 0.5f) * 2.6f,
                                     fwdZ * 0.75f + (wakeRand() - 0.5f) * 2.6f,
                                     vUp * 0.75f * (0.85f + 0.30f * wakeRand()), 0.60f, 1.0f, 3.0f);
                for (int k = 0; k < 12 * n; ++k)
                    twSpray::emitOne(px + (wakeRand() - 0.5f) * 2.2f, py + (wakeRand() - 0.5f) * 2.2f,
                                     pz, fwdX * 0.9f + (wakeRand() - 0.5f) * 3.5f,
                                     fwdZ * 0.9f + (wakeRand() - 0.5f) * 3.5f,
                                     vUp * (0.85f + 0.30f * wakeRand()), 0.018f, 0.0f, 2.2f);
                g_w.wakeEmit = 29 * n;
            }
        }
    }
    // flukes lifting clear: sheets of water pour off the trailing edge
    if (b.flukeUp > 0.05f)
    {
        const float nz = g_w.clNotchZ;
        static const float XS[6] = { -1.9f, -1.2f, -0.5f, 0.5f, 1.2f, 1.9f };
        for (int k = 0; k < 6; ++k)
        {
            const float x = XS[k];
            const float zte = nz - 0.1f - 0.35f * (std::fabs(x) / 2.2f) * (std::fabs(x) / 2.2f);
            const osg::Vec3 p = toWorld(g_w.rig, osg::Vec3(x, g_w.rig.restY[K - 1], zte));
            if (p.y() < b.water + 0.2f) continue;
            twSpray::emitOne(-p.x(), p.z(), p.y(), 0.0f, 0.0f, -0.5f, 0.02f, 0.0f, 1.6f);
        }
    }

    // age the patches
    for (size_t i = 0; i < g_w.marks.size(); ++i) g_w.marks[i].age += dt;
    size_t out = 0;
    for (size_t i = 0; i < g_w.marks.size(); ++i)
        if (g_w.marks[i].age < g_w.marks[i].life) g_w.marks[out++] = g_w.marks[i];
    g_w.marks.resize(out);
}

static void wakeBuild()
{
    if (!g_w.wakeGeo.valid()) return;
    const int MAXQ = 6;
    const int nq = (int)std::min((size_t)MAXQ, g_w.marks.size());
    osg::Vec3* P = &(*g_w.wakePos)[0];
    osg::Vec2* T = &(*g_w.wakeUV)[0];
    osg::Vec4* C = &(*g_w.wakeCol)[0];
    int v = 0;
    static const float CO[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
    static const int TRI[6] = { 0, 1, 2, 0, 2, 3 };
    for (int m = 0; m < nq; ++m)
    {
        const Mark& mk = g_w.marks[(size_t)m];
        const float f = std::max(0.0f, 1.0f - mk.age / mk.life);
        // foam spreads quickly, the flat slick only slowly (WhaleWater.js: +6 %/s vs +2 %/s)
        const float grow = 1.0f + mk.age * (mk.kind == 1 ? 0.02f : 0.06f);
        const float r = mk.r * grow;
        const float strength = mk.peak * f * std::min(1.0f, mk.age * 3.0f);
        if (strength <= 0.001f) continue;
        const float cx = -mk.x, cz = mk.z;    // local frame: (-x_ref, z_ref)
        if (mk.kind == 1 && g_w.slickNew)
        {
            // Wave 7 fluke-print slick: a 9x7 grid stretched along the heading, every vertex on the
            // local water height (so the film follows the swell instead of a flat quad poking
            // through the crests). vUV = 0..1 across the ellipse; vCol = (kind, 1, age fraction,
            // strength). The trailing edge (u -> +1) is the foam-lace side in whalewake.frag.
            const int NU = 9, NV = 7;
            const float fwdX = -std::sin(mk.yaw), fwdZ = std::cos(mk.yaw);   // local heading
            const float sideX = -fwdZ, sideZ = fwdX;
            osg::Vec3 G[9][7];
            for (int i = 0; i < NU; ++i)
            {
                const float u = (float)i / (float)(NU - 1) * 2.0f - 1.0f;
                for (int j = 0; j < NV; ++j)
                {
                    const float w = (float)j / (float)(NV - 1) * 2.0f - 1.0f;
                    const float lx = cx + fwdX * (u * r * 1.38f) + sideX * (w * r * 0.62f);
                    const float lz = cz + fwdZ * (u * r * 1.38f) + sideZ * (w * r * 0.62f);
                    G[i][j].set(lx, lz, twWaterQuery::heightAt(lx, lz) + 0.10f);
                }
            }
            // the draw is a non-indexed triangle list: emit the 6 vertices of every cell in order
            for (int i = 0; i < NU - 1; ++i)
                for (int j = 0; j < NV - 1; ++j)
                {
                    static const int QI[6][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 0 }, { 1, 1 }, { 0, 1 } };
                    for (int k = 0; k < 6; ++k)
                    {
                        const int ii = i + QI[k][0], jj = j + QI[k][1];
                        P[v] = G[ii][jj];
                        T[v].set((float)ii / (float)(NU - 1), (float)jj / (float)(NV - 1));
                        C[v].set(0.0f, 1.0f, (float)(mk.age / mk.life), strength);
                        ++v;
                    }
                }
            continue;
        }
        for (int k = 0; k < 6; ++k)
        {
            const int ci = TRI[k];
            const float lx = cx + CO[ci][0] * r, lz = cz + CO[ci][1] * r;
            // +0.16: high enough that the flat patch stays above the troughs inside its r=4.6 m
            // footprint at grazing angles (it still follows the local water height at the corners).
            const float h = twWaterQuery::heightAt(lx, lz) + 0.16f;
            P[v].set(lx, lz, h);
            T[v].set(CO[ci][0] * 0.5f + 0.5f, CO[ci][1] * 0.5f + 0.5f);
            // vCol.r encodes the mark kind: 1 = foam, 0 = slick (whalewake.frag branches on it)
            C[v].set(mk.kind == 1 ? 0.0f : 1.0f, 1.0f, 1.0f, strength);
            ++v;
        }
    }
    g_w.wakeVerts = v;
    g_w.wakeDraw->setCount(v);
    if (v > 0)
    {
        g_w.wakePos->dirty();
        g_w.wakeUV->dirty();
        g_w.wakeCol->dirty();
    }
}

// ------------------------------------------------------------------------------------------------
static bool load(const std::string& dir)
{
    if (!readRigFile(dir + "twwhale_rig.txt", g_w.cl, g_w.clSnoutZ, g_w.clNotchZ,
                     g_w.clBlow, g_w.clPecL, g_w.clPecR))
        return false;
    FILE* fp = std::fopen((dir + "humpback.bin").c_str(), "rb");
    if (!fp) { OSG_WARN << "[Tidewater] whale geometry missing" << std::endl; return false; }
    std::fseek(fp, 0, SEEK_END);
    const long size = std::ftell(fp);
    std::fseek(fp, 0, SEEK_SET);
    g_w.bin.resize((size_t)size);
    const size_t got = std::fread(g_w.bin.data(), 1, g_w.bin.size(), fp);
    std::fclose(fp);
    if (got != g_w.bin.size())
    {
        OSG_WARN << "[Tidewater] whale geometry truncated: " << got << " / " << g_w.bin.size()
                 << std::endl;
        return false;
    }
    for (int i = 0; i < 3; ++i)
    {
        const LodDesc& d = LODS[i];
        Lod& L = g_w.lod[i];
        L.nv = d.nv; L.ni = d.ni;
        if ((size_t)d.index + (size_t)d.ni * 4 > g_w.bin.size())
        {
            OSG_WARN << "[Tidewater] whale LOD " << i << " out of range" << std::endl;
            return false;
        }
        L.pos = (const float*)(g_w.bin.data() + d.pos);
        L.nrm = (const short*)(g_w.bin.data() + d.nrm);
        L.uv = (const float*)(g_w.bin.data() + d.uv);
        L.rig = (const float*)(g_w.bin.data() + d.rig);
        L.idx = (const unsigned int*)(g_w.bin.data() + d.index);
    }
    OSG_NOTICE << "[Tidewater] whale model: " << g_w.bin.size() << " B, LOD tris "
               << LODS[0].ni / 3 << " / " << LODS[1].ni / 3 << " / " << LODS[2].ni / 3
               << std::endl;
    buildRoute(g_w.brain);
    return true;
}

static osg::Node* create(const std::string& dir)
{
    if (!load(dir)) return NULL;
    setupRig(g_w.rig, g_w.cl, g_w.clSnoutZ, g_w.clNotchZ, g_w.clBlow, g_w.clPecL, g_w.clPecR);

    g_w.vpos = new osg::Vec3Array;
    g_w.vnrm = new osg::Vec3Array;
    g_w.vuv = new osg::Vec2Array;
    const int maxV = LODS[0].nv;
    g_w.vpos->resize(maxV);
    g_w.vnrm->resize(maxV);
    g_w.vuv->resize(maxV);
    g_w.vpos->setDataVariance(osg::Object::DYNAMIC);
    g_w.vnrm->setDataVariance(osg::Object::DYNAMIC);
    g_w.vuv->setDataVariance(osg::Object::DYNAMIC);

    osg::ref_ptr<osg::Texture2D> albedo;
    const bool hasAlbedo = twLoadRawRGBA(dir + "whale_albedo_1024x512.raw", 1024, 512, albedo, true);
    // P16: the reference's height map (humpback_height.png, 16-bit packed in R/G) decoded into a
    // tangent-space normal map + a height/AO channel (round27/tools/decode_height.py).
    osg::ref_ptr<osg::Texture2D> normalMap;
    const bool hasNormal = twLoadRawRGBA(dir + "whale_normal_1024x512.raw", 1024, 512, normalMap, false);

    g_w.group = new osg::Group;
    g_w.group->setName("TwWhale");
    g_w.uWater = new osg::Uniform("whaleWater", 0.0f);
    g_w.uWater->setDataVariance(osg::Object::DYNAMIC);
    g_w.uWet = new osg::Uniform("whaleWet", 0.0f);
    g_w.uWet->setDataVariance(osg::Object::DYNAMIC);
    auto makeWhaleSS = [&]() -> osg::StateSet*
    {
        osg::StateSet* ss = new osg::StateSet;
        osg::Program* program = createProgram("whale.vert", "whale.frag");
        if (program) ss->setAttributeAndModes(program, osg::StateAttribute::ON);
        applyCommonUniforms(ss);
        ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
        ss->addUniform(g_w.uWater.get());
        ss->addUniform(g_w.uWet.get());
        ss->addUniform(new osg::Uniform("whaleHasTex", hasAlbedo ? 1.0f : 0.0f));
        ss->addUniform(new osg::Uniform("whaleHasNormal", hasNormal ? 1.0f : 0.0f));
        if (hasAlbedo)
        {
            ss->addUniform(new osg::Uniform("whaleAlbedo", 25));
            ss->setTextureAttributeAndModes(25, albedo.get(), osg::StateAttribute::ON);
        }
        if (hasNormal)
        {
            ss->addUniform(new osg::Uniform("whaleNormalMap", 26));
            ss->setTextureAttributeAndModes(26, normalMap.get(), osg::StateAttribute::ON);
        }
        return ss;
    };

    for (int i = 0; i < 3; ++i)
    {
        const LodDesc& d = LODS[i];
        osg::ref_ptr<TwWhaleGeometry> geo = new TwWhaleGeometry;
        geo->setUseDisplayList(false);
        geo->setUseVertexBufferObjects(false);
        geo->setVertexArray(g_w.vpos.get());
        geo->setNormalArray(g_w.vnrm.get(), osg::Array::BIND_PER_VERTEX);
        geo->setTexCoordArray(0, g_w.vuv.get());
        osg::ref_ptr<osg::DrawElementsUInt> idx = new osg::DrawElementsUInt(GL_TRIANGLES);
        idx->reserve((size_t)d.ni);
        for (int k = 0; k < d.ni; k += 3)
        {
            // the x mirror flips the winding
            idx->push_back(g_w.lod[i].idx[k]);
            idx->push_back(g_w.lod[i].idx[k + 2]);
            idx->push_back(g_w.lod[i].idx[k + 1]);
        }
        geo->addPrimitiveSet(idx.get());
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->setName(i == 0 ? "TwWhaleLod0" : (i == 1 ? "TwWhaleLod1" : "TwWhaleLod2"));
        geode->addDrawable(geo.get());
        geode->setStateSet(makeWhaleSS());
        geode->setNodeMask(0);
        g_w.group->addChild(geode.get());
        g_w.geo[i] = geo;
        g_w.geode[i] = geode;
    }
    g_w.maxLod = 0;

    // ---- the water marks: up to 6 surface patches (simplified WhaleWater)
    g_w.wakePos = new osg::Vec3Array;
    g_w.wakeUV = new osg::Vec2Array;
    g_w.wakeCol = new osg::Vec4Array;
    // worst case: 6 marks; a Wave-7 slick grid is 8x6 cells x 6 verts = 288, a foam quad 6
    g_w.wakePos->resize(6 * 300);
    g_w.wakeUV->resize(6 * 300);
    g_w.wakeCol->resize(6 * 300);
    g_w.wakePos->setDataVariance(osg::Object::DYNAMIC);
    g_w.wakeUV->setDataVariance(osg::Object::DYNAMIC);
    g_w.wakeCol->setDataVariance(osg::Object::DYNAMIC);
    g_w.wakeDraw = new osg::DrawArrays(GL_TRIANGLES, 0, 0);
    g_w.wakeGeo = new osg::Geometry;
    g_w.wakeGeo->setUseDisplayList(false);
    g_w.wakeGeo->setUseVertexBufferObjects(false);
    g_w.wakeGeo->setVertexArray(g_w.wakePos.get());
    g_w.wakeGeo->setTexCoordArray(0, g_w.wakeUV.get());
    g_w.wakeGeo->setColorArray(g_w.wakeCol.get(), osg::Array::BIND_PER_VERTEX);
    g_w.wakeGeo->addPrimitiveSet(g_w.wakeDraw.get());
    g_w.wakeGeode = new osg::Geode;
    g_w.wakeGeode->setName("TwWhaleWake");
    g_w.wakeGeode->addDrawable(g_w.wakeGeo.get());
    osg::StateSet* ws = g_w.wakeGeode->getOrCreateStateSet();
    osg::Program* wp = createProgram("whalewake.vert", "whalewake.frag");
    if (wp) ws->setAttributeAndModes(wp, osg::StateAttribute::ON);
    applyCommonUniforms(ws);
    ws->setMode(GL_BLEND, osg::StateAttribute::ON);
    ws->setAttributeAndModes(new osg::BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA));
    ws->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    ws->setMode(GL_DEPTH_TEST, osg::StateAttribute::ON);
    ws->setRenderBinDetails(6, "RenderBin");
    {
        // TW_WHALESLICK=0: old flat fluke-print decal + old shader branch (A/B fallback)
        const char* sl = std::getenv("TW_WHALESLICK");
        g_w.slickNew = !(sl && sl[0] == '0');
        ws->addUniform(new osg::Uniform("slickNew", g_w.slickNew ? 1.0f : 0.0f));
    }
    if (g_tex.foamPattern.valid())
    {
        ws->addUniform(new osg::Uniform("whaleFoam", 26));
        ws->setTextureAttributeAndModes(26, g_tex.foamPattern.get(), osg::StateAttribute::ON);
    }
    g_w.wakeGeode->setNodeMask(0);
    g_w.group->addChild(g_w.wakeGeode.get());

    // ---- initial state: the reference starts just before the surfacing zone
    g_w.brain.u = g_w.brain.length * (SURFACE_AT - 0.06f);
    if (const char* fb = std::getenv("TW_WHALE_BREACH"))
        g_w.brain.forceBreach = (fb[0] == '1');
    twWaterQuery::setFrame(0.0f, 0.0f);
    place(g_w.brain, 0.0f);
    for (int i = 60; i >= 0; --i) historyRecord(g_w.brain, -(float)i * 0.4f);
    rigPose(g_w.rig, g_w.brain);
    if (const char* sk = std::getenv("TW_WHALE_SKIP"))
    {
        const float secs = (float)std::atof(sk);
        const int n = (int)(secs * 60.0f);
        for (int i = 0; i < n; ++i) { brainUpdate(g_w.brain, 1.0f / 60.0f); }
        rigPose(g_w.rig, g_w.brain);
        OSG_NOTICE << "[Tidewater] whale skipped " << secs << " s: u " << g_w.brain.u
                   << " frac " << (g_w.brain.u / g_w.brain.length) << " y " << g_w.brain.y
                   << " state " << g_w.brain.state << std::endl;
    }
    {
        const char* lp = std::getenv("TW_WHALELOG");
        if (lp && lp[0]) g_w.log = std::fopen(lp, "w");
    }
    g_w.ready = true;
    return g_w.group.get();
}

static void setVisible(bool v)
{
    if (!g_w.ready) return;
    for (int i = 0; i < 3; ++i)
        if (g_w.geode[i].valid())
            g_w.geode[i]->setNodeMask((v && i == g_w.curLod) ? 0xffffffffu : 0u);
    g_w.visibleFlag = v ? 1 : 0;
}

// brain + rig only (cheap enough to run every frame, like the reference)
static void step(float dt)
{
    if (!g_w.ready) return;
    brainUpdate(g_w.brain, dt);
    rigPose(g_w.rig, g_w.brain);
    g_w.uWater->set(g_w.brain.water);
    g_w.uWet->set(std::exp(-g_w.brain.wetAge / 12.0f));
}

// the reference's LOD + visibility rule (Whale.update), then the CPU skin
static void update(float dt, const osg::Vec3& eye, float waterLevel, const osg::Matrixf& vp)
{
    if (!g_w.ready) return;
    g_waterLevel = waterLevel;
    Brain& b = g_w.brain;
    const osg::Vec3 wpos(-b.position.x(), b.position.z(), b.position.y());
    const osg::Vec3 d3 = eye - wpos;
    const float dist = d3.length();
    g_w.visibleDist = dist;
    const bool camUnder = eye.z() < b.water;
    int lod = g_w.curLod;
    const float up = 1.08f, dn = 0.92f;
    while (lod < 2 && dist > LOD_DIST[lod] * up) lod++;
    while (lod > 0 && dist < LOD_DIST[lod - 1] * dn) lod--;
    g_w.curLod = lod;
    bool visible = true;
    if (dist > MAX_DIST) visible = false;
    if (camUnder && dist > 120.0f) visible = false;
    if (!camUnder && b.backDepth() > 7.0f && dist > 70.0f) visible = false;
    if (!tw_tune::g_v.showWhale) visible = false;
    if (!visible)
    {
        setVisible(false);
        wakeMarks(b, dt);
        wakeBuild();
        return;
    }
    setVisible(true);
    poseVerts(lod);
    g_w.triangles = LODS[lod].ni / 3;
    g_w.box = osg::BoundingBox(wpos - osg::Vec3(12, 12, 12), wpos + osg::Vec3(12, 12, 12));
    // the whale is skinned on the CPU: its vertices move every frame, so the cached cull bounds of
    // the drawables / geode / group must be invalidated or the whale is culled at a stale position.
    for (int i = 0; i < 3; ++i)
    {
        g_w.geo[i]->dirtyBound();
        if (g_w.geode[i].valid()) g_w.geode[i]->dirtyBound();
    }
    if (g_w.group.valid()) g_w.group->dirtyBound();
    if (std::getenv("TW_WHALE_DBG") && (++g_w.dbgCount % 30) == 0)
    {
        const osg::BoundingSphere bs = g_w.geo[0]->getBound();
        std::printf("[whale dbg] eye %.2f %.2f %.2f  wpos %.2f %.2f %.2f  dist %.1f camUnder %d lod %d "
                    "y %.2f water %.2f backDepth %.2f mask0 %x parents %d parent '%s' bound(%.1f,%.1f,%.1f r%.1f)\n",
                    eye.x(), eye.y(), eye.z(), wpos.x(), wpos.y(), wpos.z(), dist, (int)camUnder,
                    lod, b.y, b.water, b.backDepth(), g_w.geode[0]->getNodeMask(),
                    (int)(g_w.group.valid() ? g_w.group->getNumParents() : -1),
                    (g_w.group.valid() && g_w.group->getNumParents() > 0) ? g_w.group->getParent(0)->getName().c_str() : "?",
                    bs.center().x(), bs.center().y(), bs.center().z(), bs.radius());
        std::fflush(stdout);
    }
    wakeMarks(b, dt);
    wakeBuild();
    if (b.state == 1 || b.flukeUp > 0.02f)
        g_w.wakeGeode->setNodeMask(0xffffffffu);
    else if (g_w.marks.empty())
        g_w.wakeGeode->setNodeMask(0);
    if (g_w.log)
    {
        const osg::Vec4 clip = osg::Vec4(wpos, 1.0f) * vp;
        const float nx = (std::fabs(clip.w()) > 1e-6f) ? clip.x() / clip.w() : 9.0f;
        const float ny = (std::fabs(clip.w()) > 1e-6f) ? clip.y() / clip.w() : 9.0f;
        std::fprintf(g_w.log, "%.4f,%.4f,%.6f,%.4f,%d,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.3f,%.3f,%d,%.2f,%.3f,%.3f,%.3f,%d\n",
                     b.time, b.u, b.u / b.length, b.y, b.state, b.seqI, b.pitch, b.roll,
                     b.blow, b.flukeUp, b.speed, b.position.x(), b.position.z(), lod, dist, nx, ny, g_w.blowH, g_w.wakeEmit);
    }
}

// TW_WHALECAM="dist,azDeg,height": ride on the whale (evidence strips for round25)
static bool cameraFollow(osg::Camera* cam, const char* spec)
{
    if (!g_w.ready) return false;
    float dist = 26.0f, az = 200.0f, h = 4.0f;
    std::sscanf(spec, "%f,%f,%f", &dist, &az, &h);
    const Brain& b = g_w.brain;
    const osg::Vec3 w(-b.position.x(), b.position.z(), b.position.y());
    const float a = az * (float)M_PI / 180.0f;
    // height is above the local water surface, so the eye keeps the same framing as the whale
    // rises and dives (h is not relative to the root)
    const osg::Vec3 eye = osg::Vec3(w.x() + std::cos(a) * dist, w.y() + std::sin(a) * dist,
                                    b.water + h);
    const osg::Vec3 tgt = w + osg::Vec3(0, 0, -0.4f);
    cam->setViewMatrixAsLookAt(eye, tgt, osg::Vec3(0, 0, 1));
    return true;
}

// the wake patches are translucent and must NOT enter the opaque scene copy / refraction pass
static osg::Node* wakeNode() { return g_w.wakeGeode.get(); }

static void closeLog()
{
    if (g_w.log) { std::fclose(g_w.log); g_w.log = 0; }
}

} // namespace twWhale

#endif
