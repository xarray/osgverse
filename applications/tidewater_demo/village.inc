// ============================================================================ village (P13 + M1-E)
//
// The reference's village (src/world/Village.js) baked out of the running page by
// round24/tools/fetch_geom.py. It is the 13 town houses A-N + the two beach huts S2/S3 + the four
// sheds + the boathouse as one merged geometry per material (the reference's own _assemble layout:
// one 208,530-vertex pool with five draw ranges, plus separate fabric / net meshes). 75,072
// triangles were kept: every triangle whose XZ centroid falls inside a building footprint +3.2 m
// (porches, benches, barrels, woodpiles come along with the house they belong to). The pier, the
// boardwalk and Joe's stand were dropped because this build already has them, and S1 is dropped
// because props.inc builds it verbatim.
//
// Frame: the exporter already mapped P_local = (-x_ref, z_ref, y_ref), reversed the winding for the
// x reflection, converted the normals and folded the reference's +1000 end-grain / +2000 cap uv
// offsets back into a local range. Positions are world-space (the reference batch is pre-transformed),
// so the vertex shader only applies the MVP -- the same contract as props.inc.
//
// M1-E materials: the reference gives every vertex a tint AND a vdata (seed/paint/pattern/weather
// per material) and shades it with 14 baked PBR maps (VillageMaterials.js). TWV1 keeps tint + uv
// (metres) but not vdata. This file reconstructs the reference vdata per vertex from what TWV1
// does carry -- the chunk material id, the reference palette tint and the building the vertex
// belongs to -- and passes it in texcoord 1 to village.vert/village.frag, which port the reference
// materials (wood+glass, hard+rope, roofMetal, thatch, stone, fabric, net) on top of the maps
// loaded by village_materials.inc. Heuristic accuracy against the reference oracle (tint -> paint,
// pattern, weather, glass; house -> roof rust/galv, stone style, thatch age):
//   paint class 98.1%, pattern 90.3% exact on painted, glass 420/420, roof galvanised 100%,
//   hard rope 100%, metalness/roughness/rust MAE 0.03/0.04/0.10.
// The mismatches are almost entirely louver-shutter (pattern 4) / door T&G (3) accents, which fall
// back to plain painted board, and gable ends (opposite siding), which use the wall pattern. See
// tmp/m1/village-material.md. A real vdata channel in TWV1 would replace this heuristic 1:1; it is
// deliberately left for a follow-up because it touches the generator and the cached asset format.
//
// File format (round24/tools/fetch_geom.py):
//   'TWV1' u32 chunks u32 totalVerts u32 totalIdx
//   per chunk: u8 nameLen, name, u8 materialId, u32 vOff, u32 vCount, u32 idxOff, u32 idxCount
//   vertices 11 float32: pos3 nrm3 tint3 uv2      indices u32 into the global vertex pool
// Optional trailer written by gen/tw_gen_village.h (the runtime generator) after the index block:
//   'VDA1' u32 totalVerts, then 4 float32 per vertex (seed,paint,pattern,weather / rust,galv /
//   age / stone style / rope 2+radius / net mesh ...). It is the reference's own per-part vdata
//   (Buildings.js/Props.js WOOD()/HARD() calls) remapped the way Village._assemble() does. When
//   present, the loader uses it verbatim and only falls back to the palette heuristic below for
//   vertices whose data is all zeros (emitter sites the C++ port leaves unset) or for files
//   without the trailer (the reference bake, a checkout cache). The trailer is ignored by TWV1
//   readers that stop at the declared index block, so tools/village_check.cpp still diffs the
//   geometry against reference/tools_gen_village.mjs unchanged.

#include "gen/tw_gen_village.h"
#include "village_materials.inc"

struct TwVillageStats
{
    int chunks, verts, tris;
};

static TwVillageStats g_villageStats = { 0, 0, 0 };

// ------------------------------------------------------------------ M1-E: reconstructed vdata
// The reference's palette (reference/src/world/Village.js:25-58, Buildings.js). Tints in TWV1 are
// already linear (sRGB -> linear by the engine's Color management), so the hex values are converted
// with the exact sRGB transfer before comparing.
static osg::Vec3 twVlgLin(unsigned hex)
{
    auto f = [](float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); };
    return osg::Vec3(f((float)((hex >> 16) & 255) / 255.0f),
                     f((float)((hex >> 8) & 255) / 255.0f),
                     f((float)(hex & 255) / 255.0f));
}

static float twVlgDist(const osg::Vec3& a, const osg::Vec3& b) { return (a - b).length(); }

static float twVlgHash11(float x)
{
    float v = std::sin(x * 12.9898f + 4.1414f) * 43758.5453f;
    return v - std::floor(v);
}

namespace twVlgV
{
// Reference layout, local frame (x_local = -x_ref, y_local = z_ref), from Village.js:141-192.
// wall/tint are palette colours; paint/weather/siding are the reference wallData values.
struct House
{
    const char* name;
    float x, y;
    unsigned wallHex;
    float paint, weather;
    int siding;
};
static const House g_houses[] = {
    { "A", -13.5f, -106.5f, 0x5dbcb0, 0.62f, 0.60f, 1 },
    { "B", -26.5f, -112.0f, 0xec8b76, 0.55f, 0.60f, 2 },
    { "C", -62.5f, -106.0f, 0xefe2c2, 0.70f, 0.60f, 1 },
    { "D", -79.0f, -110.5f, 0x8cc2e0, 0.66f, 0.60f, 2 },
    { "E", -96.0f, -115.5f, 0xf0cf7c, 0.58f, 0.60f, 1 },
    { "F",   3.0f, -125.0f, 0xa9dcbf, 0.50f, 0.60f, 2 },
    { "G", -16.5f, -130.0f, 0xf2b3aa, 0.72f, 0.60f, 1 },
    { "H", -57.5f, -128.5f, 0x5dbcb0, 0.55f, 0.60f, 2 },
    { "I", -75.5f, -132.5f, 0xefe2c2, 0.60f, 0.60f, 1 },
    { "J", -96.5f, -135.0f, 0x8cc2e0, 0.60f, 0.60f, 2 },
    { "K",  -3.5f, -151.0f, 0xf0cf7c, 0.64f, 0.60f, 1 },
    { "L", -30.5f, -149.0f, 0xf1ede2, 0.78f, 0.60f, 1 },
    { "M", -55.0f, -152.5f, 0xec8b76, 0.52f, 0.60f, 1 },
    { "N", -78.5f, -156.0f, 0xbdb3da, 0.62f, 0.60f, 2 },
    { "S2", -79.8f, -70.4f, 0xec8b76, 0.48f, 0.90f, 2 },
    { "S3", -37.2f, -72.4f, 0xf0cf7c, 0.50f, 0.85f, 2 },
    { "shed1", -21.5f, -119.5f, 0xb9c9b0, 0.55f, 0.70f, 2 },
    { "shed2", -68.0f, -124.0f, 0xd8b8a0, 0.55f, 0.70f, 2 },
    { "shed3", -89.0f, -146.0f, 0xa8c4d4, 0.55f, 0.70f, 2 },
    { "shed4", -43.5f, -155.5f, 0xe8d8a8, 0.55f, 0.70f, 2 },
    { "boat", -92.5f, -57.5f, 0x8fb3a8, 0.58f, 0.60f, 2 },
};
static const int g_houseCount = (int)(sizeof(g_houses) / sizeof(g_houses[0]));

static int nearestHouse(const osg::Vec3& pos, float radius)
{
    int best = -1;
    float bd = radius * radius;
    for (int i = 0; i < g_houseCount; ++i)
    {
        const float dx = pos.x() - g_houses[i].x, dy = pos.y() - g_houses[i].y;
        const float d = dx * dx + dy * dy;
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

// Palette (reference Village.js PASTELS/TRIMS/ROOFS/CURTAINS + the paint colours used by the
// houses' other wood: porch paint, boat trim). Curtains are checked first: they are glass.
struct Palette
{
    osg::Vec3 curtains[5];
    osg::Vec3 trimWhite, trimCream;
    osg::Vec3 accents[6];
    osg::Vec3 porchPaint;
    osg::Vec3 rope[3], ropeDark, ropeBlue;
    osg::Vec3 galv, grey, brass;
    osg::Vec3 stoneFooting, stonePlaster;
    osg::Vec3 thatchRidge, thatchRod;
};
static const Palette& palette()
{
    static Palette p;
    static bool init = false;
    if (!init)
    {
        const unsigned curtains[5] = { 0xe8d6b0, 0xd98c7a, 0x9cc0d8, 0xf0e8d8, 0xc9d89a };
        for (int i = 0; i < 5; ++i) p.curtains[i] = twVlgLin(curtains[i]);
        p.trimWhite = twVlgLin(0xf3efe6);
        p.trimCream = twVlgLin(0xe9dfc6);
        const unsigned accents[6] = { 0x2e4f73, 0x2d7f7a, 0xa8463a, 0x4c7d4c, 0xe0b545, 0x3f79ae };
        for (int i = 0; i < 6; ++i) p.accents[i] = twVlgLin(accents[i]);
        p.porchPaint = twVlgLin(0x8a9aa0);
        p.rope[0] = twVlgLin(0xb49a6c); p.rope[1] = twVlgLin(0x7d6a4a); p.rope[2] = twVlgLin(0x3e6f8e);
        p.ropeDark = p.rope[1]; p.ropeBlue = p.rope[2];
        p.galv = twVlgLin(0x9aa0a2);
        p.grey = twVlgLin(0x8c9296);
        p.brass = twVlgLin(0xb08d4a);
        p.stoneFooting = twVlgLin(0xcfc8b8);
        p.stonePlaster = twVlgLin(0xe6dfcf);
        p.thatchRidge = osg::Vec3(0.90f, 0.88f, 0.85f);
        p.thatchRod = osg::Vec3(0.95f, 0.92f, 0.88f);
        init = true;
    }
    return p;
}

static bool isHouseName(const char* n, const char* want) { return std::strcmp(n, want) == 0; }

// Per-vertex vdata reconstruction. Layout matches the reference's post-_assemble remap
// (Village.js:513-520): wood (seed,paint,pattern,weather), glass (seed,kind=0,9,lit),
// hard (seed,rust,metal,rough), rope (seed,0,0,2+radius), roof (seed,rust,galv,0),
// thatch (seed,age,0,0), stone (seed,style,0,0), fabric (seed,sway,0,0), net (seed,0,mesh,0).
static osg::Vec4 vdata(int mat, const osg::Vec3& tint, const osg::Vec3& pos,
                       const osg::Vec3& nrm, const osg::Vec2& uv)
{
    const Palette& P = palette();
    // Stable per-tint seed: a piece's vertices share a tint, so they share one texture offset and
    // the pained/grain pattern stays continuous across the face. Walls/trim add the house index so
    // two houses with the same trim colour do not chip identically.
    const float baseSeed = twVlgHash11(tint.x() * 12.9898f + tint.y() * 78.233f + tint.z() * 37.719f);
    (void)nrm; (void)uv;

    if (mat == 0)   // wood (+ glass)
    {
        // glass: the five curtain colours are unique to the window panes (420 vertices, 5 tints)
        float cbest = 1e9f;
        for (int i = 0; i < 5; ++i) cbest = std::min(cbest, twVlgDist(tint, P.curtains[i]));
        if (cbest < 0.035f)
        {
            // lit: the reference's `lit` bit is not in the asset; ~60% (litChance 0.6) per curtain
            // colour, only used for the night emissive (twNight), daytime ignores it.
            float lit = twVlgHash11(tint.x() * 31.7f + tint.z() * 17.3f) > 0.35f ? 1.0f : 0.0f;
            return osg::Vec4(baseSeed, 0.0f, 9.0f, lit);
        }
        const int h = nearestHouse(pos, 7.5f);
        const float hs = h >= 0 ? twVlgHash11((float)h * 13.37f + tint.x() * 7.1f) : baseSeed;
        float paint = 0.0f, pattern = 0.0f, weather = 0.7f;
        bool matched = false;
        if (h >= 0)
        {
            const House& H = g_houses[h];
            if (twVlgDist(tint, twVlgLin(H.wallHex)) < 0.035f)
            {
                paint = H.paint; pattern = (float)H.siding; weather = H.weather; matched = true;
            }
        }
        if (!matched)
        {
            float tbest = std::min(twVlgDist(tint, P.trimWhite), twVlgDist(tint, P.trimCream));
            if (tbest < 0.035f)
            {
                paint = h >= 0 ? std::min(1.0f, g_houses[h].paint + 0.16f) : 0.80f;
                weather = h >= 0 ? g_houses[h].weather : 0.60f;
                matched = true;
            }
        }
        if (!matched)
        {
            float abest = 1e9f;
            for (int i = 0; i < 6; ++i) abest = std::min(abest, twVlgDist(tint, P.accents[i]));
            if (abest < 0.035f)
            {
                paint = h >= 0 ? g_houses[h].paint : 0.65f;
                weather = h >= 0 ? g_houses[h].weather : 0.60f;
                matched = true;
            }
        }
        if (!matched && twVlgDist(tint, P.porchPaint) < 0.035f)
        {
            paint = 0.50f; weather = 0.60f; matched = true;
        }
        if (!matched)
        {
            // raw timber: a wood-tone multiplier, not paint. Weathering defaults to a weathered
            // piece; the near-white 1,1,1 defaults read as the silvered deck/board stock.
            paint = 0.0f; pattern = 0.0f;
            const float lum = 0.2126f * tint.x() + 0.7152f * tint.y() + 0.0722f * tint.z();
            weather = lum > 0.95f ? 0.80f : 0.70f;
        }
        return osg::Vec4(hs, paint, pattern, weather);
    }
    if (mat == 1)   // hard + rope
    {
        float rbest = 1e9f;
        for (int i = 0; i < 3; ++i) rbest = std::min(rbest, twVlgDist(tint, P.rope[i]));
        if (rbest < 0.035f) return osg::Vec4(baseSeed, 0.0f, 0.0f, 2.02f);   // rope, 2 cm radius
        const float lum = 0.2126f * tint.x() + 0.7152f * tint.y() + 0.0722f * tint.z();
        float rust = 0.45f, metal = 0.50f, rough = 0.45f;
        if (twVlgDist(tint, P.galv) < 0.04f) { rust = 0.45f; metal = 0.80f; rough = 0.40f; }
        else if (twVlgDist(tint, P.brass) < 0.04f) { rust = 0.10f; metal = 0.90f; rough = 0.35f; }
        else if (lum < 0.08f) { rust = 0.40f; metal = 0.50f; rough = 0.45f; }
        else { rust = 0.0f; metal = 0.0f; rough = 0.42f; }   // bright painted metal / rubber
        return osg::Vec4(baseSeed, rust, metal, rough);
    }
    if (mat == 2)   // corrugated roof metal
    {
        const int h = nearestHouse(pos, 9.0f);
        const char* hn = h >= 0 ? g_houses[h].name : "";
        float rust = 0.40f, galv = 0.0f;
        if (h >= 0)
        {
            if (isHouseName(hn, "C")) { galv = 1.0f; rust = 0.55f; }
            else if (isHouseName(hn, "J")) { galv = 1.0f; rust = 0.70f; }
            else if (isHouseName(hn, "I")) { rust = 0.60f; }
            else if (isHouseName(hn, "boat")) { rust = 0.55f; }
            else if (std::strncmp(hn, "shed", 4) == 0) { rust = 0.80f; galv = isHouseName(hn, "shed2") ? 1.0f : 0.0f; }
        }
        // galvanised roofs + water tanks: C_galv tint, or the grey roof of J
        if (twVlgDist(tint, P.galv) < 0.04f || twVlgDist(tint, P.grey) < 0.04f)
        {
            galv = 1.0f;
            if (isHouseName(hn, "J")) rust = 0.70f;
            else if (isHouseName(hn, "I")) rust = 0.60f;
            else rust = 0.55f;
        }
        float seed = h >= 0 ? twVlgHash11((float)h * 17.71f + tint.x() * 5.3f) : baseSeed;
        return osg::Vec4(seed, rust, galv, 0.0f);
    }
    if (mat == 3)   // palm thatch
    {
        const int h = nearestHouse(pos, 9.0f);
        const char* hn = h >= 0 ? g_houses[h].name : "";
        float age = 0.40f;   // reference default (s.thatchAge ?? 0.4)
        if (isHouseName(hn, "B")) age = 0.35f;
        else if (isHouseName(hn, "F")) age = 0.55f;
        else if (isHouseName(hn, "H")) age = 0.30f;
        else if (isHouseName(hn, "M")) age = 0.45f;
        else if (isHouseName(hn, "S2")) age = 0.60f;
        else if (isHouseName(hn, "S3")) age = 0.50f;
        // ridge caps use thatchAge+0.2 and the round eave rods +0.1
        if (twVlgDist(tint, P.thatchRidge) < 0.02f) age += 0.20f;
        else if (twVlgDist(tint, P.thatchRod) < 0.02f) age += 0.10f;
        float seed = h >= 0 ? twVlgHash11((float)h * 23.3f + 2.1f) : baseSeed;
        return osg::Vec4(seed, age, 0.0f, 0.0f);
    }
    if (mat == 4)   // stone / plaster
    {
        const int h = nearestHouse(pos, 7.5f);
        const char* hn = h >= 0 ? g_houses[h].name : "";
        float style = 0.0f;
        if (twVlgDist(tint, P.stoneFooting) < 0.04f)
            style = 0.0f;                                  // post footings: coursed rubble
        else if (twVlgDist(tint, P.stonePlaster) < 0.04f)
            style = (isHouseName(hn, "C") || isHouseName(hn, "H") || isHouseName(hn, "J")) ? 1.0f : 0.0f;
        else if (tint.x() > 0.50f)
            style = 2.0f;                                  // chimney caps: small rubble
        else
            style = 1.0f;                                  // chimney plaster
        float seed = h >= 0 ? twVlgHash11((float)h * 19.9f + 4.7f) : baseSeed;
        return osg::Vec4(seed, style, 0.0f, 0.0f);
    }
    if (mat == 5)   // fabric (laundry): no flags survive the footprint filter
        return osg::Vec4(baseSeed, 0.0f, 0.0f, 0.0f);
    if (mat == 6)   // nets: mesh size 3.5-4.5 cm in the reference -> 4 cm (tile = 4*mesh = 0.16 m)
        return osg::Vec4(baseSeed, 0.0f, 0.04f, 0.0f);
    return osg::Vec4(baseSeed, 0.0f, 0.0f, 0.0f);
}
}  // namespace twVlgV

// ------------------------------------------------------------------ plaza market stall (village4)
// The reference's market stall (Buildings.js:1174 buildMarketStall, at ref x=40.2 z=-113.2,
// yaw 0.05) is the one building the reference bake's 3.2 m footprint filter dropped from the
// village mesh: in the reference frame it is the thatched hip roof in the middle of the plaza
// in front of house A -- a prominent hole in the port's village view. It is rebuilt here with
// the reference's dimensions (3.4 x 2.4 m, posts to g+2.55, hip thatch, counter with fish bowls
// and a teal front panel) in the village material itself, so the roof is real thatch (mat 3)
// and the timber is the reference wood material with real vdata. Positions map through the same
// reference -> port transform as the other village geometry (x_p = -x_ref, y_p = z_ref, z_p = y_ref).
namespace twVlgX
{
    static float lin(unsigned hex)
    {
        auto f = [](float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); };
        return f((float)((hex >> 16) & 255) / 255.0f);
    }
    static osg::Vec4 lin4(unsigned hex)
    {
        auto f = [](float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); };
        return osg::Vec4(f((float)((hex >> 16) & 255) / 255.0f), f((float)((hex >> 8) & 255) / 255.0f),
                         f((float)(hex & 255) / 255.0f), 1.0f);
    }

    struct Buf
    {
        osg::ref_ptr<osg::Vec3Array> pos, nrm, uv;
        osg::ref_ptr<osg::Vec4Array> col, dat;
        osg::ref_ptr<osg::DrawElementsUInt> idx;
        Buf()
        {
            pos = new osg::Vec3Array; nrm = new osg::Vec3Array; uv = new osg::Vec3Array;
            col = new osg::Vec4Array; dat = new osg::Vec4Array;
            idx = new osg::DrawElementsUInt(GL_TRIANGLES);
        }
        int v(const osg::Vec3& p, const osg::Vec3& n, const osg::Vec4& c, float u, float t, float mat,
              const osg::Vec4& d)
        {
            const int i = (int)pos->size();
            pos->push_back(p); nrm->push_back(n); col->push_back(c);
            uv->push_back(osg::Vec3(u, t, mat)); dat->push_back(d);
            return i;
        }
        void tri(int a, int b, int c) { idx->push_back(a); idx->push_back(b); idx->push_back(c); }
        // quad with explicit UVs at the four corners (thatch: u up-slope, v along the eave)
        void quad(const osg::Vec3& p0, const osg::Vec3& p1, const osg::Vec3& p2, const osg::Vec3& p3,
                  const osg::Vec3& n, const osg::Vec4& c, float mat, const osg::Vec4& d,
                  const osg::Vec2& t0, const osg::Vec2& t1, const osg::Vec2& t2, const osg::Vec2& t3)
        {
            const int a = v(p0, n, c, t0.x(), t0.y(), mat, d);
            const int b = v(p1, n, c, t1.x(), t1.y(), mat, d);
            const int e = v(p2, n, c, t2.x(), t2.y(), mat, d);
            const int f = v(p3, n, c, t3.x(), t3.y(), mat, d);
            tri(a, b, e); tri(a, e, f);
        }
        // quad with world-metre UVs (timber)
        void quadW(const osg::Vec3& p0, const osg::Vec3& p1, const osg::Vec3& p2, const osg::Vec3& p3,
                   const osg::Vec3& n, const osg::Vec4& c, float mat, const osg::Vec4& d)
        {
            quad(p0, p1, p2, p3, n, c, mat, d, osg::Vec2(p0.x(), p0.z()), osg::Vec2(p1.x(), p1.z()),
                 osg::Vec2(p2.x(), p2.z()), osg::Vec2(p3.x(), p3.z()));
        }
        osg::Geometry* finish()
        {
            if (idx->empty()) return 0;
            osg::Geometry* g = new osg::Geometry;
            g->setUseDisplayList(false);
            g->setUseVertexBufferObjects(true);
            g->setVertexArray(pos.get());
            g->setNormalArray(nrm.get(), osg::Array::BIND_PER_VERTEX);
            g->setColorArray(col.get(), osg::Array::BIND_PER_VERTEX);
            g->setTexCoordArray(0, uv.get());
            g->setTexCoordArray(1, dat.get());
            g->addPrimitiveSet(idx.get());
            g->dirtyBound();
            return g;
        }
    };

    // axis-aligned box in the stall's reference local frame; W maps local -> port world, N maps a
    // reference-space normal -> port normal. UVs are world metres (timber: grain/grime only).
    template <typename WF, typename NF>
    static void boxLocal(Buf& B, WF W, NF N, float lx, float ly, float lz, float hx, float hy, float hz,
                         const osg::Vec4& c, float mat, const osg::Vec4& d)
    {
        const osg::Vec3 p[8] = {
            W(lx - hx, ly - hy, lz - hz), W(lx + hx, ly - hy, lz - hz),
            W(lx + hx, ly + hy, lz - hz), W(lx - hx, ly + hy, lz - hz),
            W(lx - hx, ly - hy, lz + hz), W(lx + hx, ly - hy, lz + hz),
            W(lx + hx, ly + hy, lz + hz), W(lx - hx, ly + hy, lz + hz)
        };
        B.quadW(p[0], p[1], p[2], p[3], N(0, 0, -1), c, mat, d);
        B.quadW(p[5], p[4], p[7], p[6], N(0, 0, 1), c, mat, d);
        B.quadW(p[4], p[0], p[3], p[7], N(-1, 0, 0), c, mat, d);
        B.quadW(p[1], p[5], p[6], p[2], N(1, 0, 0), c, mat, d);
        B.quadW(p[3], p[2], p[6], p[7], N(0, 1, 0), c, mat, d);
        B.quadW(p[4], p[5], p[1], p[0], N(0, -1, 0), c, mat, d);
    }

    static osg::Geometry* marketStall()
    {
        const float X = 40.2f, Z = -113.2f, YAW = 0.05f;
        const float cy = std::cos(YAW), sy = std::sin(YAW);
        const float g0 = islandHeight(twWorldX(X), Z);
        const osg::Vec3 base(-X, Z, g0);
        // reference local (lx across, ly up, lz toward the customer) -> port world
        auto W = [&](float lx, float ly, float lz) {
            return osg::Vec3(base.x() - lx * cy - lz * sy, base.y() - lx * sy + lz * cy, base.z() + ly);
        };
        auto N = [&](float nx, float ny, float nz) { return osg::Vec3(-nx, nz, ny); };
        Buf B;
        const float w = 3.4f, d = 2.4f, top = 2.55f;

        // 4 posts from g-0.4 to top (7-sided, 0.065 -> 0.075 r), reference wood raw timber
        const osg::Vec4 postC(0.86f, 0.79f, 0.68f, 1);
        const osg::Vec4 postD(0.31f, 0.0f, 0.0f, 0.82f);
        auto cyl = [&](const osg::Vec3& a, const osg::Vec3& b, float ra, float rb, int segs,
                       const osg::Vec4& c, float mat, const osg::Vec4& d)
        {
            osg::Vec3 ax = b - a; const float len = ax.length(); ax.normalize();
            osg::Vec3 u = (std::fabs(ax.z()) < 0.9f) ? (ax ^ osg::Vec3(0, 0, 1)) : (ax ^ osg::Vec3(1, 0, 0));
            u.normalize(); osg::Vec3 wv = ax ^ u; wv.normalize();
            int prevB = -1, prevT = -1;
            for (int i = 0; i <= segs; ++i)
            {
                const float an = (float)i / segs * 6.2831853f;
                const osg::Vec3 dir = u * std::cos(an) + wv * std::sin(an);
                const int iB = B.v(a + dir * ra, dir, c, 0.2f, 0.0f, mat, d);
                const int iT = B.v(b + dir * rb, dir, c, 0.2f, len, mat, d);
                if (i > 0) { B.tri(prevB, iB, iT); B.tri(prevB, iT, prevT); }
                prevB = iB; prevT = iT;
            }
        };
        for (int sx = -1; sx <= 1; sx += 2)
            for (int sz = -1; sz <= 1; sz += 2)
                cyl(W(sx * w * 0.5f, -0.4f, sz * d * 0.5f), W(sx * w * 0.5f, top, sz * d * 0.5f),
                    0.065f, 0.075f, 7, postC, 0.0f, postD);

        // two tie rods at the top, along x at the front and back posts
        {
            const osg::Vec4 rodC(0.74f, 0.66f, 0.54f, 1);
            const osg::Vec4 rodD(0.53f, 0.0f, 0.0f, 0.86f);
            for (int sz = -1; sz <= 1; sz += 2)
                cyl(W(-w * 0.5f - 0.2f, top, sz * d * 0.5f), W(w * 0.5f + 0.2f, top, sz * d * 0.5f),
                    0.06f, 0.06f, 6, rodC, 0.0f, rodD);
        }

        // hip thatch roof (Buildings.js:1201-1211): four slopes + ridge roll
        {
            const float ov = 0.5f, a = 0.62f, ta = std::tan(a);
            const float XE = w * 0.5f + ov, ZE = d * 0.5f + ov, XR = (w - d) * 0.5f;
            const float ye = top + 0.08f, yR = ye + ZE * ta;
            const float sLen = std::sqrt(ZE * ZE + (yR - ye) * (yR - ye));
            const osg::Vec4 thatchC(1, 1, 1, 1);
            const osg::Vec4 thatchD(0.37f, 0.5f, 0.0f, 0.0f);
            // front (+lz) and back (-lz): trapezoids from the eave to the ridge
            B.quad(W(-XE, ye, ZE), W(XE, ye, ZE), W(XR, yR, 0), W(-XR, yR, 0), N(0, 0.814f, 0.581f),
                   thatchC, 3.0f, thatchD, osg::Vec2(0, 0), osg::Vec2(0, 2 * XE), osg::Vec2(sLen, XE + XR),
                   osg::Vec2(sLen, XE - XR));
            B.quad(W(XE, ye, -ZE), W(-XE, ye, -ZE), W(-XR, yR, 0), W(XR, yR, 0), N(0, 0.814f, -0.581f),
                   thatchC, 3.0f, thatchD, osg::Vec2(0, 0), osg::Vec2(0, 2 * XE), osg::Vec2(sLen, XE + XR),
                   osg::Vec2(sLen, XE - XR));
            // hip ends: right (+lx) and left (-lx), from the eave to the ridge
            const float hLen = std::sqrt((XE - XR) * (XE - XR) + (yR - ye) * (yR - ye));
            B.quad(W(XE, ye, ZE), W(XE, ye, -ZE), W(XR, yR, 0), W(XR, yR, 0), N(0.581f, 0.814f, 0),
                   thatchC, 3.0f, thatchD, osg::Vec2(0, 0), osg::Vec2(0, 2 * ZE), osg::Vec2(hLen, ZE),
                   osg::Vec2(hLen, ZE));
            B.quad(W(-XE, ye, -ZE), W(-XE, ye, ZE), W(-XR, yR, 0), W(-XR, yR, 0), N(-0.581f, 0.814f, 0),
                   thatchC, 3.0f, thatchD, osg::Vec2(0, 0), osg::Vec2(0, 2 * ZE), osg::Vec2(hLen, ZE),
                   osg::Vec2(hLen, ZE));
            // ridge roll
            const osg::Vec4 ridgeD(0.71f, 0.7f, 0.0f, 0.0f);
            cyl(W(-XR - 0.05f, yR - 0.04f, 0), W(XR + 0.05f, yR - 0.04f, 0), 0.15f, 0.15f, 7,
                thatchC, 3.0f, ridgeD);
        }

        // counter: four planks over four legs, teal front panel, three fish bowls
        {
            const osg::Vec4 plankC(0.60f, 0.52f, 0.40f, 1), plankD(0.17f, 0.0f, 0.0f, 0.75f);
            const osg::Vec4 legC(0.52f, 0.45f, 0.34f, 1), legD(0.43f, 0.0f, 0.0f, 0.8f);
            for (int i = 0; i < 4; ++i)
                boxLocal(B, W, N, 0, 0.92f, d * 0.5f - 0.55f + i * 0.13f - 0.2f, (w - 0.2f) * 0.5f,
                         0.0225f, 0.06f, plankC, 0.0f, plankD);
            for (int sx = -1; sx <= 1; sx += 2)
                for (int sz = 0; sz < 2; ++sz)
                {
                    const float lz = d * 0.5f - (sz ? 0.3f : 0.85f);
                    boxLocal(B, W, N, sx * (w * 0.5f - 0.25f), 0.45f, lz, 0.035f, 0.45f, 0.035f,
                             legC, 1.0f, legD);
                }
            // teal front panel (poly 0x5aa7a0, paint 0.55, vertical T&G 3, weather 0.7)
            boxLocal(B, W, N, 0, 0.5f, d * 0.5f - 0.26f, (w - 0.3f) * 0.5f, 0.3f, 0.015f,
                     lin4(0x5aa7a0), 0.0f, osg::Vec4(0.23f, 0.55f, 3.0f, 0.7f));
        }
        // fish bowls: two on crushed ice, one on banana leaves; a few fish on each
        {
            const float bz = d * 0.5f - 0.58f, by = 0.94f;
            const float bxs[3] = { -1.05f, 0.0f, 1.05f };
            const bool ice[3] = { true, false, true };
            const osg::Vec4 bowlC = lin4(0xc9a66a);
            const osg::Vec4 bowlD(0.61f, 0.2f, 0.0f, 0.5f);
            const osg::Vec4 iceC(0.74f, 0.80f, 0.84f, 1), leafC(0.20f, 0.36f, 0.13f, 1);
            for (int b = 0; b < 3; ++b)
            {
                const float bx = bxs[b];
                const int seg = 12;
                // outer cone
                for (int i = 0; i < seg; ++i)
                {
                    const float a0 = (float)i / seg * 6.2831853f, a1 = (float)(i + 1) / seg * 6.2831853f;
                    const osg::Vec3 o0 = W(bx + std::cos(a0) * 0.21f, by, bz + std::sin(a0) * 0.21f);
                    const osg::Vec3 o1 = W(bx + std::cos(a1) * 0.21f, by, bz + std::sin(a1) * 0.21f);
                    const osg::Vec3 t0 = W(bx + std::cos(a0) * 0.315f, by + 0.17f, bz + std::sin(a0) * 0.315f);
                    const osg::Vec3 t1 = W(bx + std::cos(a1) * 0.315f, by + 0.17f, bz + std::sin(a1) * 0.315f);
                    const osg::Vec3 n0 = N(std::cos(a0) * 0.8f, 0.45f, std::sin(a0) * 0.8f);
                    const osg::Vec3 n1 = N(std::cos(a1) * 0.8f, 0.45f, std::sin(a1) * 0.8f);
                    const int i0 = B.v(o0, n0, bowlC, 0.1f, 0.0f, 0.0f, bowlD);
                    const int i1 = B.v(o1, n1, bowlC, 0.3f, 0.0f, 0.0f, bowlD);
                    const int i2 = B.v(t1, n1, bowlC, 0.3f, 0.17f, 0.0f, bowlD);
                    const int i3 = B.v(t0, n0, bowlC, 0.1f, 0.17f, 0.0f, bowlD);
                    B.tri(i0, i1, i2); B.tri(i0, i2, i3);
                }
                // contents: ice or leaves, flush with the rim
                const osg::Vec4& bedC = ice[b] ? iceC : leafC;
                const float br = 0.27f, bTop = by + 0.145f;
                for (int i = 0; i < seg; ++i)
                {
                    const float a0 = (float)i / seg * 6.2831853f, a1 = (float)(i + 1) / seg * 6.2831853f;
                    const int c = B.v(W(bx, bTop, bz), N(0, 1, 0), bedC, 0.2f, 0.2f, 0.0f,
                                      osg::Vec4(0.5f, 0.0f, 0.0f, 0.7f));
                    const int i0 = B.v(W(bx + std::cos(a0) * br, bTop, bz + std::sin(a0) * br), N(0, 1, 0),
                                       bedC, 0.3f, 0.3f, 0.0f, osg::Vec4(0.5f, 0.0f, 0.0f, 0.7f));
                    const int i1 = B.v(W(bx + std::cos(a1) * br, bTop, bz + std::sin(a1) * br), N(0, 1, 0),
                                       bedC, 0.3f, 0.3f, 0.0f, osg::Vec4(0.5f, 0.0f, 0.0f, 0.7f));
                    B.tri(c, i0, i1);
                }
                // fish: short tapered boxes lying on the bed, alternating along the bowl
                const unsigned sp[5] = { 0xb03424, 0xc9a43a, 0x4f8a5e, 0x8c8c80, 0xa4b0b8 };
                const float off[4][3] = { { -0.10f, 0.012f, -0.05f }, { 0.09f, 0.020f, 0.04f },
                                          { -0.02f, 0.028f, 0.09f }, { 0.03f, 0.040f, -0.08f } };
                for (int k = 0; k < 4; ++k)
                {
                    const osg::Vec4 fc = lin4(sp[(k + b * 2) % 5]);
                    const osg::Vec4 fd(0.13f + 0.07f * k, 0.0f, 0.0f, 0.35f);
                    boxLocal(B, W, N, bx + off[k][0], bTop + off[k][1], bz + off[k][2], 0.17f, 0.028f,
                             0.045f, fc, 0.0f, fd);
                }
            }
        }
        return B.finish();
    }
}  // namespace twVlgX

static osg::Node* twVillageCreate(const std::string& path)
{
    FILE* fp = fopen(path.c_str(), "rb");
    if (!fp)
    {
        OSG_WARN << "[Tidewater] village: cannot open " << path << std::endl;
        return NULL;
    }
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    std::vector<unsigned char> data((size_t)std::max(0L, size));
    if (!data.empty()) fread(data.data(), 1, data.size(), fp);
    fclose(fp);

    if (data.size() < 16 || memcmp(data.data(), "TWV1", 4) != 0)
    {
        OSG_WARN << "[Tidewater] village: bad header in " << path << std::endl;
        return NULL;
    }
    const unsigned char* base = data.data();
    size_t o = 4;
    auto u32 = [&](size_t& off) {
        unsigned v = 0; memcpy(&v, base + off, 4); off += 4; return v;
    };
    const unsigned chunkCount = u32(o), totalVerts = u32(o), totalIdx = u32(o);
    struct ChunkDesc
    {
        std::string name; int matId; unsigned vOff, vCount, idxOff, idxCount;
    };
    std::vector<ChunkDesc> descs;
    for (unsigned i = 0; i < chunkCount; ++i)
    {
        ChunkDesc c;
        unsigned nlen = base[o++];
        c.name.assign((const char*)base + o, nlen); o += nlen;
        c.matId = (int)base[o++];
        c.vOff = u32(o); c.vCount = u32(o); c.idxOff = u32(o); c.idxCount = u32(o);
        descs.push_back(c);
    }
    const size_t vtxStart = o;
    const size_t idxStart = vtxStart + (size_t)totalVerts * 44;
    if (idxStart + (size_t)totalIdx * 4 > data.size())
    {
        OSG_WARN << "[Tidewater] village: truncated file" << std::endl;
        return NULL;
    }
    // Real per-vertex vdata trailer (see the format note at the top of the file).
    const size_t idxEnd = idxStart + (size_t)totalIdx * 4;
    bool haveVdata = false;
    size_t vdStart = 0;
    if (data.size() >= idxEnd + 8 + (size_t)totalVerts * 16 &&
        memcmp(base + idxEnd, "VDA1", 4) == 0)
    {
        unsigned vdCount = 0;
        memcpy(&vdCount, base + idxEnd + 4, 4);
        if (vdCount == totalVerts) { haveVdata = true; vdStart = idxEnd + 8; }
    }

    osg::ref_ptr<osg::Vec3Array> pos = new osg::Vec3Array(totalVerts);
    osg::ref_ptr<osg::Vec3Array> nrm = new osg::Vec3Array(totalVerts);
    osg::ref_ptr<osg::Vec4Array> col = new osg::Vec4Array(totalVerts);
    osg::ref_ptr<osg::Vec3Array> tex = new osg::Vec3Array(totalVerts);
    osg::ref_ptr<osg::Vec4Array> vdata = new osg::Vec4Array(totalVerts);
    for (unsigned i = 0; i < totalVerts; ++i)
    {
        const float* f = (const float*)(base + vtxStart + (size_t)i * 44);
        (*pos)[i] = osg::Vec3(f[0], f[1], f[2]);
        (*nrm)[i] = osg::Vec3(f[3], f[4], f[5]);
        (*col)[i] = osg::Vec4(f[6], f[7], f[8], 1.0f);
        (*tex)[i] = osg::Vec3(f[9], f[10], 0.0f);
    }

    osg::ref_ptr<osg::Group> group = new osg::Group;
    group->setName("Tidewater_Village");
    const unsigned* idx = (const unsigned*)(base + idxStart);
    for (const ChunkDesc& c : descs)
    {
        if (!c.idxCount || !c.vCount) continue;
        // M1-E: texcoord.z = the raw chunk material id 0..6 (village.frag branches on it); the
        // reference vdata (exact trailer data, else the palette heuristic) rides in texcoord1. The
        // old wood.frag mapping is not needed any more -- village.frag's procedural fallback
        // reproduces it from the same id.
        int vdExact = 0, vdHeur = 0;
        for (unsigned i = 0; i < c.vCount; ++i)
        {
            const unsigned vi = c.vOff + i;
            (*tex)[vi].z() = (float)c.matId;
            const osg::Vec4& cc = (*col)[vi];
            osg::Vec4 vd(0.0f, 0.0f, 0.0f, 0.0f);
            bool exact = false;
            if (haveVdata)
            {
                const float* f = (const float*)(base + vdStart + (size_t)vi * 16);
                vd = osg::Vec4(f[0], f[1], f[2], f[3]);
                // all-zero = the C++ emitter did not carry data for this part -> heuristic
                exact = (f[0] != 0.0f || f[1] != 0.0f || f[2] != 0.0f || f[3] != 0.0f);
            }
            if (!exact)
            {
                vd = twVlgV::vdata(c.matId, osg::Vec3(cc.x(), cc.y(), cc.z()), (*pos)[vi],
                                   (*nrm)[vi], osg::Vec2((*tex)[vi].x(), (*tex)[vi].y()));
                ++vdHeur;
            }
            else
                ++vdExact;
            (*vdata)[vi] = vd;
        }
        if (c.name == "wood")
            OSG_NOTICE << "[Tidewater] village vdata: reference data for " << vdExact
                       << " vertices, palette heuristic fallback for " << vdHeur << std::endl;

        osg::ref_ptr<osg::DrawElementsUInt> de =
            new osg::DrawElementsUInt(GL_TRIANGLES, c.idxCount);
        for (unsigned i = 0; i < c.idxCount; ++i)
        {
            unsigned k = idx[c.idxOff + i];
            (*de)[i] = k;
        }
        osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
        geom->setUseDisplayList(false);
        geom->setUseVertexBufferObjects(true);
        geom->setVertexArray(pos.get());
        geom->setNormalArray(nrm.get(), osg::Array::BIND_PER_VERTEX);
        geom->setColorArray(col.get(), osg::Array::BIND_PER_VERTEX);
        geom->setTexCoordArray(0, tex.get());
        geom->setTexCoordArray(1, vdata.get());
        geom->addPrimitiveSet(de.get());
        // Per-chunk bounds: the shared vertex pool spans the whole village, so computeBound() on
        // the arrays alone would make every chunk one 230 m box and defeat culling.
        geom->dirtyBound();

        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->setName("village_" + c.name);
        geode->addDrawable(geom.get());
        group->addChild(geode.get());
        g_villageStats.verts += (int)c.vCount;
        g_villageStats.tris += (int)c.idxCount / 3;
        g_villageStats.chunks++;
    }

    // village4: the plaza market stall (thatch + wood) that the reference bake's footprint filter
    // dropped; same group StateSet, so it shades with the village material and its real thatch map.
    if (osg::Geometry* stallGeom = twVlgX::marketStall())
    {
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->setName("village_market_stall");
        geode->addDrawable(stallGeom);
        group->addChild(geode.get());
    }

    // The village maps are loaded in main's asset block; if this is called without it (or the drop
    // is absent) loadMaps() is a no-op fallback and the shader keeps the old procedural look.
    if (!twVlg::g_tried && !g_assetDir.empty()) twVlg::loadMaps(g_assetDir + "village/");

    osg::Program* program = createProgram("village.vert", "village.frag");
    if (program)
    {
        // texcoord1 (reconstructed vdata) -> attribute slot 9: OSG's non-compact alias table puts
        // texture unit 0 on slot 8 and unit 1 on slot 9, and osg_MultiTexCoord0 is pinned to 8 by
        // createProgram(); pin unit 1 next to it so the shader reads what setTexCoordArray(1) feeds.
        program->addBindAttribLocation("osg_MultiTexCoord1", 9);
        osg::StateSet* ss = group->getOrCreateStateSet();
        ss->setAttributeAndModes(program, osg::StateAttribute::ON);
        applyCommonUniforms(ss);
        // Night factor for the glass emissive (g_night is created before the scene is built).
        if (g_night.valid()) ss->addUniform(g_night.get());
        twVlg::applyMaps(ss);
        ss->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
        // The reference material is single sided; the bake keeps the reference winding, but a few
        // sheets (curtains, nets, thatch edges) are seen from below, so draw without culling.
        ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    }
    if (!twVlg::g_loaded)
        OSG_WARN << "[Tidewater] village maps incomplete: " << twVlg::g_maps.loaded
                 << "/14 loaded -> procedural village material (old wood.frag look)" << std::endl;
    OSG_NOTICE << "[Tidewater] village: " << g_villageStats.chunks << " chunks, "
               << g_villageStats.verts << " vertices, " << g_villageStats.tris
               << " triangles (" << data.size() << " bytes), material="
               << (twVlg::g_loaded ? "PBR maps" : "procedural fallback") << std::endl;
    return group.release();
}
