#include "OsgVerseRenderer.h"

#include <chrono>

#include <osg/BoundingBox>
#include <osg/ComputeBoundsVisitor>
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

#include <hilog/log.h>

// Explicitly register the plugins the PBR pipeline needs. The OSG/OSG-versed
// plugins are separate shared libraries shipped in the HAP; linking them makes
// USE_OSGPLUGIN call their registration entry points at load time.
USE_OSGPLUGIN(glsl)          // pipeline shaders (deferred/*.glsl, *.module.glsl)
USE_OSGPLUGIN(verse_gltf)    // Sponza.gltf
USE_OSGPLUGIN(verse_image)   // jpg/png/rseq textures and the skybox

#undef LOG_DOMAIN
#undef LOG_TAG
#define LOG_DOMAIN 0x0A11
#define LOG_TAG "osgVerseRender"
#define LOGI(...) ((void)OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG, __VA_ARGS__))
#define LOGW(...) ((void)OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG, __VA_ARGS__))
#define LOGE(...) ((void)OH_LOG_Print(LOG_APP, LOG_ERROR, LOG_DOMAIN, LOG_TAG, __VA_ARGS__))

namespace
{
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
        osgVerse::InitParameters params = osgVerse::defaultInitParameters();
        params.verseBaseDir = assetDir;
        osgVerse::globalInitialize(0, NULL, params);
        osg::setNotifyHandler(new HilogHandler);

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

    /** Build the PBR scene: Sponza + one directional light, following the
        Android/wasm pbr_demo examples. */
    osg::ref_ptr<osg::Group> buildPbrScene(osg::ref_ptr<osgVerse::LightDrawable>& mainLight)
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

        mainLight = new osgVerse::LightDrawable;
        mainLight->setColor(osg::Vec3(3.0f, 3.0f, 2.8f));
        mainLight->setDirection(osg::Vec3(0.02f, 0.1f, -1.0f));
        mainLight->setDirectional(true);
        osg::ref_ptr<osg::Geode> lightGeode = new osg::Geode;
        lightGeode->addDrawable(mainLight.get());
        root->addChild(lightGeode.get());

        return root;
    }
}

OsgVerseRenderer::OsgVerseRenderer()
    : _window(NULL), _width(1), _height(1), _running(false), _surfaceValid(false)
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

    // Pipeline + viewer that renders through it.
    osg::ref_ptr<osgVerse::Pipeline> pipeline = new osgVerse::Pipeline;
    osg::ref_ptr<PipelineViewer> viewer = new PipelineViewer(pipeline.get());
    viewer->setThreadingModel(osgViewer::Viewer::SingleThreaded);

    osg::ref_ptr<osgGA::TrackballManipulator> manipulator = new osgGA::TrackballManipulator;
    manipulator->setAllowThrow(false);
    viewer->setCameraManipulator(manipulator.get());

    {
        std::lock_guard<std::mutex> lock(_mutex);
        _viewer = viewer.get();
    }

    bool pipelineReady = false;
    osg::ref_ptr<osg::Group> sceneRoot;
    osg::ref_ptr<osgVerse::LightDrawable> mainLight;

    while (true)
    {
        void* window = NULL;
        int width = 1, height = 1;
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
                _graphicsContext = NULL;
                continue;
            }
            window = _window;
            width = _width;
            height = _height;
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

            viewer->getCamera()->setGraphicsContext(gc.get());
            viewer->getCamera()->setViewport(0, 0, width, height);
            viewer->getCamera()->setProjectionMatrixAsPerspective(
                30.0f, static_cast<double>(width) / static_cast<double>(height),
                1.0f, 10000.0f);
            viewer->getCamera()->setDrawBuffer(GL_BACK);
            viewer->getCamera()->setReadBuffer(GL_BACK);

            _graphicsContext = gc.get();

            // The deferred pipeline allocates its buffers from the surface
            // size, so (re)build it whenever the graphics context is created.
            osgVerse::GLVersionData* glData =
                osgVerse::queryOpenGLVersion(pipeline.get(), true, gc.get());
            if (!glData)
                LOGW("queryOpenGLVersion returned NULL");

            osgVerse::StandardPipelineParameters params(SHADER_DIR,
                                                         SKYBOX_DIR + "sunset.png");
            params.enablePostEffects = true;
            params.enableAO = true;
            params.shadowNumber = 3;
            params.originWidth = width;
            params.originHeight = height;

            if (!sceneRoot.valid()) sceneRoot = buildPbrScene(mainLight);
            viewer->setSceneData(sceneRoot.get());

            // Place the camera inside the Sponza atrium looking along its long
            // axis, so the first frame shows the classic interior view instead
            // of a distant top-down look at the roof. verse_gltf converts the
            // Y-up glTF into OSG's Z-up, so height is +Z after loading.
            if (manipulator.valid())
            {
                osg::ComputeBoundsVisitor cbv;
                sceneRoot->accept(cbv);
                osg::BoundingBox bb = cbv.getBoundingBox();
                if (bb.valid())
                {
                    osg::Vec3 c = bb.center();
                    float sx = bb.xMax() - bb.xMin();
                    float sy = bb.yMax() - bb.yMin();
                    float sz = bb.zMax() - bb.zMin();
                    osg::Vec3 eye = c, center = c;
                    if (sx >= sy)
                    {
                        eye.x() = bb.xMin() + sx * 0.18f;
                        center.x() = bb.xMax() - sx * 0.18f;
                    }
                    else
                    {
                        eye.y() = bb.yMin() + sy * 0.18f;
                        center.y() = bb.yMax() - sy * 0.18f;
                    }
                    eye.z() = c.z() + sz * 0.18f;
                    center.z() = c.z() + sz * 0.05f;
                    manipulator->setTransformation(eye, center, osg::Vec3(0, 0, 1));
                    manipulator->setHomePosition(eye, center, osg::Vec3(0, 0, 1), false);
                    LOGI("camera eye=(%.1f,%.1f,%.1f) center=(%.1f,%.1f,%.1f)",
                         eye.x(), eye.y(), eye.z(), center.x(), center.y(), center.z());
                }
            }

            if (!osgVerse::setupStandardPipeline(pipeline.get(), viewer.get(), params))
            {
                LOGE("setupStandardPipeline failed");
                pipelineReady = false;
            }
            else
            {
                osgVerse::ShadowModule* shadow = static_cast<osgVerse::ShadowModule*>(
                    pipeline->getModule("Shadow"));
                if (shadow && shadow->getFrustumGeode())
                {
                    osgVerse::Pipeline::setPipelineMask(
                        *shadow->getFrustumGeode(), FORWARD_SCENE_MASK);
                    sceneRoot->addChild(shadow->getFrustumGeode());
                }
                osgVerse::LightModule* light = static_cast<osgVerse::LightModule*>(
                    pipeline->getModule("Light"));
                if (light && mainLight.valid())
                    light->setMainLight(mainLight.get(), "Shadow");
                pipelineReady = true;
                LOGI("Standard pipeline ready");
            }
        }
        else
        {
            osgVerse::GraphicsWindowOHOS* ohosWindow =
                dynamic_cast<osgVerse::GraphicsWindowOHOS*>(_graphicsContext.get());
            if (ohosWindow) ohosWindow->setNativeWindow(window, width, height);
            viewer->getCamera()->setViewport(0, 0, width, height);
            viewer->getCamera()->setProjectionMatrixAsPerspective(
                30.0f, static_cast<double>(width) / static_cast<double>(height),
                1.0f, 10000.0f);
        }

        viewer->frame();
    }

    viewer->setDone(true);
    {
        std::lock_guard<std::mutex> lock(_mutex);
        _graphicsContext = NULL;
        _viewer = NULL;
    }
    LOGI("renderLoop stopped");
}
