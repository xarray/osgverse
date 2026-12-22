#include "OsgVerseRenderer.h"

#include <chrono>
#include <cmath>

#include <osg/ArgumentParser>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/MatrixTransform>
#include <osg/NodeCallback>
#include <osg/Point>
#include <osg/ShapeDrawable>
#include <osg/StateAttribute>
#include <osgGA/TrackballManipulator>
#include <osgViewer/GraphicsWindow>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>

#include <osgVerse/readerwriter/GraphicsWindowOHOS.h>

namespace
{
    /** Simple animation callback rotating the model around the Y axis. */
    struct SpinCallback : public osg::NodeCallback
    {
        explicit SpinCallback(float speed) : _speed(speed) {}
        virtual void operator()(osg::Node* node, osg::NodeVisitor* nv)
        {
            osg::MatrixTransform* transform = dynamic_cast<osg::MatrixTransform*>(node);
            if (transform && nv)
            {
                double t = nv->getFrameStamp()
                    ? nv->getFrameStamp()->getSimulationTime() : 0.0;
                transform->setMatrix(osg::Matrix::rotate(
                    osg::inDegrees(static_cast<float>(t) * _speed), 0.0f, 1.0f, 0.0f));
            }
            traverse(node, nv);
        }
        float _speed;
    };

    osg::ref_ptr<osg::Geode> makeCube()
    {
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        osg::ref_ptr<osg::Box> box = new osg::Box(osg::Vec3(0.0f, 0.0f, 0.0f), 2.0f);
        osg::ref_ptr<osg::ShapeDrawable> drawable = new osg::ShapeDrawable(box.get());
        drawable->setColor(osg::Vec4(0.25f, 0.65f, 0.95f, 1.0f));
        geode->addDrawable(drawable.get());
        return geode;
    }

    osg::ref_ptr<osg::Geode> makeSphere()
    {
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        osg::ref_ptr<osg::Sphere> sphere = new osg::Sphere(osg::Vec3(0.0f, 0.0f, 0.0f), 1.4f);
        osg::ref_ptr<osg::ShapeDrawable> drawable = new osg::ShapeDrawable(sphere.get());
        drawable->setColor(osg::Vec4(0.95f, 0.55f, 0.20f, 1.0f));
        geode->addDrawable(drawable.get());
        return geode;
    }

    osg::ref_ptr<osg::Geode> makeStars()
    {
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;

        osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array;
        osg::ref_ptr<osg::Vec4Array> colors = new osg::Vec4Array;
        const int count = 1500;
        vertices->reserve(count);
        colors->reserve(count);
        for (int i = 0; i < count; ++i)
        {
            float a = static_cast<float>(i) * 2.399963f; // golden angle
            float y = 1.0f - (static_cast<float>(i) / static_cast<float>(count - 1)) * 2.0f;
            float r = std::sqrt(std::max(0.0f, 1.0f - y * y));
            vertices->push_back(osg::Vec3(std::cos(a) * r * 4.0f,
                                          std::sin(a) * r * 4.0f, y * 4.0f));
            colors->push_back(osg::Vec4(0.75f + 0.25f * (i % 3 == 0),
                                        0.75f + 0.25f * (i % 3 == 1),
                                        0.85f + 0.15f * (i % 3 == 2), 1.0f));
        }
        geom->setVertexArray(vertices.get());
        geom->setColorArray(colors.get(), osg::Array::BIND_PER_VERTEX);
        geom->addPrimitiveSet(new osg::DrawArrays(osg::PrimitiveSet::POINTS, 0, count));

        osg::ref_ptr<osg::StateSet> stateSet = geom->getOrCreateStateSet();
        stateSet->setAttribute(new osg::Point(3.0f), osg::StateAttribute::ON);
        stateSet->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
        geode->addDrawable(geom.get());
        return geode;
    }
}

OsgVerseRenderer::OsgVerseRenderer()
    : _window(NULL), _width(1), _height(1), _demoIndex(0), _appliedDemoIndex(-1),
      _running(false), _surfaceValid(false)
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

osg::ref_ptr<osg::Group> OsgVerseRenderer::buildScene(int index)
{
    osg::ref_ptr<osg::Group> root = new osg::Group;
    osg::ref_ptr<osg::MatrixTransform> modelRoot = new osg::MatrixTransform;
    modelRoot->setDataVariance(osg::Object::DYNAMIC);

    switch (index)
    {
    case 1:
        modelRoot->addChild(makeSphere().get());
        modelRoot->setUpdateCallback(new SpinCallback(60.0f));
        break;
    case 2:
        modelRoot->addChild(makeStars().get());
        modelRoot->setUpdateCallback(new SpinCallback(12.0f));
        break;
    case 0:
    default:
        modelRoot->addChild(makeCube().get());
        modelRoot->setUpdateCallback(new SpinCallback(45.0f));
        break;
    }
    root->addChild(modelRoot.get());
    return root;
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
            _appliedDemoIndex = -1; // force scene (re)build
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

void OsgVerseRenderer::selectDemo(int index)
{
    std::lock_guard<std::mutex> lock(_mutex);
    if (index >= 0 && index <= 2) _demoIndex = index;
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
    // Create the viewer and its OHOS window on this, the render thread.
    osg::ref_ptr<osgViewer::Viewer> viewer = new osgViewer::Viewer;
    viewer->setThreadingModel(osgViewer::Viewer::SingleThreaded);

    osg::ref_ptr<osgGA::TrackballManipulator> manipulator = new osgGA::TrackballManipulator;
    manipulator->setAllowThrow(false);
    viewer->setCameraManipulator(manipulator.get());

    {
        std::lock_guard<std::mutex> lock(_mutex);
        _viewer = viewer.get();
    }

    while (true)
    {
        void* window = NULL;
        int width = 1, height = 1, demo = 0;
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
                // Surface gone: drop the graphics context so we can recreate it.
                _graphicsContext = NULL;
                continue;
            }
            window = _window;
            width = _width;
            height = _height;
            demo = _demoIndex;
        }

        if (_graphicsContext.valid() && demo != _appliedDemoIndex)
        {
            viewer->setSceneData(buildScene(demo).get());
            _appliedDemoIndex = demo;
        }

        if (!_graphicsContext.valid())
        {
            osg::ref_ptr<osg::GraphicsContext::Traits> traits = new osg::GraphicsContext::Traits;
            traits->x = 0; traits->y = 0;
            traits->width = width; traits->height = height;
            traits->windowDecoration = false;
            traits->doubleBuffer = true;
            traits->alpha = 8; traits->depth = 24; traits->stencil = 8;
            traits->windowingSystemPreference = "OHOS";

            osg::ref_ptr<osgVerse::GraphicsWindowOHOS::WindowData> wd =
                new osgVerse::GraphicsWindowOHOS::WindowData;
            wd->nativeWindow = window;
            wd->width = width; wd->height = height;
            traits->inheritedWindowData = wd.get();

            osg::ref_ptr<osg::GraphicsContext> gc =
                osg::GraphicsContext::createGraphicsContext(traits.get());
            if (!gc.valid() || !gc->realize())
            {
                // Yield and retry; the surface may still be settling.
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                continue;
            }

            viewer->getCamera()->setGraphicsContext(gc.get());
            viewer->getCamera()->setViewport(0, 0, width, height);
            viewer->getCamera()->setProjectionMatrixAsPerspective(
                45.0f, static_cast<double>(width) / static_cast<double>(height), 0.1f, 1000.0f);
            viewer->getCamera()->setClearColor(osg::Vec4(0.04f, 0.06f, 0.09f, 1.0f));

            _graphicsContext = gc.get();
            _appliedDemoIndex = -1; // rebuild scene against the new context
        }
        else
        {
            osgVerse::GraphicsWindowOHOS* ohosWindow =
                dynamic_cast<osgVerse::GraphicsWindowOHOS*>(_graphicsContext.get());
            if (ohosWindow) ohosWindow->setNativeWindow(window, width, height);
            viewer->getCamera()->setViewport(0, 0, width, height);
            viewer->getCamera()->setProjectionMatrixAsPerspective(
                45.0f, static_cast<double>(width) / static_cast<double>(height), 0.1f, 1000.0f);
        }

        if (_appliedDemoIndex != demo || !viewer->getSceneData())
        {
            viewer->setSceneData(buildScene(demo).get());
            _appliedDemoIndex = demo;
        }

        viewer->frame();
    }

    viewer->setDone(true);
    {
        std::lock_guard<std::mutex> lock(_mutex);
        _graphicsContext = NULL;
        _viewer = NULL;
    }
}
