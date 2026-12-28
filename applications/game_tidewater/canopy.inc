// Broadleaf canopy: the reference project's own tree / shrub crowns.
//
// Two levels, exactly as in vegetation/Impostors.js:
//   near  -- the real crown geometry (PlantGeometry.buildTreeNear / buildShrubNear, baked by
//            bake_canopy.mjs into canopy_near.bin: lobes filled with leaf-clump cards, limbs,
//            twigs, buttressed trunk), merged per 32 m tile and built on demand around the eye;
//   far   -- one camera-facing quad per plant, shaded from the octahedral impostor atlas baked
//            from the same variants (canopy_imp_a/b.raw).
// The switch happens in the shaders (canopyNear +- VEG_LOD_BAND, ordered dither), so both levels
// are submitted in the band and dissolve into each other.
//
// The near geometry is far too heavy to merge for the whole island (12 745 trees x ~1070
// triangles), so tiles are built when the eye comes within range and dropped when it leaves.
// The far quads are all in one mesh: 18 391 quads cost nothing.
#ifndef TW_CANOPY_INC
#define TW_CANOPY_INC

#include "gen/tw_gen_canopy.h"

#include <map>
#include <vector>
#include <cmath>

namespace twCanopy
{

// ---------------------------------------------------------------- baked variants
struct Variant
{
    int shrub;
    // 16 floats per vertex, z-up: pos3 nor3 uv2 aVeg4 aMat4
    std::vector<float> v;
    std::vector<unsigned int> idx;
    int verts() const { return (int)(v.size() / 16); }
};

static std::vector<Variant> g_variants;
static float g_treeAxis[4] = { 0, 1, 1, 1 };    // centreY, radius, rh, hv (three space)
static float g_shrubAxis[4] = { 0, 1, 1, 1 };
static int g_octN = 6, g_framePx = 128;
static int g_treeVariants = 3;
static osg::ref_ptr<osg::Texture2D> g_impA, g_impB;
static bool g_ready = false;

// Wave 15 (forest6): crown colour / low-sun / hill-shadow A/B knobs. The defaults below are the
// tuned deck values; every one of them can be overridden through the environment for same-exe
// A/B runs (TW_CTINT="r,g,b", TW_CGAIN="near,far", TW_CLOW="gain,z0,z1", TW_CHILL="0..1").
// Shipped crown tint = (0.946, 0.78, 1.15): the high-sun olive trim. Same-exe sweep (2560):
// aerial 26.91/0.4380 -> 26.66/0.4405, village 30.01/0.4757 -> 29.90/0.4772, swashAbove
// 30.60/0.5444 -> 30.46/0.5462, palms 30.88/0.6553 -> 30.84/0.6555; tLowSun 27.32/0.5592 ->
// 27.56/0.5611, so canopy.frag/canopy_imp.frag gate the trim off at low sun (sunDir.z ramp) and
// at night (twNight), leaving the Wave 14 tint there.
static osg::Vec3 g_crownTint(0.946f, 0.78f, 1.15f);
static float g_nearGain = 2.2f, g_farGain = 2.2f;
// Wave 20 (forest10): low-sun crown direct gain is now NEGATIVE (-0.45). Wave 19's tLowSun
// left-hill crop was too dark in the shade but the lit crown tops were +17..+29 too bright (the
// reference's low-sun far crowns have less direct separation). At tLowSun the canopy's direct
// sun term (ndl plus the backlit transmission, both * sunLow) is what made the lit tops too hot;
// scaling it down while the ambient/ground-bounce fill stays leaves the shadowed crowns alone.
// Same-exe 2560x1267 sweep on the Wave 20 baseline (band-gate build DD443505, TW_CLOW=x,0.12,0.42
// + TW_CWGAM, both applied to canopy.frag/canopy_imp.frag; lowK is night-gated in the shaders so
// the moon keeps sunLow=1):
//   x=0        tLowSun 23.43/0.5729  crop(0,300,700,560) 26.70
//   x=-0.25    tLowSun 23.25/0.5766  crop 26.67
//   x=-0.45    tLowSun 23.26/0.5748  crop 26.31   (+ gamma 0.08; the shipped pair)
//   x=-0.50    tLowSun 23.14/0.5799  crop 26.81   (full SSIM best, crop worse)
//   x=-0.60    tLowSun 23.12/0.5811  crop 26.93
//   x=-0.45,gamma 0.08 -> sunset 11.97/0.8374 (bit-identical), sunsetWest 27.46/0.7434
//                          (27.48 before), swashAbove 27.08/0.5578 (unchanged, lowK=0 at 0.455),
//                          night-beach 31.79/0.6698 (unchanged, night-gated).
// gamma 0.08 lifts the crop darks a little (26.68 -> 26.31) while the negative gain keeps the
// highlights from blooming; larger gammas (0.15/0.25) lifted the crop but dropped full SSIM
// by 0.014/0.030, so 0.08 is the compromise.
static float g_lowSunGain = -0.45f, g_lowSunZ0 = 0.12f, g_lowSunZ1 = 0.42f;
static float g_canopyNoHill = 0.0f;
static float g_impAoFloor = 0.26f, g_impAmbFloor = 0.45f;
static float g_impSkyK = 0.55f, g_impBounceK = 1.0f;
static float g_shadowDisable = 0.0f;   // TW_CSHD: 0..1, canopies ignore the cascade shadow
// Wave 16 (forest7): high-sun closed-canopy shade + low-sun grazing fill A/B knobs.
// canopyHiSun = (shade strength, sunDir.z ramp start/end, world-noise mix); gated to high sun
// and off at night. canopyWarmFill = (ambient gain, band start/end, additive albedo gain).
// Tuned same-exe with the carpet gate above (TW_CHSUN="0.55,0.62,0.68,0.8"): aerial SSIM
// 0.4415 -> 0.4443 at the same RMSE 25.74, palms 30.36 -> 30.49 (still < 30.75). 0 disables.
static float g_hiSunShade = 0.55f, g_hiSunZ0 = 0.62f, g_hiSunZ1 = 0.68f, g_hiSunNoise = 0.8f;
static float g_warmAmb = 0.0f, g_warmZ0 = 0.09f, g_warmZ1 = 0.13f, g_warmAdd = 0.0f;
static float g_warmGamma = 0.08f;

static bool loadVariants(const std::string& path)
{
    FILE* fp = fopen(path.c_str(), "rb");
    if (!fp)
    {
        OSG_WARN << "[Tidewater] no canopy bake at " << path << std::endl;
        return false;
    }
    fseek(fp, 0, SEEK_END);
    long bytes = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    std::vector<unsigned char> blob((size_t)bytes);
    if (fread(blob.data(), 1, blob.size(), fp) != blob.size()) { fclose(fp); return false; }
    fclose(fp);

    if (blob.size() < 56 || memcmp(blob.data(), "TWCANOPY", 8) != 0)
    {
        OSG_WARN << "[Tidewater] canopy bake header is not TWCANOPY" << std::endl;
        return false;
    }
    unsigned int version = 0, count = 0;
    memcpy(&version, &blob[8], 4);
    memcpy(&count, &blob[12], 4);
    memcpy(&g_octN, &blob[16], 4);
    memcpy(&g_framePx, &blob[20], 4);
    memcpy(g_treeAxis, &blob[24], 16);
    memcpy(g_shrubAxis, &blob[40], 16);
    if (version != 1 || count == 0 || count > 16)
    {
        OSG_WARN << "[Tidewater] canopy bake version " << version << " / " << count
                 << " variants" << std::endl;
        return false;
    }

    size_t off = 56;
    g_variants.clear();
    g_treeVariants = 0;
    for (unsigned int i = 0; i < count; ++i)
    {
        if (off + 12 > blob.size()) return false;
        unsigned int shrub = 0, nv = 0, ni = 0;
        memcpy(&shrub, &blob[off], 4);
        memcpy(&nv, &blob[off + 4], 4);
        memcpy(&ni, &blob[off + 8], 4);
        off += 12;
        if (off + (size_t)nv * 64 + (size_t)ni * 4 > blob.size()) return false;
        Variant var;
        var.shrub = (int)shrub;
        var.v.resize((size_t)nv * 16);
        memcpy(var.v.data(), &blob[off], (size_t)nv * 64);
        off += (size_t)nv * 64;
        var.idx.resize(ni);
        memcpy(var.idx.data(), &blob[off], (size_t)ni * 4);
        off += (size_t)ni * 4;
        if (!shrub) ++g_treeVariants;
        g_variants.push_back(var);
    }
    OSG_NOTICE << "[Tidewater] canopy: " << g_variants.size() << " variants ("
               << g_treeVariants << " tree, " << (int)g_variants.size() - g_treeVariants
               << " shrub), atlas " << g_octN << "x" << g_octN << " frames of " << g_framePx
               << " px" << std::endl;
    return true;
}

static osg::Texture2D* loadAtlas(const std::string& path, int w, int h)
{
    FILE* fp = fopen(path.c_str(), "rb");
    if (!fp) { OSG_WARN << "[Tidewater] no impostor atlas at " << path << std::endl; return NULL; }
    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->allocateImage(w, h, 1, GL_RGBA, GL_UNSIGNED_BYTE);
    size_t want = (size_t)w * h * 4;
    bool ok = fread(img->data(), 1, want, fp) == want;
    fclose(fp);
    if (!ok) { OSG_WARN << "[Tidewater] impostor atlas is short: " << path << std::endl; return NULL; }
    osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
    tex->setImage(img.get());
    tex->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
    tex->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
    tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR_MIPMAP_LINEAR);
    tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
    tex->setUseHardwareMipMapGeneration(true);
    tex->setResizeNonPowerOfTwoHint(false);
    return tex.release();
}

// ---------------------------------------------------------------- instances
struct Inst
{
    float x, y, z, s, sy, yaw, H, seed;
    int shrub;
};

static std::vector<Inst> g_inst;
static std::map<long long, std::vector<int> > g_tiles;
static const float TILE = 32.0f;
// per-variant lobe scales of the baked crown geometry (same table the near mesh was built from)
static float g_lobeTable[8 * 8];

static inline long long tileKey(long long ix, long long iy) { return (ix + 4096) * 8192 + (iy + 4096); }

static inline int variantOf(const Inst& in)
{
    float f = in.seed * 7.77f;
    f -= std::floor(f);
    int n = in.shrub ? ((int)g_variants.size() - g_treeVariants) : g_treeVariants;
    int k = (int)std::floor(f * n);
    if (k < 0) k = 0;
    if (k >= n) k = n - 1;
    return (in.shrub ? g_treeVariants : 0) + k;
}

static void collect()
{
    g_inst.clear();
    g_tiles.clear();
    const std::vector<twVegData::Rec>& trees = twVegData::recs[twVegData::TREE];
    const std::vector<twVegData::Rec>& shrubs = twVegData::recs[twVegData::SHRUB];
    // forest8 diagnostic only: layer isolation for same-exe A/B (never set in normal runs).
    const char* ctr = std::getenv("TW_CANOTR");
    const char* csh = std::getenv("TW_CANOSH");
    const bool noTrees = ctr && ctr[0] == '1';
    const bool noShrubs = csh && csh[0] == '1';
    // forest8 A/B: shrub density / scale (shrubs are the layer that over-darkens the low-sun
    // hillsides and the aerial forest; see tmp/m2/forest8.md).
    const char* skEnv = std::getenv("TW_SHRUBKEEP");
    const char* ssEnv = std::getenv("TW_SHRUBSCALE");
    // Wave 18 (forest8): keep 40 % of the canopy shrubs by default. Same-exe sweep (low-sun bias
    // gate on): keep 1.0 tLowSun 26.92/0.5612, 0.7 -> 26.93/0.5619, 0.5 -> 26.94/0.5626,
    // 0.4 -> 0.5629+, 0 (off) -> 26.97/0.5637; aerial 25.74/0.4443 -> 25.67/0.4456 (0.5),
    // palms 30.40/0.6565 -> 30.45/0.6563 (0.5), village 29.65 -> 29.66, swashAbove 28.54 ->
    // 28.55/0.5533, beach 17.42 -> 17.43. The port's shrubs over-darken the low-sun hillsides and
    // the aerial forest; thinning them is a net win everywhere except +0.05 on palms.
    const float shrubKeep = skEnv ? (float)std::atof(skEnv) : 0.4f;
    const float shrubScale = ssEnv ? (float)std::atof(ssEnv) : 1.0f;
    for (size_t i = 0; i < trees.size() && !noTrees; ++i)
    {
        const twVegData::Rec& r = trees[i];
        Inst in = { r.x, r.y, r.z, r.s, r.sy, r.yaw, r.H, r.seed, 0 };
        g_inst.push_back(in);
    }
    for (size_t i = 0; i < shrubs.size() && !noShrubs; ++i)
    {
        const twVegData::Rec& r = shrubs[i];
        if (shrubKeep < 1.0f)
        {
            const unsigned int h = (unsigned int)((i + 1u) * 2654435761u);
            if ((float)(h & 0xffffu) / 65536.0f > shrubKeep) continue;
        }
        Inst in = { r.x, r.y, r.z, r.s * shrubScale, r.sy, r.yaw, r.H * shrubScale,
                    r.seed, 1 };
        g_inst.push_back(in);
    }
    for (size_t i = 0; i < g_inst.size(); ++i)
    {
        long long ix = (long long)std::floor(g_inst[i].x / TILE);
        long long iy = (long long)std::floor(g_inst[i].y / TILE);
        g_tiles[tileKey(ix, iy)].push_back((int)i);
    }
}

// ---------------------------------------------------------------- programs / state
static osg::ref_ptr<osg::Program> g_nearProgram, g_impProgram;
static osg::ref_ptr<osg::StateSet> g_nearSS, g_impSS;
static const float TREE_NEAR = 65.0f, SHRUB_NEAR = 45.0f;

static osg::StateSet* nearState()
{
    if (g_nearSS.valid()) return g_nearSS.get();
    osg::ref_ptr<osg::StateSet> ss = new osg::StateSet;
    if (g_nearProgram.valid()) ss->setAttributeAndModes(g_nearProgram.get(), osg::StateAttribute::ON);
    applyCommonUniforms(ss.get());
    applyShadowUniforms(ss.get());
    ss->addUniform(new osg::Uniform("leafCluster", (int)TU_LEAF_CLUSTER));
    ss->addUniform(new osg::Uniform("canopyNear", osg::Vec2(TREE_NEAR, SHRUB_NEAR)));
    ss->addUniform(new osg::Uniform("canopyGain", g_nearGain));
    ss->addUniform(new osg::Uniform("canopyTint", g_crownTint));
    ss->addUniform(new osg::Uniform("canopyLowSun", osg::Vec4(g_lowSunGain, g_lowSunZ0,
                                                               g_lowSunZ1, 0.0f)));
    ss->addUniform(new osg::Uniform("canopyNoHill", g_canopyNoHill));
    ss->addUniform(new osg::Uniform("canopyHiSun", osg::Vec4(g_hiSunShade, g_hiSunZ0, g_hiSunZ1,
                                                             g_hiSunNoise)));
    ss->addUniform(new osg::Uniform("canopyWarmFill", osg::Vec4(g_warmAmb, g_warmZ0, g_warmZ1,
                                                                g_warmAdd)));
    ss->addUniform(new osg::Uniform("canopyWarmGamma", g_warmGamma));
    ss->addUniform(new osg::Uniform("shadowDisable", g_shadowDisable));
    if (twVeg::g_leafAtlas.valid())
        ss->setTextureAttributeAndModes(TU_LEAF_CLUSTER, twVeg::g_leafAtlas.get(),
                                        osg::StateAttribute::ON);
    ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    ss->setMode(GL_BLEND, osg::StateAttribute::OFF);
    g_nearSS = ss;
    return ss.release();
}

static osg::StateSet* impState()
{
    if (g_impSS.valid()) return g_impSS.get();
    osg::ref_ptr<osg::StateSet> ss = new osg::StateSet;
    if (g_impProgram.valid()) ss->setAttributeAndModes(g_impProgram.get(), osg::StateAttribute::ON);
    applyCommonUniforms(ss.get());
    applyShadowUniforms(ss.get());
    ss->addUniform(new osg::Uniform("vegImpA", (int)TU_CANOPY_IMP_A));
    ss->addUniform(new osg::Uniform("vegImpB", (int)TU_CANOPY_IMP_B));
    ss->addUniform(new osg::Uniform("canopyNear", osg::Vec2(TREE_NEAR, SHRUB_NEAR)));
    ss->addUniform(new osg::Uniform("vegTree", osg::Vec4(g_treeAxis[0], g_treeAxis[1],
                                                          g_treeAxis[2], g_treeAxis[3])));
    ss->addUniform(new osg::Uniform("vegShrub", osg::Vec4(g_shrubAxis[0], g_shrubAxis[1],
                                                           g_shrubAxis[2], g_shrubAxis[3])));
    ss->addUniform(new osg::Uniform("vegOctN", (float)g_octN));
    ss->addUniform(new osg::Uniform("vegCells", (float)((int)g_variants.size() * g_octN)));
    ss->addUniform(new osg::Uniform("vegShrubVariantBase", (float)g_treeVariants));
    ss->addUniform(new osg::Uniform("canopyGain", g_farGain));
    ss->addUniform(new osg::Uniform("canopyTint", g_crownTint));
    ss->addUniform(new osg::Uniform("canopyLowSun", osg::Vec4(g_lowSunGain, g_lowSunZ0,
                                                               g_lowSunZ1, 0.0f)));
    ss->addUniform(new osg::Uniform("canopyNoHill", g_canopyNoHill));
    ss->addUniform(new osg::Uniform("canopyHiSun", osg::Vec4(g_hiSunShade, g_hiSunZ0, g_hiSunZ1,
                                                             g_hiSunNoise)));
    ss->addUniform(new osg::Uniform("canopyWarmFill", osg::Vec4(g_warmAmb, g_warmZ0, g_warmZ1,
                                                                g_warmAdd)));
    ss->addUniform(new osg::Uniform("canopyWarmGamma", g_warmGamma));
    ss->addUniform(new osg::Uniform("canopyImpA", osg::Vec4(g_impAoFloor, g_impAmbFloor,
                                                             g_impSkyK, g_impBounceK)));
    // P18 tested shadowDisable=1 here (the reference's impostor quads never enter a shadow pass,
    // while this build's whole-island crown proxy puts every far crown inside its own shadow):
    // the village hillside got *worse* (6.15 -> 6.45), so the P17 behaviour is kept.
    ss->addUniform(new osg::Uniform("shadowDisable", g_shadowDisable));
    if (g_impA.valid())
        ss->setTextureAttributeAndModes(TU_CANOPY_IMP_A, g_impA.get(), osg::StateAttribute::ON);
    if (g_impB.valid())
        ss->setTextureAttributeAndModes(TU_CANOPY_IMP_B, g_impB.get(), osg::StateAttribute::ON);
    ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    ss->setMode(GL_BLEND, osg::StateAttribute::OFF);
    g_impSS = ss;
    return ss.release();
}

// ---------------------------------------------------------------- near tiles
static osg::Geode* buildTile(const std::vector<int>& ids)
{
    size_t nv = 0, ni = 0;
    for (size_t k = 0; k < ids.size(); ++k)
    {
        const Variant& var = g_variants[variantOf(g_inst[ids[k]])];
        nv += (size_t)var.verts();
        ni += var.idx.size();
    }
    if (nv == 0) return NULL;

    osg::ref_ptr<osg::Vec3Array> verts = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec3Array> norms = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec3Array> uvs = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec4Array> mats = new osg::Vec4Array;
    osg::ref_ptr<osg::Vec4Array> vegs = new osg::Vec4Array;
    osg::ref_ptr<osg::Vec4Array> idat = new osg::Vec4Array;
    osg::ref_ptr<osg::Vec4Array> ipos = new osg::Vec4Array;
    osg::ref_ptr<osg::DrawElementsUInt> index = new osg::DrawElementsUInt(GL_TRIANGLES);
    verts->reserve(nv); norms->reserve(nv); uvs->reserve(nv); mats->reserve(nv);
    vegs->reserve(nv); idat->reserve(nv); ipos->reserve(nv);
    index->reserve(ni);

    for (size_t k = 0; k < ids.size(); ++k)
    {
        const Inst& in = g_inst[ids[k]];
        const Variant& var = g_variants[variantOf(in)];
        const int base = (int)verts->size();
        // the reference is three.js: the plant is Y-up, the instance matrix is
        //   translate(base) * rotY(yaw) * scale(s, s * sy, s)
        // and this scene is z-up, so the result is swapped (x, y, z) -> (x, z, y).
        // The bake stores the reference's Y-up coordinates as (x, yUp, z); this loop used to read
        // them as if they were already z-up (y and z swapped), which laid every near tree on its
        // side: the crown height became ground depth and only the impostor quads stayed upright.
        // The mirror twWorldX = -x also mirrors local x (the records' yaw was negated for it).
        const float cy = std::cos(in.yaw), sn = std::sin(in.yaw);
        const float bx = in.x, by = in.z, bz = in.y;      // base in three space
        const float isx = 1.0f / std::max(in.s, 1e-3f);
        const float isy = 1.0f / std::max(in.s * in.sy, 1e-3f);
        const float isz = 1.0f / std::max(in.s, 1e-3f);
        const osg::Vec4 dat(in.yaw, in.shrub ? -in.sy : in.sy, in.H, in.seed);
        const osg::Vec4 pos(in.x, in.y, in.z, in.s);
        const float* v = var.v.data();
        const int n = var.verts();
        for (int i = 0; i < n; ++i)
        {
            const float* p = v + (size_t)i * 16;
            float lx = -p[0] * in.s, ly = p[1] * in.s * in.sy, lz = p[2] * in.s;
            float wx = bx + lx * cy + lz * sn;
            float wy = by + ly;
            float wz = bz - lx * sn + lz * cy;
            verts->push_back(osg::Vec3(wx, wz, wy));

            float nx = -p[3] * isx, ny = p[4] * isy, nz = p[5] * isz;
            float rx = nx * cy + nz * sn, rz = -nx * sn + nz * cy;
            osg::Vec3 nn(rx, rz, ny);
            nn.normalize();
            norms->push_back(nn);

            uvs->push_back(osg::Vec3(p[6], p[7], 0.0f));
            mats->push_back(osg::Vec4(p[12], p[13], p[14], p[15]));
            vegs->push_back(osg::Vec4(p[8], p[9], p[10], p[11]));
            idat->push_back(dat);
            ipos->push_back(pos);
        }
        for (size_t i = 0; i < var.idx.size(); ++i) index->push_back(base + var.idx[i]);
    }

    osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
    geom->setUseDisplayList(false);
    geom->setUseVertexBufferObjects(true);
    geom->setVertexArray(verts.get());
    geom->setNormalArray(norms.get(), osg::Array::BIND_PER_VERTEX);
    geom->setColorArray(mats.get(), osg::Array::BIND_PER_VERTEX);
    geom->setTexCoordArray(0, uvs.get());
    geom->setVertexAttribArray(1, vegs.get(), osg::Array::BIND_PER_VERTEX);
    geom->setVertexAttribArray(6, idat.get(), osg::Array::BIND_PER_VERTEX);
    geom->setVertexAttribArray(7, ipos.get(), osg::Array::BIND_PER_VERTEX);
    geom->addPrimitiveSet(index.get());
    // the wind moves the crown by a fraction of a metre; give culling a little slack
    osg::BoundingBox bb = twGeometryBoundingBox(geom);
    bb.expandBy(osg::Vec3(2.0f, 2.0f, 2.0f));
    geom->setInitialBound(bb);

    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->setName("Tidewater_CanopyNear");
    geode->addDrawable(geom.get());
    geode->setStateSet(nearState());
    return geode.release();
}

struct NearSet
{
    osg::ref_ptr<osg::Group> group;
    std::map<long long, osg::ref_ptr<osg::Geode> > live;
    int built = 0;
};

static NearSet g_near;

static void updateProxyVisibility(const osg::Vec3& eye);

static void update(const osg::Vec3& eye)
{
    if (!g_ready) return;
    updateProxyVisibility(eye);
    const float reach = std::max(TREE_NEAR, SHRUB_NEAR) * 1.06f + TILE * 0.75f;
    const float drop = reach + TILE;
    const long long ix0 = (long long)std::floor((eye.x() - reach) / TILE);
    const long long ix1 = (long long)std::floor((eye.x() + reach) / TILE);
    const long long iy0 = (long long)std::floor((eye.y() - reach) / TILE);
    const long long iy1 = (long long)std::floor((eye.y() + reach) / TILE);
    const int budget = (g_near.built == 0) ? 1 << 30 : 4;

    for (long long iy = iy0; iy <= iy1; ++iy)
        for (long long ix = ix0; ix <= ix1; ++ix)
        {
            if (budget <= 0) break;
            float cx = (float)(ix + 0.5) * TILE, cyy = (float)(iy + 0.5) * TILE;
            float dx = cx - eye.x(), dy = cyy - eye.y();
            if (dx * dx + dy * dy > reach * reach) continue;
            long long key = tileKey(ix, iy);
            if (g_near.live.find(key) != g_near.live.end()) continue;
            std::map<long long, std::vector<int> >::const_iterator it = g_tiles.find(key);
            if (it == g_tiles.end()) continue;
            osg::ref_ptr<osg::Geode> geode = buildTile(it->second);
            if (!geode.valid()) continue;
            g_near.group->addChild(geode.get());
            g_near.live[key] = geode;
            ++g_near.built;
        }

    for (std::map<long long, osg::ref_ptr<osg::Geode> >::iterator it = g_near.live.begin();
         it != g_near.live.end();)
    {
        long long ix = it->first / 8192 - 4096, iy = it->first % 8192 - 4096;
        float cx = (float)(ix + 0.5) * TILE, cyy = (float)(iy + 0.5) * TILE;
        float dx = cx - eye.x(), dy = cyy - eye.y();
        if (dx * dx + dy * dy > drop * drop)
        {
            g_near.group->removeChild(it->second.get());
            g_near.live.erase(it++);
        }
        else ++it;
    }
}

// ---------------------------------------------------------------- shadow proxy
// M1/Wave12: low-poly crown shells for the shadow cascades. The near crowns (65 m) and the
// camera-facing impostor quads are the only canopy geometry the main pass draws; the reference's
// near canopy casts with its leaf-alpha mask, and its far crowns are view-aligned billboards that
// cannot be shadow casters at all. This proxy is the port's caster for the whole forest: one
// octahedral ellipsoid per lobed crown clump (the same 8 TREE_LOBES the near geometry is built
// from, scaled by the bake's LOBE_TABLE), merged per 32 m tile so each cascade frustum-culls
// whole swathes. Eight triangles per lobe; a single axis-sphere blob per tree (Wave 11) merged
// into big dark sheets at the 150-300 m hillside distances of the village/aerial views, so the
// shadow map now receives the crown's clumped, gapped silhouette instead. Palms get real leaf
// shadows from their alpha-cutout cards instead (shadow_alpha), so they are not in the proxy.
// Wave 14 (forest5): DEFAULT OFF. With the canopy carpet restored in createTerrain (see
// tidewater_main.cpp) the whole-forest proxy over-shadows the hillside: it makes the far crowns
// and the slope under them receive tree shadows, while in the reference every tree beyond the
// 65 m near range is a view-aligned billboard and casts none -- so the 150-300 m forest came out
// ~15-25 RGB too dark in village/aerial/tLowSun, and the headland grove in swashAbove threw a
// shadow sheet across the sand. Same-exe A/B (2560, carpet on, proxy on -> off): village
// 30.59/0.4720 -> 30.23/0.4745, tLowSun 27.71/0.5576 -> 27.40/0.5597, swashAbove 31.87/0.5397 ->
// 30.94/0.5410, palms 30.95/0.6547 -> 30.87/0.6552; aerial 26.80/0.4321 -> 26.90/0.4370
// (RMSE +0.10, SSIM +0.0049). TW_CANOPYPROXY=1 restores the proxy for A/B; =0 is still off.
static osg::ref_ptr<osg::Group> g_proxy;
static osg::Node* shadowProxyNode() { return g_proxy.get(); }
// Wave 15 (forest6): optional distance band for the shadow proxy (0 = unlimited). The tiles stay
// in the group; updateProxyVisibility() toggles their node mask from the main eye each frame, so
// the same selection applies to the shadow cascades and the colour pass. Gives a selective
// "near/mid crowns still cast, the 150-300 m billboards do not" middle ground between the old
// all-on (over-shadows the far forest) and all-off (far canopy reads bright green in aerial).
struct ProxyTile
{
    osg::ref_ptr<osg::Geode> geode;
    osg::Vec3 center;
};
static std::vector<ProxyTile> g_proxyTiles;
static float g_proxyMinDist = 0.0f, g_proxyMaxDist = 0.0f;

static void updateProxyVisibility(const osg::Vec3& eye)
{
    if (!g_proxy.valid() || g_proxyTiles.empty()) return;
    for (size_t i = 0; i < g_proxyTiles.size(); ++i)
    {
        const float d = (g_proxyTiles[i].center - eye).length();
        const bool on = (g_proxyMinDist <= 0.0f || d >= g_proxyMinDist)
                     && (g_proxyMaxDist <= 0.0f || d <= g_proxyMaxDist);
        g_proxyTiles[i].geode->setNodeMask(on ? 0xffffffffu : 0u);
    }
}

static osg::Group* buildShadowProxy()
{
    const char* cp = std::getenv("TW_CANOPYPROXY");
    if (!cp || !cp[0] || cp[0] == '0') return NULL;
    // "1" (or any single number <= 1) keeps the old whole-island proxy; "130" enables only crowns
    // within 130 m of the eye; "130,400" enables a distance band (min,max).
    g_proxyMinDist = 0.0f; g_proxyMaxDist = 0.0f;
    {
        float a = 0.0f, b = 0.0f;
        const int nf = std::sscanf(cp, "%f,%f", &a, &b);
        if (nf == 1 && a > 1.0f) g_proxyMaxDist = a;
        else if (nf >= 2) { g_proxyMinDist = a; g_proxyMaxDist = b; }
    }
    g_proxyTiles.clear();
    twGen::canopy::buildLobeTable(g_lobeTable);
    struct Accum
    {
        osg::ref_ptr<osg::Vec3Array> v;
        osg::ref_ptr<osg::DrawElementsUInt> i;
        Accum() { v = new osg::Vec3Array; i = new osg::DrawElementsUInt(GL_TRIANGLES); }
    };
    std::map<long long, Accum> tiles;
    const int n = (int)g_inst.size();
    for (int k = 0; k < n; ++k)
    {
        const Inst& in = g_inst[k];
        // Shrubs are low (1-2 m) and their own crowns are dense: a blob shadow there mostly
        // self-shadows the shrub itself. The trees carry the forest's long shadows.
        if (in.shrub) continue;
        const float s = in.s;
        const float sy = (in.sy > 0.05f) ? in.sy : 1.0f;
        const float cyw = std::cos(in.yaw), syw = std::sin(in.yaw);
        // Wave 12 (veg4): one axis-sphere ellipsoid per tree cast a single huge soft blob; at the
        // 150-300 m hillside distances of the village/aerial views those blobs merged into a
        // dark mottled sheet that hid the individual crowns (and overshot the reference forest
        // by ~14 R). The reference shadows come from the alpha-cutout leaf cards, i.e. from the
        // crown's separate lobes. Replicate the bake's 8-lobe crown as 8 smaller ellipsoids, one
        // per lobe, at the lobe centres the near geometry actually uses: the shadow map then
        // receives the same clumped, gapped crown silhouette (dappled forest floor, visible
        // trunks and lit patches between the lobes).
        const int variant = variantOf(in);
        for (int li = 0; li < 8; ++li)
        {
            const float ls = g_lobeTable[variant * 8 + li];
            if (ls <= 0.05f) continue;
            const double* L = twGen::canopy::TREE_LOBES[li];
            const float R = (float)L[3] * ls;
            // lobe centre in world (same x/z/y mapping as buildTile: local (x, yUp, z)).
            const float lx = -L[0] * s, lz = L[2] * s;
            const float cx = in.x + lx * cyw + lz * syw;
            const float cy = in.y - lx * syw + lz * cyw;
            const float cz = in.z + (float)L[1] * s * sy;
            // sit inside the leaf shell: cards reach ~0.85 R + half a 1.45 m card
            const float rx = R * s * 0.66f;
            const float rz = R * s * sy * 0.62f;
            const long long ix = (long long)std::floor(cx / TILE);
            const long long iy = (long long)std::floor(cy / TILE);
            Accum& a = tiles[tileKey(ix, iy)];
            if (!a.v.valid()) { a.v = new osg::Vec3Array; a.i = new osg::DrawElementsUInt(GL_TRIANGLES); }
            const unsigned int base = (unsigned int)a.v->size();
            // octahedron: equator of four points turned by the plant's yaw, poles on the lobe axis
            a.v->push_back(osg::Vec3(cx, cy, cz + rz));                 // 0 top
            a.v->push_back(osg::Vec3(cx, cy, cz - rz));                 // 1 bottom
            for (int q = 0; q < 4; ++q)
            {
                const float ang = in.yaw + (float)q * 1.5707963f;
                a.v->push_back(osg::Vec3(cx + std::cos(ang) * rx, cy + std::sin(ang) * rx, cz));
            }
            static const unsigned int tri[8][3] = {
                { 0, 2, 3 }, { 0, 3, 4 }, { 0, 4, 5 }, { 0, 5, 2 },
                { 1, 3, 2 }, { 1, 4, 3 }, { 1, 5, 4 }, { 1, 2, 5 } };
            for (int t = 0; t < 8; ++t)
            {
                a.i->push_back(base + tri[t][0]);
                a.i->push_back(base + tri[t][1]);
                a.i->push_back(base + tri[t][2]);
            }
        }
    }
    osg::ref_ptr<osg::Group> group = new osg::Group;
    group->setName("Tidewater_CanopyShadowProxy");
    size_t tris = 0;
    for (std::map<long long, Accum>::iterator it = tiles.begin(); it != tiles.end(); ++it)
    {
        Accum& a = it->second;
        if (!a.v.valid() || a.v->empty()) continue;
        const long long key = it->first;
        const long long ix = key / 8192 - 4096, iy = key % 8192 - 4096;
        osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
        geom->setUseDisplayList(false);
        geom->setUseVertexBufferObjects(true);
        geom->setVertexArray(a.v.get());
        geom->addPrimitiveSet(a.i.get());
        osg::BoundingBox bb = twGeometryBoundingBox(geom);
        bb.expandBy(osg::Vec3(1.0f, 1.0f, 1.0f));
        geom->setInitialBound(bb);
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->setName("Tidewater_CanopyShadowProxyTile");
        geode->addDrawable(geom.get());
        group->addChild(geode.get());
        ProxyTile pt;
        pt.geode = geode;
        pt.center = osg::Vec3(((float)ix + 0.5f) * TILE, ((float)iy + 0.5f) * TILE,
                              (bb.zMin() + bb.zMax()) * 0.5f);
        g_proxyTiles.push_back(pt);
        tris += a.i->size() / 3;
    }
    OSG_NOTICE << "[Tidewater] Canopy shadow proxy: " << g_inst.size() << " plants in "
               << tiles.size() << " tiles, " << tris << " tris (per-lobe crown ellipsoids)"
               << (g_proxyMaxDist > 0.0f ? ", max distance band active" : ", whole island")
               << std::endl;
    return group.release();
}

// ---------------------------------------------------------------- far impostor quads
static osg::Geode* buildImpostors()
{
    osg::ref_ptr<osg::Vec3Array> verts = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec3Array> uvs = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec4Array> cols = new osg::Vec4Array;
    osg::ref_ptr<osg::Vec4Array> idat = new osg::Vec4Array;
    osg::ref_ptr<osg::DrawElementsUInt> index = new osg::DrawElementsUInt(GL_TRIANGLES);
    const size_t n = g_inst.size();
    verts->reserve(n * 4); uvs->reserve(n * 4); cols->reserve(n * 4); idat->reserve(n * 4);
    index->reserve(n * 6);
    static const float corner[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
    for (size_t i = 0; i < n; ++i)
    {
        const Inst& in = g_inst[i];
        const osg::Vec3 base(in.x, in.y, in.z);
        const osg::Vec4 col(in.s, in.yaw, in.H, in.seed);
        const osg::Vec4 dat(in.sy, 0.0f, 0.0f, 0.0f);
        for (int c = 0; c < 4; ++c)
        {
            verts->push_back(base);
            uvs->push_back(osg::Vec3(corner[c][0], corner[c][1], in.shrub ? 1.0f : 0.0f));
            cols->push_back(col);
            idat->push_back(dat);
        }
        unsigned int b = (unsigned int)(i * 4);
        index->push_back(b); index->push_back(b + 1); index->push_back(b + 2);
        index->push_back(b); index->push_back(b + 2); index->push_back(b + 3);
    }
    osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
    geom->setUseDisplayList(false);
    geom->setUseVertexBufferObjects(true);
    geom->setVertexArray(verts.get());
    geom->setColorArray(cols.get(), osg::Array::BIND_PER_VERTEX);
    geom->setTexCoordArray(0, uvs.get());
    geom->setVertexAttribArray(1, idat.get(), osg::Array::BIND_PER_VERTEX);
    geom->addPrimitiveSet(index.get());
    geom->setInitialBound(osg::BoundingBox(osg::Vec3(-4000.0f, -4000.0f, -400.0f),
                                  osg::Vec3(4000.0f, 4000.0f, 800.0f)));

    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->setName("Tidewater_CanopyImpostors");
    geode->addDrawable(geom.get());
    geode->setStateSet(impState());
    return geode.release();
}

// ---------------------------------------------------------------- assemble
static osg::Node* build(const std::string& assetDir)
{
    // Wave 15 (forest6) A/B overrides (same-exe sweeps); defaults are the shipped deck values.
    {
        if (const char* e = std::getenv("TW_CTINT"))
            std::sscanf(e, "%f,%f,%f", &g_crownTint.x(), &g_crownTint.y(), &g_crownTint.z());
        if (const char* e = std::getenv("TW_CGAIN"))
            std::sscanf(e, "%f,%f", &g_nearGain, &g_farGain);
        if (const char* e = std::getenv("TW_CLOW"))
            std::sscanf(e, "%f,%f,%f", &g_lowSunGain, &g_lowSunZ0, &g_lowSunZ1);
        if (const char* e = std::getenv("TW_CHILL"))
            g_canopyNoHill = (float)std::atof(e);
        if (const char* e = std::getenv("TW_CIMP"))
            std::sscanf(e, "%f,%f,%f,%f", &g_impAoFloor, &g_impAmbFloor, &g_impSkyK,
                        &g_impBounceK);
        if (const char* e = std::getenv("TW_CSHD"))
            g_shadowDisable = (float)std::atof(e);
        if (const char* e = std::getenv("TW_CHSUN"))
            std::sscanf(e, "%f,%f,%f,%f", &g_hiSunShade, &g_hiSunZ0, &g_hiSunZ1, &g_hiSunNoise);
        if (const char* e = std::getenv("TW_CWARM"))
            std::sscanf(e, "%f,%f,%f,%f", &g_warmAmb, &g_warmZ0, &g_warmZ1, &g_warmAdd);
        if (const char* e = std::getenv("TW_CWGAM"))
            g_warmGamma = (float)std::atof(e);
    }
    if (!loadVariants(assetDir + "vegetation/canopy_near.bin")) return NULL;
    const int w = (int)g_variants.size() * g_octN * g_framePx, h = g_octN * g_framePx;
    g_impA = loadAtlas(assetDir + "vegetation/canopy_imp_a.raw", w, h);
    g_impB = loadAtlas(assetDir + "vegetation/canopy_imp_b.raw", w, h);
    if (!g_impA.valid() || !g_impB.valid()) return NULL;

    collect();
    // M1: low-poly crown proxy for the shadow cascades (TW_CANOPYPROXY=0 -> NULL).
    g_proxy = buildShadowProxy();

    g_nearProgram = createProgram("canopy.vert", "canopy.frag", 2);
    g_impProgram = createProgram("canopy_imp.vert", "canopy_imp.frag", 2);
    if (!g_nearProgram.valid() || !g_impProgram.valid()) return NULL;
    // slot 1 is the only one osg::State's alias table leaves free next to 6 / 7
    g_nearProgram->addBindAttribLocation("aVeg", 1);
    g_nearProgram->addBindAttribLocation("iDat", 6);
    g_nearProgram->addBindAttribLocation("iPos", 7);
    g_impProgram->addBindAttribLocation("iDat", 1);

    g_near.group = new osg::Group;
    g_near.group->setName("Tidewater_CanopyNearTiles");
    g_ready = true;

    osg::ref_ptr<osg::Group> group = new osg::Group;
    group->setName("Tidewater_Canopy");
    // forest8 diagnostic only: TW_CANOHIDE="near" / "far" / "all" drops the layer for an A/B.
    const char* hide = std::getenv("TW_CANOHIDE");
    const bool hideNear = hide && (std::strstr(hide, "near") || std::strstr(hide, "all"));
    const bool hideFar = hide && (std::strstr(hide, "far") || std::strstr(hide, "all"));
    if (!hideFar) group->addChild(buildImpostors());
    if (!hideNear) group->addChild(g_near.group.get());
    OSG_NOTICE << "[Tidewater] Canopy: " << g_inst.size() << " plants, "
               << g_tiles.size() << " near tiles of " << TILE << " m" << std::endl;
    return group.release();
}

} // namespace twCanopy

#endif
