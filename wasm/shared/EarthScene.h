#ifndef MANA_WASM_SHARED_EARTHSCENE_HPP
#define MANA_WASM_SHARED_EARTHSCENE_HPP

#include <algorithm>
#include <cmath>
#include <string>

#include <osg/io_utils>
#include <osg/CoordinateSystemNode>
#include <osg/Group>
#include <osg/Uniform>
#include <osgDB/Options>
#include <osgDB/ReadFile>
#include <osgGA/StateSetManipulator>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>

#include <pipeline/Global.h>
#include <pipeline/Utilities.h>
#include <readerwriter/EarthManipulator.h>
#include "DemoCommon.h"

namespace wasm_demo
{
    /* The tiles have no terrain underneath the globe tiles: lift the whole OSGB
       block by a fixed height (metres) so it always sits above the earth surface. */
    constexpr double OSGB_ALTITUDE_OFFSET = 500.0;

    /** EarthManipulator variant that keeps the zoom/orbit pivot at the OSGB block
        altitude instead of the ellipsoid surface, so zooming in does not leave the
        tiles behind/above the camera. */
    class LocalEarthManipulator : public osgVerse::EarthManipulator
    {
    public:
        LocalEarthManipulator(const osg::Vec3d& focus, bool hasFocus)
            : _focus(focus), _hasFocus(hasFocus) {}

        virtual void setNode(osg::Node* node)
        {
            osgVerse::EarthManipulator::setNode(node);
            // The manipulator assumes the world center is the earth center, while the bound
            // center of the scene (earth + localized tiles) is slightly above it; that offset
            // would be added to the viewing distance, so keep the pivot at the earth center
            _worldCenter.set(0.0, 0.0, 0.0);
        }

        virtual void home(double time)
        {
            osgVerse::EarthManipulator::home(time);
            if (!_hasFocus) return;
            osg::Vec3d focus = _focus - _worldCenter;
            // EarthManipulator::computePosition uses single-precision vectors for the ECEF
            // coordinates, which shifts the computed eye by hundreds of metres; use the
            // double-precision home eye we saved instead to keep the intended distance
            double distance = (_homeEye - _focus).length();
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

    struct EarthScene
    {
        osg::ref_ptr<osg::Group> root;
        osg::ref_ptr<osg::Node> globe;
        osg::ref_ptr<osg::Node> tiles;
        osg::Vec3d tileFocus;
        bool hasTileFocus = false;
        double earthRadius = osg::WGS_84_RADIUS_POLAR;
        bool ok = false;
    };

    /** Build the NASA GIBS globe + local ContextCapture OSGB scene and configure
        the viewer (manipulator, projection clamp, event handlers). The caller
        only has to create the graphics context/window and run the frame loop. */
    inline EarthScene setupEarthScene(osgViewer::Viewer* viewer, const std::string& serverAddr,
                                      const char* tag = "EarthWASM")
    {
        EarthScene scene;
        const std::string prefix = std::string("[") + tag + "] ";

        const std::string ogcOptions =
            "URL=https://gibs.earthdata.nasa.gov/wmts/epsg3857/best/1.0.0/WMTSCapabilities.xml"
            " Service=WMTS Layer=BlueMarble_ShadedRelief_Bathymetry Version=1.0.0"
            " TileMatrixSet=GoogleMapsCompatible_Level8 UseEarth3D=1 NoGlobeAttribute=1 Debug=1";
        scene.globe = osgDB::readNodeFile("0-0-0.verse_ogc", new osgDB::Options(ogcOptions));
        if (!scene.globe)
        {
            const std::string message =
                "Unable to load the NASA GIBS WMTS globe; check network access and CORS";
            OSG_WARN << prefix << message << std::endl;
            reportSceneStatus(tag, message.c_str(), false);
            return scene;
        }

        // Read the preloaded ContextCapture dataset through verse_tiles: metadata.xml
        // places the local ENU tiles on the globe, PagedLOD loads child tiles on demand.
        std::string tileMetaFile = ::BASE_DIR + "/models/TileData/metadata.xml";
        scene.tiles = osgDB::readNodeFile(tileMetaFile + ".verse_tiles");
        if (!scene.tiles && !serverAddr.empty())
            scene.tiles = osgDB::readNodeFile(
                serverAddr + "/models/TileData/metadata.xml.verse_tiles");
        if (scene.tiles.valid())
        {
            osg::MatrixTransform* mt = dynamic_cast<osg::MatrixTransform*>(scene.tiles.get());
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
                shift->addChild(scene.tiles.get()); scene.tiles = shift.get();
            }
            OSG_NOTICE << prefix << "Loaded OSGB tiles: center = "
                       << scene.tiles->getBound().center()
                       << ", radius = " << scene.tiles->getBound().radius() << std::endl;
        }
        else
            OSG_WARN << prefix << "Failed to load " << tileMetaFile << ".verse_tiles" << std::endl;

        reportSceneStatus(tag, scene.tiles.valid() ? "Earth globe and OSGB tiles loaded"
                                                   : "Earth globe loaded (OSGB tiles unavailable)", true);

        scene.root = new osg::Group;
        scene.root->addChild(scene.globe.get());
        if (scene.tiles.valid()) scene.root->addChild(scene.tiles.get());
        // OGC tile geometries carry only a Texture2D; WebGL/GLES needs an explicit sampling program.
        scene.root->getOrCreateStateSet()->setAttribute(osgVerse::createDefaultProgram("baseTexture"));
        scene.root->getOrCreateStateSet()->addUniform(new osg::Uniform("baseTexture", (int)0));

        viewer->getCamera()->setNearFarRatio(0.00001);
        viewer->getCamera()->setClearColor(osg::Vec4(0.025f, 0.04f, 0.075f, 1.0f));
        viewer->addEventHandler(new osgViewer::StatsHandler);
        viewer->addEventHandler(new osgGA::StateSetManipulator(
            viewer->getCamera()->getOrCreateStateSet()));
        viewer->addEventHandler(new DemoStatusHandler);
        viewer->setThreadingModel(osgViewer::Viewer::SingleThreaded);
        viewer->setSceneData(scene.root.get());

        // osgEarth-style near/far clamping: keep the far plane before the horizon and
        // switch to a near-plane-first range when the camera is very close to the surface,
        // so a close-up never clips through the globe and shows its back side.
        if (scene.tiles.valid())
        {
            // Default view looks straight down on the OSGB block from above.
            const osg::BoundingSphere& bs = scene.tiles->getBound();
            scene.tileFocus = bs.center();
            if (bs.radius() > 0.0f) scene.hasTileFocus = true;
        }
        if (scene.hasTileFocus)
        {
            osg::Vec3d dir = scene.tileFocus; dir.normalize();
            osg::EllipsoidModel ellipsoid;
            const double rE = ellipsoid.getRadiusEquator(), rP = ellipsoid.getRadiusPolar();
            double inv = (dir.x() * dir.x() + dir.y() * dir.y()) / (rE * rE)
                       + (dir.z() * dir.z()) / (rP * rP);
            if (inv > 1e-30) scene.earthRadius = 1.0 / sqrt(inv);
            viewer->getCamera()->setClampProjectionMatrixCallback(
                new osgVerse::EarthProjectionMatrixCallback(
                    viewer->getCamera(), osg::Vec3d(), scene.earthRadius));
        }
        else
            viewer->getCamera()->setClampProjectionMatrixCallback(
                new osgVerse::EarthProjectionMatrixCallback(viewer->getCamera()));

        osg::ref_ptr<osgVerse::EarthManipulator> manipulator =
            new LocalEarthManipulator(scene.tileFocus, scene.hasTileFocus);
        manipulator->setWorldNode(scene.root.get());
        if (scene.hasTileFocus)
        {
            const osg::BoundingSphere& bs = scene.tiles->getBound();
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
            const osg::BoundingSphere& bs = scene.globe->getBound();
            const double distance = bs.radius() * 2.5;
            manipulator->osgGA::CameraManipulator::setHomePosition(
                bs.center() + osg::Z_AXIS * distance, bs.center(), osg::Y_AXIS);
        }
        viewer->setCameraManipulator(manipulator.get());

        if (viewer->getDatabasePager())
            viewer->getDatabasePager()->setTargetMaximumNumberOfPageLOD(1024);
        scene.ok = true;
        return scene;
    }
}

#endif
