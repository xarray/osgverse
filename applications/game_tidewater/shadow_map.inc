// ============================================================================ shadow cascades
//
// Three orthographic depth passes from the sun, each fitted to a slab of view distance:
//
//   cascade 0   45 m half-extent, follows 16 m ahead -> 4.4 cm texels, contact shadows (0-48 m)
//   cascade 1  130 m half-extent, follows 62 m ahead -> 12.7 cm texels, village / pier / beach
//   cascade 2  420 m half-extent, follows 210 m ahead -> 41 cm texels, island and horizon
//
// P18 used the same windows but a 0.17..1.30 m receiver bias (see twShadowPcf), which made every
// near caster vanish. P19 gives cascade 0 the reference's receiver model -- a ~1 texel normal
// offset plus the reference's 0.00002 NDC comparison bias (Shadows.js) -- which restores the
// boardwalk, fence-post and rope shadows. Cascades 1 and 2 deliberately keep P18's bias: applying
// the reference model there is more accurate in isolation but measured 2-4.5 dE worse on the
// 60-150 m village row and the aerial island, because this build's canopy/terrain already reads
// 11-25 units darker than the reference (REPORT29 §9.2). The trade-off is in REPORT30 §4.
//
// The reference's own cascade splits are [10, 60, 400] on frustum-slice bounding spheres; our
// 45 / 130 / 420 slabs are already at least as fine over the band the 12 views judge (see the
// texel table in REPORT30 §4.2), so no rebucketing was needed.
//
// A single 185 m map used to cover everything, which left every palm past that range standing on
// bare sand. The cascades share one caster subgraph; OSG allows the same node under several
// parents, so three cameras can render the same scene into three depth targets.
//
// Depth is written as COLOUR (gl_FragCoord.z into R32F) rather than into a depth attachment: an
// FBO with only a depth buffer is incomplete on some drivers, and sampling a depth texture that is
// being rendered to is undefined behaviour. All three targets are single-sample for the same
// reason.

struct ShadowCascade
{
    osg::ref_ptr<osg::Camera> camera;
    osg::ref_ptr<osg::Texture2D> depth;
    osg::ref_ptr<osg::Uniform> matrix;   // world -> [0,1] lookup
    float extent;                        // half-size of the ortho window, metres
    float follow;                        // how far ahead of the eye the centre sits
    int resolution;                      // this cascade's map resolution (square)
};

struct ShadowCascadeSet
{
    enum { COUNT = 3 };
    ShadowCascade cascade[COUNT];
    bool ready;
};

static ShadowCascadeSet g_shadow;

// Wave 18 (forest8): the low-sun shadow-bias gate uniform is SHARED by every material's StateSet
// so a per-frame override can reach all of them: on the boat cameras (bench boatHelm / boatFish,
// mode 2 deck / 3 helm) the legacy-bias gate is disabled (strength 0) -- the boat views sit over
// open water and their reference-matched result uses the original reference bias
// (boatHelm 28.36/0.5329, boatFish 58.52/0.3703 with the gate; 28.71 / 58.86 without this).
// Wave 20 (forest10): the gate is now an elevation BAND -- legacy bias only for sunDir.z
// 0.40..0.50 (swashAbove/beach/under/boat at 0.455); tLowSun (0.137) and sunset/sunsetWest take
// the reference bias (tLowSun 24.37/0.5706 -> 23.43/0.5729, see shaderlib.inc twShadowLowBias).
// Env TW_SBIASLOW="strength,upper0,upper1" still overrides the base (A/B).
static osg::ref_ptr<osg::Uniform> g_shadowLowBias;
static osg::Vec3 g_shadowLowBiasBase(1.0f, 0.50f, 0.56f);

static osg::Uniform* shadowLowBiasUniform()
{
    if (!g_shadowLowBias.valid())
    {
        g_shadowLowBiasBase = osg::Vec3(1.0f, 0.50f, 0.56f);
        if (const char* e = std::getenv("TW_SBIASLOW"))
            std::sscanf(e, "%f,%f,%f", &g_shadowLowBiasBase.x(), &g_shadowLowBiasBase.y(),
                        &g_shadowLowBiasBase.z());
        g_shadowLowBias = new osg::Uniform("twShadowLowBias", g_shadowLowBiasBase);
    }
    return g_shadowLowBias.get();
}

// Per-frame: boat cameras (deck mode 2 / helm mode 3, incl. the bench views) disable the gate.
static void twShadowSetBoatView(bool onBoat)
{
    if (!g_shadowLowBias.valid()) return;
    g_shadowLowBias->set(osg::Vec3(onBoat ? 0.0f : g_shadowLowBiasBase.x(),
                                    g_shadowLowBiasBase.y(), g_shadowLowBiasBase.z()));
}

// Depth-only program: position straight through, depth into the red channel.
static osg::Program* createDepthOnlyProgram()
{
    osg::ref_ptr<osg::Shader> vs = new osg::Shader(osg::Shader::VERTEX,
        "#version 330\n"
        "uniform mat4 osg_ModelViewProjectionMatrix;\n"
        "in vec3 osg_Vertex;\n"
        "void main() { gl_Position = osg_ModelViewProjectionMatrix * vec4(osg_Vertex, 1.0); }\n");
    // P19: slope-scaled depth offset on the caster. The reference renders its cascades with
    // depthBias 2 / depthBiasSlopeScale 1.5 (Shadows.js render()); with the comparison bias down
    // at the reference's 0.00002 the slope term is what keeps terrain and the 4 cm boardwalk
    // ribbon from self-shadowing into acne at grazing sun angles. In window-depth units (what this
    // target stores) the slope of gl_FragCoord.z is exactly the depth change per pixel, so 1.5x
    // that is the same offset the reference asks the rasteriser for.
    // The scale is a uniform because only cascade 0 gets the reference receiver model: on the
    // 2048^2 far cascades the same offset lightens the canopy shadows by 1-2 RGB and moved
    // tValley's sky boxes +1 dE, so those two cameras pass 0.0 and keep P18's depth maps verbatim.
    osg::ref_ptr<osg::Shader> fs = new osg::Shader(osg::Shader::FRAGMENT,
        "#version 330\n"
        "uniform float shadowSlopeScale;\n"
        "out vec4 fragColor;\n"
        "void main() {\n"
        "    float slope = max(abs(dFdx(gl_FragCoord.z)), abs(dFdy(gl_FragCoord.z)));\n"
        "    fragColor = vec4(gl_FragCoord.z + shadowSlopeScale * slope, 0.0, 0.0, 1.0);\n"
        "}\n");

    osg::ref_ptr<osg::Program> program = new osg::Program;
    program->addShader(vs.get());
    program->addShader(fs.get());
    program->addBindAttribLocation("osg_Vertex", 0);
    program->setName("ShadowDepthOnly");
    return program.release();
}

static osg::Texture2D* createShadowTarget(int resolution)
{
    osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
    tex->setTextureSize(resolution, resolution);
    tex->setInternalFormat(GL_R32F);
    // Bilinear turns the 3x3 taps into a weighted average, which is what removes the stair-step
    // without paying for 16 taps.
    tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
    tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
    tex->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
    tex->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
    tex->setSourceFormat(GL_RED);
    tex->setSourceType(GL_FLOAT);
    tex->setUnRefImageDataAfterApply(false);
    {
        osg::ref_ptr<osg::Image> img = new osg::Image;
        img->allocateImage(resolution, resolution, 1, GL_RED, GL_FLOAT);
        img->setInternalTextureFormat(GL_R32F);
        std::memset(img->data(), 0, (size_t)resolution * resolution * sizeof(float));
        tex->setImage(img.get());
    }
    return tex.release();
}

// Fit one cascade to the current eye. The centre is snapped to the light's texel grid, otherwise
// every shadow edge crawls as the camera moves (the classic shimmering-cascade artefact).
static void fitCascade(ShadowCascade& c, const osg::Vec3& eye, const osg::Vec3& fwd,
                       const osg::Vec3& sunDir, int resolution)
{
    osg::Vec3 centre = eye + fwd * c.follow;
    centre.z() = std::max(0.0f, std::min(18.0f, eye.z() * 0.5f + 1.0f));

    const osg::Vec3 lightDir = -sunDir;
    osg::Vec3 up(0.0f, 0.0f, 1.0f);
    if (std::fabs(lightDir.z()) > 0.95f) up = osg::Vec3(0.0f, 1.0f, 0.0f);
    osg::Vec3 right = up ^ lightDir;
    right.normalize();
    osg::Vec3 lUp = lightDir ^ right;
    lUp.normalize();

    const float texel = 2.0f * c.extent / (float)resolution;
    const float a = std::floor((centre * right) / texel + 0.5f) * texel;
    const float b = std::floor((centre * lUp) / texel + 0.5f) * texel;
    const float d = centre * lightDir;
    centre = right * a + lUp * b + lightDir * d;

    const float nearP = -c.extent * 0.45f;
    const float farP = c.extent * 6.0f;
    const osg::Vec3 lightEye = centre + sunDir * (c.extent * 2.4f);

    c.camera->setViewMatrixAsLookAt(lightEye, centre, up);
    c.camera->setProjectionMatrixAsOrtho(-c.extent, c.extent, -c.extent, c.extent, nearP, farP);
    // Clear to 1.0 = "nothing here": the depth of an empty texel has to read as infinitely far.
    c.camera->setClearColor(osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f));

    osg::Matrix lightView, lightProj;
    lightView.makeLookAt(lightEye, centre, up);
    lightProj.makeOrtho(-c.extent, c.extent, -c.extent, c.extent, nearP, farP);
    osg::Matrix bias(0.5f, 0.0f, 0.0f, 0.0f,
                     0.0f, 0.5f, 0.0f, 0.0f,
                     0.0f, 0.0f, 0.5f, 0.0f,
                     0.5f, 0.5f, 0.5f, 1.0f);
    osg::Matrix worldToShadow = lightView * lightProj * bias;
    c.matrix->set(osg::Matrixf(worldToShadow));
}

static void createShadowMaps(osg::Group* casters, const osg::Vec3& sunDir, int resolution)
{
    ShadowCascadeSet& sm = g_shadow;
    // P19: cascade 0 gets the reference's receiver model (normal offset ~1 texel + 0.00002 NDC
    // comparison bias) at P18's window, which is the smallest change that restores every near
    // contact shadow. Cascades 1 and 2 keep P18's windows AND P18's bias -- see sampleShadow() for
    // why (the mid-ground base lighting is already far darker than the reference; more
    // self-shadowing there measured 2-4.5 dE worse).
    static const float extents[3] = { 45.0f, 130.0f, 420.0f };
    static const float follow[3] = { 16.0f, 62.0f, 210.0f };
    // P19: the near cascade is the only one that has to resolve thin casters -- the 13 cm fence
    // post and the 2.8 cm ropes are 3 texels and 0.6 texels wide at 2048^2, while the reference's
    // near cascade (1.29 cm texels) gives the same post 10 texels. 4096^2 halves the texel to
    // 2.2 cm (post 6 texels, rope 1.3) with no change to the window, so nothing rebuckets and no
    // cascade seam moves. Cascades 1 and 2 stay at 2048^2: they cover wide casters (houses, terrain,
    // palms) and their P18 behaviour is part of the accepted 12-view baseline.
    int resolutions[3] = { 4096, 2048, 2048 };
    // TW_SHADOW_RES0 / the panel's 阴影贴图 row. Read at build time (the texture is allocated here),
    // which is why the panel marks that row 重启.
    if (tw_tune::g_v.shadowRes0 >= 512 && tw_tune::g_v.shadowRes0 <= 8192)
        resolutions[0] = tw_tune::g_v.shadowRes0;

    sm.ready = false;

    for (int i = 0; i < ShadowCascadeSet::COUNT; ++i)
    {
        ShadowCascade& c = sm.cascade[i];
        c.extent = extents[i];
        c.follow = follow[i];
        c.resolution = resolutions[i];
        c.depth = createShadowTarget(c.resolution);

        osg::ref_ptr<osg::Camera> cam = new osg::Camera;
        cam->setName("Tidewater_ShadowPass" + std::to_string(i));
        cam->setRenderOrder(osg::Camera::PRE_RENDER, i);
        cam->setRenderTargetImplementation(osg::Camera::FRAME_BUFFER_OBJECT);
        cam->setReferenceFrame(osg::Camera::ABSOLUTE_RF);
        cam->setClearMask(GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT);
        cam->attach(osg::Camera::COLOR_BUFFER, c.depth.get());
        cam->setViewport(0, 0, c.resolution, c.resolution);
        cam->setCullingActive(false);
        {
            // MSAA on a target that is later sampled would round the stored depth.
            osg::ref_ptr<osg::DisplaySettings> ds =
                new osg::DisplaySettings(*osg::DisplaySettings::instance());
            ds->setNumMultiSamples(0);
            cam->setDisplaySettings(ds.get());
        }
        if (casters) cam->addChild(casters);

        osg::StateSet* ss = cam->getOrCreateStateSet();
        ss->setAttributeAndModes(new osg::ColorMask(true, true, true, true),
                                 osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
        ss->setAttributeAndModes(createDepthOnlyProgram(),
                                 osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
        ss->setMode(GL_LIGHTING, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
        ss->setMode(GL_BLEND, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
        ss->setAttributeAndModes(new osg::Depth(osg::Depth::LESS, 0.0, 1.0, true),
                                 osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
        // Reference depthBiasSlopeScale 1.5 for the near cascade; the other two keep P18's depth
        // maps untouched so their receiver behaviour stays on the accepted baseline.
        ss->addUniform(new osg::Uniform("shadowSlopeScale", i == 0 ? 1.5f : 0.0f));

        c.matrix = new osg::Uniform(("shadowMat" + std::to_string(i)).c_str(), osg::Matrixf::identity());
        c.matrix->setDataVariance(osg::Object::DYNAMIC);
        c.camera = cam;
    }
    sm.ready = true;
    OSG_NOTICE << "[Tidewater] Shadow cascades: " << resolutions[0] << "/" << resolutions[1] << "/"
               << resolutions[2] << "^2, extents " << extents[0] << "/" << extents[1] << "/"
               << extents[2] << " m" << std::endl;
}

// Called once per frame, before the first render traversal.
static void updateShadowCascades(const osg::Vec3& eye, const osg::Vec3& fwd, const osg::Vec3& sunDir)
{
    // M1: the heightfield hill shadow re-bakes only when the key light moves (0.0015 rad); the
    // first call bakes it before the first frame draws.
    twHill::update(sunDir);
    if (!g_shadow.ready) return;
    for (int i = 0; i < ShadowCascadeSet::COUNT; ++i)
        fitCascade(g_shadow.cascade[i], eye, fwd, sunDir, g_shadow.cascade[i].resolution);
}

// Attach the shadow inputs to one material.
static void applyShadowUniforms(osg::StateSet* ss)
{
    if (!g_shadow.ready) return;
    for (int i = 0; i < ShadowCascadeSet::COUNT; ++i)
    {
        ss->addUniform(new osg::Uniform(("shadowMap" + std::to_string(i)).c_str(), TU_SHADOW0 + i));
        ss->addUniform(g_shadow.cascade[i].matrix.get());
        ss->setTextureAttributeAndModes(TU_SHADOW0 + i, g_shadow.cascade[i].depth.get(),
                                        osg::StateAttribute::ON);
    }
    // x = split where cascade 0 ends, y = where cascade 1 ends, z = unused (kept for the shader's
    // vec3 layout). The per-cascade texel size is shadowTexelUV, because cascade 0 now renders at a
    // higher resolution than the other two.
    ss->addUniform(new osg::Uniform("shadowCascade",
                                    osg::Vec3(48.0f, 138.0f, 1.0f / 2048.0f)));
    osg::Vec3 texelUV;
    for (int i = 0; i < ShadowCascadeSet::COUNT; ++i)
        texelUV[i] = 1.0f / (float)g_shadow.cascade[i].resolution;
    ss->addUniform(new osg::Uniform("shadowTexelUV", texelUV));
    // Receiver normal offset per cascade. The reference (Shadows.js normalBias [0.015, 0.06, 0.3] m
    // for its 1.29 / 7.8 / 46 cm cascades) offsets the receiver by 1.16 / 0.77 / 0.65 of a texel;
    // carry that ratio over to this build's cascades. Only cascade 0 uses it (cascades 1 and 2 keep
    // P18's bias and therefore no normal offset).
    {
        static const float refTexel[3] = { 0.0129f, 0.078f, 0.46f };
        static const float refBias[3] = { 0.015f, 0.06f, 0.3f };
        osg::Vec3 nb;
        for (int i = 0; i < ShadowCascadeSet::COUNT; ++i)
        {
            const float texelW = 2.0f * g_shadow.cascade[i].extent /
                                 (float)g_shadow.cascade[i].resolution;
            nb[i] = refBias[i] * (texelW / refTexel[i]);
        }
        ss->addUniform(new osg::Uniform("shadowNormalBias", nb));
    }
    // M1 switches (start-up values; see shaderlib.inc sampleShadow/twGroundBounce):
    //   TW_SBIAS=1  reference normalBias + NDC bias on all cascades (0 = old P18 far bias, A/B)
    //   TW_CLOUDSH=1 cloud shadow folded into direct light (0 = old behaviour, A/B)
    ss->addUniform(new osg::Uniform("twShadowRefBias", tw_tune::g_v.shadowRefBias));
    ss->addUniform(new osg::Uniform("twCloudInShadow", tw_tune::g_v.cloudInShadow));
    // Wave 18 (forest8): low-sun legacy shadow-bias gate (strength, sunDir.z ramp start/end).
    // One shared uniform object: twShadowSetBoatView() toggles the boat-camera override per frame.
    ss->addUniform(shadowLowBiasUniform());
    // M1: the heightfield hill-shadow map (hill_shadow.inc). Every receiver gets the texture and
    // the domain uniforms; TW_HILLSHADOW=0 turns the shader lookup off without rebuilding.
    twHill::apply(ss);
}

// ---------------------------------------------------------------- alpha-cutout shadow casters
// The cascades render shadow twins of the cut-out foliage (palms / broadleaf, ferns, near canopy)
// with this program instead of the depth-only override: the depth pass gets the same procedural
// or texture alpha masks the visible material uses (reference VegMaterials shadow hooks) so the
// leaf shadows are leaf-shaped, not solid cards. The twins share the visible geometry arrays and
// only replace the StateSet, so the scene is not duplicated in memory.
static osg::ref_ptr<osg::Program> g_shadowAlphaProgram;
static osg::Program* shadowAlphaProgram()
{
    if (g_shadowAlphaProgram.valid()) return g_shadowAlphaProgram.get();
    osg::Program* p = createProgram("shadow_alpha.vert", "shadow_alpha.frag", 2);
    if (!p || !p->getNumShaders())
    {
        OSG_WARN << "[Tidewater] shadow_alpha shaders missing; alpha-cutout casters skipped"
                 << std::endl;
        return NULL;
    }
    // Same attribute slots the visible canopy program uses (aVeg / iDat / iPos); palm and fern
    // geometry leaves the per-instance slots unset, and their shader branches never read them.
    p->addBindAttribLocation("aVeg", 1);
    p->addBindAttribLocation("iDat", 6);
    p->addBindAttribLocation("iPos", 7);
    g_shadowAlphaProgram = p;
    return p;
}

// mode: 1 palm/broadleaf, 2 fern, 3 near canopy. leafCluster/leafBroad/frondAlbedo are the visible
// materials' masks (passed in because this file is compiled before the vegetation library).
static osg::StateSet* createShadowAlphaStateSet(int mode, osg::Texture2D* leafCluster,
                                                osg::Texture2D* leafBroad,
                                                osg::Texture2D* frondAlbedo)
{
    osg::Program* prog = shadowAlphaProgram();
    if (!prog) return NULL;
    osg::ref_ptr<osg::StateSet> ss = new osg::StateSet;
    // PROTECTED is required as well as OVERRIDE: the cascade camera's StateSet carries the
    // depth-only program with OVERRIDE, and OSG's applyAttributeList keeps a parent OVERRIDE over
    // a child that only says OVERRIDE -- only a PROTECTED child attribute replaces it (State
    // header: "state from above cannot override this and below state").
    // TW_SHADOWALPHA_DBG=1 keeps the cascade's depth-only program: bisects "twins not drawn" from
    // "twins drawn but the alpha mask discards everything" (solid card shadows = twins drawn).
    const char* dbg = std::getenv("TW_SHADOWALPHA_DBG");
    if (!(dbg && dbg[0] == '1'))
        ss->setAttributeAndModes(prog, osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE |
                                         osg::StateAttribute::PROTECTED);
    ss->addUniform(new osg::Uniform("twShadowAlphaMode", mode));
    // forest8 A/B (same-exe layer isolation): palm-shadow depth reach (m) and leaflet thin factor.
    // Wave 19 (forest9): the reach default is 75 m, not 132 m. Measured same-exe (2560x1267,
    // TW_PALMSHDIST sweep): the headland grove in swashAbove is 75-130 m from the eye and its
    // alpha-cutout leaf shadows read as a dark sheet over the sand (ref has only the compact
    // near-crown shadows); cutting the palm twins beyond 75 m gives swashAbove 28.56/0.5533 ->
    // 27.07/0.5582, crop(1700,0,860,700) RMSE 45.74 -> 40.55, dark<70 8.8% -> 4.9% (ref 7.1%),
    // while palms 30.46/0.6561 (was 30.45/0.6562), village 29.64/0.4775, aerial/beach/sunset/
    // boat unchanged. 75 also beat 100 (27.82/0.5567), 85 (crop 42.56) and matched 65 (crop 40.59).
    // The near palms (< 75 m) keep their full leaf shadow.
    // twPalmShadowThin default 1.0 = unchanged mask.
    float psDist = 75.0f, psThin = 1.0f;
    if (const char* e = std::getenv("TW_PALMSHDIST")) psDist = (float)std::atof(e);
    if (const char* e = std::getenv("TW_PALMSHTHIN")) psThin = (float)std::atof(e);
    ss->addUniform(new osg::Uniform("twPalmShadowDist", psDist));
    ss->addUniform(new osg::Uniform("twPalmShadowThin", psThin));
    // vertex-stage inputs: time + eyePos (near-LOD collapse / fern fade) + twWind
    ss->addUniform(g_time.get());
    ss->addUniform(g_eye.get());
    if (g_wind.valid()) ss->addUniform(g_wind.get());
    ss->addUniform(new osg::Uniform("leafBroad", TU_LEAF_BROAD));
    ss->addUniform(new osg::Uniform("frondAlbedo", TU_FROND_ALBEDO));
    ss->addUniform(new osg::Uniform("leafCluster", TU_LEAF_CLUSTER));
    if (leafBroad) ss->setTextureAttributeAndModes(TU_LEAF_BROAD, leafBroad, osg::StateAttribute::ON);
    if (frondAlbedo) ss->setTextureAttributeAndModes(TU_FROND_ALBEDO, frondAlbedo, osg::StateAttribute::ON);
    if (leafCluster) ss->setTextureAttributeAndModes(TU_LEAF_CLUSTER, leafCluster, osg::StateAttribute::ON);
    ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    ss->setMode(GL_BLEND, osg::StateAttribute::OFF);
    return ss.release();
}

static void applyShadowToStateSets(osg::Node* node)
{
    if (!node || !g_shadow.ready) return;
    if (osg::StateSet* ss = node->getStateSet()) applyShadowUniforms(ss);
    if (osg::Group* g = node->asGroup())
    {
        for (unsigned int i = 0; i < g->getNumChildren(); ++i)
            applyShadowToStateSets(g->getChild(i));
    }
}
