// ============================================================================ opaque scene copy
//
// The water shader needs two things it cannot compute from the height field alone: the lit colour
// of what lies under the surface (the seabed seen through the water, refracted), and the colour of
// what stands above it near the horizon (pier, boats, hills, for screen-space reflections).
//
// Both come from one extra pass: the opaque scene, rendered from the main camera into a
// half-float colour target with a depth texture attached. It is the local equivalent of the
// reference's SceneRenderer scene copy plus RefractionPass, with the guard band left out (the
// refracted end points that fall off the bottom of the screen simply fall back to the unrefracted
// pixel, which is what the reference does for the opaque copy as well).
//
// The ocean itself is NOT part of this pass, so the water can sample the result while drawing
// into the main HDR target.

#ifndef GL_DEPTH_COMPONENT24
#define GL_DEPTH_COMPONENT24 0x81A6
#endif

struct SceneCopy
{
    osg::ref_ptr<osg::Camera> camera;
    osg::ref_ptr<osg::Texture2D> color;
    osg::ref_ptr<osg::Texture2D> depth;
    int width, height;
    bool ready;
};

static SceneCopy g_sceneCopy;

static void createSceneCopyPass(osg::Group* opaque, int width, int height)
{
    // Reference App.js:229: "the water's refraction source: the scene below the water only, half
    // resolution" (RefractionPass scale: 0.5). The copy is only consumed by the water shader
    // (refraction colour/depth + SSR), so half resolution is both faithful to the reference's
    // soft refraction and ~4x cheaper: removing this pass measured 4.4 ms of a 17.9 ms heavy
    // (tLowSun) frame at 2560x1267. TW_COPYSCALE=1 restores the old full-res copy for A/B.
    {
        float cs = 0.5f;
        if (const char* e = std::getenv("TW_COPYSCALE")) cs = (float)std::atof(e);
        if (cs < 0.25f) cs = 0.25f;
        if (cs > 1.0f) cs = 1.0f;
        width = std::max(1, (int)(width * cs + 0.5f));
        height = std::max(1, (int)(height * cs + 0.5f));
    }
    g_sceneCopy.width = width;
    g_sceneCopy.height = height;

    osg::ref_ptr<osg::Texture2D> color = new osg::Texture2D;
    color->setTextureSize(width, height);
    color->setInternalFormat(GL_RGBA16F_ARB);
    color->setSourceFormat(GL_RGBA);
    color->setSourceType(GL_FLOAT);
    color->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
    color->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
    color->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
    color->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
    g_sceneCopy.color = color;

    osg::ref_ptr<osg::Texture2D> depth = new osg::Texture2D;
    depth->setTextureSize(width, height);
    depth->setInternalFormat(GL_DEPTH_COMPONENT24);
    depth->setSourceFormat(GL_DEPTH_COMPONENT);
    depth->setSourceType(GL_UNSIGNED_INT);
    depth->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
    depth->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);
    depth->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
    depth->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
    depth->setResizeNonPowerOfTwoHint(false);
    g_sceneCopy.depth = depth;

    osg::ref_ptr<osg::Camera> cam = new osg::Camera;
    cam->setName("Tidewater_SceneCopy");
    // After the three shadow cascades (PRE_RENDER 0..2) so the copy is lit by this frame's maps,
    // and before the normal-depth prepass (4).
    cam->setRenderOrder(osg::Camera::PRE_RENDER, 3);
    cam->setRenderTargetImplementation(osg::Camera::FRAME_BUFFER_OBJECT);
    // ABSOLUTE_RF with the matrices pushed in every frame by twSyncPrepassCameras(). Relying on
    // RELATIVE_RF to inherit the parent's projection turned out not to line the copy up with the
    // main image, and a prepass that is a few degrees off is worse than no prepass at all.
    cam->setReferenceFrame(osg::Camera::ABSOLUTE_RF);
    cam->setViewport(0, 0, width, height);
    cam->attach(osg::Camera::COLOR_BUFFER, color.get());
    cam->attach(osg::Camera::DEPTH_BUFFER, depth.get());
    cam->setClearColor(osg::Vec4(0.0f, 0.0f, 0.0f, 1.0f));
    cam->setClearMask(GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT);
    cam->setAllowEventFocus(false);
    if (opaque) cam->addChild(opaque);

    g_sceneCopy.camera = cam;
    g_sceneCopy.ready = true;
    OSG_NOTICE << "[Tidewater] Scene copy pass: " << width << "x" << height
               << " RGBA16F + depth" << std::endl;
}
