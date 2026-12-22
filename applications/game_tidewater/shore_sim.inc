// ============================================================================ shore simulation
//
// ShoreSim (src/ocean/ShoreSim.js) as a per-frame fragment pass. A 512^2 RGBA16F field over the
// main beach, updated with a semi-Lagrangian backtrace along the depth-averaged flow:
//   r = foam on the water, g = sand wetness, b = foam stranded on the sand, a = flow speed.
// The ocean, the sand and the spray read it, so the foam band and the waterline are one simulation
// instead of three unrelated analytic approximations.
//
// Ping-pong: two cameras, one writes A and reads B, the other the other way round, and only the one
// that owns this frame's target renders. That avoids rebuilding an FBO every frame; a single camera
// whose colour attachment is swapped per frame does not.

#ifndef TW_SHORE_SIM_INC
#define TW_SHORE_SIM_INC

static const int SHORE_SIM_RES = 512;
// The reference's region: centre (10, -25) in reference coordinates, 380 m across. The local frame
// mirrors x (twWorldX), so the centre is (-10, -25); the box covers the whole beach the cameras see.
static const float SHORE_SIM_CX = -10.0f, SHORE_SIM_CY = -25.0f;
static const float SHORE_SIM_SIZE = 380.0f;

struct ShoreSimPass{
    osg::ref_ptr<osg::Camera> cam[2];
    osg::ref_ptr<osg::Texture2D> tex[2];
    osg::ref_ptr<osg::Uniform> dt;
    osg::ref_ptr<osg::Uniform> minU;
    osg::ref_ptr<osg::Uniform> sizeU;
    osg::ref_ptr<osg::StateSet> ss[2];
    int cur;          // index of the texture written this frame (the one the materials read)
    int frame;        // frames simulated so far (probe trigger)
    bool ready;
};
static ShoreSimPass g_shoreSim;
// Handles for the consumers (the ocean's and the terrain's state sets, created before the pass).
static osg::ref_ptr<osg::Texture2D> g_heightMapTex;

static osg::Texture2D* twCreateSimTarget(int res)
{
    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->allocateImage(res, res, 1, GL_RGBA, GL_FLOAT);
    img->setInternalTextureFormat(GL_RGBA16F_ARB);
    float* p = (float*)img->data();
    const size_t n = (size_t)res * res * 4;
    for (size_t i = 0; i < n; ++i) p[i] = 0.0f;

    osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
    tex->setImage(img.get());
    tex->setTextureSize(res, res);
    tex->setInternalFormat(GL_RGBA16F_ARB);
    tex->setSourceFormat(GL_RGBA);
    tex->setSourceType(GL_FLOAT);
    tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
    tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
    tex->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
    tex->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
    tex->setResizeNonPowerOfTwoHint(false);
    tex->setDataVariance(osg::Object::DYNAMIC);
    return tex.release();
}

static osg::Geometry* twSimQuad()
{
    osg::ref_ptr<osg::Vec3Array> verts = new osg::Vec3Array;
    verts->push_back(osg::Vec3(-1.0f, -1.0f, 0.0f));
    verts->push_back(osg::Vec3(1.0f, -1.0f, 0.0f));
    verts->push_back(osg::Vec3(1.0f, 1.0f, 0.0f));
    verts->push_back(osg::Vec3(-1.0f, 1.0f, 0.0f));
    osg::ref_ptr<osg::DrawElementsUInt> idx = new osg::DrawElementsUInt(GL_TRIANGLES);
    idx->push_back(0); idx->push_back(1); idx->push_back(2);
    idx->push_back(0); idx->push_back(2); idx->push_back(3);
    osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
    geom->setUseDisplayList(false);
    geom->setUseVertexBufferObjects(true);
    geom->setVertexArray(verts.get());
    geom->addPrimitiveSet(idx.get());
    twSetGeometryCullingActive(geom, false);
    return geom.release();
}

static void twCreateShoreSimPass(osg::Group* sceneRoot)
{
    if (!g_heightMapTex.valid() || !g_tex.foamPattern.valid() || !twShoreField::g_tex.valid())
    {
        OSG_WARN << "[Tidewater] shore sim: missing height map / foam texture / shore field"
                 << std::endl;
        return;
    }
    g_shoreSim.tex[0] = twCreateSimTarget(SHORE_SIM_RES);
    g_shoreSim.tex[1] = twCreateSimTarget(SHORE_SIM_RES);
    g_shoreSim.dt = new osg::Uniform("twSimDt", 0.0f);
    g_shoreSim.dt->setDataVariance(osg::Object::DYNAMIC);
    g_shoreSim.minU = new osg::Uniform(
        "shoreSimMin", osg::Vec2(SHORE_SIM_CX - SHORE_SIM_SIZE * 0.5f,
                                 SHORE_SIM_CY - SHORE_SIM_SIZE * 0.5f));
    g_shoreSim.sizeU = new osg::Uniform("shoreSimSize", SHORE_SIM_SIZE);

    for (int k = 0; k < 2; ++k)
    {
        osg::Geode* geode = new osg::Geode;
        geode->setName(k ? "Tidewater_ShoreSimB" : "Tidewater_ShoreSimA");
        geode->addDrawable(twSimQuad());
        geode->setCullingActive(false);

        osg::Program* program = createProgram("post.vert", "shore_sim.frag");
        osg::StateSet* ss = geode->getOrCreateStateSet();
        if (program) ss->setAttributeAndModes(program, osg::StateAttribute::ON);
        ss->setMode(GL_DEPTH_TEST, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
        ss->setMode(GL_BLEND, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
        ss->setMode(GL_LIGHTING, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
        ss->setAttributeAndModes(new osg::Depth(osg::Depth::ALWAYS, 0.0, 1.0, false));

        applyCommonUniforms(ss);
        // Texture units: the shared material block owns 0-4, 9-10, 15, 17, 21-22 and the sky-view
        // LUT at 26 (atmosphere.inc::TEX_UNIT). The simulation therefore lives at 27-29, and it
        // must never put a plain Texture2D on unit 1 (the ocean's WaveTex is a Texture2DArray
        // there; a leftover GL_TEXTURE_2D enable on that unit makes the array sample read zero and
        // the whole sea loses its displacement and whitecaps).
        ss->addUniform(new osg::Uniform("HeightMap", 27));
        ss->addUniform(new osg::Uniform("mapCenter", osg::Vec2(0.0f, 0.0f)));
        ss->addUniform(new osg::Uniform("mapSize", ISLAND_MAP_SIZE));
        ss->setTextureAttributeAndModes(27, g_heightMapTex.get(), osg::StateAttribute::ON);
        ss->addUniform(new osg::Uniform("shoreSimPrev", 28));
        ss->addUniform(g_shoreSim.minU.get());
        ss->addUniform(g_shoreSim.sizeU.get());
        ss->addUniform(new osg::Uniform("shoreSimRes", (float)SHORE_SIM_RES));
        ss->addUniform(g_shoreSim.dt.get());
        // SurfFoam's lace tile: the baked foam pattern is already a tileable RGBA (density, bubbles,
        // mottle, streaks), so the simulation's mottling and the shading's lace come from one image.
        ss->addUniform(new osg::Uniform("shoreSimLace", 29));
        ss->setTextureAttributeAndModes(29, g_tex.foamPattern.get(), osg::StateAttribute::ON);
        ss->addUniform(new osg::Uniform("shoreField", 23));
        ss->addUniform(new osg::Uniform("shoreFieldMin",
                                        osg::Vec2(twShoreField::g_min, twShoreField::g_min)));
        ss->addUniform(new osg::Uniform("shoreFieldSize", twShoreField::g_size));
        ss->setTextureAttributeAndModes(23, twShoreField::g_tex.get(), osg::StateAttribute::ON);
        // the shore knobs the surface uses, so the simulation and the water agree on the sea state
        if (tw_tune::u_period.valid()) ss->addUniform(tw_tune::u_period.get());
        if (tw_tune::u_shoreAmp.valid()) ss->addUniform(tw_tune::u_shoreAmp.get());
        if (tw_tune::u_gamma.valid()) ss->addUniform(tw_tune::u_gamma.get());
        if (tw_tune::u_curl.valid()) ss->addUniform(tw_tune::u_curl.get());
        if (tw_tune::u_sheet.valid()) ss->addUniform(tw_tune::u_sheet.get());
        if (tw_tune::u_spray.valid()) ss->addUniform(tw_tune::u_spray.get());
        ss->addUniform(new osg::Uniform("twBreakSpan", 0.13f));
        // 涌潮推进 is bound through the shared uniform, see applyCommonUniforms().
        // P9: the lip's landing point injects foam here (Breakers.js writes ShoreSim directly from
        // the compute kernel; the same crest state is read from the texture it already produces).
        twBreakers::attachCrest(ss);
        // the simulation's constants (ShoreSim.js:32-41)
        ss->addUniform(new osg::Uniform("twSimDryTime", 28.0f));
        ss->addUniform(new osg::Uniform("twSimFoamLife", 4.5f));
        ss->addUniform(new osg::Uniform("twSimSurfFoamLife", 2.6f));
        ss->addUniform(new osg::Uniform("twSimResidueLife", 5.0f));
        ss->addUniform(new osg::Uniform("twSimFoamGen", 1.0f));
        g_shoreSim.ss[k] = ss;

        osg::ref_ptr<osg::Camera> cam = new osg::Camera;
        cam->setName(k ? "Tidewater_ShoreSimCamB" : "Tidewater_ShoreSimCamA");
        cam->setReferenceFrame(osg::Camera::ABSOLUTE_RF);
        cam->setViewMatrix(osg::Matrix::identity());
        cam->setProjectionMatrix(osg::Matrix::identity());
        cam->setViewport(0, 0, SHORE_SIM_RES, SHORE_SIM_RES);
        // After the shadow cascades (PRE_RENDER 0..2) and before the opaque scene copy (3). The
        // ocean of THIS frame reads the result, so it must not be a POST_RENDER pass.
        cam->setRenderOrder(osg::Camera::PRE_RENDER, 2);
        cam->setRenderTargetImplementation(osg::Camera::FRAME_BUFFER_OBJECT);
        cam->attach(osg::Camera::COLOR_BUFFER, g_shoreSim.tex[k].get());
        cam->setClearMask(GL_COLOR_BUFFER_BIT);
        cam->setClearColor(osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f));
        {
            osg::ref_ptr<osg::DisplaySettings> ds =
                new osg::DisplaySettings(*osg::DisplaySettings::instance());
            ds->setNumMultiSamples(0);
            cam->setDisplaySettings(ds.get());
        }
        cam->setCullingActive(false);
        cam->setAllowEventFocus(false);
        cam->addChild(geode);
        if (sceneRoot) sceneRoot->addChild(cam.get());
        g_shoreSim.cam[k] = cam;
    }
    g_shoreSim.cur = 0;
    g_shoreSim.ready = true;
    OSG_NOTICE << "[Tidewater] ShoreSim: " << SHORE_SIM_RES << "^2 RGBA16F over "
               << SHORE_SIM_SIZE << " m at (" << SHORE_SIM_CX - SHORE_SIM_SIZE * 0.5f << ", "
               << SHORE_SIM_CY - SHORE_SIM_SIZE * 0.5f << "), semi-Lagrangian advection"
               << std::endl;
}

// Give a consumer state set the field texture. Unit 30: the shared material block owns 0-4, 9-10,
// 15, 17, 21-22, the ocean adds 23-25 and the sky-view LUT sits at 26 (atmosphere.inc::TEX_UNIT).
static void twShoreSimAttach(osg::StateSet* ss)
{
    if (!ss) return;
    if (!g_shoreSim.minU.valid()) return;
    ss->addUniform(new osg::Uniform("shoreState", 30));
    // The shader's twShoreStateAt() reads these names (shaderlib.inc). The pass itself uses
    // shoreSimMin/shoreSimSize; only those two names were bound before, so in ocean.frag and
    // terrain.frag `shoreStateMin`/`shoreStateSize` stayed at their default 0 and the UV became
    // xz/0 = inf: the whole ShoresSim field read as 0 everywhere. The advected foam, the wet sand
    // and the flow speed that the ocean, the sand and SurfFoam's flow map all consume were
    // therefore dead values; only the analytic twShoreFoamAt path was seen.
    ss->addUniform(new osg::Uniform("shoreStateMin",
                                    osg::Vec2(SHORE_SIM_CX - SHORE_SIM_SIZE * 0.5f,
                                              SHORE_SIM_CY - SHORE_SIM_SIZE * 0.5f)));
    ss->addUniform(new osg::Uniform("shoreStateSize", SHORE_SIM_SIZE));
    ss->addUniform(g_shoreSim.minU.get());
    ss->addUniform(g_shoreSim.sizeU.get());
    if (g_shoreSim.tex[g_shoreSim.cur].valid())
        ss->setTextureAttributeAndModes(30, g_shoreSim.tex[g_shoreSim.cur].get(),
                                        osg::StateAttribute::ON);
}

// Called once per frame, before the render traversal: pick this frame's writer (it reads last
// frame's state) and hand the state it is about to write to the consumers.
static void twShoreSimStep(float dt)
{
    if (!g_shoreSim.ready) return;
    g_shoreSim.dt->set(dt);
    ++g_shoreSim.frame;
    const int k = g_shoreSim.cur;
    if (g_shoreSim.cam[0].valid()) g_shoreSim.cam[0]->setNodeMask(k == 0 ? ~0u : 0u);
    if (g_shoreSim.cam[1].valid()) g_shoreSim.cam[1]->setNodeMask(k == 1 ? ~0u : 0u);
    // the writer reads the other texture
    if (g_shoreSim.ss[k].valid())
        g_shoreSim.ss[k]->setTextureAttributeAndModes(28, g_shoreSim.tex[1 - k].get(),
                                                      osg::StateAttribute::ON);
    if (g_oceanSS.valid())
        g_oceanSS->setTextureAttributeAndModes(30, g_shoreSim.tex[k].get(), osg::StateAttribute::ON);
    if (g_terrainSS.valid())
        g_terrainSS->setTextureAttributeAndModes(30, g_shoreSim.tex[k].get(), osg::StateAttribute::ON);
    g_shoreSim.cur = 1 - k;
}

// TW_SHORESIMLOG=1: one readback of the whole field at frame 60, printed as per-channel mean / max
// and the four texels around the beach camera. Evidence that the pass runs and what it stores.
struct TwShoreSimProbe : public osg::Camera::DrawCallback
{
    void operator()(osg::RenderInfo& renderInfo) const override
    {
#if defined(OSG_GLES1_AVAILABLE) || defined(OSG_GLES2_AVAILABLE) || defined(OSG_GLES3_AVAILABLE)
        // TW_SHORESIMLOG reads the shore field back with glGetTexImage, which GLES does not
        // provide. It is a debugging aid only, so the whole probe is compiled out on GLES.
        (void)renderInfo;
#else
        if (!g_shoreSim.ready || g_shoreSim.frame != 60) return;
        const char* e = std::getenv("TW_SHORESIMLOG");
        if (!e || !e[0]) return;
        osg::State* state = renderInfo.getState();
        if (!state) return;
        osg::Texture::TextureObject* to =
            g_shoreSim.tex[(g_shoreSim.cur + 1) & 1]->getTextureObject(state->getContextID());
        if (!to) return;
        std::vector<float> buf((size_t)SHORE_SIM_RES * SHORE_SIM_RES * 4);
        GLint prevTex = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
        glBindTexture(GL_TEXTURE_2D, to->id());
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_FLOAT, &buf[0]);
        glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex);
        double sum[4] = { 0, 0, 0, 0 }, mx[4] = { 0, 0, 0, 0 };
        for (size_t i = 0; i < buf.size(); i += 4)
            for (int c = 0; c < 4; ++c)
            {
                sum[c] += buf[i + c];
                if (buf[i + c] > mx[c]) mx[c] = buf[i + c];
            }
        const double n = (double)SHORE_SIM_RES * SHORE_SIM_RES;
        OSG_NOTICE << "[Tidewater] shore sim field: mean foam/wet/residue/flow = "
                   << sum[0] / n << " " << sum[1] / n << " " << sum[2] / n << " " << sum[3] / n
                   << "  max = " << mx[0] << " " << mx[1] << " " << mx[2] << " " << mx[3]
                   << std::endl;
        const float minX = SHORE_SIM_CX - SHORE_SIM_SIZE * 0.5f;
        const float minY = SHORE_SIM_CY - SHORE_SIM_SIZE * 0.5f;
        const int tx = (int)((-15.0f - minX) / SHORE_SIM_SIZE * SHORE_SIM_RES);
        const int ty = (int)((-58.0f - minY) / SHORE_SIM_SIZE * SHORE_SIM_RES);
        for (int dy = -1; dy <= 1; dy += 2)
            for (int dx = -1; dx <= 1; dx += 2)
            {
                const int k = (ty + dy) * SHORE_SIM_RES + (tx + dx);
                if (k < 0 || k >= SHORE_SIM_RES * SHORE_SIM_RES) continue;
                OSG_NOTICE << "[Tidewater]   texel(" << tx + dx << "," << ty + dy << ") = "
                           << buf[k * 4] << " " << buf[k * 4 + 1] << " " << buf[k * 4 + 2] << " "
                           << buf[k * 4 + 3] << std::endl;
            }
#endif
    }
};
static void twShoreSimInstallProbe(osg::Camera* post)
{
#if OSG_VERSION_GREATER_THAN(3, 5, 9)
    if (post) post->addFinalDrawCallback(new TwShoreSimProbe);
#else
    if (post) { post->setFinalDrawCallback(new TwShoreSimProbe);
        OSG_WARN << "[Tidewater] chaining final draw callbacks requires OSG 3.6.0+" << std::endl; }
#endif
}
#endif
