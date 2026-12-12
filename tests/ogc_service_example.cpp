#include <osg/io_utils>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/PagedLOD>
#include <osg/Texture>
#include <osg/Timer>
#include <osgDB/ReadFile>
#include <osgDB/FileUtils>
#include <osgDB/WriteFile>
#include <osgGA/TrackballManipulator>
#include <osgGA/StateSetManipulator>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>
#include <osgViewer/config/SingleWindow>
#include <algorithm>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <modeling/Math.h>
#include <readerwriter/EarthManipulator.h>
#include <pipeline/Pipeline.h>
#include <pipeline/Utilities.h>
#include <VerseCommon.h>

#ifdef OSG_LIBRARY_STATIC
USE_OSG_PLUGINS()
USE_VERSE_PLUGINS()
#endif
USE_GRAPICSWINDOW_IMPLEMENTATION(SDL)
USE_GRAPICSWINDOW_IMPLEMENTATION(GLFW)

// Smoke test for the OGC web service reader (osgdb_ogc). It resolves the service metadata,
// reports what the server declares, builds a few tile request URLs and (unless --dump-only)
// reads the tile pyramid through the normal OSG plugin chain, so that a successful run proves
// capabilities parsing, tile URL construction and imagery download all work together.
//
// Tested endpoints (see the OGC service plan in TODO_cn.md):
//   WMS / WFS / WCS   https://demo.mapserver.org
//   WMTS              https://gibs.earthdata.nasa.gov
//   OGC API           https://demo.pygeoapi.io
//
// Examples:
//   ogc_service_test --service wms
//   ogc_service_test --service wmts
//   ogc_service_test --service ogcapi            (OGC API - Features by default)
//   ogc_service_test --service ogcapi-tiles --format application/vnd.mapbox-vector-tile
//   ogc_service_test --service wms --caps ./wms.xml --layer bluemarble --dump-only
//   ogc_service_test --service wmts --view --level 2      (show the globe in a window)

struct ServiceDefault
{
    const char* name;
    const char* service;
    const char* url;
    const char* layer;
    const char* version;
    const char* tms;
    const char* format;
    const char* note;
};

static const ServiceDefault g_defaults[] =
{
    { "wms", "WMS", "https://demo.mapserver.org/cgi-bin/wms", "bluemarble", "1.3.0",
      "", "image/png", "GetMap by BBOX" },
    { "wmts", "WMTS", "https://gibs.earthdata.nasa.gov/wmts/epsg3857/best/1.0.0/WMTSCapabilities.xml",
      "BlueMarble_ShadedRelief_Bathymetry", "1.0.0", "GoogleMapsCompatible_Level8", "",
      "RESTful GetTile" },
    { "wmts-4326", "WMTS", "https://gibs.earthdata.nasa.gov/wmts/epsg4326/best/1.0.0/WMTSCapabilities.xml",
      "BlueMarble_ShadedRelief_Bathymetry", "1.0.0", "", "",
      "equirectangular, non power-of-two tile matrices (2x1, 3x2, 5x3, ...)" },
    { "ogcapi", "OGCAPI", "https://demo.pygeoapi.io/master", "lakes", "", "", "",
      "OGC API - auto (tiles when the collection has them)" },
    { "ogcapi-items", "OGCAPI-Features", "https://demo.pygeoapi.io/master", "lakes", "", "", "",
      "OGC API - Features (GeoJSON items, no tiles)" },
    { "ogcapi-tiles", "OGCAPI", "https://demo.pygeoapi.io/master", "lakes", "", "WebMercatorQuad",
      "application/vnd.mapbox-vector-tile", "OGC API - Tiles (MVT rasterised by verse_mvt)" },
    { "wfs", "WFS", "https://demo.mapserver.org/cgi-bin/wfs", "ms:cities", "2.0.0", "", "",
      "PLANNED: needs a GML parser or a GeoJSON-capable server" },
    { "wcs", "WCS", "https://demo.mapserver.org/cgi-bin/wcs", "bluemarble", "2.0.1", "", "",
      "PLANNED: needs GeoTIFF georeferencing" },
};

struct SceneStats : public osg::NodeVisitor
{
    SceneStats() : osg::NodeVisitor(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN),
                   lods(0), geometries(0), textures(0), vertices(0) {}

    void apply(osg::PagedLOD& node)
    {
        lods++;
        traverse(node);
    }

    void apply(osg::Geode& node)
    {
        for (unsigned int i = 0; i < node.getNumDrawables(); ++i)
        {
            osg::Geometry* geom = node.getDrawable(i)->asGeometry();
            if (!geom) continue;
            geometries++;
            if (geom->getVertexArray()) vertices += geom->getVertexArray()->getNumElements();
            osg::StateSet* ss = geom->getStateSet();
            if (ss && ss->getTextureAttribute(0, osg::StateAttribute::TEXTURE)) textures++;
        }
        traverse(node);
    }

    int lods, geometries, textures;
    unsigned int vertices;
};

// Quit after a number of frames, used together with --snapshot
class QuitAfterFrames : public osgGA::GUIEventHandler
{
public:
    QuitAfterFrames(int frames) : _frames(frames) {}

    virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter& aa)
    {
        if (ea.getEventType() == osgGA::GUIEventAdapter::FRAME && --_frames <= 0)
        {
            osgViewer::Viewer* viewer = dynamic_cast<osgViewer::Viewer*>(&aa);
            if (viewer) viewer->setDone(true);
        }
        return false;
    }

protected:
    int _frames;
};

int main(int argc, char** argv)
{
    osgVerse::ConsoleHandler* logger = new osgVerse::ConsoleHandler;
    osg::setNotifyHandler(logger);

    osg::ArgumentParser arguments = osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    osgVerse::updateOsgBinaryWrappers();

    if (arguments.read("--help"))
    {
        std::cout << "Usage: ogc_service_test [--service <name>] [options]\n"
                  << "  --service wms|wmts|wmts-4326|ogcapi|ogcapi-items|wfs|wcs (default: wms)\n"
                  << "  --url <landing page / GetCapabilities>   --caps <local capabilities file>\n"
                  << "  --layer <id>   --tile-matrix-set <id>   --format <mime>   --crs <EPSG:xxxx>\n"
                  << "  --version <1.1.1|1.3.0|1.0.0>   --options \"Key=Value Key2=Value2\"\n"
                  << "  --start-level N   --level N (max)   --tile-size N   --root <0-0-0|m<l>-<c>-<r>|t<l>-<c>-<r>>\n"
                  << "  --dump-only (metadata only)   --view (show the scene)   --map2d\n"
                  << "  --snapshot <file.png> [--frames N]   (renders, then writes <file>_0_0.png)\n";
        return 0;
    }

    std::string serviceName; arguments.read("--service", serviceName);
    if (serviceName.empty()) serviceName = "wms";
    std::transform(serviceName.begin(), serviceName.end(), serviceName.begin(), ::tolower);

    const ServiceDefault* info = NULL;
    for (size_t i = 0; i < sizeof(g_defaults) / sizeof(ServiceDefault); ++i)
        if (serviceName == g_defaults[i].name) { info = &g_defaults[i]; break; }
    if (!info)
    {
        std::cout << "Unknown --service \"" << serviceName << "\", available:";
        for (size_t i = 0; i < sizeof(g_defaults) / sizeof(ServiceDefault); ++i)
            std::cout << " " << g_defaults[i].name;
        std::cout << "\n"; return 1;
    }

    std::string url = info->url, layer = info->layer, version = info->version,
                tms = info->tms, format = info->format, crs, caps, root = "0-0-0";
    arguments.read("--url", url); arguments.read("--layer", layer);
    arguments.read("--version", version); arguments.read("--tile-matrix-set", tms);
    arguments.read("--format", format); arguments.read("--crs", crs);
    arguments.read("--caps", caps); arguments.read("--root", root);

    bool dumpOnly = arguments.read("--dump-only"), useView = arguments.read("--view");
    std::string extraOptions; arguments.read("--options", extraOptions);
    bool use2D = arguments.read("--map2d"), flatten = use2D;
    int maxLevel = -1, startLevel = -1, tileSize = 0;
    arguments.read("--level", maxLevel); arguments.read("--start-level", startLevel);
    arguments.read("--tile-size", tileSize);

    std::cout << "===============================================================\n"
              << "Service: " << serviceName << " (" << info->service << ") -- " << info->note << "\n"
              << "URL    : " << (caps.empty() ? url : caps) << "\n"
              << "Layer  : " << layer << (tms.empty() ? "" : (" / " + tms)) << "\n"
              << "===============================================================\n";

    if (serviceName == "wfs" || serviceName == "wcs")
    {
        std::cout << "[NOT IMPLEMENTED YET] " << info->note << "\n"
                  << "  The WFS/WCS client plan is recorded in TODO_cn.md: WFS needs GML "
                     "(or WFS 3.0 JSON) feature parsing, WCS needs GeoTIFF georeferencing.\n";
        return 0;
    }

    // Compose the plugin options; the reader fetches the metadata on the first tile request
    std::string options = "URL=" + url + " Service=" + info->service + " Layer=" + layer
                        + " Debug=1" + (use2D ? " UseEarth3D=0" : " UseEarth3D=1");
    if (!version.empty()) options += " Version=" + version;
    if (!tms.empty()) options += " TileMatrixSet=" + tms;
    if (!format.empty()) options += " Format=" + format;
    if (!crs.empty()) options += " CRS=" + crs;
    if (!caps.empty()) options += " Capabilities=" + caps;
    if (maxLevel >= 0) options += " MaximumLevel=" + std::to_string(maxLevel);
    if (startLevel >= 0) options += " StartLevel=" + std::to_string(startLevel);
    if (tileSize > 0) options += " TileSize=" + std::to_string(tileSize);
    if (!extraOptions.empty()) options += " " + extraOptions;
    std::cout << "Options: " << options << "\n" << std::endl;

    osg::ref_ptr<osgDB::Options> dbOptions = new osgDB::Options(options);
    osg::Timer timer; timer.setStartTick();

    osg::ref_ptr<osg::Node> scene;
    if (dumpOnly)
    {
        // Metadata only: reading one tile triggers the capabilities download and parsing
        osg::ref_ptr<osg::Node> probe = osgDB::readNodeFile("t0-0-0.verse_ogc", dbOptions.get());
        std::cout << "Metadata resolution: " << (probe.valid() ? "OK" : "FAILED") << "\n";
    }
    else
        scene = osgDB::readNodeFile(root + ".verse_ogc", dbOptions.get());

    double elapsed = timer.time_s();
    if (!scene.valid())
    {
        if (dumpOnly) return 0;
        std::cout << "FAILED to create the scene from " << url << "\n"; return 1;
    }

    SceneStats stats; scene->accept(stats);
    std::cout << "\nRead " << scene->getName() << " in " << std::fixed << std::setprecision(2)
              << elapsed << " s\n"
              << "  PagedLOD: " << stats.lods << ", geometries: " << stats.geometries
              << ", textured: " << stats.textures << ", vertices: " << stats.vertices << "\n";

    const osg::BoundingSphere& bs = scene->getBound();
    osg::ref_ptr<osg::EllipsoidModel> em = new osg::EllipsoidModel;
    osg::Vec3d lla; em->convertXYZToLatLongHeight(bs.center()[0], bs.center()[1], bs.center()[2],
                                                  lla[0], lla[1], lla[2]);
    std::cout << "  bound center: " << bs.center() << ", radius: " << bs.radius()
              << " (approx. " << osg::RadiansToDegrees(lla[1]) << ", "
              << osg::RadiansToDegrees(lla[0]) << " deg)\n";
    if (stats.textures == 0 && stats.lods > 0)
        std::cout << "  WARNING: tiles were created but no texture was downloaded, "
                     "check the network or the service request URL shown above\n";
    std::cout << std::endl;

    if (!useView) return 0;

    // Show the result: the same earth/2D setup as earth_test
    osg::ref_ptr<osg::Group> rootNode = new osg::Group;
    rootNode->addChild(scene.get());

    osg::ref_ptr<osgGA::CameraManipulator> manipulator;
    if (flatten)
    {
        manipulator = new osgGA::TrackballManipulator;
        manipulator->setHomePosition(osg::Vec3(0.0f, 0.0f, 720.0f), osg::Vec3(), osg::Y_AXIS);
    }
    else
    {
        osg::ref_ptr<osgVerse::EarthManipulator> earthManip = new osgVerse::EarthManipulator;
        earthManip->setWorldNode(scene.get());
        osg::BoundingSphere nodeBound = scene->getBound();
        double distance = nodeBound.radius() * 2.5;
        earthManip->osgGA::CameraManipulator::setHomePosition(
            nodeBound.center() + osg::Z_AXIS * distance, nodeBound.center(), osg::Y_AXIS);
        manipulator = earthManip;
    }

    int w = 1280, h = 720; arguments.read("--resolution", w, h);
    osgViewer::Viewer viewer;
    viewer.getCamera()->setNearFarRatio(0.00001);
    viewer.addEventHandler(new osgViewer::StatsHandler);
    viewer.addEventHandler(new osgViewer::WindowSizeHandler);
    viewer.addEventHandler(new osgGA::StateSetManipulator(viewer.getCamera()->getOrCreateStateSet()));
    viewer.setCameraManipulator(manipulator.get());
    viewer.setSceneData(rootNode.get());
    viewer.setRealizeOperation(new osgVerse::RealizeOperation);

    osg::ref_ptr<osgViewer::SingleWindow> windowConfig = new osgViewer::SingleWindow(0, 0, w, h, 0);
    windowConfig->setWindowDecoration(true);
    viewer.apply(windowConfig.get());

    // --snapshot <file>: render a few frames and save the window content, so the result can be
    // verified without watching the window (tile placement, seams and imagery orientation)
    std::string snapshot; arguments.read("--snapshot", snapshot);
    if (!snapshot.empty())
    {
        int frames = 30; arguments.read("--frames", frames);
        osg::ref_ptr<osgViewer::ScreenCaptureHandler::WriteToFile> writer =
            new osgViewer::ScreenCaptureHandler::WriteToFile(snapshot, "png");
        osg::ref_ptr<osgViewer::ScreenCaptureHandler> capture =
            new osgViewer::ScreenCaptureHandler(writer.get(), 1);
        viewer.addEventHandler(capture.get());
        viewer.addEventHandler(new QuitAfterFrames(frames));
        capture->captureNextFrame(viewer);
        int code = viewer.run();
        std::cout << "Snapshot written to " << snapshot << std::endl;
        return code;
    }
    return viewer.run();
}
