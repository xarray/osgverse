#include PREPENDED_HEADER
#include <osg/io_utils>
#include <osg/ComputeBoundsVisitor>
#include <osg/CullSettings>
#include <osg/Geometry>
#include <osg/Image>
#include <osg/MatrixTransform>
#include <osg/PagedLOD>
#include <osg/Texture2D>
#include <cmath>
#include <cstring>
#include <osgDB/ReadFile>
#include <osgDB/FileUtils>
#include <osgDB/Registry>
#include <osgDB/DatabasePager>
#include <osgGA/StateSetManipulator>
#include <osgGA/TrackballManipulator>
#include <osgGA/GUIEventHandler>
#include <osgViewer/Viewer>
#include <osgUtil/LineSegmentIntersector>
#include <osgViewer/ViewerEventHandlers>

#include <pipeline/SkyBox.h>
#include <pipeline/ShaderLibrary.h>
#include <pipeline/Pipeline.h>
#include <pipeline/LightModule.h>
#include <pipeline/ShadowModule.h>
#include <pipeline/Utilities.h>
#include <readerwriter/Utilities.h>
#include "ctl1/Ctl1Shader.h"
#include "ctl1/Ctl1RoadGraph.h"
#include "ctl1/Ctl1Signals.h"
#include "ctl1/Ctl1Lamps.h"
#include "ctl1/Ctl1BuildingFilter.h"
#include "ctl1/ReaderWriterCtl1.h"
#include "valdrada_water.h"
#include "valdrada_bridges.h"
#include "valdrada_elevated.h"
#include "valdrada_landmarks.h"
#include "valdrada_park.h"
#include "valdrada_cppark.h"
#include "valdrada_bryantpark.h"
#include "valdrada_traffic.h"
#include "valdrada_dynamic.h"
#include "valdrada_peds.h"
#include "valdrada_crowd.h"
#include "valdrada_trains.h"
#include "valdrada_tsquare.h"
#include "valdrada_w125.h"
#include "valdrada_ads.h"
#include "valdrada_bethesda.h"
#include "valdrada_placement.h"
#include "valdrada_w125e.h"
#include "valdrada_w125w.h"
#include "valdrada_sky.h"
#include "valdrada_glow.h"
#include "valdrada_data.h"
#include <wrappers/Export.h>
#include <iostream>
#include <sstream>
#include <ctype.h>
#include <cerrno>
#include <vector>

#ifdef OSG_LIBRARY_STATIC
USE_OSG_PLUGINS()
USE_VERSE_PLUGINS()
USE_VERSE_WRAPPERS()
#endif

// valdrada city viewer: streams the compiled city tiles of the valdrada dataset
// (D:/Projects/osgVerse/TODO/valdrada/client/public/tiles). Every tile is a
// self-contained file (t_<tx>_<tz>.bin near tiles, 512m; far_<mx>_<mz>.bin
// macro tiles, 2048m far LoD) routed to the in-process ReaderWriterCtl1
// (ctl1/ReaderWriterCtl1.h), so the assembly is a flat set of osg::PagedLOD
// stubs: the DatabasePager loads each file when the eye comes within range and
// expires it again when out of range, like the WebGL client's streamer.
// --eager falls back to the synchronous whole-assembly path (with a CPU-side
// far/near overlap filter) for debugging and A/B comparison.


// Locate the runtime asset root relative to the executable. Default layout:
// <exe_dir>/../valdrada/{tiles,data,models,src/city}. Missing assets are fetched
// by download_valdrada_assets.py (installed beside the executable).
static std::string valdradaParentDir(const std::string& path)
{
    std::string p = path;
    while (p.size() > 1 && (p[p.size() - 1] == '/' || p[p.size() - 1] == '\\'))
        p.erase(p.size() - 1);
    size_t slash = p.find_last_of("/\\");
    return slash == std::string::npos ? std::string() : p.substr(0, slash);
}

static std::string valdradaWithSlash(const std::string& path)
{
    if (path.empty()) return path;
    char c = path[path.size() - 1];
    return (c == '/' || c == '\\') ? path : (path + "/");
}

static bool valdradaAssetsReady(const std::string& root)
{
    static const char* kRequired[] = {
        "tiles/t_1_5.bin", "tiles/bridges.json",
        "data/elevated.json", "data/landmarks.json",
        "models/fleet24/taxi.glb", "models/fleet24/suv.glb", "models/fleet24/van.glb",
        "models/landmarks/liberty_statue_l0.glb",
        "src/city/cpLandData.js", "src/city/cpFloraData.js", "src/city/cpDrivesData.js",
        "src/city/cpReliefData.js", "src/city/cpRelief.js",
        "src/city/bryantParkData.js", "src/city/w125cData.js"
    };
    for (size_t i = 0; i < sizeof(kRequired) / sizeof(kRequired[0]); ++i)
        if (!osgVerse::ProcessAuxiliary::isFileNonEmpty(valdradaWithSlash(root) + kRequired[i]))
            return false;
    return true;
}

static bool valdradaRunDownloader(const std::string& root)
{
    const std::string exeDir = osgVerse::ProcessAuxiliary::executableDir();
    std::vector<std::string> scripts;
    if (const char* s = std::getenv("VALDRADA_ASSET_DOWNLOADER"))
        if (s[0]) scripts.push_back(s);
    scripts.push_back(exeDir + "/download_valdrada_assets.py");
    scripts.push_back(exeDir + "/../download_valdrada_assets.py");
#ifdef VALDRADA_ASSET_DOWNLOADER_SOURCE
    scripts.push_back(VALDRADA_ASSET_DOWNLOADER_SOURCE);
#endif
    std::string script;
    for (size_t i = 0; i < scripts.size(); ++i)
        if (osgDB::fileExists(scripts[i])) { script = scripts[i]; break; }
    if (script.empty())
    {
        OSG_FATAL << "[Valdrada] Assets are missing in " << root
                  << " and download_valdrada_assets.py was not found beside the executable."
                  << std::endl;
        return false;
    }

    OSG_NOTICE << "[Valdrada] Assets missing in " << root
               << "; running " << script << " to download them..." << std::endl;
    std::fflush(stdout);
    std::vector<std::string> scriptArgs;
    scriptArgs.push_back("--out"); scriptArgs.push_back(root);
    bool pythonNotFound = false;
    int rc = osgVerse::ProcessAuxiliary::runPythonScript(script, scriptArgs, "VALDRADA_PYTHON", &pythonNotFound);
    if (pythonNotFound)
    {
        OSG_FATAL << "[Valdrada] Python 3 was not found. Install Python 3 or set VALDRADA_PYTHON to "
                  << "the Python 3 executable, then restart." << std::endl;
        return false;
    }
    if (rc != 0)
    {
        OSG_FATAL << "[Valdrada] Asset download failed (exit code " << (long)rc
                  << "). See the error messages above." << std::endl;
        return false;
    }
    if (!valdradaAssetsReady(root))
    {
        OSG_FATAL << "[Valdrada] Asset script finished but required files are still missing in "
                  << root << std::endl;
        return false;
    }
    return true;
}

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

// Parses tile keys like "t_6_-18.bin" / "far_2_4.bin"; returns false for others
static bool parseTileKey(const std::string& name, const char* prefix, int& x, int& y)
{
    size_t plen = strlen(prefix);
    if (name.compare(0, plen, prefix) != 0) return false;
    size_t p = plen, end = name.rfind('.');
    if (end == std::string::npos || end <= p) return false;
    bool negative[2] = { false, false };
    int values[2] = { 0, 0 }; int idx = 0;
    for (size_t i = p; i < end; ++i)
    {
        char c = name[i];
        if (c == '_') { idx++; if (idx > 1) return false; continue; }
        if (c == '-' && values[idx] == 0) { negative[idx] = true; continue; }
        if (!isdigit(c)) return false;
        values[idx] = values[idx] * 10 + (c - '0');
    }
    x = negative[0] ? -values[0] : values[0];
    y = negative[1] ? -values[1] : values[1];
    return true;
}

static double distToRect(double px, double py, double x0, double y0, double x1, double y1)
{
    double dx = osg::maximum(osg::maximum(x0 - px, px - x1), 0.0);
    double dy = osg::maximum(osg::maximum(y0 - py, py - y1), 0.0);
    return sqrt(dx * dx + dy * dy);
}

// Time-of-day lighting presets (client/src/world/sky.js PRESETS: day / golden /
// dusk / night). `night` glows the analytic sky dome and the baked IBL with the
// city sky-glow colour, turns on bloom/lamp/vehicle glow, and darkens the fog.
struct ValdradaEnvPreset
{
    const char* name;
    double azim, elev;
    float sunR, sunG, sunB;
    float skyGain, night;
    float glowLow[3], glowHigh[3];
    float fogR, fogG, fogB;
    float fogNear, fogFar;
    float exposureComp, glowIntensity;
    bool bloom;
    float minExposure, maxExposure;
};

static const ValdradaEnvPreset kEnvPresets[] = {
    { "day",    128.0,  42.0, 3.10f, 2.95f, 2.65f, 0.55f, 0.00f,
      { 0.062f, 0.048f, 0.038f }, { 0.0125f, 0.0135f, 0.0178f },
      0.60f, 0.70f, 0.84f, 2500.0f, 45000.0f, 0.35f, 0.00f, false, 0.01f, 20.0f },
    { "golden", 205.0,  15.0, 3.50f, 2.65f, 1.70f, 0.65f, 0.08f,
      { 0.090f, 0.060f, 0.035f }, { 0.020f, 0.016f, 0.020f },
      0.75f, 0.55f, 0.38f, 1800.0f, 34000.0f, 0.35f, 0.45f, true, 0.30f, 5.0f },
    { "dusk",   262.0,  -3.0, 0.45f, 0.38f, 0.42f, 0.35f, 0.55f,
      { 0.075f, 0.060f, 0.085f }, { 0.0160f, 0.0190f, 0.0340f },
      0.20f, 0.185f, 0.24f, 1500.0f, 30000.0f, 0.40f, 0.80f, true, 0.35f, 3.5f },
    { "night",  280.0, -14.0, 0.24f, 0.28f, 0.40f, 0.12f, 1.00f,
      { 0.062f, 0.048f, 0.038f }, { 0.0125f, 0.0135f, 0.0178f },
      0.12f, 0.105f, 0.10f, 1200.0f, 24000.0f, 0.08f, 1.00f, true, 0.30f, 1.15f }
};

static const ValdradaEnvPreset* findEnvPreset(const std::string& name)
{
    for (size_t i = 0; i < sizeof(kEnvPresets) / sizeof(kEnvPresets[0]); ++i)
        if (name == kEnvPresets[i].name) return &kEnvPresets[i];
    return &kEnvPresets[0];
}

static int s_loadedCount = 0, s_failedCount = 0;
static bool s_tileHintPrinted = false;

static void loadTile(osg::Group* group, const std::string& path, const std::string& key)
{
    osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(path);
    if (!node.valid())
    {
        OSG_WARN << "[Valdrada] Failed to load " << key << std::endl;
        if (!s_tileHintPrinted) { printValdradaDataHint(path); s_tileHintPrinted = true; }
        s_failedCount++; return;
    }
    osgVerse::Pipeline::setPipelineMask(*node, DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK);
    group->addChild(node.get());
    s_loadedCount++;
    OSG_NOTICE << "[Valdrada] Loaded " << key << " (" << s_loadedCount << " tiles so far)" << std::endl;
}

// ---- Paged assembly ----------------------------------------------------------
// One PagedLOD stub per tile. The stub carries a user-defined bounding sphere
// (correct culling and eye-distance before anything is loaded) and points the
// DatabasePager at the tile file through its pseudo-extension; the file itself
// is only read when the eye enters the stub's range, and expires when it leaves.
// Half-diagonal radii: 512m tile = 362m, 2048m tile = 1448m; the range max gets
// the same margin so a tile stays resident while the eye is anywhere over it.
static const double NEAR_TILE_SIZE = 512.0, MACRO_TILE_SIZE = 2048.0;
static bool s_roadGraphUnloadEnabled = true;
static unsigned int tileIdFromXY(int x, int z)
{ return (unsigned int)(x * 10000 + z); }

// LOD ranges are 3D eye-to-center distances, but the client streams in the XZ
// plane: from a drone 900 m up, a 1024 m near radius would only reach ~1000 m
// horizontally. A FRAME event handler expands each stub's range by the current
// eye altitude so the horizontal reach stays near-r / macro-r at any height.
// (A scene update callback is not reliable here: the standard pipeline drives
// its own cull/update graph and may bypass the scene's update traversal.)
static void clearNearMask();
static void markNearMaskCell(double x, double y);
static void flushNearMask();
struct RangeStub
{
    osg::ref_ptr<osg::PagedLOD> pl;
    double base;
    double x, y;
    bool nearTile;
};

class TileRangeHandler : public osgGA::GUIEventHandler
{
public:
    TileRangeHandler(osg::Camera* cam, const std::vector<RangeStub>& stubs, bool useMask)
        : _camera(cam), _stubs(stubs), _useMask(useMask) {}

    virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&)
    {
        if (ea.getEventType() != osgGA::GUIEventAdapter::FRAME) return false;
        osg::Vec3d eye, center, up;
        if (_camera.valid()) _camera->getViewMatrixAsLookAt(eye, center, up);
        double dz2 = eye.z() * eye.z();
        if (_useMask) clearNearMask();
        for (size_t i = 0; i < _stubs.size(); ++i)
        {
            _stubs[i].pl->setRange(0, 0.0f, (float)sqrt(_stubs[i].base * _stubs[i].base + dz2));
            if (_useMask && _stubs[i].nearTile && _stubs[i].pl->getNumChildren() > 0)
                markNearMaskCell(_stubs[i].x, _stubs[i].y);
        }
        if (_useMask) flushNearMask();
        return false;
    }

private:
    osg::observer_ptr<osg::Camera> _camera;
    std::vector<RangeStub> _stubs;
    bool _useMask;
};

// Keeps the analytic sky dome centred on the eye: an infinite sky has no
// parallax, so only the dome's translation changes as the camera moves.
class SkyFollowHandler : public osgGA::GUIEventHandler
{
public:
    SkyFollowHandler(ValdradaSky sky, osg::Camera* cam) : _sky(sky), _camera(cam) {}
    virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&)
    {
        if (ea.getEventType() != osgGA::GUIEventAdapter::FRAME) return false;
        if (!_camera.valid()) return false;
        osg::Vec3d eye, center, up;
        _camera->getViewMatrixAsLookAt(eye, center, up);
        updateValdradaSky(_sky, eye);
        return false;
    }
private:
    ValdradaSky _sky;
    osg::observer_ptr<osg::Camera> _camera;
};

// Static traffic is built from the global road graph, which only fills up as
// the DatabasePager streams the first tiles in. Waiting a few frames (rather
// than parsing the tiles a second time) keeps the car layer free of duplicate
// CTL1 decoding, and the vehicles stay ordinary transforms that a later
// animation pass can drive.
class ParkedCarsHandler : public osgGA::GUIEventHandler
{
public:
    ParkedCarsHandler(osg::Group* root, const std::string& tilesDir, const std::string& modelsDir,
                      double cx, double cy, int maxCars)
        : _root(root), _tilesDir(tilesDir), _modelsDir(modelsDir),
          _cx(cx), _cy(cy), _maxCars(maxCars) {}

    virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&)
    {
        if (ea.getEventType() != osgGA::GUIEventAdapter::FRAME || _done) return false;
        if (++_frames < 20) return false;
        // Wait until enough of the graph lies around the camera: the pager
        // streams tiles in over the first seconds, and the first few edges may
        // belong to a tile far away from the requested view.
        size_t nearEdges = 0;
        const std::vector<osgVerse::Ctl1RoadEdge>& roadEdges =
            osgVerse::Ctl1RoadGraphManager::instance()->getEdges();
        for (size_t i = 0; i < roadEdges.size(); ++i)
        {
            if (roadEdges[i].pts.empty()) continue;
            const osg::Vec3& p = roadEdges[i].pts[0];
            if (fabs(p.x() - _cx) < 700.0 && fabs(p.y() - _cy) < 700.0) ++nearEdges;
        }
        if (nearEdges < 12) { if (_frames > 400) _done = true; return false; }
        _done = true;
        osg::ref_ptr<osg::Group> cars = createValdradaParkedTraffic(
            _tilesDir, _modelsDir, _cx, _cy, _maxCars, 700.0);
        if (cars.valid() && _root.valid()) _root->addChild(cars.get());
        return false;
    }

private:
    osg::observer_ptr<osg::Group> _root;
    std::string _tilesDir, _modelsDir;
    double _cx, _cy;
    int _maxCars, _frames = 0;
    bool _done = false;
};

// Drives all dynamic presentation layers from one frame clock: moving traffic
// (kinematic lane following + wheel animation), walking pedestrians, the
// 40 s signal lamp cycle and the elevated trains. The spawn/despawn centre is
// the camera's ground projection.
class DynamicActorsHandler : public osgGA::GUIEventHandler
{
public:
    DynamicActorsHandler(ValdradaTrafficSystem* traffic, ValdradaPedestrianSystem* peds,
                         ValdradaTrainSystem* trains, osg::Camera* cam)
        : _traffic(traffic), _peds(peds), _trains(trains), _camera(cam), _lastTime(-1.0) {}

    virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&)
    {
        if (ea.getEventType() != osgGA::GUIEventAdapter::FRAME) return false;
        double now = ea.getTime();
        double dt = (_lastTime < 0.0) ? 1.0 / 60.0 : (now - _lastTime);
        _lastTime = now;
        if (dt < 0.0) dt = 0.0;
        if (dt > 0.1) dt = 0.1;
        double cx = 0.0, cy = 0.0;
        if (_camera.valid())
        {
            osg::Vec3d eye, center, up;
            _camera->getViewMatrixAsLookAt(eye, center, up);
            cx = eye.x(); cy = eye.y();
        }
        // Hold the road-graph mutex while frame-side readers walk edges/nodes, so
        // pager-thread tile adds/removals cannot invalidate the containers mid-step.
        std::lock_guard<std::recursive_mutex> lock(
            osgVerse::Ctl1RoadGraphManager::instance()->mutex());
        if (_traffic) _traffic->update(dt, cx, cy);
        if (_peds) _peds->update(dt, cx, cy);
        if (_trains) _trains->update(dt);
        return false;
    }

private:
    ValdradaTrafficSystem* _traffic;
    ValdradaPedestrianSystem* _peds;
    ValdradaTrainSystem* _trains;
    osg::observer_ptr<osg::Camera> _camera;
    double _lastTime;
};

// The Times Square plaza layer is derived from the road graph, which only fills
// up as the pager streams the tiles in. Rebuild it whenever the set of plaza
// ribbons grows, so a first partial tile does not freeze an incomplete bowtie.
class TimesSquareHandler : public osgGA::GUIEventHandler
{
public:
    TimesSquareHandler(osg::Group* root) : _root(root) {}

    virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&)
    {
        if (ea.getEventType() != osgGA::GUIEventAdapter::FRAME || _frames > 1800) return false;
        if ((++_frames % 30) != 0) return false;
        int ribbons = countRibbons();
        if (ribbons == 0 || ribbons == _ribbons) return false;
        osg::ref_ptr<osg::Group> tsq = createValdradaTimesSquare();
        if (!tsq.valid()) return false;
        if (_current.valid() && _root.valid()) _root->removeChild(_current.get());
        if (_root.valid()) _root->addChild(tsq.get());
        _current = tsq.get();
        _ribbons = ribbons;
        return false;
    }

private:
    int countRibbons() const
    {
        const std::vector<osgVerse::Ctl1RoadEdge>& edges =
            osgVerse::Ctl1RoadGraphManager::instance()->getEdges();
        int n = 0;
        for (size_t i = 0; i < edges.size(); ++i)
        {
            if (!edges[i].pedestrian) continue;
            const std::vector<osg::Vec3>& pts = edges[i].pts;
            for (size_t k = 0; k < pts.size(); ++k)
            {
                if (pts[k].x() > -1330.0f && pts[k].x() < -1120.0f &&
                    pts[k].y() > -3070.0f && pts[k].y() < -2600.0f) { ++n; break; }
            }
        }
        return n;
    }

    osg::observer_ptr<osg::Group> _root, _current;
    int _frames = 0, _ribbons = -1;
};




// Fires a vertical ray at a world point once the pager has settled and prints the
// drawables it hits, parents first: the quick way to find out which layer (or
// which tile section) actually drew a patch of ground.
class SceneProbeHandler : public osgGA::GUIEventHandler
{
public:
    SceneProbeHandler(osg::Group* root, float x, float y, float z0, float z1)
        : _root(root), _x(x), _y(y), _z0(z0), _z1(z1) {}

    virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&)
    {
        if (ea.getEventType() != osgGA::GUIEventAdapter::FRAME || _done) return false;
        if (++_frames < 220) return false;
        _done = true;
        osg::ref_ptr<osgUtil::LineSegmentIntersector> lsi = new osgUtil::LineSegmentIntersector(
            osg::Vec3(_x, _y, _z0), osg::Vec3(_x, _y, _z1));
        osgUtil::IntersectionVisitor iv(lsi.get());
        if (_root.valid()) _root->accept(iv);

        OSG_NOTICE << "[Probe] (" << _x << "," << _y << ") hits: " << lsi->getIntersections().size()
                   << std::endl;
        const osgUtil::LineSegmentIntersector::Intersections& hits = lsi->getIntersections();
        int k = 0;
        for (osgUtil::LineSegmentIntersector::Intersections::const_iterator it = hits.begin();
             it != hits.end() && k < 8; ++it, ++k)
        {
            std::string path;
            const osg::NodePath& np = it->nodePath;
            for (size_t i = 0; i < np.size(); ++i)
            {
                const osg::Node* n = np[i];
                if (n && !n->getName().empty()) path += "/" + n->getName();
            }
            OSG_NOTICE << "[Probe]   z=" << it->getWorldIntersectPoint().z() << " " << path << std::endl;
        }
        return false;
    }

private:
    osg::observer_ptr<osg::Group> _root;
    float _x, _y, _z0, _z1;
    int _frames = 0; bool _done = false;
};

// Prints the building records the collector gathered around a region, so a
// layer that replaces a compiled footprint can be checked against the real data.
class BuildingDumpHandler : public osgGA::GUIEventHandler
{
public:
    BuildingDumpHandler() {}
    virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&)
    {
        if (ea.getEventType() != osgGA::GUIEventAdapter::FRAME || _done) return false;
        if (++_frames < 220) return false;
        _done = true;
        const std::vector<osgVerse::Ctl1BuildingInfo>& recs =
            osgVerse::Ctl1BuildingCollector::getBuildings();
        for (size_t i = 0; i < recs.size(); ++i)
        {
            const osgVerse::Ctl1BuildingInfo& r = recs[i];
            osg::Vec2 c(0.0f, 0.0f);
            float area2 = 0.0f;
            for (size_t k = 0; k < r.ring.size(); ++k)
            {
                const osg::Vec2& a = r.ring[k]; const osg::Vec2& b = r.ring[(k + 1) % r.ring.size()];
                c += a; area2 += a.x() * b.y() - b.x() * a.y();
            }
            if (!r.ring.empty()) c /= (float)r.ring.size();
            OSG_NOTICE << "[Bldg] c=(" << c.x() << "," << c.y() << ") h=" << r.height
                       << " area=" << fabsf(area2) * 0.5f << " base=" << r.baseY
                       << " verts=" << r.ring.size() << std::endl;
        }
        return false;
    }
private:
    int _frames = 0; bool _done = false;
};

// The billboards can only be placed once the compiled frontages around the
// square have streamed in; the collector's revision tells us when that set
// changed. Build once the set has been stable for a moment, then leave it.
class ValdradaBillboardsHandler : public osgGA::GUIEventHandler
{
public:
    ValdradaBillboardsHandler(osg::Group* root, const std::string& font,
                              const std::string& dump, int maxPanels)
        : _root(root), _font(font), _dump(dump), _maxPanels(maxPanels) {}

    virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&)
    {
        if (ea.getEventType() != osgGA::GUIEventAdapter::FRAME || _frames > 2400) return false;
        ++_frames;
        unsigned int revision = osgVerse::Ctl1BuildingCollector::getRevision();
        if (revision == 0) return false;
        if (revision != _lastRevision) { _lastRevision = revision; _stable = 0; return false; }
        if (++_stable < 25 || revision == _builtRevision) return false;

        osg::ref_ptr<osg::Group> ads = createValdradaBillboards(_font, _dump, _maxPanels);
        _builtRevision = revision;
        if (!ads.valid()) return false;
        if (_current.valid() && _root.valid()) _root->removeChild(_current.get());
        if (_root.valid()) _root->addChild(ads.get());
        _current = ads.get();
        return false;
    }

private:
    osg::observer_ptr<osg::Group> _root, _current;
    std::string _font, _dump;
    int _maxPanels, _frames = 0, _stable = 0;
    unsigned int _lastRevision = 0, _builtRevision = 0;
};

// Per-frame water uniforms (scene update callbacks are bypassed by the
// standard pipeline, so use a FRAME event handler like TileRangeHandler).
class WaterTimeHandler : public osgGA::GUIEventHandler
{
public:
    WaterTimeHandler(osg::Uniform* time, osg::Uniform* eye, osg::Camera* cam)
        : _time(time), _eye(eye), _camera(cam) {}
    virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&)
    {
        if (ea.getEventType() != osgGA::GUIEventAdapter::FRAME) return false;
        if (_time.valid()) _time->set((float)ea.getTime());
        if (_eye.valid() && _camera.valid())
        {
            osg::Vec3d eye, center, up;
            _camera->getViewMatrixAsLookAt(eye, center, up);
            _eye->set(osg::Vec3((float)eye.x(), (float)eye.y(), (float)eye.z()));
        }
        return false;
    }
private:
    osg::observer_ptr<osg::Uniform> _time, _eye;
    osg::observer_ptr<osg::Camera> _camera;
};

// Shadow budget follows the eye altitude. A fixed range that gives crisp street
// shadows (a few hundred metres) leaves an aerial view with no shadows at all,
// because everything visible is farther than the range; a range that covers the
// aerial view blurs the street. Quantised steps keep the cascade texel size
// stable while the camera moves (the shadow module snaps its radius to powers
// of two, so a continuously varying range would shimmer).
class ShadowRangeHandler : public osgGA::GUIEventHandler
{
public:
    ShadowRangeHandler(osgVerse::LightModule* light, osg::Camera* cam, double base)
        : _light(light), _camera(cam), _range(base) {}

    virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&)
    {
        if (ea.getEventType() != osgGA::GUIEventAdapter::FRAME) return false;
        if (!_light || !_camera.valid()) return false;
        osg::Vec3d eye, center, up;
        _camera->getViewMatrixAsLookAt(eye, center, up);
        // Reach through the eye to the ground and a little past it
        double want = osg::clampBetween(fabs(eye.z()) * 2.2 + 350.0, 500.0, 7000.0);
        if (want > _range * 1.35 || want < _range / 1.35)
        {
            // One 1.5x step at a time, so the texel size only changes octaves
            while (want > _range * 1.35) _range *= 1.5;
            while (want < _range / 1.35) _range /= 1.5;
            _light->setShadowMaxDistance(_range);
        }
        return false;
    }

private:
    osgVerse::LightModule* _light;
    osg::observer_ptr<osg::Camera> _camera;
    double _range;
};

// Pager expiry is the only reliable signal that a tile is really gone. The
// global road graph would otherwise keep its edges forever while the camera
// pages through the city, so each stub drops its own segment on removal.
class RoadGraphTileStub : public osg::PagedLOD
{
public:
    explicit RoadGraphTileStub(unsigned int tileId) : _tileId(tileId) {}

    virtual bool removeExpiredChildren(double expiryTime, unsigned int expiryFrame,
                                       osg::NodeList& removedChildren)
    {
        bool removed = osg::PagedLOD::removeExpiredChildren(expiryTime, expiryFrame, removedChildren);
        if (removed && s_roadGraphUnloadEnabled)
        {
            OSG_NOTICE << "[RoadGraph] unload tile " << _tileId << std::endl;
            osgVerse::Ctl1RoadGraphManager::instance()->removeSegment(_tileId);
            osgVerse::Ctl1SignalManager::instance()->removeSegment(_tileId);
            osgVerse::Ctl1LampManager::instance()->removeSegment(_tileId);
        }
        return removed;
    }

protected:
    virtual ~RoadGraphTileStub() {}
    unsigned int _tileId;
};

static osg::ref_ptr<osg::PagedLOD> makeTileStub(const std::string& file,
    double cx, double cy, double radius, double maxRange, const std::string& key,
    unsigned int tileId)
{
    osg::ref_ptr<osg::PagedLOD> pl = new RoadGraphTileStub(tileId);
    pl->setName(key);
    pl->setCenterMode(osg::LOD::USER_DEFINED_CENTER);
    pl->setCenter(osg::Vec3((float)cx, (float)cy, 0.0f));
    pl->setRadius((float)radius);
    pl->setRangeMode(osg::LOD::DISTANCE_FROM_EYE_POINT);
    pl->setFileName(0, file);
    pl->setRange(0, 0.0f, (float)maxRange);
    pl->setMinimumExpiryTime(0, 0.0);
    pl->setMinimumExpiryFrames(0, 0);
    // OVERRIDE so every node the DatabasePager grafts under this stub inherits
    // the mask: without it the loaded geometry keeps 0xffffffff and is drawn
    // into every pipeline stage (rendered dark instead of deferred-lit).
    osgVerse::Pipeline::setPipelineMask(*pl, DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK,
        osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
    return pl.release();
}

// ---- Far/near overlap handling ----------------------------------------------
// The WebGL client hides far-LoD geometry under loaded near tiles with a
// per-fragment shader mask (the NM24 material gate in materials.js); without
// it, tall far-city buildings poke through the detailed near-tile ground.
// As a CPU-side equivalent we drop far triangles falling inside loaded
// near-tile rects (512m rects align exactly with the 64m far-ground cells).
struct CoverRect { double x0, y0, x1, y1; };
static std::vector<CoverRect> s_coveredRects;

// Runtime NM24 mask: one texel per 512 m tile over x/y [-32768, 32768]. The
// Ctl1ShaderManager hands the texture to every pager-loaded macro tile, whose
// GBuffer fragment shader discards covered cells instead of z-fighting with
// the near tile. This is non-destructive: unloading a near tile simply clears
// its texel and the far geometry reappears without reloading.
static const int NEAR_MASK_SIZE = 128;
static const double NEAR_MASK_EXTENT = 32768.0;
static osg::ref_ptr<osg::Image> s_nearMaskImage;
static osg::ref_ptr<osg::Texture2D> s_nearMaskTexture;

static void initNearMask()
{
    if (s_nearMaskImage.valid()) return;
    s_nearMaskImage = new osg::Image;
    s_nearMaskImage->allocateImage(NEAR_MASK_SIZE, NEAR_MASK_SIZE, 1, GL_LUMINANCE, GL_UNSIGNED_BYTE);
    std::memset(s_nearMaskImage->data(), 0, NEAR_MASK_SIZE * NEAR_MASK_SIZE);
    s_nearMaskTexture = new osg::Texture2D(s_nearMaskImage.get());
    s_nearMaskTexture->setFilter(osg::Texture2D::MIN_FILTER, osg::Texture2D::NEAREST);
    s_nearMaskTexture->setFilter(osg::Texture2D::MAG_FILTER, osg::Texture2D::NEAREST);
    s_nearMaskTexture->setWrap(osg::Texture2D::WRAP_S, osg::Texture2D::CLAMP_TO_EDGE);
    s_nearMaskTexture->setWrap(osg::Texture2D::WRAP_T, osg::Texture2D::CLAMP_TO_EDGE);
    s_nearMaskTexture->setDataVariance(osg::Object::DYNAMIC);
    osgVerse::Ctl1ShaderManager::instance()->setNearMaskTexture(s_nearMaskTexture.get());
}

static void clearNearMask()
{
    if (s_nearMaskImage.valid())
        std::memset(s_nearMaskImage->data(), 0, NEAR_MASK_SIZE * NEAR_MASK_SIZE);
}

static void markNearMaskCell(double x, double y)
{
    if (!s_nearMaskImage.valid() || !s_nearMaskImage->data()) return;
    int ix = (int)floor((x + NEAR_MASK_EXTENT) / NEAR_TILE_SIZE);
    int iy = (int)floor((y + NEAR_MASK_EXTENT) / NEAR_TILE_SIZE);
    if (ix < 0 || iy < 0 || ix >= NEAR_MASK_SIZE || iy >= NEAR_MASK_SIZE) return;
    s_nearMaskImage->data()[iy * NEAR_MASK_SIZE + ix] = 255;
}

static void flushNearMask()
{
    if (s_nearMaskImage.valid()) s_nearMaskImage->dirty();
}

static bool pointCovered(double x, double y)
{
    for (size_t i = 0; i < s_coveredRects.size(); ++i)
    {
        const CoverRect& r = s_coveredRects[i];
        if (x >= r.x0 && x <= r.x1 && y >= r.y0 && y <= r.y1) return true;
    }
    return false;
}

static void filterFarCity(osg::Geometry* geom, osg::DrawArrays* da)
{
    osg::Vec3Array* va = dynamic_cast<osg::Vec3Array*>(geom->getVertexArray());
    if (!va || da->getCount() < 3) return;
    osg::Vec3Array* na = dynamic_cast<osg::Vec3Array*>(geom->getNormalArray());
    osg::Vec4Array* ca = dynamic_cast<osg::Vec4Array*>(geom->getColorArray());
    size_t triCount = da->getCount() / 3;
    osg::ref_ptr<osg::Vec3Array> nva = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec3Array> nna = na ? new osg::Vec3Array : NULL;
    osg::ref_ptr<osg::Vec4Array> nca = ca ? new osg::Vec4Array : NULL;
    for (size_t t = 0; t < triCount; ++t)
    {
        size_t b = t * 3;
        // drop the triangle when any vertex lies inside a loaded near tile
        if (pointCovered((*va)[b].x(), (*va)[b].y()) ||
            pointCovered((*va)[b + 1].x(), (*va)[b + 1].y()) ||
            pointCovered((*va)[b + 2].x(), (*va)[b + 2].y()))
            continue;
        for (size_t k = 0; k < 3; ++k)
        {
            nva->push_back((*va)[b + k]);
            if (nna.valid()) nna->push_back((*na)[b + k]);
            if (nca.valid()) nca->push_back((*ca)[b + k]);
        }
    }
    geom->setVertexArray(nva.get());
    if (nna.valid()) geom->setNormalArray(nna.get(), osg::Array::BIND_PER_VERTEX);
    if (nca.valid()) geom->setColorArray(nca.get(), osg::Array::BIND_PER_VERTEX);
    geom->setPrimitiveSet(0, new osg::DrawArrays(GL_TRIANGLES, 0, (GLsizei)nva->size()));
}

static void filterFarGround(osg::Geometry* geom, osg::DrawElementsUInt* de)
{
    osg::Vec3Array* va = dynamic_cast<osg::Vec3Array*>(geom->getVertexArray());
    if (!va || de->size() < 3) return;
    osg::ref_ptr<osg::DrawElementsUInt> nde = new osg::DrawElementsUInt(GL_TRIANGLES);
    for (size_t t = 0; t + 2 < de->size(); t += 3)
    {
        const osg::Vec3& v0 = (*va)[(*de)[t]];
        const osg::Vec3& v1 = (*va)[(*de)[t + 1]];
        const osg::Vec3& v2 = (*va)[(*de)[t + 2]];
        double mx = (v0.x() + v1.x() + v2.x()) / 3.0, my = (v0.y() + v1.y() + v2.y()) / 3.0;
        if (pointCovered(mx, my)) continue;  // cell inside a loaded near tile
        nde->push_back((*de)[t]); nde->push_back((*de)[t + 1]); nde->push_back((*de)[t + 2]);
    }
    geom->setPrimitiveSet(0, nde.get());
}

static void filterFarGeode(osg::Geode* geode)
{
    for (unsigned int i = 0; i < geode->getNumDrawables(); ++i)
    {
        osg::Geometry* geom = dynamic_cast<osg::Geometry*>(geode->getDrawable(i));
        if (!geom || geom->getNumPrimitiveSets() == 0) continue;
        osg::DrawArrays* da = dynamic_cast<osg::DrawArrays*>(geom->getPrimitiveSet(0));
        osg::DrawElementsUInt* de = dynamic_cast<osg::DrawElementsUInt*>(geom->getPrimitiveSet(0));
        if (da) filterFarCity(geom, da);
        else if (de) filterFarGround(geom, de);
    }
}

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments(&argc, argv);

    // Resolve/download the runtime assets before osgVerse::globalInitialize():
    // globalInitialize switches the CRT to a UTF-8 locale, under which MSVC's
    // _spawnvp() can fail with EILSEQ when spawning the Python downloader.
    std::string dataDir, assetRoot;
    bool customData = arguments.read("--data", dataDir) && !dataDir.empty();
    if (!customData)
    {
        const char* envDir = getenv("VALDRADA_TILES");
        if (envDir && envDir[0]) { dataDir = envDir; customData = true; }
        else
        {
            const char* rootEnv = getenv("VALDRADA_ROOT");
            assetRoot = (rootEnv && rootEnv[0]) ? std::string(rootEnv)
                                                : (osgVerse::ProcessAuxiliary::executableDir() + "/../valdrada");
            dataDir = assetRoot + "/tiles";
        }
    }
    if (!customData)
    {
        const char* nd = getenv("VALDRADA_NO_DOWNLOAD");
        const bool noDownload = nd && nd[0] == '1';
        if (!valdradaAssetsReady(assetRoot) && !noDownload)
        {
            if (!valdradaRunDownloader(assetRoot))
            {
                OSG_FATAL << "[Valdrada] Runtime assets are not available; cannot continue."
                          << std::endl;
                return 1;
            }
        }
    }

    osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters(osgVerse::DefaultParameters));
    osg::setNotifyHandler(new osgVerse::ConsoleHandler);
    osgVerse::updateOsgBinaryWrappers();
    // The CTL1 tile reader lives inside this application (the format is only used here), so
    // register it in-process for both the eager loads and the DatabasePager.
    osgDB::Registry::instance()->addReaderWriter(new osgVerseCtl1::ReaderWriterCtl1);

    if (!osgDB::fileExists(dataDir))
    {
        printValdradaDataHint(dataDir);
        OSG_FATAL << "[Valdrada] Tile directory not found: " << dataDir << std::endl;
        return 1;
    }

    // Match the three.js client's default spawn (Columbia, ~80 m above ground)
    // instead of an arbitrary far tile centre that starts outside near-LOD range.
    int centerTx = 1, centerTz = 5;
    arguments.read("--tile", centerTx, centerTz);
    double nearR = 1024.0, macroR = 6144.0;
    arguments.read("--near-r", nearR); arguments.read("--macro-r", macroR);
    double nearPlane = 0.4, farPlane = 22000.0, fov = 66.0;
    arguments.read("--near-plane", nearPlane); arguments.read("--far-plane", farPlane);
    arguments.read("--fov", fov);
    double homeAltitude = 80.0, homeDistance = 500.0;
    arguments.read("--home-altitude", homeAltitude);
    arguments.read("--home-distance", homeDistance);
    bool oldHome = arguments.read("--old-home");
    bool noFarMask = arguments.read("--no-far-mask");
    // The compiler extrudes the TKTS booth (and a 3 m storefront box on the
    // plaza) as ordinary shop buildings; the Times Square layer builds the red
    // glass steps on the booth's footprint instead, so those two records are
    // dropped before any tile is read (client: tsqPlaza.js tpSkipBuilding).
    bool noTimesSquare = arguments.read("--no-tsquare");
    if (!noTimesSquare)
    {
        osgVerse::Ctl1BuildingFilter::addSkip(-1157.65f, -2661.15f, 3.0f, 6.0f, 400.0f);
        osgVerse::Ctl1BuildingFilter::addSkip(-1179.2f, -2671.5f, 2.5f, 6.0f, 400.0f);
        // the brick tenement the recruiting station replaces (client tile -3_5
        // building 59)
        osgVerse::Ctl1BuildingFilter::addSkip(-1265.3f, -2920.8f, 9.0f, 10.0f, 200.0f);
    }
    // The billboards are hung on the compiled frontages around the square, so
    // the tile builder hands those records back to us as they stream in.
    // the Studio Museum's lot (w125cData.js STUDIO.skip), so the layer can be
    // checked against the compiled record before it replaces it
    // The Studio Museum's lot is ONE compiled record (ring 1977.3,-2760.8 ..
    // 2007.1,-2815.0, h 42.4 m, 1419.75 m2): the client's older 22.3 m / 930 m2
    // note is stale, so the record is matched on the values the tile really has.
    if (!arguments.read("--no-w125"))
        osgVerse::Ctl1BuildingFilter::addSkip(1982.2f, 2793.4f, 6.0f, 45.0f, 1500.0f);
    bool dumpBuildings = arguments.read("--dump-buildings");
    if (!arguments.read("--no-w125") || dumpBuildings)
        osgVerse::Ctl1BuildingCollector::addRegion(1918.0f, 2734.0f, 2038.0f, 2854.0f);
    if (dumpBuildings)
        osgVerse::Ctl1BuildingCollector::addRegion(-40.0f, -1080.0f, 110.0f, -880.0f);
    bool noBillboards = arguments.read("--no-billboards");
    std::string dumpAds; arguments.read("--dump-ads", dumpAds);
    int maxBillboards = 28; arguments.read("--billboards", maxBillboards);
    if (!noBillboards)
        osgVerse::Ctl1BuildingCollector::addRegion(-1400.0f, -3150.0f, -1050.0f, -2500.0f);
    // Sun and shadow budget. The client's measured day preset puts the sun at
    // azimuth 128 deg / elevation 42 deg (client/src/world/sky.js), which rakes
    // across the Manhattan grid instead of shining down the avenues.
    std::string timeOfDay = "day";
    arguments.read("--time-of-day", timeOfDay);
    if (arguments.read("--night")) timeOfDay = "night";
    if (arguments.read("--dusk")) timeOfDay = "dusk";
    if (arguments.read("--golden")) timeOfDay = "golden";
    double envHour = -1.0;
    if (arguments.read("--hour", envHour))
    {
        if (envHour < 5.0 || envHour >= 21.0) timeOfDay = "night";
        else if (envHour < 7.0) timeOfDay = "dusk";
        else if (envHour < 17.0) timeOfDay = "day";
        else if (envHour < 19.5) timeOfDay = "golden";
        else timeOfDay = "dusk";
    }
    const ValdradaEnvPreset* envPreset = findEnvPreset(timeOfDay);
    if (timeOfDay != envPreset->name)
    {
        OSG_WARN << "[Valdrada] unknown --time-of-day '" << timeOfDay << "', using day" << std::endl;
        timeOfDay = envPreset->name;
    }
    double sunAzimuth = envPreset->azim, sunElevation = envPreset->elev;
    arguments.read("--sun-azimuth", sunAzimuth); arguments.read("--sun-elevation", sunElevation);
    // A whole-city scene bounds 60+ km; leaving the cascades to the scene bounds
    // gives 4..16 m shadow texels, i.e. no visible shadow at all. Cap the range
    // in front of the eye instead (--shadow-distance 0 restores the old behaviour).
    double shadowDistance = 800.0;
    arguments.read("--shadow-distance", shadowDistance);
    bool noAtmosphereSky = arguments.read("--no-atmosphere-sky");
    bool noSky = arguments.read("--no-sky");
    // Static traffic (the fleet24 meshes along the road graph): the animation
    // side is not wired yet, these are standing vehicles.
    int parkedCars = 420;
    arguments.read("--parked-cars", parkedCars);
    if (arguments.read("--no-parked-cars")) parkedCars = 0;
    // Dynamic actors: moving traffic, walkers, animated signal lamps and trains.
    int movingCars = 110;
    arguments.read("--moving-cars", movingCars);
    if (arguments.read("--no-moving-traffic")) movingCars = 0;
    double movingRadius = 420.0;
    arguments.read("--moving-radius", movingRadius);
    bool noIdm = arguments.read("--no-idm");
    bool noSignals = arguments.read("--no-signals");
    int pedCount = 90;
    arguments.read("--peds", pedCount);
    if (arguments.read("--no-peds")) pedCount = 0;
    double pedRadius = 160.0;
    arguments.read("--ped-radius", pedRadius);
    bool noCrowd = arguments.read("--no-crowd");
    int crowdTemplates = 6;
    arguments.read("--crowd-templates", crowdTemplates);
    bool noTrains = arguments.read("--no-trains");
    int fleetKinds = 8;
    arguments.read("--fleet-kinds", fleetKinds);
    float skyGain = envPreset->skyGain;
    arguments.read("--sky-gain", skyGain);
    unsigned int pagerMaxLod = 600;
    arguments.read("--pager-max-lod", pagerMaxLod);
    // A/B: keep stale road-graph segments after pager expiry (old behaviour).
    if (arguments.read("--no-roadgraph-unload")) s_roadGraphUnloadEnabled = false;

    // The center of near tile (tx, tz) in osgVerse Z-up world coordinates
    double cx = centerTx * 512.0 + 256.0, cy = -(centerTz * 512.0 + 256.0);
    double userX = 0.0, userY = 0.0;
    if (arguments.read("--center", userX, userY)) { cx = userX; cy = userY; }
    OSG_NOTICE << "[Valdrada] Center = (" << cx << ", " << cy << "), near-r = " << nearR
               << " m, macro-r = " << macroR << " m, data = " << dataDir << std::endl;

    // Detail layer is read by the tile builder, so set it before any load.
    if (arguments.read("--no-building-detail"))
        osgVerse::Ctl1ShaderManager::instance()->setBuildingDetail(false);
    // Baked ground soups already carry the compiler's road semantics. The old
    // centre-line approximation ignores one-way/mouth/stop-bar rules and can
    // paint yellow dashes through junctions, so it is now an A/B opt-in.
    bool syntheticCentrelines = arguments.read("--synthetic-centrelines");
    if (syntheticCentrelines)
        osgVerse::Ctl1ShaderManager::instance()->setRoadsEnabled(true);
    if (arguments.read("--no-roads"))
        osgVerse::Ctl1ShaderManager::instance()->setRoadsEnabled(false);
    OSG_NOTICE << "[Valdrada] synthetic centre-lines = "
               << (osgVerse::Ctl1ShaderManager::instance()->isRoadsEnabled() ? "on" : "off") << std::endl;
    bool noBridges = arguments.read("--no-bridges");
    std::string onlyBridge; arguments.read("--only-bridge", onlyBridge);
    bool noElevated = arguments.read("--no-elevated");
    bool noElevatedArch = arguments.read("--no-elevated-arch");
    bool noElevatedLod = arguments.read("--no-elevated-lod");
    std::string elevatedFile; arguments.read("--elevated-file", elevatedFile);
    bool noLandmarks = arguments.read("--no-landmarks");
    std::string landmarksFile; arguments.read("--landmarks-file", landmarksFile);
    bool noPark = arguments.read("--no-park");
    bool noGroundProps = arguments.read("--no-ground-props");
    bool noGroundAO = arguments.read("--no-ground-ao");
    bool noSidewalkDetail = arguments.read("--no-sidewalk-detail");
    bool noGroundPatches = arguments.read("--no-ground-patches");
    bool noGroundRelief = arguments.read("--no-ground-relief");
    bool noAsphaltRecipe = arguments.read("--no-asphalt-recipe");
    bool noPomNormal = arguments.read("--no-pom-normal");
    bool noPuddles = arguments.read("--no-puddles");
    bool syntheticCrosswalks = arguments.read("--synthetic-crosswalks");
    if (noLandmarks) osgVerse::Ctl1ShaderManager::instance()->setLandmarksEnabled(false);
    if (noGroundProps) osgVerse::Ctl1ShaderManager::instance()->setGroundPropsEnabled(false);
    // The dataset already bakes zebra crossings into the ground soups. The old
    // procedural copies overlapped them into a white grid; keep the old layer
    // available only as an explicit A/B opt-in.
    if (syntheticCrosswalks) osgVerse::Ctl1ShaderManager::instance()->setSyntheticCrosswalksEnabled(true);
    if (noGroundAO) osgVerse::Ctl1ShaderManager::instance()->setGroundAOEnabled(false);
    if (noSidewalkDetail) osgVerse::Ctl1ShaderManager::instance()->setSidewalkDetail(false);
    if (noGroundPatches) osgVerse::Ctl1ShaderManager::instance()->setGroundPatchesEnabled(false);
    if (noGroundRelief) osgVerse::Ctl1ShaderManager::instance()->setGroundReliefEnabled(false);
    if (noAsphaltRecipe) osgVerse::Ctl1ShaderManager::instance()->setAsphaltRecipeEnabled(false);
    if (noPomNormal) osgVerse::Ctl1ShaderManager::instance()->setPomNormalEnabled(false);
    if (noPuddles) osgVerse::Ctl1ShaderManager::instance()->setPuddlesEnabled(false);
    bool furnInstancing = arguments.read("--furn-instancing");
    if (furnInstancing)
    {
        osgVerse::InstancingData* inst = osgVerse::InstancingData::instance();
        inst->setFlag(osgVerse::Instancing_Pipeline);
    }

    // Assemble the city: paged stubs by default, synchronous load with --eager
    bool eagerMode = arguments.read("--eager");
    const bool useFarMask = !eagerMode && !noFarMask;
    if (useFarMask) initNearMask();
    OSG_NOTICE << "[Valdrada] far/near shader mask = " << (useFarMask ? "on" : "off") << std::endl;
    osg::ref_ptr<osg::Group> city = new osg::Group;
    city->setName("ValdradaCity");
    unsigned int nearStubs = 0, macroStubs = 0;
    std::vector<RangeStub> rangeStubs;
    osgDB::DirectoryContents files = osgDB::getDirectoryContents(dataDir);
    for (size_t i = 0; i < files.size(); ++i)
    {
        const std::string& name = files[i];
        int tx = 0, tz = 0, mx = 0, mz = 0;
        if (parseTileKey(name, "t_", tx, tz))
        {
            if (eagerMode)
            {
                double x0 = tx * 512.0, y0 = -(tz + 1) * 512.0;
                if (distToRect(cx, cy, x0, y0, x0 + 512.0, y0 + 512.0) > nearR) continue;
                loadTile(city.get(), dataDir + "/" + name, name);
                CoverRect r = { x0, y0, x0 + 512.0, y0 + 512.0 };
                s_coveredRects.push_back(r);
            }
            else
            {
                double base = nearR + NEAR_TILE_SIZE * 0.707;
                osg::ref_ptr<osg::PagedLOD> pl = makeTileStub(
                    dataDir + "/" + name + ".verse_ctl1",
                    tx * 512.0 + 256.0, -(tz * 512.0 + 256.0),
                    NEAR_TILE_SIZE * 0.707, base, name, tileIdFromXY(tx, tz));
                RangeStub rs = { pl, base, tx * 512.0 + 256.0,
                                 -(tz * 512.0 + 256.0), true };
                rangeStubs.push_back(rs);
                city->addChild(pl.get()); nearStubs++;
            }
        }
        else if (parseTileKey(name, "far_", mx, mz))
        {
            double mx0 = mx * 2048.0 + 1024.0, my0 = -(mz * 2048.0 + 1024.0);
            if (eagerMode)
            {
                double dx = mx0 - cx, dy = my0 - cy;
                if (sqrt(dx * dx + dy * dy) > macroR) continue;
                loadTile(city.get(), dataDir + "/" + name, name);
            }
            else
            {
                double base = macroR + MACRO_TILE_SIZE * 0.707;
                osg::ref_ptr<osg::PagedLOD> pl = makeTileStub(
                    dataDir + "/" + name + ".verse_ctl1",
                    mx0, my0,                     MACRO_TILE_SIZE * 0.707, base, name, tileIdFromXY(mx, mz));
                RangeStub rs = { pl, base, mx0, my0, false };
                rangeStubs.push_back(rs);
                city->addChild(pl.get()); macroStubs++;
            }
        }
    }
    if (eagerMode)
    {
        if (s_loadedCount == 0)
        {
            printValdradaDataHint(dataDir);
            OSG_FATAL << "[Valdrada] No tile loaded, check --data/--tile/--near-r/--macro-r" << std::endl;
            return 1;
        }
        OSG_NOTICE << "[Valdrada] Assembly done: " << s_loadedCount << " tiles loaded, "
                   << s_failedCount << " failed" << std::endl;

        // Drop far geometry inside loaded near tiles (the NM24 shader equivalent;
        // only valid in eager mode, the paged near set changes with the eye)
        unsigned int macroCount = 0;
        for (unsigned int i = 0; i < city->getNumChildren(); ++i)
        {
            osg::Geode* gd = dynamic_cast<osg::Geode*>(city->getChild(i));
            if (!gd || gd->getName().compare(0, 20, "valdrada_macro_tile_") != 0) continue;
            filterFarGeode(gd); macroCount++;
        }
        OSG_NOTICE << "[Valdrada] Far/near overlap filtered on " << macroCount
                   << " macro tiles using " << s_coveredRects.size() << " near rects" << std::endl;
    }
    else
    {
        if (nearStubs + macroStubs == 0)
        {
            printValdradaDataHint(dataDir);
            OSG_FATAL << "[Valdrada] No tile stubs built, check --data" << std::endl;
            return 1;
        }
        OSG_NOTICE << "[Valdrada] Paged assembly: " << nearStubs << " near stubs, "
                   << macroStubs << " macro stubs; the DatabasePager loads by eye distance" << std::endl;
    }

    // The scene graph
    osg::ref_ptr<osg::Group> root = new osg::Group;
    root->setName("Root");
    root->addChild(city.get());

    // Static bridge geometry lives beside the tiles and is loaded once. Keeping
    // it outside 'city' avoids the eager far/near overlap filter traversing it.
    if (!noBridges)
    {
        osg::Group* bridges = createValdradaBridges(dataDir + "/bridges.json", onlyBridge);
        if (bridges) root->addChild(bridges);
    }

    // elevated.json lives next to the tiles, one directory above them.
    if (!noElevated)
    {
        if (elevatedFile.empty())
        {
            std::string baseDir = dataDir;
            while (!baseDir.empty() &&
                   (baseDir[baseDir.size() - 1] == '/' || baseDir[baseDir.size() - 1] == '\\'))
                baseDir.erase(baseDir.size() - 1);
            size_t slash = baseDir.find_last_of("/\\");
            elevatedFile = (slash == std::string::npos ? baseDir : baseDir.substr(0, slash))
                         + "/data/elevated.json";
        }
        osg::Group* elevated = createValdradaElevated(elevatedFile, !noElevatedArch,
                                                      !noElevatedLod);
        if (elevated) root->addChild(elevated);
    }

    if (!noLandmarks)
    {
        if (landmarksFile.empty())
        {
            std::string baseDir = dataDir;
            while (!baseDir.empty() &&
                   (baseDir[baseDir.size() - 1] == '/' || baseDir[baseDir.size() - 1] == '\\'))
                baseDir.erase(baseDir.size() - 1);
            size_t slash = baseDir.find_last_of("/\\");
            landmarksFile = (slash == std::string::npos ? baseDir : baseDir.substr(0, slash))
                          + "/data/landmarks.json";
        }
        osg::Group* landmarks = createValdradaLandmarks(landmarksFile);
        if (landmarks) root->addChild(landmarks);
    }

    // Bethesda Terrace: its ground edits (a cut footprint and a sunken terrain
    // grid) have to be registered before the first tile is read, the terrace
    // itself is ordinary geometry.
    bool noBethesda = arguments.read("--no-bethesda");
    if (!noBethesda)
    {
        // the compile puts the terrace's footprint down as one flat building with
        // roof equipment on it; the terrace replaces it, so the record goes
        osgVerse::Ctl1BuildingFilter::addSkip(31.3f, -976.3f, 24.0f, 9.0f, 1500.0f);
        registerValdradaBethesdaGround();
    }

    if (!noPark)
    {
        // the park layer keeps its fountain placeholder only when the full
        // Bethesda terrace is off
        osg::Group* park = createValdradaPark(noBethesda);
        if (park) root->addChild(park);
    }

    // Central Park's own scenery (lakes, canopy, outcrops, park drives). The
    // tiles only carry the park as one flat lawn: the client bakes these into
    // client/src/city/cp*.js, next to the tile directory in a source checkout.
    std::string parkSrc; arguments.read("--park-src", parkSrc);
    if (parkSrc.empty())
    {
        // New layout: <root>/tiles -> <root>/src/city. Old checkout layout:
        // client/public/tiles -> client/src/city (one directory higher).
        std::string rootDir = valdradaParentDir(dataDir);
        std::string cand1 = rootDir + "/src/city";
        std::string cand2 = valdradaParentDir(rootDir) + "/src/city";
        parkSrc = osgDB::fileExists(cand1) ? cand1 : cand2;
    }
    if (!arguments.read("--no-cp-park"))
    {
        osg::Group* cp = createValdradaCentralPark(parkSrc, !arguments.read("--no-park-water"),
                                                   !arguments.read("--no-park-flora"),
                                                   !arguments.read("--no-park-rocks"),
                                                   !arguments.read("--no-park-drives"));
        if (cp) root->addChild(cp);
    }

    // Bryant Park: the client's plan data (419 mapped trees, lawn, walks and the
    // raised fountain terrace) in its own park frame at 42nd St / Sixth Ave.
    if (!arguments.read("--no-bryant-park"))
    {
        double bpY = 3.45;
        arguments.read("--bp-ground", bpY);
        osg::Group* bp = createValdradaBryantPark(parkSrc, bpY);
        if (bp) root->addChild(bp);
    }

    // West 125th Street: the Apollo's terracotta front, marquee and blade sign,
    // and the street's vendor stands (client w125cData.js / w125cKit.js).
    if (!arguments.read("--no-w125"))
    {
        osg::Group* w125 = createValdradaW125thStreet(parkSrc);
        if (w125) root->addChild(w125);
    }

    if (!arguments.read("--no-w125e"))
    {
        osg::Group* east = createValdradaW125East();
        if (east) root->addChild(east);
    }
    if (!arguments.read("--no-w125w"))
    {
        osg::Group* west = createValdradaW125West();
        if (west) root->addChild(west);
    }

    if (!noBethesda)
    {
        osg::Group* bethesda = createValdradaBethesda();
        if (bethesda) root->addChild(bethesda);
    }

    // Resolve the elevated track file once for both the static viaduct layer and
    // the animated trains (it lives next to the tiles, one directory above).
    std::string resolvedElevatedFile = elevatedFile;
    if (resolvedElevatedFile.empty())
    {
        std::string baseDir = dataDir;
        while (!baseDir.empty() &&
               (baseDir[baseDir.size() - 1] == '/' || baseDir[baseDir.size() - 1] == '\\'))
            baseDir.erase(baseDir.size() - 1);
        size_t slash = baseDir.find_last_of("/\\");
        resolvedElevatedFile = (slash == std::string::npos ? baseDir : baseDir.substr(0, slash))
                             + "/data/elevated.json";
    }

    // The car meshes are read once at startup (GLB loading is not safe from a
    // frame handler); the layer itself is placed when the road graph is ready.
    const std::string modelsDir = valdradaParentDir(dataDir) + "/models";
    if (parkedCars > 0 || movingCars > 0)
        preloadValdradaCarPrototypes(modelsDir, fleetKinds);

    // Dynamic presentation layers: kinematic moving traffic with spinning wheels,
    // animated signal lamps, articulated walkers and elevated trains.
    ValdradaTrafficSystem dynamicTraffic(movingCars, movingRadius, movingRadius * 1.55,
                                         movingCars > 0, !noSignals, !noIdm);
    // Photoreal walkers from the peds24 assets (CARLA bodies + baked clip
    // skeletal animation, CPU skinning); falls back to procedural mannequins
    // when the assets are missing or --no-crowd is given.
    bool crowdReady = false;
    if (!noCrowd && pedCount > 0)
    {
        crowdReady = ValdradaCrowdLibrary::instance().load(modelsDir, crowdTemplates);
        OSG_NOTICE << "[Valdrada] crowd layer: "
                   << (crowdReady ? (std::to_string(ValdradaCrowdLibrary::instance().templateCount()) + " templates")
                                  : std::string("procedural fallback")) << std::endl;
    }
    ValdradaPedestrianSystem dynamicPeds(pedCount, pedRadius, pedRadius * 1.45, crowdReady);
    ValdradaTrainSystem dynamicTrains(noTrains ? std::string() : resolvedElevatedFile);
    if (dynamicTraffic.getRoot()) root->addChild(dynamicTraffic.getRoot());
    if (dynamicPeds.getRoot() && pedCount > 0) root->addChild(dynamicPeds.getRoot());
    if (dynamicTrains.getRoot() && dynamicTrains.getCarCount() > 0)
        root->addChild(dynamicTrains.getRoot());

    osg::ref_ptr<osgVerse::LightDrawable> light0 = new osgVerse::LightDrawable;
    // Unit vector towards the sun in the Z-up world (+X east, +Y north).
    double sunAz = osg::DegreesToRadians(sunAzimuth), sunEl = osg::DegreesToRadians(sunElevation);
    osg::Vec3 sunDirToSun((float)(sin(sunAz) * cos(sunEl)), (float)(cos(sunAz) * cos(sunEl)),
                          (float)sin(sunEl));
    sunDirToSun.normalize();
    light0->setColor(osg::Vec3(envPreset->sunR, envPreset->sunG, envPreset->sunB));
    OSG_NOTICE << "[Valdrada] environment preset = " << timeOfDay << " (sun azim = " << sunAzimuth
               << ", elev = " << sunElevation << ", night = " << envPreset->night << ")" << std::endl;
    light0->setDirection(-sunDirToSun);               // direction the light travels
    light0->setDirectional(true);
    osg::ref_ptr<osg::Geode> lightGeode = new osg::Geode;
    lightGeode->addDrawable(light0.get());
    root->addChild(lightGeode.get());

    // StandardPipelineParameters loads the HDR into skyboxMap; the sky box must
    // use that texture (the 3-arg setEnvironmentMap overload is for 6-face
    // cubemaps posx.<ext> ... and would silently leave the sky black here)
    osgVerse::StandardPipelineParameters params(SHADER_DIR, SKYBOX_DIR + "barcelona.hdr");
    {
        osgVerse::InstancingData* inst = osgVerse::InstancingData::get();
        params.enableInstancing = inst && inst->isEnabled();
    }
    // Cascades fitted to this distance keep street-scale shadow texels; see the
    // --shadow-distance note above. 0 keeps the old scene-bound behaviour.
    params.shadowMaxDistance = shadowDistance;
    // A little world-space PCF radius: hard 0.06 m texel edges read as stair-stepped
    // shadow boundaries on roofs and streets.
    params.shadowFilterSize = 0.35f;
    // IBL matching the visible atmosphere. The stock HDR is a street panorama
    // with a strong blue sky, which turned every shaded facade and the park
    // canopy blue; baking the same Preetham sky keeps ambient and key in the
    // same colour world (the prefiltering stages then run from this image).
    if (!noAtmosphereSky)
    {
        osg::Vec3 glowLow(envPreset->glowLow[0], envPreset->glowLow[1], envPreset->glowLow[2]);
        osg::Vec3 glowHigh(envPreset->glowHigh[0], envPreset->glowHigh[1], envPreset->glowHigh[2]);
        osg::Texture2D* env = createValdradaSkyEnvironment(sunDirToSun, skyGain, 256,
                                                           envPreset->night, glowLow, glowHigh);
        if (env) { params.skyboxMap = env; params.skyboxIBL = NULL; }
    }

    osg::ref_ptr<osgVerse::Pipeline> pipeline = new osgVerse::Pipeline;
    osg::ref_ptr<osg::Camera> postCamera = osgVerse::SkyBox::createSkyCamera();
    osgVerse::Pipeline::setPipelineMask(*postCamera, FORWARD_SCENE_MASK);
    root->addChild(postCamera.get());

    // Visible sky. The client uses the analytic Preetham dome for the day
    // preset (three.js Sky), while the stock barcelona.hdr is a street-level
    // panorama whose own buildings fill the horizon band. The atmosphere dome
    // is therefore the default; the HDR stays loaded for IBL ambient light.
    ValdradaSky skyDome;
    {
        if (!noAtmosphereSky && !noSky)
        {
            osg::Vec3 glowLow(envPreset->glowLow[0], envPreset->glowLow[1], envPreset->glowLow[2]);
            osg::Vec3 glowHigh(envPreset->glowHigh[0], envPreset->glowHigh[1], envPreset->glowHigh[2]);
            skyDome = createValdradaSky(pipeline.get(), SHADER_DIR, sunDirToSun, skyGain,
                                        15000.0f, envPreset->night, glowLow, glowHigh);
            if (skyDome.node.valid())
            {
                root->addChild(skyDome.node);
                OSG_NOTICE << "[Valdrada] atmosphere sky: azim = " << sunAzimuth
                           << " deg, elev = " << sunElevation << " deg, gain = " << skyGain
                           << ", night = " << envPreset->night << std::endl;
            }
        }
        if (!skyDome.node.valid() && !noSky)
        {
            osg::ref_ptr<osgVerse::SkyBox> skybox = new osgVerse::SkyBox(pipeline.get());
            skybox->setSkyShaders(osgDB::readShaderFile(osg::Shader::VERTEX, SHADER_DIR + "skybox.vert.glsl"),
                                  osgDB::readShaderFile(osg::Shader::FRAGMENT, SHADER_DIR + "skybox.frag.glsl"));
            if (params.skyboxMap.valid())
                skybox->setEnvironmentMap(params.skyboxMap.get(), false);
            else
                skybox->setSkyColor(osg::Vec4ub(135, 180, 220, 255));  // fallback clear sky
            postCamera->addChild(skybox.get());
        }
    }

    // Programmatic water surface (WS36 gradient-noise ripples + analytic sky
    // reflection). Forward-scene, depth-tested against the deferred city.
    osg::ref_ptr<osg::Uniform> waterTime, waterEye;
    osg::Uniform* wt = NULL; osg::Uniform* we = NULL; osg::Uniform* wn = NULL;
    if (!arguments.read("--no-water"))
    {
        // any area a layer has dug below the water level becomes a hole
        std::vector<osg::Vec4> waterHoles;
        const std::vector<valdrada::Exclusion>& excl = valdrada::exclusions();
        for (size_t i = 0; i < excl.size(); ++i)
            waterHoles.push_back(osg::Vec4(excl[i].x0, excl[i].y0, excl[i].x1, excl[i].y1));
        osg::Group* water = createValdradaWater(pipeline.get(), SHADER_DIR, sunDirToSun, wt, we, wn,
                                                waterHoles);
        if (water) { root->addChild(water); waterTime = wt; waterEye = we; }
        if (wn) wn->set(envPreset->night);
    }

    MyViewer viewer(pipeline.get());
    osgDB::DatabasePager* pager = viewer.getDatabasePager();
    if (pager) pager->setTargetMaximumNumberOfPageLOD(pagerMaxLod);  // resident tile cap
    if (!eagerMode)
        viewer.addEventHandler(new TileRangeHandler(viewer.getCamera(), rangeStubs, useFarMask));
    if (waterTime.valid())
        viewer.addEventHandler(new WaterTimeHandler(waterTime.get(), waterEye.get(), viewer.getCamera()));
    if (skyDome.node.valid())
        viewer.addEventHandler(new SkyFollowHandler(skyDome, viewer.getCamera()));
    if (parkedCars > 0)
        viewer.addEventHandler(new ParkedCarsHandler(root.get(), dataDir,
            modelsDir, cx, cy, parkedCars));
    if (movingCars > 0 || pedCount > 0 || !noSignals || !noTrains)
        viewer.addEventHandler(new DynamicActorsHandler(&dynamicTraffic, &dynamicPeds,
            &dynamicTrains, viewer.getCamera()));
    if (!noTimesSquare)
        viewer.addEventHandler(new TimesSquareHandler(root.get()));
    if (!noBillboards)
        viewer.addEventHandler(new ValdradaBillboardsHandler(
            root.get(), MISC_DIR + "LXGWFasmartGothic.ttf", dumpAds, maxBillboards));
    if (dumpBuildings)
        viewer.addEventHandler(new BuildingDumpHandler);
    if (getenv("VALDRADA_PROBE"))
    {
        float px = 0.0f, py = 0.0f;
        if (sscanf(getenv("VALDRADA_PROBE"), "%f,%f", &px, &py) == 2)
        {
            OSG_NOTICE << "[Valdrada] probe at (" << px << "," << py << ")" << std::endl;
            viewer.addEventHandler(new SceneProbeHandler(root.get(), px, py, 80.0f, -20.0f));
        }
    }
    viewer.addEventHandler(new osgViewer::StatsHandler);
    viewer.addEventHandler(new osgViewer::WindowSizeHandler);
    viewer.addEventHandler(new osgGA::StateSetManipulator(viewer.getCamera()->getOrCreateStateSet()));
    viewer.setCameraManipulator(new osgGA::TrackballManipulator);
    viewer.setSceneData(root.get());
    viewer.setThreadingModel(osgViewer::Viewer::SingleThreaded);

    // Home the camera on a low oblique drone view, like the client's Explorer:
    // eye above the requested tile centre, looking a few hundred metres north.
    // The old macro-radius aerial view kept the eye outside every near-tile LOD
    // range, so first launch only had the coarse macro city. --old-home restores
    // that framing for A/B; --tile/--center still override the point of interest.
    {
        osg::Vec3d center, eye;
        double radius = 0.0;
        if (oldHome || eagerMode)
        {
            center = osg::Vec3d(cx, cy, 0.0);
            radius = macroR * 0.75;
            if (eagerMode)
            {
                const osg::BoundingSphere& bs = city->getBound();
                center = bs.center();
                radius = osg::maximum((double)bs.radius(), 400.0);
            }
            osg::Vec3d dir(1.0, -1.0, 0.9); dir.normalize();
            eye = center + dir * radius;
        }
        else
        {
            eye = osg::Vec3d(cx, cy, homeAltitude);
            center = eye + osg::Vec3d(0.0, -homeDistance, -homeAltitude);
            radius = homeDistance;
        }
        osg::Matrixd lookAt = osg::Matrixd::lookAt(eye, center, osg::Vec3d(0.0, 0.0, 1.0));
        osgGA::CameraManipulator* cm = viewer.getCameraManipulator();
        if (cm)
        {
            cm->setHomePosition(eye, center, osg::Vec3d(0.0, 0.0, 1.0), false);
            cm->setByInverseMatrix(lookAt);
        }
        // FRAME handlers (TileRangeHandler, WaterTimeHandler) read the camera
        // before the manipulator's update traversal. Write the pose once here so
        // first-frame paging starts at the city rather than at the world origin.
        if (!eagerMode && viewer.getCamera()) viewer.getCamera()->setViewMatrix(lookAt);
        OSG_NOTICE << "[Valdrada] Home: center = " << center << ", eye = " << eye
                   << ", radius = " << radius << std::endl;
    }

    int screenNo = 0; arguments.read("--screen", screenNo);
    viewer.setUpViewOnSingleScreen(screenNo);
    viewer.setRealizeOperation(new osgVerse::RealizeOperation(false));

    params.enablePostEffects = true; params.enableAO = true; params.enableUserInput = true;
    params.enableGI = false;  // a city-scale scene gains little from SSGI here
    // Rail/road sections are dense triangle soups; without GBuffer MSAA their
    // sub-pixel lines alias into heavy moire at aerial views. Default 4x, with
    // --msaa-off / --msaa-8x / --msaa-16x for A/B.
    params.coverageSamples = osgVerse::Pipeline::COVERAGE_SAMPLES_4X;
    if (arguments.read("--msaa-off")) params.coverageSamples = 0;
    if (arguments.read("--msaa-8x")) params.coverageSamples = osgVerse::Pipeline::COVERAGE_SAMPLES_8X;
    if (arguments.read("--msaa-16x")) params.coverageSamples = osgVerse::Pipeline::COVERAGE_SAMPLES_16X;
    // Screen-space contact shadow is off by default for city-scale aerial views:
    // its depth ray march mistakes large roof/street depth steps for contact and
    // darkens the whole frame. Opt in with --contact-shadow for street-level use.
    if (arguments.read("--contact-shadow"))
        { params.contactShadowLength = 0.55f; params.contactShadowStrength = 0.35f; }
    if (arguments.read("--no-shadows")) params.shadowNumber = 0;
    if (arguments.read("--no-ssao")) params.enableAO = false;
    if (arguments.read("--no-posteffects")) params.enablePostEffects = false;
    // Bloom in a daytime city mostly catches bright white roofs/sky, producing
    // large washed-out patches; keep it opt-in for night/emissive scenes.
    params.enableBloom = envPreset->bloom;
    if (arguments.read("--bloom")) params.enableBloom = true;
    if (arguments.read("--no-bloom")) params.enableBloom = false;
    if (arguments.read("--no-exposure")) params.enableExposure = false;
    if (noSky) params.useDeferredSky = false;

    // Match the three.js FOV and give the initial projection a sane near/far.
    // OSG's per-frame near/far calculation stays in charge: an application clamp
    // callback made the G-Buffer depth disagree with the matrices recorded for
    // deferred passes, which blacked out the whole city.
    if (nearPlane > 0.0 && viewer.getCamera())
    {
        double aspect = 16.0 / 9.0, znear = 0.0, zfar = 0.0, currentFov = fov;
        if (!viewer.getCamera()->getProjectionMatrixAsPerspective(currentFov, aspect, znear, zfar))
            zfar = farPlane;
        viewer.getCamera()->setProjectionMatrixAsPerspective(fov, aspect, nearPlane, farPlane);
        viewer.getCamera()->setNearFarRatio(nearPlane / farPlane);
        OSG_NOTICE << "[Valdrada] initial frustum: fov = " << fov
                   << ", near = " << nearPlane << ", far = " << farPlane << std::endl;
    }
    setupStandardPipeline(pipeline.get(), &viewer, params);
    initValdradaGlow(pipeline.get());
    setValdradaGlowIntensity(envPreset->glowIntensity);

    int furnSlots[3] = { pipeline->getInstancingAttributeSlot(0),
                         pipeline->getInstancingAttributeSlot(1),
                         pipeline->getInstancingAttributeSlot(2) };
    if (furnInstancing && furnSlots[0] >= 0)
    {
        osgVerse::InstancingData* inst = osgVerse::InstancingData::instance();
        inst->setSlots(furnSlots[0], furnSlots[1], furnSlots[2]);
    }
    OSG_NOTICE << "[Valdrada] instancing enabled=" << pipeline->isInstancingEnabled()
               << " slots=" << furnSlots[0] << "," << furnSlots[1] << "," << furnSlots[2]
               << std::endl;

    // V5 cinematic grade: all values are stock pipeline uniforms, no new shader.
    // --no-cinematic keeps the stock neutral look for A/B comparison.
    if (!arguments.read("--no-cinematic") && params.enablePostEffects)
    {
        // A: colour grading on the Final display stage.
        osgVerse::Pipeline::Stage* finalStage = pipeline->getStage("Final");
        if (finalStage)
        {
            if (osg::Uniform* u = finalStage->getUniform("ColorAttribute"))
                u->set(osg::Vec3(1.03f, 1.14f, 1.04f));
            // Cool shadows + warm highlights needs two colour-balance passes; with
            // one uniform we choose midtones slightly cool for a filmic split.
            if (osg::Uniform* u = finalStage->getUniform("ColorBalance"))
                u->set(osg::Vec3(-0.030f, -0.005f, 0.05f));
            if (osg::Uniform* u = finalStage->getUniform("ColorBalanceMode")) u->set(1);
            if (osg::Uniform* u = finalStage->getUniform("VignetteRadius")) u->set(1.2f);
            if (osg::Uniform* u = finalStage->getUniform("VignetteDarkness")) u->set(0.06f);
            // B: aerial perspective — clear to 2.5km, pale blue haze beyond, so
            // distant boroughs and the sky's horizon meet instead of the old
            // warm grey wash that also greyed out the analytic sky dome.
            if (osg::Uniform* u = finalStage->getUniform("FogDistance"))
                u->set(osg::Vec2(envPreset->fogNear, envPreset->fogFar));
            if (osg::Uniform* u = finalStage->getUniform("FogColor"))
                u->set(osg::Vec3(envPreset->fogR, envPreset->fogG, envPreset->fogB));
        }
        // C: bloom + exposure — slightly higher threshold so only real lights
        // glow, stronger bloom, and a mild EV lift.
        osgVerse::Pipeline::Stage* brighting = pipeline->getStage("Brighting");
        if (brighting)
        {
            if (osg::Uniform* u = brighting->getUniform("BrightnessThreshold")) u->set(1.10f);
            if (osg::Uniform* u = brighting->getUniform("BrightnessKnee")) u->set(0.25f);
        }
        osgVerse::Pipeline::Stage* blooming = pipeline->getStage("Blooming");
        if (blooming)
        {
            if (osg::Uniform* u = blooming->getUniform("BloomFactor")) u->set(1.10f);
        }
        osgVerse::ExposureController* ec = pipeline->getExposureController();
        if (ec)
        {
            ec->setCompensation(envPreset->exposureComp);
            ec->setExposureLimits(envPreset->minExposure, envPreset->maxExposure);
        }
    }

    // The GBuffer program only exists after setupStandardPipeline(). Register it
    // once so tiles loaded later by the DatabasePager build their own program
    // variants; retrofit covers the --eager path where tiles are already built.
    if (!arguments.read("--no-ctl-shader"))
    {
        osgVerse::Pipeline::Stage* gbufferStage = pipeline->getStage("GBuffer");
        osgVerse::Ctl1ShaderManager::instance()->setBaseGbufferProgram(
            gbufferStage ? gbufferStage->getProgram() : NULL);
        if (arguments.read("--ctl-shader-smoke"))
            osgVerse::Ctl1ShaderManager::instance()->setSmokeTest(true);
        float pomScale = 0.012f;
        if (arguments.read("--ctl-pom", pomScale))
            osgVerse::Ctl1ShaderManager::instance()->setPomScale(pomScale);
        float bumpScale = 16.0f;
        if (arguments.read("--ctl-bump", bumpScale))
            osgVerse::Ctl1ShaderManager::instance()->setBumpScale(bumpScale);
        float puddleStrength = 0.25f;
        if (arguments.read("--puddle-strength", puddleStrength))
            osgVerse::Ctl1ShaderManager::instance()->setPuddleStrength(puddleStrength);
        if (arguments.read("--night-puddles"))
            osgVerse::Ctl1ShaderManager::instance()->setPuddleStrength(1.0f);
        osgVerse::retrofitCtl1GroundShaders(root.get());
    }

    osgVerse::ShadowModule* shadow = static_cast<osgVerse::ShadowModule*>(pipeline->getModule("Shadow"));
    if (shadow && shadow->getFrustumGeode())
    {
        osgVerse::Pipeline::setPipelineMask(*shadow->getFrustumGeode(), FORWARD_SCENE_MASK);
        root->addChild(shadow->getFrustumGeode());
    }
    osgVerse::LightModule* light = static_cast<osgVerse::LightModule*>(pipeline->getModule("Light"));
    if (light) { light->setMainLight(light0.get(), "Shadow"); light->setShadowMaxDistance(shadowDistance); }
    if (light && shadowDistance > 0.0)
        viewer.addEventHandler(new ShadowRangeHandler(light, viewer.getCamera(), shadowDistance));

    // Agent-mode automation: --agent (or --ai) --agent-frames N --agent-output PREFIX --agent-eye/center ...
    bool dumpRoadGraph = arguments.read("--dump-roadgraph");
    osgVerse::configureViewerForAgent(arguments, &viewer);
    while (!viewer.done()) viewer.frame();
    if (dumpRoadGraph)
    {
        osgVerse::Ctl1RoadGraphManager* rg = osgVerse::Ctl1RoadGraphManager::instance();
        size_t nSig = 0, nOut = 0;
        const std::vector<osgVerse::Ctl1RoadNode>& nodes = rg->getNodes();
        for (size_t i = 0; i < nodes.size(); ++i)
        { if (nodes[i].signal) ++nSig; nOut += nodes[i].out.size(); }
        OSG_NOTICE << "[RoadGraph] edges=" << rg->getEdgeCount()
                   << " nodes=" << rg->getNodeCount() << " outLinks=" << nOut
                   << " signals=" << nSig << std::endl;
    }
    return osgVerse::getAgentExitCode();
}
