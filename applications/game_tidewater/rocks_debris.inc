// ============================================================================ M1 Wave 5: rocks + debris
//
// Rocks and shoreline/village debris, ported from the reference world:
//   * world/Rocks.js + terrain/RockGeometry.js -> procedural boulders: four shapes (boulder,
//     block, slab, spire) carved by random fracture planes + fbm, two LODs (80 / 320 tris), scattered
//     around the sea stacks, along the rocky shores, as talus below cliffs, as outcrops on the
//     hillsides and as boulder groups where the beach meets the headlands.  Placement uses the
//     reference's own rules (random scan + cluster noise + keep-out zones: paths, pier, spawn,
//     reef, village colliders, the clear sandy bay).  One merged mesh, one draw, one program
//     (rock.vert/frag); receives the shared shadows / hill shadow / cloud / ambient / local lights
//     and the haze, and casts into the cascades (the reference casts the nearK LOD).
//   * world/Debris.js + debris/{DebrisPlacement,DebrisShapes,NatureMaterial,PebbleField}.js ->
//     driftwood logs with root flares and branch stubs on the storm line, wrack-line branch pieces,
//     twigs, shells, conch, coral rubble, coconuts/husks, pumice, seaweed/sargassum mats, planks,
//     rope/float/bottle litter, fallen palm fronds and coconuts under the palms, cove stones on the
//     rocky intertidal, and a pebble/cobble/grit field along the wrack line.  Placement mirrors
//     DebrisPlacement: _logs (storm line h 1.9-3.2 + 2 m seaward), _palmLitter, _wrack (h 1.5 /
//     storm 2.15 line, patchy), _coves (rocky intertidal), and keeps clear of the pier, boardwalk,
//     paths, house/prop colliders, the spawn, rocks, palm trunks and earlier items.
//   * debris.frag: one procedure for kind = stone / coconut / weed / shell / coral / frond /
//     driftwood / plank / hard bits, from NatureMaterial.js (driftwood grain + bark, bleached
//     coral, ribbed shells, golden-to-black weed, palm-frond veins); shared lighting + fog.
//   * Two dead-simple merged meshes for debris: "cast" (driftwood logs/branches, coconuts, planks,
//     cove stones >= 0.2 m -- the reference's caster set) and "small" (shells, twigs, weed, fronds,
//     small stones -- receivers only, as in the reference).  Pebbles are their own mesh (camera
//     distance fade is not needed for a static wrack band; TW_PEBBLES=0 drops them).
//
// Switches (read here, no tunables.inc edits): TW_ROCKS=0, TW_DEBRIS=0, TW_PEBBLES=0.
// Reference coordinates are used throughout for placement; the emitters convert to the local
// frame with twWorldX() (local x = -ref x, local y = ref z, local z = up).  Terrain masks are read
// in reference coordinates (twTerrain::mask(m, refX, refZ) -- see the mask/hight frame note in the
// report; rocks use a sand+slope+coast-proximity proxy for the reference rock mask, because the
// baked rock mask plane is broken by tw_gen_terrain.h's packing).
//
// Visible entry points (called from tidewater_main.cpp right after the casters/non-casters are
// assembled): twRocksDebris::build(), then rockNode() / debrisCastNode() -> casters,
// debrisSmallNode() / pebbleNode() -> nonCasters.

#ifndef TW_ROCKS_DEBRIS_INC
#define TW_ROCKS_DEBRIS_INC

#include <unordered_map>

namespace twRocksDebris
{
static const float kPi = 3.14159265358979f;
static const float kTau = 6.28318530717959f;

static inline float rdClamp(float x, float a, float b) { return x < a ? a : (x > b ? b : x); }
static inline float rdSstep(float a, float b, float x)
{
    float t = rdClamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
static inline float rdFrac(float x) { return x - std::floor(x); }

// ---------------------------------------------------------------------------- RNG / noise
// mulberry32 (reference util/Noise.js) so the scatter is deterministic and seed-compatible.
struct Rng
{
    unsigned int s;
    explicit Rng(unsigned int seed = 1u) : s(seed) {}
    float next()
    {
        s += 0x6D2B79F5u;
        unsigned int t = s;
        t = (t ^ (t >> 15)) * (t | 1u);
        t ^= t + ((t ^ (t >> 7)) * (t | 61u));
        return (float)((t ^ (t >> 14)) >> 8) * (1.0f / 16777216.0f);
    }
};

// Reference Noise2D (gradient noise in [-1,1]).
struct RdNoise2D
{
    unsigned char perm[512];
    float grad[512];
    explicit RdNoise2D(unsigned int seed = 1u)
    {
        Rng r(seed);
        unsigned char p[256];
        for (int i = 0; i < 256; ++i) p[i] = (unsigned char)i;
        for (int i = 255; i > 0; --i)
        {
            int j = (int)(r.next() * (float)(i + 1));
            unsigned char t = p[i]; p[i] = p[j]; p[j] = t;
        }
        for (int i = 0; i < 512; ++i) perm[i] = p[i & 255];
        for (int i = 0; i < 256; ++i)
        {
            float a = r.next() * kTau;
            grad[i * 2] = std::cos(a);
            grad[i * 2 + 1] = std::sin(a);
        }
    }
    float noise(float x, float y) const
    {
        int xi = (int)std::floor(x), yi = (int)std::floor(y);
        float xf = x - xi, yf = y - yi;
        int X = xi & 255, Y = yi & 255;
        int h00 = perm[X + perm[Y]], h10 = perm[X + 1 + perm[Y]];
        int h01 = perm[X + perm[Y + 1]], h11 = perm[X + 1 + perm[Y + 1]];
        float d00 = grad[h00 * 2] * xf + grad[h00 * 2 + 1] * yf;
        float d10 = grad[h10 * 2] * (xf - 1.0f) + grad[h10 * 2 + 1] * yf;
        float d01 = grad[h01 * 2] * xf + grad[h01 * 2 + 1] * (yf - 1.0f);
        float d11 = grad[h11 * 2] * (xf - 1.0f) + grad[h11 * 2 + 1] * (yf - 1.0f);
        float u = xf * xf * xf * (xf * (xf * 6.0f - 15.0f) + 10.0f);
        float v = yf * yf * yf * (yf * (yf * 6.0f - 15.0f) + 10.0f);
        float a = d00 + (d10 - d00) * u;
        float b = d01 + (d11 - d01) * u;
        return (a + (b - a) * v) * 1.41421356f;
    }
};

// ---------------------------------------------------------------------------- reference coords
// All placement below is in reference coordinates (x east, z south, height up).  The local frame
// is (twWorldX(x) = -x, z, height).  islandHeight() takes a local x and applies twWorldX itself,
// so refH maps reference x -> local x first.
static inline float refH(float rx, float rz) { return islandHeight(twWorldX(rx), rz); }
static inline float refMask(int m, float rx, float rz) { return twTerrain::mask(m, rx, rz); }

static float refSlope(float rx, float rz, float e = 1.5f)
{
    float hx = refH(rx + e, rz) - refH(rx - e, rz);
    float hz = refH(rx, rz + e) - refH(rx, rz - e);
    return std::sqrt(hx * hx + hz * hz) / (2.0f * e);
}

// Unit downhill direction in reference (x,z).
static void refDownhill(float rx, float rz, float& dx, float& dz, float e = 1.0f)
{
    float gx = refH(rx + e, rz) - refH(rx - e, rz);
    float gz = refH(rx, rz + e) - refH(rx, rz - e);
    float l = std::sqrt(gx * gx + gz * gz);
    if (l < 1e-5f) { dx = 0.0f; dz = 1.0f; return; }
    dx = -gx / l; dz = -gz / l;
}

// Footpaths of IslandShape.js PATHS + the boardwalk spline (Village.js / twBoardwalk::CTRL),
// reference coordinates.  pathDist() is the distance to the nearest segment.
static const float kPaths[][2] = {
    { 21.0f, -56.0f }, { 20.0f, -68.0f }, { 18.5f, -80.0f }, { 16.5f, -92.0f }, { 15.5f, -100.0f },
    { 20.0f, -102.5f }, { 28.0f, -104.5f }, { 35.5f, -108.5f },
    { 42.0f, -116.5f }, { 45.5f, -126.0f }, { 48.0f, -138.0f }, { 49.0f, -150.0f }, { 49.5f, -162.0f },
    { 47.0f, -175.0f }, { 41.0f, -188.0f }, { 36.0f, -199.0f }, { 31.0f, -212.0f }, { 33.0f, -224.0f },
    { 26.0f, -236.0f }, { 20.0f, -247.0f }, { 24.0f, -258.0f }, { 16.0f, -270.0f }, { 11.0f, -283.0f },
    { 15.0f, -296.0f }, { 8.0f, -309.0f }, { 4.0f, -322.0f },
    { 88.0f, -62.0f }, { 80.0f, -72.0f }, { 70.0f, -80.0f }, { 60.0f, -86.0f }, { 54.5f, -90.0f },
    { 18.0f, -62.0f }, { 5.0f, -68.0f }, { -12.0f, -73.0f }, { -30.0f, -77.0f }, { -50.0f, -80.0f },
    { -72.0f, -84.0f },
    { 55.0f, -66.2f }, { 54.6f, -72.0f }, { 52.4f, -82.0f }, { 48.4f, -92.0f }, { 44.8f, -100.5f },
    { 42.6f, -107.2f },
};
static const int kPathBreaks[] = { 7, 25, 30, 35, 41 };   // inclusive end indices of each polyline

static float pathDist(float rx, float rz)
{
    float best = 1e9f;
    int start = 0;
    for (int b = 0; b < 5; ++b)
    {
        int end = kPathBreaks[b];
        for (int k = start; k < end; ++k)
        {
            float ax = kPaths[k][0], az = kPaths[k][1];
            float bx = kPaths[k + 1][0], bz = kPaths[k + 1][1];
            float abx = bx - ax, abz = bz - az;
            float t = rdClamp(((rx - ax) * abx + (rz - az) * abz) / (abx * abx + abz * abz + 1e-9f), 0.0f, 1.0f);
            float dx = rx - (ax + abx * t), dz = rz - (az + abz * t);
            float d = std::sqrt(dx * dx + dz * dz);
            if (d < best) best = d;
        }
        start = end;
    }
    return best;
}

// Reference sea stacks (IslandShape.js SEA_STACKS): [x, z, radius, height].
static const float kStacks[][4] = {
    { -272.0f, 216.0f, 9.0f, 17.0f }, { -300.0f, 196.0f, 6.0f, 11.0f }, { -244.0f, 240.0f, 5.5f, 8.0f },
    { -316.0f, 152.0f, 7.0f, 13.0f }, { -286.0f, 238.0f, 4.0f, 6.0f },
    { 298.0f, 252.0f, 10.0f, 19.0f }, { 262.0f, 246.0f, 6.0f, 10.0f }, { 328.0f, 228.0f, 7.0f, 12.0f },
    { 322.0f, 186.0f, 5.0f, 9.0f }, { 280.0f, 272.0f, 4.5f, 7.0f },
};

// ---------------------------------------------------------------------------- tiny quaternion
struct Quat { float x, y, z, w; };
static Quat qAxis(const osg::Vec3& ax, float ang)
{
    float s = std::sin(ang * 0.5f);
    return Quat{ ax.x() * s, ax.y() * s, ax.z() * s, std::cos(ang * 0.5f) };
}
static Quat qMul(const Quat& a, const Quat& b)
{
    return Quat{
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z
    };
}
static osg::Vec3 qRot(const Quat& q, const osg::Vec3& v)
{
    osg::Vec3 u(q.x, q.y, q.z);
    osg::Vec3 t = (u ^ v) * 2.0f;
    return v + t * q.w + (u ^ t);
}
static Quat qFromTwoVecs(const osg::Vec3& a, const osg::Vec3& b)
{
    float c = a * b;
    if (c > 0.9999f) return Quat{ 0, 0, 0, 1 };
    if (c < -0.9999f)
    {
        osg::Vec3 ax = a ^ osg::Vec3(1, 0, 0);
        if (ax.length2() < 1e-6f) ax = a ^ osg::Vec3(0, 1, 0);
        ax.normalize();
        return qAxis(ax, kPi);
    }
    osg::Vec3 ax = a ^ b;
    Quat q{ ax.x(), ax.y(), ax.z(), 1.0f + c };
    float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    q.x /= l; q.y /= l; q.z /= l; q.w /= l;
    return q;
}

// ---------------------------------------------------------------------------- icosphere + rock shapes
struct Ico { std::vector<osg::Vec3> v; std::vector<int> f; };
static Ico g_ico[3];
static bool g_icoBuilt = false;

static void buildIco(int subdiv, Ico& out)
{
    // reference terrain/RockGeometry.js icosphere(): indexed, shared vertices
    const float t = (1.0f + std::sqrt(5.0f)) * 0.5f;
    float verts[12 * 3] = {
        -1, t, 0, 1, t, 0, -1, -t, 0, 1, -t, 0,
        0, -1, t, 0, 1, t, 0, -1, -t, 0, 1, -t,
        t, 0, -1, t, 0, 1, -t, 0, -1, -t, 0, 1
    };
    int faces[20 * 3] = {
        0, 11, 5, 0, 5, 1, 0, 1, 7, 0, 7, 10, 0, 10, 11,
        1, 5, 9, 5, 11, 4, 11, 10, 2, 10, 7, 6, 7, 1, 8,
        3, 9, 4, 3, 4, 2, 3, 2, 6, 3, 6, 8, 3, 8, 9,
        4, 9, 5, 2, 4, 11, 6, 2, 10, 8, 6, 7, 9, 8, 1
    };
    std::vector<osg::Vec3> v;
    for (int i = 0; i < 12; ++i)
    {
        osg::Vec3 p(verts[i * 3], verts[i * 3 + 1], verts[i * 3 + 2]);
        p.normalize();
        v.push_back(p);
    }
    std::vector<int> f(faces, faces + 60);
    for (int s = 0; s < subdiv; ++s)
    {
        std::unordered_map<long long, int> cache;
        auto mid = [&](int a, int b) -> int
        {
            long long key = a < b ? (long long)a * 100000 + b : (long long)b * 100000 + a;
            std::unordered_map<long long, int>::iterator it = cache.find(key);
            if (it != cache.end()) return it->second;
            osg::Vec3 p = (v[a] + v[b]) * 0.5f;
            p.normalize();
            int idx = (int)v.size();
            v.push_back(p);
            cache[key] = idx;
            return idx;
        };
        std::vector<int> nf;
        nf.reserve(f.size() * 4);
        for (size_t k = 0; k < f.size(); k += 3)
        {
            int a = f[k], b = f[k + 1], c = f[k + 2];
            int ab = mid(a, b), bc = mid(b, c), ca = mid(c, a);
            nf.push_back(a); nf.push_back(ab); nf.push_back(ca);
            nf.push_back(b); nf.push_back(bc); nf.push_back(ab);
            nf.push_back(c); nf.push_back(ca); nf.push_back(bc);
            nf.push_back(ab); nf.push_back(bc); nf.push_back(ca);
        }
        f.swap(nf);
    }
    out.v.swap(v);
    out.f.swap(f);
}

static void ensureIco()
{
    if (g_icoBuilt) return;
    g_icoBuilt = true;
    buildIco(0, g_ico[0]);   // 20 tris
    buildIco(1, g_ico[1]);   // 80 tris
    buildIco(2, g_ico[2]);   // 320 tris
}

// reference terrain/RockGeometry.js: hash3 / noise3 / fbm3 (value noise on the integer lattice)
static inline float rdHash2(long long i, long long j, int s)
{
    unsigned int h = (unsigned int)(i * 374761393LL + j * 668265263LL + (long long)s * 1274126177LL);
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float)((double)h / 4294967296.0);
}
static inline float rdHash3(int i, int j, int k, int s)
{
    return rdHash2((long long)i * 73 + (long long)k * 19349663LL,
                   (long long)j * 31 + (long long)k * 83492791LL, s);
}
static float rdNoise3(float x, float y, float z, int s)
{
    int xi = (int)std::floor(x), yi = (int)std::floor(y), zi = (int)std::floor(z);
    float xf = x - xi, yf = y - yi, zf = z - zi;
    float u = xf * xf * (3.0f - 2.0f * xf);
    float v = yf * yf * (3.0f - 2.0f * yf);
    float w = zf * zf * (3.0f - 2.0f * zf);
    float c000 = rdHash3(xi, yi, zi, s), c100 = rdHash3(xi + 1, yi, zi, s);
    float c010 = rdHash3(xi, yi + 1, zi, s), c110 = rdHash3(xi + 1, yi + 1, zi, s);
    float c001 = rdHash3(xi, yi, zi + 1, s), c101 = rdHash3(xi + 1, yi, zi + 1, s);
    float c011 = rdHash3(xi, yi + 1, zi + 1, s), c111 = rdHash3(xi + 1, yi + 1, zi + 1, s);
    float x00 = c000 + (c100 - c000) * u, x10 = c010 + (c110 - c010) * u;
    float x01 = c001 + (c101 - c001) * u, x11 = c011 + (c111 - c011) * u;
    float y0 = x00 + (x10 - x00) * v, y1 = x01 + (x11 - x01) * v;
    return (y0 + (y1 - y0) * w) * 2.0f - 1.0f;
}
static float rdFbm3(float x, float y, float z, int oct, int s)
{
    float a = 1.0f, f = 1.0f, sum = 0.0f, n = 0.0f;
    for (int o = 0; o < oct; ++o)
    {
        sum += rdNoise3(x * f, y * f, z * f, s + o * 7) * a;
        n += a;
        a *= 0.5f;
        f *= 2.03f;
    }
    return sum / n;
}

struct RockStyle { float sx, sy, sz; int planes; float cut0, cut1, soft, rough; };
static const RockStyle kRockStyles[4] = {
    { 1.00f, 0.80f, 0.90f, 10, 0.62f, 0.88f, 0.08f, 0.060f },   // boulder
    { 1.10f, 0.90f, 0.95f, 13, 0.58f, 0.80f, 0.04f, 0.045f },   // block
    { 1.35f, 0.55f, 1.00f, 11, 0.60f, 0.86f, 0.05f, 0.045f },   // slab
    { 0.75f, 1.45f, 0.80f, 12, 0.58f, 0.84f, 0.05f, 0.050f },   // spire
};

struct RockBase
{
    bool built;
    std::vector<osg::Vec3> p, n;   // LOCAL base frame: (-x_ref, z_ref, y_ref)
    std::vector<float> ao;
    std::vector<int> idx;
    RockBase() : built(false) {}
};
static RockBase g_rockBase[4][2];   // [style][0 = 80 tris, 1 = 320 tris]

static void buildRockBase(int styleIdx, int lod)
{
    RockBase& rb = g_rockBase[styleIdx][lod];
    if (rb.built) return;
    rb.built = true;
    ensureIco();
    const RockStyle& st = kRockStyles[styleIdx];
    const int seed = 17 + styleIdx * 101;
    const int subdiv = lod == 0 ? 1 : 2;
    const Ico& ico = g_ico[subdiv];

    // fracture planes: random normals biased to the sides, plus a flat-ish base
    float planes[16][4];
    int nP = 0;
    for (int i = 0; i < st.planes; ++i)
    {
        float a = rdHash2(seed, i, 1) * kTau;
        float y = (rdHash2(seed, i, 2) * 2.0f - 1.0f) * 0.85f;
        float r = std::sqrt(1.0f - y * y);
        float d = st.cut0 + (st.cut1 - st.cut0) * rdHash2(seed, i, 3);
        planes[nP][0] = std::cos(a) * r; planes[nP][1] = y; planes[nP][2] = std::sin(a) * r;
        planes[nP][3] = d; ++nP;
    }
    planes[nP][0] = 0.0f; planes[nP][1] = -1.0f; planes[nP][2] = 0.0f;
    planes[nP][3] = 0.62f + 0.15f * rdHash2(seed, 99, 4); ++nP;

    const int n = (int)ico.v.size();
    std::vector<osg::Vec3> refPos(n);
    std::vector<float> rad(n);
    for (int i = 0; i < n; ++i)
    {
        float x = ico.v[i].x(), y = ico.v[i].y(), z = ico.v[i].z();
        float rp = 1.6f;
        for (int k = 0; k < nP; ++k)
        {
            float c = x * planes[k][0] + y * planes[k][1] + z * planes[k][2];
            if (c > 1e-3f) rp = std::min(rp, planes[k][3] / c);
        }
        float kk = st.soft;
        float hh = std::max(kk - std::fabs(1.0f - rp), 0.0f) / kk;
        float r = std::min(1.0f, rp) - hh * hh * kk * 0.25f;
        r += rdFbm3(x * 2.1f + seed, y * 2.1f, z * 2.1f, 4, seed) * st.rough;
        r -= std::fabs(rdNoise3(x * 5.3f, y * 5.3f + seed, z * 5.3f, seed + 3)) * st.rough * 0.35f;
        refPos[i] = osg::Vec3(x * r * st.sx, y * r * st.sy, z * r * st.sz);
        rad[i] = refPos[i].length();
    }

    // cavity AO: vertices below the average of their neighbours are occluded
    std::vector<float> sum(n, 0.0f);
    std::vector<int> cnt(n, 0);
    for (size_t t = 0; t < ico.f.size(); t += 3)
    {
        for (int e = 0; e < 3; ++e)
        {
            int a = ico.f[t + e], b = ico.f[t + (e + 1) % 3];
            sum[a] += rad[b]; cnt[a]++;
            sum[b] += rad[a]; cnt[b]++;
        }
    }
    rb.ao.resize(n);
    for (int i = 0; i < n; ++i)
    {
        float d = sum[i] / std::max(1, cnt[i]) - rad[i];
        rb.ao[i] = rdClamp(1.0f - d * 9.0f, 0.35f, 1.0f);
    }

    // vertex normals (area-weighted), then map the ref frame to the local base frame
    std::vector<osg::Vec3> nrm(n, osg::Vec3(0, 0, 0));
    for (size_t t = 0; t < ico.f.size(); t += 3)
    {
        int a = ico.f[t], b = ico.f[t + 1], c = ico.f[t + 2];
        osg::Vec3 fn = (refPos[b] - refPos[a]) ^ (refPos[c] - refPos[a]);
        nrm[a] += fn; nrm[b] += fn; nrm[c] += fn;
    }
    rb.p.resize(n); rb.n.resize(n); rb.idx = ico.f;
    for (int i = 0; i < n; ++i)
    {
        nrm[i].normalize();
        // P = (-x, z, y)
        rb.p[i] = osg::Vec3(-refPos[i].x(), refPos[i].z(), refPos[i].y());
        rb.n[i] = osg::Vec3(-nrm[i].x(), nrm[i].z(), nrm[i].y());
    }
}

// ---------------------------------------------------------------------------- rock placement
struct RockInst
{
    float rx, rz, size;
    osg::Vec3 pos;         // local position
    Quat q;
    float sx, sy, sz;      // reference-axis scales (sx along ref x, sy = up, sz along ref z)
    int style;
    float radius;
    const char* cat;
};
static std::vector<RockInst> g_rocks;

// rock-to-rock spacing hash (cell 2.5 m)
struct RockOcc { float x, z, r; };
static std::unordered_map<long long, std::vector<RockOcc> > g_rockOcc;
static inline long long rdKey(int i, int j) { return (long long)i * 73856093LL ^ (long long)j * 19349663LL; }
static bool rockFree(float x, float z, float r)
{
    const float cell = 2.5f;
    int i0 = (int)std::floor((x - r - 6.0f) / cell), i1 = (int)std::floor((x + r + 6.0f) / cell);
    int j0 = (int)std::floor((z - r - 6.0f) / cell), j1 = (int)std::floor((z + r + 6.0f) / cell);
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i)
        {
            std::unordered_map<long long, std::vector<RockOcc> >::const_iterator it = g_rockOcc.find(rdKey(i, j));
            if (it == g_rockOcc.end()) continue;
            for (size_t k = 0; k < it->second.size(); ++k)
                if (std::hypot(it->second[k].x - x, it->second[k].z - z) < (it->second[k].r + r) * 0.9f) return false;
        }
    return true;
}
static void rockOccupy(float x, float z, float r)
{
    const float cell = 2.5f;
    RockOcc o; o.x = x; o.z = z; o.r = r;
    g_rockOcc[rdKey((int)std::floor(x / cell), (int)std::floor(z / cell))].push_back(o);
}

// keep-out zones, reference Rocks.js blocked(): village footprints (here: collider boxes),
// the boardwalk/pier, spawn, reef, footpaths and the clear sandy beach of the bay.
static bool rockBlocked(float x, float z, float r, float h)
{
    if (pathDist(x, z) < r + 3.0f) return true;
    if (std::fabs(x - 55.0f) < r + 9.0f && z > -72.0f && z < 52.0f) return true;
    if (std::hypot(x - 18.0f, z + 60.0f) < r + 10.0f) return true;
    if (std::hypot(x + 78.0f, z - 58.0f) < 58.0f + r + 12.0f) return true;
    if (x > -125.0f && x < 155.0f && z > -125.0f && z < 40.0f && h > -1.2f) return true;
    // village / prop footprints: the collider boxes are already in the local frame.
    float lx = twWorldX(x), lz = z;
    for (size_t i = 0; i < twColliders::g_boxes.size(); ++i)
    {
        const twColliders::Box& b = twColliders::g_boxes[i];
        float dx = lx - b.cx, dy = lz - b.cy;
        float qx2 = std::fabs(dx * b.ax + dy * b.ay) - b.hx;
        float qy2 = std::fabs(dx * b.bx + dy * b.by) - b.hy;
        float d = std::hypot(std::max(qx2, 0.0f), std::max(qy2, 0.0f)) + std::min(std::max(qx2, qy2), 0.0f);
        if (d < r + 2.0f) return true;
    }
    return false;
}

// rock-mask proxy.  The reference's T.rock is read in Rocks.js to pick the boulder fields; the
// port's baked rock plane is broken (0/1 instead of 0..255, see tw_gen_terrain.h masks()), so
// this rebuilds the same shape from what is intact: the sand mask (rock and sand are
// complementary: sand = 1 - smoothstep(0.4, 0.8, rock)), the slope, and the proximity of sea
// level within ~18 m (the rocky-coast band of the reference's coastMask).  If the rock plane is
// ever fixed, max() with the real mask takes over.
static float coastProx(float rx, float rz, float h)
{
    if (h > 16.0f) return 0.0f;
    float m = h;
    for (int k = 0; k < 8; ++k)
    {
        float a = (float)k * 0.78539816f;
        float ca = std::cos(a), sa = std::sin(a);
        m = std::min(m, refH(rx + ca * 6.0f, rz + sa * 6.0f));
        m = std::min(m, refH(rx + ca * 12.0f, rz + sa * 12.0f));
        m = std::min(m, refH(rx + ca * 18.0f, rz + sa * 18.0f));
    }
    return 1.0f - rdSstep(0.8f, 3.0f, m);
}
static float rockProxy(float rx, float rz, float h, float slope, float sand)
{
    float r = refMask(twTerrain::MASK_ROCK, rx, rz);
    float cp = 0.0f;
    if (sand < 0.85f && h < 16.0f) cp = coastProx(rx, rz, h);
    float p = (1.0f - rdSstep(0.15f, 0.70f, sand)) * cp;
    if (h > 5.5f) p *= 1.0f - rdSstep(5.5f, 10.0f, h);
    p = std::max(p, rdSstep(0.72f, 1.10f, slope));
    return rdClamp(std::max(r, p), 0.0f, 1.0f);
}

static float rockPick(const float* w, int n, Rng& rng)
{
    float s = 0.0f;
    for (int i = 0; i < n; ++i) s += w[i];
    float r = rng.next() * s;
    for (int i = 0; i < n; ++i) { r -= w[i]; if (r <= 0.0f) return (float)i; }
    return (float)(n - 1);
}

static bool addRock(float x, float z, float size, int style, float sink, float tilt, float align,
                    float tumble, Rng& rng, const char* cat)
{
    float h = refH(x, z);
    if (rockBlocked(x, z, size, h)) return false;
    if (!rockFree(x, z, size)) return false;
    const RockStyle& st = kRockStyles[style];
    float sx = size * (0.8f + 0.4f * rng.next());
    float sy = size * (0.75f + 0.5f * rng.next());
    float sz = size * (0.8f + 0.4f * rng.next());
    float g = h;
    for (int a = 0; a < 6; ++a)
    {
        float ang = (float)a * 1.0471976f;
        g = std::min(g, refH(x + std::cos(ang) * size * 0.7f, z + std::sin(ang) * size * 0.7f));
    }
    float y = g - sy * st.sy * sink;

    osg::Vec3 n = terrainNormal(twWorldX(x), z);
    float yaw = rng.next() * kTau;
    Quat qy = qAxis(osg::Vec3(0, 0, 1), yaw);
    float tt = (rng.next() < tumble) ? 2.2f : tilt;
    float tx = (rng.next() - 0.5f) * tt, tz = (rng.next() - 0.5f) * tt;
    // reference Euler X/Z tilt in the ref frame -> local: ref X = -local X, ref Z = +local Y
    Quat qr = qMul(qAxis(osg::Vec3(-1, 0, 0), tx), qAxis(osg::Vec3(0, 1, 0), tz));
    osg::Vec3 up = osg::Vec3(0, 0, 1) * (1.0f - align) + n * align;
    up.normalize();
    Quat qa = qFromTwoVecs(osg::Vec3(0, 0, 1), up);
    Quat q = qMul(qa, qMul(qr, qy));

    RockInst r;
    r.rx = x; r.rz = z; r.size = size;
    r.pos = osg::Vec3(twWorldX(x), z, y);
    r.q = q; r.sx = sx; r.sy = sy; r.sz = sz; r.style = style;
    r.radius = std::max(sx, std::max(sy, sz)) * 1.5f;
    r.cat = cat;
    g_rocks.push_back(r);
    rockOccupy(x, z, size);
    return true;
}

static void placeRocks()
{
    Rng rng(4242u);
    RdNoise2D cluster(913u);
    g_rocks.clear();
    g_rockOcc.clear();

    // 1) rubble and boulders around the sea stacks (reference: 6 + r*1.2 candidates, capped;
    // trimmed to 3 + r*0.4 x2 so the port stays inside its triangle budget)
    for (int s = 0; s < 10; ++s)
    {
        const float sx = kStacks[s][0], sz = kStacks[s][1], sr = kStacks[s][2];
        int count = (int)std::lround(3.0f + sr * 0.4f);
        for (int k = 0; k < count * 2 && k < 24; ++k)
        {
            float a = rng.next() * kTau;
            float d = sr * (0.9f + rng.next() * 1.4f);
            float size = 0.8f + rng.next() * rng.next() * 3.5f;
            static const float w[4] = { 3.0f, 3.0f, 1.0f, 1.0f };
            int style = (int)rockPick(w, 4, rng);
            addRock(sx + std::cos(a) * d, sz + std::sin(a) * d, size, style, 0.25f, 0.6f, 0.4f, 0.4f,
                    rng, "stack");
        }
    }

    // 2) grid scan: rocky-shore boulders, talus, hillside outcrops (reference Rocks.js:236-283)
    const float step = 2.2f;
    for (float z = -880.0f; z < 330.0f; z += step)
    {
        for (float x = -640.0f; x < 640.0f; x += step)
        {
            float jx = x + (rng.next() - 0.5f) * step;
            float jz = z + (rng.next() - 0.5f) * step;
            float h = refH(jx, jz);
            if (h < -7.0f || h > 250.0f) continue;
            float u = rng.next();
            if (h < 3.5f)
            {
                float sand = refMask(twTerrain::MASK_SAND, jx, jz);
                float r = rockProxy(jx, jz, h, 0.0f, sand);
                if (r < 0.45f) continue;
                float cl = rdSstep(-0.05f, 0.45f, cluster.noise(jx / 23.0f, jz / 23.0f));
                float bay = (std::fabs(jx - 10.0f) < 210.0f && jz > -130.0f && jz < 80.0f) ? 0.35f : 1.0f;
                float p = 0.016f * cl * bay * rdSstep(0.45f, 0.80f, r) * (h > -2.5f ? 1.0f : 0.35f);
                if (u > p) continue;
                float size = 0.6f + rng.next() * rng.next() * 3.4f;
                static const float w[4] = { 4, 3, 2, 1 };
                addRock(jx, jz, size, (int)rockPick(w, 4, rng), 0.22f, 0.7f, 0.3f, 0.45f, rng, "shore");
                continue;
            }
            float slope = refSlope(jx, jz);
            float sand = refMask(twTerrain::MASK_SAND, jx, jz);
            float r = rockProxy(jx, jz, h, slope, sand);
            if (r > 0.35f && slope < 0.75f)
            {
                float p = 0.012f * rdSstep(0.35f, 0.70f, r) * (1.0f - rdSstep(0.50f, 0.75f, slope));
                if (u > p) continue;
                bool big = rng.next() < 0.25f;
                float size = big ? 1.6f + rng.next() * 3.2f : 0.4f + rng.next() * rng.next() * 1.6f;
                static const float wb[4] = { 1, 3, 2, 1 };
                static const float ws[4] = { 4, 2, 1, 0.5f };
                addRock(jx, jz, size, (int)rockPick(big ? wb : ws, 4, rng), big ? 0.45f : 0.30f,
                        0.5f, big ? 0.8f : 0.4f, 0.0f, rng, "talus");
            }
            else if (r < 0.35f && slope > 0.25f && slope < 0.9f && h > 6.0f)
            {
                if (u > 0.0008f) continue;
                float size = 1.5f + rng.next() * 3.5f;
                static const float wo[4] = { 1, 2, 3, 0.5f };
                addRock(jx, jz, size, (int)rockPick(wo, 4, rng), 0.55f, 0.3f, 0.9f, 0.0f, rng, "outcrop");
            }
        }
    }

    // 3) where the beach meets the headlands: boulder groups at both ends of the bay
    for (int side = -1; side <= 1; side += 2)
    {
        float seeds[3][2];
        int nSeeds = 0;
        for (int k = 0; k < 400 && nSeeds < 3; ++k)
        {
            float x = side < 0 ? -195.0f + rng.next() * 60.0f : 145.0f + rng.next() * 60.0f;
            float z = -70.0f + rng.next() * 90.0f;
            float h = refH(x, z);
            if (h < -1.5f || h > 2.5f) continue;
            float rp = rockProxy(x, z, h, refSlope(x, z), refMask(twTerrain::MASK_SAND, x, z));
            if (rp < 0.25f) continue;
            bool nearSeed = false;
            for (int q = 0; q < nSeeds; ++q)
                if (std::hypot(seeds[q][0] - x, seeds[q][1] - z) < 14.0f) nearSeed = true;
            if (nearSeed) continue;
            seeds[nSeeds][0] = x; seeds[nSeeds][1] = z; ++nSeeds;
        }
        for (int q = 0; q < nSeeds; ++q)
        {
            float cx = seeds[q][0], cz = seeds[q][1];
            float asz = 1.8f + rng.next() * 1.4f;
            static const float wa[4] = { 3, 2, 1, 0 };
            int ast = (int)rockPick(wa, 4, rng);
            addRock(cx, cz, asz, ast, 0.30f, 0.4f, 0.4f, 0.3f, rng, "bay");
            int nn = 3 + (int)(rng.next() * 5.0f);
            for (int k = 0; k < nn * 3; ++k)
            {
                float a = rng.next() * kTau;
                float d = 2.5f + rng.next() * 5.0f;
                float x = cx + std::cos(a) * d, z = cz + std::sin(a) * d;
                float h = refH(x, z);
                float sz = 0.4f + rng.next() * rng.next() * 1.4f;
                static const float wb[4] = { 4, 2, 1, 0 };
                int stl = (int)rockPick(wb, 4, rng);
                if (h < -2.0f || h > 3.0f) continue;
                addRock(x, z, sz, stl, 0.2f, 0.6f, 0.4f, 0.5f, rng, "bay");
            }
        }
    }

    // 4) seabed: low algae-covered rocks in the rubble patches (2 - 10 m deep)
    for (float z = -120.0f; z < 360.0f; z += 3.0f)
    {
        for (float x = -420.0f; x < 420.0f; x += 3.0f)
        {
            float jx = x + (rng.next() - 0.5f) * 3.0f;
            float jz = z + (rng.next() - 0.5f) * 3.0f;
            float rb = refMask(twTerrain::MASK_RUBBLE, jx, jz);
            float u = rng.next();
            if (rb < 0.667f || u > 0.10f) continue;
            float h = refH(jx, jz);
            if (h > -2.0f || h < -10.0f) continue;
            float size = 0.45f + rng.next() * rng.next() * 1.1f;
            // reference weights [3,3,1,0]; the reference writes the rock mask only for nearK
            // stacks, so keep the same shape family (boulder / block mostly)
            static const float ws[4] = { 3, 3, 1, 0 };
            addRock(jx, jz, size, (int)rockPick(ws, 4, rng), 0.4f, 0.5f, 0.6f, 0.5f, rng, "seabed");
        }
    }
}

// ---------------------------------------------------------------------------- rock emit
struct RdMesh
{
    osg::ref_ptr<osg::Vec3Array> P, N;
    osg::ref_ptr<osg::Vec4Array> C, UV0, UV1;
    osg::ref_ptr<osg::DrawElementsUInt> I;
    RdMesh()
    {
        P = new osg::Vec3Array; N = new osg::Vec3Array;
        C = new osg::Vec4Array; UV0 = new osg::Vec4Array; UV1 = new osg::Vec4Array;
        I = new osg::DrawElementsUInt(GL_TRIANGLES);
    }
    int add(const osg::Vec3& p, const osg::Vec3& n, const osg::Vec4& c, const osg::Vec4& u0, const osg::Vec4& u1)
    {
        P->push_back(p); N->push_back(n); C->push_back(c); UV0->push_back(u0); UV1->push_back(u1);
        return (int)P->size() - 1;
    }
    void tri(int a, int b, int c) { I->push_back((unsigned)a); I->push_back((unsigned)b); I->push_back((unsigned)c); }
    int tris() const { return (int)I->size() / 3; }
    osg::Geometry* build() const
    {
        if (P->empty() || I->empty()) return NULL;
        osg::ref_ptr<osg::Geometry> g = new osg::Geometry;
        g->setUseDisplayList(false);
        g->setUseVertexBufferObjects(true);
        g->setVertexArray(P.get());
        g->setNormalArray(N.get(), osg::Array::BIND_PER_VERTEX);
        g->setColorArray(C.get(), osg::Array::BIND_PER_VERTEX);
        g->setTexCoordArray(0, UV0.get());
        g->setTexCoordArray(1, UV1.get());
        g->addPrimitiveSet(I.get());
        return g.release();
    }
};

static RdMesh g_rockMesh, g_debrisCast, g_debrisSmall, g_pebbleMesh, g_propMesh;

static void emitRocks()
{
    ensureIco();
    for (int s = 0; s < 4; ++s) { buildRockBase(s, 0); buildRockBase(s, 1); }
    for (size_t k = 0; k < g_rocks.size(); ++k)
    {
        const RockInst& r = g_rocks[k];
        int lod = r.size >= 1.3f ? 1 : 0;
        const RockBase& rb = g_rockBase[r.style][lod];
        int base = (int)g_rockMesh.P->size();
        float seed = 0.1f + 0.8f * rdFrac((float)k * 0.6180339f + 0.31f);
        float tone = 0.86f + 0.26f * rdFrac((float)k * 0.381966f + 0.13f);
        for (size_t i = 0; i < rb.p.size(); ++i)
        {
            osg::Vec3 p = rb.p[i];
            // ref-axis scale: local (x*sx, y*sz, z*sy)
            osg::Vec3 ls(p.x() * r.sx, p.y() * r.sz, p.z() * r.sy);
            osg::Vec3 w = r.pos + qRot(r.q, ls);
            osg::Vec3 nl(p.x() / r.sx, p.y() / r.sz, p.z() / r.sy);
            nl.normalize();
            osg::Vec3 n = qRot(r.q, nl);
            float ground = islandHeight(w.x(), w.y());
            float above = w.z() - ground;
            float contact = (1.0f - rdSstep(0.0f, 0.24f, above)) * rdSstep(-0.2f, 0.3f, ground);
            float sand = refMask(twTerrain::MASK_SAND, -w.x(), w.y());
            float ao = rb.ao[i] * (1.0f - contact * 0.2f);
            g_rockMesh.add(w, n, osg::Vec4(tone, tone, tone, 1.0f),
                           osg::Vec4(seed, contact, sand, ao), osg::Vec4(r.size, (float)r.style, 0, 0));
        }
        for (size_t t = 0; t < rb.idx.size(); t += 3)
            g_rockMesh.tri(base + rb.idx[t], base + rb.idx[t + 1], base + rb.idx[t + 2]);
    }
}

// ============================================================================ debris
static inline float contactAo(const osg::Vec3& p, const osg::Vec3& n)
{
    float g = islandHeight(p.x(), p.y());
    float above = p.z() - g;
    if (above > 0.14f) return 1.0f;
    float t = rdClamp(above / 0.14f, 0.0f, 1.0f);
    float k = 1.0f - t * t * (3.0f - 2.0f * t);
    float up = std::max(0.0f, n.z());
    return 1.0f - 0.38f * k * (1.0f - 0.8f * up);
}

// generic tapered tube along world-space points. uv: x = arc length (m), y = cos(angle) (periodic
// around, so the grain has no seam).  Winding matches the local frame (t = +x -> n1 = +y, n2 = +z).
static void emitTube(RdMesh& m, const std::vector<osg::Vec3>& pts, const std::vector<float>& rad,
                     int radial, int kind, float param, float seed, const osg::Vec4& tint,
                     float uStart, bool capA, bool capB)
{
    const int n = (int)pts.size();
    if (n < 2 || (int)rad.size() != n) return;
    std::vector<int> base(n);
    float arc = uStart;
    float rmean = 0.0f;
    for (int i = 0; i < n; ++i) rmean += rad[i];
    rmean /= n;
    for (int i = 0; i < n; ++i)
    {
        osg::Vec3 t;
        if (i == 0) t = pts[1] - pts[0];
        else if (i == n - 1) t = pts[n - 1] - pts[n - 2];
        else t = pts[i + 1] - pts[i - 1];
        if (t.length2() < 1e-10f) t = osg::Vec3(1, 0, 0);
        t.normalize();
        osg::Vec3 up(0, 0, 1);
        osg::Vec3 n1 = up ^ t;
        if (n1.length2() < 1e-6f) n1 = osg::Vec3(1, 0, 0);
        n1.normalize();
        osg::Vec3 n2 = t ^ n1;
        if (i > 0) arc += (pts[i] - pts[i - 1]).length();
        base[i] = (int)m.P->size();
        float r = rad[i];
        for (int j = 0; j < radial; ++j)
        {
            float a = (float)j / (float)radial * kTau;
            osg::Vec3 rd = n1 * std::cos(a) + n2 * std::sin(a);
            osg::Vec3 P = pts[i] + rd * r;
            float ao = contactAo(P, rd);
            m.add(P, rd, osg::Vec4(tint.x(), tint.y(), tint.z(), tint.w() * ao),
                  osg::Vec4(arc, std::cos(a), (float)kind, param),
                  osg::Vec4(seed, rmean * 2.0f, 0.0f, 0.0f));
        }
    }
    for (int i = 0; i < n - 1; ++i)
    {
        for (int j = 0; j < radial; ++j)
        {
            int j1 = (j + 1) % radial;
            int a = base[i] + j, b = base[i] + j1, c = base[i + 1] + j, d = base[i + 1] + j1;
            m.tri(a, b, c);
            m.tri(b, d, c);
        }
    }
    auto cap = [&](int ring, const osg::Vec3& cPos, const osg::Vec3& t, bool start)
    {
        osg::Vec3 P = cPos;
        float ao = contactAo(P, t);
        int ci = m.add(P, start ? (t * -1.0f) : t, osg::Vec4(tint.x(), tint.y(), tint.z(), tint.w() * ao),
                       osg::Vec4(uStart, 0.0f, (float)kind, param), osg::Vec4(seed, rmean * 2.0f, 0.0f, 0.0f));
        for (int j = 0; j < radial; ++j)
        {
            int j1 = (j + 1) % radial;
            if (start) m.tri(ci, base[ring] + j1, base[ring] + j);
            else m.tri(ci, base[ring] + j, base[ring] + j1);
        }
    };
    if (capA)
    {
        osg::Vec3 t = pts[1] - pts[0]; t.normalize();
        cap(0, pts[0] - t * (rad[0] * 0.35f), t, true);
    }
    if (capB)
    {
        osg::Vec3 t = pts[n - 1] - pts[n - 2]; t.normalize();
        cap(n - 1, pts[n - 1] + t * (rad[n - 1] * 0.35f), t, false);
    }
}

// ellipsoid blob from the cached icosphere (stones, coconuts, shells, floats, pebbles)
static void emitBlob(RdMesh& m, const osg::Vec3& c, float sx, float sy, float sz, float yaw, float tilt,
                     int subdiv, int kind, float param, float seed, int style, const osg::Vec4& tint)
{
    ensureIco();
    const Ico& ico = g_ico[subdiv];
    int base = (int)m.P->size();
    float cy = std::cos(yaw), syw = std::sin(yaw);
    float ct = std::cos(tilt), st = std::sin(tilt);
    for (size_t i = 0; i < ico.v.size(); ++i)
    {
        osg::Vec3 l = ico.v[i];
        float y2 = l.y() * ct - l.z() * st;
        float z2 = l.y() * st + l.z() * ct;
        osg::Vec3 l2(l.x(), y2, z2);
        osg::Vec3 p(l2.x() * cy - l2.y() * syw, l2.x() * syw + l2.y() * cy, l2.z());
        osg::Vec3 w(c.x() + p.x() * sx, c.y() + p.y() * sy, c.z() + p.z() * sz);
        osg::Vec3 nl(l2.x() / sx, l2.y() / sy, l2.z() / sz);
        osg::Vec3 nw(nl.x() * cy - nl.y() * syw, nl.x() * syw + nl.y() * cy, nl.z());
        nw.normalize();
        float u = std::atan2(l2.y(), l2.x()) / kTau + 0.5f;
        float v = std::acos(rdClamp(l2.z(), -1.0f, 1.0f)) / kPi;
        float ao = contactAo(w, nw);
        m.add(w, nw, osg::Vec4(tint.x(), tint.y(), tint.z(), tint.w() * ao),
              osg::Vec4(u, v, (float)kind, param),
              osg::Vec4(seed, std::max(sx, std::max(sy, sz)), (float)style, 0.0f));
    }
    for (size_t t = 0; t < ico.f.size(); t += 3)
        m.tri(base + ico.f[t], base + ico.f[t + 1], base + ico.f[t + 2]);
}

// ---- driftwood log (reference DebrisShapes.driftLog): fluted, bent, tapered, splintered end caps,
// branch stubs, optional root flare; rests on the ground under both halves and sinks by `sink`.
static void emitDriftLog(RdMesh& m, float rx, float rz, float yawLocal, float len, float r0, float r1,
                         bool roots, float sink, Rng& rng)
{
    const float rM = (r0 + r1) * 0.5f;
    const float seed = rng.next();
    osg::Vec3 c(twWorldX(rx), rz, 0.0f);
    osg::Vec3 dir(std::cos(yawLocal), std::sin(yawLocal), 0.0f);
    osg::Vec3 perp(-dir.y(), dir.x(), 0.0f);
    osg::Vec3 Z(0, 0, 1);
    osg::Vec3 pA = c - dir * (len * 0.3f), pB = c + dir * (len * 0.3f);
    float hA = islandHeight(pA.x(), pA.y());
    float hB = islandHeight(pB.x(), pB.y());
    float hM = islandHeight(c.x(), c.y());
    float pitch = std::atan2(hB - hA, len * 0.6f);
    float yC = std::min((hA + hB) * 0.5f, hM + 0.05f) + rM * (1.0f - 2.0f * sink);
    int rows = std::max(6, std::min(14, (int)std::lround(len / 0.30f)));
    int radial = rM > 0.11f ? 9 : 7;
    float bend = (rng.next() - 0.5f) * 0.14f * len;
    float bendZ = (rng.next() - 0.5f) * 0.09f * len;
    int flutes = 4 + (int)(rng.next() * 4.0f);
    float fluteD = 0.14f + rng.next() * 0.14f;
    float twist = (rng.next() - 0.5f) * 6.0f;
    float oval = 0.04f + rng.next() * 0.10f;
    float ovalA = rng.next() * kTau;
    float knotT[4], knotA[4], knotW[4], knotAmp[4];
    int nK = 2 + (int)(rng.next() * 3.0f);
    if (nK > 4) nK = 4;
    for (int k = 0; k < nK; ++k)
    {
        knotT[k] = rng.next(); knotA[k] = rng.next() * kTau;
        knotW[k] = 0.08f + rng.next() * 0.2f; knotAmp[k] = 0.05f + rng.next() * 0.1f;
    }
    float bark = (rng.next() < 0.35f) ? 0.6f + rng.next() * 0.4f : rng.next() * 0.2f;

    auto axisAt = [&](float t, osg::Vec3& P, float& r)
    {
        float lx = (t - 0.5f) * len;
        float s = std::sin(kPi * t);
        P = c + dir * lx
              + perp * (bendZ * s + std::sin(t * 3.7f + seed * 4.0f) * rM * 0.2f)
              + Z * (yC + bend * s * 0.5f + std::sin(t * 5.3f + seed * 9.0f) * rM * 0.15f + lx * std::tan(pitch));
        r = (r0 + (r1 - r0) * std::pow(t, 0.7f)) * (1.0f + 0.08f * std::sin(t * 11.0f + seed * 20.0f));
    };
    auto rFn = [&](float t, float a)
    {
        float fl = std::pow(std::fabs(std::sin(flutes * 0.5f * (a + twist * t) + seed * 7.0f)), 0.6f);
        float f = 1.0f - fluteD * (1.0f - fl) + oval * std::cos(2.0f * (a - ovalA))
                + 0.03f * rdNoise3(std::cos(a) * 2.0f, std::sin(a) * 2.0f, t * len * 3.0f, 11);
        for (int k = 0; k < nK; ++k)
        {
            float dt = (t - knotT[k]) * len / std::max(0.12f, rM * 2.5f);
            float da = std::fabs(a - knotA[k]);
            da = std::fmod(da, kTau);
            if (da > kPi) da = kTau - da;
            f += knotAmp[k] * std::exp(-dt * dt - da * da * 5.0f);
        }
        float endK = std::max(0.0f, 1.0f - std::min(t, 1.0f - t) * len / std::max(0.05f, rM * 1.5f));
        f *= 1.0f - endK * 0.25f * (0.5f + 0.5f * rdNoise3(std::cos(a) * 3.0f, std::sin(a) * 3.0f, t * 7.0f, 5));
        return f;
    };

    std::vector<int> base(rows + 1);
    std::vector<osg::Vec3> axP(rows + 1), axT(rows + 1);
    std::vector<float> axR(rows + 1);
    for (int i = 0; i <= rows; ++i)
    {
        float t = (float)i / rows;
        axisAt(t, axP[i], axR[i]);
        osg::Vec3 p0, p1; float rr;
        axisAt(std::max(0.0f, t - 0.02f), p0, rr);
        axisAt(std::min(1.0f, t + 0.02f), p1, rr);
        axT[i] = p1 - p0;
        if (axT[i].length2() < 1e-10f) axT[i] = dir;
        axT[i].normalize();
        osg::Vec3 n1 = Z ^ axT[i];
        if (n1.length2() < 1e-6f) n1 = osg::Vec3(1, 0, 0);
        n1.normalize();
        osg::Vec3 n2 = axT[i] ^ n1;
        base[i] = (int)m.P->size();
        for (int j = 0; j < radial; ++j)
        {
            float a = (float)j / (float)radial * kTau;
            float f = rFn(t, a);
            float rr2 = axR[i] * f;
            osg::Vec3 radialDir = n1 * std::cos(a) + n2 * std::sin(a);
            osg::Vec3 P = axP[i] + radialDir * rr2;
            // normal: radial + the flute's azimuthal slope
            float f2 = rFn(t, a + 0.2f);
            float df = (f2 - f) / 0.2f;
            osg::Vec3 circ = n1 * (-std::sin(a)) + n2 * std::cos(a);
            osg::Vec3 nrm = radialDir * std::max(rr2, 0.02f) - circ * (axR[i] * df);
            nrm.normalize();
            float ao = contactAo(P, nrm);
            m.add(P, nrm, osg::Vec4(1, 1, 1, ao), osg::Vec4(t * len, std::cos(a), 6.0f, bark),
                  osg::Vec4(seed, rM * 2.0f, 0.0f, 0.0f));
        }
    }
    for (int i = 0; i < rows; ++i)
    {
        for (int j = 0; j < radial; ++j)
        {
            int j1 = (j + 1) % radial;
            int a = base[i] + j, b = base[i] + j1, c2 = base[i + 1] + j, d = base[i + 1] + j1;
            m.tri(a, b, c2);
            m.tri(b, d, c2);
        }
    }
    // broken ends: shallow cones whose apex is pushed out along the axis
    {
        osg::Vec3 t = axT[0];
        osg::Vec3 P = axP[0] - t * (r0 * 0.5f) + perp * ((rng.next() - 0.5f) * r0 * 0.25f);
        int ci = m.add(P, t * -1.0f, osg::Vec4(1, 1, 1, contactAo(P, t * -1.0f)),
                       osg::Vec4(0.0f, 0.0f, 6.0f, bark), osg::Vec4(seed, rM * 2.0f, 0.0f, 0.0f));
        for (int j = 0; j < radial; ++j) m.tri(ci, base[0] + (j + 1) % radial, base[0] + j);
    }
    {
        osg::Vec3 t = axT[rows];
        osg::Vec3 P = axP[rows] + t * (r1 * 0.5f) + perp * ((rng.next() - 0.5f) * r1 * 0.25f);
        int ci = m.add(P, t, osg::Vec4(1, 1, 1, contactAo(P, t)),
                       osg::Vec4(len, 0.0f, 6.0f, bark), osg::Vec4(seed, rM * 2.0f, 0.0f, 0.0f));
        for (int j = 0; j < radial; ++j) m.tri(ci, base[rows] + j, base[rows] + (j + 1) % radial);
    }

    // branch stubs (never pointing into the ground)
    int stubs = (int)(rng.next() * 3.0f);
    for (int k = 0; k < stubs; ++k)
    {
        float t = 0.15f + rng.next() * 0.75f;
        int j = (int)std::lround(t * rows);
        float a = -kPi * 0.35f + rng.next() * kPi * 1.7f;
        float ca = std::cos(a), sa = std::sin(a);
        float r = axR[j];
        osg::Vec3 bb = axP[j] + (perp * ca + Z * sa) * (r * 0.7f);
        float sl = r * (1.2f + rng.next() * 3.0f);
        float fwd = (rng.next() - 0.2f) * 0.9f;
        osg::Vec3 tip = bb + dir * (fwd * sl) + (perp * ca + Z * sa) * (sl * 0.75f);
        if (tip.z() < islandHeight(tip.x(), tip.y()) + r * 0.25f)
            tip.z() = islandHeight(tip.x(), tip.y()) + r * 0.25f;
        osg::Vec3 mid = (bb + tip) * 0.5f + Z * ((rng.next() - 0.5f) * 0.15f * r);
        float sr = r * (0.30f + rng.next() * 0.25f);
        std::vector<osg::Vec3> sp; sp.push_back(bb); sp.push_back(mid); sp.push_back(tip);
        std::vector<float> srad; srad.push_back(sr); srad.push_back(sr * 0.75f); srad.push_back(sr * 0.25f);
        emitTube(m, sp, srad, 5, 6, bark, seed + 0.37f * (k + 1), osg::Vec4(1, 1, 1, 1),
                 rng.next() * 2.0f, true, true);
    }

    // root flare: roots radiating from the base end and curling down into the sand
    if (roots)
    {
        int nR = 5 + (int)(rng.next() * 4.0f);
        osg::Vec3 P0 = axP[0];
        for (int k = 0; k < nR; ++k)
        {
            float a = ((float)k + rng.next() * 0.6f) / (float)nR * kTau;
            float ca = std::cos(a), sa = std::sin(a);
            float rr = r0 * (0.22f + rng.next() * 0.22f);
            float lenR = r0 * (3.0f + rng.next() * 5.0f);
            std::vector<osg::Vec3> rp; std::vector<float> rrad;
            for (int q = 0; q <= 4; ++q)
            {
                float t = (float)q / 4.0f;
                float out = r0 * 0.6f + lenR * t;
                float back = -lenR * 0.35f * t * t;
                float kink = std::sin(t * 6.0f + (float)k) * rr * 0.8f;
                osg::Vec3 P = P0 + dir * (back - r0 * 0.1f * t)
                                + perp * (sa * out + kink)
                                + Z * (ca * out - lenR * 0.25f * t * t * (ca > -0.3f ? 1.0f : 0.4f) + kink * 0.5f);
                float g = islandHeight(P.x(), P.y());
                if (P.z() < g + rr * 0.5f) P.z() = g + rr * 0.5f;
                rp.push_back(P);
                rrad.push_back(rr * (1.0f - t * 0.85f));
            }
            emitTube(m, rp, rrad, 5, 6, bark, seed + 0.11f * (k + 1), osg::Vec4(0.97f, 0.95f, 0.92f, 1.0f),
                     rng.next() * 2.0f, true, true);
        }
    }
}

// thin branch / twig draped on the ground, with 0-2 side twigs (DebrisShapes.branch)
static void emitBranch(RdMesh& m, float rx, float rz, float yawLocal, float len, float r0, Rng& rng,
                       int twigs)
{
    float seed = rng.next();
    int n = std::max(3, std::min(10, (int)std::lround(len / 0.18f)));
    float curve = (rng.next() - 0.5f) * 0.6f;
    std::vector<osg::Vec3> pts; std::vector<float> rad;
    float px = twWorldX(rx), py = rz;
    float ang = yawLocal - curve * 0.5f;
    for (int k = 0; k <= n; ++k)
    {
        float t = (float)k / (float)n;
        float r = r0 * (1.0f - 0.7f * t);
        pts.push_back(osg::Vec3(px, py, islandHeight(px, py) + r * 0.7f));
        rad.push_back(r);
        ang += curve / (float)n + (rng.next() - 0.5f) * 0.25f;
        px += std::cos(ang) * len / (float)n;
        py += std::sin(ang) * len / (float)n;
    }
    emitTube(m, pts, rad, r0 > 0.03f ? 6 : 5, 6, 0.1f, seed, osg::Vec4(1, 1, 1, 1), rng.next() * 3.0f,
             true, true);
    for (int k = 0; k < twigs; ++k)
    {
        int j = 1 + (int)(rng.next() * (float)(n - 1));
        float a = ang + (rng.next() < 0.5f ? 1.0f : -1.0f) * (0.4f + rng.next() * 0.7f);
        float tl = len * (0.15f + rng.next() * 0.3f);
        osg::Vec3 q0 = pts[j];
        float qx = q0.x() + std::cos(a) * tl, qy = q0.y() + std::sin(a) * tl;
        float mx = (q0.x() + qx) * 0.5f, my = (q0.y() + qy) * 0.5f;
        float tr = rad[j] * 0.5f;
        std::vector<osg::Vec3> tp;
        tp.push_back(q0);
        tp.push_back(osg::Vec3(mx, my, islandHeight(mx, my) + tr * 0.9f));
        tp.push_back(osg::Vec3(qx, qy, islandHeight(qx, qy) + tr * 0.4f));
        std::vector<float> trd; trd.push_back(tr); trd.push_back(tr * 0.7f); trd.push_back(tr * 0.3f);
        emitTube(m, tp, trd, 4, 6, 0.1f, seed + 0.2f * (k + 1), osg::Vec4(1, 1, 1, 1), rng.next() * 3.0f,
                 true, true);
    }
}

// loose board lying on the ground, tilted to the ground (DebrisShapes.plank)
static void emitPlank(RdMesh& m, float rx, float rz, float yawLocal, float len, float wid, float th,
                      Rng& rng, float paint, const osg::Vec4& tint)
{
    float seed = rng.next();
    osg::Vec3 c(twWorldX(rx), rz, 0.0f);
    osg::Vec3 dir(std::cos(yawLocal), std::sin(yawLocal), 0.0f);
    osg::Vec3 perp(-dir.y(), dir.x(), 0.0f);
    osg::Vec3 Z(0, 0, 1);
    float hA = islandHeight((c - dir * (len * 0.5f)).x(), (c - dir * (len * 0.5f)).y());
    float hB = islandHeight((c + dir * (len * 0.5f)).x(), (c + dir * (len * 0.5f)).y());
    float hM = islandHeight(c.x(), c.y());
    float tilt = rdClamp((hB - hA) * 0.35f, -0.18f, 0.18f);
    float zc = hM + th * 0.5f + 0.012f;
    float roll = (rng.next() - 0.5f) * 0.12f;
    osg::Vec3 corners[8];
    for (int e = 0; e < 2; ++e)
    {
        float s = e == 0 ? -1.0f : 1.0f;
        for (int t = 0; t < 2; ++t)
        {
            float w = t == 0 ? -1.0f : 1.0f;
            for (int b = 0; b < 2; ++b)
            {
                float zz = (b == 0 ? -0.5f : 0.5f) * th;
                osg::Vec3 P = c + dir * (s * len * 0.5f) + perp * (w * wid * 0.5f)
                                + Z * (zc + s * tilt * len * 0.5f + w * roll * wid * 0.5f + zz);
                corners[(e * 2 + t) * 2 + b] = P;
            }
        }
    }
    auto quad = [&](int a, int b, int cc, int d, const osg::Vec3& n, float ua, float ub, float va, float vb)
    {
        int i0 = (int)m.P->size();
        const int idx[4] = { a, b, cc, d };
        const float us[4] = { ua, ub, ub, ua };
        const float vs[4] = { va, va, vb, vb };
        for (int q = 0; q < 4; ++q)
        {
            const osg::Vec3& P = corners[idx[q]];
            float ao = contactAo(P, n);
            m.add(P, n, osg::Vec4(tint.x(), tint.y(), tint.z(), tint.w() * ao),
                  osg::Vec4(us[q], vs[q], 7.0f, paint), osg::Vec4(seed, len, 0.0f, 0.0f));
        }
        m.tri(i0, i0 + 1, i0 + 2);
        m.tri(i0, i0 + 2, i0 + 3);
    };
    // top (b=1): (e,t) = (0,0),(1,0),(1,1),(0,1); winding for +Z normal
    quad(1, 3, 7, 5, Z, 0, 0, 0, 0);
    // bottom
    quad(0, 4, 6, 2, Z * -1.0f, 0, 0, 0, 0);
    // long sides
    quad(0, 1, 5, 4, perp * -1.0f, 0, 0, 0, 0);
    quad(2, 6, 7, 3, perp, 0, 0, 0, 0);
    // ends
    quad(0, 2, 3, 1, dir * -1.0f, 0, 0, 0, 0);
    quad(4, 5, 7, 6, dir, 0, 0, 0, 0);
}

// fallen palm frond: curved rachis ribbon + two rows of drooping leaflets, draped on the ground
static void emitFrond(RdMesh& m, float rx, float rz, float yawLocal, float len, Rng& rng, float dry)
{
    float seed = rng.next();
    osg::Vec3 c(twWorldX(rx), rz, 0.0f);
    osg::Vec3 dir(std::cos(yawLocal), std::sin(yawLocal), 0.0f);
    osg::Vec3 perp(-dir.y(), dir.x(), 0.0f);
    osg::Vec3 Z(0, 0, 1);
    const int segs = 9;
    float bend = (rng.next() - 0.5f) * 0.35f;
    auto rachisAt = [&](float t, osg::Vec3& P)
    {
        float arch = std::sin(kPi * t) * 0.10f * len * 0.3f;
        osg::Vec3 base = c + dir * (len * t) + perp * (bend * len * std::sin(kPi * t) * 0.5f);
        base.z() = islandHeight(base.x(), base.y()) + 0.055f + arch;
        P = base;
    };
    // rachis ribbon
    {
        std::vector<osg::Vec3> rp(segs + 1);
        for (int i = 0; i <= segs; ++i)
        {
            float t = (float)i / segs;
            rachisAt(t, rp[i]);
        }
        for (int i = 0; i <= segs; ++i)
        {
            float t = (float)i / segs;
            float w = 0.045f * (1.0f - 0.55f * t);
            for (int s = -1; s <= 1; s += 2)
            {
                osg::Vec3 P = rp[i] + perp * (w * s) + Z * 0.012f;
                float ao = contactAo(P, Z);
                m.add(P, Z, osg::Vec4(1, 1, 1, ao), osg::Vec4(t * len, 0.5f + 0.12f * s, 5.0f, dry),
                      osg::Vec4(seed, len, 0.0f, 0.0f));
            }
        }
        for (int i = 0; i < segs; ++i)
        {
            int a = i * 2, b = i * 2 + 1, cc = (i + 1) * 2, d = (i + 1) * 2 + 1;
            m.tri(a, cc, b);
            m.tri(b, cc, d);
        }
    }
    // leaflets
    for (int i = 1; i < segs; ++i)
    {
        float t = (float)i / (float)segs;
        osg::Vec3 P;
        rachisAt(t, P);
        float leafLen = 0.30f * len * (0.55f + 0.45f * std::sin(kPi * t)) * (0.8f + 0.35f * rng.next());
        for (int s = -1; s <= 1; s += 2)
        {
            float sweep = 0.55f + 0.25f * rng.next();   // swept forward along the rachis
            osg::Vec3 tip = P + perp * (s * leafLen * 0.92f) + dir * (leafLen * sweep)
                              + Z * (-0.03f - 0.10f * leafLen);
            float g = islandHeight(tip.x(), tip.y());
            if (tip.z() < g + 0.02f) tip.z() = g + 0.02f;
            osg::Vec3 mid = P + perp * (s * leafLen * 0.50f) + dir * (leafLen * sweep * 0.5f) + Z * 0.02f;
            osg::Vec3 bA = P + dir * 0.03f + Z * 0.015f;
            osg::Vec3 bB = P - dir * 0.03f + Z * 0.015f;
            int i0 = (int)m.P->size();
            osg::Vec3 nrm = Z;
            float ao = 1.0f;
            m.add(bA, nrm, osg::Vec4(1, 1, 1, contactAo(bA, nrm)), osg::Vec4(t * len, 0.5f, 5.0f, dry), osg::Vec4(seed, len, 0.0f, 0.0f));
            m.add(mid + perp * (s * leafLen * 0.12f), nrm, osg::Vec4(1, 1, 1, contactAo(mid, nrm)), osg::Vec4(t * len + 0.1f, 0.42f, 5.0f, dry), osg::Vec4(seed, len, 0.0f, 0.0f));
            m.add(tip, nrm, osg::Vec4(1, 1, 1, contactAo(tip, nrm)), osg::Vec4(t * len + 0.2f, 0.36f, 5.0f, dry), osg::Vec4(seed, len, 0.0f, 0.0f));
            m.add(bB, nrm, osg::Vec4(1, 1, 1, contactAo(bB, nrm)), osg::Vec4(t * len, 0.5f, 5.0f, dry), osg::Vec4(seed, len, 0.0f, 0.0f));
            m.add(mid - perp * (s * leafLen * 0.12f), nrm, osg::Vec4(1, 1, 1, contactAo(mid, nrm)), osg::Vec4(t * len + 0.1f, 0.58f, 5.0f, dry), osg::Vec4(seed, len, 0.0f, 0.0f));
            m.add(tip, nrm, osg::Vec4(1, 1, 1, contactAo(tip, nrm)), osg::Vec4(t * len + 0.2f, 0.64f, 5.0f, dry), osg::Vec4(seed, len, 0.0f, 0.0f));
            m.tri(i0 + 0, i0 + 1, i0 + 2);
            m.tri(i0 + 3, i0 + 4, i0 + 5);
            (void)ao;
        }
    }
}

// seaweed / sargassum mat: a few ragged ribbons lying in the wrack band (DebrisShapes.weedMat)
static void emitWeedMat(RdMesh& m, float rx, float rz, float R, float dry, float aspect, float rot,
                        int strands, Rng& rng)
{
    float seed = rng.next();
    osg::Vec3 c(twWorldX(rx), rz, 0.0f);
    for (int s = 0; s < strands; ++s)
    {
        float a = rot + (rng.next() - 0.5f) * 0.5f;
        osg::Vec3 dir(std::cos(a), std::sin(a), 0.0f);
        osg::Vec3 perp(-dir.y(), dir.x(), 0.0f);
        float L = 2.0f * R * aspect * (0.7f + 0.5f * rng.next());
        float W = (0.30f + 0.25f * rng.next()) * R;
        osg::Vec3 off = perp * ((rng.next() - 0.5f) * R * 1.3f) + dir * ((rng.next() - 0.5f) * R * 0.6f);
        const int segs = 4;
        int base = (int)m.P->size();
        for (int i = 0; i <= segs; ++i)
        {
            float t = (float)i / segs;
            float taper = std::sin(kPi * std::min(1.0f, t * 1.08f + 0.04f));
            float w = W * (0.35f + 0.65f * taper);
            osg::Vec3 mid = c + off + dir * ((t - 0.5f) * L) + perp * (std::sin(t * 7.0f + seed * 9.0f) * R * 0.35f);
            for (int e = -1; e <= 1; e += 2)
            {
                osg::Vec3 P = mid + perp * (w * 0.5f * e);
                P.z() = islandHeight(P.x(), P.y()) + 0.020f + 0.012f * (1.0f + e * std::sin(t * 9.0f + seed * 5.0f));
                osg::Vec3 nrm = osg::Vec3(0, 0, 1);
                float ao = contactAo(P, nrm);
                m.add(P, nrm, osg::Vec4(1, 1, 1, ao), osg::Vec4(t * L, (float)e * 0.5f, 2.0f, dry),
                      osg::Vec4(seed, R * 2.0f, 0.0f, 0.0f));
            }
        }
        for (int i = 0; i < segs; ++i)
        {
            int p0 = base + i * 2, p1 = base + (i + 1) * 2;
            m.tri(p0, p0 + 1, p1 + 1);
            m.tri(p0, p1 + 1, p1);
        }
    }
}

// coral rubble: a thin staghorn stick with 1-3 short side branches lying flat (DebrisShapes.coralPiece;
// the reference pieces are 7-19 cm long with a 1-2 cm radius, bleached 0.6-1.0)
static void emitCoral(RdMesh& m, float rx, float rz, float size, Rng& rng, float bleach)
{
    float seed = rng.next();
    float g = islandHeight(twWorldX(rx), rz);
    float yaw = rng.next() * kTau;
    float r = size * (0.07f + rng.next() * 0.04f);
    osg::Vec3 c(twWorldX(rx), rz, g + r * 0.8f);
    osg::Vec3 dir(std::cos(yaw), std::sin(yaw), 0.0f);
    osg::Vec3 perp(-dir.y(), dir.x(), 0.0f);
    osg::Vec3 Z(0, 0, 1);
    std::vector<osg::Vec3> pts; std::vector<float> rad;
    for (int k = 0; k <= 3; ++k)
    {
        float t = (float)k / 3.0f - 0.5f;
        osg::Vec3 P = c + dir * (t * size) + Z * (k == 1 ? r * 0.3f : 0.0f);
        pts.push_back(P);
        rad.push_back(r * (k == 0 ? 1.0f : (k == 1 ? 1.05f : (k == 2 ? 0.95f : 0.70f))));
    }
    emitTube(m, pts, rad, 5, 4, bleach, seed, osg::Vec4(1, 1, 1, 1), rng.next() * 2.0f, true, true);
    int nb = 1 + (int)(rng.next() * 3.0f);
    for (int k = 0; k < nb; ++k)
    {
        int j = 1 + (int)(rng.next() * 1.99f);
        float a = yaw + (rng.next() < 0.5f ? 1.0f : -1.0f) * (0.5f + rng.next() * 0.6f);
        float bl = size * (0.25f + rng.next() * 0.3f);
        osg::Vec3 q = pts[j];
        osg::Vec3 e = q + dir * (std::cos(a) * bl) + perp * (std::sin(a) * bl)
                        + Z * ((rng.next() - 0.3f) * bl * 0.4f);
        if (e.z() < g + r * 0.4f) e.z() = g + r * 0.4f;
        std::vector<osg::Vec3> bp; bp.push_back(q); bp.push_back((q + e) * 0.5f); bp.push_back(e);
        std::vector<float> br; br.push_back(r * 0.8f); br.push_back(r * 0.7f); br.push_back(r * 0.45f);
        emitTube(m, bp, br, 5, 4, bleach, seed + 0.3f * (k + 1), osg::Vec4(1, 1, 1, 1),
                 rng.next() * 2.0f, true, true);
    }
}

static void emitCoconut(RdMesh& m, float rx, float rz, Rng& rng, float age)
{
    float g = islandHeight(twWorldX(rx), rz);
    float s = 0.105f + rng.next() * 0.035f;
    float yaw = rng.next() * kTau;
    emitBlob(m, osg::Vec3(twWorldX(rx), rz, g + s * 0.78f), s * 1.05f, s * 0.92f, s * 0.95f,
             yaw, (rng.next() - 0.5f) * 0.5f, 1, 1, age, rng.next(), 0, osg::Vec4(1, 1, 1, 1));
}
static void emitHusk(RdMesh& m, float rx, float rz, Rng& rng)
{
    float g = islandHeight(twWorldX(rx), rz);
    float s = 0.075f + rng.next() * 0.035f;
    float yaw = rng.next() * kTau;
    emitBlob(m, osg::Vec3(twWorldX(rx), rz, g + s * 0.55f), s * 1.25f, s * 0.85f, s * 0.62f,
             yaw, (rng.next() - 0.5f) * 0.35f, 0, 1, 1.5f + rng.next() * 0.4f, rng.next(), 0,
             osg::Vec4(1, 1, 1, 1));
}
static void emitShell(RdMesh& m, float rx, float rz, float size, Rng& rng, bool turban)
{
    float g = islandHeight(twWorldX(rx), rz);
    float hue = rng.next();
    float yaw = rng.next() * kTau;
    emitBlob(m, osg::Vec3(twWorldX(rx), rz, g + size * (turban ? 0.42f : 0.24f)),
             size * (turban ? 1.15f : 1.0f), size * (turban ? 0.95f : 1.0f), size * (turban ? 0.72f : 0.32f),
             yaw, (rng.next() - 0.5f) * 0.5f, turban ? 1 : 0, 3, hue + (turban ? 1.0f : 0.0f), rng.next(), 0,
             osg::Vec4(1, 1, 1, 1));
}
// stone: palette 0..1 (basalt .. limestone .. ochre); style 0 beach, 1 lichen, 2 whitewash
static void emitStone(RdMesh& m, float rx, float rz, float sx, float sy, float sz, Rng& rng,
                      float palette, float sink, int style, const osg::Vec4& tint = osg::Vec4(1, 1, 1, 1))
{
    float g = islandHeight(twWorldX(rx), rz);
    int subdiv = std::max(sx, std::max(sy, sz)) >= 0.16f ? 1 : 0;
    float yaw = rng.next() * kTau;
    float tilt = (rng.next() - 0.5f) * 0.7f;
    emitBlob(m, osg::Vec3(twWorldX(rx), rz, g + sy * (0.5f - sink)), sx, sz, sy, yaw, tilt, subdiv,
             0, palette, rng.next(), style, tint);
}
static void emitRope(RdMesh& m, float rx, float rz, Rng& rng, bool tangle, const osg::Vec4& tint)
{
    float g = islandHeight(twWorldX(rx), rz);
    std::vector<osg::Vec3> pts; std::vector<float> rad;
    int n = 7;
    float a0 = rng.next() * kTau;
    float R = 0.16f + rng.next() * 0.14f;
    for (int i = 0; i < n; ++i)
    {
        float t = (float)i / (n - 1);
        float a = a0 + t * (tangle ? 4.2f : 1.3f);
        float rr = R * (tangle ? (0.5f + 0.5f * std::sin(t * 9.0f)) : 1.0f);
        osg::Vec3 P(twWorldX(rx) + std::cos(a) * rr, rz + std::sin(a) * rr, 0.0f);
        P.z() = islandHeight(P.x(), P.y()) + 0.022f + (i == 0 ? 0.02f : 0.0f);
        pts.push_back(P);
        rad.push_back(0.016f + 0.006f * rng.next());
    }
    emitTube(m, pts, rad, 5, 8, 0.0f, rng.next(), tint, rng.next() * 2.0f, true, true);
}
static void emitFloat(RdMesh& m, float rx, float rz, Rng& rng)
{
    static const float cols[6][3] = {
        { 0.82f, 0.22f, 0.06f }, { 0.88f, 0.42f, 0.04f }, { 0.65f, 0.10f, 0.08f },
        { 0.86f, 0.55f, 0.10f }, { 0.84f, 0.80f, 0.72f }, { 0.90f, 0.88f, 0.82f }
    };
    int ci = (int)(rng.next() * 6.0f) % 6;
    float g = islandHeight(twWorldX(rx), rz);
    float s = 0.10f + rng.next() * 0.07f;
    emitBlob(m, osg::Vec3(twWorldX(rx), rz, g + s * 0.72f), s, s, s * 0.92f, rng.next() * kTau,
             (rng.next() - 0.5f) * 0.4f, 1, 8, 1.0f, rng.next(), 0,
             osg::Vec4(cols[ci][0], cols[ci][1], cols[ci][2], 1.0f));
}
static void emitBottle(RdMesh& m, float rx, float rz, float yaw, Rng& rng)
{
    static const float cols[3][3] = { { 0.10f, 0.34f, 0.16f }, { 0.14f, 0.26f, 0.42f }, { 0.40f, 0.30f, 0.12f } };
    int ci = (int)(rng.next() * 3.0f) % 3;
    float g = islandHeight(twWorldX(rx), rz);
    osg::Vec3 d(std::cos(yaw), std::sin(yaw), 0.0f);
    osg::Vec3 c(twWorldX(rx), rz, g + 0.035f);
    std::vector<osg::Vec3> pts; std::vector<float> rad;
    pts.push_back(c - d * 0.10f); rad.push_back(0.030f);
    pts.push_back(c); rad.push_back(0.032f);
    pts.push_back(c + d * 0.06f); rad.push_back(0.020f);
    pts.push_back(c + d * 0.10f); rad.push_back(0.014f);
    emitTube(m, pts, rad, 6, 8, 2.0f, rng.next(), osg::Vec4(cols[ci][0], cols[ci][1], cols[ci][2], 1.0f),
             rng.next() * 2.0f, true, true);
}

// ============================================================================ debris placement
struct DOcc { float x, z, r; };
static std::unordered_map<long long, std::vector<DOcc> > g_dOcc;

static bool occFree(float x, float z, float r, float k)
{
    const float cell = 2.0f, R = r + 3.0f;
    int i0 = (int)std::floor((x - R) / cell), i1 = (int)std::floor((x + R) / cell);
    int j0 = (int)std::floor((z - R) / cell), j1 = (int)std::floor((z + R) / cell);
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i)
        {
            std::unordered_map<long long, std::vector<DOcc> >::const_iterator it = g_dOcc.find(rdKey(i, j));
            if (it == g_dOcc.end()) continue;
            for (size_t q = 0; q < it->second.size(); ++q)
                if (std::hypot(it->second[q].x - x, it->second[q].z - z) < (it->second[q].r + r) * k) return false;
        }
    return true;
}
static void occAdd(float x, float z, float r)
{
    const float cell = 2.0f;
    DOcc o; o.x = x; o.z = z; o.r = r;
    g_dOcc[rdKey((int)std::floor(x / cell), (int)std::floor(z / cell))].push_back(o);
}

// keep-clear for debris (DebrisPlacement.clear): paths (incl. boardwalk), collider boxes/cylinders,
// the pier, the spawn, rocks, palm trunks and earlier items.
static bool dClear(float rx, float rz, float r, float pathPad, float spacing, bool ignorePalms = false)
{
    if (pathDist(rx, rz) < r + pathPad) return false;
    float lx = twWorldX(rx), lz = rz;
    for (size_t i = 0; i < twColliders::g_boxes.size(); ++i)
    {
        const twColliders::Box& b = twColliders::g_boxes[i];
        float dx = lx - b.cx, dy = lz - b.cy;
        float qx = std::fabs(dx * b.ax + dy * b.ay) - b.hx;
        float qy = std::fabs(dx * b.bx + dy * b.by) - b.hy;
        float d = std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f);
        float pad = 0.06f;
        if (b.tag)
        {
            if (std::strcmp(b.tag, "stairs") == 0 || std::strcmp(b.tag, "stoop") == 0 ||
                std::strcmp(b.tag, "porch") == 0 || std::strcmp(b.tag, "ladder") == 0 ||
                std::strcmp(b.tag, "pierStep") == 0) pad = 0.9f;
            else if (std::strcmp(b.tag, "boardwalk") == 0 || std::strncmp(b.tag, "pier", 4) == 0) pad = 0.4f;
            else if (b.walkable) pad = 0.3f;
        }
        if (d < r + pad) return false;
    }
    for (size_t i = 0; i < twColliders::g_cyls.size(); ++i)
    {
        const twColliders::Cyl& c = twColliders::g_cyls[i];
        float d = std::hypot(lx - c.x, lz - c.y) - c.r - (c.tag && std::strcmp(c.tag, "pile") == 0 ? 0.25f : 0.05f);
        if (d < r) return false;
    }
    if (std::hypot(rx - 18.0f, rz + 60.0f) < r + 3.5f) return false;
    if (std::fabs(rx - 55.0f) < r + (rz > 30.0f ? 8.0f : 2.6f) && rz > -70.0f && rz < 50.0f) return false;
    for (size_t i = 0; i < g_rocks.size(); ++i)
        if (std::hypot(rx - g_rocks[i].rx, rz - g_rocks[i].rz) < r + g_rocks[i].size * 0.8f + 0.15f) return false;
    if (!ignorePalms)
    {
        for (size_t i = 0; i < g_palms.size(); ++i)
        {
            float px = -g_palms[i].base.x(), pz = g_palms[i].base.y();
            if (std::hypot(rx - px, rz - pz) < 0.33f + r) return false;
        }
    }
    if (!occFree(rx, rz, r, spacing)) return false;
    return true;
}
static void dTake(float rx, float rz, float r, float k = 1.0f) { occAdd(rx, rz, r * k); }

static int g_nBigLogs = 0, g_nMidLogs = 0, g_nCoconuts = 0, g_nHusks = 0, g_nFronds = 0, g_nWrack = 0;
static int g_nCoves = 0, g_nPebbles = 0, g_nWrackWeed = 0, g_nPlanks = 0;
static int g_wrackCounts[16];

// A log/board/branch footprint: 5 samples along the axis, obstacle/path/occupancy clear.
static bool logClear(float rx, float rz, float yawRef, float len, float r, float spacing)
{
    float dx = std::cos(yawRef), dz = -std::sin(yawRef);
    for (float t = -0.5f; t <= 0.5001f; t += 0.25f)
    {
        float px = rx + dx * len * t, pz = rz + dz * len * t;
        if (!dClear(px, pz, r, 0.30f, spacing, true)) return false;
    }
    return true;
}
static void logTake(float rx, float rz, float yawRef, float len, float r)
{
    float dx = std::cos(yawRef), dz = -std::sin(yawRef);
    for (float t = -0.5f; t <= 0.5001f; t += 0.25f)
    {
        float px = rx + dx * len * t, pz = rz + dz * len * t;
        occAdd(px, pz, r + 0.3f * (t == 0.0f ? 1.0f : 0.3f));
    }
}

// (the RNG used by the debris pass; initialised in build())
static Rng* g_dRng = 0;

static bool wrackClear(float x, float z, float r, float spacing)
{
    return dClear(x, z, r, 0.20f, spacing);
}

static void emitWrackItem(const char* type, float x, float z, float h)
{
    // radius per type (reference _wrackItem) so the occupancy spacing matches
    float r = 0.2f;
    if (strcmp(type, "scanBranch") == 0) r = 0.35f;
    else if (strcmp(type, "conch") == 0) r = 0.10f;
    else if (strcmp(type, "weed") == 0) r = 0.30f;
    else if (strcmp(type, "grass") == 0) r = 0.22f;
    else if (strcmp(type, "twig") == 0) r = 0.25f;
    else if (strcmp(type, "coral") == 0) r = 0.08f;
    else if (strcmp(type, "pumice") == 0) r = 0.06f;
    else if (strcmp(type, "shell") == 0) r = 0.05f;
    else if (strcmp(type, "coconut") == 0) r = 0.12f;
    else if (strcmp(type, "husk") == 0) r = 0.10f;
    else if (strcmp(type, "rope") == 0) r = 0.30f;
    else if (strcmp(type, "float") == 0) r = 0.20f;
    else if (strcmp(type, "litter") == 0) r = 0.15f;
    else if (strcmp(type, "plank") == 0) r = 0.60f;
    else if (strcmp(type, "stone") == 0) r = 0.12f;
    float spacing = (strcmp(type, "weed") == 0 || strcmp(type, "grass") == 0) ? 0.55f : 0.8f;
    if (!wrackClear(x, z, r, spacing)) return;
    float g = islandHeight(twWorldX(x), z);
    Rng& R = *g_dRng;
    if (strcmp(type, "scanBranch") == 0)
    {
        float kind = R.next();
        float len = 0.6f + R.next() * 1.2f;
        float r0 = 0.035f + R.next() * 0.045f;
        float yawRef = std::atan2(0.0f, 1.0f) + (R.next() - 0.5f) * 2.0f;
        emitBranch(g_debrisCast, x, z, yawRef + kPi, len, r0, R, 1 + (int)(R.next() * 2.0f));
        dTake(x, z, 0.3f * (0.6f + 0.5f * len));
        (void)kind;
        g_nWrack++;
    }
    else if (strcmp(type, "twig") == 0)
    {
        float len = 0.3f + R.next() * R.next() * 1.4f;
        float r0 = 0.012f + R.next() * 0.02f * len;
        emitBranch(g_debrisSmall, x, z, R.next() * kTau, len, r0, R, (int)(R.next() * 2.0f));
        dTake(x, z, len * 0.4f);
        g_nWrack++;
    }
    else if (strcmp(type, "coral") == 0)
    {
        float sz = 0.07f + R.next() * 0.12f;
        emitCoral(g_debrisSmall, x, z, sz, R, 0.6f + R.next() * 0.4f);
        dTake(x, z, 0.08f);
        g_nWrack++;
    }
    else if (strcmp(type, "shell") == 0)
    {
        float sz = 0.045f + R.next() * R.next() * 0.10f;
        emitShell(g_debrisSmall, x, z, sz, R, false);
        dTake(x, z, 0.05f);
        g_nWrack++;
    }
    else if (strcmp(type, "conch") == 0)
    {
        float sz = 0.07f + R.next() * 0.055f;
        emitShell(g_debrisSmall, x, z, sz, R, true);
        dTake(x, z, 0.10f);
        g_nWrack++;
    }
    else if (strcmp(type, "pumice") == 0)
    {
        float sz = 0.025f + R.next() * 0.045f;
        emitStone(g_debrisSmall, x, z, sz * 1.25f, sz * 0.80f, sz, R, 0.60f + R.next() * 0.08f, 0.25f, 0,
                  osg::Vec4(1.08f, 1.06f, 1.02f, 1.0f));
        dTake(x, z, sz);
        g_nWrack++;
    }
    else if (strcmp(type, "stone") == 0)
    {
        float sz = 0.05f + R.next() * 0.09f;
        emitStone(g_debrisSmall, x, z, sz * 1.2f, sz * 0.65f, sz, R, 0.3f + R.next() * 0.6f, 0.35f, 0);
        dTake(x, z, sz);
        g_nWrack++;
    }
    else if (strcmp(type, "coconut") == 0)
    {
        emitCoconut(g_debrisCast, x, z, R, 0.4f + R.next() * 0.6f);
        dTake(x, z, 0.12f);
        g_nCoconuts++;
    }
    else if (strcmp(type, "husk") == 0)
    {
        emitHusk(g_debrisSmall, x, z, R);
        dTake(x, z, 0.10f);
        g_nHusks++;
    }
    else if (strcmp(type, "plank") == 0)
    {
        float len = 0.6f + R.next() * 1.4f;
        float wid = 0.10f + R.next() * 0.12f;
        float th = 0.02f + R.next() * 0.015f;
        float paint = R.next() < 0.35f ? 0.2f + R.next() * 0.3f : 0.0f;
        static const float pc[4][3] = { { 0.11f, 0.49f, 0.43f }, { 0.83f, 0.27f, 0.19f },
                                        { 0.26f, 0.54f, 0.74f }, { 0.87f, 0.62f, 0.20f } };
        osg::Vec4 tint(1, 1, 1, 1);
        if (R.next() < 0.35f)
        {
            int ci = (int)(R.next() * 4.0f) % 4;
            tint = osg::Vec4(pc[ci][0], pc[ci][1], pc[ci][2], 1.0f);
        }
        emitPlank(g_debrisCast, x, z, R.next() * kTau, len, wid, th, R, paint, tint);
        dTake(x, z, len * 0.45f);
        g_nPlanks++;
        g_nWrack++;
    }
    else if (strcmp(type, "rope") == 0)
    {
        emitRope(g_debrisSmall, x, z, R, R.next() < 0.3f, osg::Vec4(0.62f, 0.54f, 0.38f, 1.0f));
        dTake(x, z, 0.30f);
        g_nWrack++;
    }
    else if (strcmp(type, "float") == 0)
    {
        emitFloat(g_debrisSmall, x, z, R);
        dTake(x, z, 0.20f);
        g_nWrack++;
    }
    else if (strcmp(type, "litter") == 0)
    {
        if (R.next() < 0.55f)
            emitBottle(g_debrisSmall, x, z, R.next() * kTau, R);
        else
        {
            static const float fc[4][3] = { { 0.85f, 0.22f, 0.14f }, { 0.15f, 0.42f, 0.62f },
                                            { 0.86f, 0.68f, 0.20f }, { 0.16f, 0.56f, 0.48f } };
            int ci = (int)(R.next() * 4.0f) % 4;
            emitPlank(g_debrisSmall, x, z, R.next() * kTau, 0.24f + R.next() * 0.08f, 0.10f, 0.018f, R,
                      0.8f, osg::Vec4(fc[ci][0], fc[ci][1], fc[ci][2], 1.0f));
        }
        dTake(x, z, 0.15f);
        g_nWrack++;
    }
    else if (strcmp(type, "weed") == 0)
    {
        float Rr = 0.16f + R.next() * R.next() * 0.5f;
        float dry = std::min(1.0f, rdSstep(1.2f, 1.9f, g) * 0.7f + 0.25f + R.next() * 0.25f);
        float aspect = 1.2f + R.next() * 0.8f;
        float rot = R.next() * kTau;
        int strands = 1 + (int)(R.next() * 3.0f);
        emitWeedMat(g_debrisSmall, x, z, Rr, dry, aspect, rot, strands, R);
        dTake(x, z, Rr * 1.3f);
        g_nWrackWeed++;
    }
    else if (strcmp(type, "grass") == 0)
    {
        float Rr = 0.10f + R.next() * 0.22f;
        emitWeedMat(g_debrisSmall, x, z, Rr, 0.55f + R.next() * 0.35f, 2.0f, R.next() * kTau, 2, R);
        dTake(x, z, 0.20f);
        g_nWrackWeed++;
    }
    (void)h;
}

static void placeWrack()
{
    Rng& R = *g_dRng;
    RdNoise2D nz(5151u);   // seed + 1
    // 0.5 m grid over the beach band (reference _wrack)
    for (float x = -200.0f; x < 200.0f; x += 0.5f)
    {
        for (float z = -90.0f; z < -25.0f; z += 0.5f)
        {
            float jx = x + (R.next() - 0.5f) * 0.5f;
            float jz = z + (R.next() - 0.5f) * 0.5f;
            float h = refH(jx, jz);
            if (h < 0.3f || h > 2.6f) continue;
            if (refMask(twTerrain::MASK_SAND, jx, jz) < 0.5f) continue;
            float hLine = 1.5f + 0.22f * nz.noise(jx / 19.0f, jz / 19.0f);
            float sl = std::max(0.025f, refSlope(jx, jz, 0.8f));
            float d = std::fabs(h - hLine) / sl;
            float lineK = std::exp(-(d / 0.9f) * (d / 0.9f));
            float hStorm = 2.15f + 0.25f * nz.noise(jx / 31.0f + 7.0f, jz / 31.0f);
            float ds = std::fabs(h - hStorm) / sl;
            float stormK = std::exp(-(ds / 1.6f) * (ds / 1.6f)) * 0.6f;
            float patch = rdSstep(-0.35f, 0.45f, nz.noise(jx / 8.5f, jz / 8.5f + 3.0f));
            float swash = rdSstep(0.35f, 0.6f, h) * rdSstep(1.15f, 0.9f, h);
            float line = lineK * patch;
            float u = R.next();
            if (line < 0.02f && stormK < 0.02f && swash < 0.02f) continue;
            // probabilities per 0.25 m^2 sample (reference _wrack + a little seaweed, which the
            // task asks for even though the reference's P list left it out: the wrack is the
            // natural place for sargassum mats)
            const char* types[15] = { "conch", "scanBranch", "twig", "coral", "pumice", "shell",
                                      "coconut", "husk", "rope", "float", "litter", "plank", "stone",
                                      "weed", "grass" };
            float P[15] = {
                0.004f * (line + stormK * 0.5f),
                0.020f * (line + stormK),
                0.030f * (line + stormK),
                0.022f * (line + stormK * 0.7f) + 0.005f * swash,
                0.007f * (line + stormK * 0.5f),
                0.012f * (line + stormK * 0.5f) + 0.006f * swash,
                0.008f * (line + stormK),
                0.006f * (line + stormK),
                0.003f * (lineK + stormK),
                0.0018f * (lineK + stormK),
                0.0018f * (lineK + stormK),
                0.0012f * (lineK + stormK),
                0.006f * line,
                0.009f * (line + stormK * 0.5f),        // weed (sargassum mat) on the wrack line only
                0.005f * (line + stormK * 0.5f)         // seagrass ribbon
            };
            int ti = -1;
            float acc = 0.0f;
            for (int k = 0; k < 15; ++k)
            {
                acc += P[k];
                if (u < acc) { ti = k; break; }
            }
            if (ti < 0) continue;
            // the wrack sits ~2 m further down the beach than the height bands suggest
            float ddx, ddz;
            refDownhill(jx, jz, ddx, ddz);
            float wx = jx + ddx * 2.0f, wz = jz + ddz * 2.0f;
            float wh = refH(wx, wz);
            if (wh < 0.15f) continue;
            emitWrackItem(types[ti], wx, wz, wh);
        }
    }
}

static void placePalmLitter()
{
    Rng& R = *g_dRng;
    const float vcx = 40.0f, vcz = -118.0f;
    for (size_t pi = 0; pi < g_palms.size(); ++pi)
    {
        float px = -g_palms[pi].base.x(), pz = g_palms[pi].base.y();
        float dv = std::hypot(px - vcx, pz - vcz);
        if (dv > 300.0f) continue;
        float h = refH(px, pz);
        if (h < 0.9f || h > 30.0f) continue;
        float open = std::max(refMask(twTerrain::MASK_SAND, px, pz), refMask(twTerrain::MASK_PATH, px, pz));
        if (dv < 75.0f) open = 1.0f;
        if (open < 0.3f) continue;
        float nearK = dv < 160.0f ? 1.0f : 0.6f;
        float ddx, ddz;
        refDownhill(px, pz, ddx, ddz);
        int nC = (R.next() < 0.45f * nearK) ? 1 + (int)(R.next() * R.next() * 4.0f) : 0;
        for (int k = 0; k < nC; ++k)
        {
            float a = std::atan2(ddz, ddx) + (R.next() - 0.5f) * 2.2f;
            float d = 0.45f + R.next() * 1.8f;
            float x = px + std::cos(a) * d, z = pz + std::sin(a) * d;
            if (!dClear(x, z, 0.12f, 0.15f, 0.9f)) continue;
            emitCoconut(g_debrisCast, x, z, R, R.next() < 0.3f ? R.next() * 0.3f : 0.35f + R.next() * 0.65f);
            dTake(x, z, 0.11f);
            g_nCoconuts++;
        }
        if (R.next() < 0.28f * nearK)
        {
            float a = R.next() * kTau, d = 0.6f + R.next() * 1.5f;
            float x = px + std::cos(a) * d, z = pz + std::sin(a) * d;
            if (dClear(x, z, 0.10f, 0.15f, 0.8f))
            {
                emitHusk(g_debrisSmall, x, z, R);
                dTake(x, z, 0.10f);
                g_nHusks++;
            }
        }
        int nF = (R.next() < 0.40f * nearK * nearK) ? 1 + (int)(R.next() * 1.5f) : 0;
        for (int k = 0; k < nF; ++k)
        {
            float a = R.next() * kTau;
            float len = 2.4f + R.next() * 1.6f;
            float bx = px + std::cos(a) * 0.5f, bz = pz + std::sin(a) * 0.5f;
            // reference: yaw = -a + jitter about local +x; local direction angle = pi - a
            float yawLocal = kPi - a + (R.next() - 0.5f) * 0.4f;
            bool ok = true;
            for (int q = 0; q < 3; ++q)
            {
                float t = q == 0 ? 0.3f : (q == 1 ? 0.6f : 0.95f);
                float x = bx + std::cos(a) * len * t, z = bz + std::sin(a) * len * t;
                if (pathDist(x, z) < 0.4f || !occFree(x, z, 0.15f, 1.0f)) { ok = false; break; }
                for (size_t ri = 0; ri < g_rocks.size(); ++ri)
                    if (std::hypot(x - g_rocks[ri].rx, z - g_rocks[ri].rz) < g_rocks[ri].size * 0.8f + 0.2f) { ok = false; break; }
                if (!ok) break;
            }
            if (!ok) continue;
            emitFrond(g_debrisSmall, bx, bz, yawLocal, len, R, 0.35f + R.next() * 0.65f);
            occAdd(bx, bz, len * 0.45f);
            g_nFronds++;
        }
    }
}

static void placeCoves()
{
    Rng& R = *g_dRng;
    RdNoise2D nz(5151u);
    const float vcx = 40.0f, vcz = -118.0f;
    for (float z = -200.0f; z < 330.0f; z += 1.2f)
    {
        for (float x = -520.0f; x < 520.0f; x += 1.2f)
        {
            float dv = std::hypot(x - vcx, z - vcz);
            float jx = x + (R.next() - 0.5f) * 1.2f;
            float jz = z + (R.next() - 0.5f) * 1.2f;
            if (dv > 320.0f) continue;
            float h = refH(jx, jz);
            if (h < -0.35f || h > 2.6f) continue;
            float sand = refMask(twTerrain::MASK_SAND, jx, jz);
            if (sand > 0.65f) continue;
            float rk = rockProxy(jx, jz, h, 0.0f, sand);
            if (rk < 0.3f) continue;
            float sl = refSlope(jx, jz, 0.8f);
            if (sl > 0.55f) continue;
            float nearK = dv < 260.0f ? 1.0f : 0.3f;
            float cl = rdSstep(-0.1f, 0.5f, nz.noise(jx / 7.0f, jz / 7.0f + 11.0f));
            float p = 0.20f * cl * nearK * rdSstep(0.3f, 0.6f, rk) * (1.0f - sl);
            if (R.next() > p) continue;
            float sz = 0.10f + R.next() * R.next() * 0.34f;
            if (!dClear(jx, jz, sz * 1.1f, 0.20f, 0.9f)) continue;
            bool cast = sz >= 0.20f;
            float pal = 0.05f + R.next() * 0.45f;
            if (cast)
                emitStone(g_debrisCast, jx, jz, sz * (1.0f + R.next() * 0.5f), sz * 0.62f, sz, R, pal, 0.30f, 0);
            else
                emitStone(g_debrisSmall, jx, jz, sz * (1.0f + R.next() * 0.5f), sz * 0.62f, sz, R, pal, 0.30f, 0);
            dTake(jx, jz, sz);
            g_nCoves++;
            if (g_nCoves >= 240) return;
        }
    }
}

static void placePebbles()
{
    Rng& R = *g_dRng;
    // camera-following in the reference; the port keeps a static field along the wrack band and
    // around the bay-end / shore rocks (the views whose foreground is the beach).
    for (float x = -190.0f; x < 190.0f; x += 0.85f)
    {
        for (float z = -92.0f; z < -35.0f; z += 0.85f)
        {
            float jx = x + (R.next() - 0.5f) * 0.85f;
            float jz = z + (R.next() - 0.5f) * 0.85f;
            float h = refH(jx, jz);
            if (h < 0.35f || h > 2.9f) continue;
            float sand = refMask(twTerrain::MASK_SAND, jx, jz);
            if (sand < 0.45f) continue;
            float band = rdSstep(1.05f, 1.35f, h) * rdSstep(2.3f, 1.8f, h) * rdSstep(0.4f, 0.7f, sand);
            float swash = rdSstep(0.3f, 0.6f, h) * rdSstep(1.2f, 0.95f, h) * sand;
            float p = 0.085f * band + 0.025f * swash + 0.008f * sand;
            if (R.next() > p) continue;
            if (!occFree(jx, jz, 0.06f, 1.0f)) continue;
            float sz = 0.018f + R.next() * R.next() * 0.055f;
            emitStone(g_pebbleMesh, jx, jz, sz * 1.35f, sz * 0.72f, sz, R, 0.25f + R.next() * 0.65f, 0.25f, 0);
            occAdd(jx, jz, 0.07f);
            g_nPebbles++;
            if (g_nPebbles >= 400) break;
        }
        if (g_nPebbles >= 400) break;
    }
    // a cluster of pebbles / cobbles around the bay-end boulders
    for (size_t i = 0; i < g_rocks.size() && g_nPebbles < 480; ++i)
    {
        const RockInst& r = g_rocks[i];
        if (r.rx < -210.0f || r.rx > 210.0f || r.rz < -95.0f || r.rz > 45.0f || r.size < 0.6f) continue;
        int n = 3 + (int)(R.next() * 4.0f);
        for (int k = 0; k < n && g_nPebbles < 480; ++k)
        {
            float a = R.next() * kTau, d = r.size * (0.9f + R.next() * 1.6f);
            float px = r.rx + std::cos(a) * d, pz = r.rz + std::sin(a) * d;
            float h = refH(px, pz);
            if (h < -0.6f || h > 3.5f) continue;
            float sz = 0.02f + R.next() * R.next() * 0.06f;
            emitStone(g_pebbleMesh, px, pz, sz * 1.3f, sz * 0.75f, sz, R, 0.05f + R.next() * 0.4f, 0.30f, 0);
            g_nPebbles++;
        }
    }
}

static osg::ref_ptr<osg::Node> g_rockNode, g_debrisCastNode, g_debrisSmallNode, g_pebbleNode, g_propNode;
static osg::Node* makeGroupedGeode(const char* name, osg::Geometry* geom, osg::StateSet* ss);
static osg::StateSet* makeDebrisStateSet();
static void pfbUpdate(const osg::Vec3& eye);

// ============================================================================ props (Wave 7)
// The reference's -View swashAbove foreground is not driftwood: it is three beached narrow craft
// (long pointed hulls, one green and upturned), an oar lying beside the red one, and two washed-up
// floats in the right foreground (Props.js rowboat/oar + DebrisShapes.floatBuoy; the reference's
// DebrisPlacement._boatsAndYards puts beached skiffs on the upper beach). The reference source has
// no surfboard emitter, so the hulls here are combined board/skiff bodies -- long, narrow, pointed
// at both ends, with a deck stripe, rail stripe, dark antifouling bottom and tail fins/skegs -- and
// a two-part paddle (varnished shaft + red blade). Anchors are inverse-projected at run time from
// the reference still's pixels through the reference swashAbove camera onto the port terrain
// (invRefRay), so they land in the same screen positions regardless of the terrain height.
static inline osg::Vec4 srgbLin4(float r, float g, float b)
{
    auto f = [](float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); };
    return osg::Vec4(f(r), f(g), f(b), 1.0f);
}

// Reference swashAbove camera (DebugViews.js): p [46.08, 23.35, -53.27], yaw 1.87, pitch -0.57,
// vertical fov 62 deg, 2560x1267 (ref stills). Pixel -> reference (x, z) on the terrain.
static bool invRefRay(float px, float py, float& rx, float& rz, float& gy)
{
    const float camX = 46.08f, camY = 23.35f, camZ = -53.27f;
    const float yaw = 1.87f, pitch = -0.57f;
    const float tanY = 0.60086f, tanX = tanY * 2560.0f / 1267.0f;
    const float cp = std::cos(pitch), sp = std::sin(pitch);
    osg::Vec3 f(-std::sin(yaw) * cp, sp, -std::cos(yaw) * cp);   // ref frame: x east, y up, z south
    osg::Vec3 r(-f.z(), 0.0f, f.x()); r.normalize();
    osg::Vec3 u = r ^ f;
    const float nx = px / 2560.0f * 2.0f - 1.0f, ny = 1.0f - py / 1267.0f * 2.0f;
    osg::Vec3 d = f + r * (nx * tanX) + u * (ny * tanY);
    float t = 4.0f, tPrev = t;
    for (; t < 160.0f; t += 0.15f)
    {
        if (camY + d.y() * t <= refH(camX + d.x() * t, camZ + d.z() * t)) break;
        tPrev = t;
    }
    if (t >= 160.0f) return false;
    float lo = tPrev, hi = t;
    for (int k = 0; k < 12; ++k)
    {
        const float m = 0.5f * (lo + hi);
        if (camY + d.y() * m <= refH(camX + d.x() * m, camZ + d.z() * m)) hi = m;
        else lo = m;
    }
    const float tm = 0.5f * (lo + hi);
    rx = camX + d.x() * tm; rz = camZ + d.z() * tm; gy = refH(rx, rz);
    return true;
}

// thin fin / skeg: a swept triangle with thickness, base centre `bc`, extending along `up`
static void emitFin(RdMesh& m, const osg::Vec3& bc, const osg::Vec3& dir, const osg::Vec3& perp,
                    const osg::Vec3& up, float chord, float height, float sweep, float thick,
                    const osg::Vec3& tint, float seed)
{
    const osg::Vec3 bf = bc + dir * (chord * 0.5f);
    const osg::Vec3 bb = bc - dir * (chord * 0.5f);
    const osg::Vec3 tp = bc - dir * sweep + up * height;
    const osg::Vec3 off = perp * (thick * 0.5f);
    const int i0 = (int)m.P->size();
    for (int side = -1; side <= 1; side += 2)
    {
        const osg::Vec3 n = perp * (float)side;
        const osg::Vec3 o = off * (float)side;
        osg::Vec3 P[3] = { bf + o, bb + o, tp + o };
        for (int k = 0; k < 3; ++k)
            m.add(P[k], n, osg::Vec4(tint.x(), tint.y(), tint.z(), 1.0f),
                  osg::Vec4(0.0f, 0.0f, 3.0f, 0.0f), osg::Vec4(seed, chord, 0.0f, 0.0f));
    }
    m.tri(i0, i0 + 1, i0 + 2);
    m.tri(i0 + 3, i0 + 5, i0 + 4);
}

// long narrow board / skiff hull: pointed ends, deck stripe + rail stripe (shader), dark bottom,
// tail fins under the hull (or on top of the upturned green hull so the skegs read from above).
// yawLocal is the local-frame axis: local = (-ref x, ref z, up).
static void emitBoard(RdMesh& m, float rx, float rz, float yawLocal, float len, float wid, float th,
                      const osg::Vec4& hull, int style, float seed, Rng& rng, float roll, bool finsUp)
{
    const int NS = 18, NR = 13;
    static const float RV[NR] = { 0.0f, 0.07f, 0.15f, 0.235f, 0.34f, 0.43f, 0.50f,
                                  0.57f, 0.66f, 0.765f, 0.85f, 0.93f, 1.0f };
    static const float RA[NR] = { 0.0f, 0.42f, 0.76f, 0.98f, 1.0f, 0.80f, 0.0f,
                                  -0.80f, -1.0f, -0.98f, -0.76f, -0.42f, 0.0f };
    static const float RZ[NR] = { 1.0f, 0.94f, 0.72f, 0.30f, -0.30f, -0.80f, -1.0f,
                                  -0.80f, -0.30f, 0.30f, 0.72f, 0.94f, 1.0f };
    osg::Vec3 c(twWorldX(rx), rz, 0.0f);
    osg::Vec3 dir(std::cos(yawLocal), std::sin(yawLocal), 0.0f);
    osg::Vec3 perp(-dir.y(), dir.x(), 0.0f);
    osg::Vec3 Z(0, 0, 1);
    const float cr = std::cos(roll), sr = std::sin(roll);
    std::vector<osg::Vec3> P((NS + 1) * NR);
    std::vector<float> zBase(NS + 1), halfW(NS + 1), halfT(NS + 1);
    for (int i = 0; i <= NS; ++i)
    {
        const float s = (float)i / NS - 0.5f;
        const float sn = std::max(0.0f, std::sin(kPi * (s + 0.5f)));
        const float w = std::max(0.007f, wid * 0.5f * std::pow(sn, 0.55f));
        const float h = std::max(0.010f, th * 0.5f * (0.30f + 0.70f * std::pow(sn, 0.40f)));
        halfW[i] = w; halfT[i] = h;
        const osg::Vec3 sc = c + dir * (s * len);
        const float gy = islandHeight(sc.x(), sc.y());
        zBase[i] = gy + 0.035f + 0.075f * (4.0f * s * s);   // sits on the sand, ends lift (rocker)
        for (int j = 0; j < NR; ++j)
        {
            const float ax = RA[j] * w, hz = RZ[j] * h;
            const float a2 = ax * cr - hz * sr;
            const float z2 = ax * sr + hz * cr;
            P[i * NR + j] = osg::Vec3(sc.x() + perp.x() * a2, sc.y() + perp.y() * a2, zBase[i] + z2);
        }
    }
    const int base = (int)m.P->size();
    for (int i = 0; i <= NS; ++i)
    {
        const float u = ((float)i / NS) * len;   // arc along the hull (m)
        for (int j = 0; j < NR; ++j)
        {
            const osg::Vec3& p = P[i * NR + j];
            const osg::Vec3 dA = P[std::min(NS, i + 1) * NR + j] - P[std::max(0, i - 1) * NR + j];
            const int jm = (j == 0) ? 1 : j - 1;
            const int jp = (j == NR - 1) ? NR - 2 : j + 1;
            const osg::Vec3 dR = P[i * NR + jp] - P[i * NR + jm];
            osg::Vec3 n = dA ^ dR;
            if (n.length2() < 1e-12f) n = Z;
            n.normalize();
            const float ao = contactAo(p, n);
            m.add(p, n, osg::Vec4(hull.x(), hull.y(), hull.z(), ao),
                  osg::Vec4(u, RV[j], 0.0f, 0.0f), osg::Vec4(seed, len, (float)style, 0.0f));
        }
    }
    for (int i = 0; i < NS; ++i)
        for (int j = 0; j < NR - 1; ++j)
        {
            const int a = base + i * NR + j, b = base + i * NR + j + 1;
            const int cc = base + (i + 1) * NR + j, d = base + (i + 1) * NR + j + 1;
            m.tri(a, cc, d);
            m.tri(a, d, b);
        }
    // three tail fins / skegs: centre + two side
    static const float FS[3] = { -0.33f, -0.39f, -0.39f };
    static const float FA[3] = { 0.0f, 0.34f, -0.34f };
    const osg::Vec4 finC = srgbLin4(0.055f, 0.06f, 0.07f);
    const osg::Vec3 finTint(finC.x(), finC.y(), finC.z());
    const float upSgn = finsUp ? 1.0f : -1.0f;
    for (int k = 0; k < 3; ++k)
    {
        const int i = std::max(0, std::min(NS, (int)std::floor((FS[k] + 0.5f) * NS + 0.5f)));
        const float s = FS[k];
        const osg::Vec3 bc = c + dir * (s * len) + perp * (FA[k] * halfW[i] * 0.85f)
                           + Z * (zBase[i] + upSgn * halfT[i] * (k == 0 ? 0.55f : 0.36f));
        emitFin(m, bc, dir, perp, Z * upSgn, k == 0 ? 0.30f : 0.22f, k == 0 ? 0.110f : 0.080f,
                0.09f, 0.014f, finTint, seed + 0.13f * (float)(k + 1));
    }
    (void)rng;
}

// oar / paddle: varnished shaft (tube) + red painted blade lying on the sand. Grip at reference
// pixel (gx,gz), blade tip at (tx,tz) (inverse-projected). Local = (-ref x, ref z, up).
static void emitPaddle(RdMesh& m, float gx, float gz, float tx, float tz, float seed)
{
    const osg::Vec3 G(twWorldX(gx), gz, 0.0f), T(twWorldX(tx), tz, 0.0f);
    osg::Vec3 d = T - G;
    const float L = d.length();
    if (L < 0.5f) return;
    d /= L;
    const osg::Vec3 perp(-d.y(), d.x(), 0.0f);
    const osg::Vec3 Z(0, 0, 1);
    const float bladeLen = std::min(0.64f, L * 0.30f);
    const float shaftLen = L - bladeLen;
    // ---- shaft: slightly bowed on the sand, thicker at the grip
    {
        std::vector<osg::Vec3> pts;
        std::vector<float> rad;
        const int n = 7;
        for (int i = 0; i <= n; ++i)
        {
            const float t = (float)i / n;
            osg::Vec3 p = G + d * (t * (shaftLen + 0.04f)) + perp * (0.02f * std::sin(kPi * t));
            p.z() = islandHeight(p.x(), p.y()) + 0.030f + 0.012f * std::sin(kPi * t);
            pts.push_back(p);
            rad.push_back(0.019f + 0.006f * std::sin(kPi * t));
        }
        emitTube(m, pts, rad, 6, 1, 0.0f, seed, srgbLin4(0.30f, 0.20f, 0.11f), 0.0f, true, true);
    }
    // ---- blade: flat rounded lens from the shaft end to the tip
    {
        const osg::Vec3 bs = G + d * shaftLen;
        const int NU = 8, NV = 5;
        std::vector<osg::Vec3> top((NU + 1) * NV), bot((NU + 1) * NV);
        std::vector<osg::Vec3> nTop((NU + 1) * NV), nBot((NU + 1) * NV);
        for (int i = 0; i <= NU; ++i)
        {
            const float t = (float)i / NU;
            const float hw = 0.085f * std::pow(std::max(0.0f, std::sin(kPi * (0.08f + 0.84f * t))), 0.55f) + 0.012f;
            osg::Vec3 p = bs + d * (t * bladeLen);
            const float gy = islandHeight(p.x(), p.y());
            const float zc = gy + 0.036f + 0.010f * std::sin(kPi * t);
            for (int j = 0; j < NV; ++j)
            {
                const float a = -1.0f + 2.0f * (float)j / (NV - 1);
                const float thk = 0.011f * std::sqrt(std::max(0.0f, 1.0f - a * a));
                osg::Vec3 q = p + perp * (a * hw);
                top[i * NV + j] = osg::Vec3(q.x(), q.y(), zc + 0.012f + thk);
                bot[i * NV + j] = osg::Vec3(q.x(), q.y(), zc + 0.012f - thk);
                osg::Vec3 nt = Z * 0.88f + perp * (a * 0.48f); nt.normalize();
                osg::Vec3 nb = Z * -0.88f + perp * (a * 0.48f); nb.normalize();
                nTop[i * NV + j] = nt; nBot[i * NV + j] = nb;
            }
        }
        const osg::Vec4 tint = srgbLin4(0.66f, 0.16f, 0.10f);
        const int base = (int)m.P->size();
        for (int s = 0; s < 2; ++s)
        {
            const std::vector<osg::Vec3>& P = s == 0 ? top : bot;
            const std::vector<osg::Vec3>& N = s == 0 ? nTop : nBot;
            for (int i = 0; i <= NU; ++i)
                for (int j = 0; j < NV; ++j)
                {
                    const float a = -1.0f + 2.0f * (float)j / (NV - 1);
                    const float ao = contactAo(P[i * NV + j], N[i * NV + j]);
                    m.add(P[i * NV + j], N[i * NV + j], osg::Vec4(tint.x(), tint.y(), tint.z(), ao),
                          osg::Vec4((float)i / NU * bladeLen, 0.5f + 0.5f * a, 1.0f, 1.0f),
                          osg::Vec4(seed, bladeLen, 1.0f, 0.0f));
                }
        }
        for (int s = 0; s < 2; ++s)
        {
            const int off = base + s * (NU + 1) * NV;
            for (int i = 0; i < NU; ++i)
                for (int j = 0; j < NV - 1; ++j)
                {
                    const int a = off + i * NV + j, b = off + i * NV + j + 1;
                    const int cc = off + (i + 1) * NV + j, dd = off + (i + 1) * NV + j + 1;
                    if (s == 0) { m.tri(a, cc, dd); m.tri(a, dd, b); }
                    else { m.tri(a, dd, cc); m.tri(a, b, dd); }
                }
        }
    }
}

// washed-up striped float (egg float): kind 2 on the prop material. `col` is linear base colour.
static void emitPropFloat(RdMesh& m, float rx, float rz, float s, const osg::Vec4& col, int style, float seed)
{
    const float g = islandHeight(twWorldX(rx), rz);
    emitBlob(m, osg::Vec3(twWorldX(rx), rz, g + s * 0.78f), s * 1.28f, s * 0.96f, s * 0.90f,
             seed * 5.0f, 0.22f + 0.2f * seed, 1, 2, 0.0f, seed, style, col);
}

// orange trawl-ring / rope loop lying on the sand (the reference's small orange ring in the
// swashAbove foreground): a closed tube loop, striped by the float branch (kind 2, param 2).
static void emitPropRing(RdMesh& m, float rx, float rz, float R, float tube, const osg::Vec4& col,
                         int style, float seed)
{
    const float g = islandHeight(twWorldX(rx), rz);
    std::vector<osg::Vec3> pts;
    std::vector<float> rad;
    const int n = 18;
    const float yaw = seed * 5.0f;
    for (int i = 0; i <= n; ++i)
    {
        const float a = (float)i / n * kTau;
        const float ca = std::cos(a), sa = std::sin(a);
        const float lx = ca * R, ly = sa * R * 0.82f;
        osg::Vec3 p(twWorldX(rx) + lx * std::cos(yaw) - ly * std::sin(yaw),
                    rz + lx * std::sin(yaw) + ly * std::cos(yaw), 0.0f);
        p.z() = g + 0.035f + 0.010f * std::sin(a * 2.0f + yaw);
        pts.push_back(p);
        rad.push_back(tube);
    }
    emitTube(m, pts, rad, 6, 2, 2.0f, seed, col, 0.0f, false, false);
}

static void placeProps()
{
    // pixel anchors in the reference swashAbove still (2560x1267)
    struct BSpec { float p0x, p0y, p1x, p1y, wid, th; int style; float r, g, b; float roll; int finsUp; };
    static const BSpec BS[3] = {
        // rust-red board (left), navy board (upper), dark-green upturned hull (long, lower right)
        { 1593.0f, 848.0f, 1728.0f, 826.0f, 0.88f, 0.320f, 0, 0.42f, 0.15f, 0.10f, -0.12f, 0 },
        { 1690.0f, 790.0f, 1808.0f, 777.0f, 0.86f, 0.300f, 1, 0.11f, 0.14f, 0.24f, 0.10f, 0 },
        { 1806.0f, 1018.0f, 1996.0f, 1092.0f, 0.95f, 0.340f, 2, 0.09f, 0.24f, 0.17f, 0.14f, 1 },
    };
    for (int bi = 0; bi < 3; ++bi)
    {
        const BSpec& b = BS[bi];
        float r0x, r0z, g0, r1x, r1z, g1;
        if (!invRefRay(b.p0x, b.p0y, r0x, r0z, g0) || !invRefRay(b.p1x, b.p1y, r1x, r1z, g1)) continue;
        const float cxR = 0.5f * (r0x + r1x), czR = 0.5f * (r0z + r1z);
        const float dx = r1x - r0x, dz = r1z - r0z;
        const float len = std::hypot(dx, dz) + 0.12f;
        const float yawRef = std::atan2(dx, dz);
        const float yawL = std::atan2(std::cos(yawRef), -std::sin(yawRef));
        const osg::Vec4 hull = srgbLin4(b.r, b.g, b.b);
        emitBoard(g_propMesh, cxR, czR, yawL, len, b.wid, b.th, hull, b.style,
                  0.13f + 0.31f * (float)bi, *g_dRng, b.roll, b.finsUp != 0);
        // low step-over collider along the hull (reference beached skiff: 0.72 x 0.45 x 2.0)
        const float gl = islandHeight(twWorldX(cxR), czR);
        twColliders::addBoxR(cxR, czR, yawRef, gl + 0.07f, b.wid * 0.5f, len * 0.5f, 0.09f,
                             false, true, "board");
    }
    // oar beside the red board: thin grip at upper-left, red blade at lower-right
    {
        float gx, gz, gg, tx, tz, tg;
        if (invRefRay(1590.0f, 857.0f, gx, gz, gg) && invRefRay(1682.0f, 913.0f, tx, tz, tg))
            emitPaddle(g_propMesh, gx, gz, tx, tz, 0.27f);
    }
    // lower-right foreground of the reference still: an orange trawl ring (a small ring on the
    // sand, 20x18 px at 2560) plus two small washed-up floats in the wrack near the frame edge
    {
        float fx, fz, fg;
        if (invRefRay(2214.0f, 1112.0f, fx, fz, fg))
            emitPropRing(g_propMesh, fx, fz, 0.175f, 0.030f, srgbLin4(0.93f, 0.40f, 0.12f), 0, 0.41f);
        emitPropFloat(g_propMesh, 33.0f, -67.2f, 0.115f, srgbLin4(0.92f, 0.44f, 0.14f), 0, 0.79f);
        emitPropFloat(g_propMesh, 34.4f, -68.6f, 0.100f, srgbLin4(0.74f, 0.16f, 0.10f), 1, 0.55f);
    }
}

// ============================================================================ camera-following pebble field
// Reference debris/PebbleField.js: a 4 m cell grid around the camera, each cell holding a patch of
// pebbles / cobbles / shell & coral chips whose density comes from the ground (wrack band > swash >
// dry sand > rocky coves), with hash-stable world positions so the field does not swim when the
// camera moves. The reference evaluates the field in the vertex shader from a per-cell instance
// list; the port keeps a per-cell CPU cache of pebble descriptors and rebuilds one dynamic vertex
// buffer only when the camera has moved > 1.2 m (0 work in a still), then draws it with the shared
// debris material. Small stones / chips fade out at 8-15 m, cobbles at 15-24 m; nothing is drawn
// from more than 24 m above the ground.
struct PebField
{
    struct Peb { float lx, lz, gy, r, pal, seed; unsigned char kind, pad; };
    std::unordered_map<long long, std::vector<Peb> > cells;
    osg::ref_ptr<osg::Vec3Array> pos, nrm;
    osg::ref_ptr<osg::Vec4Array> col;
    osg::ref_ptr<osg::Vec4Array> uv0, uv1;
    osg::ref_ptr<osg::DrawElementsUInt> idx;
    osg::ref_ptr<osg::Geometry> geo;
    osg::ref_ptr<osg::Node> node;
    float ax, az;
    bool built, active;
    int count;
    PebField() : ax(1e9f), az(1e9f), built(false), active(false), count(0) {}
};
static PebField g_pfb;
static bool g_pfbLogged = false;
static const int kPfbMax = 1300;
static const float kPfbCell = 4.0f;

static inline unsigned int pfbHash(unsigned int a, unsigned int b, unsigned int c)
{
    unsigned int h = a * 374761393u + b * 668265263u + c * 2147483647u + 0x9e3779b9u;
    h ^= h >> 13; h *= 1274126177u; h ^= h >> 16;
    return h;
}
static inline float pfbRnd(unsigned int& s)
{
    s = s * 1664525u + 1013904223u;
    return (float)((s >> 8) & 0xffffffu) * (1.0f / 16777216.0f);
}
static const std::vector<PebField::Peb>& pfbCell(int ci, int cj)
{
    const long long key = ((long long)(unsigned int)ci << 32) | (unsigned long long)(unsigned int)cj;
    std::unordered_map<long long, std::vector<PebField::Peb> >::iterator it = g_pfb.cells.find(key);
    if (it != g_pfb.cells.end()) return it->second;
    std::vector<PebField::Peb>& out = g_pfb.cells[key];
    unsigned int s = pfbHash((unsigned int)ci, (unsigned int)cj, 77u);
    for (int k = 0; k < 12; ++k)
    {
        const float jx = 0.22f + pfbRnd(s) * 3.56f, jz = 0.22f + pfbRnd(s) * 3.56f;
        const float rx = (float)ci * kPfbCell + jx, rz = (float)cj * kPfbCell + jz;
        const float h = refH(rx, rz);
        if (h < -0.25f || h > 3.3f) { for (int q = 0; q < 4; ++q) pfbRnd(s); continue; }
        const float sand = refMask(twTerrain::MASK_SAND, rx, rz);
        const float wrack = rdSstep(1.05f, 1.35f, h) * rdSstep(2.35f, 1.90f, h) * rdSstep(0.35f, 0.65f, sand);
        const float swash = rdSstep(0.30f, 0.60f, h) * rdSstep(1.30f, 0.98f, h) * rdSstep(0.45f, 0.70f, sand);
        const float dry = rdSstep(0.35f, 0.55f, sand) * rdSstep(0.30f, 0.55f, h) * rdSstep(3.2f, 2.3f, h);
        float p = 0.60f * wrack + 0.42f * swash + 0.15f * dry;
        if (p < 0.02f && sand < 0.6f)
        {
            const float rk = rockProxy(rx, rz, h, 0.0f, sand);
            p = 0.52f * rdSstep(0.60f, 0.30f, sand) * rdSstep(0.28f, 0.48f, rk)
                * rdSstep(-0.25f, 0.20f, h) * rdSstep(2.6f, 1.9f, h);
        }
        const float u = pfbRnd(s);        // accept
        const float u2 = pfbRnd(s);       // type
        const float u3 = pfbRnd(s);       // size
        const float u4 = pfbRnd(s);       // palette
        const float u5 = pfbRnd(s);       // seed
        const float u6 = pfbRnd(s);       // kind variant
        if (u > p) continue;
        PebField::Peb pb;
        pb.lx = -rx; pb.lz = rz; pb.gy = h; pb.seed = u5;
        // mostly small dark basalt/grey pebbles; a few cobbles; a thinner scatter of shell grit (the
        // reference's wrack-band grit is mostly dark stone with a few pale shell chips)
        if (u2 < 0.66f)
        {
            pb.kind = 0;
            pb.r = 0.009f + 0.018f * u3 * u3;
            pb.pal = 0.10f + 0.45f * u4;
        }
        else if (u2 < 0.84f)
        {
            pb.kind = 0;
            pb.r = 0.028f + 0.034f * u3;
            pb.pal = 0.08f + 0.42f * u4;
        }
        else if (u6 < 0.55f)
        {
            pb.kind = 3;                  // shell / coral grit chip
            pb.r = 0.010f + 0.012f * u3;
            pb.pal = u4 * 0.95f;
        }
        else
        {
            pb.kind = 0;                  // flat stone chip
            pb.r = 0.010f + 0.014f * u3;
            pb.pal = 0.10f + 0.45f * u4;
        }
        out.push_back(pb);
    }
    return out;
}

static void pfbEmit(const PebField::Peb& pb, float fade)
{
    const Ico& ico = g_ico[0];
    const float r = pb.r * fade;
    float sx, sy, sz, tilt;
    const bool chip = pb.kind == 3 || (pb.kind == 0 && pb.r < 0.016f);
    if (pb.kind == 3)
    {
        sx = r * 1.10f; sy = r * 0.92f; sz = r * 0.34f; tilt = 0.15f;
    }
    else if (pb.r > 0.031f)
    {
        sx = r * 1.38f; sy = r * 0.98f; sz = r * 0.60f; tilt = 0.30f;
    }
    else
    {
        sx = r * 1.28f; sy = r * 0.96f; sz = r * 0.55f; tilt = 0.36f;
    }
    const float yaw = pb.seed * kTau;
    const float cy = std::cos(yaw), syw = std::sin(yaw);
    const float ct = std::cos(tilt), st = std::sin(tilt);
    const float cz = pb.gy + (chip ? 0.42f : 0.36f) * sz;
    const float ao = 0.80f + 0.18f * pb.seed;
    const int base = (int)g_pfb.pos->size();
    for (size_t i = 0; i < ico.v.size(); ++i)
    {
        const osg::Vec3& l = ico.v[i];
        const float y2 = l.y() * ct - l.z() * st;
        const float z2 = l.y() * st + l.z() * ct;
        const osg::Vec3 p(l.x() * cy - y2 * syw, l.x() * syw + y2 * cy, z2);
        g_pfb.pos->push_back(osg::Vec3(pb.lx + p.x() * sx, pb.lz + p.y() * sy, cz + p.z() * sz));
        osg::Vec3 nl(l.x() / sx, y2 / sy, z2 / sz);
        osg::Vec3 nw(nl.x() * cy - nl.y() * syw, nl.x() * syw + nl.y() * cy, nl.z());
        nw.normalize();
        g_pfb.nrm->push_back(nw);
        g_pfb.col->push_back(osg::Vec4(1.0f, 1.0f, 1.0f, ao));
        const float uu = std::atan2(y2, l.x()) / kTau + 0.5f;
        const float vv = std::acos(rdClamp(z2, -1.0f, 1.0f)) / kPi;
        g_pfb.uv0->push_back(osg::Vec4(uu, vv, (float)pb.kind, pb.pal));
        g_pfb.uv1->push_back(osg::Vec4(pb.seed, std::max(sx, std::max(sy, sz)), 0.0f, 0.0f));
    }
    for (size_t t = 0; t < ico.f.size(); ++t)
        g_pfb.idx->push_back((unsigned int)(base + ico.f[t]));
}

static void buildPebbleField()
{
    ensureIco();
    g_pfb.pos = new osg::Vec3Array; g_pfb.nrm = new osg::Vec3Array;
    g_pfb.col = new osg::Vec4Array;
    g_pfb.uv0 = new osg::Vec4Array; g_pfb.uv1 = new osg::Vec4Array;
    g_pfb.idx = new osg::DrawElementsUInt(GL_TRIANGLES);
    g_pfb.pos->reserve(kPfbMax * 12); g_pfb.nrm->reserve(kPfbMax * 12);
    g_pfb.col->reserve(kPfbMax * 12);
    g_pfb.uv0->reserve(kPfbMax * 12); g_pfb.uv1->reserve(kPfbMax * 12);
    g_pfb.idx->reserve(kPfbMax * 60);
    g_pfb.pos->setDataVariance(osg::Object::DYNAMIC);
    g_pfb.nrm->setDataVariance(osg::Object::DYNAMIC);
    g_pfb.col->setDataVariance(osg::Object::DYNAMIC);
    g_pfb.uv0->setDataVariance(osg::Object::DYNAMIC);
    g_pfb.uv1->setDataVariance(osg::Object::DYNAMIC);
    g_pfb.geo = new osg::Geometry;
    g_pfb.geo->setName("Tidewater_PebbleField_geo");
    g_pfb.geo->setUseDisplayList(false);
    // Wave 15 GL_OUT_OF_MEMORY fix: this is the only geometry in the app that combined a DYNAMIC
    // vertex/index array with vertex-buffer objects. Every draw of it -- 4 per --shot frame, main
    // camera + normal-depth + scene-copy + shadow cameras, and 2 per interactive frame -- raised
    // GL_OUT_OF_MEMORY inside Geometry::drawImplementation (the EBO/VBO re-spec path), which OSG
    // reported as "after RenderBin::draw(..)" twice per frame. The other dynamic meshes in the app
    // (birds, boat wake) draw client-side; the pebble field is tiny (<= 1300 * 12 verts), so it uses
    // the same client-array path and no longer allocates/re-specifies a GPU buffer at draw time.
    g_pfb.geo->setUseVertexBufferObjects(false);
    g_pfb.geo->setVertexArray(g_pfb.pos.get());
    g_pfb.geo->setNormalArray(g_pfb.nrm.get(), osg::Array::BIND_PER_VERTEX);
    g_pfb.geo->setColorArray(g_pfb.col.get(), osg::Array::BIND_PER_VERTEX);
    g_pfb.geo->setTexCoordArray(0, g_pfb.uv0.get());
    g_pfb.geo->setTexCoordArray(1, g_pfb.uv1.get());
    g_pfb.geo->addPrimitiveSet(g_pfb.idx.get());
    g_pfb.geo->setDataVariance(osg::Object::DYNAMIC);
    g_pfb.count = 0;
    g_pfb.built = false;
    g_pfb.ax = 1e9f; g_pfb.az = 1e9f;
    // node with the shared debris material (stone / shell kinds)
    osg::StateSet* ss = makeDebrisStateSet();
    g_pfb.node = makeGroupedGeode("Tidewater_PebbleField", g_pfb.geo.get(), ss);
    g_pebbleNode = g_pfb.node;
}

static void pfbUpdate(const osg::Vec3& eye)
{
    if (!g_pfb.built && !g_pfb.node.valid()) return;
    const float ex = eye.x(), ez = eye.y(), camH = eye.z();
    if (camH - islandHeight(ex, ez) > 24.0f)
    {
        if (g_pfb.count > 0 || g_pfb.active)
        {
            g_pfb.count = 0; g_pfb.active = false;
            g_pfb.pos->clear(); g_pfb.nrm->clear(); g_pfb.col->clear();
            g_pfb.uv0->clear(); g_pfb.uv1->clear(); g_pfb.idx->clear();
            g_pfb.pos->dirty(); g_pfb.nrm->dirty(); g_pfb.col->dirty();
            g_pfb.uv0->dirty(); g_pfb.uv1->dirty(); g_pfb.idx->dirty();
            g_pfb.geo->dirtyBound();
        }
        g_pfb.ax = ex; g_pfb.az = ez;
        return;
    }
    if (g_pfb.built && std::hypot(ex - g_pfb.ax, ez - g_pfb.az) < 1.2f) return;
    g_pfb.ax = ex; g_pfb.az = ez;
    g_pfb.built = true; g_pfb.active = true;
    if (g_pfb.cells.size() > 5000) g_pfb.cells.clear();
    // Wave 15: reset the budget before refilling. The old code kept the previous frame's count, so
    // after the first >1.2 m camera move the `count >= kPfbMax` guard tripped immediately once the
    // arrays had been cleared: the field silently vanished (and kept a stale count).
    g_pfb.count = 0;
    g_pfb.pos->clear(); g_pfb.nrm->clear(); g_pfb.col->clear();
    g_pfb.uv0->clear(); g_pfb.uv1->clear(); g_pfb.idx->clear();
    const float refCamX = -ex, refCamZ = ez;
    const int ci0 = (int)std::floor((refCamX - 27.0f) / kPfbCell), ci1 = (int)std::floor((refCamX + 27.0f) / kPfbCell);
    const int cj0 = (int)std::floor((refCamZ - 27.0f) / kPfbCell), cj1 = (int)std::floor((refCamZ + 27.0f) / kPfbCell);
    for (int cj = cj0; cj <= cj1; ++cj)
        for (int ci = ci0; ci <= ci1; ++ci)
        {
            const std::vector<PebField::Peb>& cell = pfbCell(ci, cj);
            for (size_t k = 0; k < cell.size(); ++k)
            {
                const PebField::Peb& pb = cell[k];
                if (g_pfb.count >= kPfbMax) break;
                const float d = std::hypot(pb.lx - ex, pb.lz - ez);
                const bool cobble = pb.kind == 0 && pb.r > 0.031f;
                const float f0 = cobble ? 15.0f : 8.0f, f1 = cobble ? 24.0f : 15.0f;
                const float fade = 1.0f - rdSstep(f0, f1, d + pb.seed * 2.5f);
                if (fade < 0.04f) continue;
                pfbEmit(pb, fade);
                g_pfb.count++;
            }
        }
    g_pfb.pos->dirty(); g_pfb.nrm->dirty(); g_pfb.col->dirty();
    g_pfb.uv0->dirty(); g_pfb.uv1->dirty(); g_pfb.idx->dirty();
    g_pfb.geo->dirtyBound();
    if (g_pfb.node.valid()) g_pfb.node->dirtyBound();
    if (g_pfb.count > 0 && !g_pfbLogged)
    {
        g_pfbLogged = true;
        OSG_NOTICE << "[Tidewater] pebble field: " << g_pfb.count << " pebbles (" << g_pfb.count * 20
                   << " tris, 1 draw, camera-following 4 m cells; TW_PEBBLEFIELD=0 static)"
                   << std::endl;
    }
}

// ============================================================================ build + nodes
static std::string g_summary;

static osg::Node* rockNode() { return g_rockNode.get(); }
static osg::Node* debrisCastNode() { return g_debrisCastNode.get(); }
static osg::Node* debrisSmallNode() { return g_debrisSmallNode.get(); }
static osg::Node* pebbleNode() { return g_pebbleNode.get(); }
static osg::Node* propNode() { return g_propNode.get(); }
// per-frame hook for the camera-following pebble field (cheap when the camera has not moved)
static void update(const osg::Vec3& eye) { pfbUpdate(eye); }
static bool envOff(const char* name, bool* seen = 0);

static osg::StateSet* makeRockStateSet()
{
    osg::Program* prog = createProgram("rock.vert", "rock.frag");
    if (!prog) return NULL;
    osg::ref_ptr<osg::StateSet> ss = new osg::StateSet;
    ss->setAttributeAndModes(prog, osg::StateAttribute::ON);
    applyCommonUniforms(ss.get());
    // TW_WETROCK=0 restores the Wave-5 wet rock look (dark, low-gloss, no foam line); default 1.
    ss->addUniform(new osg::Uniform("twWetRock", envOff("TW_WETROCK") ? 0.0f : 1.0f));
    ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    return ss.release();
}
static osg::StateSet* makeDebrisStateSet()
{
    osg::Program* prog = createProgram("debris.vert", "debris.frag");
    if (!prog) return NULL;
    osg::ref_ptr<osg::StateSet> ss = new osg::StateSet;
    ss->setAttributeAndModes(prog, osg::StateAttribute::ON);
    applyCommonUniforms(ss.get());
    ss->addUniform(new osg::Uniform("twWetRock", envOff("TW_WETROCK") ? 0.0f : 1.0f));
    ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    return ss.release();
}
static osg::StateSet* makePropStateSet()
{
    osg::Program* prog = createProgram("prop_extra.vert", "prop_extra.frag");
    if (!prog) return NULL;
    osg::ref_ptr<osg::StateSet> ss = new osg::StateSet;
    ss->setAttributeAndModes(prog, osg::StateAttribute::ON);
    applyCommonUniforms(ss.get());
    ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    return ss.release();
}

static osg::Node* makeGroupedGeode(const char* name, osg::Geometry* geom, osg::StateSet* ss)
{
    osg::ref_ptr<osg::Group> grp = new osg::Group;
    grp->setName(name);
    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->setName(std::string(name) + "_geo");
    geode->addDrawable(geom);
    grp->addChild(geode.get());
    if (ss) grp->setStateSet(ss);
    return grp.release();
}

static bool envOff(const char* name, bool* seen)
{
    const char* e = std::getenv(name);
    bool off = e && e[0] == '0';
    if (seen) *seen = e && e[0];
    return off;
}

// Build rocks + debris.  Reads TW_ROCKS / TW_DEBRIS / TW_PEBBLES / TW_PROPS_EXTRA / TW_PEBBLEFIELD;
// fills the node pointers above.
static void build(bool wantRocks, bool wantDebris)
{
    bool seenRocks = false, seenDebris = false, seenPeb = false, seenProps = false;
    bool seenField = false;
    bool rocksOff = envOff("TW_ROCKS", &seenRocks);
    bool debrisOff = envOff("TW_DEBRIS", &seenDebris);
    bool pebOff = envOff("TW_PEBBLES", &seenPeb);
    bool propsOff = envOff("TW_PROPS_EXTRA", &seenProps);
    bool fieldOff = envOff("TW_PEBBLEFIELD", &seenField);
    bool doRocks = wantRocks && !rocksOff;
    bool doDebris = wantDebris && !debrisOff;
    bool doPebbles = doDebris && !pebOff;
    bool doProps = doDebris && !propsOff;
    bool doPebField = doPebbles && !fieldOff;

    twColliders::ensure();

    g_rocks.clear();
    g_rockOcc.clear();
    g_dOcc.clear();
    if (doRocks || doDebris) placeRocks();
    if (doRocks)
    {
        ensureIco();
        emitRocks();
        for (size_t i = 0; i < g_rocks.size(); ++i)
        {
            const RockInst& r = g_rocks[i];
            // reference: emergent rocks only get a collider; submerged ones would snag boats unseen
            float top = r.pos.z() + r.size * (r.sy / std::max(r.size, 1e-4f)) * 0.8f;
            if (r.size >= 0.9f && top > -0.3f)
                twColliders::addCylR(r.rx, r.rz, r.size * 0.75f, r.pos.z() - r.size * 0.5f, top, "rock");
        }
        osg::Geometry* geom = g_rockMesh.build();
        osg::StateSet* ss = makeRockStateSet();
        if (geom && ss) g_rockNode = makeGroupedGeode("Tidewater_Rocks", geom, ss);
        int nCat[6] = { 0, 0, 0, 0, 0, 0 };
        for (size_t i = 0; i < g_rocks.size(); ++i)
        {
            const char* c = g_rocks[i].cat;
            if (strcmp(c, "stack") == 0) nCat[0]++;
            else if (strcmp(c, "shore") == 0) nCat[1]++;
            else if (strcmp(c, "talus") == 0) nCat[2]++;
            else if (strcmp(c, "outcrop") == 0) nCat[3]++;
            else if (strcmp(c, "bay") == 0) nCat[4]++;
            else nCat[5]++;
        }
        OSG_NOTICE << "[Tidewater] rocks: " << g_rocks.size() << " instances (stack " << nCat[0]
                   << ", shore " << nCat[1] << ", talus " << nCat[2] << ", outcrop " << nCat[3]
                   << ", bay-end " << nCat[4] << ", seabed " << nCat[5] << "), "
                   << g_rockMesh.tris() << " tris, 1 draw, casters" << std::endl;
    }
    else if (seenRocks)
        OSG_NOTICE << "[Tidewater] rocks: TW_ROCKS=0 (skipped)" << std::endl;

    if (doDebris)
    {
        Rng rng(5150u);
        g_dRng = &rng;
        memset(g_wrackCounts, 0, sizeof(g_wrackCounts));
        g_nBigLogs = g_nMidLogs = g_nCoconuts = g_nHusks = g_nFronds = g_nWrack = 0;
        g_nCoves = g_nPebbles = g_nWrackWeed = g_nPlanks = 0;

        // ---- driftwood logs on the storm line + medium logs / branches in the wrack band
        {
            struct Cand { float x, z; };
            std::vector<Cand> cand;
            for (float x = -190.0f; x < 190.0f; x += 1.0f)
                for (float z = -95.0f; z < -20.0f; z += 0.5f)
                {
                    float h = refH(x, z);
                    if (h < 1.9f || h > 3.2f) continue;
                    if (refMask(twTerrain::MASK_SAND, x, z) < 0.55f) continue;
                    Cand c; c.x = x + (rng.next() - 0.5f) * 1.0f; c.z = z + (rng.next() - 0.5f) * 0.5f;
                    cand.push_back(c);
                }
            // shuffle (Fisher-Yates)
            for (size_t i = cand.size(); i > 1; --i)
            {
                size_t j = (size_t)(rng.next() * (float)i);
                std::swap(cand[i - 1], cand[j]);
            }
            // Reference-visible hero pieces, inverse-projected from the reference's own frames so
            // the two most debris-heavy views keep the reference's composition instead of leaving
            // it to the shuffle:
            //   ref-village: big logs at (63.5,-72.5) (67,-74) (69.5,-75), short log (67,-77),
            //                branch (62.5,-71.5)   [~10-13 m from the camera]
            //   ref-palms:   branch (-39.5,-70) (2.4 m), twig (-38.5,-60.5), small branch (-33,-63)
            // (the "logs" in ref-swashAbove turned out to be surfboards + paddles from Props.js, not
            // Debris.js, so no hero piece is placed for that view.)
            {
                struct Hero { float x, z, len, r0, yaw, sink; int kind; };
                static const Hero heroes[] = {
                    { 63.5f, -72.5f, 2.5f, 0.17f, 0.10f, 0.22f, 0 },
                    { 67.0f, -74.0f, 2.2f, 0.15f, -0.14f, 0.22f, 0 },
                    { 69.5f, -75.0f, 1.4f, 0.11f, 0.22f, 0.20f, 0 },
                    { 67.0f, -77.0f, 1.9f, 0.09f, -0.08f, 0.18f, 1 },
                    { 62.5f, -71.5f, 1.1f, 0.05f, 0.35f, 0.18f, 2 },
                    { -39.5f, -70.0f, 2.4f, 0.075f, 0.20f, 0.18f, 2 },
                    { -38.5f, -60.5f, 0.9f, 0.04f, -0.40f, 0.18f, 2 },
                    { -33.0f, -63.0f, 1.3f, 0.05f, 0.55f, 0.18f, 2 },
                };
                for (int hi = 0; hi < (int)(sizeof(heroes) / sizeof(heroes[0])); ++hi)
                {
                    const Hero& h = heroes[hi];
                    if (h.kind == 2)
                    {
                        if (!logClear(h.x, h.z, h.yaw, h.len, h.r0 + 0.2f, 1.2f)) continue;
                        emitBranch(g_debrisCast, h.x, h.z, h.yaw + kPi, h.len, h.r0, rng, 1 + (hi & 1));
                        logTake(h.x, h.z, h.yaw, h.len, h.r0 + 0.15f);
                        g_nMidLogs++;
                    }
                    else if (h.kind == 1)
                    {
                        if (!logClear(h.x, h.z, h.yaw, h.len, h.r0 + 0.2f, 1.2f)) continue;
                        emitDriftLog(g_debrisCast, h.x, h.z, h.yaw + kPi, h.len, h.r0, h.r0 * 0.75f,
                                     false, h.sink, rng);
                        logTake(h.x, h.z, h.yaw, h.len, h.r0 + 0.15f);
                        g_nMidLogs++;
                    }
                    else
                    {
                        if (!logClear(h.x, h.z, h.yaw, h.len, h.r0 + 0.3f, 3.5f)) continue;
                        emitDriftLog(g_debrisCast, h.x, h.z, h.yaw + kPi, h.len, h.r0, h.r0 * 0.55f,
                                     false, h.sink, rng);
                        logTake(h.x, h.z, h.yaw, h.len, h.r0 + 0.2f);
                        float g = islandHeight(twWorldX(h.x), h.z);
                        float top = g + h.r0 * 1.1f;
                        twColliders::addBoxR(h.x, h.z, h.yaw, (top + g - 0.1f) * 0.5f, h.len * 0.5f,
                                             h.r0 * 0.95f, (top - g + 0.1f) * 0.5f, false, true, "log");
                        g_nBigLogs++;
                    }
                }
            }
            const float vcx = 40.0f, vcz = -118.0f;
            for (size_t i = 0; i < cand.size() && g_nBigLogs < 26; ++i)
            {
                float x0 = cand[i].x, z0 = cand[i].z;
                float sx, sz;
                refDownhill(x0, z0, sx, sz);
                float x = x0 + sx * 2.0f, z = z0 + sz * 2.0f;
                float len = 2.6f + rng.next() * 3.8f;
                float r0 = 0.16f + rng.next() * 0.16f;
                float ddx, ddz;
                refDownhill(x, z, ddx, ddz);
                float yawRef = std::atan2(ddx, ddz) + (rng.next() - 0.5f) * 0.9f;
                if (!logClear(x, z, yawRef, len, r0 + 0.3f, 3.5f)) continue;
                bool roots = rng.next() < 0.42f;
                float sink = 0.20f + rng.next() * 0.1f;
                emitDriftLog(g_debrisCast, x, z, yawRef + kPi, len, r0, r0 * (0.45f + 0.2f * rng.next()),
                             roots, sink, rng);
                logTake(x, z, yawRef, len, r0 + 0.2f);
                // collider along the log (reference _logCollider): a low box the player can step over
                {
                    float g = islandHeight(twWorldX(x), z);
                    float top = g + r0 * 1.1f;
                    twColliders::addBoxR(x, z, yawRef, (top + g - 0.1f) * 0.5f, len * 0.5f, r0 * 0.95f,
                                         (top - g + 0.1f) * 0.5f, false, true, "log");
                }
                g_nBigLogs++;
                (void)vcx; (void)vcz;
            }
            // medium logs / big branches in the wrack band (h 1.3 - 2.0)
            cand.clear();
            std::vector<Cand> candNear;
            for (float x = -190.0f; x < 190.0f; x += 1.5f)
                for (float z = -95.0f; z < -20.0f; z += 0.5f)
                {
                    float h = refH(x, z);
                    if (h < 1.3f || h > 2.0f) continue;
                    if (refMask(twTerrain::MASK_SAND, x, z) < 0.55f) continue;
                    Cand c; c.x = x + (rng.next() - 0.5f) * 1.5f; c.z = z + (rng.next() - 0.5f) * 0.5f;
                    cand.push_back(c);
                    if (x > -10.0f && x < 85.0f) candNear.push_back(c);
                }
            for (size_t i = candNear.size(); i > 1; --i)
            {
                size_t j = (size_t)(rng.next() * (float)i);
                std::swap(candNear[i - 1], candNear[j]);
            }
            for (size_t i = cand.size(); i > 1; --i)
            {
                size_t j = (size_t)(rng.next() * (float)i);
                std::swap(cand[i - 1], cand[j]);
            }
            // the central beach (x -10..85) is what the swashAbove / village cameras frame;
            // place there first so the reference's visible wrack-band logs are actually there, then
            // fill the rest of the shore from the full candidate list.
            for (int pass = 0; pass < 2 && g_nMidLogs < 44; ++pass)
            {
                std::vector<Cand>& list = pass == 0 ? candNear : cand;
                for (size_t i = 0; i < list.size() && g_nMidLogs < 44; ++i)
                {
                float x0 = list[i].x, z0 = list[i].z;
                float sx, sz;
                refDownhill(x0, z0, sx, sz);
                float x = x0 + sx * 2.0f, z = z0 + sz * 2.0f;
                float len = 1.1f + rng.next() * 2.0f;
                float r0 = 0.06f + rng.next() * 0.08f;
                float ddx, ddz;
                refDownhill(x, z, ddx, ddz);
                float yawRef = std::atan2(ddx, ddz) + (rng.next() - 0.5f) * 1.4f;
                if (!logClear(x, z, yawRef, len, r0 + 0.2f, 1.2f)) continue;
                int kind = rng.next() < 0.50f ? 0 : (rng.next() < 0.5f ? 1 : 2);
                if (kind == 0)
                {
                    // short trunk section
                    emitDriftLog(g_debrisCast, x, z, yawRef + kPi, len, r0, r0 * 0.75f, false,
                                 0.15f + rng.next() * 0.2f, rng);
                }
                else
                {
                    // gnarled branch piece
                    float bl = 0.7f + rng.next() * 1.5f;
                    float br = 0.03f + rng.next() * 0.045f;
                    emitBranch(g_debrisCast, x, z, yawRef + kPi, bl, br, rng, 1 + (int)(rng.next() * 2.0f));
                }
                logTake(x, z, yawRef, len, r0 + 0.15f);
                g_nMidLogs++;
                }
            }
        }

        placePalmLitter();
        placeWrack();
        placeCoves();
        if (doProps) placeProps();
        if (doPebbles && !doPebField) placePebbles();
        g_dRng = 0;

        // ---- wrap into nodes
        osg::StateSet* ss = makeDebrisStateSet();
        if (ss)
        {
            osg::Geometry* cg = g_debrisCast.build();
            if (cg) g_debrisCastNode = makeGroupedGeode("Tidewater_DebrisCasters", cg, ss);
            osg::Geometry* sg = g_debrisSmall.build();
            if (sg) g_debrisSmallNode = makeGroupedGeode("Tidewater_DebrisSmall", sg, ss);
            if (!doPebField)
            {
                osg::Geometry* pg = g_pebbleMesh.build();
                if (pg) g_pebbleNode = makeGroupedGeode("Tidewater_Pebbles", pg, ss);
            }
        }
        if (doPebField) buildPebbleField();
        if (doProps)
        {
            osg::StateSet* pss = makePropStateSet();
            if (pss)
            {
                osg::Geometry* pg = g_propMesh.build();
                if (pg) g_propNode = makeGroupedGeode("Tidewater_PropsExtra", pg, pss);
            }
        }
        int pebTris = doPebField ? 0 : (doPebbles ? g_pebbleMesh.tris() : 0);
        OSG_NOTICE << "[Tidewater] debris: " << (g_nBigLogs + g_nMidLogs + g_nCoconuts + g_nHusks +
                       g_nFronds + g_nWrack + g_nWrackWeed + g_nCoves)
                   << " items (logs " << g_nBigLogs << "+" << g_nMidLogs << ", coconuts " << g_nCoconuts
                   << ", husks " << g_nHusks << ", fronds " << g_nFronds << ", wrack " << g_nWrack
                   << ", weed " << g_nWrackWeed << ", cove stones " << g_nCoves << "), "
                   << (g_debrisCast.tris() + g_debrisSmall.tris()) << " tris (cast "
                   << g_debrisCast.tris() << " / small " << g_debrisSmall.tris() << "), 2 draws"
                   << (doPebField ? std::string(" + pebble field (camera-following, dynamic; count logged on first update)")
                                 : (doPebbles ? (" + pebbles " + std::to_string(g_nPebbles) + " (" +
                                                 std::to_string(pebTris) + " tris, static)")
                                              : std::string(" (TW_PEBBLES=0)")))
                   << (doProps ? (" + props " + std::to_string(g_propMesh.tris()) + " tris (1 draw)")
                               : (seenProps ? std::string(" (TW_PROPS_EXTRA=0)") : std::string()))
                   << ", casters: " << g_nBigLogs + g_nMidLogs << " logs/branches" << std::endl;
    }
    else if (seenDebris)
        OSG_NOTICE << "[Tidewater] debris: TW_DEBRIS=0 (skipped)" << std::endl;
}

} // namespace twRocksDebris

#endif // TW_ROCKS_DEBRIS_INC
