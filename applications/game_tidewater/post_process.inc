// ============================================================================ post processing
//
// The scene now renders into a half-float target and a full-screen pass applies auto exposure,
// a bloom ring, ACES tone mapping and a slight vignette. Keeping the tone mapping in one place
// (instead of at the end of every material shader) is what makes bloom possible at all: the
// bright pass has to see linear radiance, not already-clipped display values.

struct PostProcess
{
    osg::ref_ptr<osg::Camera> camera;
    osg::ref_ptr<osg::Texture2D> hdr;
    osg::ref_ptr<osg::Texture2D> depth;
    // M1: the composed beauty (AO + shafts + underwater) is the source of both the bloom chain and
    // the auto-exposure meter. The reference's pass chain is
    //   beauty -> (TAAU) -> 5-level 13-tap/tent bloom -> meter(D3) -> final.
    // The port's temporal resolve sits after the final pass instead (see the TAA block below):
    // TW_TAAU=1 is the true TAAU (render-res history + Lanczos-2 reconstruction), TW_TAAU=0 the
    // Wave 6 output-resolution TAA; beauty stays at the scene render size in both.
    osg::ref_ptr<osg::Texture2D> beauty;
    osg::ref_ptr<osg::Texture2D> bloomDown[5];   // D0..D4: 1/2 .. 1/32
    osg::ref_ptr<osg::Texture2D> bloomUp[4];     // U3..U0
    osg::ref_ptr<osg::Texture2D> bloomFinal;     // == bloomUp[0], 1/2 res
    osg::ref_ptr<osg::Camera> beautyCam;
    osg::ref_ptr<osg::Camera> bloomCam[9];
    // M2 post FX: AirHaze cloud-transmittance direction map + god rays, and the per-frame post
    // camera state (water height at the camera, lens droplets).
    osg::ref_ptr<osg::Texture2D> cloudT;     // 1/8 res: r = cloud transmittance toward the sun
    osg::ref_ptr<osg::Texture2D> haze;       // 1/4 res: screen-space god rays (additive HDR)
    osg::ref_ptr<osg::Camera> cloudTCam;
    osg::ref_ptr<osg::Camera> hazeCam;
    osg::ref_ptr<osg::Uniform> exposure;
    osg::ref_ptr<osg::Uniform> time;
    osg::ref_ptr<osg::Uniform> sunScreen;
    osg::ref_ptr<osg::Uniform> projParams;
    osg::ref_ptr<osg::Uniform> titleAmt;
    osg::ref_ptr<osg::Uniform> waterAtCam;   // water surface height at the camera (near-plane medium)
    osg::ref_ptr<osg::Uniform> droplets;     // vec4: x = wet, y = age, z = seed, w = strength
    // P11 underwater medium: camera->world for the per-pixel ray, and the shaft strength
    osg::ref_ptr<osg::Uniform> viewInv;
    osg::ref_ptr<osg::Uniform> uwShafts;
    osg::ref_ptr<osg::Uniform> prevViewProj;   // motion blur
    // M2 TAA (native resolution, display-referred): the final pass writes into ldr; the resolve
    // blends it with the reprojected history into the ping-pong pair taaHist[0/1]; the present
    // camera copies the resolved target to the back buffer. finalCam/taaCam[k] are the extra
    // passes; g_post.camera stays the camera that presents (snapshot + probes hang off it).
    osg::ref_ptr<osg::Texture2D> ldr;
    osg::ref_ptr<osg::Texture2D> taaHist[2];
    osg::ref_ptr<osg::Camera> finalCam;
    osg::ref_ptr<osg::Camera> taaCam[2];
    osg::ref_ptr<osg::Uniform> taaOn;          // 1 = TAA path is compiled into the chain
    osg::ref_ptr<osg::Uniform> taaReset;       // 1 on frame 0 (history invalid)
    osg::ref_ptr<osg::Uniform> taaWeight;      // history weight at rest
    osg::ref_ptr<osg::Uniform> taaSigma;       // variance-clip half width in sigmas
    osg::ref_ptr<osg::Uniform> taaWhich;       // display: 0 = taaHist[0], 1 = taaHist[1]
    bool taaOnNow;
    float lastJitter[2];
    bool ready;
};

static PostProcess g_post;
// TAA state (see twPostApplyJitter / twPostRestoreProjection): the unjittered projection matrix the
// jitter is applied to, and whether the TAA chain is active at all. The base is cached so the
// per-frame jitter is always applied to the camera's real projection, never to last frame's jitter.
static osg::Matrixd g_twBaseProj;
static bool g_twBaseProjValid = false;
static bool g_twTaaOn = false;
// True TAAU (Wave 7): the TAA resolve + history live at the render resolution and a Lanczos-2
// display pass reconstructs the output. Off: the Wave 6 chain (TAA at output resolution).
static bool g_twTaaU = false;
// Render scale: the scene FBOs are created at the scaled size, the final composite draws into the
// full window and lets the GPU's linear filter upscale. These two are the window size, so the post
// camera's viewport and the post shaders' pixel-size maths stay in output pixels.
static int g_outW = 0, g_outH = 0;
// Wave 14 (perf4): size of the client area the present pass blits into. In interactive mode the
// internal output is fixed at the desktop size (g_outW x g_outH) while the window can be a smaller
// 16:9 preset or the monitor rect; the present camera's viewport follows THIS, so the finished
// 2560x1440 image is simply scaled into the window by the GPU. 0 = fall back to g_outW x g_outH
// (the old behaviour, kept for --shot where the window IS the requested output size).
static int g_presentW = 0, g_presentH = 0;

#ifndef GL_DEPTH_COMPONENT24
#define GL_DEPTH_COMPONENT24 0x81A6
#endif

static osg::Texture2D* createDepthTarget(int width, int height)
{
    osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
    tex->setTextureSize(width, height);
    tex->setInternalFormat(GL_DEPTH_COMPONENT24);
    tex->setSourceFormat(GL_DEPTH_COMPONENT);
    tex->setSourceType(GL_UNSIGNED_INT);
    tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
    tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);
    tex->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
    tex->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
    tex->setResizeNonPowerOfTwoHint(false);   // see createHdrTarget: no NPOT downscale
    return tex.release();
}

static osg::Texture2D* createHdrTarget(int width, int height)
{
    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->allocateImage(width, height, 1, GL_RGBA, GL_FLOAT);
    img->setInternalTextureFormat(GL_RGBA16F_ARB);

    osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
    tex->setImage(img.get());
    tex->setTextureSize(width, height);
    tex->setInternalFormat(GL_RGBA16F_ARB);
    tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
    tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
    tex->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
    tex->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
    // CRITICAL: OSG's default resize hint rounds a non-power-of-two texture DOWN to the nearest
    // power of two (2400x1350 -> 2048x1024) and re-uploads the image at that size. The camera still
    // rasterises the full 2400x1350 viewport, so the target only keeps the lower-left 2048x1024 of
    // the frame and the composite pass then stretches that crop over the whole window. The visible
    // symptom was a horizon 20 % of the frame too high and a scene that looked half again too wide:
    // a crop-and-zoom, not a projection error. Nothing about the camera was ever wrong.
    tex->setResizeNonPowerOfTwoHint(false);
    tex->setDataVariance(osg::Object::DYNAMIC);
    return tex.release();
}

// 1x1 exposure meter; the temporal adaptation state itself lives on the CPU (g_adaptValue), fed
// back from this texture's target channel once per frame (see twUpdateExposure / twMeterLogTick).
struct ExposureMeter
{
    osg::ref_ptr<osg::Camera> camera;
    osg::ref_ptr<osg::Texture2D> texture;
    osg::ref_ptr<osg::Uniform> adapted;   // r of the 1x1 texel: the multiplier the final pass applies
};
static ExposureMeter g_meter;
static float g_adaptValue = 1.0f;   // current smoothed exposure (reference starts at 1, PostFX.js:96)
static float g_targetPrev = 1.0f;   // previous frame's instantaneous target, from the readback
static int g_adaptModeNow = 2;      // 0 instant, 1 smoothed, 2 bench-freeze (see twUpdateExposure)

static osg::Node* createFullscreenQuad(osg::Texture2D* hdr, int width, int height,
                                       float tanHalfFov, float aspect)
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

    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->addDrawable(geom.get());

    osg::Program* program = createProgram("post.vert", "post.frag");
    osg::StateSet* ss = geode->getOrCreateStateSet();
    if (program) ss->setAttributeAndModes(program, osg::StateAttribute::ON);
    ss->setMode(GL_DEPTH_TEST, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
    ss->setMode(GL_BLEND, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
    ss->setMode(GL_LIGHTING, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
    ss->setAttributeAndModes(new osg::Depth(osg::Depth::ALWAYS, 0.0, 1.0, false));

    ss->addUniform(new osg::Uniform("sceneHDR", 0));
    ss->addUniform(new osg::Uniform("sceneNormalDepth", 1));
    // M1: the final pass now reads the composed beauty and the accumulated bloom, not the raw HDR.
    ss->addUniform(new osg::Uniform("beautyTex", 3));
    ss->addUniform(new osg::Uniform("bloomTex", 4));
    ss->addUniform(new osg::Uniform("resolution", osg::Vec2((float)width, (float)height)));
    g_post.projParams = new osg::Uniform("projParams", osg::Vec2(tanHalfFov * aspect, tanHalfFov));
    g_post.projParams->setDataVariance(osg::Object::DYNAMIC);
    ss->addUniform(g_post.projParams.get());
    tw_tune::u_aoDebug = new osg::Uniform("twAoDebug", tw_tune::g_v.aoDebug);
    ss->addUniform(tw_tune::u_aoDebug.get());
    tw_tune::u_bloom = new osg::Uniform("bloomStrength", tw_tune::g_v.bloom);
    ss->addUniform(tw_tune::u_bloom.get());
    g_post.prevViewProj = new osg::Uniform(osg::Uniform::FLOAT_MAT4, "twPrevViewProj");
    g_post.prevViewProj->setDataVariance(osg::Object::DYNAMIC);
    ss->addUniform(g_post.prevViewProj.get());
    tw_tune::u_motionBlur = new osg::Uniform("twMotionBlur", tw_tune::g_v.motionBlur);
    ss->addUniform(tw_tune::u_motionBlur.get());
    tw_tune::u_ev = new osg::Uniform("evOffset", tw_tune::g_v.exposure);
    ss->addUniform(tw_tune::u_ev.get());
    tw_tune::u_grade = new osg::Uniform("twGrade",
        osg::Vec4(tw_tune::g_v.saturation, tw_tune::g_v.contrast, tw_tune::g_v.vignette,
                  tw_tune::g_v.grain));
    ss->addUniform(tw_tune::u_grade.get());
    // AO, shafts, sharpen and flare travel as one vec4: they are all read by the same fragment
    // shader and they all come from the same panel page, so four separate uniforms would only add
    // lookups. Defaults are the values the island was graded with.
    tw_tune::u_post = new osg::Uniform("twPost",
        osg::Vec4(tw_tune::g_v.ao, tw_tune::g_v.shafts, tw_tune::g_v.sharpen, tw_tune::g_v.flare));
    ss->addUniform(tw_tune::u_post.get());
    // App.js:79 app.settings.exposure = 0.55. The reference's ACES call multiplies by this and
    // divides by 0.6 inside the fit, so the value passed here is 0.55 (the old 0.55/0.6 was
    // pre-dividing and got divided a second time).
    g_post.exposure = new osg::Uniform("exposure", 0.55f);
    ss->addUniform(g_post.exposure.get());
    // 1x1 auto-exposure meter (meter.frag) -- r = adapted exposure, g = metered average luminance,
    // b = this frame's instantaneous target (P7). twUpdateExposure() re-binds the ping-pong target.
    if (g_meter.texture.valid())
    {
        ss->addUniform(new osg::Uniform("exposureMeter", 2));
        ss->setTextureAttributeAndModes(2, g_meter.texture.get(), osg::StateAttribute::ON);
    }
    // time comes from the shared dynamic uniform, so the AO dither and the caustic shimmer move.
    ss->addUniform(g_time.get());
    // ---- P11 underwater medium: the camera-to-world matrix and the water's optical constants ----
    // The medium needs the per-pixel world ray direction (twViewInv) and the same absorption /
    // scattering the ocean and the terrain use, so the panel's Clarity slider moves all three
    // together instead of only the surface. skyIrradiance and sunColor are the shared atmosphere
    // readbacks; causticGain is the panel's caustic strength.
    // P11: osg::Matrixf, not osg::Matrixd. This build's osg::Uniform pushes a double matrix with
    // glUniformMatrix4dv, which the context here rejects with GL_INVALID_OPERATION (the same
    // "invalid operation ... uniform name: twProj / twView" notices the water stateset prints): the
    // uniform then reads back as a zero matrix and every world ray is normalize(0). A float matrix
    // goes through glUniformMatrix4fv and actually arrives.
    g_post.viewInv = new osg::Uniform("twViewInv", osg::Matrixf());
    g_post.viewInv->setDataVariance(osg::Object::DYNAMIC);
    ss->addUniform(g_post.viewInv.get());
    if (tw_tune::u_waterAbs.valid()) ss->addUniform(tw_tune::u_waterAbs.get());
    else ss->addUniform(new osg::Uniform("waterAbsorption", osg::Vec3(0.42f, 0.075f, 0.035f)));
    if (tw_tune::u_waterScat.valid()) ss->addUniform(tw_tune::u_waterScat.get());
    else ss->addUniform(new osg::Uniform("waterScattering", osg::Vec3(0.012f, 0.018f, 0.024f)));
    if (tw_tune::u_causticGain.valid()) ss->addUniform(tw_tune::u_causticGain.get());
    else ss->addUniform(new osg::Uniform("causticGain", 0.75f));
    if (tw_tune::u_skyIrr.valid()) ss->addUniform(tw_tune::u_skyIrr.get());
    {
        // 1.8 = the reference's 1.0 plus the extra reach its half-resolution, temporally resolved
        // march has: the local march is full resolution and single-sample, so at the same strength
        // the shafts read weaker than the reference's. Measured in round22: the shafts carry 2-7 %
        // of the water column's radiance at 1.0, and the frame-mean dE against the reference moves
        // by +0.3 going to 2.5. TW_UW_SHAFTS / the panel's 光柱强度 writes g_v.uwShafts.
        tw_tune::u_uwShafts = new osg::Uniform("uwShafts", tw_tune::g_v.uwShafts);
        tw_tune::u_uwShafts->setDataVariance(osg::Object::DYNAMIC);
        g_post.uwShafts = tw_tune::u_uwShafts;
        ss->addUniform(tw_tune::u_uwShafts.get());
        tw_tune::u_uwDebug = new osg::Uniform("uwDebug", tw_tune::g_v.uwDebug);
        ss->addUniform(tw_tune::u_uwDebug.get());
        tw_tune::u_uwOn = new osg::Uniform("uwOn", tw_tune::g_v.underwater ? 1.0f : 0.0f);
        ss->addUniform(tw_tune::u_uwOn.get());
    }
    g_post.sunScreen = new osg::Uniform("sunScreen", osg::Vec3(0.5f, 0.5f, 0.0f));
    g_post.sunScreen->setDataVariance(osg::Object::DYNAMIC);
    ss->addUniform(g_post.sunScreen.get());
    // M2 post: the water surface height at the camera (near-plane medium / droplets / flare gate).
    // Written every frame by twPostUpdateCamera(); 0 until the first update.
    g_post.waterAtCam = new osg::Uniform("twWaterAtCam", 0.0f);
    g_post.waterAtCam->setDataVariance(osg::Object::DYNAMIC);
    ss->addUniform(g_post.waterAtCam.get());
    // M2 post: lens droplets (x = wet, y = age s, z = seed, w = strength), see twPostUpdateCamera().
    g_post.droplets = new osg::Uniform("twDroplets", osg::Vec4(0.0f, 0.0f, 0.0f, 1.0f));
    g_post.droplets->setDataVariance(osg::Object::DYNAMIC);
    ss->addUniform(g_post.droplets.get());
    tw_tune::u_fxaa = new osg::Uniform("twFxaa", tw_tune::g_v.fxaa);
    ss->addUniform(tw_tune::u_fxaa.get());
    // M2 TAA: when the temporal resolve is in the chain the final pass hands over an un-dithered,
    // un-FXAA'd display image to it (TAA is the anti-aliasing; the display pass adds the dither).
    // When it is off the final pass behaves exactly as before (FXAA + dither straight to the window).
    g_post.taaOn = new osg::Uniform("twTaaOn", (tw_tune::g_v.taa >= 0.5f) ? 1.0f : 0.0f);
    ss->addUniform(g_post.taaOn.get());
    ss->addUniform(new osg::Uniform("hazeCloudT", 5));
    if (g_post.cloudT.valid())
        ss->setTextureAttributeAndModes(5, g_post.cloudT.get(), osg::StateAttribute::ON);
    ss->setTextureAttributeAndModes(0, hdr, osg::StateAttribute::ON);
    if (g_gbuf.texture.valid())
        ss->setTextureAttributeAndModes(1, g_gbuf.texture.get(), osg::StateAttribute::ON);
    if (g_post.beauty.valid())
        ss->setTextureAttributeAndModes(3, g_post.beauty.get(), osg::StateAttribute::ON);
    if (g_post.bloomFinal.valid())
        ss->setTextureAttributeAndModes(4, g_post.bloomFinal.get(), osg::StateAttribute::ON);
    // 30 is clear of every other unit in this pass. 1.0 shows the title screen exactly as the
    // reference frames it; TW_TITLE=0 renders the bare scene.
    {
        const char* tt = std::getenv("TW_TITLE");
        // If the overlay image itself is absent (it is one of the out-of-band bakes), the amount
        // must default to 0: with amount 1 the final composite mixes the frame with an unbound
        // texture, which samples as black and turns the whole image black. That is exactly what
        // happened on a checkout without the asset drop.
        const float missing = g_tex.titleOverlay.valid() ? 0.0f : 1.0f;
        const float on = (tt && tt[0] == '0') ? 0.0f : (1.0f - missing);
        g_post.titleAmt = new osg::Uniform("titleAmount", on);
        g_post.titleAmt->setDataVariance(osg::Object::DYNAMIC);
        ss->addUniform(g_post.titleAmt.get());
        ss->addUniform(new osg::Uniform("titleOverlay", 30));
        if (g_tex.titleOverlay.valid())
            ss->setTextureAttributeAndModes(30, g_tex.titleOverlay.get(), osg::StateAttribute::ON);
    }
    return geode.release();
}

// ============================================================================ M1 beauty + bloom chain
//
// The reference renders: scene -> beauty (AO + shafts + underwater) -> [TAAU] -> five-level bloom
// (13-tap Karis down / 3x3 tent up) -> final (sharpen, blend bloom, exposure, grade, lens, ACES).
// The meter reads the 1/16 bloom level D3, so auto exposure measures the composed beauty rather
// than the raw scene. The previous port folded AO/shafts/underwater, the 16-tap single-pass bloom
// and the meter into the final pass; that both copied the sun disc into 16 ghosts and made the
// meter blind to AO/underwater. This block wires the same split on the GL path. Beauty is written
// at the scene render size; the final pass reads it at output size (TW_TAAU=0) or render size
// (TW_TAAU=1, the true-TAAU chain — see setupPostProcessing).

static osg::ref_ptr<osg::Geode> twPostQuad(const char* fragName)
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
    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->addDrawable(geom.get());
    geode->setCullingActive(false);
    osg::Program* program = createProgram("post.vert", fragName);
    osg::StateSet* ss = geode->getOrCreateStateSet();
    if (program) ss->setAttributeAndModes(program, osg::StateAttribute::ON);
    ss->setMode(GL_DEPTH_TEST, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
    ss->setMode(GL_BLEND, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
    ss->setMode(GL_LIGHTING, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
    ss->setAttributeAndModes(new osg::Depth(osg::Depth::ALWAYS, 0.0, 1.0, false));
    return geode;
}

static osg::Camera* twPostCamera(const char* name, int width, int height, int order,
                                 osg::Texture2D* color)
{
    osg::ref_ptr<osg::Camera> cam = new osg::Camera;
    cam->setName(name);
    cam->setReferenceFrame(osg::Camera::ABSOLUTE_RF);
    cam->setViewMatrix(osg::Matrix::identity());
    cam->setProjectionMatrix(osg::Matrix::identity());
    cam->setViewport(0, 0, width, height);
    cam->setRenderOrder(osg::Camera::POST_RENDER, order);
    cam->setRenderTargetImplementation(osg::Camera::FRAME_BUFFER_OBJECT);
    cam->attach(osg::Camera::COLOR_BUFFER, color);
    cam->setClearMask(GL_COLOR_BUFFER_BIT);
    cam->setClearColor(osg::Vec4(0.0f, 0.0f, 0.0f, 1.0f));
    cam->setAllowEventFocus(false);
    cam->setCullingActive(false);
    // FBO passes must not inherit the window's 4x MSAA: the colour targets are float textures.
    osg::ref_ptr<osg::DisplaySettings> ds =
        new osg::DisplaySettings(*osg::DisplaySettings::instance());
    ds->setNumMultiSamples(0);
    cam->setDisplaySettings(ds.get());
    return cam.release();
}

// The shared atmosphere uniforms (shaderlib's sunDir / skyIrradiance / time / eyePos / ...).
// The final pass already adds these on its camera StateSet; the beauty pass needs them on its quad.
static void twPostAtmosphereUniforms(osg::StateSet* ss)
{
    if (g_sunDir.valid()) ss->addUniform(g_sunDir.get());
    if (g_sunColor.valid()) ss->addUniform(g_sunColor.get());
    if (g_eye.valid()) ss->addUniform(g_eye.get());
    if (g_time.valid()) ss->addUniform(g_time.get());
    if (g_waterLevel.valid()) ss->addUniform(g_waterLevel.get());
    if (g_underwater.valid()) ss->addUniform(g_underwater.get());
    if (tw_tune::u_skyIrr.valid()) ss->addUniform(tw_tune::u_skyIrr.get());
    if (tw_tune::u_causticGain.valid()) ss->addUniform(tw_tune::u_causticGain.get());
    if (tw_tune::u_waterAbs.valid()) ss->addUniform(tw_tune::u_waterAbs.get());
    if (tw_tune::u_waterScat.valid()) ss->addUniform(tw_tune::u_waterScat.get());
}

// Bloom ring size (TW_BLOOMLEVELS): 9 = 5 down + 4 up (reference), 7 = 4 down + 3 up, 5 = 3 down +
// 2 up. The down ring keeps its target indices D0..D(levels/2), the up ring U0..U(upCount-1), so
// the meter (deepest down level) and the final pass (bloomUp[0]) are independent of the size.
static int twBloomLevels()
{
    const int l = tw_tune::g_v.bloomLevels;
    return (l >= 9) ? 9 : ((l >= 7) ? 7 : 5);
}

// Create the beauty target and the bloom targets up front, so the final quad can bind
// beauty/bloom before the passes themselves are created.
static void twCreateBeautyBloomTargets(int width, int height)
{
    const int levels = twBloomLevels();
    const int downCount = (levels + 1) / 2;   // 5, 4, 3
    const int upCount = levels - downCount;   // 4, 3, 2
    g_post.beauty = createHdrTarget(width, height);
    for (int i = 0; i < downCount; ++i)
    {
        const int w = std::max(1, width >> (i + 1));
        const int h = std::max(1, height >> (i + 1));
        g_post.bloomDown[i] = createHdrTarget(w, h);
    }
    for (int i = 0; i < upCount; ++i)
    {
        const int w = std::max(1, width >> (i + 1));
        const int h = std::max(1, height >> (i + 1));
        g_post.bloomUp[i] = createHdrTarget(w, h);
    }
    g_post.bloomFinal = g_post.bloomUp[0];
}

// M2 AirHaze targets: the cloud-transmittance direction map (1/8) and the screen-space god rays
// (1/4). Created before the final quad, which binds the cloud map for the flare gating.
static void twCreateHazeTargets(int width, int height)
{
    g_post.cloudT = createHdrTarget(std::max(1, width / 8), std::max(1, height / 8));
    g_post.haze = createHdrTarget(std::max(1, width / 4), std::max(1, height / 4));
}

static void createBeautyPass(osg::Group* sceneRoot, int width, int height)
{
    if (!g_post.beauty.valid() || !g_post.hdr.valid()) return;
    osg::ref_ptr<osg::Geode> geode = twPostQuad("beauty.frag");
    osg::StateSet* ss = geode->getOrCreateStateSet();
    ss->addUniform(new osg::Uniform("sceneHDR", 0));
    ss->addUniform(new osg::Uniform("sceneNormalDepth", 1));
    ss->addUniform(new osg::Uniform("resolution", osg::Vec2((float)width, (float)height)));
    ss->addUniform(tw_tune::u_post.get());
    ss->addUniform(tw_tune::u_aoDebug.get());
    ss->addUniform(g_post.sunScreen.get());
    ss->addUniform(g_post.projParams.get());
    ss->addUniform(g_post.viewInv.get());
    ss->addUniform(new osg::Uniform("lensDist", 0.15f));       // main camera near plane
    if (g_post.waterAtCam.valid()) ss->addUniform(g_post.waterAtCam.get());
    ss->addUniform(new osg::Uniform("hazeTex", 5));
    if (g_post.haze.valid()) ss->setTextureAttributeAndModes(5, g_post.haze.get(), osg::StateAttribute::ON);
    if (tw_tune::u_uwShafts.valid()) ss->addUniform(tw_tune::u_uwShafts.get());
    if (tw_tune::u_uwDebug.valid()) ss->addUniform(tw_tune::u_uwDebug.get());
    if (tw_tune::u_uwOn.valid()) ss->addUniform(tw_tune::u_uwOn.get());
    twPostAtmosphereUniforms(ss);
    ss->setTextureAttributeAndModes(0, g_post.hdr.get(), osg::StateAttribute::ON);
    if (g_gbuf.texture.valid())
        ss->setTextureAttributeAndModes(1, g_gbuf.texture.get(), osg::StateAttribute::ON);

    osg::Camera* cam = twPostCamera("Tidewater_Beauty", width, height, 0, g_post.beauty.get());
    cam->addChild(geode.get());
    if (sceneRoot) sceneRoot->addChild(cam);
    g_post.beautyCam = cam;
}

// M2 AirHaze passes, both POST_RENDER children before beauty:
//   Tidewater_CloudT (1/8 res, order -2): cloud transmittance toward the sun per view direction
//   Tidewater_Haze   (1/4 res, order -1): screen-space god rays, additive HDR (see haze.frag)
static void createHazePasses(osg::Group* sceneRoot, int width, int height)
{
    if (!g_post.cloudT.valid() || !g_post.haze.valid()) return;

    // ---- cloud transmittance map -----------------------------------------------------------
    {
        osg::ref_ptr<osg::Geode> geode = twPostQuad("cloudt.frag");
        osg::StateSet* ss = geode->getOrCreateStateSet();
        ss->addUniform(g_post.projParams.get());
        ss->addUniform(g_post.viewInv.get());
        ss->addUniform(g_sunDir.get());
        ss->addUniform(g_eye.get());
        ss->addUniform(g_time.get());
        if (tw_tune::u_cloudShell.valid()) ss->addUniform(tw_tune::u_cloudShell.get());
        if (tw_tune::u_cloudCover.valid()) ss->addUniform(tw_tune::u_cloudCover.get());
        if (tw_tune::u_cloudPhase.valid()) ss->addUniform(tw_tune::u_cloudPhase.get());
        // twCloudDensityProbe() reads the same weather and base-shape volumes the sky does.
        if (g_tex.cloudShape.valid())
        {
            ss->addUniform(new osg::Uniform("twCloudShape", TU_CLOUD_SHAPE));
            ss->setTextureAttributeAndModes(TU_CLOUD_SHAPE, g_tex.cloudShape.get(),
                                            osg::StateAttribute::ON);
        }
        if (g_tex.cloudWeather.valid())
        {
            ss->addUniform(new osg::Uniform("twCloudWeather", TU_CLOUD_WEATHER));
            ss->setTextureAttributeAndModes(TU_CLOUD_WEATHER, g_tex.cloudWeather.get(),
                                            osg::StateAttribute::ON);
        }
        osg::Camera* cam = twPostCamera("Tidewater_CloudT", std::max(1, width / 8),
                                        std::max(1, height / 8), -2, g_post.cloudT.get());
        cam->addChild(geode.get());
        if (sceneRoot) sceneRoot->addChild(cam);
        g_post.cloudTCam = cam;
    }

    // ---- screen-space god rays -------------------------------------------------------------
    {
        osg::ref_ptr<osg::Geode> geode = twPostQuad("haze.frag");
        osg::StateSet* ss = geode->getOrCreateStateSet();
        ss->addUniform(new osg::Uniform("hazeDepth", 0));
        ss->addUniform(new osg::Uniform("hazeCloudT", 1));
        if (g_gbuf.texture.valid())
            ss->setTextureAttributeAndModes(0, g_gbuf.texture.get(), osg::StateAttribute::ON);
        ss->setTextureAttributeAndModes(1, g_post.cloudT.get(), osg::StateAttribute::ON);
        ss->addUniform(g_post.sunScreen.get());
        ss->addUniform(g_post.projParams.get());
        ss->addUniform(g_post.viewInv.get());
        ss->addUniform(tw_tune::u_post.get());
        tw_tune::u_airhaze = new osg::Uniform("twAirHaze", tw_tune::g_v.airhaze);
        ss->addUniform(tw_tune::u_airhaze.get());
        if (tw_tune::u_fogDensity.valid()) ss->addUniform(tw_tune::u_fogDensity.get());
        if (g_post.waterAtCam.valid()) ss->addUniform(g_post.waterAtCam.get());
        ss->addUniform(g_sunDir.get());
        ss->addUniform(g_sunColor.get());
        ss->addUniform(g_eye.get());
        ss->addUniform(g_time.get());
        osg::Camera* cam = twPostCamera("Tidewater_Haze", std::max(1, width / 4),
                                        std::max(1, height / 4), -1, g_post.haze.get());
        cam->addChild(geode.get());
        if (sceneRoot) sceneRoot->addChild(cam);
        g_post.hazeCam = cam;
    }
}

// One bloom pass: op 0/1 downsample (bloomSrc -> target), op 2 upsample (bloomSrc = smaller up
// level, bloomBase = same-size down level, target = larger up level).
static void twBloomPass(osg::Group* sceneRoot, int index, int width, int height, int order,
                        const char* name, osg::Texture2D* src, osg::Texture2D* base,
                        osg::Texture2D* dst, int op)
{
    osg::ref_ptr<osg::Geode> geode = twPostQuad("bloom.frag");
    osg::StateSet* ss = geode->getOrCreateStateSet();
    ss->addUniform(new osg::Uniform("bloomSrc", 0));
    ss->addUniform(new osg::Uniform("bloomBase", 1));
    ss->addUniform(new osg::Uniform("bloomOp", op));
    if (src) ss->setTextureAttributeAndModes(0, src, osg::StateAttribute::ON);
    if (base) ss->setTextureAttributeAndModes(1, base, osg::StateAttribute::ON);
    osg::Camera* cam = twPostCamera(name, width, height, order, dst);
    cam->addChild(geode.get());
    if (sceneRoot) sceneRoot->addChild(cam);
    g_post.bloomCam[index] = cam;
}

static void createBloomPasses(osg::Group* sceneRoot, int width, int height)
{
    if (!g_post.bloomDown[0].valid()) return;
    const int levels = twBloomLevels();
    const int downCount = (levels + 1) / 2;
    const int upCount = levels - downCount;
    int w[5], h[5];
    for (int i = 0; i < 5; ++i)
    {
        w[i] = std::max(1, width >> (i + 1));
        h[i] = std::max(1, height >> (i + 1));
    }
    // D0: first downsample with Karis average, source = composed beauty.
    twBloomPass(sceneRoot, 0, w[0], h[0], 1, "Tidewater_BloomD0", g_post.beauty.get(),
                g_post.beauty.get(), g_post.bloomDown[0].get(), 0);
    for (int i = 1; i < downCount; ++i)
        twBloomPass(sceneRoot, i, w[i], h[i], 1 + i, (std::string("Tidewater_BloomD") + char('0' + i)).c_str(),
                    g_post.bloomDown[i - 1].get(), g_post.bloomDown[i - 1].get(),
                    g_post.bloomDown[i].get(), 1);
    // U(upCount-1)..U0: tent upsample of the smaller level plus the same-size down level.
    // src = D(upCount) for the first pass then the previous U; base = D(upCount-1)..D0; dst = U.
    for (int j = upCount - 1; j >= 0; --j)
    {
        osg::Texture2D* src = (j == upCount - 1) ? g_post.bloomDown[j + 1].get()
                                                 : g_post.bloomUp[j + 1].get();
        const int order = 1 + downCount + (upCount - 1 - j);
        twBloomPass(sceneRoot, 5 + j, w[j], h[j], order,
                    (std::string("Tidewater_BloomU") + char('0' + j)).c_str(),
                    src, g_post.bloomDown[j].get(), g_post.bloomUp[j].get(), 2);
    }
    g_post.bloomFinal = g_post.bloomUp[0];
}

// ------------------------------------------------------------------- auto-exposure meter pass
// One texel, rendered after the scene into the HDR target and before the final post pass. Keeping
// the meter out of the per-pixel final pass is not an optimisation detail: the previous version ran
// a 64-tap loop for every one of the 3.2 M output pixels, and sampled textureLod(..., 2.0) on an HDR
// target that has no mip chain, so it metered 64 single texels instead of a 1/16 average.
// The frame number the current frame is rendered as (set by the main loop just before frame()).
// Both the snapshot callback and the meter log read it.
static int g_snapFrameNow = -1;

// TW_METERLOG=path: one line per frame with the meter's r (adapted exposure this frame), g (metered
// average luminance), b (instantaneous target) and a (1). This is the objective record of the eye
// adaptation: r must follow exp2(mix(log2(prev), log2(target), 1-exp(-dt*rate))) with rate 1.6/s
// when target > prev and 1.1/s when target < prev (PostFX.js:446-450). The readback goes through a
// 1x1 image attachment (twMeterLogTick); a glReadPixels in a camera draw callback reads the default
// framebuffer instead of the nested camera's FBO, which is why the first attempt logged sand.
static FILE* g_meterLog = 0;

static osg::Texture2D* createMeterTarget()
{
    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->allocateImage(1, 1, 1, GL_RGBA, GL_FLOAT);
    img->setInternalTextureFormat(GL_RGBA16F_ARB);
    // Adapted = 1, average = 1, target = 1 until the first meter pass writes it (the reference's
    // eye adaptation starts from 1 as well, PostFX.js:96).
    {
        float* p = (float*)img->data();
        p[0] = p[1] = p[2] = p[3] = 1.0f;
    }
    osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
    tex->setImage(img.get());
    tex->setTextureSize(1, 1);
    tex->setInternalFormat(GL_RGBA16F_ARB);
    tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
    tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);
    tex->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
    tex->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
    tex->setResizeNonPowerOfTwoHint(false);
    tex->setDataVariance(osg::Object::DYNAMIC);
    return tex.release();
}

// One 1x1 meter. It only meters the scene: the temporal eye adaptation itself runs on the CPU
// (twUpdateExposure), using the previous frame's target read back from this texture. This is the
// reference's formula with the reference's rates (PostFX.js:446-450) and it removes the nested-FBO
// feedback loop that a GPU ping-pong needs.
static void createMeterPass(osg::Group* sceneRoot, int width, int height)
{
    // The final quad binds the meter texture, so setupPostProcessing creates it before the quad;
    // only create it here when this function is called on its own.
    if (!g_meter.texture.valid()) g_meter.texture = createMeterTarget();
    g_meter.adapted = new osg::Uniform("adaptedValue", 1.0f);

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
    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->addDrawable(geom.get());
    // 1x1 viewport + OSG's default small-feature culling (2 px) culls the quad, so the meter texture
    // keeps its clear value and auto exposure is inert. That was the P2-P6 state; the fix is here.
    geode->setCullingActive(false);
    twSetGeometryCullingActive(geom, false);
    osg::Program* program = createProgram("post.vert", "meter.frag");
    osg::StateSet* ss = geode->getOrCreateStateSet();
    if (program) ss->setAttributeAndModes(program, osg::StateAttribute::ON);
    ss->setMode(GL_DEPTH_TEST, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
    ss->setMode(GL_BLEND, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
    ss->setMode(GL_LIGHTING, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
    ss->addUniform(new osg::Uniform("sceneHDR", 0));
    ss->addUniform(g_meter.adapted.get());
    ss->addUniform(new osg::Uniform("resolution", osg::Vec2((float)width, (float)height)));
    ss->addUniform(g_underwater.get());
    // M1: meter the deepest bloom down level = the composed beauty (AO + shafts + underwater), like
    // PostFX.js:388/685. This is what lets the eye adaptation see the medium and contact shadows.
    // At 9 and 7 bloom levels that is D3 (1/16); the 5-level ring (TW_BLOOMLEVELS=5) has no D3, so
    // it meters D2 (1/8) — the same composed beauty at twice the texel size.
    {
        const int meterDown = g_post.bloomDown[3].valid() ? 3 : 2;
        if (g_post.bloomDown[meterDown].valid())
            ss->setTextureAttributeAndModes(0, g_post.bloomDown[meterDown].get(), osg::StateAttribute::ON);
    }
    // Night clamp: reference PostFX.js:445 mixes the max adaptation clamp from 6 down to 2 at night.
    if (g_night.valid()) ss->addUniform(g_night.get());

    osg::ref_ptr<osg::Camera> cam = new osg::Camera;
    cam->setName("Tidewater_ExposureMeter");
    cam->setReferenceFrame(osg::Camera::ABSOLUTE_RF);
    cam->setViewMatrix(osg::Matrix::identity());
    cam->setProjectionMatrix(osg::Matrix::identity());
    cam->setViewport(0, 0, 1, 1);
    // After the scene + beauty + bloom chain; before the final post pass (order 20).
    cam->setRenderOrder(osg::Camera::POST_RENDER, 10);
    cam->setRenderTargetImplementation(osg::Camera::FRAME_BUFFER_OBJECT);
    cam->attach(osg::Camera::COLOR_BUFFER, g_meter.texture.get());
    cam->setClearMask(GL_COLOR_BUFFER_BIT);
    cam->setClearColor(osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f));   // adapted = 1 until the first write
    // A 1x1 float target must not inherit the app's 4x MSAA display settings: a multisampled 1x1
    // FBO is resolved through a renderbuffer and the texture attachment keeps its clear value.
    {
        osg::ref_ptr<osg::DisplaySettings> ds =
            new osg::DisplaySettings(*osg::DisplaySettings::instance());
        ds->setNumMultiSamples(0);
        cam->setDisplaySettings(ds.get());
    }
    cam->setCullingActive(false);
    cam->setAllowEventFocus(false);
    cam->addChild(geode.get());
    if (sceneRoot) sceneRoot->addChild(cam.get());
    g_meter.camera = cam;

    OSG_NOTICE << "[Tidewater] auto-exposure meter: 1x1 RGBA16F, metering the composed beauty "
                  "(deepest bloom down level: D3 at 9/7, D2 at 5), CPU adaptation 1.6/s up / 1.1/s "
                  "down (PostFX.js:91/388/445)"
               << std::endl;
}

// CPU eye adaptation, the reference's own recurrence. mode: 0 = instantaneous target (P2 A/B),
// 1 = reference smoothed adaptation (default), 2 = freeze at 1.0 (the reference bench's dt=0 state,
// which is the exposure every P2-P6 still was calibrated against).
static void twUpdateExposure(float dt, int mode)
{
    if (!g_meter.texture.valid()) return;
    g_adaptModeNow = mode;
    // The bench-freeze mode needs neither the meter draw nor the readback: the 1x1 target's
    // initial content is 1.0, exactly the exposure the reference's dt=0 bench uses.
    if (g_meter.camera.valid()) g_meter.camera->setNodeMask(mode == 2 ? 0u : ~0u);
    if (mode == 2) g_adaptValue = 1.0f;
    else if (mode == 0) g_adaptValue = g_targetPrev;
    else
    {
        const float target = std::max(1e-3f, g_targetPrev);
        const float cur = std::max(1e-3f, g_adaptValue);
        const float rate = (target > cur) ? 1.6f : 1.1f;     // PostFX.js:91
        const float k = 1.0f - std::exp(-std::max(dt, 0.0f) * rate);
        g_adaptValue = std::exp2(std::log2(cur) * (1.0f - k) + std::log2(target) * k);
    }
    if (g_meter.adapted.valid()) g_meter.adapted->set(g_adaptValue);
}

// Readback of the meter's one texel: after the final post camera has drawn (default framebuffer
// bound, meter texture not attached to it), fetch the texel with glGetTexImage. A glReadPixels in
// the meter camera's own draw callback reads the default framebuffer instead of the nested FBO.
static float g_meterCpu[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
static bool g_meterCpuValid = false;

struct TwMeterReadbackCallback : public osg::Camera::DrawCallback
{
    void operator()(osg::RenderInfo& renderInfo) const override
    {
        if (!g_meter.texture.valid()) return;
        // The freeze mode never reads back, and the live mode fetches one texel every 8 frames:
        // glGetTexImage is a full pipeline sync and at every frame it cost ~40 % of the 720p rate.
        // The metered target changes slowly, so an 8-frame latency (~0.1 s) is invisible.
        if (g_adaptModeNow == 2) return;
        if (g_meterCpuValid && (g_snapFrameNow & 7) != 0) return;
        osg::State* state = renderInfo.getState();
        if (!state) return;
        osg::Texture::TextureObject* to =
            g_meter.texture->getTextureObject(state->getContextID());
        if (!to) return;
#if !defined(OSG_GLES1_AVAILABLE) && !defined(OSG_GLES2_AVAILABLE) && !defined(OSG_GLES3_AVAILABLE)
        GLint prevTex = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
        glBindTexture(GL_TEXTURE_2D, to->id());
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_FLOAT, g_meterCpu);
        glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex);
        g_meterCpuValid = true;
#else
        // glGetTexImage is desktop-GL only, and glReadPixels here would read the default
        // framebuffer instead of the meter's nested FBO. Without the readback the exposure
        // keeps its initial target (auto-exposure adaptation is disabled) on GLES.
        (void)to;
#endif
    }
};

static void twInstallMeterReadback(osg::Camera* post)
{
#if OSG_VERSION_GREATER_THAN(3, 5, 9)
    if (post) post->addFinalDrawCallback(new TwMeterReadbackCallback);
#else
    if (post) { post->setFinalDrawCallback(new TwMeterReadbackCallback);
        OSG_WARN << "[Tidewater] chaining final draw callbacks requires OSG 3.6.0+" << std::endl; }
#endif
}

// After viewer.frame(): the texel fetched during this frame's render gives the next adaptation step,
// and (with TW_METERLOG) one CSV line with the applied value, the metered average and the target.
static void twMeterLogTick(int frame)
{
    if (!g_meterCpuValid) return;
    g_targetPrev = (g_meterCpu[2] > 1e-3f) ? g_meterCpu[2] : 1.0f;
    if (!g_meterLog)
    {
        const char* p = std::getenv("TW_METERLOG");
        if (!p || !p[0]) return;
        g_meterLog = std::fopen(p, "w");
        if (!g_meterLog) return;
        std::fprintf(g_meterLog, "frame,adapted,avg,target,one\n");
        std::fflush(g_meterLog);
    }
    std::fprintf(g_meterLog, "%d,%.6f,%.6f,%.6f,%.6f\n", frame,
                 g_meterCpu[0], g_meterCpu[1], g_meterCpu[2], g_meterCpu[3]);
    std::fflush(g_meterLog);
}

// Every pass that has to line up with the main image texel for texel gets its matrices from here.
// Called once per frame, just before the render traversal.
static void twSyncPrepassCameras(const osg::Matrixd& view, const osg::Matrixd& proj)
{
    if (g_gbuf.camera.valid())
    {
        g_gbuf.camera->setViewMatrix(view);
        g_gbuf.camera->setProjectionMatrix(proj);
    }
    if (g_sceneCopy.camera.valid())
    {
        g_sceneCopy.camera->setViewMatrix(view);
        g_sceneCopy.camera->setProjectionMatrix(proj);
    }
}

// ============================================================================ M2 TAA (native res)
// The temporal resolve lives *after* the final pass: final -> RGBA16F display target -> TAA
// resolve (jittered current frame + reprojected history, variance-clipped) -> ping-pong history ->
// present blit -> back buffer. Why here: everything before (bloom, meter, exposure) stays exactly
// the chain the M1/M2 calibration was built on, TW_TAA=0 is the old FXAA path byte for byte, and
// the history is the fully composed display image (flare, droplets, grade, ACES, sRGB included),
// so exposure changes cannot make the history drift. This is TAA, not TAAU: see taa.frag.
//
// Sub-pixel jitter: Halton(2,3) in *render* pixels, applied to the main camera's projection right
// before the prepasses are synced, so the scene HDR, the normal-depth prepass (AO / TAA
// reconstruction), the scene copy, the sun position and the post passes all see the same jittered
// projection. twPrevViewProj stays the previous frame's *unjittered* view-projection (motion blur
// and TAA both use it; TAA's history lookup is in unjittered screen space, like the reference's
// STATIC_VELOCITY_WGSL / CameraVelocity.js). The base projection is restored after the render
// traversal, so every consumer outside the render (camera log, next frame's matrices) stays
// unjittered. 4 phases: the reference's TAAU default for native resolution (jitterPhaseOverride).
static void twPostInvalidateBaseProj() { g_twBaseProjValid = false; }

static float twTaaHalton(int index, int base)
{
    float f = 1.0f, r = 0.0f;
    while (index > 0)
    {
        f /= (float)base;
        r += f * (float)(index % base);
        index /= base;
    }
    return r;
}

// Apply this frame's projection jitter and select the history target (even frame -> hist[0]
// reading hist[1], odd frame -> hist[1] reading hist[0]). Called once per frame after the shadow
// cascades and before updatePostSun()/twSyncPrepassCameras(), so every camera that has to line up
// with the main image gets the jittered projection.
static void twPostApplyJitter(osg::Camera* cam, int frame)
{
    if (!g_twTaaOn || !cam) return;
    if (!g_twBaseProjValid)
    {
        g_twBaseProj = cam->getProjectionMatrix();
        g_twBaseProjValid = true;
    }
    const int rw = (g_renderW > 0) ? g_renderW : 1;
    const int rh = (g_renderH > 0) ? g_renderH : 1;
    // TW_TAAJITTER = jitter amplitude in render pixels (1 = +-0.5 px, the full pixel; the reference
    // uses 0.5 = +-0.25 px at native for steadier sub-pixel detail; 0 disables the jitter only).
    const float amp = tw_tune::g_v.taaJitter;
    const float jx = (twTaaHalton(frame + 1, 2) - 0.5f) * amp;
    const float jy = (twTaaHalton(frame + 1, 3) - 0.5f) * amp;
    // clip' = clip + jitter_ndc * clip.w  =>  P' = P * translate(2*jx/w, 2*jy/h, 0).
    osg::Matrixd jit = g_twBaseProj * osg::Matrixd::translate(2.0 * (double)jx / (double)rw,
                                                              2.0 * (double)jy / (double)rh, 0.0);
    cam->setProjectionMatrix(jit);
    g_post.lastJitter[0] = jx;
    g_post.lastJitter[1] = jy;

    const int cur = frame & 1;
    // TW_SKIPCAMS=1 masks every aux camera for the timing diagnostic; do not re-enable ours.
    const char* sc = std::getenv("TW_SKIPCAMS");
    const bool skipCams = (sc && sc[0] == '1');
    if (g_post.taaCam[0].valid())
        g_post.taaCam[0]->setNodeMask((skipCams || cur != 0) ? 0u : ~0u);
    if (g_post.taaCam[1].valid())
        g_post.taaCam[1]->setNodeMask((skipCams || cur != 1) ? 0u : ~0u);
    if (g_post.taaReset.valid()) g_post.taaReset->set(frame == 0 ? 1.0f : 0.0f);
    if (g_post.taaWhich.valid()) g_post.taaWhich->set((float)cur);
}

// Put the unjittered projection back once the frame has been rendered.
static void twPostRestoreProjection(osg::Camera* cam)
{
    if (!g_twTaaOn || !cam || !g_twBaseProjValid) return;
    cam->setProjectionMatrix(g_twBaseProj);
}

// Two resolve cameras, one per history target: camera k writes taaHist[k] and reads taaHist[1-k]
// as its history. Only the one for the current frame is enabled (twPostApplyJitter toggles the
// node masks), so no attachment or texture re-binding is needed per frame. resW/resH is the output
// size for the Wave 6 chain and the render size (g_renderW x g_renderH) for true TAAU.
static void twCreateTaaPasses(osg::Group* sceneRoot, int resW, int resH)
{
    for (int k = 0; k < 2; ++k)
    {
        osg::ref_ptr<osg::Geode> geode = twPostQuad("taa.frag");
        osg::StateSet* ss = geode->getOrCreateStateSet();
        ss->addUniform(new osg::Uniform("curTex", 0));
        ss->addUniform(new osg::Uniform("histTex", 1));
        ss->addUniform(new osg::Uniform("sceneNormalDepth", 2));
        ss->addUniform(new osg::Uniform("resolution", osg::Vec2((float)resW, (float)resH)));
        ss->addUniform(g_post.projParams.get());
        ss->addUniform(g_post.prevViewProj.get());
        ss->addUniform(g_post.viewInv.get());
        ss->addUniform(g_post.taaReset.get());
        ss->addUniform(g_post.taaWeight.get());
        ss->addUniform(g_post.taaSigma.get());
        ss->setTextureAttributeAndModes(0, g_post.ldr.get(), osg::StateAttribute::ON);
        ss->setTextureAttributeAndModes(1, g_post.taaHist[1 - k].get(), osg::StateAttribute::ON);
        if (g_gbuf.texture.valid())
            ss->setTextureAttributeAndModes(2, g_gbuf.texture.get(), osg::StateAttribute::ON);
        osg::Camera* cam = twPostCamera(k == 0 ? "Tidewater_TAA0" : "Tidewater_TAA1",
                                        resW, resH, 16, g_post.taaHist[k].get());
        cam->addChild(geode.get());
        cam->setNodeMask(0u);      // twPostApplyJitter() enables the current frame's target
        if (sceneRoot) sceneRoot->addChild(cam);
        g_post.taaCam[k] = cam;
    }
}

// The camera that puts the finished image on the window's back buffer. The snapshot callback and
// all readback probes are attached to it (g_post.camera), so the capture is exactly what is shown.
static osg::Camera* twPostPresentCamera(int outW, int outH, osg::Node* quad)
{
    osg::ref_ptr<osg::Camera> post = new osg::Camera;
    post->setName("Tidewater_Post");
    post->setReferenceFrame(osg::Camera::ABSOLUTE_RF);
    post->setViewMatrix(osg::Matrix::identity());
    post->setProjectionMatrix(osg::Matrix::identity());
    // The composite camera clears to black and then draws one NDC quad. If its viewport is
    // inherited rather than stated, and it ends up smaller than the window, the untouched strip
    // keeps the clear colour -- a black band with no shader involved at all.
    post->setViewport(0, 0, outW, outH);
    post->setRenderOrder(osg::Camera::POST_RENDER, 20);
    post->setClearMask(GL_COLOR_BUFFER_BIT);
    post->setClearColor(osg::Vec4(0.0f, 0.0f, 0.0f, 1.0f));
    post->setAllowEventFocus(false);
    post->setRenderTargetImplementation(osg::Camera::FRAME_BUFFER);
    post->setCullingActive(false);
    if (quad) post->addChild(quad);
    return post.release();
}

// Attach an HDR target to the main camera and register the resolve pass as a slave.
static void setupPostProcessing(osgViewer::Viewer& viewer, osg::Group* sceneRoot,
                                osg::Camera* mainCamera, int width, int height,
                                const osg::Vec3& sunDir, osg::Group* casters, osg::Group* opaque)
{
    (void)sunDir;      // the post pass reads the live g_sunDir uniform; see the StateSet below
    g_post.hdr = createHdrTarget(width, height);
    g_post.hdr->setSourceFormat(GL_RGBA);
    g_post.hdr->setSourceType(GL_FLOAT);

    mainCamera->setViewport(0, 0, width, height);
    mainCamera->setRenderTargetImplementation(osg::Camera::FRAME_BUFFER_OBJECT);
    mainCamera->attach(osg::Camera::COLOR_BUFFER, g_post.hdr.get());
    // An FBO with only a colour attachment has no depth buffer, so nothing in the main pass was
    // depth tested: the sea (last in the bin order) painted straight over the island's hills, the
    // pier and anything else standing in front of it. Give the target a real depth attachment.
    g_post.depth = createDepthTarget(width, height);
    mainCamera->attach(osg::Camera::DEPTH_BUFFER, g_post.depth.get());
    // The shadow pass is a child of the scene and renders into its own FBO; nesting it inside
    // this one is fine, but the scene camera itself must NOT multisample a float target. A 4x
    // RGBA16F buffer has to be resolved by blitting, and drivers that only resolve part of the
    // rectangle leave the rest of the frame at zero -- which showed up as a black band across the
    // top of every image. Aliasing is handled downstream instead.
    {
        osg::ref_ptr<osg::DisplaySettings> ds =
            new osg::DisplaySettings(*osg::DisplaySettings::instance());
        ds->setNumMultiSamples(0);
        mainCamera->setDisplaySettings(ds.get());
    }

    // The AO pass needs normals and distances, which come from their own prepass. Its camera has
    // to be part of the graph or it never renders, and every consumer reads an empty texture.
    if (!tw_tune::g_v.noGbuf) createNormalDepthPass(casters, width, height);
    if (g_gbuf.camera.valid()) sceneRoot->addChild(g_gbuf.camera.get());

    // The water needs the opaque scene as an image: the sea floor through a real refraction, and
    // screen-space reflections of the pier, boats and hills.
    if (!tw_tune::g_v.noSceneCopy) createSceneCopyPass(opaque, width, height);
    if (g_sceneCopy.camera.valid()) sceneRoot->addChild(g_sceneCopy.camera.get());
    if (g_oceanSS.valid() && g_sceneCopy.color.valid())
    {
        // B7: 27/28, not 21/22. The ocean's cloud reflection samples twCloudWeather on unit 22
        // (bound by applyCommonUniforms); binding the scene copy there made twCloudReflection()
        // march the opaque depth buffer as if it were the weather field. The ocean's
        // sceneCopyColor / sceneCopyDepth uniforms point at these units (tidewater_main.cpp).
        g_oceanSS->setTextureAttributeAndModes(27, g_sceneCopy.color.get(), osg::StateAttribute::ON);
        g_oceanSS->setTextureAttributeAndModes(28, g_sceneCopy.depth.get(), osg::StateAttribute::ON);
    }

    // P8: the shore simulation. It has to exist before the ocean and the terrain are drawn (both
    // read its foam / wetness field) and after the height map and the shore field exist. Its own
    // two cameras are PRE_RENDER children of the scene, so the ocean of this frame reads a field
    // that was updated at the start of this frame.
    if (!tw_tune::g_v.noShoreSim)
    {
        twCreateShoreSimPass(sceneRoot);
        if (g_shoreSim.ready)
        {
            twShoreSimAttach(g_oceanSS.get());
            twShoreSimAttach(g_terrainSS.get());
        }
    }

    const float tanHalfFov = std::tan(osg::DegreesToRadians(46.0) * 0.5);
    const float aspect = (float)width / (float)height;

    // M1 pass chain, all POST_RENDER children of the scene: beauty (0) -> bloom D0..D4/U3..U0
    // (1..9; TW_BLOOMLEVELS=7/5 trims the ring) -> meter on the deepest down level (10) -> final (20).
    // The targets and the meter texture must exist before the final quad is built, because the quad
    // binds them.
    // M2 TAA option: the same chain with final at 15 into an RGBA16F display target, the TAA
    // resolve at 16 into the ping-pong history, and the present blit at 20 on the back buffer.
    // Wave 7 true TAAU: final/TAA/history at the *render* size (2048x1014), and the display pass
    // reconstructs the output (2560x1267) from the render-res history with Lanczos-2 (4x4 + dering).
    twCreateBeautyBloomTargets(width, height);
    twCreateHazeTargets(width, height);
    if (!g_meter.texture.valid()) g_meter.texture = createMeterTarget();
    const int outW = g_outW > 0 ? g_outW : width;
    const int outH = g_outH > 0 ? g_outH : height;
    const bool taaOn = tw_tune::g_v.taa >= 0.5f;
    const bool taaUOn = taaOn && (tw_tune::g_v.taaU >= 0.5f);
    g_twTaaOn = taaOn;
    g_twTaaU = taaUOn;
    g_post.taaOnNow = taaOn;
    g_twBaseProjValid = false;
    // The final pass renders into its own target: output resolution for the Wave 6 chain, render
    // resolution for true TAAU. finalW/finalH are therefore also the TAA resolve/history size.
    const int finalW = taaUOn ? width : outW;
    const int finalH = taaUOn ? height : outH;
    osg::ref_ptr<osg::Node> finalQuad = createFullscreenQuad(g_post.hdr.get(), finalW, finalH,
                                                             tanHalfFov, aspect);
    createBeautyPass(sceneRoot, width, height);
    createHazePasses(sceneRoot, width, height);
    createBloomPasses(sceneRoot, width, height);
    createMeterPass(sceneRoot, width, height);

    osg::ref_ptr<osg::Camera> post;      // camera that presents the finished image (order 20)
    if (taaOn)
    {
        // Display-referred final target + the two ping-pong history targets. Wave 6 chain: output
        // resolution (the final pass bilinearly upscales beauty). True TAAU: render resolution, so
        // the resolve and the history are low-res and the display pass reconstructs the output.
        g_post.ldr = createHdrTarget(finalW, finalH);
        g_post.taaHist[0] = createHdrTarget(finalW, finalH);
        g_post.taaHist[1] = createHdrTarget(finalW, finalH);
        g_post.taaReset = new osg::Uniform("twTaaReset", 1.0f);
        g_post.taaReset->setDataVariance(osg::Object::DYNAMIC);
        g_post.taaWhich = new osg::Uniform("twTaaWhich", 0.0f);
        g_post.taaWhich->setDataVariance(osg::Object::DYNAMIC);
        g_post.taaWeight = new osg::Uniform("twTaaWeight", tw_tune::g_v.taaWeight);
        g_post.taaSigma = new osg::Uniform("twTaaSigma", tw_tune::g_v.taaSigma);

        // final pass -> ldr (order 15). It carries the live atmosphere uniforms the old post
        // camera had, because post.frag reads the live sun / eye / underwater state.
        osg::ref_ptr<osg::Camera> fcam = twPostCamera("Tidewater_Final", finalW, finalH, 15,
                                                      g_post.ldr.get());
        fcam->addChild(finalQuad.get());
        twPostAtmosphereUniforms(fcam->getOrCreateStateSet());
        if (sceneRoot) sceneRoot->addChild(fcam.get());
        g_post.finalCam = fcam;

        // TAA resolve (order 16): the active camera reads ldr + the other history target.
        twCreateTaaPasses(sceneRoot, finalW, finalH);

        // present (order 20): blit the resolved history to the back buffer, re-apply output dither.
        // True TAAU: taau_display.frag reconstructs the output from the render-res history with
        // Lanczos-2 (4x4 + dering); the Wave 6 chain keeps the 1:1 taa_display.frag.
        osg::ref_ptr<osg::Geode> dquad = twPostQuad(taaUOn ? "taau_display.frag" : "taa_display.frag");
        osg::StateSet* dss = dquad->getOrCreateStateSet();
        dss->addUniform(new osg::Uniform("taaA", 0));
        dss->addUniform(new osg::Uniform("taaB", 1));
        dss->addUniform(new osg::Uniform("resolution", osg::Vec2((float)outW, (float)outH)));
        if (taaUOn)
            dss->addUniform(new osg::Uniform("srcSize", osg::Vec2((float)finalW, (float)finalH)));
        dss->addUniform(g_post.taaWhich.get());
        dss->setTextureAttributeAndModes(0, g_post.taaHist[0].get(), osg::StateAttribute::ON);
        dss->setTextureAttributeAndModes(1, g_post.taaHist[1].get(), osg::StateAttribute::ON);
        post = twPostPresentCamera(outW, outH, dquad.get());
    }
    else
    {
        post = twPostPresentCamera(outW, outH, finalQuad.get());
        // B7/TW_DBGVIEW: the post pass must read the LIVE sun direction, not the start-up constant.
        // The old local uniform was snapshotted from sunDirection (16.2 h) once, so the underwater
        // medium's Snell window and shafts refracted the wrong sun for every TW_TOD / TW_DBGVIEW view
        // (e.g. underwater at 13.0 h, sunset at 18.35 h). g_sunDir is the shared uniform that
        // tw_tune::applySunPath() updates every frame.
        osg::StateSet* ss = post->getOrCreateStateSet();
        ss->addUniform(g_sunDir.get());
        ss->addUniform(g_eye.get());
        ss->addUniform(g_time.get());
        ss->addUniform(g_sunColor.get());
        ss->addUniform(g_waterLevel.get());
        ss->addUniform(g_underwater.get());
    }

    {
        int tw = 0, th = 0;
        if (g_post.hdr.valid())
            if (const osg::Image* im = g_post.hdr->getImage()) { tw = im->s(); th = im->t(); }
        const osg::Viewport* mvp = mainCamera->getViewport();
        g_renderW = tw;
        g_renderH = th;
        OSG_NOTICE << "[Tidewater] hdr = " << tw << "x" << th
                   << "  mainVp = " << (mvp ? (int)mvp->width() : -1) << "x"
                   << (mvp ? (int)mvp->height() : -1)
                   << "  postVp = " << (int)post->getViewport()->width() << "x"
                   << (int)post->getViewport()->height() << std::endl;
    }
    if (sceneRoot) sceneRoot->addChild(post.get());
    g_post.camera = post;
    twInstallMeterReadback(post.get());
    twShoreSimInstallProbe(post.get());
    g_post.ready = true;
    OSG_NOTICE << "[Tidewater] Post chain: scene " << width << "x" << height
               << " RGBA16F -> beauty (AO + shafts + underwater) -> bloom " << twBloomLevels()
               << " levels (Karis/tent) -> meter (deepest down) -> final ACES/grade/flare";
    if (taaOn)
        OSG_NOTICE << " -> TAA " << finalW << "x" << finalH
                   << (taaUOn ? " [true TAAU: render-res history + Lanczos-2 -> "
                              : " [output-res history + bilinear final -> ")
                   << outW << "x" << outH << "] (history weight "
                   << tw_tune::g_v.taaWeight << ", jitter " << tw_tune::g_v.taaJitter
                   << " px, sigma " << tw_tune::g_v.taaSigma << ", Halton 2/3 x4 phases, "
                   << "reproject prevVP, FXAA bypassed) -> present blit";
    OSG_NOTICE << std::endl;
}

// Where the sun sits on screen, for the shaft pass. Projected from the live matrices so it stays
// correct while the camera is being orbited.
static void updatePostSun(osg::Camera* mainCamera, const osg::Vec3& sunDir)
{
    if (!g_post.ready || !mainCamera) return;
    osg::Vec3d eye = mainCamera->getInverseViewMatrix().getTrans();
    osg::Vec4d world(eye + osg::Vec3d(sunDir) * 6000.0, 1.0);
    osg::Matrixd vp = mainCamera->getViewMatrix() * mainCamera->getProjectionMatrix();
    osg::Vec4d clip = world * vp;
    if (clip.w() <= 1e-4)
    {
        g_post.sunScreen->set(osg::Vec3(0.5f, 0.5f, 0.0f));
        return;
    }
    float x = (float)(clip.x() / clip.w()) * 0.5f + 0.5f;
    float y = (float)(clip.y() / clip.w()) * 0.5f + 0.5f;
    float z = (float)(clip.z() / clip.w());
    bool visible = (z > 0.0f && x > -0.25f && x < 1.25f && y > -0.25f && y < 1.25f);
    g_post.sunScreen->set(osg::Vec3(x, y, visible ? 1.0f : 0.0f));
}

// ------------------------------------------------------------------- P7 snapshot capture
// The reference renders its motion evidence as a deterministic sequence (Bench.shots: warm frames,
// then one image every `every` frames on a fixed dt). The stock ScreenCaptureHandler cannot do that
// here: it either overwrites one file or captures every frame under SEQUENTIAL_NUMBER. This
// callback runs as the final post camera's FINAL_DRAW, while the window's back buffer holds exactly
// the image that was just composited, and writes only the frames the schedule asks for. The BMP
// naming is the old `--shot` convention: <prefix>_<index>.bmp.
static std::vector<int> g_snapFrames;
static std::string g_snapPrefix;
static int g_snapIndex = 0;

struct TwSnapshotCallback : public osg::Camera::DrawCallback
{
    void operator()(osg::RenderInfo& renderInfo) const override
    {
        if (g_snapFrameNow < 0 || g_snapPrefix.empty()) return;
        std::vector<int>::iterator it =
            std::find(g_snapFrames.begin(), g_snapFrames.end(), g_snapFrameNow);
        if (it == g_snapFrames.end()) return;
        g_snapFrames.erase(it);

        osg::Camera* cam = renderInfo.getCurrentCamera();
        const osg::Viewport* vp = cam ? cam->getViewport() : 0;
        const int w = vp ? (int)vp->width() : 0;
        const int h = vp ? (int)vp->height() : 0;
        if (w <= 0 || h <= 0) return;
        osg::ref_ptr<osg::Image> img = new osg::Image;
        img->readPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE);
        char path[1024];
        std::snprintf(path, sizeof(path), "%s_%d.bmp", g_snapPrefix.c_str(), g_snapIndex++);
        if (!osgDB::writeImageFile(*img, path))
            OSG_WARN << "[Tidewater] failed to write " << path << std::endl;
        else
            OSG_NOTICE << "[Tidewater] snapshot " << path << " frame " << g_snapFrameNow
                       << " (" << w << "x" << h << ")" << std::endl;
    }
};

static void twInstallSnapshot(osg::Camera* post, const std::string& prefix,
                              const std::vector<int>& frames)
{
    g_snapPrefix = prefix;
    g_snapFrames = frames;
    g_snapFrameNow = -1;
    g_snapIndex = 0;
#if OSG_VERSION_GREATER_THAN(3, 5, 9)
    if (post) post->addFinalDrawCallback(new TwSnapshotCallback);
#else
    if (post) { post->setFinalDrawCallback(new TwSnapshotCallback);
        OSG_WARN << "[Tidewater] chaining final draw callbacks requires OSG 3.6.0+" << std::endl; }
#endif
    OSG_NOTICE << "[Tidewater] snapshot schedule: " << frames.size() << " frames -> "
               << prefix << "_<i>.bmp" << std::endl;
}
static void twSnapSetFrame(int frame) { g_snapFrameNow = frame; }

// Motion blur needs the previous frame's view-projection. The uniform is set to the matrix stored at
// the end of the previous frame, so a still camera produces exactly zero velocity and the pass is a
// no-op (no shimmer when nothing moves).
static osg::Matrixd twPrevVP;
static bool twHavePrevVP = false;
static void twPostSetMotion(osg::Camera* cam)
{
    if (!g_post.ready || !g_post.prevViewProj.valid() || !cam) return;
    const osg::Matrixd vp = cam->getViewMatrix() * cam->getProjectionMatrix();
    // set(Matrixd) directly: passing .ptr() (const double*) picks OSG's scalar/bool overload and the
    // uniform rejects it with "Cannot assign between Uniform types bool and mat4" every frame.
    g_post.prevViewProj->set(twHavePrevVP ? twPrevVP : vp);
    twPrevVP = vp;
    twHavePrevVP = true;
}

static void twUpdatePostProjParams()
{
    if (!g_post.projParams.valid()) return;
    float aspect = 16.0f / 9.0f;
    if (g_mainCamera && g_mainCamera->getViewport() && g_mainCamera->getViewport()->height() > 0.0)
        aspect = (float)(g_mainCamera->getViewport()->width()
                         / g_mainCamera->getViewport()->height());
    const float t = std::tan((float)osg::DegreesToRadians(tw_tune::g_v.fov) * 0.5f);
    g_post.projParams->set(osg::Vec2(t * aspect, t));
}

// The window's client area is not necessarily the size requested in setUpViewInWindow, so the
// resolve viewport is synced from the main camera every frame.
static void syncPostViewport(osg::Camera* mainCamera)
{
    if (!g_post.ready) return;
    // The composite pass covers the WINDOW, not the scene FBO: with render scale < 1 the main
    // camera's viewport is the smaller render size and copying it here shrank the presented image
    // (and every screenshot) to the render resolution instead of upscaling it.
    int w = g_outW, h = g_outH;
    // Wave 14 (perf4): interactive mode presents the fixed-size output into the current window
    // client area (16:9 presets / monitor rect), so the present viewport follows the window.
    if (g_presentW > 0 && g_presentH > 0) { w = g_presentW; h = g_presentH; }
    if (w <= 0 || h <= 0)
    {
        const osg::Viewport* vp = mainCamera ? mainCamera->getViewport() : 0;
        if (!vp) return;
        w = (int)vp->width();
        h = (int)vp->height();
    }
    osg::Viewport* cur = g_post.camera->getViewport();
    if (!cur || (int)cur->width() != w || (int)cur->height() != h)
        g_post.camera->setViewport(new osg::Viewport(0, 0, w, h));
}

// ============================================================================ M2 post camera state
// Called once per frame after the eye / water level are final, before the render traversal:
//   - twWaterAtCam: the water surface height at the camera. The near-plane medium in beauty.frag
//     compares the view ray's near-plane world point against this height (Underwater.js's
//     waterQueryCameraState().x), NOT against the beach swash level: the waterline camera hovers
//     2 cm above the *local* sea surface and the split has to fall where the rendered surface
//     crosses the near plane.
//   - twDroplets: the reference's wet-lens state (LensDroplets.js update()). While the camera is
//     under water the lens is dry (wet = 0); surfacing wets it (wet = 1, age = 0) and it dries over
//     the reference's 9 s. A single --shot still has no history, so the reference review sequence
//     is reproduced: the stills captured after the underwater camera in the bench list are wet, the
//     ones before it (beach / pier / sunGlitter / village) are dry. TW_DROPLETS selects the mode:
//     unset = auto, 0 = off, > 0 = force wet (0..1).
static bool  g_dropletInit = false;
static bool  g_dropletStill = false;
static bool  g_dropletWasUnder = false;
static float g_dropletWet = 0.0f;
static float g_dropletAge = 0.0f;
static float g_dropletSeed = 0.0f;

static float twPostUpdateCamera(float eyeX, float eyeY, float eyeZ, float swashLevelNow, float dt)
{
    if (!g_post.ready) return 0.0f;
    // The CPU water query is the same height field the FFT / shore run on (water_query.inc).
    float waterAtCam = twWaterQuery::heightAt(eyeX, eyeY);
    if (g_post.waterAtCam.valid()) g_post.waterAtCam->set(waterAtCam);
    {
        // TW_POSTLOG=1: near-plane split / lens state evidence (one line every 30 frames).
        static int dbgTick = 0;
        if (std::getenv("TW_POSTLOG") && (dbgTick++ % 30) == 0)
            OSG_NOTICE << "[Tidewater] post: eyeZ=" << eyeZ << " waterAtCam=" << waterAtCam
                       << " under=" << (eyeZ < waterAtCam ? 1 : 0) << " swash=" << swashLevelNow
                       << " droplets=" << tw_tune::g_v.droplets << std::endl;
    }

    const bool under = eyeZ < waterAtCam;
    const float dropletsMode = tw_tune::g_v.droplets;
    if (!g_dropletInit)
    {
        g_dropletInit = true;
        // A still (--shot without TW_SEQ) is the reference's dt = 0 bench: no evaporation, so the
        // drops keep the full wet look of the reference stills.
        g_dropletStill = (std::getenv("TW_SHOT") != 0) && (std::getenv("TW_SEQ") == 0);
        const char* viewEnv = std::getenv("TW_DBGVIEW");
        const char* shotEnv = std::getenv("TW_SHOT");
        const char* name = (viewEnv && viewEnv[0]) ? viewEnv
                         : ((shotEnv && shotEnv[0]) ? shotEnv : 0);
        g_dropletWet = 0.0f;
        g_dropletAge = 0.0f;
        if (name)
        {
            unsigned h = 2166136261u;
            for (const char* c = name; *c; ++c) { h ^= (unsigned char)*c; h *= 16777619u; }
            g_dropletSeed = (float)(h % 97u);
        }
        if (dropletsMode > 0.0f)
            g_dropletWet = under ? 0.0f : std::min(1.0f, dropletsMode);
        else if (dropletsMode > -0.5f)
            g_dropletWet = 0.0f;                      // explicit TW_DROPLETS=0
        else if (name && !under)
        {
            // Reference bench order: beach, pier, sunGlitter, village, underwater are rendered
            // before the camera ever goes under; everything after the underwater view keeps the
            // wet lens. (ref-beach / ref-pier / ref-village have no drops, ref-aerial / ref-waterline
            // / ref-sunFlare / ref-tLowSun do.)
            static const char* const kDry[] = { "beach", "pier", "sunGlitter", "village",
                                                "underwater", "under" };
            bool dry = false;
            for (size_t i = 0; i < sizeof(kDry) / sizeof(kDry[0]); ++i)
                if (std::strcmp(name, kDry[i]) == 0) { dry = true; break; }
            g_dropletWet = dry ? 0.0f : 1.0f;
        }
        g_dropletWasUnder = under;
    }
    else if (under)
    {
        // Under water the lens is clear; remember it so surfacing wets it.
        g_dropletWet = 0.0f;
        g_dropletWasUnder = true;
    }
    else
    {
        if (g_dropletWasUnder)
        {
            g_dropletWet = 1.0f;
            g_dropletAge = 0.0f;
            g_dropletWasUnder = false;
        }
        if (!g_dropletStill && dropletsMode > -0.5f)
        {
            g_dropletAge += dt;
            g_dropletWet = std::max(0.0f, g_dropletWet - dt / 9.0f);
        }
    }
    if (dropletsMode > -0.5f && dropletsMode <= 0.0f) g_dropletWet = 0.0f;
    if (g_post.droplets.valid())
        g_post.droplets->set(osg::Vec4(g_dropletWet, g_dropletAge, g_dropletSeed, 1.0f));
    return waterAtCam;
}
