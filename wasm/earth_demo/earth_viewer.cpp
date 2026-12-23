#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <osg/CoordinateSystemNode>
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
/* The tiles have no terrain underneath the globe tiles: lift the whole OSGB
   block by a fixed height (metres) so it always sits above the earth surface. */
#define OSGB_ALTITUDE_OFFSET 500.0

namespace
{
    /** EarthManipulator variant that keeps the zoom/orbit pivot at the OSGB block
        altitude instead of the ellipsoid surface, so zooming in does not leave the
        tiles behind/above the camera. */
    class LocalEarthManipulator : public osgVerse::EarthManipulator
    {
    public:
        LocalEarthManipulator(const osg::Vec3d& focus, bool hasFocus)
            : _focus(focus), _hasFocus(hasFocus) {}

        virtual void home(double time)
        {
            osgVerse::EarthManipulator::home(time);
            if (!_hasFocus) return;
            osg::Vec3d focus = _focus - _worldCenter;
            osg::Vec3d eye = computeEye() - _worldCenter;
            osg::Vec3d dir = eye - focus;
            double distance = dir.length();
            if (distance > 1e-6)
            {
                setCenter(focus);
                setDistance(distance);
            }
        }

    protected:
        osg::Vec3d _focus;
        bool _hasFocus;
    };
}
int main(int argc, char** argv)
{
    osg::ArgumentParser arguments = osgVerse::globalInitialize(
        argc, argv, osgVerse::defaultInitParameters());
    osg::setNotifyHandler(new osgVerse::ConsoleHandler);
    osg::setNotifyLevel(osg::NOTICE);
    osgVerse::updateOsgBinaryWrappers();

    const std::string ogcOptions =
        "URL=https://gibs.earthdata.nasa.gov/wmts/epsg3857/best/1.0.0/WMTSCapabilities.xml"
        " Service=WMTS Layer=BlueMarble_ShadedRelief_Bathymetry Version=1.0.0"
        " TileMatrixSet=GoogleMapsCompatible_Level8 UseEarth3D=1 NoGlobeAttribute=1 Debug=1";
    osg::ref_ptr<osg::Node> globe = osgDB::readNodeFile(
        "0-0-0.verse_ogc", new osgDB::Options(ogcOptions));
    if (!globe)
    {
        const std::string message =
            "Unable to load the NASA GIBS WMTS globe; check network access and CORS";
        OSG_WARN << "[EarthWASM] " << message << std::endl;
        reportSceneStatus(message.c_str(), false);
        return 1;
    }

    // Read the preloaded ContextCapture dataset through verse_tiles: metadata.xml
    // places the local ENU tiles on the globe, PagedLOD loads child tiles on demand.
    std::string tileMetaFile = BASE_DIR + "/models/TileData/metadata.xml";
    osg::ref_ptr<osg::Node> tiles = osgDB::readNodeFile(tileMetaFile + ".verse_tiles");
    if (!tiles)
        tiles = osgDB::readNodeFile(SERVER_ADDR "/models/TileData/metadata.xml.verse_tiles");
    if (tiles.valid())
    {
        osg::MatrixTransform* mt = dynamic_cast<osg::MatrixTransform*>(tiles.get());
        if (mt)
        {
            osg::Matrixd matrix = mt->getMatrix();
            matrix.preMultTranslate(osg::Vec3d(0.0, 0.0, OSGB_ALTITUDE_OFFSET));
            mt->setMatrix(matrix);
        }
        else
        {
            osg::ref_ptr<osg::MatrixTransform> shift = new osg::MatrixTransform;
            shift->setMatrix(osg::Matrixd::translate(0.0, 0.0, OSGB_ALTITUDE_OFFSET));
            shift->addChild(tiles.get()); tiles = shift.get();
        }
        OSG_NOTICE << "[EarthWASM] Loaded OSGB tiles: center = " << tiles->getBound().center()
                   << ", radius = " << tiles->getBound().radius() << std::endl;
    }
    else
        OSG_WARN << "[EarthWASM] Failed to load " << tileMetaFile << ".verse_tiles" << std::endl;

    reportSceneStatus(tiles.valid() ? "Earth globe and OSGB tiles loaded"
                                    : "Earth globe loaded (OSGB tiles unavailable)", true);

    osg::ref_ptr<osg::Group> root = new osg::Group;
    root->addChild(globe.get());
    if (tiles.valid()) root->addChild(tiles.get());
    // OGC tile geometries carry only a Texture2D; WebGL/GLES needs an explicit sampling program.
    root->getOrCreateStateSet()->setAttribute(osgVerse::createDefaultProgram("baseTexture"));
    root->getOrCreateStateSet()->addUniform(new osg::Uniform("baseTexture", (int)0));

    osgViewer::Viewer* viewer = new osgViewer::Viewer;
    viewer->getCamera()->setNearFarRatio(0.00001);
    viewer->getCamera()->setClearColor(osg::Vec4(0.025f, 0.04f, 0.075f, 1.0f));
    viewer->addEventHandler(new osgViewer::StatsHandler);
    viewer->addEventHandler(new osgGA::StateSetManipulator(viewer->getCamera()->getOrCreateStateSet()));
    viewer->addEventHandler(new DemoStatusHandler);
    viewer->setThreadingModel(osgViewer::Viewer::SingleThreaded);
    viewer->setSceneData(root.get());

    // osgEarth-style near/far clamping: keep the far plane before the horizon and
    // switch to a near-plane-first range when the camera is very close to the surface,
    // so a close-up never clips through the globe and shows its back side.
    double earthRadius = osg::WGS_84_RADIUS_POLAR;
    osg::Vec3d tileFocus; bool hasTileFocus = false;
    if (tiles.valid())
    {
        // Default view looks straight down on the OSGB block from above.
        const osg::BoundingSphere& bs = tiles->getBound();
        tileFocus = bs.center();
        if (bs.radius() > 0.0f) hasTileFocus = true;
    }
    if (hasTileFocus)
    {
        osg::Vec3d dir = tileFocus; dir.normalize();
        osg::EllipsoidModel ellipsoid;
        const double rE = ellipsoid.getRadiusEquator(), rP = ellipsoid.getRadiusPolar();
        double inv = (dir.x() * dir.x() + dir.y() * dir.y()) / (rE * rE)
                   + (dir.z() * dir.z()) / (rP * rP);
        if (inv > 1e-30) earthRadius = 1.0 / sqrt(inv);
        viewer->getCamera()->setClampProjectionMatrixCallback(
            new osgVerse::EarthProjectionMatrixCallback(
                viewer->getCamera(), osg::Vec3d(), earthRadius));
    }
    else
        viewer->getCamera()->setClampProjectionMatrixCallback(
            new osgVerse::EarthProjectionMatrixCallback(viewer->getCamera()));

    osg::ref_ptr<osgVerse::EarthManipulator> manipulator =
        new LocalEarthManipulator(tileFocus, hasTileFocus);
    manipulator->setWorldNode(root.get());
    if (hasTileFocus)
    {
        const osg::BoundingSphere& bs = tiles->getBound();
        osg::Vec3d focus = bs.center();
        // Use the radial direction as the view up: EarthManipulator places the
        // eye along the camera-to-earth direction, while the geodetic normal at
        // mid latitudes is tilted enough (~24 km) to push the focus off-center.
        osg::Vec3d up = focus; up.normalize();
        osg::Vec3d north = osg::Y_AXIS;
        osg::EllipsoidModel ellipsoid;
        double latitude = 0.0, longitude = 0.0, height = 0.0;
        ellipsoid.convertXYZToLatLongHeight(focus.x(), focus.y(), focus.z(),
                                             latitude, longitude, height);
        osg::Vec3d east(-sin(longitude), cos(longitude), 0.0);
        north = up ^ east;
        if (up.length2() > 1e-9 && north.length2() > 1e-9)
        {
            double distance = std::max((double)bs.radius() * 4.0, 400.0);
            manipulator->osgGA::CameraManipulator::setHomePosition(
                focus + up * distance, focus, north);
        }
    }
    else
    {
        const osg::BoundingSphere& bs = globe->getBound();
        const double distance = bs.radius() * 2.5;
        manipulator->osgGA::CameraManipulator::setHomePosition(
            bs.center() + osg::Z_AXIS * distance, bs.center(), osg::Y_AXIS);
    }
    viewer->setCameraManipulator(manipulator.get());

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
