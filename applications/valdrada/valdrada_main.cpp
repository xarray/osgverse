#include PREPENDED_HEADER
#include <osg/io_utils>
#include <osg/ComputeBoundsVisitor>
#include <osg/MatrixTransform>
#include <osgDB/ReadFile>
#include <osgDB/FileUtils>
#include <osgGA/StateSetManipulator>
#include <osgGA/TrackballManipulator>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>

#include <pipeline/SkyBox.h>
#include <pipeline/ShaderLibrary.h>
#include <pipeline/Pipeline.h>
#include <pipeline/LightModule.h>
#include <pipeline/ShadowModule.h>
#include <pipeline/Utilities.h>
#include <readerwriter/Utilities.h>
#include <wrappers/Export.h>
#include <iostream>
#include <sstream>
#include <ctype.h>

#ifdef OSG_LIBRARY_STATIC
USE_OSG_PLUGINS()
USE_VERSE_PLUGINS()
USE_VERSE_WRAPPERS()
#endif

// valdrada city viewer: assembles the compiled city tiles of the valdrada dataset
// (D:/Projects/osgVerse/TODO/valdrada/client/public/tiles) into a static scene.
// Near tiles (t_<tx>_<tz>.bin, 512m, CTL1 near schema) are loaded around a center
// tile within --near-r metres; macro tiles (far_<mx>_<mz>.bin, 2048m far LoD)
// within --macro-r metres fill in the rest of the skyline. All tiles are in one
// absolute planar coordinate system (origin in each tile header), so a plain
// osg::Group is enough to align them; osgDB routes .bin to the verse_terrain
// plugin via the extension alias set up by globalInitialize().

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

static int s_loadedCount = 0, s_failedCount = 0;

static void loadTile(osg::Group* group, const std::string& path, const std::string& key)
{
    osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(path);
    if (!node.valid())
    { OSG_WARN << "[Valdrada] Failed to load " << key << std::endl; s_failedCount++; return; }
    osgVerse::Pipeline::setPipelineMask(*node, DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK);
    group->addChild(node.get());
    s_loadedCount++;
    OSG_NOTICE << "[Valdrada] Loaded " << key << " (" << s_loadedCount << " tiles so far)" << std::endl;
}

// ---- Far/near overlap handling ----------------------------------------------
// The WebGL client hides far-LoD geometry under loaded near tiles with a
// per-fragment shader mask (the NM24 material gate in materials.js); without
// it, tall far-city buildings poke through the detailed near-tile ground.
// As a CPU-side equivalent we drop far triangles falling inside loaded
// near-tile rects (512m rects align exactly with the 64m far-ground cells).
struct CoverRect { double x0, y0, x1, y1; };
static std::vector<CoverRect> s_coveredRects;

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
    osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters(osgVerse::DefaultParameters));
    osg::setNotifyHandler(new osgVerse::ConsoleHandler);
    osgVerse::updateOsgBinaryWrappers();

    std::string dataDir;
    if (!arguments.read("--data", dataDir) || dataDir.empty())
    {
        const char* envDir = getenv("VALDRADA_TILES");
        dataDir = envDir ? envDir : "D:/Projects/osgVerse/TODO/valdrada/client/public/tiles";
    }
    if (!osgDB::fileExists(dataDir))
    { OSG_FATAL << "[Valdrada] Tile directory not found: " << dataDir << std::endl; return 1; }

    int centerTx = 6, centerTz = 8;
    arguments.read("--tile", centerTx, centerTz);
    double nearR = 1024.0, macroR = 6144.0;
    arguments.read("--near-r", nearR); arguments.read("--macro-r", macroR);

    // The center of near tile (tx, tz) in osgVerse Z-up world coordinates
    double cx = centerTx * 512.0 + 256.0, cy = -(centerTz * 512.0 + 256.0);
    double userX = 0.0, userY = 0.0;
    if (arguments.read("--center", userX, userY)) { cx = userX; cy = userY; }
    OSG_NOTICE << "[Valdrada] Center = (" << cx << ", " << cy << "), near-r = " << nearR
               << " m, macro-r = " << macroR << " m, data = " << dataDir << std::endl;

    // Assemble the city
    osg::ref_ptr<osg::Group> city = new osg::Group;
    city->setName("ValdradaCity");
    osgDB::DirectoryContents files = osgDB::getDirectoryContents(dataDir);
    for (size_t i = 0; i < files.size(); ++i)
    {
        const std::string& name = files[i];
        int tx = 0, tz = 0, mx = 0, mz = 0;
        if (parseTileKey(name, "t_", tx, tz))
        {
            double x0 = tx * 512.0, y0 = -(tz + 1) * 512.0;
            if (distToRect(cx, cy, x0, y0, x0 + 512.0, y0 + 512.0) > nearR) continue;
            loadTile(city.get(), dataDir + "/" + name, name);
            CoverRect r = { x0, y0, x0 + 512.0, y0 + 512.0 };
            s_coveredRects.push_back(r);
        }
        else if (parseTileKey(name, "far_", mx, mz))
        {
            double mx0 = mx * 2048.0 + 1024.0, my0 = -(mz * 2048.0 + 1024.0);
            double dx = mx0 - cx, dy = my0 - cy;
            if (sqrt(dx * dx + dy * dy) > macroR) continue;
            loadTile(city.get(), dataDir + "/" + name, name);
        }
    }
    if (s_loadedCount == 0)
    { OSG_FATAL << "[Valdrada] No tile loaded, check --data/--tile/--near-r/--macro-r" << std::endl; return 1; }
    OSG_NOTICE << "[Valdrada] Assembly done: " << s_loadedCount << " tiles loaded, "
               << s_failedCount << " failed" << std::endl;

    // Drop far geometry inside loaded near tiles (the NM24 shader equivalent)
    {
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

    // The scene graph
    osg::ref_ptr<osg::Group> root = new osg::Group;
    root->setName("Root"); root->addChild(city.get());

    osg::ref_ptr<osgVerse::LightDrawable> light0 = new osgVerse::LightDrawable;
    light0->setColor(osg::Vec3(1.5f, 1.5f, 1.2f));
    light0->setDirection(osg::Vec3(0.35f, 0.35f, -1.0f));  // an oblique city sun
    light0->setDirectional(true);
    osg::ref_ptr<osg::Geode> lightGeode = new osg::Geode;
    lightGeode->addDrawable(light0.get());
    root->addChild(lightGeode.get());

    // StandardPipelineParameters loads the HDR into skyboxMap; the sky box must
    // use that texture (the 3-arg setEnvironmentMap overload is for 6-face
    // cubemaps posx.<ext> ... and would silently leave the sky black here)
    osgVerse::StandardPipelineParameters params(SHADER_DIR, SKYBOX_DIR + "barcelona.hdr");

    osg::ref_ptr<osgVerse::Pipeline> pipeline = new osgVerse::Pipeline;
    osg::ref_ptr<osg::Camera> postCamera = osgVerse::SkyBox::createSkyCamera();
    osgVerse::Pipeline::setPipelineMask(*postCamera, FORWARD_SCENE_MASK);
    root->addChild(postCamera.get());

    osg::ref_ptr<osgVerse::SkyBox> skybox = new osgVerse::SkyBox(pipeline.get());
    {
        skybox->setSkyShaders(osgDB::readShaderFile(osg::Shader::VERTEX, SHADER_DIR + "skybox.vert.glsl"),
                              osgDB::readShaderFile(osg::Shader::FRAGMENT, SHADER_DIR + "skybox.frag.glsl"));
        if (params.skyboxMap.valid())
            skybox->setEnvironmentMap(params.skyboxMap.get(), false);
        else
            skybox->setSkyColor(osg::Vec4ub(135, 180, 220, 255));  // fallback clear sky
        postCamera->addChild(skybox.get());
    }

    MyViewer viewer(pipeline.get());
    viewer.addEventHandler(new osgViewer::StatsHandler);
    viewer.addEventHandler(new osgViewer::WindowSizeHandler);
    viewer.addEventHandler(new osgGA::StateSetManipulator(viewer.getCamera()->getOrCreateStateSet()));
    viewer.setCameraManipulator(new osgGA::TrackballManipulator);
    viewer.setSceneData(root.get());
    viewer.setThreadingModel(osgViewer::Viewer::SingleThreaded);

    // Home the camera on the loaded city bounding box: an oblique 35-degree view
    {
        const osg::BoundingSphere& bs = city->getBound();
        osg::Vec3d center = bs.center();
        osg::Vec3d dir(1.0, -1.0, 0.9); dir.normalize();
        double radius = osg::maximum((double)bs.radius(), 400.0);
        osg::Vec3d eye = center + dir * radius * 2.2;
        osgGA::CameraManipulator* cm = viewer.getCameraManipulator();
        if (cm)
        {
            cm->setHomePosition(eye, center, osg::Vec3d(0.0, 0.0, 1.0), false);
            cm->setByInverseMatrix(osg::Matrixd::lookAt(eye, center, osg::Vec3d(0.0, 0.0, 1.0)));
        }
        OSG_NOTICE << "[Valdrada] Scene bound: center = " << center << ", radius = " << radius << std::endl;
    }

    int screenNo = 0; arguments.read("--screen", screenNo);
    viewer.setUpViewOnSingleScreen(screenNo);
    viewer.setRealizeOperation(new osgVerse::RealizeOperation(false));

    params.enablePostEffects = true; params.enableAO = true; params.enableUserInput = true;
    params.enableGI = false;  // a city-scale scene gains little from SSGI here
    if (arguments.read("--no-shadows")) params.shadowNumber = 0;
    if (arguments.read("--no-ssao")) params.enableAO = false;
    if (arguments.read("--no-posteffects")) params.enablePostEffects = false;
    if (arguments.read("--no-bloom")) params.enableBloom = false;
    if (arguments.read("--no-exposure")) params.enableExposure = false;
    if (arguments.read("--no-sky")) { params.useDeferredSky = false; postCamera->removeChild(skybox.get()); }
    setupStandardPipeline(pipeline.get(), &viewer, params);

    osgVerse::ShadowModule* shadow = static_cast<osgVerse::ShadowModule*>(pipeline->getModule("Shadow"));
    if (shadow && shadow->getFrustumGeode())
    {
        osgVerse::Pipeline::setPipelineMask(*shadow->getFrustumGeode(), FORWARD_SCENE_MASK);
        root->addChild(shadow->getFrustumGeode());
    }
    osgVerse::LightModule* light = static_cast<osgVerse::LightModule*>(pipeline->getModule("Light"));
    if (light) light->setMainLight(light0.get(), "Shadow");

    // Agent-mode automation: --agent-frames N --agent-output PREFIX --agent-eye/center ...
    osgVerse::configureViewerForAgent(arguments, &viewer);
    while (!viewer.done()) viewer.frame();
    return 0;
}
