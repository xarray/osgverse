#include "OsgVerseRenderer.h"

#include <chrono>

#include <osg/Geode>
#include <osg/Group>
#include <osg/MatrixTransform>
#include <osgDB/ReadFile>
#include <osgGA/TrackballManipulator>
#include <osgViewer/GraphicsWindow>
#include <osgViewer/Viewer>

#include <osgVerse/readerwriter/GraphicsWindowOHOS.h>

#include <osgVerse/pipeline/Global.h>
#include <osgVerse/pipeline/LightModule.h>
#include <osgVerse/pipeline/Pipeline.h>
#include <osgVerse/pipeline/ShaderLibrary.h>
#include <osgVerse/pipeline/ShadowModule.h>
#include <osgVerse/pipeline/Utilities.h>
#include <osgVerse/readerwriter/Utilities.h>   // defaultInitParameters
#include <wrappers/Export.h>

#include "wasm/shared/DemoCommon.h"
#include "wasm/shared/EarthScene.h"
#include "wasm/shared/GaussianScene.h"

#include <hilog/log.h>

// Explicitly register the plugins used by the three demos, matching
// android/main/src/main.cpp. They are separate shared libraries shipped in the
// HAP; linking them makes USE_OSGPLUGIN call their registration entry points at
// load time.
USE_OSGPLUGIN(glsl)          // pipeline shaders (deferred/*.glsl, gaussian_splatting and others)
USE_OSGPLUGIN(osg)           // .osg/.osgt legacy formats
USE_OSGPLUGIN(osg2)          // .osgb binary scenes used by the Earth demo
USE_OSGPLUGIN(verse_gltf)    // the Sponza scene
USE_OSGPLUGIN(verse_image)   // jpg/png images used by the scenes, the skybox and OGC tiles
USE_OSGPLUGIN(verse_3dgs)    // the Gaussian Splatting scene
USE_OSGPLUGIN(verse_ogc)     // NASA GIBS WMTS globe
USE_OSGPLUGIN(verse_tiles)   // local ContextCapture OSGB tiles
USE_OSGPLUGIN(verse_ktx)     // KTX textures
USE_OSGPLUGIN(verse_web)     // downloading OGC tiles over http(s)
USE_SERIALIZER_WRAPPER_LIBRARY(osg)
USE_SERIALIZER_WRAPPER_LIBRARY(osgSim)
USE_SERIALIZER_WRAPPER_LIBRARY(osgTerrain)
USE_SERIALIZER_WRAPPER_LIBRARY(osgText)
USE_VERSE_WRAPPERS()

#undef LOG_DOMAIN
#undef LOG_TAG
#define LOG_DOMAIN 0x0A11
#define LOG_TAG "osgVerseRender"
#define LOGI(...) ((void)OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG, __VA_ARGS__))
#define LOGW(...) ((void)OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG, __VA_ARGS__))
#define LOGE(...) ((void)OH_LOG_Print(LOG_APP, LOG_ERROR, LOG_DOMAIN, LOG_TAG, __VA_ARGS__))

namespace
{
    const int DEMO_PBR = 0, DEMO_EARTH = 1, DEMO_GAUSSIAN = 2;

    const char* demoName(int index)
    {
        switch (index)
        {
        case DEMO_EARTH: return "Earth + OSGB";
        case DEMO_GAUSSIAN: return "Gaussian Splatting";
        default: return "PBR + Deferred";
        }
    }

    /** A viewer whose cameras are rendered by the osgVerse Pipeline instead of
        osgViewer's default Renderer. This is what activates the deferred PBR
        stages; without it setupStandardPipeline() has no effect. */
    class PipelineViewer : public osgViewer::Viewer
    {
    public:
        explicit PipelineViewer(osgVerse::Pipeline* p) : _pipeline(p) {}
        osg::ref_ptr<osgVerse::Pipeline> _pipeline;

    protected:
        virtual osg::GraphicsOperation* createRenderer(osg::Camera* camera)
        {
            if (_pipeline.valid()) return _pipeline->createRenderer(camera);
            return osgViewer::Viewer::createRenderer(camera);
        }
    };

    /** Route OSG notices/warnings into hilog so shader compilation and pipeline
        initialization problems are visible in `hilog -x | grep osgVerse`. */
    class HilogHandler : public osgVerse::ConsoleHandler
    {
    public:
        virtual void notifyLevel0(osg::NotifySeverity, const std::string& m)
        { OH_LOG_Print(LOG_APP, LOG_ERROR, LOG_DOMAIN, LOG_TAG, "%{public}s", m.c_str()); }
        virtual void notifyLevel1(osg::NotifySeverity, const std::string& m)
        { OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG, "%{public}s", m.c_str()); }
        virtual void notifyLevel2(osg::NotifySeverity, const std::string& m)
        { OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG, "%{public}s", m.c_str()); }
        virtual void notifyLevel3(osg::NotifySeverity, const std::string& m)
        { OH_LOG_Print(LOG_APP, LOG_DEBUG, LOG_DOMAIN, LOG_TAG, "%{public}s", m.c_str()); }
    };

    /** osgVerse's globalInitialize() only special-cases WASM/Android/iOS. Under
        VERSE_OHOS it takes the desktop branch, which resets BASE_DIR via
        refreshGlobalDirectories("..") and skips the png/hdr -> verse_image
        aliases. Fix those here so the extracted sandbox assets are actually
        used. The "OHOS" windowing system is left intact because the desktop WSI
        pruning only runs when SDL/GLFW are present (neither is on OHOS). */
    void initializeForOHOS(const std::string& assetDir)
    {
        static bool initialized = false;
        if (!initialized)
        {
            osgVerse::InitParameters params = osgVerse::defaultInitParameters();
            params.verseBaseDir = assetDir;
            osgVerse::globalInitialize(0, NULL, params);
            osg::setNotifyHandler(new HilogHandler);
            initialized = true;
        }

        // Re-apply the directories for the VERSE_OHOS platform.
        BASE_DIR = assetDir;
        SHADER_DIR = BASE_DIR + "/shaders/";
        SKYBOX_DIR = BASE_DIR + "/skyboxes/";
        MISC_DIR = BASE_DIR + "/misc/";
        osgVerse::ShaderLibrary::instance()->refreshModules(SHADER_DIR);

        osgDB::Registry* reg = osgDB::Registry::instance();
        reg->addFileExtensionAlias("png", "verse_image");
        reg->addFileExtensionAlias("psd", "verse_image");
        reg->addFileExtensionAlias("hdr", "verse_image");

        LOGI("BASE_DIR=%{public}s SHADER_DIR=%{public}s",
             BASE_DIR.c_str(), SHADER_DIR.c_str());
    }

    /** Attach the shared GraphicsWindowOHOS to a viewer's camera, matching
        attachCamera() in android/main/src/main.cpp. */
    void attachCamera(osgViewer::Viewer* viewer, osg::GraphicsContext* gc,
                      int width, int height)
    {
        viewer->getCamera()->setGraphicsContext(gc);
        viewer->getCamera()->setViewport(0, 0, width, height);
        viewer->getCamera()->setDrawBuffer(GL_BACK);
        viewer->getCamera()->setReadBuffer(GL_BACK);
        // Use the real drawing area aspect instead of DisplaySettings' fixed
        // landscape ratio, which would squash the image on a portrait phone.
        viewer->getCamera()->setProjectionMatrixAsPerspective(
            30.0f, static_cast<double>(width) / static_cast<double>(height),
            1.0f, 10000.0f);
    }

    /** Build the PBR + Deferred scene: Sponza + one directional light and the
        Standard Deferred pipeline, following the Android/wasm pbr_demo. */
    osg::ref_ptr<osgViewer::Viewer> buildPbrDemo(osg::GraphicsContext* gc,
                                                  int width, int height)
    {
        osg::ref_ptr<osg::Node> scene =
            osgDB::readNodeFile(BASE_DIR + "/models/Sponza/Sponza.gltf");
        if (!scene.valid())
            LOGW("Failed to load Sponza: %{public}s",
                 (BASE_DIR + "/models/Sponza/Sponza.gltf").c_str());

        osg::ref_ptr<osg::MatrixTransform> sceneRoot = new osg::MatrixTransform;
        if (scene.valid()) sceneRoot->addChild(scene.get());
        sceneRoot->setName("PbrSceneRoot");
        osgVerse::Pipeline::setPipelineMask(
            *sceneRoot, DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK);

        osg::ref_ptr<osg::Group> root = new osg::Group;
        root->addChild(sceneRoot.get());

        osg::ref_ptr<osgVerse::LightDrawable> mainLight = new osgVerse::LightDrawable;
        mainLight->setColor(osg::Vec3(3.0f, 3.0f, 2.8f));
        mainLight->setDirection(osg::Vec3(0.02f, 0.1f, -1.0f));
        mainLight->setDirectional(true);
        osg::ref_ptr<osg::Geode> lightGeode = new osg::Geode;
        lightGeode->addDrawable(mainLight.get());
        root->addChild(lightGeode.get());

        osg::ref_ptr<osgVerse::Pipeline> pipeline = new osgVerse::Pipeline;
        osg::ref_ptr<PipelineViewer> viewer = new PipelineViewer(pipeline.get());
        viewer->setThreadingModel(osgViewer::Viewer::SingleThreaded);
        osg::ref_ptr<osgGA::TrackballManipulator> manipulator =
            new osgGA::TrackballManipulator;
        manipulator->setAllowThrow(false);
        viewer->setCameraManipulator(manipulator.get());
        viewer->setSceneData(root.get());
        attachCamera(viewer.get(), gc, width, height);

        osgVerse::GLVersionData* glData =
            osgVerse::queryOpenGLVersion(pipeline.get(), true, gc);
        if (!glData) LOGW("queryOpenGLVersion returned NULL");

        osgVerse::StandardPipelineParameters params(SHADER_DIR,
                                                     SKYBOX_DIR + "sunset.png");
        params.enablePostEffects = true;
        params.enableAO = true;
        params.shadowNumber = 3;
        params.originWidth = width;
        params.originHeight = height;

        if (!osgVerse::setupStandardPipeline(pipeline.get(), viewer.get(), params))
        {
            LOGE("setupStandardPipeline failed");
            return NULL;
        }

        osgVerse::ShadowModule* shadow = static_cast<osgVerse::ShadowModule*>(
            pipeline->getModule("Shadow"));
        if (shadow && shadow->getFrustumGeode())
        {
            osgVerse::Pipeline::setPipelineMask(
                *shadow->getFrustumGeode(), FORWARD_SCENE_MASK);
            root->addChild(shadow->getFrustumGeode());
        }
        osgVerse::LightModule* light = static_cast<osgVerse::LightModule*>(
            pipeline->getModule("Light"));
        if (light && mainLight.valid())
            light->setMainLight(mainLight.get(), "Shadow");

        LOGI("Standard pipeline ready");
        return viewer.get();
    }

    /** Build the Earth + OSGB scene from the shared wasm/shared/EarthScene.h. */
    osg::ref_ptr<osgViewer::Viewer> buildEarthDemo(osg::GraphicsContext* gc,
                                                    int width, int height)
    {
        osg::ref_ptr<osgViewer::Viewer> viewer = new osgViewer::Viewer;
        wasm_demo::EarthScene scene =
            wasm_demo::setupEarthScene(viewer.get(), "", "EarthOHOS");
        if (!scene.ok)
        {
            LOGE("Failed to set up Earth + OSGB scene");
            return NULL;
        }
        attachCamera(viewer.get(), gc, width, height);
        viewer->home();
        return viewer.get();
    }

    /** Build the Gaussian Splatting scene from the shared wasm/shared/GaussianScene.h. */
    osg::ref_ptr<osgViewer::Viewer> buildGaussianDemo(osg::GraphicsContext* gc,
                                                       int width, int height)
    {
        osg::ref_ptr<osgViewer::Viewer> viewer = new osgViewer::Viewer;
        if (!wasm_demo::setupGaussianScene(viewer.get(), "GaussianOHOS"))
        {
            LOGE("Failed to set up Gaussian Splatting scene");
            return NULL;
        }
        attachCamera(viewer.get(), gc, width, height);
        viewer->home();
        return viewer.get();
    }
}

OsgVerseRenderer::OsgVerseRenderer()
    : _window(NULL), _width(1), _height(1), _demoIndex(DEMO_PBR),
      _running(false), _surfaceValid(false), _appliedDemoIndex(-1)
{
}

OsgVerseRenderer::~OsgVerseRenderer()
{
    surfaceDestroyed();
}

OsgVerseRenderer* OsgVerseRenderer::instance()
{
    static OsgVerseRenderer* s_instance = new OsgVerseRenderer;
    return s_instance;
}

void OsgVerseRenderer::setAssetDir(const std::string& dir)
{
    {
        std::lock_guard<std::mutex> lock(_mutex);
        if (_assetDir == dir) return;
        _assetDir = dir;
        LOGI("setAssetDir %{public}s", dir.c_str());
    }
    _cv.notify_all();
}

void OsgVerseRenderer::selectDemo(int index)
{
    if (index < DEMO_PBR || index > DEMO_GAUSSIAN) index = DEMO_PBR;
    {
        std::lock_guard<std::mutex> lock(_mutex);
        if (_demoIndex == index) return;
        _demoIndex = index;
        LOGI("selectDemo %d (%{public}s)", index, demoName(index));
    }
    _cv.notify_all();
}

void OsgVerseRenderer::setSurface(void* window, int width, int height)
{
    {
        std::lock_guard<std::mutex> lock(_mutex);
        _window = window;
        if (width > 0) _width = width;
        if (height > 0) _height = height;
        _surfaceValid = (window != NULL);
        if (!_running)
        {
            _running = true;
            if (_thread.joinable()) _thread.join();
            _thread = std::thread(&OsgVerseRenderer::renderLoop, this);
        }
    }
    _cv.notify_all();
}

void OsgVerseRenderer::surfaceDestroyed()
{
    {
        std::lock_guard<std::mutex> lock(_mutex);
        if (!_running) return;
        _running = false;
        _surfaceValid = false;
        _window = NULL;
    }
    _cv.notify_all();
    if (_thread.joinable()) _thread.join();
}

void OsgVerseRenderer::onTouch(int action, float x, float y)
{
    std::lock_guard<std::mutex> lock(_mutex);
    osgViewer::Viewer* viewer = _viewer.get();
    osgViewer::GraphicsWindow* gw =
        dynamic_cast<osgViewer::GraphicsWindow*>(_graphicsContext.get());
    if (!viewer || !gw) return;

    osgGA::EventQueue* queue = gw->getEventQueue();
    if (!queue) return;
    switch (action)
    {
    case 0: queue->mouseButtonPress(x, y, osgGA::GUIEventAdapter::LEFT_MOUSE_BUTTON); break;
    case 1: queue->mouseButtonRelease(x, y, osgGA::GUIEventAdapter::LEFT_MOUSE_BUTTON); break;
    case 2: queue->mouseMotion(x, y); break;
    case 3: queue->mouseButtonRelease(x, y, osgGA::GUIEventAdapter::LEFT_MOUSE_BUTTON); break;
    default: break;
    }
}

void OsgVerseRenderer::renderLoop()
{
    // Everything below runs on the render thread that owns the EGL context.
    LOGI("renderLoop started");

    // Wait until ArkTS has extracted the assets and provided the directory.
    std::string assetDir;
    {
        std::unique_lock<std::mutex> lock(_mutex);
        _cv.wait_for(lock, std::chrono::seconds(120), [this]() {
            return !_running || !_assetDir.empty();
        });
        assetDir = _assetDir;
    }
    if (assetDir.empty())
    {
        LOGW("no asset directory was provided; aborting render loop");
        return;
    }

    initializeForOHOS(assetDir);

    osg::ref_ptr<osgViewer::Viewer> viewer;
    while (true)
    {
        void* window = NULL;
        int width = 1, height = 1;
        int demo = DEMO_PBR;
        bool running = false;
        {
            std::unique_lock<std::mutex> lock(_mutex);
            _cv.wait_for(lock, std::chrono::milliseconds(16), [this]() {
                return !_running || !_surfaceValid || _window != NULL;
            });
            running = _running;
            if (!running) break;
            if (!_surfaceValid || _window == NULL)
            {
                if (viewer.valid()) viewer->setDone(true);
                viewer = NULL;
                {
                    std::lock_guard<std::mutex> lock(_mutex);
                    _graphicsContext = NULL;
                    _viewer = NULL;
                }
                _appliedDemoIndex = -1;
                continue;
            }
            window = _window;
            width = _width;
            height = _height;
            demo = _demoIndex;
        }

        if (!_graphicsContext.valid())
        {
            osg::ref_ptr<osg::GraphicsContext::Traits> traits =
                new osg::GraphicsContext::Traits;
            traits->x = 0; traits->y = 0;
            traits->width = width; traits->height = height;
            traits->alpha = 8; traits->depth = 24; traits->stencil = 8;
            traits->windowDecoration = false;
            traits->doubleBuffer = true;
            traits->windowingSystemPreference = "OHOS";

            osg::ref_ptr<osgVerse::GraphicsWindowOHOS::WindowData> wd =
                new osgVerse::GraphicsWindowOHOS::WindowData;
            wd->nativeWindow = window;
            wd->width = width; wd->height = height;
            wd->majorVersion = 3; wd->minorVersion = 0;
            traits->inheritedWindowData = wd.get();

            osg::ref_ptr<osg::GraphicsContext> gc =
                osg::GraphicsContext::createGraphicsContext(traits.get());
            if (!gc.valid() || !gc->realize())
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                continue;
            }
            LOGI("GraphicsContext realized %dx%d", width, height);
            {
                std::lock_guard<std::mutex> lock(_mutex);
                _graphicsContext = gc.get();
            }
            _appliedDemoIndex = -1;
        }
        else
        {
            osgVerse::GraphicsWindowOHOS* ohosWindow =
                dynamic_cast<osgVerse::GraphicsWindowOHOS*>(_graphicsContext.get());
            if (ohosWindow) ohosWindow->setNativeWindow(window, width, height);
            if (viewer.valid())
            {
                viewer->getCamera()->setViewport(0, 0, width, height);
                viewer->getCamera()->setProjectionMatrixAsPerspective(
                    30.0f, static_cast<double>(width) / static_cast<double>(height),
                    1.0f, 10000.0f);
            }
        }

        if (!viewer.valid() || _appliedDemoIndex != demo)
        {
            if (viewer.valid()) viewer->setDone(true);
            viewer = NULL;
            {
                std::lock_guard<std::mutex> lock(_mutex);
                _viewer = NULL;
            }
            LOGI("building demo %d (%{public}s)", demo, demoName(demo));
            if (demo == DEMO_EARTH)
                viewer = buildEarthDemo(_graphicsContext.get(), width, height);
            else if (demo == DEMO_GAUSSIAN)
                viewer = buildGaussianDemo(_graphicsContext.get(), width, height);
            else
                viewer = buildPbrDemo(_graphicsContext.get(), width, height);
            _appliedDemoIndex = demo;
            if (!viewer.valid())
            {
                LOGE("failed to build demo %d (%{public}s)", demo, demoName(demo));
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                continue;
            }
            {
                std::lock_guard<std::mutex> lock(_mutex);
                _viewer = viewer.get();
            }
        }

        viewer->frame();
    }

    if (viewer.valid()) viewer->setDone(true);
    {
        std::lock_guard<std::mutex> lock(_mutex);
        _graphicsContext = NULL;
        _viewer = NULL;
    }
    LOGI("renderLoop stopped");
}
