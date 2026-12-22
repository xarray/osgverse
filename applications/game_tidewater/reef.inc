// ============================================================================ P12: reef / corals
//
// The reference's reef (src/world/Reef.js + reef/ReefGeometry.js) is a procedural WebGPU scene
// with ~76 000 hard instances plus 7 300 alpha-tested fans and plumes, culled per frame with LOD.
// Re-implementing its ~40 geometry generators in C++ was not the point of P12 and would have been
// a hand-modelled approximation. Instead the assets are BAKED straight out of the running reference
// page (round23/tools/export_reef.js): the reference's own per-frame cull result at the underwater
// review camera, its own instance transform + per-colony warp, its own surface palette.
//
// The bake stores, in the local Z-up frame:
//   * every hard / soft instance the reference draws at the underwater review camera
//     (main + LOD cross-fade channel), plus everything within 24 m of the eye in any direction so
//     the camera can be turned;
//   * world-space triangles (31 chunks on a 12 m grid, so OSG can frustum-cull them);
//   * per vertex: position, normal, baked linear albedo, (height fraction, occlusion, surface id,
//     per-colony seed). The per-pixel patterns and the underwater light path are in reef.frag.
//
// M2: the bake is the review-camera cull PLUS a bay-foreground layer (gen/tw_gen_reef.h BAKE_BAY_*)
// and it is built at start-up and shown both above and below the water: from the beach / pier /
// aerial cameras the reference shows the bay reef through the water, and reef.frag has an
// above-water path (sun + sky + cascade/cloud shadow) for it. Above the surface it is in the opaque
// scene copy as well, so the water's refraction sees it.

#ifndef TW_REEF_INC
#define TW_REEF_INC

#include "gen/tw_gen_reef.h"

struct TwReef
{
    osg::ref_ptr<osg::Group> group;
    int chunks = 0;
    int vertices = 0;
    int triangles = 0;
    bool loaded = false;
    bool shadowBound = false;   // M2: shadow map inputs attached once the cascades exist
};
static TwReef g_reef;

// 64^3 tileable 4-channel value noise, the local equivalent of ReefNoise.js's volume: one fetch
// gives four independent noise values so the per-pixel patterns and the bump gradients are cheap.
// An 8^3 random lattice, trilinearly expanded with wrapping, gives ~8 cells per tile.
static osg::Texture3D* twReefNoiseTexture()
{
    static osg::ref_ptr<osg::Texture3D> tex;
    if (tex.valid()) return tex.get();
    const int N = 64, L = 8, CH = 4;
    unsigned int s = 123456789u;
    std::vector<float> lat((size_t)L * L * L * CH);
    for (size_t i = 0; i < lat.size(); ++i)
    {
        s = s * 1664525u + 1013904223u;
        lat[i] = (float)((s >> 8) & 0xffffffu) / 16777216.0f;
    }
    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->allocateImage(N, N, N, GL_RGBA, GL_UNSIGNED_BYTE);
    unsigned char* out = img->data();
    for (int z = 0; z < N; ++z)
    for (int y = 0; y < N; ++y)
    for (int x = 0; x < N; ++x)
    {
        const float fx = x * (float)L / N, fy = y * (float)L / N, fz = z * (float)L / N;
        const int ix = (int)fx, iy = (int)fy, iz = (int)fz;
        float tx = fx - ix, ty = fy - iy, tz = fz - iz;
        tx = tx * tx * (3.0f - 2.0f * tx);
        ty = ty * ty * (3.0f - 2.0f * ty);
        tz = tz * tz * (3.0f - 2.0f * tz);
        const int x0 = ix % L, x1 = (ix + 1) % L;
        const int y0 = iy % L, y1 = (iy + 1) % L;
        const int z0 = iz % L, z1 = (iz + 1) % L;
        for (int c = 0; c < CH; ++c)
        {
            const size_t b = (size_t)c;
            const float v000 = lat[(((size_t)z0 * L + y0) * L + x0) * CH + b];
            const float v100 = lat[(((size_t)z0 * L + y0) * L + x1) * CH + b];
            const float v010 = lat[(((size_t)z0 * L + y1) * L + x0) * CH + b];
            const float v110 = lat[(((size_t)z0 * L + y1) * L + x1) * CH + b];
            const float v001 = lat[(((size_t)z1 * L + y0) * L + x0) * CH + b];
            const float v101 = lat[(((size_t)z1 * L + y0) * L + x1) * CH + b];
            const float v011 = lat[(((size_t)z1 * L + y1) * L + x0) * CH + b];
            const float v111 = lat[(((size_t)z1 * L + y1) * L + x1) * CH + b];
            const float a0 = v000 + (v100 - v000) * tx, a1 = v010 + (v110 - v010) * tx;
            const float a2 = v001 + (v101 - v001) * tx, a3 = v011 + (v111 - v011) * tx;
            const float b0 = a0 + (a1 - a0) * ty, b1 = a2 + (a3 - a2) * ty;
            const float v = b0 + (b1 - b0) * tz;
            out[(((size_t)z * N + y) * N + x) * 4 + c] = (unsigned char)(v * 255.0f + 0.5f);
        }
    }
    img->setInternalTextureFormat(GL_RGBA8);
    tex = new osg::Texture3D;
    tex->setImage(img.get());
    tex->setFilter(osg::Texture3D::MIN_FILTER, osg::Texture3D::LINEAR);
    tex->setFilter(osg::Texture3D::MAG_FILTER, osg::Texture3D::LINEAR);
    tex->setWrap(osg::Texture3D::WRAP_S, osg::Texture3D::REPEAT);
    tex->setWrap(osg::Texture3D::WRAP_T, osg::Texture3D::REPEAT);
    tex->setWrap(osg::Texture3D::WRAP_R, osg::Texture3D::REPEAT);
    tex->setResizeNonPowerOfTwoHint(false);
    tex->setUnRefImageDataAfterApply(false);
    OSG_NOTICE << "[Tidewater] Reef noise volume: 64^3 RGBA8" << std::endl;
    return tex.get();
}

static void twReefSetVisible(bool visible)
{
    if (!g_reef.group.valid()) return;
    // M2: reef.frag shades the above-water part with the scene's sun-shadow cascades and cloud
    // shadow (reference: every non-water material gets them). The cascades are created after the
    // reef node is built, so bind the (shared) shadow inputs on the first frame they exist.
    if (!g_reef.shadowBound && g_shadow.ready)
    {
        applyShadowToStateSets(g_reef.group.get());
        g_reef.shadowBound = true;
    }
    g_reef.group->setNodeMask(visible ? 0xffffffffu : 0u);
}

// The chunk geometries share one big vertex array, so the default bounds would be the whole reef
// for every chunk (no frustum culling at all). Report the chunk's own box instead.
struct TwReefChunk : public osg::Geometry
{
    osg::BoundingBox chunkBox;
    explicit TwReefChunk(const osg::BoundingBox& bb) : chunkBox(bb) {}
    TwReefChunk(const TwReefChunk& rhs, const osg::CopyOp& op = osg::CopyOp::SHALLOW_COPY)
        : osg::Geometry(rhs, op), chunkBox(rhs.chunkBox) {}
    osg::Object* cloneType() const { return new TwReefChunk(chunkBox); }
    osg::Object* clone(const osg::CopyOp& op) const { return new TwReefChunk(*this, op); }
    osg::BoundingBox computeBoundingBox() const { return chunkBox; }
#if OSG_VERSION_GREATER_THAN(3, 3, 0)
    osg::BoundingSphere computeBound() const
    { return osg::BoundingSphere(chunkBox.center(), chunkBox.radius()); }
#else
    osg::BoundingBox computeBound() const { return chunkBox; }
#endif
};

static osg::Node* twReefCreate(const std::string& path)
{
    FILE* fp = std::fopen(path.c_str(), "rb");
    if (!fp)
    {
        OSG_WARN << "[Tidewater] reef bake not found: " << path << std::endl;
        return NULL;
    }
    std::fseek(fp, 0, SEEK_END);
    const long size = std::ftell(fp);
    std::fseek(fp, 0, SEEK_SET);
    std::vector<unsigned char> data((size_t)size);
    if (std::fread(data.data(), 1, data.size(), fp) != data.size())
    {
        std::fclose(fp);
        OSG_WARN << "[Tidewater] reef bake truncated" << std::endl;
        return NULL;
    }
    std::fclose(fp);
    if (data.size() < 16 || std::memcmp(data.data(), "TWREEF01", 8) != 0)
    {
        OSG_WARN << "[Tidewater] reef bake has a bad header" << std::endl;
        return NULL;
    }
    const unsigned int nChunk = *(const unsigned int*)&data[8];
    const unsigned int nv = *(const unsigned int*)&data[12];
    const size_t chunkBytes = 16 + (size_t)nChunk * 32;
    const size_t vBytes = (size_t)nv * 13 * sizeof(float);
    if (chunkBytes + vBytes > data.size())
    {
        OSG_WARN << "[Tidewater] reef bake size mismatch" << std::endl;
        return NULL;
    }
    const size_t iBytes = data.size() - chunkBytes - vBytes;
    const unsigned int ni = (unsigned int)(iBytes / sizeof(unsigned int));

    osg::ref_ptr<osg::Vec3Array> pos = new osg::Vec3Array(nv);
    osg::ref_ptr<osg::Vec3Array> nrm = new osg::Vec3Array(nv);
    osg::ref_ptr<osg::Vec4Array> col = new osg::Vec4Array(nv);
    osg::ref_ptr<osg::Vec4Array> aux = new osg::Vec4Array(nv);
    const float* vf = (const float*)&data[chunkBytes];
    for (unsigned int i = 0; i < nv; ++i)
    {
        const float* v = vf + (size_t)i * 13;
        (*pos)[i].set(v[0], v[1], v[2]);
        (*nrm)[i].set(v[3], v[4], v[5]);
        (*col)[i].set(v[6], v[7], v[8], 1.0f);
        (*aux)[i].set(v[9], v[10], v[11], v[12]);
    }
    const unsigned int* idx = (const unsigned int*)&data[chunkBytes + vBytes];

    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->setName("TwReef");
    for (unsigned int c = 0; c < nChunk; ++c)
    {
        const float* e = (const float*)&data[16 + (size_t)c * 32];
        const unsigned int start = *(const unsigned int*)&data[16 + (size_t)c * 32 + 16];
        const unsigned int count = *(const unsigned int*)&data[16 + (size_t)c * 32 + 20];
        if (count == 0 || start + count > ni) continue;
        osg::BoundingBox bb;
        for (unsigned int k = 0; k < count; ++k) bb.expandBy((*pos)[idx[start + k]]);
        TwReefChunk* geo = new TwReefChunk(bb);
        geo->setUseDisplayList(false);
        geo->setUseVertexBufferObjects(true);
        geo->setVertexArray(pos.get());
        geo->setNormalArray(nrm.get(), osg::Array::BIND_PER_VERTEX);
        geo->setColorArray(col.get(), osg::Array::BIND_PER_VERTEX);
        geo->setVertexAttribArray(4, aux.get(), osg::Array::BIND_PER_VERTEX);
        geo->addPrimitiveSet(new osg::DrawElementsUInt(GL_TRIANGLES, count, (const GLuint*)(idx + start)));
        geode->addDrawable(geo);
    }

    osg::StateSet* ss = geode->getOrCreateStateSet();
    osg::Program* program = createProgram("reef.vert", "reef.frag");
    if (program) ss->setAttributeAndModes(program, osg::StateAttribute::ON);
    applyCommonUniforms(ss);
    // Calibration knobs. Defaults are the P12 calibration (a direct/ambient split that reproduces
    // the reference's underwater light budget for the reef: the reference's reef is strongly
    // self-shadowed by the surrounding colony canopy, which this static shade approximates by
    // weighting the ambient term up). TW_REEFSUN / TW_REEFAMB / TW_REEFALB override per run.
    tw_tune::u_reefSun = new osg::Uniform("reefSun", tw_tune::g_v.reefSun);
    tw_tune::u_reefAmb = new osg::Uniform("reefAmb", tw_tune::g_v.reefAmb);
    tw_tune::u_reefAlb = new osg::Uniform("reefAlbedo", tw_tune::g_v.reefAlb);
    // M2 Wave9: TW_REEFMEADOW (1 = back-reef dark seagrass mats, 0 = fallback); reef.frag discards
    // the surface-21 layer when it is 0.
    tw_tune::u_reefMeadow = new osg::Uniform("reefMeadow", tw_tune::g_v.reefMeadow);
    ss->addUniform(tw_tune::u_reefSun.get());
    ss->addUniform(tw_tune::u_reefAmb.get());
    ss->addUniform(tw_tune::u_reefAlb.get());
    ss->addUniform(tw_tune::u_reefMeadow.get());
    // unit 31 is the only texture unit the rest of the app leaves free (0..30 are taken).
    ss->addUniform(new osg::Uniform("reefNoiseTex", 31));
    ss->setTextureAttributeAndModes(31, twReefNoiseTexture(), osg::StateAttribute::ON);
    ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);   // per-vertex winding after the bake is not trustworthy
    ss->setRenderBinDetails(6, "RenderBin");

    g_reef.group = new osg::Group;
    g_reef.group->setName("Tidewater_Reef");
    g_reef.group->addChild(geode.get());
    g_reef.chunks = (int)nChunk;
    g_reef.vertices = (int)nv;
    g_reef.triangles = (int)(ni / 3);
    g_reef.loaded = true;
    OSG_NOTICE << "[Tidewater] Reef bake: " << nChunk << " chunks, " << nv << " vertices, "
               << ni / 3 << " triangles, " << (size / 1048576.0) << " MB" << std::endl;
    return g_reef.group.get();
}

#endif
