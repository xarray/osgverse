// ============================================================================ normal-depth pass
//
// The post chain needs to know, per pixel, which way the surface faces and how far away it is:
// ambient occlusion is impossible without both. Rather than bolt a normal output onto six
// different materials, the whole caster subgraph is rendered once more with a single override
// program that emits view normal + Euclidean view distance. That keeps the materials unaware of
// the prepass, exactly like the shadow passes.
//
// Alpha is the distance, so a cleared pixel (sky, ocean) reads as 0 and every consumer can tell
// "no geometry here" from "geometry at the origin".
//
// It is 32-bit float rather than 16-bit: at 400 m a half-float distance quantises to ~0.2 m, which
// is the same size as the grass AO radius.

struct NormalDepthBuffer
{
    osg::ref_ptr<osg::Camera> camera;
    osg::ref_ptr<osg::Texture2D> texture;
    bool ready;
};

static NormalDepthBuffer g_gbuf;

// The sea surface, so the prepass sees the water rather than the bed under it. Set by main().
static osg::ref_ptr<osg::Node> g_oceanNode;

// osg/Texture only declares the ARB spelling of the 32-bit float format.
#ifndef GL_RGBA32F
#define GL_RGBA32F 0x8814
#endif
#ifndef GL_DEPTH_COMPONENT24
#define GL_DEPTH_COMPONENT24 0x81A6
#endif

// The prepass picks the nearest surface per pixel, so it needs a real depth attachment as much as
// the main pass does.
static osg::Texture2D* createGbufDepthTarget(int width, int height)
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
    tex->setResizeNonPowerOfTwoHint(false);
    return tex.release();
}

static osg::Program* createNormalDepthProgram()
{
    // The view-space position is interpolated, not the distance: |p| is not linear across a
    // triangle, so interpolating it made the reconstructed surface wobble once per terrain row and
    // the horizon test drew a dark line along every one of them.
    osg::ref_ptr<osg::Shader> vs = new osg::Shader(osg::Shader::VERTEX,
        "#version 330\n"
        "uniform mat4 osg_ModelViewProjectionMatrix;\n"
        "uniform mat4 osg_ModelViewMatrix;\n"
        "in vec3 osg_Vertex;\n"
        "out vec3 vViewPos;\n"
        "void main()\n"
        "{\n"
        "    vec4 vp = osg_ModelViewMatrix * vec4(osg_Vertex, 1.0);\n"
        "    vViewPos = vp.xyz;\n"
        "    gl_Position = osg_ModelViewProjectionMatrix * vec4(osg_Vertex, 1.0);\n"
        "}\n");
    // The normal is the triangle's own, not the interpolated vertex normal. A horizon test asks
    // "how far above MY plane is that sample", and the only plane that answers zero for a sample on
    // the same triangle is the triangle's plane. With the smooth normal every cell of a curved
    // beach occluded its neighbours by the amount the smooth normal disagreed with the facet.
    osg::ref_ptr<osg::Shader> fs = new osg::Shader(osg::Shader::FRAGMENT,
        "#version 330\n"
        "in vec3 vViewPos;\n"
        "out vec4 fragColor;\n"
        "void main()\n"
        "{\n"
        "    vec3 n = normalize(cross(dFdx(vViewPos), dFdy(vViewPos)));\n"
        "    if (dot(n, vViewPos) > 0.0) n = -n;      // always face the eye\n"
        "    fragColor = vec4(n * 0.5 + 0.5, length(vViewPos));\n"
        "}\n");

    osg::ref_ptr<osg::Program> program = new osg::Program;
    program->addShader(vs.get());
    program->addShader(fs.get());
    program->addBindAttribLocation("osg_Vertex", 0);
    program->setName("NormalDepthPrepass");
    return program.release();
}

static osg::Texture2D* createNormalDepthTarget(int width, int height)
{
    osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
    tex->setTextureSize(width, height);
    tex->setInternalFormat(GL_RGBA32F);
    tex->setSourceFormat(GL_RGBA);
    tex->setSourceType(GL_FLOAT);
    tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
    tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);
    tex->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
    tex->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
    // Same trap as the HDR target: this texture owns an osg::Image, so OSG rounds it down to the
    // nearest power of two (2400x1350 -> 2048x1024) on upload. The prepass then renders into the
    // lower-left 2048x1024 of the viewport, and every consumer that reads it at screen uv -- AO,
    // the sun shafts, the sharpen -- sees a cropped, zoomed copy of the frame. That is what painted
    // translucent ghosts of the pier arch and the palm fronds into the sky: the AO was darkening
    // pixels where the *prepass* had geometry, 1.3x too big and half a screen too high.
    tex->setResizeNonPowerOfTwoHint(false);
    tex->setUnRefImageDataAfterApply(false);
    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->allocateImage(width, height, 1, GL_RGBA, GL_FLOAT);
    img->setInternalTextureFormat(GL_RGBA32F);
    std::memset(img->data(), 0, (size_t)width * height * 4 * sizeof(float));
    tex->setImage(img.get());
    return tex.release();
}

static void createNormalDepthPass(osg::Group* casters, int width, int height)
{
    g_gbuf.texture = createNormalDepthTarget(width, height);

    osg::ref_ptr<osg::Camera> cam = new osg::Camera;
    cam->setName("Tidewater_NormalDepth");
    cam->setRenderOrder(osg::Camera::PRE_RENDER, 4);
    cam->setRenderTargetImplementation(osg::Camera::FRAME_BUFFER_OBJECT);
    // ABSOLUTE_RF, with view and projection pushed in every frame by twSyncPrepassCameras().
    // RELATIVE_RF did not inherit the parent projection the way the comment used to claim: the
    // prepass rendered the scene through a different frustum, so the distance field the AO
    // reconstructed from did not belong to the pixels it was read at.
    cam->setReferenceFrame(osg::Camera::ABSOLUTE_RF);
    cam->setViewport(0, 0, width, height);
    cam->attach(osg::Camera::COLOR_BUFFER, g_gbuf.texture.get());
    cam->attach(osg::Camera::DEPTH_BUFFER, createGbufDepthTarget(width, height));
    cam->setClearColor(osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f));
    cam->setClearMask(GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT);
    cam->setCullingActive(false);
    cam->setAllowEventFocus(false);
    if (casters) cam->addChild(casters);
    // The sea has to be in here too. Without it the prepass sees the sea floor underneath and the
    // contact darkening of the bed is painted onto the water surface above it.
    if (g_oceanNode.valid()) cam->addChild(g_oceanNode.get());

    osg::StateSet* ss = cam->getOrCreateStateSet();
    ss->setAttributeAndModes(createNormalDepthProgram(),
                             osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
    // The materials draw leaves with alpha cut-outs; this program has no alpha test, so the
    // override only replaces the program, not the discard. Give depth-write the same treatment as
    // the shadow pass and accept that a frond is a solid plane in the AO pass: at AO scale the
    // difference is a pixel of extra contact darkening, which is where darkening belongs anyway.
    ss->setAttributeAndModes(new osg::ColorMask(true, true, true, true),
                             osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
    ss->setMode(GL_BLEND, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
    ss->setMode(GL_LIGHTING, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
    ss->setAttributeAndModes(new osg::Depth(osg::Depth::LESS, 0.0, 1.0, true),
                             osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);

    g_gbuf.camera = cam;
    g_gbuf.ready = true;
    OSG_NOTICE << "[Tidewater] Normal-depth prepass: " << width << "x" << height
               << " RGBA32F" << std::endl;
}
