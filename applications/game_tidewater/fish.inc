// ============================================================================ P12 / M2: fish / schools
//
// The reference's Fish.js lays out 62 school groups (1 996 individuals of 18 species) around the
// reef, the drop-off and the bay and simulates them on the CPU (boids, forage/mill/hover/lurk
// behaviours, floor and surface constraints, fleeing the swimmer). P12 exports the reference's own
// group layout (species, count, zone, depth band, speeds, boid weights) plus its procedural fish
// models with the reference skin colours (baked by tools_gen_fish.mjs with the reference's linear
// Color values), and re-simulates the schools here with the same numbers.
//
// Group table: twfish_groups.txt is the reference's 29 layout fields plus a trailing anatomy
// model column (field 30). Fish.js:55-83 gives a behaviour both a name (sp.name, the group label)
// and a model (sp.model, the geometry/skin); they differ for the humpback escort (pilot/juvenile
// -> jack), the remoras (remora -> mullet), the pier schools (pierGrunt -> grunt, pierSnapper ->
// yellowtail, pierSergeant -> sergeant), the bait ball and the fry (-> silverside). Resolving the
// model from the first column dropped 11 groups / 1258 fish; the model column restores all 62 /
// 1996.
//
// M2 (N3) -- behaviours and material:
//  * Behaviours: the group's `mode` column (field 8, 0..17) now dispatches the reference's own
//    stepGroup branches: bait (stepBait: formation slots, ellipsoid while cruising, milling ball
//    when the diver / a hunting jack is near, the ball opening a hole around the diver), mullet
//    jumper (rise, break the surface, ballistic arc, splash, land), turtle (up to the surface for
//    a breath, hold 12 s, dive), pier pile (circling the wet pier piles at their own height),
//    whale escort/remora (pilot fish ahead of the head / beside the flippers, juveniles at the
//    snout, remoras rigidly on the belly; scatter while the whale breaks the surface), reef
//    hover/mill/pair/forage/lurk/patrol/cruise/glide/surface/fry/school, and the diver scare.
//    The reference's boids, depth-band goals, floor/surface/shallow-water constraints and
//    heading / bank / bend / tail-beat pose are ported as well.
//  * Rendering: the merged dynamic mesh now carries the reference material's inputs per vertex
//    (rest local position, aData, species/material table, per-fish seed + size, LOD fade share).
//    fish.frag ports the FishMaterial look: scales (rows / arcs / relief bump), species markings,
//    lateral line, gill cover, lips + painted eye, glossy eye dome, fin rays + translucency,
//    guanine / iridescence / Fresnel sheen, wet specular and the underwater / above-water light
//    paths. TW_FISHMAT=0 restores the old flat path for A/B.
//  * LOD: per-fish frustum + 1.2 px cull, LOD by screen size with screen-door cross-fade over the
//    reference's 1.15 band (Bayer 4x4, both levels emitted; the fragment dithers them) and a
//    fade-out over the last tenth of the draw range. TW_FISHLOD=0 disables cross-fade + far fade.
//  * Env: TW_FISHLOG=1 -> counts, mode distribution, leap / breath / bait-ball events, visible
//    samples; TW_FISHMODE=<name|index> isolates one behaviour; TW_FISHFAST=1 shortens the turtle
//    breath and mullet leap timers (evidence); TW_FISHLEN / TW_FISHABOVE debug.
//
// The mesh is still one dynamic vertex buffer per frame (one draw call, no per-instance uniform
// traffic): visible fish are merged at their LOD and the swimming wave / orientation is applied on
// the CPU, exactly like the previous P12 build.

#ifndef TW_FISH_INC
#define TW_FISH_INC

#include "gen/tw_gen_fish.h"

#include <osg/GLExtensions>

// ------------------------------------------------------------------------- behaviour modes
// Group table field 8 = the index of the reference BEHAVIOUR[*].mode (Fish.js:55-83).
enum TwFishMode
{
    FM_BAIT = 0, FM_SCHOOL, FM_HOVER, FM_MILL, FM_FORAGE, FM_PAIR, FM_LURK, FM_SOLO,
    FM_PATROL, FM_CRUISE, FM_GLIDE, FM_TURTLE, FM_SURFACE, FM_JUMPER, FM_FRY, FM_PILE,
    FM_ESCORT, FM_REMORA, FM_COUNT
};
static const char* const TW_FISH_MODE_NAMES[FM_COUNT] = {
    "bait", "school", "hover", "mill", "forage", "pair", "lurk", "solo",
    "patrol", "cruise", "glide", "turtle", "surface", "jumper", "fry", "pile",
    "escort", "remora"
};

// ------------------------------------------------------------------------- material table
// FishSpecies.js SPECIES / SKIN: the per-species material inputs FishMaterial.js receives in its
// FishSkin uniform block (pattern id, scales, lateral line, eye / opercle / mouth landmarks,
// guanine metal, iridescence). `body` is S.body: the species body length the landmark u values
// are fractions of (the local model frame's z = 0.5 - u * body).
struct TwFishMat
{
    int pattern;
    float body, metal, irid, scales, scaleVis, lateral, arch;
    float opercle, eyeU, eyeY, eyeR, mouthCorner, mouthY, mouthTip;
};
static TwFishMat twFishDefaultMat()
{
    TwFishMat m = { 0, 0.83f, 0.0f, 0.0f, 0.02f, 0.35f, 0.05f, 0.1f, 0.22f, 0.1f, 0.014f, 0.03f,
                    0.07f, 0.004f, 0.006f };
    return m;
}
// model name (twfish.bin species, = sp.model) -> PATTERN id + FishSpecies.js values. `metal` is
// the reference table's S.metal * 0.55 (the guanine weight buildTable() stores).
static bool twFishMatForModel(const std::string& n, TwFishMat& m)
{
    struct Row { const char* name; int pattern; float body, metal, irid, scales, scaleVis, lateral, arch,
                 opercle, eyeU, eyeY, eyeR, mouthCorner, mouthY, mouthTip; };
    static const Row R[] = {
        // name          pat  body  metal  irid  scales scaleVis lateral arch  opercle eyeU  eyeY  eyeR   mC     mY     mTip
        { "sergeant",    5,  0.79f, 0.15f * 0.55f, 0.10f, 0.026f, 0.55f, 0.60f, 0.15f, 0.28f, 0.15f, 0.055f, 0.030f, 0.06f, -0.004f, 0.0f },
        { "chromis",     1,  0.76f, 0.15f * 0.55f, 0.15f, 0.028f, 0.60f, 0.55f, 0.15f, 0.27f, 0.15f, 0.050f, 0.033f, 0.06f, 0.0f, 0.004f },
        { "grunt",       2,  0.81f, 0.25f * 0.55f, 0.25f, 0.020f, 0.50f, 0.45f, 0.15f, 0.28f, 0.14f, 0.048f, 0.026f, 0.10f, -0.012f, -0.006f },
        { "yellowtail",  3,  0.77f, 0.30f * 0.55f, 0.35f, 0.016f, 0.45f, 0.42f, 0.12f, 0.26f, 0.12f, 0.038f, 0.022f, 0.10f, -0.008f, -0.003f },
        { "tang",        4,  0.80f, 0.05f * 0.55f, 0.10f, 0.0f, 0.0f, 0.75f, 0.10f, 0.27f, 0.17f, 0.085f, 0.026f, 0.04f, 0.006f, 0.006f },
        { "wrasse",      6,  0.84f, 0.10f * 0.55f, 0.15f, 0.020f, 0.35f, 0.55f, 0.25f, 0.25f, 0.13f, 0.030f, 0.020f, 0.07f, -0.004f, 0.0f },
        { "parrot",      7,  0.82f, 0.05f * 0.55f, 0.10f, 0.034f, 0.75f, 0.55f, 0.30f, 0.27f, 0.13f, 0.052f, 0.018f, 0.06f, -0.018f, -0.012f },
        { "angel",       8,  0.82f, 0.05f * 0.55f, 0.05f, 0.030f, 0.90f, 0.70f, 0.10f, 0.30f, 0.18f, 0.075f, 0.026f, 0.05f, 0.004f, 0.006f },
        { "grouper",    11,  0.84f, 0.0f, 0.05f, 0.011f, 0.40f, 0.55f, 0.20f, 0.33f, 0.14f, 0.070f, 0.019f, 0.16f, -0.022f, -0.010f },
        { "barracuda",   9,  0.87f, 0.55f * 0.55f, 0.50f, 0.008f, 0.25f, 0.20f, 0.05f, 0.24f, 0.12f, 0.018f, 0.012f, 0.14f, -0.006f, -0.002f },
        { "silverside",  0,  0.83f, 0.65f * 0.55f, 0.80f, 0.020f, 0.35f, 0.05f, 0.10f, 0.22f, 0.10f, 0.014f, 0.030f, 0.07f, 0.004f, 0.006f },
        { "jack",       16,  0.78f, 0.50f * 0.55f, 0.70f, 0.008f, 0.20f, 0.35f, 0.45f, 0.26f, 0.12f, 0.030f, 0.024f, 0.09f, -0.006f, -0.002f },
        { "eagleRay",   19,  1.00f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.30f, 0.20f, 0.050f, 0.014f, 0.10f, -0.030f, -0.030f },
        { "stingray",   18,  1.00f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.40f, 0.30f, 0.050f, 0.012f, 0.10f, -0.030f, -0.030f },
        { "turtle",     20,  1.00f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.20f, 0.10f, 0.040f, 0.013f, 0.05f, 0.0f, 0.0f },
        { "tarpon",     17,  0.80f, 0.80f * 0.55f, 0.30f, 0.050f, 1.00f, 0.05f, 0.05f, 0.22f, 0.09f, 0.028f, 0.022f, 0.13f, 0.004f, 0.018f },
        { "needlefish", 15,  0.90f, 0.55f * 0.55f, 0.60f, 0.0f, 0.0f, -0.70f, 0.0f, 0.30f, 0.235f, 0.008f, 0.012f, 0.20f, 0.0f, 0.0f },
        { "mullet",     14,  0.82f, 0.55f * 0.55f, 0.50f, 0.024f, 0.60f, 0.30f, 0.0f, 0.25f, 0.10f, 0.024f, 0.020f, 0.055f, -0.004f, 0.0f }
    };
    for (size_t i = 0; i < sizeof(R) / sizeof(R[0]); ++i)
    {
        if (n != R[i].name) continue;
        m.pattern = R[i].pattern; m.body = R[i].body; m.metal = R[i].metal; m.irid = R[i].irid;
        m.scales = R[i].scales; m.scaleVis = R[i].scaleVis; m.lateral = R[i].lateral;
        m.arch = R[i].arch; m.opercle = R[i].opercle; m.eyeU = R[i].eyeU; m.eyeY = R[i].eyeY;
        m.eyeR = R[i].eyeR; m.mouthCorner = R[i].mouthCorner; m.mouthY = R[i].mouthY;
        m.mouthTip = R[i].mouthTip;
        return true;
    }
    return false;
}

struct TwFishModel
{
    std::string name;
    TwFishMat mat;
    struct Lod { int nv, ni; const float* verts; const unsigned int* idx; };
    Lod lod[4];
};

struct TwFishInst
{
    osg::Vec3 pos, vel, head;
    float size, phase, panic, bend, roll, depthFrac;
    float seed, speedMul, ampNow;
    float slotX, slotY, slotZ, slotR;   // bait: unit dir (ref x, y up, z) + radius; pile: pile index;
                                        // escort: side / up / along (whale frame) + rigid
    int jump;                           // mullet: 0 swimming, 1 rising, 2 in the air
};

struct TwFishPile { float x, y; };      // local (x, y) of a pier pile

struct TwFishGroup
{
    int model, count, mode;
    std::string name;
    float x, z, r;                      // home in local (x, y horizontal); kept from the P12 table
    float bandMin, bandMax;
    float lenMin, lenMax, cruise, maxSpeed, burst, accel, sep, nbr;
    float wSep, wAli, wCoh, wGoal, flee;
    float depthA, depthB, homeRadius, amp, freqA, freqB, ceiling, minDepth;
    osg::Vec3 home, goal, center, heading;   // local: x, y horizontal, z up
    float timer, alarm, spin, ball, rest, breath, jumpTimer;
    float radius;                        // bounding radius of the group (m), updated while simulated
    int pathIndex, pathDir;
    bool attached, breathing, active;
    unsigned int rng;
    std::vector<TwFishInst> fish;
    std::vector<int> pileIdx;
    std::vector<osg::Vec3> accSep, accAli, accCoh;
    std::vector<int> nbrCount;
};

struct TwFishWhale
{
    bool active, surfacing;
    osg::Vec3 pos, prev, vel, fwd;
    float water;
};

struct TwFishCtx
{
    bool ready;
    bool log, fast, lodFade, matOn, above;
    int modeFilter;                     // -1 = all
    std::vector<TwFishModel> models;
    std::vector<TwFishGroup> groups;
    std::vector<TwFishPile> piles;
    std::vector<unsigned char> geoBytes;
    std::vector<unsigned char> hfBytes;
    float hfX0, hfZ0, hfCell;
    int hfW, hfH;
    TwFishWhale whale;

    osg::ref_ptr<osg::Geode> geode;
    osg::ref_ptr<osg::Geode> testGeode;
    osg::ref_ptr<osg::Geometry> geo;
    osg::ref_ptr<osg::Vec3Array> vpos, vnrm;
    osg::ref_ptr<osg::Vec4Array> vdata, vlocal, vcol, vinfo;   // vdata = aData; vlocal = rest xyz + pattern; vinfo = seed, size, fade, outgoing
    osg::ref_ptr<osg::DrawArrays> vdraw;
    std::vector<unsigned int> idxScratch;

    int vertexCount, triCount, visibleFish, screenFish, drawnFish, culledFish;
    int leapCount, breathCount, baitBalled;       // event counters (log)
    struct Sample { float ndcX, ndcY, size; int model; int mode; float px, py, pz, dist; };
    Sample samples[8];
    int nSamples;
    float totalTime, level;
    std::vector<int> logModeGroups, logModeFish;
};
static TwFishCtx g_fish;
static const int TW_FISH_MAXV = 420000;
static const int TW_FISH_MAXI = 1200000;

static unsigned int twFishRand(unsigned int& s)
{
    s ^= s << 13; s ^= s >> 17; s ^= s << 5;
    return s;
}
static float twFishRnd(unsigned int& s)
{
    return (float)(twFishRand(s) >> 8) * (1.0f / 16777216.0f);
}
static float twFishClamp(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

// Highest solid surface (seabed or baked coral framework) at a local x, y; the exported grid is in
// the reference frame, so x is negated and y maps to reference z.
static float twFishFloor(float x, float y)
{
    // twTerrain::height() is in the REFERENCE frame (x_ref, z_ref); local x = -x_ref, local y =
    // z_ref. The previous code passed the local x straight through, i.e. sampled the mirrored
    // island -- the bait ball over the 11 m drop-off read as 1 m shallows and every fish home's
    // depth band was evaluated on the wrong side. The hf grid below was already mapped.
    float base = twTerrain::height(twWorldX(x), y);
    if (!g_fish.hfBytes.empty())
    {
        const float rx = -x, rz = y;
        const float fi = (rx - g_fish.hfX0) / g_fish.hfCell;
        const float fj = (rz - g_fish.hfZ0) / g_fish.hfCell;
        if (fi >= 0.0f && fj >= 0.0f && fi < g_fish.hfW - 1 && fj < g_fish.hfH - 1)
        {
            const int i = (int)fi, j = (int)fj;
            const float tx = fi - i, ty = fj - j;
            const float* hf = (const float*)&g_fish.hfBytes[32];
            const float a = hf[(size_t)j * g_fish.hfW + i], b = hf[(size_t)j * g_fish.hfW + i + 1];
            const float c = hf[(size_t)(j + 1) * g_fish.hfW + i], d = hf[(size_t)(j + 1) * g_fish.hfW + i + 1];
            const float h = (a * (1 - tx) + b * tx) * (1 - ty) + (c * (1 - tx) + d * tx) * ty;
            if (h > base) base = h;
        }
    }
    return base;
}

// reference Fish.js depthAt(x, z) = -terrain.heightAt(x, z): water depth on the reference sea
// level (the fish layout's `band` is in these metres).
static float twFishDepthAt(float x, float y) { return -twTerrain::height(twWorldX(x), y); }

static int twFishModelIndex(const std::string& name)
{
    for (size_t i = 0; i < g_fish.models.size(); ++i)
        if (g_fish.models[i].name == name) return (int)i;
    return -1;
}

static int twFishModeFromName(const char* s)
{
    if (!s || !s[0]) return -1;
    for (int i = 0; i < FM_COUNT; ++i)
        if (!std::strcmp(s, TW_FISH_MODE_NAMES[i])) return i;
    if (s[0] >= '0' && s[0] <= '9') { int v = std::atoi(s); if (v >= 0 && v < FM_COUNT) return v; }
    return -1;
}

static void twFishLogEvent(const char* kind, const TwFishGroup& g, const char* detail)
{
    if (!g_fish.log) return;
    OSG_NOTICE << "[Tidewater] fish event: " << kind << " " << g.name << " mode="
               << TW_FISH_MODE_NAMES[g.mode] << " t=" << g_fish.totalTime;
    if (detail && detail[0]) OSG_NOTICE << " " << detail;
    OSG_NOTICE << std::endl;
}

// ------------------------------------------------------------------------- behaviour helpers
// preferred swimming height at local (x, y): depth fraction of the water column above the floor
static float twFishDepthFor(const TwFishGroup& g, float x, float y, float k)
{
    const float floorH = twFishFloor(x, y);
    const float ceilH = g.ceiling;
    if (g.mode == FM_SURFACE) return ceilH - 0.08f;
    if (g.mode == FM_GLIDE) return floorH + 0.18f + 0.15f;
    const float f = g.depthA + (g.depthB - g.depthA) * k;
    return std::min(ceilH - 0.2f, floorH + 0.18f + 0.1f + std::max(0.0f, ceilH - floorH) * f);
}

static bool twFishFits(const TwFishGroup& g, float x, float y)
{
    const float d = twFishDepthAt(x, y);
    if (d < g.bandMin || d > g.bandMax) return false;
    const float floorH = twFishFloor(x, y);
    return -floorH > g.minDepth + 0.3f;
}

// New goal for the group (reference retarget): wandering in its zone, or away from a threat.
static void twFishRetarget(TwFishGroup& g, bool away, float awayX, float awayY)
{
    unsigned int& rng = g.rng;
    float holdA = 6.0f, holdB = 12.0f;
    if (g.mode == FM_SOLO || g.mode == FM_LURK) { holdA = 12.0f; holdB = 25.0f; }
    else if (g.mode == FM_FORAGE) { holdA = 3.0f; holdB = 7.0f; }
    else if (g.mode == FM_SURFACE) { holdA = 10.0f; holdB = 20.0f; }
    for (int k = 0; k < 24; ++k)
    {
        float x, y;
        if (away && k < 16)
        {
            const float a = std::atan2(awayY, awayX) + (twFishRnd(rng) - 0.5f) * (0.6f + k * 0.15f);
            const float d = 6.0f + twFishRnd(rng) * 6.0f;
            x = g.center.x() + std::cos(a) * d;
            y = g.center.y() + std::sin(a) * d;
        }
        else if (g.mode == FM_SURFACE)
        {
            // long straight runs
            const float a = std::atan2(g.heading.y(), g.heading.x()) + (twFishRnd(rng) - 0.5f) * 1.6f;
            const float d = 15.0f + twFishRnd(rng) * 20.0f;
            x = g.center.x() + std::cos(a) * d;
            y = g.center.y() + std::sin(a) * d;
            const float hx = x - g.home.x(), hy = y - g.home.y();
            if (std::sqrt(hx * hx + hy * hy) > g.r) continue;
        }
        else
        {
            const float a = twFishRnd(rng) * 6.2831853f;
            const float rad = std::sqrt(twFishRnd(rng)) * std::max(g.homeRadius, g.r * 0.8f);
            x = g.home.x() + std::cos(a) * rad;
            y = g.home.y() + std::sin(a) * rad;
        }
        if (!twFishFits(g, x, y)) continue;
        g.goal.set(x, y, twFishDepthFor(g, x, y, twFishRnd(rng)));
        g.timer = holdA + (holdB - holdA) * twFishRnd(rng);
        return;
    }
    g.goal = g.home;
    g.timer = 4.0f;
}

// Heading / bank / bend / tail-beat pose, from the current velocity (reference cull, moved here so
// the simulation and the mesh rebuild share the same state).
static void twFishPose(TwFishGroup& g, float dt)
{
    const float kHead = 1.0f - std::exp(-dt * 6.0f);
    const float kRoll = 1.0f - std::exp(-dt * 3.0f);
    const int pat = g_fish.models[g.model].mat.pattern;
    const bool ray = (pat == 18 || pat == 19);
    const bool turtle = (g.mode == FM_TURTLE);
    const bool rest = (g.mode == FM_GLIDE && g.rest > 0.0f);
    for (size_t i = 0; i < g.fish.size(); ++i)
    {
        TwFishInst& f = g.fish[i];
        const float speed = f.vel.length() + 1e-6f;
        const bool airborne = f.jump > 1;
        const float kh = airborne ? 1.0f : kHead * std::min(1.0f, speed / (f.size * 0.5f) + 0.15f);
        const osg::Vec3 old = f.head;
        osg::Vec3 nh = old + (f.vel * (1.0f / speed) - old) * kh;
        const float pitchMax = airborne ? 1.2f : (ray || turtle) ? 0.3f : 0.45f;
        nh.z() = twFishClamp(nh.z(), -pitchMax, pitchMax);
        const float hl = nh.length();
        if (hl < 1e-6f) nh = old; else nh *= (1.0f / hl);
        f.head = nh;
        // yaw rate: reference (ohz*hx - ohx*hz)/dt in ref (x, z) = local (x, y)
        const float yawRate = (old.y() * nh.x() - old.x() * nh.y()) / std::max(dt, 1e-4f);
        const float bank = ray ? 0.45f : turtle ? 0.35f : 0.12f;
        f.roll += (twFishClamp(yawRate * bank, -0.5f, 0.5f) - f.roll) * kRoll;
        f.bend += (twFishClamp(yawRate * 0.06f, -0.25f, 0.25f) - f.bend) * kRoll;
        // tail beat / wing wave / flipper stroke: frequency and amplitude grow with speed
        const float bl = speed / std::max(f.size, 1e-3f);
        const float freq = rest ? 0.15f
                                : std::min(10.0f, g.freqA + g.freqB * bl) * (airborne ? 2.5f : 1.0f);
        f.phase = std::fmod(f.phase + dt * 6.2831853f * freq, 6.2831853f * 64.0f);
        f.ampNow = rest ? g.amp * 0.2f
                        : g.amp * (0.55f + 0.45f * std::min(2.5f, bl / std::max(0.2f, g.cruise))
                                   + f.panic * 0.5f);
    }
}

// splash where a leaping fish leaves / re-enters the water (reference Fish.js splash(): 10 + 18 *
// strength droplets, size 0.012 + 0.02 * L, kind 0, life 1.1)
static void twFishSplash(float x, float y, float vx, float vy, float L, float strength)
{
    const float surf = g_fish.level;
    const int n = (int)std::lround(10.0f + 18.0f * strength);
    // deterministic jitter from a local counter (avoids perturbing the group RNG stream)
    static unsigned int splashSeed = 0x51ed270bu;
    for (int j = 0; j < n; ++j)
    {
        const float jx = (twFishRnd(splashSeed) - 0.5f) * 0.9f;
        const float jy = (twFishRnd(splashSeed) - 0.5f) * 0.9f;
        const float jz = twFishRnd(splashSeed);
        twSpray::emitOne(x + jx * 0.5f, y + jy * 0.5f, surf + 0.02f,
                         vx * 0.2f + jx * 1.8f, vy * 0.2f + jy * 1.8f,
                         (1.2f * strength) * (0.55f + 0.9f * jz),
                         0.012f + L * 0.02f, 0.0f, 1.1f);
    }
}

// ------------------------------------------------------------------------- bait ball (stepBait)
// Every fish steers to its slot in a formation around the group centre: a stretched ellipsoid
// along the heading while cruising, a milling ball when threatened (the diver or a hunting jack);
// the ball opens a hole around the diver and closes behind.
static void twFishStepBait(TwFishGroup& g, float dt, const osg::Vec3& eye, bool log)
{
    const int n = (int)g.fish.size();
    unsigned int& rng = g.rng;
    // threats: the diver, hunting jacks
    bool threatened = false;
    float td = 1e9f;
    {
        const osg::Vec3 d = eye - g.center;
        const float dl = d.length();
        if (dl < 14.0f + g.radius) { threatened = true; td = dl; }
    }
    for (size_t hi = 0; hi < g_fish.groups.size(); ++hi)
    {
        const TwFishGroup& h = g_fish.groups[hi];
        if (h.mode != FM_PATROL || !h.active) continue;
        if ((h.center - g.center).length() < 12.0f + g.radius) threatened = true;
    }
    const int wasBalled = g.ball > 0.5f ? 1 : 0;
    g.ball += ((threatened ? 1.0f : 0.0f) - g.ball) * std::min(1.0f, dt * (threatened ? 0.8f : 0.15f));
    if (log && wasBalled != (g.ball > 0.5f ? 1 : 0))
    {
        char buf[96];
        std::snprintf(buf, sizeof(buf), "ball=%.2f threatened=%d", g.ball, threatened ? 1 : 0);
        twFishLogEvent(g.ball > 0.5f ? "bait-ball" : "bait-cruise", g, buf);
        ++g_fish.baitBalled;
    }
    if (g.timer <= 0.0f || (g.center - g.goal).length() < 3.0f)
        twFishRetarget(g, threatened && td < 8.0f, g.center.x() - eye.x(), g.center.y() - eye.y());

    // the centre drifts to the goal (slowly while balled)
    const float L = g.lenMax;
    const float speed = g.cruise * L * (1.0f - 0.75f * g.ball) * 3.0f;
    osg::Vec3 toGoal = g.goal - g.center;
    const float dl = toGoal.length();
    if (dl > 0.1f)
    {
        toGoal *= (1.0f / dl);
        const float k = std::min(1.0f, dt * 0.5f);
        g.heading = g.heading * (1.0f - k) + toGoal * k;
        const float hl = g.heading.length();
        if (hl > 1e-4f) g.heading *= (1.0f / hl);
    }
    const float cx = g.center.x() + g.heading.x() * speed * 1.5f;
    const float cy = g.center.y() + g.heading.y() * speed * 1.5f;
    const float cz = g.center.z() + g.heading.z() * speed;
    const float Rb = 0.8f + std::cbrt((float)n) * 0.09f;
    const float hx = g.heading.x(), hy = g.heading.y();
    const float spin = g_fish.totalTime * 0.9f * g.spin;
    const float cs = std::cos(spin), sn = std::sin(spin);
    const float kP = 2.5f, kD = 2.2f;
    const float flee = g.flee;
    float ballFloor = -1e9f;
    for (int k = 0; k < 5; ++k)
    {
        const float a = (float)k / 5.0f * 6.2831853f;
        const float rad = (k == 0) ? 0.0f : Rb * 2.0f;
        ballFloor = std::max(ballFloor, twFishFloor(cx + std::cos(a) * rad, cy + std::sin(a) * rad));
    }
    ballFloor += 0.6f;
    for (int a = 0; a < n; ++a)
    {
        TwFishInst& f = g.fish[a];
        const float sx = f.slotX, sy = f.slotY, sz = f.slotZ, sr = f.slotR;
        // cruising: an ellipsoid 3 x longer along the heading
        const float along = sx * 2.4f, side = sz * 1.1f, up = sy * 0.55f;
        const float cxs = cx + (hx * along - hy * side) * Rb;
        const float cys = cy + (hy * along + hx * side) * Rb;
        const float czs = cz + up * Rb;
        // balled: the slot orbits the vertical axis (milling)
        const float bx = (sx * cs - sz * sn) * sr * Rb;
        const float bz = (sx * sn + sz * cs) * sr * Rb;
        const float bxs = g.center.x() + bx;
        const float bys = g.center.y() + bz;
        const float bzs = g.center.z() + sy * sr * Rb * 0.8f;
        const float w = g.ball;
        float tx2 = cxs + (bxs - cxs) * w, ty2 = cys + (bys - cys) * w, tz2 = czs + (bzs - czs) * w;
        // target velocity: along the heading while cruising, tangential while milling
        const float mv = 0.9f * g.spin * sr * Rb;
        float vtx = hx * speed * (1.0f - w) + (-bz) * mv * w / (Rb + 1e-3f);
        float vty = hy * speed * (1.0f - w) + bx * mv * w / (Rb + 1e-3f);
        float vtz = 0.0f;
        const osg::Vec3 x = f.pos;
        osg::Vec3 v = f.vel;
        float panic = std::max(0.0f, f.panic - dt);
        {
            const osg::Vec3 d = x - eye;
            const float d2 = d.length2();
            if (d2 < flee * flee)
            {
                // part around the diver: the ball opens a hole around them and closes behind
                const float dd = std::sqrt(d2) + 1e-3f;
                const float k = 1.0f - dd / flee;
                tx2 += d.x() / dd * k * 2.2f;
                ty2 += d.y() / dd * k * 2.2f;
                tz2 += d.z() / dd * k * 1.2f;
                vtx += d.x() / dd * k * g.burst * L;
                vty += d.y() / dd * k * g.burst * L;
                panic = std::max(panic, k);
            }
        }
        f.panic = panic;
        // keep off the bottom and below the surface
        tz2 = std::min(g.ceiling - 0.2f, std::max(ballFloor, tz2));
        const float jx = (twFishRnd(rng) - 0.5f) * 0.6f;
        const float jy = (twFishRnd(rng) - 0.5f) * 0.6f;
        const float ax = (tx2 - x.x()) * kP + (vtx - v.x()) * kD + jx;
        const float ay = (ty2 - x.y()) * kP + (vty - v.y()) * kD + jy;
        const float az = (tz2 - x.z()) * kP + (vtz - v.z()) * kD;
        v.x() += ax * dt; v.y() += ay * dt; v.z() += az * dt;
        const float vmax = (g.maxSpeed + (g.burst - g.maxSpeed) * panic) * L;
        const float vl = v.length();
        if (vl > vmax && vl > 1e-6f) v *= (vmax / vl);
        f.pos = x + v * dt;
        f.vel = v;
    }
    twFishPose(g, dt);
}

// ------------------------------------------------------------------------- whale escort (stepEscort)
// Escort slots in the whale's rest frame: pilot fish ahead of the head and out beside the
// flippers, juveniles just in front of the snout, remoras rigidly on the belly. The port has no
// access to the whale's skinned belly vertices here, so the remora slots are fixed belly points
// of the front half (side / up / along in the whale frame).
static osg::Vec3 twFishEscortTarget(const TwFishInst& f, bool rigidRemora)
{
    const TwFishWhale& w = g_fish.whale;
    const osg::Vec3 right(w.fwd.y(), -w.fwd.x(), 0.0f);
    osg::Vec3 p = w.pos + w.fwd * f.slotZ + right * f.slotX;
    p.z() += f.slotY;
    (void)rigidRemora;
    return p;
}
static void twFishAttachEscort(TwFishGroup& g, const TwFishWhale& w)
{
    // start at the slots (reference attachEscort)
    osg::Vec3 right(w.fwd.y(), -w.fwd.x(), 0.0f);
    for (size_t k = 0; k < g.fish.size(); ++k)
    {
        TwFishInst& f = g.fish[k];
        osg::Vec3 p = w.pos + w.fwd * f.slotZ + right * f.slotX;
        p.z() += f.slotY;
        if (p.z() > w.water - 0.45f) p.z() = w.water - 0.45f;
        f.pos = p; f.vel.set(0, 0, 0);
        f.head = w.fwd;
        f.panic = 0.0f;
    }
    g.ball = 0.0f;
    g.attached = true;
    g.center = w.pos;
}
static void twFishStepEscort(TwFishGroup& g, float dt)
{
    const TwFishWhale& w = g_fish.whale;
    const int n = (int)g.fish.size();
    const float surfacing = w.surfacing ? 1.0f : 0.0f;
    g.ball += (surfacing - g.ball) * std::min(1.0f, dt * (surfacing > 0.5f ? 1.5f : 0.3f));
    const osg::Vec3 right(w.fwd.y(), -w.fwd.x(), 0.0f);
    const bool remora = (g.mode == FM_REMORA);
    for (int a = 0; a < n; ++a)
    {
        TwFishInst& f = g.fish[a];
        osg::Vec3 target = twFishEscortTarget(f, remora);
        if (remora)
        {
            // holding on: rigid
            const osg::Vec3 old = f.pos;
            f.pos = target;
            f.vel = (f.pos - old) / std::max(dt, 1e-3f);
            f.head = w.fwd;
            continue;
        }
        // scatter: out from the whale's axis and down while it breaks the surface
        if (g.ball > 0.01f)
        {
            const osg::Vec3 axis = w.pos + w.fwd * f.slotZ;
            osg::Vec3 dxz = target - axis;
            const float dl = std::sqrt(dxz.x() * dxz.x() + dxz.y() * dxz.y()) + 1e-3f;
            const float k = g.ball * (3.0f + 3.0f * f.seed);
            target.x() += dxz.x() / dl * k;
            target.y() += dxz.y() / dl * k;
            target.z() -= g.ball * (1.5f + 2.0f * f.seed);
        }
        target.z() = std::min(target.z(), w.water - 0.45f);
        const float L = f.size;
        osg::Vec3 v = f.vel;
        // spring toward the slot, matching the whale's own velocity
        const float kP = 1.8f, kD = 1.6f;
        v += ((target - f.pos) * kP + (w.vel - v) * kD) * dt;
        const float vmax = g.burst * L + w.vel.length();
        const float vl = v.length();
        if (vl > vmax && vl > 1e-6f) v *= (vmax / vl);
        f.pos += v * dt;
        if (f.pos.z() > w.water - 0.35f) f.pos.z() = w.water - 0.35f;
        f.vel = v;
    }
    g.center = w.pos;
    twFishPose(g, dt);
}

// ------------------------------------------------------------------------- one sim step (group)
static void twFishStepGroup(TwFishGroup& g, float dt, const osg::Vec3& eye, bool log)
{
    const int n = (int)g.fish.size();
    if (n <= 0) return;
    const float water = g_fish.level;
    unsigned int& rng = g.rng;

    // group centre / radius (reference stepGroup)
    {
        osg::Vec3 c(0, 0, 0);
        for (int k = 0; k < n; ++k) c += g.fish[k].pos;
        c *= (1.0f / (float)n);
        g.center = c;
        float r2 = 0.0f;
        const int stride = std::max(1, n >> 4);
        for (int k = 0; k < n; k += stride)
        {
            const osg::Vec3 d = g.fish[k].pos - g.center;
            r2 = std::max(r2, d.length2());
        }
        g.radius = std::sqrt(r2) + 2.0f;
    }
    g.timer -= dt;
    g.alarm = std::max(0.0f, g.alarm - dt);
    if (g.mode == FM_BAIT) { twFishStepBait(g, dt, eye, log); return; }
    if (g.mode == FM_ESCORT || g.mode == FM_REMORA)
    {
        if (g_fish.whale.active && g.attached) twFishStepEscort(g, dt);
        return;
    }

    const bool roams = g.mode != FM_MILL && g.mode != FM_HOVER && g.mode != FM_PILE
                    && g.mode != FM_LURK;
    {
        const float gx = g.goal.x() - g.center.x(), gy = g.goal.y() - g.center.y();
        if (g.timer <= 0.0f || (roams && gx * gx + gy * gy < 1.5f))
            twFishRetarget(g, false, 0.0f, 0.0f);
    }

    // jacks hunt the bait ball when it is near
    const TwFishGroup* hunt = NULL;
    if (g.mode == FM_PATROL)
    {
        for (size_t bi = 0; bi < g_fish.groups.size(); ++bi)
        {
            const TwFishGroup& b = g_fish.groups[bi];
            if (b.mode != FM_BAIT || !b.active) continue;
            const float dx = b.center.x() - g.center.x(), dy = b.center.y() - g.center.y();
            if (std::sqrt(dx * dx + dy * dy) < 30.0f) { hunt = &b; break; }
        }
    }

    // turtle: up to the surface for a breath now and then
    if (g.mode == FM_TURTLE)
    {
        g.breath -= dt;
        if (g.breath < 0.0f && g.breath + dt >= 0.0f)
        {
            g.goal.set(g.center.x() + g.heading.x() * 4.0f, g.center.y() + g.heading.y() * 4.0f,
                       g.ceiling);
            g.timer = 14.0f;
            g.breathing = true;
            ++g_fish.breathCount;
            if (log)
            {
                char buf[96];
                std::snprintf(buf, sizeof(buf), "surface=%.2f dive=%.1f", g.ceiling, 12.0f);
                twFishLogEvent("turtle-breath", g, buf);
            }
        }
        if (g.breath < -12.0f)
        {
            g.breath = g_fish.fast ? 8.0f + rng / 4294967296.0f * 6.0f
                                   : 40.0f + twFishRnd(rng) * 50.0f;
            g.breathing = false;
            twFishRetarget(g, false, 0.0f, 0.0f);
        }
    }

    // stingray: rests on the sand now and then
    if (g.mode == FM_GLIDE)
    {
        if (g.rest > 0.0f) g.rest -= dt;
        else if (twFishRnd(rng) < dt * 0.02f) g.rest = 6.0f + twFishRnd(rng) * 12.0f;
    }

    // the diver (note: `near` / `far` are Windows macros in windef.h -- never use those names)
    float nearDiver = 0.0f;
    {
        const osg::Vec3 d = g.center - eye;
        const float d2 = d.length2();
        const float reach = g.flee + 4.0f;
        const float rr = reach + 20.0f + g.radius;
        nearDiver = d2 < rr * rr ? 1.0f : 0.0f;
        if (nearDiver > 0.5f && g.alarm <= 0.0f && d2 < reach * reach && roams)
        {
            g.alarm = 4.0f;
            g.rest = 0.0f;
            twFishRetarget(g, true, g.center.x() - eye.x(), g.center.y() - eye.y());
        }
    }

    // neighbours (symmetric, within the group; reference boids)
    const float nbrR = g.nbr * g.lenMax, sepR = g.sep * g.lenMax;
    const float nbr2 = nbrR * nbrR, sep2 = sepR * sepR;
    for (int a = 0; a < n; ++a)
    {
        g.accSep[a].set(0, 0, 0); g.accAli[a].set(0, 0, 0); g.accCoh[a].set(0, 0, 0);
        g.nbrCount[a] = 0;
    }
    if (n > 1 && (g.wAli > 0.0f || g.wCoh > 0.0f || g.wSep > 0.0f))
    {
        const int stride = n > 60 ? 7 : 1;
        for (int a = 0; a < n; ++a)
        {
            for (int b = a + 1; b < n; b += stride)
            {
                const osg::Vec3 dv = g.fish[b].pos - g.fish[a].pos;
                const float d2 = dv.length2();
                if (d2 > nbr2) continue;
                ++g.nbrCount[a]; ++g.nbrCount[b];
                g.accAli[a] += g.fish[b].vel; g.accAli[b] += g.fish[a].vel;
                g.accCoh[a] += dv; g.accCoh[b] -= dv;
                if (d2 < sep2)
                {
                    const float d = std::sqrt(d2) + 1e-4f;
                    const float f = (sepR - d) / (sepR * d);
                    g.accSep[a] -= dv * f; g.accSep[b] += dv * f;
                }
            }
        }
    }

    const float t = g_fish.totalTime;
    const float flee = g.flee, flee2 = flee * flee;
    const bool hasPiles = !g.pileIdx.empty();
    for (int a = 0; a < n; ++a)
    {
        TwFishInst& f = g.fish[a];
        const float L = f.size;
        osg::Vec3 x = f.pos, v = f.vel;

        // a leaping mullet flies (and falls back) on its own
        if (f.jump > 1)
        {
            v.z() -= 9.81f * dt;
            x += v * dt;
            if (x.z() < water - 0.05f && v.z() < 0.0f)
            {
                f.jump = 0;
                twFishSplash(x.x(), x.y(), v.x(), v.y(), L, 1.4f);
                v.x() *= 0.5f; v.y() *= 0.5f; v.z() *= 0.3f;
                if (log)
                {
                    char buf[96];
                    std::snprintf(buf, sizeof(buf), "land x=%.1f y=%.1f", x.x(), x.y());
                    twFishLogEvent("mullet-land", g, buf);
                }
            }
            f.pos = x; f.vel = v;
            continue;
        }

        const float cruise = g.cruise * L * f.speedMul;
        osg::Vec3 acc = g.accSep[a] * g.wSep;
        const int c = g.nbrCount[a];
        if (c > 0)
        {
            const float inv = 1.0f / (float)c;
            acc += (g.accAli[a] * inv - v) * g.wAli + g.accCoh[a] * inv * g.wCoh;
        }

        // goal per behaviour
        float tx = g.goal.x(), ty = g.goal.y(), tz = g.goal.z();
        float want = cruise;
        const float s = f.seed;
        if (g.mode == FM_MILL || g.mode == FM_PAIR)
        {
            // slow circling around the coral head
            const float ang = t * (g.mode == FM_PAIR ? 0.25f : 0.12f) * g.spin + s * 0.8f;
            const float rad = g.homeRadius * (0.5f + 0.5f * s);
            tx = g.home.x() + std::cos(ang) * rad;
            ty = g.home.y() + std::sin(ang) * rad;
            tz = g.home.z() + (s - 0.5f) * 0.4f;
        }
        else if (g.mode == FM_HOVER)
        {
            // hold a spot above the coral head, darting now and then
            const float ang = s * 6.2831853f + std::sin(t * 0.3f + s * 9.0f) * 0.4f;
            const float rad = g.homeRadius * std::sqrt(s);
            tx = g.home.x() + std::cos(ang) * rad;
            ty = g.home.y() + std::sin(ang) * rad;
            tz = g.home.z() + (std::fmod(s * 7.3f, 1.0f) - 0.5f) * 0.8f;
            want = cruise * (0.3f + 0.7f * std::max(0.0f, std::sin(t * 0.8f + s * 20.0f)));
        }
        else if (g.mode == FM_PILE && hasPiles)
        {
            // circling the pile it belongs to, at its own height
            int pi = (int)f.slotR;
            if (pi < 0 || pi >= (int)g.pileIdx.size()) pi = 0;
            const TwFishPile& pl = g_fish.piles[g.pileIdx[pi]];
            const float ang = t * 0.2f * g.spin * (0.7f + s * 0.6f) + s * 6.2831853f;
            const float rad = 0.5f + g.homeRadius * (0.4f + 0.6f * s);
            tx = pl.x + std::cos(ang) * rad;
            ty = pl.y + std::sin(ang) * rad;
            const float fl = twFishFloor(tx, ty);
            tz = fl + 0.18f + 0.3f + (g.ceiling - fl)
               * (g.depthA + (g.depthB - g.depthA) * std::fmod(s * 5.7f, 1.0f));
        }
        else if (g.mode == FM_LURK)
        {
            // hangs by its coral head, turning slowly
            tx = g.home.x() + std::cos(t * 0.05f + s * 6.0f) * g.homeRadius;
            ty = g.home.y() + std::sin(t * 0.05f + s * 6.0f) * g.homeRadius;
            tz = g.home.z();
            want = cruise * 0.6f;
        }
        else if (hunt)
        {
            // jacks: circle the bait ball, now and then a pass through it
            const float ang = t * 0.35f * g.spin + s * 6.2831853f;
            const bool dash = std::sin(t * 0.4f + s * 11.0f) > 0.8f;
            const float rad = dash ? 0.5f : 5.0f + 2.0f * s;
            tx = hunt->center.x() + std::cos(ang) * rad;
            ty = hunt->center.y() + std::sin(ang) * rad;
            tz = hunt->center.z() + (s - 0.5f) * 2.0f;
            want = cruise * (dash ? 2.2f : 1.3f);
        }
        else if (g.mode == FM_GLIDE && g.rest > 0.0f)
        {
            // resting on the sand
            tx = x.x(); ty = x.y();
            tz = twFishFloor(x.x(), x.y()) + 0.04f;
            want = 0.0f;
        }

        osg::Vec3 d(tx - x.x(), ty - x.y(), tz - x.z());
        float dl = std::sqrt(d.x() * d.x() + d.y() * d.y() + d.z() * d.z()) + 1e-6f;
        const float arrive = std::min(1.0f, dl / std::max(0.3f, L * 4.0f));
        acc += (d * (want * arrive / dl) - v) * g.wGoal;

        // flee from the diver (horizontally for fish near the surface)
        float panic = std::max(0.0f, f.panic - dt * 0.5f);
        if (nearDiver > 0.5f)
        {
            osg::Vec3 dcam = x - eye;
            const float d2 = dcam.length2();
            if (d2 < flee2)
            {
                const float dd = std::sqrt(d2) + 1e-4f;
                const float k = 1.0f - dd / flee;
                const float ff = (k * k * 12.0f + k * 3.0f) * g.accel;
                acc.x() += dcam.x() / dd * ff;
                acc.y() += dcam.y() / dd * ff;
                acc.z() += dcam.z() / dd * ff * 0.4f;
                panic = std::max(panic, std::min(1.0f, k * 1.8f));
                g.rest = 0.0f;
            }
        }
        f.panic = panic;

        // bottom below and the surface above
        const float floorH = twFishFloor(x.x(), x.y());
        const float clear = (g.mode == FM_GLIDE) ? 0.03f : 0.18f + L * 0.8f;
        const float bottom = floorH + clear;
        if (x.z() < bottom) acc.z() += (bottom - x.z()) * 8.0f;
        // shallow water ahead (or the breakers): turn back
        const float lx = x.x() + v.x() * 0.7f, ly = x.y() + v.y() * 0.7f;
        const bool shallow = twFishDepthAt(lx, ly) < g.minDepth;
        if (shallow) { acc.x() -= v.x() * 3.0f; acc.y() -= v.y() * 3.0f; }
        // ceiling; fish prefer to swim level (except the turtle)
        const bool rising = (f.jump > 0);
        if (x.z() > g.ceiling - 0.3f && !(g.mode == FM_JUMPER && rising))
            acc.z() -= (x.z() - (g.ceiling - 0.3f)) * 8.0f;
        if (g.mode != FM_TURTLE) acc.z() -= v.z() * 1.5f;
        // mullet: rising to the surface for a leap
        if (rising) { acc.z() += 6.0f; want = cruise * 2.5f; }

        const float amax = g.accel * L * 4.0f * (1.0f + panic * 3.0f) * (rising ? 3.0f : 1.0f);
        const float al = acc.length();
        if (al > amax) acc *= (amax / al);
        v += acc * dt;
        const float speed = v.length() + 1e-6f;
        const float vmax = (g.maxSpeed + (g.burst - g.maxSpeed) * panic) * L * (rising ? 2.0f : 1.0f);
        const float vmin = (g.mode == FM_HOVER || g.mode == FM_SOLO || g.mode == FM_MILL
                         || g.mode == FM_LURK || g.mode == FM_PILE || g.mode == FM_GLIDE)
                        ? 0.0f : cruise * 0.3f;
        const float sc = speed > vmax ? vmax / speed : (speed < vmin ? vmin / speed : 1.0f);
        v *= sc;
        if (!rising)
        {
            const float hs = std::sqrt(v.x() * v.x() + v.y() * v.y());
            const float vyMax = (g.mode == FM_TURTLE ? 0.3f : 0.15f) + hs * 0.4f;
            v.z() = twFishClamp(v.z(), -vyMax, vyMax);
        }
        float nx = x.x() + v.x() * dt, ny = x.y() + v.y() * dt;
        if (shallow && twFishDepthAt(nx, ny) < g.minDepth)
        {
            nx = x.x(); ny = x.y();
            v.x() *= -0.5f; v.y() *= -0.5f;
        }
        const float btm = floorH + ((g.mode == FM_GLIDE) ? 0.02f : 0.18f);
        float nz = x.z() + v.z() * dt;
        if (rising && nz > water - 0.25f)
        {
            // break the surface: fly
            f.jump = 2;
            const float hs = std::sqrt(v.x() * v.x() + v.y() * v.y()) + 1e-6f;
            const float k = (1.8f + twFishRnd(rng) * 0.8f) / hs;
            v.x() *= k; v.y() *= k;
            v.z() = 3.0f + twFishRnd(rng) * 0.8f;
            twFishSplash(nx, ny, v.x(), v.y(), L, 0.6f);
            ++g_fish.leapCount;
            if (log)
            {
                char buf[128];
                std::snprintf(buf, sizeof(buf), "out x=%.1f y=%.1f vz=%.2f L=%.2f",
                              nx, ny, v.z(), L);
                twFishLogEvent("mullet-leap", g, buf);
            }
        }
        else if (nz > g.ceiling) { nz = g.ceiling; if (v.z() > 0.0f) v.z() = 0.0f; }
        if (nz < btm) { nz = btm; if (v.z() < 0.0f) v.z() = 0.0f; }

        f.pos.set(nx, ny, nz);
        f.vel = v;
    }

    // mullet: now and then a small burst of the school rises for a leap (the reference picks one
    // fish; M2 lets 1..3 surface fish go together so the leap reads from a distance)
    if (g.mode == FM_JUMPER)
    {
        g.jumpTimer -= dt;
        if (g.jumpTimer <= 0.0f)
        {
            g.jumpTimer = g_fish.fast ? 1.8f + twFishRnd(rng) * 2.4f : 4.0f + twFishRnd(rng) * 10.0f;
            const int want = g_fish.fast ? 2 : 1;
            int launched = 0;
            for (int tries = 0; tries < 12 && launched < want; ++tries)
            {
                const int i = (int)(twFishRnd(rng) * n) % n;
                TwFishInst& f = g.fish[i];
                if (f.jump != 0 || f.pos.z() <= -2.5f) continue;
                f.jump = 1;
                ++launched;
            }
            if (log && launched > 0)
            {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "rising=%d", launched);
                twFishLogEvent("mullet-rise", g, buf);
            }
        }
    }

    // the group's heading (for surface runs)
    {
        const float vx = g.goal.x() - g.center.x(), vy = g.goal.y() - g.center.y();
        const float vl = std::sqrt(vx * vx + vy * vy);
        if (vl > 0.5f) g.heading.set(vx / vl, vy / vl, 0.0f);
    }

    twFishPose(g, dt);
}

// ------------------------------------------------------------------------- one simulation step
static void twFishStep(float dt, const osg::Vec3& eye)
{
    if (dt <= 0.0f) return;
    g_fish.totalTime += dt;
    const float SIM_RANGE = 65.0f;
    for (size_t gi = 0; gi < g_fish.groups.size(); ++gi)
    {
        TwFishGroup& g = g_fish.groups[gi];
        if (g.mode != g_fish.modeFilter && g_fish.modeFilter >= 0) { g.active = false; continue; }
        const bool was = g.active;
        bool active;
        if (g.mode == FM_ESCORT || g.mode == FM_REMORA)
        {
            const float dx = g_fish.whale.pos.x() - eye.x(), dy = g_fish.whale.pos.y() - eye.y();
            active = g_fish.whale.active && std::sqrt(dx * dx + dy * dy) < SIM_RANGE + 20.0f;
            if (active && !was) twFishAttachEscort(g, g_fish.whale);
        }
        else
        {
            const float dx = g.center.x() - eye.x(), dy = g.center.y() - eye.y();
            active = std::sqrt(dx * dx + dy * dy) < SIM_RANGE + g.radius;
        }
        g.active = active;
        if (!active) continue;
        twFishStepGroup(g, dt, eye, true);
    }
}

// ------------------------------------------------------------------------- mesh rebuild
// Fixed culling box for the school mesh: the vertex storage is a fixed-size pool, so OSG's own
// bound would cover the whole pool (and the zeros past the current count); the fish themselves are
// only ever built within the reef / bay region covered by this box.
struct TwFishGeometry : public osg::Geometry
{
    osg::BoundingBox box;
    TwFishGeometry()
        : box(osg::Vec3(10.0f, 0.0f, -25.0f), osg::Vec3(170.0f, 190.0f, 3.0f)) {}
    TwFishGeometry(const TwFishGeometry& rhs, const osg::CopyOp& op = osg::CopyOp::SHALLOW_COPY)
        : osg::Geometry(rhs, op), box(rhs.box) {}
    osg::Object* cloneType() const { return new TwFishGeometry(); }
    osg::Object* clone(const osg::CopyOp& op) const { return new TwFishGeometry(*this, op); }
    osg::BoundingBox computeBoundingBox() const { return box; }
#if OSG_VERSION_GREATER_THAN(3, 3, 0)
    osg::BoundingSphere computeBound() const
    { return osg::BoundingSphere(box.center(), box.radius()); }
#else
    osg::BoundingBox computeBound() const { return box; }
#endif
};

static float twFishBandFade(float d, float start, float end)
{
    float t = (d - start) / std::max(end - start, 1e-6f);
    t = twFishClamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

struct TwFishDraw { int gi, fi, lod; float fade; bool outgoing; };
static std::vector<TwFishDraw> g_fishDraws;
static const float TW_FISH_LOD_PX[3] = { 320.0f, 80.0f, 22.0f };
static const float TW_FISH_LOD_BAND = 1.15f;
static const float TW_FISH_RANGE = 45.0f;

static void twFishBuild(const osg::Vec3& eye, float pixelsPerRadian, const osg::Matrixf& viewProj,
                        float halfW, float halfH)
{
    const float RANGE = TW_FISH_RANGE;
    g_fish.visibleFish = 0;
    g_fish.screenFish = 0;
    g_fish.drawnFish = 0;
    g_fish.culledFish = 0;
    g_fish.nSamples = 0;
    g_fishDraws.clear();
    const float farD = RANGE * 0.9f;   // `far` is a Windows macro

    // ---- pass 1: cull + LOD selection (and the draw list with the cross-fade levels) -----------
    for (size_t gi = 0; gi < g_fish.groups.size(); ++gi)
    {
        TwFishGroup& g = g_fish.groups[gi];
        if (!g.active) continue;
        if (g.mode != g_fish.modeFilter && g_fish.modeFilter >= 0) continue;
        // whole group out of range / view (reference cull)
        const float gd = (g.center - eye).length();
        bool groupVisible = (gd <= RANGE + g.radius);
        if (groupVisible)
        {
            const osg::Vec4 c = osg::Vec4(g.center, 1.0f) * viewProj;
            if (c.w() <= 0.05f) groupVisible = false;
            else
            {
                const float sx = c.x() / c.w(), sy = c.y() / c.w();
                const float mx = (g.radius + 2.0f) * pixelsPerRadian / std::max(gd, 0.1f) / std::max(halfW, 1.0f);
                const float my = (g.radius + 2.0f) * pixelsPerRadian / std::max(gd, 0.1f) / std::max(halfH, 1.0f);
                if (sx < -1.0f - mx || sx > 1.0f + mx || sy < -1.0f - my || sy > 1.0f + my) groupVisible = false;
            }
        }
        for (size_t i = 0; i < g.fish.size(); ++i)
        {
            const TwFishInst& f = g.fish[i];
            const float d = (f.pos - eye).length();
            if (d > RANGE + f.size) continue;
            ++g_fish.visibleFish;          // active-group fish physically inside the draw range
            if (!groupVisible) { ++g_fish.culledFish; continue; }
            const float px = f.size * pixelsPerRadian / std::max(d, 0.1f);
            if (px < 1.2f) continue;
            // frustum: project the centre, allow its screen radius as margin
            const osg::Vec4 clip = osg::Vec4(f.pos, 1.0f) * viewProj;
            if (clip.w() <= 0.05f) continue;
            const float sx = clip.x() / clip.w(), sy = clip.y() / clip.w();
            const float radPx = 0.8f * f.size * pixelsPerRadian / std::max(d, 0.1f);
            if (sx < -1.0f - radPx / std::max(halfW, 1.0f) || sx > 1.0f + radPx / std::max(halfW, 1.0f)
             || sy < -1.0f - radPx / std::max(halfH, 1.0f) || sy > 1.0f + radPx / std::max(halfH, 1.0f))
            {
                ++g_fish.culledFish;
                continue;
            }
            if (sx > -1.0f && sx < 1.0f && sy > -1.0f && sy < 1.0f)
            {
                ++g_fish.screenFish;
                if (g_fish.nSamples < 8 && sy > 0.05f)
                {
                    TwFishCtx::Sample& sm = g_fish.samples[g_fish.nSamples++];
                    sm.ndcX = sx; sm.ndcY = sy; sm.size = f.size; sm.model = g.model; sm.mode = g.mode;
                    sm.px = f.pos.x(); sm.py = f.pos.y(); sm.pz = f.pos.z(); sm.dist = d;
                }
            }
            const int lod = (px > TW_FISH_LOD_PX[0]) ? 0 : (px > TW_FISH_LOD_PX[1]) ? 1
                          : (px > TW_FISH_LOD_PX[2]) ? 2 : 3;
            if (g_fish.lodFade && d > farD)
            {
                // fade out over the last tenth of the draw range
                TwFishDraw dr; dr.gi = (int)gi; dr.fi = (int)i; dr.lod = lod;
                dr.fade = 1.0f - twFishBandFade(d, farD, RANGE + f.size);
                dr.outgoing = false;
                g_fishDraws.push_back(dr);
            }
            else if (g_fish.lodFade && lod < 3 && px < TW_FISH_LOD_PX[lod] * TW_FISH_LOD_BAND)
            {
                // cross-fade over a band before each switch: both levels are drawn, the fragment
                // dither keeps complementary Bayer cells of each
                const float ffd = twFishBandFade(-px, -TW_FISH_LOD_PX[lod] * TW_FISH_LOD_BAND,
                                                 -TW_FISH_LOD_PX[lod]);
                TwFishDraw a; a.gi = (int)gi; a.fi = (int)i; a.lod = lod; a.fade = ffd; a.outgoing = true;
                g_fishDraws.push_back(a);
                TwFishDraw b = a; b.lod = lod + 1; b.outgoing = false;
                g_fishDraws.push_back(b);
            }
            else
            {
                TwFishDraw dr; dr.gi = (int)gi; dr.fi = (int)i; dr.lod = lod; dr.fade = 1.0f; dr.outgoing = false;
                g_fishDraws.push_back(dr);
            }
        }
    }

    // ---- vertex storage (fixed size: resizing per frame breaks the client-array draw path) -----
    // Custom attributes are kept to the three slots that are free in the aliased table (4 = aData,
    // 5 = rest local + pattern, 6 = seed / size / LOD fade) -- slots 8..15 are the texture-unit
    // aliases and putting vertex arrays there crashed the driver in State::applyVertexAttributes.
    // The per-species material table goes through the fishTbl* uniform arrays (set in twFishCreate).
    if (!g_fish.vpos.valid())
    {
        g_fish.vpos = new osg::Vec3Array; g_fish.vnrm = new osg::Vec3Array;
        g_fish.vdata = new osg::Vec4Array;
        g_fish.vlocal = new osg::Vec4Array; g_fish.vcol = new osg::Vec4Array;
        g_fish.vinfo = new osg::Vec4Array;
        g_fish.vdraw = new osg::DrawArrays(GL_TRIANGLES, 0, 0);
        g_fish.vpos->setDataVariance(osg::Object::DYNAMIC);
        g_fish.vnrm->setDataVariance(osg::Object::DYNAMIC);
        g_fish.vdata->setDataVariance(osg::Object::DYNAMIC);
        g_fish.vlocal->setDataVariance(osg::Object::DYNAMIC);
        g_fish.vcol->setDataVariance(osg::Object::DYNAMIC);
        g_fish.vinfo->setDataVariance(osg::Object::DYNAMIC);
        g_fish.vpos->resize(TW_FISH_MAXV);
        g_fish.vnrm->resize(TW_FISH_MAXV);
        g_fish.vdata->resize(TW_FISH_MAXV);
        g_fish.vlocal->resize(TW_FISH_MAXV);
        g_fish.vcol->resize(TW_FISH_MAXV);
        g_fish.vinfo->resize(TW_FISH_MAXV);
    }
    // The arrays are created lazily on the first update, AFTER twFishCreate() built the Geometry.
    // Without re-attaching them here the drawable had a null vertex array and no primitive set: it
    // was "drawn" (a no-op) every frame and never produced a pixel. The primitives are a plain
    // DrawArrays over the de-indexed mesh (DrawElements with a client index pointer while another
    // material's element buffer is bound draws nothing on this driver).
    if (g_fish.geo.valid())
    {
        g_fish.geo->setVertexArray(g_fish.vpos.get());
        g_fish.geo->setNormalArray(g_fish.vnrm.get(), osg::Array::BIND_PER_VERTEX);
        g_fish.geo->setColorArray(g_fish.vcol.get(), osg::Array::BIND_PER_VERTEX);
        g_fish.geo->setVertexAttribArray(4, g_fish.vdata.get(), osg::Array::BIND_PER_VERTEX);
        g_fish.geo->setVertexAttribArray(5, g_fish.vlocal.get(), osg::Array::BIND_PER_VERTEX);
        g_fish.geo->setVertexAttribArray(6, g_fish.vinfo.get(), osg::Array::BIND_PER_VERTEX);
        if (g_fish.geo->getNumPrimitiveSets() == 0) g_fish.geo->addPrimitiveSet(g_fish.vdraw.get());
        else g_fish.geo->setPrimitiveSet(0, g_fish.vdraw.get());
    }

    if (std::getenv("TW_FISHDBG")) std::fprintf(stderr, "[fishdbg] attribs attached\n");
    // ---- pass 2: expand the draw list into the de-indexed vertex arrays -----------------------
    osg::Vec3* P = &(*g_fish.vpos)[0];
    osg::Vec3* Nn = &(*g_fish.vnrm)[0];
    osg::Vec4* Lp = &(*g_fish.vlocal)[0];
    osg::Vec4* C = &(*g_fish.vcol)[0];
    osg::Vec4* D = &(*g_fish.vdata)[0];
    osg::Vec4* Inf = &(*g_fish.vinfo)[0];
    (void)C; (void)D; (void)Inf; (void)Lp;
    int vb = 0;
    osg::BoundingBox fishBB;
    for (size_t di = 0; di < g_fishDraws.size(); ++di)
    {
        const TwFishDraw& dr = g_fishDraws[di];
        TwFishGroup& g = g_fish.groups[dr.gi];
        const TwFishInst& f = g.fish[dr.fi];
        const TwFishModel& model = g_fish.models[g.model];
        const TwFishMat& mat = model.mat;
        const TwFishModel::Lod& L = model.lod[dr.lod];
        if (vb + L.ni > TW_FISH_MAXV) break;
        // orientation: local +Y is the body axis, +Z up, +X lateral
        const float hl = f.head.length();
        const osg::Vec3 h = (hl > 1e-5f) ? f.head * (1.0f / hl) : osg::Vec3(0, 1, 0);
        const float yaw = std::atan2(-h.x(), h.y());
        const float pitch = std::asin(twFishClamp(h.z(), -1.0f, 1.0f));
        const osg::Quat q = osg::Quat(yaw, osg::Vec3(0, 0, 1)) * osg::Quat(pitch, osg::Vec3(1, 0, 0))
                          * osg::Quat(f.roll, osg::Vec3(0, 1, 0));
        const float amp = f.ampNow;
        const float ph = f.phase;
        const float bend = f.bend;
        const float sz = f.size;
        const bool eagle = (mat.pattern == 19);
        for (int k = 0; k < L.ni; ++k)
        {
            const float* a = L.verts + (size_t)L.idx[k] * 13;
            const float u = a[9];
            const int part = (int)std::floor(a[10] + 0.01f);
            const float dside = a[11];
            const float dh = a[12];
            // reference fishSwimOffset, in the exported local model frame (+X lateral, +Y body,
            // +Z up): the wave and bend are lateral, the pectoral scull is lateral, the ray disc
            // undulates up, the turtle flipper strokes in the body/up plane.
            const float ux = twFishClamp(u * 4.0f, 0.0f, 1.0f);
            const float us = ux * ux * (3.0f - 2.0f * ux);       // smoothstep(0, 0.25, u)
            const float env = (u * u * 0.85f + 0.08f) * (us * 0.7f + 0.3f);
            const float lat = std::sin(ph - u * 5.6f) * env * amp + bend;
            float ox = 0.0f, oy = 0.0f, oz = 0.0f;               // local rest offsets
            const bool isDisc = (part == 15), isFlip = (part == 19);
            const bool turtle = (part > 16);                     // CARAPACE 17, SKIN 18, FLIPPER 19
            if (isDisc)
            {
                const float kk = eagle ? 8.0f : 1.2f;
                oz = std::sin(ph - u * kk) * std::pow(std::max(dside, 0.0f), 1.6f) * amp;
            }
            else if (isFlip)
            {
                const bool front = (dh < 1.5f);
                oy = std::cos(ph) * (front ? 0.14f : 0.0f) * dside;
                oz = std::sin(ph) * (front ? 0.30f : 0.07f) * dside;
            }
            else if (!turtle)
            {
                ox = lat;
                if (part == 5) ox += std::sin(ph * 0.7f + 1.3f) * dside * 0.035f * (a[0] > 0.0f ? 1.0f : -1.0f);
            }
            const osg::Vec3 p((a[0] + ox) * sz, (a[1] + oy) * sz, (a[2] + oz) * sz);
            const osg::Vec3 w = f.pos + q * p;
            const osg::Vec3 n = q * osg::Vec3(a[3], a[4], a[5]);
            P[vb] = w;
            Nn[vb] = n;
            C[vb].set(a[6], a[7], a[8], 1.0f);
            D[vb].set(a[9], a[10], a[11], a[12]);
            Lp[vb].set(a[0], a[1], a[2], (float)mat.pattern);
            Inf[vb].set(f.seed, sz, dr.fade, dr.outgoing ? 1.0f : 0.0f);
            fishBB.expandBy(w);
            ++vb;
        }
        ++g_fish.drawnFish;
    }
    g_fish.vertexCount = vb;
    g_fish.triCount = vb / 3;
    g_fish.vdraw->setCount(vb);
    if (vb > 0)
    {
        g_fish.vpos->dirty();
        g_fish.vnrm->dirty();
        g_fish.vdata->dirty();
        g_fish.vlocal->dirty();
        g_fish.vcol->dirty();
        g_fish.vinfo->dirty();
    }
    // The culling box is fixed (TwFishGeometry::computeBoundingBox), so no per-frame dirtyBound.
    if (g_fish.log)
    {
        static int bn = 0;
        if ((bn++ % 240) == 0)
            OSG_NOTICE << "[Tidewater] fish bounds: geode r=" << g_fish.geode->getBound().radius()
                       << " geo r=" << g_fish.geo->getBound().radius()
                       << " vpos=" << g_fish.vpos->size() << std::endl;
    }
}

// ------------------------------------------------------------------------- create / load
static bool twFishLoad(const std::string& dir)
{
    const char* modeEnv = std::getenv("TW_FISHMODE");
    g_fish.modeFilter = modeEnv ? twFishModeFromName(modeEnv) : -1;
    {
        const char* e = std::getenv("TW_FISHLOG");
        g_fish.log = e && e[0] && e[0] != '0';
        g_fish.fast = std::getenv("TW_FISHFAST") != NULL;
        const char* l = std::getenv("TW_FISHLOD");
        g_fish.lodFade = !(l && l[0] == '0');
        const char* mt = std::getenv("TW_FISHMAT");
        g_fish.matOn = !(mt && mt[0] == '0');
        const char* ab = std::getenv("TW_FISHABOVE");
        g_fish.above = ab && ab[0] && ab[0] != '0';
        g_fish.level = 0.0f;
        g_fish.leapCount = g_fish.breathCount = g_fish.baitBalled = 0;
    }
    // ---- geometry --------------------------------------------------------------------------
    {
        FILE* fp = std::fopen((dir + "twfish.bin").c_str(), "rb");
        if (!fp) { OSG_WARN << "[Tidewater] fish bake missing" << std::endl; return false; }
        std::fseek(fp, 0, SEEK_END);
        const long size = std::ftell(fp);
        std::fseek(fp, 0, SEEK_SET);
        g_fish.geoBytes.resize((size_t)size);
        if (std::fread(g_fish.geoBytes.data(), 1, g_fish.geoBytes.size(), fp) != g_fish.geoBytes.size())
        { std::fclose(fp); return false; }
        std::fclose(fp);
        const unsigned char* d = g_fish.geoBytes.data();
        if (g_fish.geoBytes.size() < 16 || std::memcmp(d, "TWFISH01", 8) != 0)
        { OSG_WARN << "[Tidewater] fish bake has a bad header" << std::endl; return false; }
        const unsigned int nS = *(const unsigned int*)(d + 8);
        const size_t speciesBytes = 24;
        g_fish.models.resize(nS);
        for (unsigned int i = 0; i < nS; ++i)
        {
            const unsigned char* e = d + 16 + i * speciesBytes;
            char nm[17];
            std::memcpy(nm, e, 16);
            nm[16] = 0;
            g_fish.models[i].name = nm;
            g_fish.models[i].mat = twFishDefaultMat();
            twFishMatForModel(g_fish.models[i].name, g_fish.models[i].mat);
        }
        const unsigned char* lodTable = d + 16 + nS * speciesBytes;
        for (unsigned int i = 0; i < nS; ++i)
        {
            for (int l = 0; l < 4; ++l)
            {
                const unsigned char* e = lodTable + ((size_t)i * 4 + l) * 16;
                TwFishModel::Lod& lod = g_fish.models[i].lod[l];
                lod.nv = (int)*(const unsigned int*)(e);
                lod.ni = (int)*(const unsigned int*)(e + 4);
                lod.verts = (const float*)(d + *(const unsigned int*)(e + 8));
                lod.idx = (const unsigned int*)(d + *(const unsigned int*)(e + 12));
            }
        }
    }
    // ---- group layout ----------------------------------------------------------------------
    {
        FILE* fp = std::fopen((dir + "twfish_groups.txt").c_str(), "r");
        if (!fp) { OSG_WARN << "[Tidewater] fish groups table missing" << std::endl; return false; }
        char line[1024];
        while (std::fgets(line, sizeof(line), fp))
        {
            if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
            char name[32], modelName[32];
            TwFishGroup g;
            int n = std::sscanf(line, "%31s %d %f %f %f %f %f %d %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %31s",
                name, &g.count, &g.x, &g.z, &g.r, &g.bandMin, &g.bandMax, &g.mode,
                &g.lenMin, &g.lenMax, &g.cruise, &g.maxSpeed, &g.burst, &g.accel,
                &g.sep, &g.nbr, &g.wSep, &g.wAli, &g.wCoh, &g.wGoal, &g.flee,
                &g.depthA, &g.depthB, &g.homeRadius, &g.amp, &g.freqA, &g.freqB,
                &g.ceiling, &g.minDepth, modelName);
            if (n < 30) continue;
            // reference frame (x east, z south, y up) -> local frame (x = -x_ref, y = z_ref, z = y_ref)
            g.x = -g.x;
            g.name = name;
            g.model = twFishModelIndex(modelName);
            if (g.model < 0 || g.count <= 0) continue;
            if (g.mode < 0 || g.mode >= FM_COUNT) g.mode = FM_SCHOOL;
            g.timer = 0.0f; g.alarm = 0.0f; g.ball = 0.0f; g.rest = 0.0f;
            g.attached = false; g.breathing = false; g.active = false; g.radius = 4.0f;
            g.pathIndex = 0; g.pathDir = 1;
            g.rng = 0x9e3779b9u ^ (unsigned int)(g_fish.groups.size() * 2654435761u + 23u);
            g.spin = twFishRnd(g.rng) < 0.5f ? 1.0f : -1.0f;
            g.breath = g_fish.fast ? 2.0f + twFishRnd(g.rng) * 2.0f : 30.0f + twFishRnd(g.rng) * 40.0f;
            g.jumpTimer = g_fish.fast ? 0.6f + twFishRnd(g.rng) * 1.6f : 3.0f + twFishRnd(g.rng) * 6.0f;
            g.home.set(g.x, g.z, twFishDepthFor(g, g.x, g.z, 0.5f));
            g.goal = g.home; g.center = g.home;
            {
                const float dir = twFishRnd(g.rng) * 6.2831853f;
                g.heading.set(std::cos(dir), std::sin(dir), 0.0f);
            }
            g_fish.groups.push_back(g);
        }
        std::fclose(fp);
    }
    // ---- pier piles (reference Fish.js layout: the wet piles around the T-head + the walkway) ----
    {
        g_fish.piles.clear();
        // reference coordinates: P = { x: 55, zStart: -64, zEnd: 40, width: 2.6, headWidth: 14,
        // headDepth: 7 }; local = (-x_ref, z_ref).
        const float off = 2.6f * 0.5f + 0.17f;
        for (float zr = -64.0f + 1.5f; zr < 40.0f - 7.0f; zr += 3.0f)
            for (int s = -1; s <= 1; s += 2)
                g_fish.piles.push_back(TwFishPile{ -(55.0f + s * off), zr });
        for (int k = 0; k < 5; ++k)
            for (int j = 0; j < 3; ++j)
            {
                static const float zs[3] = { 40.0f - 7.0f + 0.25f, 40.0f - 7.0f * 0.5f, 40.0f - 0.25f };
                const float xr = 55.0f - 14.0f * 0.5f + 0.3f + k * (14.0f - 0.6f) / 4.0f;
                g_fish.piles.push_back(TwFishPile{ -xr, zs[j] });
            }
        // wet piles: reference `depthAt(x, z) > 2.2` (terrain only, not the reef framework)
        std::vector<int> wet;
        for (size_t i = 0; i < g_fish.piles.size(); ++i)
            if (twFishDepthAt(g_fish.piles[i].x, g_fish.piles[i].y) > 2.2f) wet.push_back((int)i);
        for (size_t gi = 0; gi < g_fish.groups.size(); ++gi)
        {
            TwFishGroup& g = g_fish.groups[gi];
            if (g.mode != FM_PILE) continue;
            for (size_t w = 0; w < wet.size(); ++w)
            {
                const TwFishPile& p = g_fish.piles[wet[w]];
                const float dx = p.x - g.home.x(), dy = p.y - g.home.y();
                if (std::sqrt(dx * dx + dy * dy) < 5.0f) g.pileIdx.push_back(wet[w]);
            }
            if (g.pileIdx.empty())
            {
                // fall back to the home
                g.pileIdx.push_back((int)g_fish.piles.size());
                g_fish.piles.push_back(TwFishPile{ g.home.x(), g.home.y() });
            }
        }
    }
    // ---- floor grid ------------------------------------------------------------------------
    {
        FILE* fp = std::fopen((dir + "twreef_hf.bin").c_str(), "rb");
        if (fp)
        {
            std::fseek(fp, 0, SEEK_END);
            const long size = std::ftell(fp);
            std::fseek(fp, 0, SEEK_SET);
            g_fish.hfBytes.resize((size_t)size);
            if (std::fread(g_fish.hfBytes.data(), 1, g_fish.hfBytes.size(), fp) != g_fish.hfBytes.size())
                g_fish.hfBytes.clear();
            std::fclose(fp);
            if (g_fish.hfBytes.size() >= 32 && std::memcmp(g_fish.hfBytes.data(), "TWHF01", 6) == 0)
            {
                const unsigned char* d = g_fish.hfBytes.data();
                g_fish.hfX0 = *(const float*)(d + 8);
                g_fish.hfZ0 = *(const float*)(d + 12);
                g_fish.hfW = (int)*(const unsigned int*)(d + 16);
                g_fish.hfH = (int)*(const unsigned int*)(d + 20);
                g_fish.hfCell = *(const float*)(d + 24);
            }
        }
    }
    // ---- initial school state ---------------------------------------------------------------
    for (size_t gi = 0; gi < g_fish.groups.size(); ++gi)
    {
        TwFishGroup& g = g_fish.groups[gi];
        unsigned int rng = g.rng | 1u;
        const int n = g.count;
        const float spread = (g.mode == FM_SCHOOL || g.mode == FM_FRY || g.mode == FM_JUMPER) ? 1.5f
                           : (g.mode == FM_BAIT) ? 3.0f
                           : (g.mode == FM_SOLO || g.mode == FM_LURK || g.mode == FM_GLIDE
                              || g.mode == FM_TURTLE || g.mode == FM_CRUISE) ? 0.0f : 1.2f;
        g.fish.resize(n);
        for (int i = 0; i < n; ++i)
        {
            TwFishInst& f = g.fish[i];
            // reference initGroup: spread around the home, inside the depth band + min depth
            float x = g.home.x(), y = g.home.y();
            for (int t = 0; t < 10; ++t)
            {
                const float tx = g.home.x() + (twFishRnd(rng) - 0.5f) * spread * 2.0f;
                const float ty = g.home.y() + (twFishRnd(rng) - 0.5f) * spread * 2.0f;
                if (twFishDepthAt(tx, ty) > g.minDepth + 0.3f) { x = tx; y = ty; break; }
            }
            float z = g.home.z() + (twFishRnd(rng) - 0.5f) * spread * 0.5f;
            const float floorH = twFishFloor(x, y);
            // reference clampY(sp, x, z, y) = min(ceiling - 0.02, max(floor + FLOOR_CLEARANCE + 0.02, y))
            z = std::min(g.ceiling - 0.02f, std::max(floorH + 0.18f + 0.02f, z));
            f.pos.set(x, y, z);
            f.size = g.lenMin + (g.lenMax - g.lenMin) * twFishRnd(rng);
            f.depthFrac = g.depthA + (g.depthB - g.depthA) * twFishRnd(rng);
            {
                const float dir = std::atan2(g.heading.y(), g.heading.x()) + (twFishRnd(rng) - 0.5f) * 0.5f;
                const float s = g.cruise * f.size;
                f.vel.set(std::cos(dir) * s, std::sin(dir) * s, 0.0f);
                f.head.set(std::cos(dir), std::sin(dir), 0.0f);
            }
            f.phase = twFishRnd(rng) * 6.2831853f;
            f.speedMul = 0.85f + twFishRnd(rng) * 0.3f;
            f.seed = twFishRnd(rng);
            f.panic = 0.0f; f.bend = 0.0f; f.roll = 0.0f; f.jump = 0;
            f.ampNow = g.amp;
            // formation slots
            {
                const float u = twFishRnd(rng) * 2.0f - 1.0f;
                const float a = twFishRnd(rng) * 6.2831853f;
                const float rr = std::sqrt(std::max(0.0f, 1.0f - u * u));
                // reference slot (x, y up, z): keep the reference components; bait maps them to local
                f.slotX = rr * std::cos(a);
                f.slotY = u;
                f.slotZ = rr * std::sin(a);
                f.slotR = 0.45f + 0.55f * std::cbrt(twFishRnd(rng));
            }
            if (g.mode == FM_PILE && !g.pileIdx.empty())
            {
                int pi = (int)(twFishRnd(rng) * g.pileIdx.size());
                if (pi >= (int)g.pileIdx.size()) pi = 0;
                f.slotR = (float)pi;
            }
            if (g.mode == FM_ESCORT || g.mode == FM_REMORA)
            {
                const float side = twFishRnd(rng) < 0.5f ? -1.0f : 1.0f;
                const float r = twFishRnd(rng);
                if (g.mode == FM_REMORA)
                {
                    // rigid belly points of the front half
                    f.slotX = side * (0.55f + 0.9f * r);
                    f.slotY = -(0.65f + 0.5f * twFishRnd(rng));
                    f.slotZ = 2.0f + 2.6f * r;
                    f.slotR = 1.0f;
                }
                else if (g.name == "juvenile")
                {
                    f.slotX = side * (0.3f + 0.9f * r);
                    f.slotY = (twFishRnd(rng) - 0.6f) * 1.2f;
                    f.slotZ = 5.95f + 0.6f + 1.2f * twFishRnd(rng);
                    f.slotR = 0.0f;
                }
                else if (r < 0.55f)
                {
                    f.slotX = side * (0.4f + 1.8f * r);
                    f.slotY = (twFishRnd(rng) - 0.5f) * 1.6f;
                    f.slotZ = 5.95f + 1.2f + 2.8f * twFishRnd(rng);
                    f.slotR = 0.0f;
                }
                else
                {
                    const float along = 5.95f - 14.65f * (0.24f + 0.14f * twFishRnd(rng));
                    f.slotX = side * (4.6f + 2.2f * r);
                    f.slotY = (twFishRnd(rng) - 0.5f) * 1.4f;
                    f.slotZ = along;
                    f.slotR = 0.0f;
                }
            }
        }
        g.accSep.resize(n); g.accAli.resize(n); g.accCoh.resize(n); g.nbrCount.resize(n);
        g.rng = rng;
    }
    g_fish.ready = !g_fish.models.empty() && !g_fish.groups.empty();

    // ---- warm-up: the reference warms every group (its constructor's warmUp()); we step all
    // groups for a few seconds with the diver well clear so the schools settle and events start
    // on a natural clock. Events are not logged during the warm-up.
    {
        const bool saveLog = g_fish.log;
        g_fish.log = false;
        for (int k = 0; k < 240; ++k)
        {
            for (size_t gi = 0; gi < g_fish.groups.size(); ++gi)
            {
                TwFishGroup& g = g_fish.groups[gi];
                if (g.mode != g_fish.modeFilter && g_fish.modeFilter >= 0) continue;
                const osg::Vec3 away = g.home + osg::Vec3(0.0f, 0.0f, 30.0f);
                if (g.mode == FM_ESCORT || g.mode == FM_REMORA)
                {
                    if (g_fish.whale.active && g.attached) twFishStepGroup(g, 1.0f / 60.0f, away, false);
                }
                else twFishStepGroup(g, 1.0f / 60.0f, away, false);
            }
            g_fish.totalTime += 1.0f / 60.0f;
        }
        g_fish.totalTime = 0.0f;
        g_fish.log = saveLog;
    }

    // ---- census + mode distribution (keep the exact `Fish: 18 species, 62 groups, 1996
    // individuals` line the earlier reports / checks read) --------------------------------------
    g_fish.logModeGroups.assign(FM_COUNT, 0);
    g_fish.logModeFish.assign(FM_COUNT, 0);
    for (size_t gi = 0; gi < g_fish.groups.size(); ++gi)
    {
        const TwFishGroup& g = g_fish.groups[gi];
        ++g_fish.logModeGroups[g.mode]; g_fish.logModeFish[g.mode] += g.count;
    }
    OSG_NOTICE << "[Tidewater] Fish: " << g_fish.models.size() << " species, "
               << g_fish.groups.size() << " groups, "
               << [&]() { int n = 0; for (auto& g : g_fish.groups) n += g.count; return n; }()
               << " individuals" << std::endl;
    {
        std::string line;
        for (int m = 0; m < FM_COUNT; ++m)
        {
            if (!g_fish.logModeGroups[m]) continue;
            char b[64];
            std::snprintf(b, sizeof(b), "%s %d/%d", TW_FISH_MODE_NAMES[m], g_fish.logModeGroups[m],
                          g_fish.logModeFish[m]);
            if (!line.empty()) line += ", ";
            line += b;
        }
        OSG_NOTICE << "[Tidewater] fish modes (" << FM_COUNT << "): " << line << std::endl;
        if (g_fish.modeFilter >= 0)
            OSG_NOTICE << "[Tidewater] fish mode filter: " << TW_FISH_MODE_NAMES[g_fish.modeFilter]
                       << " (" << g_fish.logModeGroups[g_fish.modeFilter] << " groups, "
                       << g_fish.logModeFish[g_fish.modeFilter] << " fish)" << std::endl;
        if (g_fish.log)
        {
            for (size_t gi = 0; gi < g_fish.groups.size(); ++gi)
            {
                const TwFishGroup& g = g_fish.groups[gi];
                OSG_NOTICE << "[Tidewater] fish group " << gi << " " << g.name << " mode="
                           << TW_FISH_MODE_NAMES[g.mode] << " n=" << g.count << " home=("
                           << g.home.x() << "," << g.home.y() << "," << g.home.z() << ")" << std::endl;
            }
        }
        OSG_NOTICE << "[Tidewater] fish flags: lodFade=" << (g_fish.lodFade ? 1 : 0)
                   << " mat=" << (g_fish.matOn ? 1 : 0) << " fast=" << (g_fish.fast ? 1 : 0)
                   << " above=" << (g_fish.above ? 1 : 0) << " range=" << TW_FISH_RANGE << " m"
                   << std::endl;
    }
    return g_fish.ready;
}

static osg::Node* twFishCreate(const std::string& dir)
{
    if (!twFishLoad(dir)) return NULL;

    osg::ref_ptr<osg::Geometry> geo = new TwFishGeometry;
    geo->setUseDisplayList(false);
    // The arrays are rewritten every frame: client-side arrays avoid the VBO resize/update path
    // (and the mesh was invisible with it: the buffer objects were created for the empty arrays).
    geo->setUseVertexBufferObjects(false);
    geo->setVertexArray(g_fish.vpos.get());
    geo->setNormalArray(g_fish.vnrm.get(), osg::Array::BIND_PER_VERTEX);
    geo->setColorArray(g_fish.vcol.get(), osg::Array::BIND_PER_VERTEX);
    geo->addPrimitiveSet(g_fish.vdraw.get());
    if (g_fish.log)
    {
        struct TwFishDrawCB : public osg::Drawable::DrawCallback
        {
            void drawImplementation(osg::RenderInfo& ri, const osg::Drawable* d) const
            {
                static int n = 0;
                if ((n++ % 120) == 0)
                {
                    osg::Camera* cam = ri.getCurrentCamera();
                    GLint vp[4] = { 0, 0, 0, 0 };
                    glGetIntegerv(GL_VIEWPORT, vp);
                    const osg::Geometry* g = dynamic_cast<const osg::Geometry*>(d);
                    GLint prog = 0; glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
                    GLint loc = -2; GLfloat mm[16] = { 0 };
#if OSG_VERSION_GREATER_THAN(3, 3, 2)
                    osg::GLExtensions* ext = osg::GLExtensions::Get(ri.getContextID(), false);
                    if (prog && ext && ext->glGetUniformLocation)
                        loc = ext->glGetUniformLocation(prog, "osg_ModelViewProjectionMatrix");
                    if (loc >= 0 && ext && ext->glGetUniformfv) ext->glGetUniformfv(prog, loc, mm);
#else
                    typedef GLint (GL_APIENTRY *PFNGLGETUNIFORMLOCATIONPROC)(GLuint, const GLchar*);
                    typedef void (GL_APIENTRY *PFNGLGETUNIFORMFVPROC)(GLuint, GLint, GLfloat*);
                    PFNGLGETUNIFORMLOCATIONPROC fnLoc = NULL;
                    PFNGLGETUNIFORMFVPROC fnVal = NULL;
                    osg::setGLExtensionFuncPtr(fnLoc, "glGetUniformLocation");
                    osg::setGLExtensionFuncPtr(fnVal, "glGetUniformfv");
                    if (prog && fnLoc) loc = fnLoc(prog, "osg_ModelViewProjectionMatrix");
                    if (loc >= 0 && fnVal) fnVal(prog, loc, mm);
#endif
                    OSG_NOTICE << "[Tidewater] fish draw " << g_fish.vertexCount << " verts / "
                               << g_fish.triCount << " tris cam="
                               << (cam ? cam->getName() : std::string("?")) << " mvp=";
                    for (int z = 0; z < 16; ++z) OSG_NOTICE << mm[z] << (z == 15 ? "\n" : ",");
                    OSG_NOTICE << "  v0=" << (*g_fish.vpos)[0] << " v1=" << (*g_fish.vpos)[1] << std::endl;
                }
                d->drawImplementation(ri);
            }
        };
        geo->setDrawCallback(new TwFishDrawCB);
    }

    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->setName("TwFish");
    geode->addDrawable(geo.get());
    osg::StateSet* ss = geode->getOrCreateStateSet();
    osg::Program* program = createProgram("fish.vert", "fish.frag");
    if (program) ss->setAttributeAndModes(program, osg::StateAttribute::ON);
    applyCommonUniforms(ss);
    ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    ss->setRenderBinDetails(5, "RenderBin");
    // M2 material / LOD switches (A/B): TW_FISHMAT=0 -> old flat shading, TW_FISHLOD=0 -> hard LOD.
    ss->addUniform(new osg::Uniform("fishMat", g_fish.matOn ? 1.0f : 0.0f));
    ss->addUniform(new osg::Uniform("fishLod", g_fish.lodFade ? 1.0f : 0.0f));
    // Per-species material table (FishSpecies.js SPECIES / SKIN, one entry per pattern id): goes
    // through uniform arrays instead of per-vertex attributes (the free attribute slots are few:
    // 8..15 are OSG's texture-unit aliases). See TwFishMat / twFishMatForModel.
    {
        osg::ref_ptr<osg::Uniform> A = new osg::Uniform(osg::Uniform::FLOAT_VEC4, "fishTblA", 21);
        osg::ref_ptr<osg::Uniform> B = new osg::Uniform(osg::Uniform::FLOAT_VEC4, "fishTblB", 21);
        osg::ref_ptr<osg::Uniform> C = new osg::Uniform(osg::Uniform::FLOAT_VEC4, "fishTblC", 21);
        osg::ref_ptr<osg::Uniform> D = new osg::Uniform(osg::Uniform::FLOAT_VEC4, "fishTblD", 21);
        for (int p = 0; p < 21; ++p)
        {
            A->setElement(p, osg::Vec4(0.0f, 0.0f, 0.02f, 0.35f));
            B->setElement(p, osg::Vec4(0.05f, 0.1f, 0.014f, 0.03f));
            C->setElement(p, osg::Vec4(0.42f, 0.32f, 0.42f, 0.83f));
            D->setElement(p, osg::Vec4(0.004f, 0.006f, 0.0f, 0.0f));
        }
        for (size_t i = 0; i < g_fish.models.size(); ++i)
        {
            const TwFishMat& m = g_fish.models[i].mat;
            const int p = m.pattern;
            if (p < 0 || p > 20) continue;
            // A = metal, irid, scales, scaleVis
            A->setElement(p, osg::Vec4(m.metal, m.irid, m.scales, m.scaleVis));
            // B = lateral, arch, eyeY, eyeR
            B->setElement(p, osg::Vec4(m.lateral, m.arch, m.eyeY, m.eyeR));
            // C = zEye, zOp (gill cover edge), zMouth, body length (local model frame z)
            C->setElement(p, osg::Vec4(0.5f - m.eyeU * m.body, 0.5f - m.opercle * m.body,
                                       0.5f - m.mouthCorner * m.body, m.body));
            // D = mouthY, mouthTip
            D->setElement(p, osg::Vec4(m.mouthY, m.mouthTip, 0.0f, 0.0f));
        }
        ss->addUniform(A.get()); ss->addUniform(B.get());
        ss->addUniform(C.get()); ss->addUniform(D.get());
    }
    g_fish.geode = geode;
    g_fish.geo = geo;
    g_fish.ready = true;
    if (std::getenv("TW_FISHTEST"))
    {
        // a 2 m magenta triangle 10 m out in the open water, same state set
        osg::ref_ptr<osg::Vec3Array> tv = new osg::Vec3Array;
        osg::Vec3 fwd(0.569512f, 0.783867f, 0.247404f);
        osg::Vec3 e(70.0f, 50.0f, -2.5f);
        osg::Vec3 right = fwd ^ osg::Vec3(0, 0, 1); right.normalize();
        osg::Vec3 up = right ^ fwd; up.normalize();
        osg::Vec3 c = e + fwd * 10.0f + right * 4.0f - up * 0.8f;
        tv->push_back(c - right * 1.0f - up * 1.0f);
        tv->push_back(c + right * 1.0f - up * 1.0f);
        tv->push_back(c + up * 1.0f);
        osg::ref_ptr<osg::Vec4Array> tc = new osg::Vec4Array;
        for (int i = 0; i < 3; ++i) tc->push_back(osg::Vec4(1, 0, 1, 1));
        osg::ref_ptr<osg::Geometry> tg = new osg::Geometry;
        tg->setVertexArray(tv.get());
        tg->setColorArray(tc.get(), osg::Array::BIND_PER_VERTEX);
        tg->addPrimitiveSet(new osg::DrawArrays(GL_TRIANGLES, 0, 3));
        geode->addDrawable(tg.get());
        OSG_NOTICE << "[Tidewater] fish test triangle at " << c << std::endl;
    }
    if (std::getenv("TW_FISHTEST2"))
    {
        // A separate geode, separate debug program, same place: isolates "program broken" from
        // "graph broken".
        osg::ref_ptr<osg::Vec3Array> tv = new osg::Vec3Array;
        osg::Vec3 c(79.0f, 56.0f, -1.2f);
        tv->push_back(osg::Vec3(c.x() - 1.5f, c.y() - 1.5f, c.z()));
        tv->push_back(osg::Vec3(c.x() + 1.5f, c.y() - 1.5f, c.z()));
        tv->push_back(osg::Vec3(c.x(), c.y() + 1.5f, c.z()));
        osg::ref_ptr<osg::Vec4Array> tc = new osg::Vec4Array;
        for (int i = 0; i < 3; ++i) tc->push_back(osg::Vec4(0, 1, 0, 1));
        osg::ref_ptr<osg::Geometry> tg = new osg::Geometry;
        tg->setVertexArray(tv.get());
        tg->setColorArray(tc.get(), osg::Array::BIND_PER_VERTEX);
        tg->addPrimitiveSet(new osg::DrawArrays(GL_TRIANGLES, 0, 3));
        osg::ref_ptr<osg::Geode> gg = new osg::Geode;
        gg->addDrawable(tg.get());
        osg::StateSet* gs = gg->getOrCreateStateSet();
        gs->setAttributeAndModes(createProgram("dbg.vert", "dbg3.frag"), osg::StateAttribute::ON);
        gs->setMode(GL_DEPTH_TEST, osg::StateAttribute::OFF);
        gs->setRenderBinDetails(50, "RenderBin");
        gg->setName("TwFishTestGeode");
        g_fish.testGeode = gg;
    }
    return g_fish.geode.get();
}

static void twFishSetVisible(bool visible)
{
    if (g_fish.geode.valid()) g_fish.geode->setNodeMask(visible ? 0xffffffffu : 0u);
}

// Whale pose for the escort groups (called from the frame loop before twFishUpdate; the whale is
// defined after fish.inc, so the main fish segment forwards its brain position here).
static void twFishSetWhale(const osg::Vec3& pos, const osg::Vec3& fwd, float water, bool surfacing,
                           bool active)
{
    TwFishWhale& w = g_fish.whale;
    if (!active || !g_fish.ready)
    {
        w.active = false;
        return;
    }
    if (!w.active) w.prev = pos;
    w.pos = pos;
    w.fwd = fwd;
    w.water = water;
    w.surfacing = surfacing;
    w.active = true;
}

static void twFishLogSummary(const osg::Vec3& eye, float water)
{
    // mode / state summary (TW_FISHLOG): visible + per-mode active counts, bait ball, turtle
    // depth, airborne mullets, leaps / breaths observed so far
    int activeGroups[FM_COUNT] = { 0 };
    int activeFish[FM_COUNT] = { 0 };
    int airborne = 0, rising = 0;
    float baitBall = -1.0f, baitZ = 0.0f, turtleZ = 0.0f;
    bool haveTurtle = false;
    for (size_t gi = 0; gi < g_fish.groups.size(); ++gi)
    {
        const TwFishGroup& g = g_fish.groups[gi];
        if (!g.active) continue;
        activeGroups[g.mode]++; activeFish[g.mode] += g.count;
        if (g.mode == FM_BAIT) { baitBall = g.ball; baitZ = g.center.z(); }
        if (g.mode == FM_TURTLE) { turtleZ = g.center.z(); haveTurtle = true; }
        if (g.mode == FM_JUMPER)
            for (size_t i = 0; i < g.fish.size(); ++i)
            {
                if (g.fish[i].jump > 1) ++airborne;
                else if (g.fish[i].jump == 1) ++rising;
            }
    }
    std::string line;
    for (int m = 0; m < FM_COUNT; ++m)
    {
        if (!activeGroups[m]) continue;
        char b[48];
        std::snprintf(b, sizeof(b), "%s %d/%d", TW_FISH_MODE_NAMES[m], activeGroups[m], activeFish[m]);
        if (!line.empty()) line += ", ";
        line += b;
    }
    OSG_NOTICE << "[Tidewater] fish states: active " << line << std::endl;
    OSG_NOTICE << "[Tidewater] fish events: leaps=" << g_fish.leapCount
               << " breaths=" << g_fish.breathCount << " baitBall=" << g_fish.baitBalled;
    if (baitBall >= 0.0f)
        OSG_NOTICE << " bait(ball=" << baitBall << ", z=" << baitZ << ")";
    for (size_t gi = 0; gi < g_fish.groups.size(); ++gi)
    {
        const TwFishGroup& g = g_fish.groups[gi];
        if (!g.active) continue;
        if (g.mode != FM_BAIT && g.mode != FM_GLIDE && g.mode != FM_TURTLE && g.mode != FM_SOLO
            && g.mode != FM_PILE) continue;
        OSG_NOTICE << "[Tidewater] fish grp " << gi << " " << TW_FISH_MODE_NAMES[g.mode]
                   << " center=(" << g.center.x() << "," << g.center.y() << "," << g.center.z()
                   << ") r=" << g.radius << " goal=(" << g.goal.x() << "," << g.goal.y() << ","
                   << g.goal.z() << ")";
        if (g.mode == FM_BAIT) OSG_NOTICE << " ball=" << g.ball;
        OSG_NOTICE << std::endl;
    }
    if (haveTurtle) OSG_NOTICE << " turtle(z=" << turtleZ << ")";
    OSG_NOTICE << " airborne=" << airborne << " rising=" << rising << " water=" << water << std::endl;
}

static void twFishUpdate(float dt, const osg::Vec3& eye, float pixelsPerRadian,
                         const osg::Matrixf& viewProj, float halfW, float halfH, float waterLevel)
{
    if (!g_fish.ready) return;
    const bool fishDbg = std::getenv("TW_FISHDBG") != NULL;
    if (fishDbg) std::fprintf(stderr, "[fishdbg] update enter\n");
    if (!(dt > 0.0f)) dt = 1.0f / 60.0f;
    g_fish.level = waterLevel;
    // whale escort velocity from the per-frame whale position (only used while the whale is near)
    if (g_fish.whale.active)
    {
        osg::Vec3 dv = g_fish.whale.pos - g_fish.whale.prev;
        const float dl = dv.length();
        if (dl > 30.0f || dl < 1e-6f) g_fish.whale.vel.set(0, 0, 0);
        else g_fish.whale.vel = dv * (1.0f / std::max(dt, 1e-3f));
        // smooth the estimate a little (the brain updates on the same clock as the fish)
        g_fish.whale.vel *= 0.5f;
        g_fish.whale.prev = g_fish.whale.pos;
    }
    if (fishDbg) std::fprintf(stderr, "[fishdbg] step...\n");
    twFishStep(dt, eye);
    if (fishDbg) std::fprintf(stderr, "[fishdbg] build...\n");
    twFishBuild(eye, pixelsPerRadian, viewProj, halfW, halfH);
    if (fishDbg) std::fprintf(stderr, "[fishdbg] build done vb=%d\n", g_fish.vertexCount);
    if (g_fish.log)
    {
        static int n = 0;
        if ((n++ % 60) == 0)
        {
            OSG_NOTICE << "[Tidewater] fish visible " << g_fish.screenFish << " on screen / "
                       << g_fish.visibleFish << " in range (" << g_fish.vertexCount << " verts, "
                       << g_fish.triCount << " tris, drawn " << g_fish.drawnFish << ", culled "
                       << g_fish.culledFish << ")" << std::endl;
            for (int k = 0; k < g_fish.nSamples; ++k)
            {
                const TwFishCtx::Sample& s = g_fish.samples[k];
                OSG_NOTICE << "  fish " << g_fish.models[s.model].name << " ("
                           << TW_FISH_MODE_NAMES[s.mode] << ") ndc=(" << s.ndcX << "," << s.ndcY
                           << ") size=" << s.size << " m pos=(" << s.px << "," << s.py << ","
                           << s.pz << ") d=" << s.dist << std::endl;
            }
            twFishLogSummary(eye, waterLevel);
        }
    }
}

#endif
