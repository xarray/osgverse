#include PREPENDED_HEADER
#include <osg/io_utils>
#include <osg/ComputeBoundsVisitor>
#include <osg/DisplaySettings>
#include <osg/Texture2D>
#include <osg/MatrixTransform>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>
#include <osgDB/SharedStateManager>
#include <osgGA/StateSetManipulator>
#include <osgGA/TrackballManipulator>
#include <osgGA/EventVisitor>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>

#include <pipeline/SkyBox.h>
#include <pipeline/ShaderLibrary.h>
#include <pipeline/Pipeline.h>
#include <pipeline/LightModule.h>
#include <pipeline/ShadowModule.h>
#include <pipeline/VRSImageModule.h>
#include <pipeline/MeshletDrawable.h>
#include <pipeline/Utilities.h>
#include <readerwriter/DatabasePager.h>
#include <readerwriter/Utilities.h>
#include <modeling/GaussianGeometry.h>
#include <animation/TweenAnimation.h>
#include <ui/Utilities.h>
#include <wrappers/Export.h>
#include "viewer_inspector.h"
#include <iostream>
#include <sstream>

#ifdef OSG_LIBRARY_STATIC
USE_OSG_PLUGINS()
USE_VERSE_PLUGINS()
USE_VERSE_WRAPPERS()
#endif

class SetPipelineHandler : public osgGA::GUIEventHandler
{
public:
    SetPipelineHandler(osgVerse::Pipeline* p, osgVerse::LightDrawable* l, bool instancing)
        : _pipeline(p), _mainLight(l), _enableInstancing(instancing) {}

    virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter& aa)
    {
        osgViewer::View* view = static_cast<osgViewer::View*>(&aa);
        switch (ea.getEventType())
        {
        case osgGA::GUIEventAdapter::KEYUP:
            if (ea.getKey() == 'X')
            {
                OSG_NOTICE << "*** Changing to standard pipeline" << std::endl;
                _pipeline->clearStagesFromView(view);

                osgVerse::StandardPipelineParameters params(SHADER_DIR, SKYBOX_DIR + "barcelona.hdr");
                params.enableInstancing = _enableInstancing;
                setupStandardPipeline(_pipeline.get(), view, params);
                if (_pipeline->isInstancingEnabled())
                {
                    osgVerse::InstancingData* inst =
                        osgVerse::InstancingData::instance();
                    inst->setSlots(_pipeline->getInstancingAttributeSlot(0),
                                   _pipeline->getInstancingAttributeSlot(1),
                                   _pipeline->getInstancingAttributeSlot(2));
                }

                osgVerse::LightModule* light = static_cast<osgVerse::LightModule*>(_pipeline->getModule("Light"));
                if (light) light->setMainLight(_mainLight.get(), "Shadow");
            }
            else if (ea.getKey() == 'Z')
            {
                OSG_NOTICE << "*** Changing to fixed pipeline" << std::endl;
                _pipeline->clearStagesFromView(view);
            }
            break;
        }
        return false;
    }

protected:
    osg::observer_ptr<osgVerse::Pipeline> _pipeline;
    osg::observer_ptr<osgVerse::LightDrawable> _mainLight;
    bool _enableInstancing;
};

class MyViewer : public osgViewer::Viewer
{
public:
    MyViewer(osgVerse::Pipeline* p) : osgViewer::Viewer(), _pipeline(p) {}
    osg::ref_ptr<osgVerse::Pipeline> _pipeline;

protected:
    virtual osg::GraphicsOperation* createRenderer(osg::Camera* camera)
    {
        if (_pipeline.valid()) return _pipeline->createRenderer(camera);
        else return osgViewer::Viewer::createRenderer(camera);
    }
};

class DebugEventCallback : public osg::NodeCallback
{
public:
    DebugEventCallback(osgVerse::Pipeline* p, osg::StateSet* ss, osgText::Text* t)
        : _pipeline(p), _stateset(ss), _text(t) { applyStageWindow(0); }

    virtual void operator()(osg::Node* node, osg::NodeVisitor* nv)
    {
        osgGA::EventVisitor* ev = static_cast<osgGA::EventVisitor*>(nv);
        if (!ev) { traverse(node, nv); return; }
        
        osgGA::EventQueue::Events& events = ev->getEvents();
        for (osgGA::EventQueue::Events::iterator itr = events.begin(); itr != events.end(); ++itr)
        {
            osgGA::GUIEventAdapter* ea = dynamic_cast<osgGA::GUIEventAdapter*>(itr->get());
            if (!ea || (ea && ea->getEventType() != osgGA::GUIEventAdapter::RELEASE)) continue;

            float xx = ea->getXnormalized() * 0.5f + 0.5f;
            float yy = ea->getYnormalized() * 0.5f + 0.5f;
            if (xx > 0.2f || yy > 0.2f) continue;

            if (xx < 0.05f) applyStageWindow(_currentStage - 1, 0);
            else if (xx > 0.15f) applyStageWindow(_currentStage + 1, 0);
            else applyStageWindow(_currentStage, _currentOutput + 1);
        }
        traverse(node, nv);
    }

    void applyStageWindow(int stage, int output = 0)
    {
        int numStages = (int)_pipeline->getNumStages();
        if (stage < 0) stage = numStages - 1;
        else if (numStages <= stage) stage = 0;

        osgVerse::Pipeline::Stage* s = _pipeline->getStage(stage);
        int numOutputs = (int)s->outputs.size(), ptr = 0;
        if (output < 0) output = numOutputs - 1;
        else if (numOutputs <= output) output = 0;

        for (std::map<std::string, osg::observer_ptr<osg::Texture>>::iterator
             it = s->outputs.begin(); it != s->outputs.end(); ++it, ++ptr)
        {
            if (ptr != output) continue;
            osgVerse::applyTextureAttributeAndModes(_stateset.get(), 0, it->second.get());
            _text->setText(s->name + "::" + it->first); break;
        }
        _currentStage = stage;
        _currentOutput = output;
    }

protected:
    osg::observer_ptr<osgVerse::Pipeline> _pipeline;
    osg::observer_ptr<osg::StateSet> _stateset;
    osg::observer_ptr<osgText::Text> _text;
    int _currentStage, _currentOutput;
};

void addStagesToHUD(osgVerse::Pipeline* pipeline, osg::Camera* camera)
{
    osgText::Text* text = new osgText::Text;
    text->setPosition(osg::Vec3(0.1f, 0.205f, 0.01f));
    text->setAlignment(osgText::Text::CENTER_BOTTOM);
    text->setCharacterSize(0.01f, 1.0f);
    text->setFont(MISC_DIR + "LXGWFasmartGothic.ttf");

    osg::Geode* textGeode = new osg::Geode;
    textGeode->addDrawable(text);
    camera->addChild(textGeode);

    osg::Node* quad = osgVerse::createScreenQuad(
        osg::Vec3(0.0f, 0.0f, 0.0f), 0.2f, 0.2f, osg::Vec4(0.0f, 0.0f, 1.0f, 1.0f));
    camera->setEventCallback(new DebugEventCallback(pipeline, quad->getOrCreateStateSet(), text));
    camera->addChild(quad);
}

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments(&argc, argv);
    // Parse --agent* before osgDB::readNodeFiles() below, otherwise the option values would
    // be mistaken for scene file names and the viewer would fall back to the default scene.
    osgVerse::AgentOptions agentOptions = osgVerse::parseAgentOptions(arguments);
    int initFlags = osgVerse::DefaultParameters;
    if (arguments.read("--no-tangent")) initFlags &= ~osgVerse::TangentCreation;
    if (arguments.read("--optimize")) initFlags |= osgVerse::ClassicOptimizing;
    bool noSky = arguments.read("--no-sky");  // draw without the skybox / deferred sky
    // --enable-instancing: enable EXT_mesh_gpu_instancing style attributes in the pipeline and
    // let the BIM/Fragments reader merge repeated prototypes into instanced batches
    bool enableInstancing = arguments.read("--enable-instancing");
    // --meshlet: split the input scene into meshlets and render via GL_NV_mesh_shader
    bool enableMeshlet = arguments.read("--meshlet");
    bool meshletConeCull = arguments.read("--meshlet-cone-cull");
    unsigned int meshletMaxVertices = 64, meshletMaxPrimitives = 84;
    arguments.read("--meshlet-max-vertices", meshletMaxVertices);
    arguments.read("--meshlet-max-primitives", meshletMaxPrimitives);
    float homeX = 0.0f, homeY = 0.0f, homeZ = 0.0f, homeRadius = 0.0f;
    bool hasHome = arguments.read("--home", homeX, homeY, homeZ, homeRadius) &&
                   homeRadius > 0.0f;

    osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters(initFlags));
    osg::setNotifyHandler(new osgVerse::ConsoleHandler);
    osgVerse::updateOsgBinaryWrappers();

    osg::Vec3 lightDir(0.02f, 0.1f, -1.0f), lightColor(1.5f, 1.5f, 1.2f);
    arguments.read("--light-dir", lightDir.x(), lightDir.y(), lightDir.z());
    arguments.read("--light-color", lightColor.x(), lightColor.y(), lightColor.z());

    std::string optString, optAll; bool defScene = false, customRender = false;
    std::string otherSceneFile("lz.osg.15,15,1.scale.0,0,-300.trans");
    customRender = arguments.read("--custom") || arguments.read("--3dgs");
    bool pagingStats = arguments.read("--paging-stats");
    bool photoMode = arguments.read("--photogrammetry");
    bool sharedTextures = arguments.read("--shared-textures") || photoMode;
    while (arguments.read("-O", optString)) optAll += optString + " ";
    if (enableInstancing)
    {
        osgVerse::InstancingData* inst = osgVerse::InstancingData::instance();
        inst->setFlag(osgVerse::Instancing_Pipeline);
        if (optAll.find("FragmentsInstancing") == std::string::npos)
            optAll += "FragmentsInstancing=1 ";
        OSG_NOTICE << "[Viewer] GPU instancing enabled" << std::endl;
    }

    osg::ref_ptr<osgDB::Options> options = optAll.empty() ? NULL : new osgDB::Options(optAll);
    if (pagingStats)
    {
        // Let database plugins print per-file download/decode timings
        if (!options) options = new osgDB::Options;
        options->setPluginStringData("PagingStats", "1");
    }
    osg::ref_ptr<osg::Node> scene = osgDB::readNodeFiles(arguments, options.get());
    if (!scene) { scene = osgDB::readNodeFile(BASE_DIR + "/models/Sponza.osgb", options.get()); defScene = true; }
    if (!scene) { OSG_WARN << "Failed to load scene model" << std::endl; return 1; }
    {
        const osg::BoundingSphere& bs = scene->getBound();
        OSG_NOTICE << "[Viewer] Loaded " << (defScene ? "default scene" : "scene") << " ("
                   << scene->className() << "): bound center = " << bs.center()
                   << ", radius = " << bs.radius() << std::endl;
    }

    // Add tangent/bi-normal arrays for normal mapping... now built in defaultInitParameters()
    {
        //osgVerse::TangentSpaceVisitor tsv; scene->accept(tsv);
        //osgVerse::FixedFunctionOptimizer ffo; scene->accept(ffo);
    }

    if (arguments.read("--save"))
    {
        osg::ref_ptr<osgDB::Options> options = new osgDB::Options;
        options->setPluginStringData("TargetFileVersion", "91");  // the first version
        options->setPluginStringData("WriteImageHint", "IncludeFile");
        options->setPluginStringData("UseBASISU", "1");

        // Compress and optimize textures (it may take a while)
        // With opt: CPU memory = 167.5MB, GPU memory = 0.8GB
        // Without : CPU memory = 401.8MB, GPU memory = 2.1GB
        scene = osgDB::readNodeFile(BASE_DIR + "/models/Sponza/Sponza.gltf.125,125,125.scale");
        if (scene.valid())
        {
            osgVerse::TextureOptimizer texOp(true);
            texOp.setGeneratingMipmaps(true); scene->accept(texOp);
            osgDB::writeNodeFile(*scene, "pbr_scene.osgb", options.get());
        }
        return 0;
    }

    // The scene graph
    osg::ref_ptr<osg::MatrixTransform> sceneRoot = new osg::MatrixTransform;
    sceneRoot->setName("PbrSceneRoot"); sceneRoot->addChild(scene.get());
    if (customRender) osgVerse::Pipeline::setPipelineMask(*sceneRoot, CUSTOM_INPUT_MASK);
    // MeshletDrawable writes the GBuffer MRT with its own program; exclude it from the
    // shadow caster pass (which uses the standard shadow shader on MRT-less targets).
    else if (enableMeshlet) osgVerse::Pipeline::setPipelineMask(*sceneRoot, DEFERRED_SCENE_MASK);
    else osgVerse::Pipeline::setPipelineMask(*sceneRoot, DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK);

    osg::ref_ptr<osg::Node> otherSceneRoot = osgDB::readNodeFile(otherSceneFile);
    if (otherSceneRoot.valid())
    {
        //osgVerse::FixedFunctionOptimizer ffo; otherSceneRoot->accept(ffo);  // built in defaultInitParameters()
        osgVerse::Pipeline::setPipelineMask(*otherSceneRoot, CUSTOM_INPUT_MASK);
    }

    osg::ref_ptr<osg::Group> root = new osg::Group;
    if (defScene && otherSceneRoot.valid()) root->addChild(otherSceneRoot.get());
    root->setName("Root"); root->addChild(sceneRoot.get());
    
    // Find animations and play default clips
    std::vector<osgVerse::NodeAnimationPair> animList = osgVerse::obtainAnimations(scene.get());
    for (size_t i = 0; i < animList.size(); ++i) animList[i].second->play("", osgVerse::TweenAnimation::Looping);

    // Main light
    osg::ref_ptr<osgVerse::LightDrawable> light0 = new osgVerse::LightDrawable;
    light0->setColor(lightColor);
    light0->setDirection(lightDir);
    light0->setDirectional(true);

    osg::ref_ptr<osg::Geode> lightGeode = new osg::Geode;
    lightGeode->addDrawable(light0.get());
    root->addChild(lightGeode.get());

    // Create the pipeline
    osgVerse::StandardPipelineParameters params(SHADER_DIR, SKYBOX_DIR + "barcelona.hdr");
#if true
    osg::ref_ptr<osgVerse::Pipeline> pipeline = new osgVerse::Pipeline;
#else  // Set different Context and GLSL version on you own risk
    osg::ref_ptr<osgVerse::Pipeline> pipeline = new osgVerse::Pipeline(100, 330);
#endif

    // Post-HUD display
    osg::ref_ptr<osg::Camera> postCamera = osgVerse::SkyBox::createSkyCamera();
    osgVerse::Pipeline::setPipelineMask(*postCamera, FORWARD_SCENE_MASK);
    if (!customRender) root->addChild(postCamera.get());  // FIXME custom render like 3dgs doesn't create depths at present..

    osg::ref_ptr<osgVerse::SkyBox> skybox = new osgVerse::SkyBox(pipeline.get());
    {
        skybox->setSkyShaders(osgDB::readShaderFile(osg::Shader::VERTEX, SHADER_DIR + "skybox.vert.glsl"),
                              osgDB::readShaderFile(osg::Shader::FRAGMENT, SHADER_DIR + "skybox.frag.glsl"));
        skybox->setEnvironmentMap(params.skyboxMap.get(), false);
        postCamera->addChild(skybox.get());
    }

    // Object inspector: Ctrl + left click picking with a selection box, plus a right-side
    // ImGui panel. Declared before the viewer so that it outlives the viewer handlers.
    osg::ref_ptr<osgVerse::ViewerInspector> inspector;

    // Realize the viewer
    MyViewer viewer(pipeline.get());
    viewer.addEventHandler(new SetPipelineHandler(pipeline.get(), light0.get(), enableInstancing));
    viewer.addEventHandler(new osgViewer::StatsHandler);
    viewer.addEventHandler(new osgViewer::WindowSizeHandler);
    viewer.addEventHandler(new osgGA::StateSetManipulator(viewer.getCamera()->getOrCreateStateSet()));
    viewer.setCameraManipulator(new osgGA::TrackballManipulator);
    viewer.setSceneData(root.get());

    // --home cx cy cz radius: user-defined home view (useful when a dataset has a few
    // stray elements far from the main cluster, which would otherwise inflate the
    // automatic home bound and make the actual model a dot on screen)
    if (hasHome)
    {
        osg::Vec3d center(homeX, homeY, homeZ);
        osg::Vec3d dir(1.0, -1.0, 1.0); dir.normalize();  // ~35 degrees above the horizon
        osg::Vec3d eye = center + dir * (double)(homeRadius * 2.5f);
        osgGA::CameraManipulator* cm = viewer.getCameraManipulator();
        if (cm)
        {
            osg::Vec3d up(0.0, 0.0, 1.0);
            cm->setHomePosition(eye, center, up, false);
            // Apply it right away as well: pipeline viewers render through stage
            // cameras, so leaving it to the first home() call is not reliable
            cm->setByInverseMatrix(osg::Matrixd::lookAt(eye, center, up));
        }
        OSG_NOTICE << "[Viewer] User home: center = " << center
                   << ", radius = " << homeRadius << std::endl;
    }

    float lodScale = photoMode ? 2.5f : 1.0f;
    if (arguments.read("--lod-scale", lodScale) || photoMode)
        viewer.getCamera()->setLODScale(lodScale);
    if (arguments.read("--custom-pager"))
        viewer.setDatabasePager(new osgVerse::DatabasePager(false, true));

    // Paging configuration: the OSG default keeps only 300 PagedLODs resident, so large tiled
    // scenes thrash -- tiles are pruned (0.1s expiry) right after being loaded and re-requested
    // a few frames later, which shows up as objects endlessly popping in/out and a frame rate
    // that keeps dropping as more of the database becomes visible. Allow many more resident
    // tiles; --pager-max-lod / VERSE_PAGER_MAX_LOD can override it.
    {
        osgDB::DatabasePager* pager = viewer.getDatabasePager();
        if (pager)
        {
            // OSG defaults to 2 database threads, which serializes the 0.5-2s database
            // reads measured on oblique-photogrammetry tiles (each tile decodes dozens
            // of shared KTX2 textures). More readers keeps the queue latency low.
            int pagerThreads = photoMode ? 8 : 4;
            const char* threadsEnv = getenv("VERSE_PAGER_THREADS");
            if (threadsEnv && atoi(threadsEnv) > 0) pagerThreads = atoi(threadsEnv);
            arguments.read("--pager-threads", pagerThreads);
            if (pagerThreads > 0)
            {
                pager->setUpThreads((unsigned int)pagerThreads, 1);
                OSG_NOTICE << "[Viewer] Database pager threads = " << pagerThreads
                           << " (+1 HTTP)" << std::endl;
            }

            // 3000 was measured on the 33-dataset BIM scene: enough to keep all visible
            // tiles resident (no prune/reload flicker) without loading the whole database.
            int maxLod = 3000;
            const char* maxLodEnv = getenv("VERSE_PAGER_MAX_LOD");
            if (maxLodEnv && atoi(maxLodEnv) > 0) maxLod = atoi(maxLodEnv);
            arguments.read("--pager-max-lod", maxLod);
            if (maxLod > 0)
            {
                pager->setTargetMaximumNumberOfPageLOD(maxLod);
                OSG_NOTICE << "[Viewer] Database pager target maximum PagedLOD = "
                           << maxLod << std::endl;
            }
            if (sharedTextures)
            {
                /* Share Texture/StateSet objects across tiles so the same database
                   texture is uploaded once instead of once per tile. Textures keep
                   their CPU images (otherwise Texture2D::_image is cleared after
                   apply and the comparison in SharedStateManager can no longer
                   identify them); the decoded image cache keeps this affordable. */
                pager->setUnrefImageDataAfterApplyPolicy(false, false);
                osgDB::Registry::instance()->setSharedStateManager(
                    new osgDB::SharedStateManager);
                OSG_NOTICE << "[Viewer] Shared textures enabled (CPU images retained)"
                           << std::endl;
            }
            else
                pager->setUnrefImageDataAfterApplyPolicy(true, false);
        }
    }

    // If renderer->setGraphicsThreadDoesCull(false), which is used by DrawThreadPerContext & ThreadPerCamera,
    // Shadow will go jigger because the output texture is not sync-ed before lighting...
    // For SingleThreaded & CullDrawThreadPerContext it seems OK
    viewer.setThreadingModel(osgViewer::Viewer::SingleThreaded);

#if false
    // FIXME: is it necessary for debug functions?
    // WGL_CONTEXT_DEBUG_BIT_ARB / GLX_CONTEXT_DEBUG_BIT_ARB = 0x0001
    // WGL_CONTEXT_FORWARD_COMPATIBLE_BIT_ARB / GLX_CONTEXT_FORWARD_COMPATIBLE_BIT_ARB = 0x0002
    int flags = 0x0001 | 0x0002;
    osg::ref_ptr<osg::GraphicsContext> gc = pipeline->createGraphicsContext(1920, 1080, "4.5", NULL, flags);
    viewer.getCamera()->setGraphicsContext(gc.get());
    viewer.getCamera()->setProjectionMatrix(osg::Matrix::perspective(
        30., (double)1920 / (double)1080, 1., 100.));
    viewer.getCamera()->setViewport(new osg::Viewport(0, 0, 1920, 1080));
#endif

    // Always call viewer.setUp*() before setupStandardPipeline()!
    // NVIDIA Image Scaling (see StandardPipelineParameters::upscaling): 1 keeps the resolution
    // and only sharpens, 2 renders the pipeline at half resolution and upscales it back. It is
    // implemented with compute shaders, so a GL 4.3+ context has to be requested before the
    // window is created; the GL2 build also needs its compatibility profile for the
    // fixed-function states it still uses
    int upscaling = 0; arguments.read("--upscaling", upscaling);
    bool enableVRS = arguments.read("--vrs");
    std::string vrsImageFile; arguments.read("--vrs-image", vrsImageFile);
    if (upscaling > 0 || enableMeshlet)
    {
        osg::DisplaySettings* ds = osg::DisplaySettings::instance();
        // GL_NV_mesh_shader requires desktop GL 4.5; NIS compute requires GL 4.3
        ds->setGLContextVersion(enableMeshlet ? "4.5" : "4.3");
#if !defined(OSG_GL3_AVAILABLE)
        ds->setGLContextProfileMask(0x00000002);  // GLX_CONTEXT_COMPATIBILITY_PROFILE_BIT_ARB
#endif
    }

    int screenNo = 0; arguments.read("--screen", screenNo);
    viewer.setUpViewOnSingleScreen(screenNo);
    viewer.setRealizeOperation(new osgVerse::RealizeOperation(false));

    // Setup the pipeline
#if true
    // Query the hardware capability limits once, before the effect set is chosen. The result is
    // cached on the pipeline, so setupStandardPipeline() below reuses it: this adds no extra GL
    // query (and runs no rendering stress test) compared with the normal startup path.
    osgVerse::GLVersionData* glData = pipeline->getVersionData();
    if (!glData) glData = osgVerse::queryOpenGLVersion(pipeline.get(), false, NULL);

    // Variable Rate Shading: --vrs enables a default foveated rate image (center 1x1,
    // periphery 4x4/no invocations), --vrs-image <file> overrides it with a user rate image
    if (enableVRS)
    {
        if (glData && !glData->vrsSupported)
        {
            OSG_WARN << "[Viewer] --vrs ignored: GL_NV_shading_rate_image is not supported "
                     << "by this GPU/driver (requires NVIDIA Turing+ with desktop GL 4.5)"
                     << std::endl;
            enableVRS = false;
        }
        else
        {
            if (!vrsImageFile.empty())
            {
                params.vrsRateImage = osgVerse::VRSImageModule::loadRateImage(vrsImageFile);
                if (!params.vrsRateImage.valid())
                {
                    OSG_WARN << "[Viewer] --vrs-image failed to load " << vrsImageFile
                             << "; using the default foveated rate image" << std::endl;
                }
            }
            params.enableVRS = true;
        }
    }

    // Meshlet split: convert triangle geometries in place to MeshletDrawable so they are
    // rendered through GL_NV_mesh_shader task/mesh shaders while staying in the standard
    // GBuffer stage. Unsupported hardware keeps the original scene untouched.
    if (enableMeshlet)
    {
        if (glData && !glData->meshShaderSupported)
        {
            OSG_WARN << "[Viewer] --meshlet ignored: GL_NV_mesh_shader is not supported "
                     << "by this GPU/driver (requires NVIDIA Turing+ with desktop GL 4.5)"
                     << std::endl;
            enableMeshlet = false;
        }
        else
        {
            osgVerse::MeshletConversionStats stats = osgVerse::convertSceneToMeshlets(
                scene.get(), meshletMaxVertices, meshletMaxPrimitives, meshletConeCull);
            OSG_NOTICE << "[Viewer] --meshlet: converted " << stats.convertedDrawables
                       << " drawables into " << stats.totalMeshlets << " meshlets ("
                       << stats.totalTriangles << " triangles, skipped "
                       << stats.skippedDrawables << "); vertex normals and base color are "
                       << "shaded directly (textures are not sampled by the mesh shader)"
                       << std::endl;
            if (stats.convertedDrawables == 0)
                enableMeshlet = false;
        }
    }

    if (arguments.read("--msaa-4x")) params.coverageSamples = osgVerse::Pipeline::COVERAGE_SAMPLES_4X;
    else if (arguments.read("--msaa-16x")) params.coverageSamples = osgVerse::Pipeline::COVERAGE_SAMPLES_16X;
    params.enablePostEffects = true; params.enableAO = true; params.enableUserInput = true;
    params.addUserInputStage("Forward", CUSTOM_INPUT_MASK,
                             osgVerse::StandardPipelineParameters::BEFORE_FINAL_STAGE);
    
    {
        osgVerse::InstancingData* inst = osgVerse::InstancingData::get();
        params.enableInstancing = inst && inst->isEnabled();
    }
    if (arguments.read("--no-ssao")) params.enableAO = false;
    if (arguments.read("--no-ssgi")) params.enableGI = false;
    if (arguments.read("--no-posteffects")) params.enablePostEffects = false;
    if (photoMode || arguments.read("--no-bloom")) params.enableBloom = false;
    if (photoMode || arguments.read("--no-exposure")) params.enableExposure = false;

    bool noShadows = arguments.read("--no-shadows");
    if (photoMode || noShadows) params.shadowNumber = 0;
    if (arguments.read("--debug-shadow")) params.debugShadowCombination = true;
    if (arguments.read("--taa-jitter")) params.taaJitter = true;
    // Penumbra radius of the shadow in world units: wider is softer and much less prone to
    // edge crawling while the camera moves (0 = the hard-edged legacy kernel)
    float shadowBlur = 0.0f;
    arguments.read("--shadow-blur", shadowBlur);
    if (shadowBlur > 0.0f) params.shadowFilterSize = shadowBlur;

    // Temporal anti-aliasing is opt-in: it is disabled by default, and once requested it is
    // enforced regardless of the detected device performance (the user accepts the cost).
    // Without it the pipeline falls back to FXAA
    if (arguments.read("--taa")) { params.enableTAA = true; params.useDeferredSky = true; }
    if (arguments.read("--no-taa")) params.enableTAA = false;
    if (noSky) params.useDeferredSky = false;  // --no-sky: no deferred sky either
    params.upscaling = upscaling;

    // Automatic effect degradation for low-end hardware. The score comes from the capability
    // limits queried above (no benchmark, no startup delay). Devices below 60 (tier 0) cannot
    // sustain the full deferred chain, so start with the expensive screen-space GI/AO and the
    // bloom chain disabled and a single low-resolution shadow cascade. --force-all-fx opts out
    // and keeps every effect exactly as requested by the switches above.
    bool forceAllFx = arguments.read("--force-all-fx");
    int perfScore = glData ? glData->score() : -1;
    int perfTier = glData ? glData->performanceTier() : 0;
    if (forceAllFx)
    {
        OSG_NOTICE << "[Viewer] --force-all-fx: automatic effect degradation disabled";
        if (glData) OSG_NOTICE << " (hardware score " << perfScore << "/100)";
        OSG_NOTICE << std::endl;
    }
    else if (glData && perfScore < 60)
    {
        bool hadAO = params.enableAO, hadGI = params.enableGI, hadBloom = params.enableBloom;
        int oldShadows = params.shadowNumber, oldShadowRes = params.shadowResolution;
        params.enableAO = false; params.enableGI = false; params.enableBloom = false;
        if (params.shadowNumber > 1) params.shadowNumber = 1;
        if (params.shadowResolution > 2048) params.shadowResolution = 2048;

        OSG_WARN << "[Viewer] Hardware score " << perfScore << "/100 (tier " << perfTier
                 << ": " << osgVerse::GLVersionData::performanceTierName(perfTier)
                 << ") is below 60: auto-degrading effects at startup -- SSAO "
                 << (hadAO ? "on->off" : "already off") << ", SSGI "
                 << (hadGI ? "on->off" : "already off") << ", bloom "
                 << (hadBloom ? "on->off" : "already off") << ", shadow cascades "
                 << oldShadows << "->" << params.shadowNumber << ", shadow resolution "
                 << oldShadowRes << "->" << params.shadowResolution << ". "
                 << "Pass --force-all-fx to keep all effects." << std::endl;
    }
    else if (glData)
    {
        OSG_NOTICE << "[Viewer] Hardware score " << perfScore << "/100 (tier " << perfTier
                   << "): no automatic effect degradation applied" << std::endl;
    }

    setupStandardPipeline(pipeline.get(), &viewer, params);
    if (pipeline->isInstancingEnabled())
    {
        osgVerse::InstancingData* inst = osgVerse::InstancingData::instance();
        inst->setSlots(pipeline->getInstancingAttributeSlot(0),
                       pipeline->getInstancingAttributeSlot(1),
                       pipeline->getInstancingAttributeSlot(2));
    }

    // --no-sky removes the explicitly drawn skybox camera (the deferred sky, used by
    // TAA, is already disabled above), so only the clear color / scene remains
    if (noSky)
    {
        postCamera->removeChild(skybox.get());
        OSG_NOTICE << "[Viewer] Skybox disabled by --no-sky" << std::endl;
    }

    // The sky box is drawn by its own camera after the deferred stages, so it is not part of
    // the input of TAA: its pixels would be composited on top of the resolved color without
    // any temporal accumulation, while the objects in front of it are still accumulated, and
    // the silhouette against the sky would keep flickering with the projection jitter. It is
    // therefore removed when TAA is really enabled (or its deferred sky pass was created;
    // otherwise FXAA and the sky box are both kept)
    if (pipeline->getDeferredCallback() &&
        (pipeline->getDeferredCallback()->isJitterEnabled() ||
         pipeline->getStage("DeferredSky") != NULL))
    {
        OSG_NOTICE << "[Viewer] Sky box is rendered in deferred pass when TAA is enabled." << std::endl;
        postCamera->removeChild(skybox.get());
    }
#else
    std::ifstream ppConfig(SHADER_DIR "/standard_pipeline.json");
    pipeline->load(ppConfig, &viewer);
#endif

    if (arguments.read("--gbuffer-variant-test"))
    {   // How to inherit and set custom GBuffer shaders to specified object
        osg::ref_ptr<osgVerse::ScriptableProgram> gbufferProg = static_cast<osgVerse::ScriptableProgram*>(
            pipeline->getStage("GBuffer")->getProgram()->clone(osg::CopyOp::DEEP_COPY_ALL));
        gbufferProg->setName("Custom_GBuffer_PROGRAM");
        gbufferProg->addSegment(osg::Shader::FRAGMENT, 1, "diffuse.rgb = vec3(1.0, 0.0, 0.0);");
        scene->getOrCreateStateSet()->setAttribute(gbufferProg.get(), osg::StateAttribute::ON);
    }

    osg::Vec3 bkColor(0.2f, 0.2f, 0.4f);
    if (arguments.read("--background-color", bkColor[0], bkColor[1], bkColor[2]))
    {   // How to use clear color instead of skybox...
        postCamera->removeChild(skybox.get());
        pipeline->getStage("GBuffer")->camera->setClearColor(osg::Vec4(bkColor, 1.0f));
    }

    // Post pipeline settings
    osgVerse::ShadowModule* shadow = static_cast<osgVerse::ShadowModule*>(pipeline->getModule("Shadow"));
    if (shadow && shadow->getFrustumGeode())
    {
        osgVerse::Pipeline::setPipelineMask(*shadow->getFrustumGeode(), FORWARD_SCENE_MASK);
        root->addChild(shadow->getFrustumGeode());
    }

    osgVerse::LightModule* light = static_cast<osgVerse::LightModule*>(pipeline->getModule("Light"));
    if (light) light->setMainLight(light0.get(), "Shadow");

    // Object inspector (Ctrl + left click picking + right-side ImGui panel)
    inspector = new osgVerse::ViewerInspector(
        &viewer, pipeline.get(), root.get(), sceneRoot.get());
    inspector->apply();

    if (arguments.read("--display-variant-test"))
    {   // How to add custom code to ScriptableProgram
        osgVerse::ScriptableProgram* display = pipeline->getStage("Final")->getProgram();
        if (display) display->addSegment(osg::Shader::FRAGMENT, 0,
                                         "if (gl_FragCoord.x < 960.0) fragData = vec4(depthValue);");
    }

    if (arguments.read("--debug-window"))
    {
        osg::ref_ptr<osg::Camera> debugCamera = new osg::Camera;
        debugCamera->setClearMask(GL_DEPTH_BUFFER_BIT);
        debugCamera->setReferenceFrame(osg::Transform::ABSOLUTE_RF);
        debugCamera->setProjectionMatrix(osg::Matrix::ortho2D(0.0, 1.0, 0.0, 1.0));
        debugCamera->setViewMatrix(osg::Matrix::identity());
        debugCamera->setRenderOrder(osg::Camera::POST_RENDER, 10001);
        debugCamera->setComputeNearFarMode(osg::Camera::DO_NOT_COMPUTE_NEAR_FAR);
        osgVerse::Pipeline::setPipelineMask(*debugCamera, FORWARD_SCENE_MASK);

        addStagesToHUD(pipeline.get(), debugCamera.get());
        root->addChild(debugCamera.get());

        postCamera->setName("PostSkyCamera");
        debugCamera->setName("DebugCamera");
    }

    // Start the main loop
    //osgVerse::ScreenSnapshotCallback* capturer = new osgVerse::ScreenSnapshotCallback;
    //pipeline->getForwardCamera()->setFinalDrawCallback(capturer);
    osgVerse::applyAgentOptions(&viewer, agentOptions);
    while (!viewer.done())
    {
        viewer.frame();
    }
    // Non-zero when an --agent run failed to capture what it asked for (ctest/CI visible)
    return osgVerse::getAgentExitCode();
}
