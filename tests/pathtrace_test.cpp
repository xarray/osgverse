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

#include <osg/Geometry>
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

static osg::Geometry* makeQuad(const osg::Vec3& corner, const osg::Vec3& widthVec,
                               const osg::Vec3& heightVec, osgVerse::PathTracingMaterial* mat)
{
    osg::Geometry* geom = osg::createTexturedQuadGeometry(corner, widthVec, heightVec);
    geom->getOrCreateStateSet()->setAttribute(mat);
    return geom;
}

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

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments =
        osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());

    osg::ref_ptr<osg::Node> scene = createCornellScene();
    if (!scene.valid()) return 1;

    osgViewer::Viewer viewer;
    viewer.getCamera()->setClearColor(osg::Vec4(0.0f, 0.0f, 0.0f, 1.0f));
    viewer.addEventHandler(new osgViewer::StatsHandler);
    viewer.addEventHandler(new osgViewer::WindowSizeHandler);
    viewer.addEventHandler(new osgGA::StateSetManipulator(viewer.getCamera()->getOrCreateStateSet()));
    osgGA::TrackballManipulator* trackball = new osgGA::TrackballManipulator;
    trackball->setHomePosition(osg::Vec3(0.0f, 2.5f, 2.3f), osg::Vec3(0.0f, 2.5f, 0.0f),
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
    pipeline->setExposure(4.0f);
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
    osgVerse::configureViewerForAgent(arguments, &viewer);
    return viewer.run();
}
