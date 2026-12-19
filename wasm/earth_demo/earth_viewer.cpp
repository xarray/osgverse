#include <SDL.h>
#include <readerwriter/EarthManipulator.h>
#include <readerwriter/Utilities.h>
#include "earth_viewer.h"

#include <wrappers/Export.h>
USE_OSG_PLUGINS()
USE_VERSE_PLUGINS()
USE_OSGPLUGIN(verse_ogc)
USE_VERSE_WRAPPERS()
USE_GRAPICSWINDOW_IMPLEMENTATION(SDL)

osg::ref_ptr<Application> g_app = new Application;
void loop() { g_app->frame(); }

namespace
{
    void reportSceneStatus(const char* text, bool loaded)
    {
        EM_ASM({
            const message = UTF8ToString($0);
            if (typeof window.osgVerseSetStatus === 'function') window.osgVerseSetStatus(message);
            const status = document.getElementById('status');
            if (status) status.textContent = message;
            window.osgVerseSceneLoaded = $1 !== 0;
            console.log('[EarthWASM] ' + message);
        }, text, loaded ? 1 : 0);
    }

    class DemoStatusHandler : public osgGA::GUIEventHandler
    {
    public:
        DemoStatusHandler() : _frames(0) {}

        virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&)
        {
            if (ea.getEventType() != osgGA::GUIEventAdapter::FRAME) return false;
            ++_frames;
            if (_frames == 1 || _frames == 5 || _frames == 30 || (_frames % 60) == 0)
            {
                EM_ASM({
                    window.osgVerseFrames = $0;
                    if ($0 >= 5) window.osgVerseDemoReady = true;
                }, _frames);
            }
            return false;
        }

    protected:
        int _frames;
    };
}

#define SERVER_ADDR "http://127.0.0.1:8000/assets"
int main(int argc, char** argv)
{
    osg::ArgumentParser arguments = osgVerse::globalInitialize(
        argc, argv, osgVerse::defaultInitParameters());
    osg::setNotifyHandler(new osgVerse::ConsoleHandler);
    osg::setNotifyLevel(osg::NOTICE);
    osgVerse::updateOsgBinaryWrappers();

    std::string mode = "ogc";
    arguments.read("--mode", mode);
    if (mode != "osgb") mode = "ogc";

    osg::ref_ptr<osg::Node> scene;
    if (mode == "osgb")
    {
        scene = osgDB::readNodeFile("assets/models/Oblique/Tile_1/Tile_1.osgb");
        if (!scene) scene = osgDB::readNodeFile(
            SERVER_ADDR "/models/Oblique/Tile_1/Tile_1.osgb");
    }
    else
    {
        const std::string ogcOptions =
            "URL=https://gibs.earthdata.nasa.gov/wmts/epsg3857/best/1.0.0/WMTSCapabilities.xml"
            " Service=WMTS Layer=BlueMarble_ShadedRelief_Bathymetry Version=1.0.0"
            " TileMatrixSet=GoogleMapsCompatible_Level8 UseEarth3D=1 NoGlobeAttribute=1 Debug=1";
        scene = osgDB::readNodeFile("0-0-0.verse_ogc", new osgDB::Options(ogcOptions));
    }

    if (!scene)
    {
        const std::string message = mode == "osgb"
            ? "Unable to load the OSGB oblique-photogrammetry scene"
            : "Unable to load the NASA GIBS WMTS globe; check network access and CORS";
        OSG_WARN << "[EarthWASM] " << message << std::endl;
        reportSceneStatus(message.c_str(), false);
        return 1;
    }

    const osg::BoundingSphere& bs = scene->getBound();
    OSG_NOTICE << "[EarthWASM] Loaded " << mode << " scene: center = " << bs.center()
               << ", radius = " << bs.radius() << std::endl;
    reportSceneStatus(mode == "osgb" ? "OSGB oblique scene loaded" : "NASA GIBS WMTS globe loaded", true);

    osg::ref_ptr<osg::Group> root = new osg::Group;
    root->addChild(scene.get());
    if (mode == "ogc")
    {
        // OGC tile geometries carry only a Texture2D; WebGL/GLES needs an explicit sampling program.
        root->getOrCreateStateSet()->setAttribute(osgVerse::createDefaultProgram("baseTexture"));
        root->getOrCreateStateSet()->addUniform(new osg::Uniform("baseTexture", (int)0));
    }

    osgViewer::Viewer* viewer = new osgViewer::Viewer;
    viewer->getCamera()->setNearFarRatio(0.00001);
    viewer->getCamera()->setClearColor(osg::Vec4(0.025f, 0.04f, 0.075f, 1.0f));
    viewer->addEventHandler(new osgViewer::StatsHandler);
    viewer->addEventHandler(new osgGA::StateSetManipulator(viewer->getCamera()->getOrCreateStateSet()));
    viewer->addEventHandler(new DemoStatusHandler);
    viewer->setThreadingModel(osgViewer::Viewer::SingleThreaded);
    viewer->setSceneData(root.get());

    if (mode == "ogc")
    {
        osg::ref_ptr<osgVerse::EarthManipulator> manipulator = new osgVerse::EarthManipulator;
        manipulator->setWorldNode(scene.get());
        const double distance = bs.radius() * 2.5;
        manipulator->osgGA::CameraManipulator::setHomePosition(
            bs.center() + osg::Z_AXIS * distance, bs.center(), osg::Y_AXIS);
        viewer->setCameraManipulator(manipulator.get());
    }
    else
        viewer->setCameraManipulator(new osgGA::TrackballManipulator);

    if (viewer->getDatabasePager())
        viewer->getDatabasePager()->setTargetMaximumNumberOfPageLOD(1024);

    osg::ref_ptr<osg::GraphicsContext::Traits> traits = new osg::GraphicsContext::Traits;
    traits->x = 0; traits->y = 0; traits->width = 960; traits->height = 640;
    traits->alpha = 0; traits->depth = 24; traits->stencil = 0;
    traits->windowDecoration = true; traits->doubleBuffer = true;
    traits->readDISPLAY(); traits->setUndefinedScreenDetailsToDefaultScreen();
    traits->windowingSystemPreference = "SDL";

    osg::ref_ptr<osg::GraphicsContext> gc = osg::GraphicsContext::createGraphicsContext(traits.get());
    if (!gc.valid())
    {
        reportSceneStatus("Unable to create the WebGL graphics context", false);
        return 1;
    }

    viewer->getCamera()->setGraphicsContext(gc.get());
    viewer->getCamera()->setViewport(0, 0, traits->width, traits->height);
    viewer->getCamera()->setDrawBuffer(GL_BACK);
    viewer->getCamera()->setReadBuffer(GL_BACK);
    viewer->home();

    atexit(SDL_Quit);
    g_app->setViewer(viewer);
    emscripten_set_fullscreenchange_callback(
        EMSCRIPTEN_EVENT_TARGET_WINDOW, g_app.get(), 1, Application::fullScreenCallback);
    emscripten_set_webglcontextlost_callback(
        EMSCRIPTEN_EVENT_TARGET_WINDOW, g_app.get(), 1, &Application::contextLostCallback);
    emscripten_set_webglcontextrestored_callback(
        EMSCRIPTEN_EVENT_TARGET_WINDOW, g_app.get(), 1, &Application::contextRestoredCallback);
    emscripten_set_resize_callback(
        EMSCRIPTEN_EVENT_TARGET_WINDOW, g_app.get(), 1, &Application::canvasWindowResized);
    emscripten_set_main_loop(loop, -1, 0);
    return 0;
}
