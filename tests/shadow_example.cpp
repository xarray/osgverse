#include <osg/io_utils>
#include <osg/ComputeBoundsVisitor>
#include <osg/LightSource>
#include <osg/Texture2D>
#include <osg/ShapeDrawable>
#include <osg/MatrixTransform>
#include <osgDB/FileNameUtils>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>
#include <osgGA/TrackballManipulator>
#include <osgGA/StateSetManipulator>
#include <osgUtil/CullVisitor>
#include <osgUtil/Optimizer>

#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>
#include <pipeline/Pipeline.h>
#include <pipeline/ShadowModule.h>
#include <pipeline/LightModule.h>
#include <pipeline/Utilities.h>
#include <readerwriter/Utilities.h>
#include <cmath>
#include <iostream>
#include <sstream>

//#include <microprofile.h>
#ifndef _DEBUG
#include <backward.hpp>  // for better debug info
namespace backward { backward::SignalHandling sh; }
#endif

#ifdef OSG_LIBRARY_STATIC
USE_OSG_PLUGINS()
USE_VERSE_PLUGINS()
#endif
USE_GRAPICSWINDOW_IMPLEMENTATION(SDL)
USE_GRAPICSWINDOW_IMPLEMENTATION(GLFW)

namespace
{
    // Small helpers used to assemble the procedural acne test scene
    osg::ref_ptr<osg::Geode> makeBoxGeode(const osg::Vec3& center, const osg::Vec3& halfSize)
    {
        osg::ref_ptr<osg::Box> box = new osg::Box(
            center, halfSize.x() * 2.0f, halfSize.y() * 2.0f, halfSize.z() * 2.0f);
        osg::ref_ptr<osg::ShapeDrawable> sd = new osg::ShapeDrawable(box.get());
        osg::ref_ptr<osg::Geode> g = new osg::Geode;
        g->addDrawable(sd.get());
        return g.get();
    }

    osg::ref_ptr<osg::Node> placeNode(osg::Node* child, const osg::Vec3& pos,
                                       const osg::Quat& rot = osg::Quat())
    {
        osg::ref_ptr<osg::MatrixTransform> mt = new osg::MatrixTransform;
        mt->setMatrix(osg::Matrix::rotate(rot) * osg::Matrix::translate(pos));
        mt->addChild(child);
        return mt.get();
    }

    // ---- Scene of https://github.com/vsg-dev/VulkanSceneGraph/issues/1779 --------------------
    // The scene that reproduces the directional-shadow acne of the VulkanSceneGraph issue: a
    // 200x200 m height field whose ridges reach ~70 deg slope around a flat disc of radius 15 m
    // at the origin, plus a 4x4x4 box on that flat area. Grazing sun angles make steep slopes
    // shadow themselves (fine hatching) and tear the shadow terminator, which is exactly what
    // the normal-offset bias is supposed to remove. The data below is copied 1:1 from
    // shadowacne.cpp so that results can be compared with the issue's screenshots.
    float vsgTerrainHeight(float x, float y)
    {
        const float r = std::sqrt(x * x + y * y);
        const float t = std::min(std::max((r - 15.0f) / 15.0f, 0.0f), 1.0f);
        const float mask = t * t * (3.0f - 2.0f * t);
        return mask * (12.0f * std::sin(x * 0.08f) * std::cos(y * 0.06f)
                     + 6.0f * std::sin(x * 0.21f + y * 0.17f));
    }

    osg::ref_ptr<osg::Geode> createVsgTerrain(float size, int cells)
    {
        const int n = cells + 1;
        osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array(n * n);
        osg::ref_ptr<osg::Vec3Array> normals = new osg::Vec3Array(n * n);
        osg::ref_ptr<osg::Vec2Array> texcoords = new osg::Vec2Array(n * n);
        osg::ref_ptr<osg::Vec4Array> colors = new osg::Vec4Array(1);
        (*colors)[0] = osg::Vec4(0.8f, 0.8f, 0.8f, 1.0f);  // same albedo as the vsg example

        const float step = size / static_cast<float>(cells);
        for (int j = 0; j < n; ++j)
        {
            for (int i = 0; i < n; ++i)
            {
                const float x = -0.5f * size + static_cast<float>(i) * step;
                const float y = -0.5f * size + static_cast<float>(j) * step;
                const float dx = (vsgTerrainHeight(x + 0.1f, y)
                                - vsgTerrainHeight(x - 0.1f, y)) / 0.2f;
                const float dy = (vsgTerrainHeight(x, y + 0.1f)
                                - vsgTerrainHeight(x, y - 0.1f)) / 0.2f;
                osg::Vec3 normal(-dx, -dy, 1.0f); normal.normalize();
                (*vertices)[j * n + i] = osg::Vec3(x, y, vsgTerrainHeight(x, y));
                (*normals)[j * n + i] = normal;
                (*texcoords)[j * n + i] = osg::Vec2(x / 4.0f, y / 4.0f);
            }
        }

        osg::ref_ptr<osg::DrawElementsUInt> indices =
            new osg::DrawElementsUInt(GL_TRIANGLES, cells * cells * 6);
        unsigned int index = 0;
        for (int j = 0; j < cells; ++j)
        {
            for (int i = 0; i < cells; ++i)
            {
                const unsigned int a = j * n + i;
                (*indices)[index++] = a; (*indices)[index++] = a + 1; (*indices)[index++] = a + n;
                (*indices)[index++] = a + n; (*indices)[index++] = a + 1;
                (*indices)[index++] = a + n + 1;
            }
        }

        osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
        geom->setVertexArray(vertices.get());
        geom->setNormalArray(normals.get(), osg::Array::BIND_PER_VERTEX);
        geom->setTexCoordArray(0, texcoords.get());
        geom->setColorArray(colors.get(), osg::Array::BIND_OVERALL);
        geom->addPrimitiveSet(indices.get());

        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->addDrawable(geom.get());
        return geode.get();
    }

    // The vsg example scene itself. The pipeline works in a Z-up world (up = +Z, which is also
    // the default up vector of configureViewerForAgent()), so no axis conversion is needed.
    osg::ref_ptr<osg::Node> createVsgAcneTestScene()
    {
        osg::ref_ptr<osg::Group> root = new osg::Group;
        root->addChild(createVsgTerrain(200.0f, 256));  // 257x257 vertices, 131072 triangles

        // GeometryInfo(position 0,0,1; dx/dy/dz half sizes 2,2,2) of the example: a 4x4x4 box
        // centred at z = 1, so it stands 3 m above the flat disc and 1 m below the surface
        root->addChild(placeNode(
            makeBoxGeode(osg::Vec3(0.0f, 0.0f, 1.0f), osg::Vec3(2.0f, 2.0f, 2.0f)),
            osg::Vec3()));
        return root.get();
    }

    // Sun of the vsg example: direction the light travels, expressed with an elevation above
    // the horizon and an azimuth, both in degrees (30 / 30 by default in the issue)
    osg::Vec3 vsgSunDirection(float elevationDegree, float azimuthDegree)
    {
        const float el = osg::DegreesToRadians(elevationDegree);
        const float az = osg::DegreesToRadians(azimuthDegree);
        return osg::Vec3(-std::cos(el) * std::cos(az), -std::cos(el) * std::sin(az),
                         -std::sin(el));
    }

    // Shadow parameters shared by the deferred pipeline and the standalone forward path. The
    // defaults mirror StandardPipelineParameters so "--forward" can be compared with the deferred
    // pipeline using the same options
    struct ShadowSettings
    {
        int number, resolution, technique;
        double maxDistance;
        float constantBias, slopeScale, normalOffset, planeFixedBias, planeBiasClamp;
        float filterSize, vsmEpsilon, esmOverDarkening, esmDepthScale;
        float evsmPositiveExponent, evsmNegativeExponent;

        ShadowSettings()
        :   number(3), resolution(4096), technique(osgVerse::ShadowModule::PossionPCF),
            maxDistance(-1.0), constantBias(0.0f), slopeScale(0.0f), normalOffset(0.0f),
            planeFixedBias(5e-4f), planeBiasClamp(10.0f), filterSize(0.0f),
            vsmEpsilon(8e-4f), esmOverDarkening(0.33f), esmDepthScale(15.0f),
            evsmPositiveExponent(5.54f), evsmNegativeExponent(5.54f) {}
    };

    class ForwardShadowUniformCallback : public osgVerse::CameraDrawCallback
    {
    public:
        ForwardShadowUniformCallback(osg::Uniform* u) : _uniform(u) {}
        virtual void operator()(osg::RenderInfo& renderInfo) const
        {
            osg::Camera* cam = renderInfo.getCurrentCamera();
            if (cam && _uniform.valid()) _uniform->set(osg::Matrixf(cam->getViewMatrix()));
        }

    protected:
        osg::observer_ptr<osg::Uniform> _uniform;
    };

    // Plain osgViewer computes near/far during cull and stores the clamped projection only in the
    // cull traversal; the multi-stage pipeline synchronizes this through DeferredRenderCallback.
    // For the standalone forward path we fix the projection once per frame in the update
    // traversal and update ShadowModule from the same matrices, so the shadow cameras are culled
    // with this frame's light/cascade setup and the forward shader uses an identical projection
    class ForwardShadowUpdateCallback : public osg::NodeCallback
    {
    public:
        ForwardShadowUpdateCallback(osg::Camera* cam, osg::Node* scene,
                                    osgVerse::ShadowModule* module, double fov)
        :   _camera(cam), _scene(scene), _module(module), _fov(fov) {}

        virtual void operator()(osg::Node* node, osg::NodeVisitor* nv)
        {
            osg::Camera* cam = _camera.get();
            osgVerse::ShadowModule* shadow = _module.get();
            if (cam && shadow)
            {
                osg::Matrix view = cam->getViewMatrix();
                osg::Viewport* vp = cam->getViewport();
                double aspect = (vp && vp->height() > 0.0) ? vp->width() / vp->height() : 1.0;
                double zn = 0.1, zf = 10000.0;
                if (_scene.valid() && _scene->getBound().valid())
                {
                    const osg::BoundingSphere& bs = _scene->getBound();
                    osg::Vec3d eye = osg::Matrix::inverse(view).getTrans();
                    double dist = (bs.center() - eye).length();
                    zn = osg::maximum(dist - bs.radius(), 0.1);
                    zf = osg::maximum(dist + bs.radius(), zn + 1.0);
                }

                osg::Matrix proj;
                proj.makePerspective(_fov, aspect, zn, zf);
                cam->setProjectionMatrix(proj);
                shadow->updateShadowData(view, proj, vp);
            }
            traverse(node, nv);
        }

    protected:
        osg::observer_ptr<osg::Camera> _camera;
        osg::observer_ptr<osg::Node> _scene;
        osg::observer_ptr<osgVerse::ShadowModule> _module;
        double _fov;
    };
}

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments = osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    osg::setNotifyHandler(new osgVerse::ConsoleHandler);
    osgVerse::AgentOptions agentOptions = osgVerse::parseAgentOptions(arguments);

    // Scene: the height field of the VulkanSceneGraph issue #1779 (see
    // createVsgAcneTestScene()) is the reference case for directional-shadow acne on steep
    // slopes; a scene file given on the command line still wins over it
    bool vsgScene = false;
    osg::ref_ptr<osg::Node> scene = osgDB::readNodeFiles(arguments);
    if (!scene) { scene = createVsgAcneTestScene(); vsgScene = true; }
    if (!scene) scene = osgDB::readNodeFile(BASE_DIR + "/models/Sponza.osgb");  // fallback
    if (!scene) { OSG_WARN << "Failed to load any scene" << std::endl; return 1; }

    // The scene graph
    osg::ref_ptr<osg::MatrixTransform> sceneRoot = new osg::MatrixTransform;
    sceneRoot->addChild(scene.get());
    osgVerse::Pipeline::setPipelineMask(*sceneRoot, DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK);

    // Post-HUD display
    osg::ref_ptr<osg::Camera> postCamera = new osg::Camera;
    postCamera->setClearMask(GL_DEPTH_BUFFER_BIT);
    postCamera->setReferenceFrame(osg::Transform::ABSOLUTE_RF);
    postCamera->setProjectionMatrix(osg::Matrix::ortho2D(0.0, 1.0, 0.0, 1.0));
    postCamera->setViewMatrix(osg::Matrix::identity());
    postCamera->setRenderOrder(osg::Camera::POST_RENDER, 10000);
    postCamera->setComputeNearFarMode(osg::Camera::DO_NOT_COMPUTE_NEAR_FAR);
    osgVerse::Pipeline::setPipelineMask(*postCamera, FORWARD_SCENE_MASK);

    osg::ref_ptr<osg::Group> root = new osg::Group;
    root->addChild(sceneRoot.get());
    root->addChild(postCamera.get());

    // Shadow options shared by both renderers, so the forward path accepts exactly the same
    // flags as the deferred pipeline
    ShadowSettings shadowSettings;
    // Match the setup of the vsg issue when its scene is used: 4 cascades of 2048x2048
    // texels covering 60 m in front of the camera (the issue's camera is ~45 m away, so all
    // the interesting slopes are inside the cascades)
    if (vsgScene)
    {
        shadowSettings.number = 4;
        shadowSettings.resolution = 2048;
        shadowSettings.maxDistance = 60.0;
    }
    float argF = 0.0f;
    if (arguments.read("--shadow-number", argF)) shadowSettings.number = (int)argF;
    if (arguments.read("--shadow-resolution", argF)) shadowSettings.resolution = (int)argF;
    if (arguments.read("--shadow-distance", argF)) shadowSettings.maxDistance = argF;
    // Receiver-side bias, in multiples of one shadow-map texel (see
    // ShadowModule::setShadowBias()). --normal-offset is the normal-offset bias of the vsg
    // issue: the lookup position is moved along the surface normal, so steep slopes stop
    // shadowing themselves without the peter-panning a constant bias would add. A/B the
    // same view with "--normal-offset 0" and e.g. "--normal-offset 2"
    if (arguments.read("--const-bias", argF)) shadowSettings.constantBias = argF;
    if (arguments.read("--slope-scale", argF)) shadowSettings.slopeScale = argF;
    if (arguments.read("--normal-offset", argF)) shadowSettings.normalOffset = argF;
    if (arguments.read("--vsm"))
        shadowSettings.technique |= osgVerse::ShadowModule::VarianceSM;
    if (arguments.read("--esm"))
        shadowSettings.technique |= osgVerse::ShadowModule::ExponentialSM;
    if (arguments.read("--evsm"))
        shadowSettings.technique |= osgVerse::ShadowModule::ExponentialVarianceSM;
    if (arguments.read("--band-pcf"))
        shadowSettings.technique |= osgVerse::ShadowModule::BandPCF;
    if (arguments.read("--no-pcf"))
        shadowSettings.technique &= ~osgVerse::ShadowModule::PossionPCF;
    if (arguments.read("--no-plane-bias"))
        shadowSettings.planeFixedBias = shadowSettings.planeBiasClamp = 0.0f;
    // Blur radius is in world units (not shadow-map texels). The digit in the flag is just a
    // preset index for the strength of the effect; -3 is mild, -7 is strong. A 4096² shadow
    // map has ~0.003 world units per texel, so a value of 0.1 already gives a clearly
    // visible soft edge. See ShadowModule::setShadowFilterSize() for the per-cascade
    // texel conversion
    if (arguments.read("--blur-3")) shadowSettings.filterSize = 0.1f;
    if (arguments.read("--blur-5")) shadowSettings.filterSize = 0.3f;
    if (arguments.read("--blur-7")) shadowSettings.filterSize = 1.0f;
    // Negative arguments override the cast exponent directly:
    //   --esm-alpha X         -> ShadowESMExponents.z
    //   --evsm-positive X     -> ShadowEVSMExponents.x (clamped to 5.54 on half-float)
    //   --evsm-negative X     -> ShadowEVSMExponents.y
    if (arguments.read("--esm-alpha", argF)) shadowSettings.esmDepthScale = argF;
    if (arguments.read("--evsm-positive", argF)) shadowSettings.evsmPositiveExponent = argF;
    if (arguments.read("--evsm-negative", argF)) shadowSettings.evsmNegativeExponent = argF;

    // Start the viewer
    osg::ref_ptr<osgViewer::Viewer> viewer;
    bool useForwardShadow = arguments.read("--forward");
    if (useForwardShadow)
    {
        viewer = new osgViewer::Viewer;
        viewer->setThreadingModel(osgViewer::Viewer::SingleThreaded);
    }
    else
    {
        osgVerse::StandardPipelineViewer* plViewer = new osgVerse::StandardPipelineViewer(false, true, true);
        osgVerse::StandardPipelineParameters& spp = plViewer->getParameters();
        spp.enableAO = false;
        spp.enablePostEffects = false;
        spp.shadowNumber = shadowSettings.number;
        spp.shadowResolution = shadowSettings.resolution;
        spp.shadowMaxDistance = shadowSettings.maxDistance;
        spp.shadowTechnique = shadowSettings.technique;
        spp.shadowConstantBias = shadowSettings.constantBias;
        spp.shadowSlopeScale = shadowSettings.slopeScale;
        spp.shadowNormalOffsetScale = shadowSettings.normalOffset;
        spp.shadowPlaneFixedBias = shadowSettings.planeFixedBias;
        spp.shadowPlaneBiasClamp = shadowSettings.planeBiasClamp;
        spp.shadowFilterSize = shadowSettings.filterSize;
        spp.shadowVSMEpsilon = shadowSettings.vsmEpsilon;
        spp.shadowESMOverDarkening = shadowSettings.esmOverDarkening;
        spp.shadowESMDepthScale = shadowSettings.esmDepthScale;
        spp.shadowEVSMPositiveExponent = shadowSettings.evsmPositiveExponent;
        spp.shadowEVSMNegativeExponent = shadowSettings.evsmNegativeExponent;
        // The issue's screenshots are tone-mapped. --post enables the tone mapping stage (with a
        // fixed exposure, no eye adaptation, and without SSGI so that only the shadows change
        // the image) to compare against them; the default keeps the raw linear output that the
        // rest of this test uses, where the shadow acne has the strongest contrast
        if (arguments.read("--post"))
        {
            spp.enablePostEffects = true;
            spp.enableExposure = false;
            spp.enableGI = false;
        }
        viewer = plViewer;
    }

    viewer->addEventHandler(new osgViewer::StatsHandler);
    viewer->addEventHandler(new osgViewer::WindowSizeHandler);
    viewer->addEventHandler(new osgGA::StateSetManipulator(viewer->getCamera()->getOrCreateStateSet()));
    // Camera of the vsg issue: eye = (-0.55,-0.65,0.52)*45 + (10,15,0), target (10,15,0),
    // up +Z. It becomes the manipulator home, so the first frame and any "home" key start there
    osg::ref_ptr<osgGA::TrackballManipulator> manipulator = new osgGA::TrackballManipulator;
    if (vsgScene)
    {
        osg::Vec3 center(10.0f, 15.0f, 0.0f);
        osg::Vec3 eye = osg::Vec3(-0.55f, -0.65f, 0.52f) * 45.0f + center;
        manipulator->setHomePosition(eye, center, osg::Vec3(0.0f, 0.0f, 1.0f), false);
    }
    viewer->setCameraManipulator(manipulator.get());
    viewer->setSceneData(root.get());
    viewer->setUpViewOnSingleScreen(0);
    viewer->realize();

    osgVerse::Pipeline::Stage* shadowCombine = NULL;
    osg::ref_ptr<osgVerse::ShadowModule> shadow;
    osg::ref_ptr<osgVerse::LightDrawable> light0;
    osg::ref_ptr<osgVerse::Pipeline> helperPipeline;
    osg::ref_ptr<osgVerse::LightModule> forwardLightModule;
    osg::ref_ptr<osg::Uniform> forwardWorldToView;
    if (useForwardShadow)
    {
        // Standalone forward path: ShadowModule runs without a deferred Pipeline. Its cast (and
        // optional blur) stages are plain RTT cameras added to the scene graph, and the shadow
        // maps/uniforms are bound directly to a forward PBR StateSet on the scene root
        shadow = new osgVerse::ShadowModule("Shadow", NULL, true);
        shadow->setTechnique((osgVerse::ShadowModule::Technique)shadowSettings.technique);
        shadow->setShadowBias(shadowSettings.constantBias, shadowSettings.slopeScale,
                              shadowSettings.normalOffset);
        shadow->setReceiverPlaneBias(shadowSettings.planeFixedBias, shadowSettings.planeBiasClamp);
        shadow->setShadowFilterSize(shadowSettings.filterSize);
        shadow->setShadowESMExponents(shadowSettings.vsmEpsilon, shadowSettings.esmOverDarkening,
                                      shadowSettings.esmDepthScale,
                                      shadowSettings.evsmPositiveExponent,
                                      shadowSettings.evsmNegativeExponent);
        shadow->setSceneDataNode(sceneRoot.get());

        std::vector<osgVerse::Pipeline::Stage*> stages = shadow->createStages(
            shadowSettings.resolution, shadowSettings.number,
            osgDB::readShaderFile(osg::Shader::VERTEX, SHADER_DIR + "deferred/std_shadow_cast.vert.glsl"),
            osgDB::readShaderFile(osg::Shader::FRAGMENT, SHADER_DIR + "deferred/std_shadow_cast.frag.glsl"),
            SHADOW_CASTER_MASK);
        std::vector<osg::ref_ptr<osgVerse::Pipeline::Stage>> refStages(stages.begin(), stages.end());

        osg::ref_ptr<osg::Group> shadowRoot = new osg::Group;
        for (size_t i = 0; i < refStages.size(); ++i)
        {
            osg::Camera* cam = refStages[i]->camera.get();
            cam->setRenderOrder(osg::Camera::PRE_RENDER, (int)i);
            if (refStages[i]->inputStage)
            {
                // Only the shadow-cast stages render the scene; blur stages already own a quad
                cam->setCullMask(SHADOW_CASTER_MASK);
                cam->addChild(sceneRoot.get());
            }
            shadowRoot->addChild(cam);
        }
        root->addChild(shadowRoot.get());

        // Build the forward shading program with the shared light table and shadow maps. The
        // Pipeline object here is only used for shader construction/light clustering: no deferred
        // stages are created, and ShadowModule was not attached to it
        int cxtVer = 0, glslVer = 0; osgVerse::guessOpenGLVersions(cxtVer, glslVer);
        helperPipeline = new osgVerse::Pipeline(cxtVer, glslVer);
        forwardLightModule = new osgVerse::LightModule("Light", helperPipeline.get());
        forwardLightModule->setMaxLightsInPass(24);

        osg::ref_ptr<osg::Shader> forwardVS = osgDB::readShaderFile(
            osg::Shader::VERTEX, SHADER_DIR + "forward/std_forward_render.vert.glsl");
        osg::ref_ptr<osg::Shader> forwardFS = osgDB::readShaderFile(
            osg::Shader::FRAGMENT, SHADER_DIR + "forward/std_forward_render.frag.glsl");
        osg::ref_ptr<osg::StateSet> forwardSS = helperPipeline->createForwardStateSet(
            forwardVS.get(), forwardFS.get());
        if (forwardSS.valid())
        {
#if OSG_VERSION_GREATER_THAN(3, 3, 6)
            forwardSS->setDefine("VERSE_FORWARD_SHADOWS");
#endif
            shadow->applyTechniqueDefines(forwardSS.get());
            int lightEndUnit = forwardLightModule->applyToStateSet(
                forwardSS.get(), viewer->getCamera(), "LightParameterMap", 7);
            int shadowEndUnit = shadow->applyTextureAndUniforms(
                forwardSS.get(), "ShadowMap", lightEndUnit);
            osg::ref_ptr<osg::Texture> randomTexture =
                osgVerse::generatePoissonDiscDistribution(16, 2);
            osgVerse::applyTextureAttributeAndModes(
                forwardSS.get(), shadowEndUnit, randomTexture.get());
            forwardSS->addUniform(new osg::Uniform("RandomTexture", shadowEndUnit));
            forwardWorldToView = forwardSS->getOrCreateUniform(
                "WorldToView", osg::Uniform::FLOAT_MAT4);
            forwardWorldToView->set(osg::Matrixf::identity());
            sceneRoot->setStateSet(forwardSS.get());
        }

        // Directional light for the forward PBR shader
        light0 = new osgVerse::LightDrawable;
        light0->setColor(osg::Vec3(1.5f, 1.5f, 1.2f));
        light0->setDirection(osg::Vec3(0.02f, 0.1f, -1.0f));
        light0->setDirectional(true);
        osg::ref_ptr<osg::Geode> lightGeode = new osg::Geode;
        lightGeode->addDrawable(light0.get());
        root->addChild(lightGeode.get());
        forwardLightModule->setMainLight(light0.get(), "");

        // The standalone viewer has no pipeline to synchronize near/far and matrix updates:
        // update the camera projection and ShadowModule in the update traversal (before cull),
        // so the shadow caster cameras receive this frame's matrices before being culled
        viewer->getCamera()->setComputeNearFarMode(osg::Camera::DO_NOT_COMPUTE_NEAR_FAR);
        double fov = 30.0 * osg::PI / 180.0, aspect0 = 1.0, zn0 = 0.1, zf0 = 1000.0;
        if (!viewer->getCamera()->getProjectionMatrix().getPerspective(
                fov, aspect0, zn0, zf0) || !(fov > 0.0))
            fov = 30.0 * osg::PI / 180.0;

        osg::ref_ptr<osg::Node> shadowUpdateNode = new osg::Node;
        shadowUpdateNode->setName("ForwardShadowUpdate");
        shadowUpdateNode->addUpdateCallback(shadow.get());
        root->addChild(shadowUpdateNode.get());

        osg::ref_ptr<osg::Node> shadowProjectionNode = new osg::Node;
        shadowProjectionNode->setName("ForwardShadowProjection");
        shadowProjectionNode->addUpdateCallback(new ForwardShadowUpdateCallback(
            viewer->getCamera(), sceneRoot.get(), shadow.get(), fov));
        root->addChild(shadowProjectionNode.get());

        if (forwardWorldToView.valid())
#if OSG_VERSION_GREATER_THAN(3, 5, 9)
            viewer->getCamera()->addPreDrawCallback(
                new ForwardShadowUniformCallback(forwardWorldToView.get()));
#else
            viewer->getCamera()->setPreDrawCallback(
                new ForwardShadowUniformCallback(forwardWorldToView.get()));
#endif
    }
    else
    {
        osgVerse::StandardPipelineViewer* plViewer = static_cast<osgVerse::StandardPipelineViewer*>(viewer.get());
        osgVerse::Pipeline* pipeline = plViewer->getPipeline();
        shadowCombine = pipeline->getStage("Shadowing");
        light0 = static_cast<osgVerse::LightDrawable*>(plViewer->getLightRoot()->getDrawable(0));
        shadow = static_cast<osgVerse::ShadowModule*>(pipeline->getModule("Shadow"));
    }

    // Config shadow settings
    if (shadow)
    {
        if (arguments.read("--vhacd"))
        {
            // Effective Shadow Culling Method 1:
            //    Convert geometries into V-HACD polygons and thus enable fast rendering
            shadow->createCasterGeometries(sceneRoot.get(), SHADOW_CASTER_MASK, 0.1f);
        }

        if (arguments.read("--small-culling"))
        {
            // Effective Shadow Culling Method 2:
            //    Use main camera VPW for small-pixels-culling under shadow cameras
            shadow->setSmallPixelsToCull(0, 5);
            shadow->setSmallPixelsToCull(1, 10);
            shadow->setSmallPixelsToCull(2, 30);
        }

        if (shadow->getFrustumGeode())
        {
            osgVerse::Pipeline::setPipelineMask(*shadow->getFrustumGeode(), FORWARD_SCENE_MASK);
            root->addChild(shadow->getFrustumGeode());
        }

        float quadY = 0.0f;
        if (shadowCombine)
        {
            osg::Node* quad = osgVerse::createScreenQuad(
                osg::Vec3(0.0f, quadY, 0.0f), 0.2f, 0.2f, osg::Vec4(0.0f, 0.0f, 1.0f, 1.0f));
            quad->getOrCreateStateSet()->setTextureAttributeAndModes(
                0, shadowCombine->getBufferTexture("DebugDepthBuffer"));
            postCamera->addChild(quad); quadY += 0.201f;
        }
        for (int i = 0; i < shadow->getShadowNumber(); ++i)
        {
            // Show the map the combine pass actually samples, so a broken blur chain is visible
            // in the corner quads instead of only in the final image
            osg::Node* quad = osgVerse::createScreenQuad(
                osg::Vec3(0.0f, quadY, 0.0f), 0.2f, 0.2f, osg::Vec4(0.0f, 0.0f, 1.0f, 1.0f));
            quad->getOrCreateStateSet()->setTextureAttributeAndModes(0, shadow->getFilterableTexture(i));
            postCamera->addChild(quad); quadY += 0.201f;
        }
    }

    // Optional automation for AI agent / scripted testing: set the view, capture and quit
    osgVerse::applyAgentOptions(viewer.get(), agentOptions);

    // Sun of the vsg issue: 30 deg elevation and 30 deg azimuth by default, while any other
    // scene keeps the near-vertical light this test has always used unless one of the angles is
    // given. --elevation 15 reproduces the issue's "torn shadow terminator" screenshot
    float elevation = 30.0f, azimuth = 30.0f;
    bool hasElevation = arguments.read("--elevation", elevation);
    bool hasAzimuth = arguments.read("--azimuth", azimuth);
    osg::Vec3 sunDirection(0.02f, 0.1f, -1.0f);
    if (vsgScene || hasElevation || hasAzimuth)
    {
        sunDirection = vsgSunDirection(elevation, azimuth);
        std::cout << "Sun: elevation " << elevation << " deg, azimuth " << azimuth << " deg"
                  << std::endl;
    }
    std::cout << "Shadow testing started..." << std::endl;

    float lightX = 0.02f; bool lightD = true, animated = arguments.read("--animated");
    while (!viewer->done())
    {
        osg::Vec3 lightDirection = sunDirection;
        if (animated)
        {
            if (lightD) { if (lightX > 0.8f) lightD = false; else lightX += 0.001f; }
            else { if (lightX < -0.8f) lightD = true; else lightX -= 0.001f; }
            lightDirection = osg::Vec3(lightX, 0.1f, -1.0f);
        }

        if (light0.valid()) light0->setDirection(lightDirection);
        if (shadow.valid() && (useForwardShadow || !light0.valid()))
            shadow->setLightState(osg::Vec3(0.0f, 0.0f, 1.0f), lightDirection,
                                  shadowSettings.maxDistance);
        viewer->frame(); //MicroProfileFlip(NULL);  // see profile at: localhost:1338
    }
    return 0;
}
