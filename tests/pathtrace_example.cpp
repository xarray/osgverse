/* osgVerse, a complete 3D engine solution based on OpenSceneGraph.
 * Copyright (C) 2006-2026 osgVerse Development Team
 *
 * This library is open source and may be redistributed and/or modified under
 * the terms of the OpenSceneGraph Public License (OSGPL) version 0.0 or
 * (at your option) any later version.  The full license is in LICENSE file
 * included with this distribution, and on the openscenegraph.org website.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * OpenSceneGraph Public License for more details.
*/

#include <osg/Version>
#include <osg/Geode>
#include <osg/Geometry>
#include <osgDB/ReadFile>
#include <fstream>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>
#include <osgGA/TrackballManipulator>
#include <osgGA/StateSetManipulator>
#include <pipeline/Utilities.h>
#include <pipeline/PipelinePathTracing.h>
#include <readerwriter/Utilities.h>

/* A Cornell-box style test scene for the path-tracing pipeline: five walls
 * (left red, right green), an emissive ceiling panel and three boxes. Every
 * geometry carries an osgVerse::PathTracingMaterial in its StateSet. All quads
 * are wound so their face normals point into the room (width ^ height). */

#if OSG_VERSION_GREATER_THAN(3, 3, 0)
static osg::Geometry* makeQuad(const osg::Vec3& corner, const osg::Vec3& widthVec,
                               const osg::Vec3& heightVec, osgVerse::PathTracingMaterial* mat)
{
    osg::Geometry* geom = osg::createTexturedQuadGeometry(corner, widthVec, heightVec);
    geom->getOrCreateStateSet()->setAttribute(mat);
    return geom;
}
#else
// osg::Geometry is not an osg::Node before OSG 3.4, so wrap it in a Geode to add to a Group
static osg::Node* makeQuad(const osg::Vec3& corner, const osg::Vec3& widthVec,
                           const osg::Vec3& heightVec, osgVerse::PathTracingMaterial* mat)
{
    osg::ref_ptr<osg::Geometry> geom = osg::createTexturedQuadGeometry(corner, widthVec, heightVec);
    geom->getOrCreateStateSet()->setAttribute(mat);
    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->addDrawable(geom.get());
    return geode.release();
}
#endif

static void addBox(osg::Group* parent, const osg::Vec3& center, const osg::Vec3& size,
                   const osg::Vec4& albedo, float roughness, float metallic)
{
    osg::Vec3 h = size * 0.5f;
    // per face: normal n and tangent axes (u, v) with u ^ v = n
    const osg::Vec3 nTable[6] = { osg::Vec3(0, 0, -1), osg::Vec3(0, 0, 1),
                                  osg::Vec3(0, -1, 0), osg::Vec3(0, 1, 0),
                                  osg::Vec3(-1, 0, 0), osg::Vec3(1, 0, 0) };
    const osg::Vec3 uTable[6] = { osg::Vec3(0, 1, 0), osg::Vec3(1, 0, 0),
                                  osg::Vec3(1, 0, 0), osg::Vec3(0, 0, 1),
                                  osg::Vec3(0, 0, 1), osg::Vec3(0, 1, 0) };
    const osg::Vec3 vTable[6] = { osg::Vec3(1, 0, 0), osg::Vec3(0, 1, 0),
                                  osg::Vec3(0, 0, 1), osg::Vec3(1, 0, 0),
                                  osg::Vec3(0, 1, 0), osg::Vec3(0, 0, 1) };
    for (int f = 0; f < 6; ++f)
    {
        const osg::Vec3& n = nTable[f];
        osg::Vec3 u(uTable[f].x() * h.x(), uTable[f].y() * h.y(), uTable[f].z() * h.z());
        osg::Vec3 v(vTable[f].x() * h.x(), vTable[f].y() * h.y(), vTable[f].z() * h.z());
        osg::Vec3 fc(center.x() + n.x() * h.x(), center.y() + n.y() * h.y(),
                     center.z() + n.z() * h.z());
        osgVerse::PathTracingMaterial* mat = new osgVerse::PathTracingMaterial;
        mat->setAlbedo(albedo); mat->setRoughness(roughness); mat->setMetallic(metallic);
        parent->addChild(makeQuad(fc - u - v, u * 2.0f, v * 2.0f, mat));
    }
}

static osg::Node* createCornellScene()
{
    osg::ref_ptr<osg::Group> scene = new osg::Group;
    const float W = 2.5f, H = 5.0f, D = 2.5f;

    osgVerse::PathTracingMaterial* gray = new osgVerse::PathTracingMaterial;
    gray->setAlbedo(osg::Vec4(0.7f, 0.7f, 0.7f, 1.0f)); gray->setRoughness(1.0f);
    osgVerse::PathTracingMaterial* red = new osgVerse::PathTracingMaterial;
    red->setAlbedo(osg::Vec4(0.7f, 0.2f, 0.2f, 1.0f)); red->setRoughness(1.0f);
    osgVerse::PathTracingMaterial* green = new osgVerse::PathTracingMaterial;
    green->setAlbedo(osg::Vec4(0.2f, 0.7f, 0.2f, 1.0f)); green->setRoughness(1.0f);

    // Floor (+Y) and ceiling (-Y)
    scene->addChild(makeQuad(osg::Vec3(-W, 0, -D), osg::Vec3(0, 0, 2 * D),
                             osg::Vec3(2 * W, 0, 0), gray));
    scene->addChild(makeQuad(osg::Vec3(-W, H, -D), osg::Vec3(2 * W, 0, 0),
                             osg::Vec3(0, 0, 2 * D), gray));

    // Back wall (+Z), left (red, +X) and right (green, -X) walls
    scene->addChild(makeQuad(osg::Vec3(-W, 0, -D), osg::Vec3(2 * W, 0, 0),
                             osg::Vec3(0, H, 0), gray));
    scene->addChild(makeQuad(osg::Vec3(-W, 0, -D), osg::Vec3(0, H, 0),
                             osg::Vec3(0, 0, 2 * D), red));
    scene->addChild(makeQuad(osg::Vec3(W, 0, -D), osg::Vec3(0, 0, 2 * D),
                             osg::Vec3(0, H, 0), green));

    // Emissive ceiling panel (the area light of the scene, facing down)
    osgVerse::PathTracingMaterial* lightMat = new osgVerse::PathTracingMaterial;
    lightMat->setAlbedo(osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f));
    lightMat->setEmission(osg::Vec4(1.0f, 0.92f, 0.82f, 25.0f));
    scene->addChild(makeQuad(osg::Vec3(-0.8f, H - 0.02f, -0.8f), osg::Vec3(1.6f, 0, 0),
                             osg::Vec3(0, 0, 1.6f), lightMat));

    // Two tall diffuse boxes and a metallic one
    osg::ref_ptr<osg::Group> boxes = new osg::Group;
    addBox(boxes.get(), osg::Vec3(-1.0f, 1.0f, -1.0f), osg::Vec3(1.6f, 2.0f, 1.6f),
           osg::Vec4(0.75f, 0.72f, 0.65f, 1.0f), 0.9f, 0.0f);
    addBox(boxes.get(), osg::Vec3(1.1f, 0.75f, 0.6f), osg::Vec3(1.4f, 1.5f, 1.4f),
           osg::Vec4(0.75f, 0.72f, 0.65f, 1.0f), 0.9f, 0.0f);
    addBox(boxes.get(), osg::Vec3(1.1f, 2.25f, 0.6f), osg::Vec3(1.4f, 1.5f, 1.4f),
           osg::Vec4(0.95f, 0.85f, 0.6f, 1.0f), 0.3f, 1.0f);
    scene->addChild(boxes.get());
    return scene.release();
}

static bool ptFileExists(const std::string& f)
{ std::ifstream fs(f.c_str(), std::ios::binary); return fs.good(); }

// Regression helper (--pt-orbit): rotate the camera every frame like a mouse drag,
// to verify that resetting the progressive accumulation never blows out the image
class CameraOrbitHandler : public osgGA::GUIEventHandler
{
public:
    CameraOrbitHandler(osgGA::TrackballManipulator* m) : _manip(m) {}
    bool handle(const osgGA::GUIEventAdapter&, osgGA::GUIActionAdapter&) override
    {
        if (_manip.valid())
        {
            osg::Matrix m = _manip->getMatrix();
            m.postMult(osg::Matrix::rotate(0.012, osg::Vec3(0.0f, 1.0f, 0.0f)));
            _manip->setByMatrix(m);
        }
        return false;
    }
    osg::observer_ptr<osgGA::TrackballManipulator> _manip;
};

/** The default traced scene: a textured GLTF (converted from the GLSL-PathTracer
 *  teapot scene, see work/pt_scene_convert.py) plus a programmatic emissive area
 *  light panel overhead, because the source scene relies on an environment map */
static osg::Node* createTeapotScene(const std::string& file)
{
    // The source tree keeps models under assets/models, the installed SDK under models/
    std::string bare = file;
    if (bare.compare(0, 7, "assets/") == 0) bare = bare.substr(7);
    std::string resolved;
    static const char* prefixes[] = { "", "../", "../../", "../../../", "../../../../../" };
    for (int i = 0; i < 5 && resolved.empty(); ++i)
    {
        std::string c1 = std::string(prefixes[i]) + file;
        if (ptFileExists(c1)) { resolved = c1; break; }
        if (bare != file)
        {
            std::string c2 = std::string(prefixes[i]) + bare;
            if (ptFileExists(c2)) { resolved = c2; break; }
        }
    }
    if (resolved.empty()) resolved = file;
    osg::ref_ptr<osg::Node> model = osgDB::readNodeFile(resolved);
    if (!model.valid())
    {
        OSG_WARN << "[PathTrace] Cannot load " << resolved << std::endl;
        return NULL;
    }

    // osgVerse's GLTF loader converts the spec's Y-up to OSG Z-up (Rx(+90)). Undo it
    // here so the traced scene, camera and light panel share the same world axes
    osg::ref_ptr<osg::MatrixTransform> axisFix = new osg::MatrixTransform;
    axisFix->setMatrix(osg::Matrix::rotate(-osg::PI_2, osg::Vec3(1.0f, 0.0f, 0.0f)));
    axisFix->addChild(model.get());

    osg::ref_ptr<osg::Group> scene = new osg::Group;
    scene->addChild(axisFix.get());

    // Emissive ceiling panel (the area light of the scene, facing down). The teapot
    // sits on a floor at y = 0 and is about 6 units tall, so put the panel at y = 9
    osgVerse::PathTracingMaterial* lightMat = new osgVerse::PathTracingMaterial;
    lightMat->setAlbedo(osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f));
    lightMat->setEmission(osg::Vec4(1.0f, 0.92f, 0.82f, 8.0f));
    scene->addChild(makeQuad(osg::Vec3(-2.0f, 9.0f, -2.0f), osg::Vec3(4.0f, 0, 0),
                             osg::Vec3(0, 0, 4.0f), lightMat));
    return scene.release();
}

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments =
        osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());

    bool useCornell = arguments.read("--cornell");
    std::string sceneFile = "assets/models/PathTrace/teapot.gltf";
    arguments.read("--scene", sceneFile);
    osg::ref_ptr<osg::Node> scene;
    if (useCornell)
        scene = createCornellScene();
    else
    {
        scene = createTeapotScene(sceneFile);
        if (!scene.valid())
        {   // fall back to the built-in Cornell box so the test always runs
            OSG_WARN << "[PathTrace] Falling back to the Cornell box scene" << std::endl;
            useCornell = true;
            scene = createCornellScene();
        }
    }
    if (!scene.valid()) return 1;

    osgViewer::Viewer viewer;
    viewer.getCamera()->setClearColor(osg::Vec4(0.0f, 0.0f, 0.0f, 1.0f));
    viewer.addEventHandler(new osgViewer::StatsHandler);
    viewer.addEventHandler(new osgViewer::WindowSizeHandler);
    viewer.addEventHandler(new osgGA::StateSetManipulator(viewer.getCamera()->getOrCreateStateSet()));
    osgGA::TrackballManipulator* trackball = new osgGA::TrackballManipulator;
    if (useCornell)
        trackball->setHomePosition(osg::Vec3(0.0f, 2.5f, 2.3f), osg::Vec3(0.0f, 2.5f, 0.0f),
                                   osg::Vec3(0.0f, 1.0f, 0.0f));
    else
        trackball->setHomePosition(osg::Vec3(14.0f, 8.0f, 0.0f), osg::Vec3(0.0f, 2.5f, 0.0f),
                                   osg::Vec3(0.0f, 1.0f, 0.0f));
    viewer.setCameraManipulator(trackball);
    viewer.setSceneData(scene.get());
    viewer.setThreadingModel(osgViewer::Viewer::SingleThreaded);
    viewer.setRealizeOperation(new osgVerse::RealizeOperation);
    viewer.setUpViewOnSingleScreen();

    // The path tracer needs a modern GL context; realize first, then query the actual
    // driver versions (see forward_pbr_test for the same logic)
    osg::ref_ptr<osgVerse::RealizeOperation> realizeOp = new osgVerse::RealizeOperation;
    viewer.setRealizeOperation(realizeOp.get());
    viewer.realize();
    viewer.getCamera()->setProjectionMatrixAsPerspective(
        60.0, (double)viewer.getCamera()->getViewport()->width() /
              viewer.getCamera()->getViewport()->height(), 0.1, 100.0);
    int cxtVer = 0, glslVer = 0;
    osgVerse::guessOpenGLVersions(cxtVer, glslVer);
    osg::GraphicsContext* gc = viewer.getCamera()->getGraphicsContext();
    int winW = 1280, winH = 800;
    if (gc && gc->getTraits())
    { winW = gc->getTraits()->width; winH = gc->getTraits()->height; }

    osg::ref_ptr<osgVerse::PipelinePathTracing> pipeline =
        new osgVerse::PipelinePathTracing(cxtVer, glslVer);
    // Upgrade to the versions actually reported by the runtime driver (GL 4.6 / GLSL 460
    // on modern hardware), which may be far above the compile-time default of the build
    if (realizeOp->getVersionData()) pipeline->setVersionData(realizeOp->getVersionData());
    pipeline->setScene(scene.get());
    pipeline->setSkyColor(osg::Vec3(0.02f, 0.02f, 0.025f));
    pipeline->setMaxBounces(4);
    pipeline->setExposure(useCornell ? 1.5f : 2.0f);
    // Real-time OIDN denoising is enabled by default when the dependency is compiled
    // in; --pt-no-denoise restores the raw progressive image for A/B comparison
    if (arguments.read("--pt-no-denoise")) pipeline->setDenoiseEnabled(false);
    OSG_NOTICE << "[PathTrace] Denoising: "
               << (!pipeline->isDenoiseAvailable() ? "unavailable (no OIDN)"
                   : (pipeline->isDenoiseEnabled() ? "on" : "off (requested)"))
               << std::endl;
    if (!pipeline->setup(&viewer, winW, winH, gc))
    {
        OSG_FATAL << "[PathTrace] Failed to set up the path-tracing pipeline" << std::endl;
        return -1;
    }
    OSG_NOTICE << "[PathTrace] Scene: " << pipeline->getNumTriangles() << " triangles, "
               << pipeline->getNumLights() << " light triangles" << std::endl;

    // The scene is traced from CPU-side data, not rasterized: hide it from all the
    // camera cull traversals. The extractor uses setNodeMaskOverride(~0u), so it
    // still sees every mesh. Only the full-screen display stage remains visible
    scene->setNodeMask(0);


    // Optional automation for AI agent / scripted testing: set the view, capture and quit
    if (arguments.read("--pt-orbit")) viewer.addEventHandler(new CameraOrbitHandler(trackball));
    osgVerse::configureViewerForAgent(arguments, &viewer);
    return viewer.run();
}
