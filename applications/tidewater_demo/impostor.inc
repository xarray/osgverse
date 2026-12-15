// ================================================================ vegetation impostor LOD
//
// Two representations of the same palm belt coexist in the graph:
//
//   * the real mesh, whose vertex shader collapses every palm whose own base is farther than
//     LOD_DIST_METRES from the eye;
//   * one camera-facing billboard per palm, whose vertex shader hides it while the mesh is
//     still being drawn.
//
// The billboard art is not painted by hand: at start-up four palm variants are rendered once
// into four RGBA16F targets with the very same palm shader, under the very same sun, so the
// impostor carries the same radiance (including the shadow test) as the mesh it replaces. The
// billboards then only add fog. That is why the switch at LOD_DIST_METRES is hard to spot.
//
// Putting the billboards outside the caster group also keeps them out of the shadow pass, whose
// depth-only program would otherwise turn every quad into a rectangle of shadow.

#ifndef TW_IMPOSTOR_INC
#define TW_IMPOSTOR_INC

// osg/Texture only declares the ARB spelling of the 16-bit float formats.
#ifndef GL_RGBA16F
#define GL_RGBA16F 0x881A
#endif

static const float LOD_DIST_METRES = 118.0f;

// TW_LOD=<metres> overrides the switch distance, which is how the mesh and the billboards can be
// compared side by side: TW_LOD=5000 leaves nothing but mesh, TW_LOD=1 nothing but impostors.
static float lodDistance()
{
    // TW_LOD / the panel's 植被细节 row. Cached against its own last value so the per-frame call is
    // a float compare, not an env lookup: the panel can move it while the scene runs.
    static float cached = -1.0f;
    const float want = tw_tune::g_v.vegLod;
    if (want != cached)
    {
        cached = want;
        OSG_NOTICE << "[Tidewater] Vegetation LOD switch at " << cached << " m" << std::endl;
    }
    return cached;
}

struct ImpostorAtlas
{
    enum { COUNT = 4, RES = 512 };
    // World rectangle covered by one cell. Square, so the cell has square pixels.
    float halfWidth;
    float zBottom, zTop;
    // Captured palm height of each variant. The billboard pass scales the whole cell by the real
    // palm's height / this, so a 13 m palm is not drawn as the 7 m palm that was baked.
    float rigHeight[COUNT];
    osg::ref_ptr<osg::Group> rig;
    osg::ref_ptr<osg::Texture2D> tex[COUNT];
};

static ImpostorAtlas g_impostor;

static osg::Texture2D* createImpostorTarget(int res)
{
    osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
    tex->setTextureSize(res, res);
    tex->setInternalFormat(GL_RGBA16F);
    tex->setSourceFormat(GL_RGBA);
    tex->setSourceType(GL_FLOAT);
    // No mip chain: the target is written by the GPU after the initial upload, so the mips
    // would stay empty. LINEAR only; the billboards are drawn at roughly the resolution they
    // were captured at.
    tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
    tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
    tex->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
    tex->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
    tex->setUnRefImageDataAfterApply(false);
    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->allocateImage(res, res, 1, GL_RGBA, GL_FLOAT);
    img->setInternalTextureFormat(GL_RGBA16F);
    std::memset(img->data(), 0, (size_t)res * res * 4 * sizeof(float));
    tex->setImage(img.get());
    return tex.release();
}

static void createImpostorRig(osg::Program* palmProgram)
{
    g_impostor.halfWidth = 6.9f;
    g_impostor.zBottom = -1.2f;
    g_impostor.zTop = 12.6f;

    g_impostor.rig = new osg::Group;
    g_impostor.rig->setName("Tidewater_ImpostorRig");

    const float span = g_impostor.zTop - g_impostor.zBottom;
    // The capture rig stands at the island centre but is rendered with the shadow test switched
    // off: the palm sits inside the hill there, so the shadow map would shade every impostor
    // permanently and they would come out as black silhouettes.
    const osg::Vec3 palmBase(0.0f, 0.0f, 0.0f);
    const osg::Vec3 centre = palmBase + osg::Vec3(0.0f, 0.0f, span * 0.5f);

    for (int i = 0; i < ImpostorAtlas::COUNT; ++i)
    {
        MeshBuilder mesh;
        std::mt19937 rng(9001u + (unsigned int)i * 977u);
        std::uniform_real_distribution<float> uniform(0.0f, 1.0f);
        float height = 6.2f + uniform(rng) * 2.2f;
        g_impostor.rigHeight[i] = height;
        float curveX = (uniform(rng) - 0.5f) * 1.6f;
        float curveY = (uniform(rng) - 0.5f) * 1.6f;
        addPalmTree(mesh, palmBase, height, curveX, curveY, rng, uniform);

        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->setName("Tidewater_ImpostorSource");
        geode->addDrawable(mesh.finish());
        OSG_NOTICE << "[Tidewater] Impostor source " << i << ": verts=" << mesh.vertices->size()
                   << " height=" << height << " bound center=" << geode->getBound().center()
                   << " radius=" << geode->getBound().radius() << std::endl;

        // A slightly different azimuth per variant so the four billboards are not four copies
        // of one silhouette.
        float az = 0.85f + i * 0.92f;
        float el = 6.0f * (float)M_PI / 180.0f;
        osg::Vec3 dir(std::cos(el) * std::cos(az), std::cos(el) * std::sin(az), std::sin(el));
        osg::Vec3 eye = centre + dir * 45.0f;

        osg::StateSet* ss = geode->getOrCreateStateSet();
        // Same material as the palms in the scene, bark and frond maps included: without the
        // textures the samplers fall back to unit 0, the albedo comes out as zero and the whole
        // capture is a black silhouette.
        ss->setAttributeAndModes(palmProgram, osg::StateAttribute::ON);
        applyFoliageStates(ss);
        // The world-space eye the impostor is shaded from is the impostor camera, not the user's,
        // so foliage is lit and fogged from where it is actually captured. Adding another uniform
        // under the same name replaces the shared one in this state set.
        ss->addUniform(new osg::Uniform("eyePos", eye));
        ss->addUniform(new osg::Uniform("lodCenter", palmBase));
        ss->addUniform(new osg::Uniform("lodNear", 1.0e6f));
        // Capture in full sun: the palm stands at the island centre, which the shadow map has
        // 30 m of hill in front of, and an impostor baked in permanent shade is useless.
        ss->addUniform(new osg::Uniform("shadowDisable", 1.0f));
        applyShadowUniforms(ss);

        g_impostor.tex[i] = createImpostorTarget(ImpostorAtlas::RES);

        osg::ref_ptr<osg::Camera> cam = new osg::Camera;
        cam->setName("Tidewater_Impostor");
        cam->setRenderOrder(osg::Camera::PRE_RENDER);
        cam->setRenderTargetImplementation(osg::Camera::FRAME_BUFFER_OBJECT);
        cam->setReferenceFrame(osg::Camera::ABSOLUTE_RF);
        cam->setViewMatrixAsLookAt(eye, centre, osg::Vec3(0.0f, 0.0f, 1.0f));
        // The ortho window is in VIEW space, not world space: with the camera pitched down 6 deg,
        // using world Z for bottom/top shifts the whole cell by several metres and clips the
        // trunk away. Project the two world heights through the actual view basis instead.
        {
            osg::Vec3 fwd = centre - eye;
            fwd.normalize();
            osg::Vec3 viewUp = osg::Vec3(0.0f, 0.0f, 1.0f) - fwd * fwd.z();
            viewUp.normalize();
            float yBottom = (palmBase + osg::Vec3(0.0f, 0.0f, g_impostor.zBottom) - eye) * viewUp;
            float yTop = (palmBase + osg::Vec3(0.0f, 0.0f, g_impostor.zTop) - eye) * viewUp;
            cam->setProjectionMatrixAsOrtho(-g_impostor.halfWidth, g_impostor.halfWidth,
                                            yBottom, yTop, 1.0f, 300.0f);
        }
        cam->setClearColor(osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f));
        cam->setClearMask(GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT);
        cam->attach(osg::Camera::COLOR_BUFFER, g_impostor.tex[i].get());
        cam->setViewport(0, 0, ImpostorAtlas::RES, ImpostorAtlas::RES);
        cam->setCullingActive(false);
        {
            // Same reason as the shadow pass: MSAA on a target that is later sampled costs
            // nothing useful here and would round the radiance.
            osg::ref_ptr<osg::DisplaySettings> ds =
                new osg::DisplaySettings(*osg::DisplaySettings::instance());
            ds->setNumMultiSamples(0);
            cam->setDisplaySettings(ds.get());
        }
        cam->addChild(geode.get());
        g_impostor.rig->addChild(cam.get());
    }
    OSG_NOTICE << "[Tidewater] Impostor rig: " << ImpostorAtlas::COUNT << " variants, "
               << ImpostorAtlas::RES << "^2 RGBA16F, cell " << (span * 2.0f) * 0.5f
               << " m wide" << std::endl;
}

// One billboard quad per palm. osg_Vertex carries the unit-square corner, the custom attributes
// carry the palm, so the whole belt is a single draw call.
static osg::Node* createPalmBillboards()
{
    if (!g_impostor.rig.valid() || g_palms.empty()) return NULL;

    osg::ref_ptr<osg::Vec3Array> corners = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec3Array> centres = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec4Array> params = new osg::Vec4Array;
    osg::ref_ptr<osg::DrawElementsUInt> indices = new osg::DrawElementsUInt(GL_TRIANGLES);

    const float height = g_impostor.zTop - g_impostor.zBottom;
    for (size_t i = 0; i < g_palms.size(); ++i)
    {
        const PalmInstance& p = g_palms[i];
        // The captured cell is 13.8 m tall around a palm whose trunk was rigHeight[v] metres and
        // whose crown reaches ~3.5 m above the trunk top. A real palm's crown is built at the same
        // metric size (the fronds are not scaled with H), so only the height stretches: scaling
        // the cell horizontally by H / rigHeight made 13 m palms into 25 m-wide sheets that read
        // as a green wall behind the belt.
        const int variant = ((p.variant % ImpostorAtlas::COUNT) + ImpostorAtlas::COUNT) % ImpostorAtlas::COUNT;
        const float kx = 1.0f;
        const float ky = (p.height + 3.5f) / (std::max(0.1f, g_impostor.rigHeight[variant]) + 3.5f);
        unsigned int base = (unsigned int)corners->size();
        corners->push_back(osg::Vec3(0.0f, 0.0f, 0.0f));
        corners->push_back(osg::Vec3(1.0f, 0.0f, 0.0f));
        corners->push_back(osg::Vec3(1.0f, 1.0f, 0.0f));
        corners->push_back(osg::Vec3(0.0f, 1.0f, 0.0f));
        for (int k = 0; k < 4; ++k)
        {
            centres->push_back(p.base);
            params->push_back(osg::Vec4(g_impostor.halfWidth * kx, height * ky,
                                        g_impostor.zBottom * ky, (float)variant));
        }
        indices->push_back(base + 0); indices->push_back(base + 1); indices->push_back(base + 2);
        indices->push_back(base + 0); indices->push_back(base + 2); indices->push_back(base + 3);
    }

    osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
    geom->setUseDisplayList(false);
    geom->setUseVertexBufferObjects(true);
    geom->setVertexArray(corners.get());
    geom->setVertexAttribArray(6, centres.get(), osg::Array::BIND_PER_VERTEX);
    geom->setVertexAttribArray(7, params.get(), osg::Array::BIND_PER_VERTEX);
    geom->addPrimitiveSet(indices.get());
    // The vertex array is a 1 m unit square at the origin; the actual quads are wherever the
    // palms are, which only the vertex shader knows. Without this the whole belt is frustum
    // culled against a one-metre box at the island centre.
    geom->setInitialBound(osg::BoundingBox(osg::Vec3(-180.0f, -180.0f, -30.0f),
                                           osg::Vec3(180.0f, 180.0f, 60.0f)));

    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->setName("Tidewater_PalmImpostors");
    geode->addDrawable(geom.get());
    geode->setCullingActive(false);

    osg::Program* program = createProgram("billboard.vert", "billboard.frag");
    if (!program)
    {
        OSG_WARN << "[Tidewater] Billboard shaders missing; palms stay full mesh." << std::endl;
        return NULL;
    }
    osg::StateSet* ss = geode->getOrCreateStateSet();
    ss->setAttributeAndModes(program, osg::StateAttribute::ON);
    ss->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
    ss->addUniform(g_eye.get());
    ss->addUniform(g_fogColor.get());
    ss->addUniform(g_fogDensity.get());
    ss->addUniform(new osg::Uniform("lodNear", lodDistance()));
    ss->addUniform(new osg::Uniform("imp0", TU_IMPOSTOR0 + 0));
    ss->addUniform(new osg::Uniform("imp1", TU_IMPOSTOR0 + 1));
    ss->addUniform(new osg::Uniform("imp2", TU_IMPOSTOR0 + 2));
    ss->addUniform(new osg::Uniform("imp3", TU_IMPOSTOR0 + 3));
    for (int i = 0; i < ImpostorAtlas::COUNT; ++i)
        ss->setTextureAttributeAndModes(TU_IMPOSTOR0 + i, g_impostor.tex[i].get(),
                                        osg::StateAttribute::ON);
    // Blended so a billboard can still melt into the fog it stands in, but never depth-sorted
    // against itself: the cut-out test happens first, so what survives is opaque.
    ss->setMode(GL_BLEND, osg::StateAttribute::ON);
    ss->setAttributeAndModes(new osg::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA));
    ss->setMode(GL_DEPTH_TEST, osg::StateAttribute::ON);
    ss->setAttributeAndModes(new osg::Depth(osg::Depth::LESS, 0.0, 1.0, true));
    ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    ss->setRenderBinDetails(4, "RenderBin");

    OSG_NOTICE << "[Tidewater] Palm impostors: " << g_palms.size() << " quads, cells "
               << g_impostor.halfWidth * 2.0f << " x " << height << " m" << std::endl;
    return geode.release();
}

// The rig only has to run until the four targets hold their picture.
static void retireImpostorRig()
{
    if (g_impostor.rig.valid()) g_impostor.rig->setNodeMask(0);
}

// TW_SHOW_IMP=1 overlays the four captured cells as a 2x2 grid on the final frame, which is the
// only way to see what the impostor pass actually produced.
static osg::Node* createImpostorInspector()
{
    osg::ref_ptr<osg::Group> group = new osg::Group;
    group->setName("Tidewater_ImpostorInspector");

    osg::ref_ptr<osg::Camera> hud = new osg::Camera;
    hud->setReferenceFrame(osg::Camera::ABSOLUTE_RF);
    // Order 10: the post-process camera is POST_RENDER at order 0 and would paint over us.
    hud->setRenderOrder(osg::Camera::POST_RENDER, 10);
    hud->setProjectionMatrixAsOrtho2D(0.0, 2.0, 0.0, 2.0);
    hud->setViewMatrix(osg::Matrix::identity());
    hud->setClearMask(0);
    hud->getOrCreateStateSet()->setMode(GL_DEPTH_TEST, osg::StateAttribute::OFF);
    hud->getOrCreateStateSet()->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
    hud->getOrCreateStateSet()->setMode(GL_BLEND, osg::StateAttribute::ON);
    hud->getOrCreateStateSet()->setAttributeAndModes(
        new osg::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA));

    osg::ref_ptr<osg::Vec3Array> verts = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec2Array> uvs = new osg::Vec2Array;
    osg::ref_ptr<osg::DrawElementsUInt> idx = new osg::DrawElementsUInt(GL_TRIANGLES);
    for (int i = 0; i < ImpostorAtlas::COUNT; ++i)
    {
        float cx = (float)(i % 2), cy = (float)(i / 2);
        unsigned int b = (unsigned int)verts->size();
        // Read as a brightness probe: show alpha as colour so an empty cell reads as black.
        verts->push_back(osg::Vec3(cx, cy, 0.0f));
        verts->push_back(osg::Vec3(cx + 1.0f, cy, 0.0f));
        verts->push_back(osg::Vec3(cx + 1.0f, cy + 1.0f, 0.0f));
        verts->push_back(osg::Vec3(cx, cy + 1.0f, 0.0f));
        uvs->push_back(osg::Vec2(0.0f, 0.0f)); uvs->push_back(osg::Vec2(1.0f, 0.0f));
        uvs->push_back(osg::Vec2(1.0f, 1.0f)); uvs->push_back(osg::Vec2(0.0f, 1.0f));
        idx->push_back(b + 0); idx->push_back(b + 1); idx->push_back(b + 2);
        idx->push_back(b + 0); idx->push_back(b + 2); idx->push_back(b + 3);
    }
    osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
    geom->setVertexArray(verts.get());
    geom->setTexCoordArray(0, uvs.get());
    geom->addPrimitiveSet(idx.get());

    for (int i = 0; i < ImpostorAtlas::COUNT; ++i)
    {
        osg::ref_ptr<osg::Geometry> piece = new osg::Geometry(*geom);
        // Each cell needs its own quad + texture, so trim the shared index list down.
        osg::ref_ptr<osg::DrawElementsUInt> one = new osg::DrawElementsUInt(GL_TRIANGLES);
        for (unsigned int k = 0; k < 6; ++k) one->push_back((*idx)[i * 6 + k]);
        piece->removePrimitiveSet(0, piece->getNumPrimitiveSets());
        piece->addPrimitiveSet(one.get());
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->addDrawable(piece.get());
        osg::StateSet* ss = geode->getOrCreateStateSet();
        ss->setTextureAttributeAndModes(0, g_impostor.tex[i].get(), osg::StateAttribute::ON);
        ss->addUniform(new osg::Uniform("impTex", 0));
        osg::ref_ptr<osg::Program> prog = new osg::Program;
        prog->addShader(new osg::Shader(osg::Shader::VERTEX,
            "#version 330\n"
            "uniform mat4 osg_ModelViewProjectionMatrix;\n"
            "in vec3 osg_Vertex; in vec2 osg_MultiTexCoord0;\n"
            "out vec2 vUv;\n"
            "void main(){ vUv = osg_MultiTexCoord0;"
            " gl_Position = osg_ModelViewProjectionMatrix * vec4(osg_Vertex,1.0); }\n"));
        prog->addShader(new osg::Shader(osg::Shader::FRAGMENT,
            "#version 330\n"
            "uniform sampler2D impTex;\n"
            "in vec2 vUv; out vec4 fragColor;\n"
            "void main(){ vec4 c = texture(impTex, vUv);"
            " fragColor = vec4(c.rgb * 2.0 + vec3(0.015), 1.0); }\n"));
        prog->addBindAttribLocation("osg_Vertex", 0);
        prog->addBindAttribLocation("osg_MultiTexCoord0", 8);
        ss->setAttributeAndModes(prog.get(), osg::StateAttribute::ON);
        hud->addChild(geode.get());
    }
    group->addChild(hud.get());
    return group.release();
}

#endif
