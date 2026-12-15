// ============================================================================ village_materials (M1-E)
//
// The reference village's 14 baked PBR maps (reference/src/world/village/TextureBaker.js, baked by
// tools/assets/bake_village_maps.mjs -> assets/village/vlg_*.raw, described by
// tools/assets/village_maps.manifest.json):
//
//   woodA / woodN (1024^2, A = paint-chip field)     paintN (512^2, brush strokes/crazing)
//   roofA / roofN (512x1024, masks / ribs+rust)      hardA / hardN (512^2, rust+scratch+grime / pits)
//   thatchA / thatchN (1024^2)                       stoneA / stoneN (1024^2, A = plaster survival)
//   grime (512^2: R streaks, G salt, B spots, A macro)
//   rope (256^2: R shade, G AO, BA normal)           net (256^2: R coverage, G shade, BA normal)
//
// Contract (manifest): RGBA8 *linear* (no sRGB decode), row 0 = tile Y~0 so the uploaded rows are
// used as-is (no flip), repeat wrap, trilinear + 8x anisotropic, full mip chain generated at load
// (the reference's own chain is a box filter; hardware generation reproduces it).
//
// Texture units. The common shader library already owns 2-4 (shadow cascades), 17/21/22 (cloud
// shape/map/weather), 26 (sky-view LUT) and applyCommonUniforms() binds those on every material;
// terrain/veg use 9-16, ocean/shore 23-25, 27-31. The village StateSet is a leaf (no ancestor binds
// a texture), so it can take units 0, 1 and 5..16 for its 14 maps without touching the shared ones;
// its own draw binds exactly the units its program samples. Keep this table in sync with the
// `vlg*` sampler uniforms in assets/shaders/tidewater/village.frag.
//
// Missing data: every map is optional. If the drop is absent (a fresh checkout without the 45 MB
// asset) or any file is short, loadMaps() logs what is missing and leaves g_loaded false; the
// shader's `vlgMaps` uniform is then 0 and village.frag reproduces the old procedural wood look
// (the pre-M1-E village appearance) instead of sampling neutral fills.

#ifndef TW_VILLAGE_MATERIALS_INC
#define TW_VILLAGE_MATERIALS_INC

namespace twVlg
{

// Idle units on the village draw (see the note above; 2-4, 17, 21, 22 and 26 stay reserved).
static const int TU_WOOD_A  = 0;
static const int TU_WOOD_N  = 1;
static const int TU_PAINT_N = 5;
static const int TU_GRIME   = 6;
static const int TU_ROOF_A  = 7;
static const int TU_ROOF_N  = 8;
static const int TU_HARD_N  = 9;
static const int TU_THATCH_A = 10;
static const int TU_THATCH_N = 11;
static const int TU_HARD_A  = 12;
static const int TU_ROPE    = 13;
static const int TU_STONE_A = 14;
static const int TU_STONE_N = 15;
static const int TU_NET     = 16;

struct MapSet
{
    osg::ref_ptr<osg::Texture2D> woodA, woodN, paintN, grime;
    osg::ref_ptr<osg::Texture2D> roofA, roofN, hardA, hardN;
    osg::ref_ptr<osg::Texture2D> thatchA, thatchN, stoneA, stoneN;
    osg::ref_ptr<osg::Texture2D> rope, net;
    int loaded = 0;
    int bytes = 0;
};

static MapSet g_maps;
static bool g_loaded = false;
static bool g_tried = false;

// Load one raw RGBA8 map. Returns false (and leaves out untouched) on a missing/short file.
static bool loadRawMap(const std::string& dir, const char* name, int w, int h,
                       const char* file, int wantBytes, osg::ref_ptr<osg::Texture2D>& out)
{
    const std::string path = dir + file;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
    {
        OSG_WARN << "[Tidewater] village map missing: " << path << std::endl;
        return false;
    }
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    const size_t want = (size_t)w * (size_t)h * 4u;
    if (size < 0 || (size_t)size != want)
    {
        std::fclose(f);
        OSG_WARN << "[Tidewater] village map " << file << " has " << size << " bytes, expected "
                 << (long)want << " (skipped)" << std::endl;
        return false;
    }
    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->allocateImage(w, h, 1, GL_RGBA, GL_UNSIGNED_BYTE);
    const size_t got = std::fread(img->data(), 1, want, f);
    std::fclose(f);
    if (got != want)
    {
        OSG_WARN << "[Tidewater] village map " << file << " truncated" << std::endl;
        return false;
    }
    // The manifest is explicit: linear unorm8, no sRGB decode, row 0 = tile Y~0 (no flip). OSG
    // uploads image row 0 to v=0, so uv=(u,v) maps straight to the reference tile (u,v).
    img->setInternalTextureFormat(GL_RGBA8);
    osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
    tex->setImage(img.get());
    tex->setInternalFormat(GL_RGBA8);
    tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR_MIPMAP_LINEAR);
    tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
    tex->setWrap(osg::Texture::WRAP_S, osg::Texture::REPEAT);
    tex->setWrap(osg::Texture::WRAP_T, osg::Texture::REPEAT);
    tex->setMaxAnisotropy(8.0f);
    tex->setUseHardwareMipMapGeneration(true);
    tex->setUnRefImageDataAfterApply(false);
    out = tex;
    g_maps.loaded++;
    g_maps.bytes += wantBytes;
    (void)name;
    return true;
}

// Load all 14 maps from an asset directory with a trailing slash (e.g. g_assetDir + "village/").
// Idempotent; safe to call from the startup asset block and again from twVillageCreate if the
// former was skipped. TW_VLG_NOMAPS=1 forces the procedural fallback (used to verify the graceful
// degradation path without moving the asset drop).
static bool loadMaps(const std::string& dir)
{
    if (g_tried) return g_loaded;
    g_tried = true;
    g_maps = MapSet();
    // Test hook: point the loader at another directory (e.g. a copy with one map removed) so the
    // graceful-degradation path can be exercised without moving the shipped asset drop.
    std::string srcDir = dir;
    if (const char* envDir = std::getenv("TW_VLG_DIR"))
    {
        if (envDir[0])
        {
            srcDir = envDir;
            if (srcDir.back() != '/' && srcDir.back() != '\\') srcDir += "/";
        }
    }
    const char* noMaps = std::getenv("TW_VLG_NOMAPS");
    if (noMaps && noMaps[0] == '1')
    {
        OSG_NOTICE << "[Tidewater] village maps: TW_VLG_NOMAPS=1 -> procedural fallback" << std::endl;
        g_loaded = false;
        return false;
    }
    // name, width, height, file, expected bytes
    struct Def { const char* name; int w, h; const char* file; osg::ref_ptr<osg::Texture2D>* slot; };
    const Def defs[] = {
        { "woodA",   1024, 1024, "vlg_woodA_1024x1024.raw",   &g_maps.woodA },
        { "woodN",   1024, 1024, "vlg_woodN_1024x1024.raw",   &g_maps.woodN },
        { "paintN",   512,  512, "vlg_paintN_512x512.raw",    &g_maps.paintN },
        { "grime",    512,  512, "vlg_grime_512x512.raw",     &g_maps.grime },
        { "roofA",    512, 1024, "vlg_roofA_512x1024.raw",    &g_maps.roofA },
        { "roofN",    512, 1024, "vlg_roofN_512x1024.raw",    &g_maps.roofN },
        { "hardA",    512,  512, "vlg_hardA_512x512.raw",     &g_maps.hardA },
        { "hardN",    512,  512, "vlg_hardN_512x512.raw",     &g_maps.hardN },
        { "thatchA", 1024, 1024, "vlg_thatchA_1024x1024.raw", &g_maps.thatchA },
        { "thatchN", 1024, 1024, "vlg_thatchN_1024x1024.raw", &g_maps.thatchN },
        { "stoneA",  1024, 1024, "vlg_stoneA_1024x1024.raw",  &g_maps.stoneA },
        { "stoneN",  1024, 1024, "vlg_stoneN_1024x1024.raw",  &g_maps.stoneN },
        { "rope",     256,  256, "vlg_rope_256x256.raw",      &g_maps.rope },
        { "net",      256,  256, "vlg_net_256x256.raw",       &g_maps.net },
    };
    const int total = (int)(sizeof(defs) / sizeof(defs[0]));
    int missing = 0;
    for (int i = 0; i < total; ++i)
    {
        if (!loadRawMap(srcDir, defs[i].name, defs[i].w, defs[i].h, defs[i].file,
                        defs[i].w * defs[i].h * 4, *defs[i].slot))
            ++missing;
    }
    g_loaded = (missing == 0);
    if (g_loaded)
        OSG_NOTICE << "[Tidewater] village maps loaded: " << g_maps.loaded << "/" << total
                   << " maps (" << (g_maps.bytes / (1024 * 1024)) << " MiB) from " << srcDir
                   << std::endl;
    // A failed map was already logged by loadRawMap(); twVillageCreate() logs the fallback summary
    // ("material=procedural fallback" + the loaded count) because that is the line that always lands
    // in the captured log next to the scene it describes.
    return g_loaded;
}

// Bind the map set + the `vlgMaps` switch on a village StateSet (call after applyCommonUniforms).
static void applyMaps(osg::StateSet* ss)
{
    ss->addUniform(new osg::Uniform("vlgMaps", g_loaded ? 1.0f : 0.0f));
    if (!g_loaded) return;
    struct Bind { const char* uniform; int unit; osg::Texture2D* tex; };
    const Bind binds[] = {
        { "vlgWoodA", TU_WOOD_A, g_maps.woodA.get() },
        { "vlgWoodN", TU_WOOD_N, g_maps.woodN.get() },
        { "vlgPaintN", TU_PAINT_N, g_maps.paintN.get() },
        { "vlgGrime", TU_GRIME, g_maps.grime.get() },
        { "vlgRoofA", TU_ROOF_A, g_maps.roofA.get() },
        { "vlgRoofN", TU_ROOF_N, g_maps.roofN.get() },
        { "vlgHardN", TU_HARD_N, g_maps.hardN.get() },
        { "vlgThatchA", TU_THATCH_A, g_maps.thatchA.get() },
        { "vlgThatchN", TU_THATCH_N, g_maps.thatchN.get() },
        { "vlgHardA", TU_HARD_A, g_maps.hardA.get() },
        { "vlgRope", TU_ROPE, g_maps.rope.get() },
        { "vlgStoneA", TU_STONE_A, g_maps.stoneA.get() },
        { "vlgStoneN", TU_STONE_N, g_maps.stoneN.get() },
        { "vlgNet", TU_NET, g_maps.net.get() },
    };
    for (const Bind& b : binds)
    {
        if (!b.tex) continue;
        ss->addUniform(new osg::Uniform(b.uniform, b.unit));
        ss->setTextureAttributeAndModes(b.unit, b.tex, osg::StateAttribute::ON);
    }
}

}  // namespace twVlg

#endif
