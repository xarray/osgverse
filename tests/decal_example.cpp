#include <osg/io_utils>
#include <osg/Camera>
#include <osg/ComputeBoundsVisitor>
#include <osg/Depth>
#include <osg/Geometry>
#include <osg/Geode>
#include <osg/ShapeDrawable>
#include <osg/MatrixTransform>
#include <osg/Texture2D>
#include <osg/Viewport>
#include <osgDB/ReadFile>
#include <osgGA/TrackballManipulator>
#include <osgGA/StateSetManipulator>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>
#include <pipeline/DecalModule.h>
#include <pipeline/Pipeline.h>
#include <pipeline/Utilities.h>
#include <readerwriter/Utilities.h>
#include <cmath>
#include <iostream>
#include <vector>

//#include <microprofile.h>
#ifndef _DEBUG
#include <backward.hpp>  // for better debug info
namespace backward { backward::SignalHandling sh; }
#endif

#ifdef OSG_LIBRARY_STATIC
USE_OSG_PLUGINS()
USE_VERSE_PLUGINS()
#endif
USE_GRAPICSWINDOW_IMPLEMENTATION(SDL)
USE_GRAPICSWINDOW_IMPLEMENTATION(GLFW)

namespace
{
    // Deterministic value noise for a repeatable random terrain
    float hashNoise(int x, int y)
    {
        unsigned int h = (unsigned int)(x * 73856093) ^ (unsigned int)(y * 19349663);
        h = (h ^ (h >> 13)) * 1274126177u; h ^= h >> 16;
        return (float)(h & 0xFFFFu) / 65535.0f;
    }

    float valueNoise(float x, float y)
    {
        int xi = (int)std::floor(x), yi = (int)std::floor(y);
        float tx = x - xi, ty = y - yi;
        tx = tx * tx * (3.0f - 2.0f * tx); ty = ty * ty * (3.0f - 2.0f * ty);
        float v00 = hashNoise(xi, yi), v10 = hashNoise(xi + 1, yi);
        float v01 = hashNoise(xi, yi + 1), v11 = hashNoise(xi + 1, yi + 1);
        return (v00 * (1.0f - tx) + v10 * tx) * (1.0f - ty)
             + (v01 * (1.0f - tx) + v11 * tx) * ty;
    }

    float terrainHeight(float x, float y)
    {
        float h = 0.0f, amp = 1.0f, freq = 0.012f;
        for (int i = 0; i < 4; ++i)
        {
            h += valueNoise(x * freq + 11.3f * i, y * freq - 7.1f * i) * amp;
            amp *= 0.5f; freq *= 2.1f;
        }
        return (h - 0.9f) * 22.0f + std::sin(x * 0.04f) * std::cos(y * 0.035f) * 3.0f;
    }

    osg::Vec3 terrainNormal(float x, float y, float eps = 0.5f)
    {
        float dx = (terrainHeight(x + eps, y) - terrainHeight(x - eps, y)) / (2.0f * eps);
        float dy = (terrainHeight(x, y + eps) - terrainHeight(x, y - eps)) / (2.0f * eps);
        return osg::Vec3(-dx, -dy, 1.0f) / 1.0f;  // normalize below
    }

    osg::Node* createRandomTerrain(float size, int cells)
    {
        const int n = cells + 1;
        osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array(n * n);
        osg::ref_ptr<osg::Vec3Array> normals = new osg::Vec3Array(n * n);
        osg::ref_ptr<osg::Vec4Array> colors = new osg::Vec4Array(n * n);
        const osg::Vec3 toSun = osg::Vec3(-0.4f, -0.55f, 0.83f);
        const float step = size / static_cast<float>(cells);

        for (int j = 0; j < n; ++j)
        {
            for (int i = 0; i < n; ++i)
            {
                float x = -0.5f * size + i * step;
                float y = -0.5f * size + j * step;
                float z = terrainHeight(x, y);
                osg::Vec3 normal = terrainNormal(x, y); normal.normalize();

                float hn = osg::clampBetween((z + 12.0f) / 24.0f, 0.0f, 1.0f);
                osg::Vec4 lowColor(0.18f, 0.36f, 0.16f, 1.0f);
                osg::Vec4 highColor(0.52f, 0.48f, 0.38f, 1.0f);
                osg::Vec4 color = lowColor * (1.0f - hn) + highColor * hn;
                float ndl = osg::maximum(normal * toSun, 0.0f);
                float shade = 0.28f + 0.72f * ndl;
                color.set(color.r() * shade, color.g() * shade, color.b() * shade, 1.0f);

                (*vertices)[j * n + i] = osg::Vec3(x, y, z);
                (*normals)[j * n + i] = normal;
                (*colors)[j * n + i] = color;
            }
        }

        osg::ref_ptr<osg::DrawElementsUInt> indices =
            new osg::DrawElementsUInt(GL_TRIANGLES, cells * cells * 6);
        unsigned int k = 0;
        for (int j = 0; j < cells; ++j)
        {
            for (int i = 0; i < cells; ++i)
            {
                const unsigned int a = j * n + i;
                (*indices)[k++] = a; (*indices)[k++] = a + 1; (*indices)[k++] = a + n;
                (*indices)[k++] = a + n; (*indices)[k++] = a + 1; (*indices)[k++] = a + n + 1;
            }
        }

        osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
        geom->setVertexArray(vertices.get());
        geom->setNormalArray(normals.get(), osg::Array::BIND_PER_VERTEX);
        geom->setColorArray(colors.get(), osg::Array::BIND_PER_VERTEX);
        geom->addPrimitiveSet(indices.get());
        geom->setUseDisplayList(false); geom->setUseVertexBufferObjects(true);

        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->addDrawable(geom.get());
        geode->getOrCreateStateSet()->setAttributeAndModes(
            osgVerse::createDefaultProgram(""), osg::StateAttribute::ON);
        return geode.release();
    }

    void appendBox(osg::Vec3Array* vertices, osg::Vec3Array* normals, osg::Vec4Array* colors,
                   const osg::Vec3& center, const osg::Vec3& half,
                   const osg::Vec4& color = osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f))
    {
        osg::Vec3 corners[8];
        for (int z = 0; z < 2; ++z)
            for (int y = 0; y < 2; ++y)
                for (int x = 0; x < 2; ++x)
                    corners[x + 2 * y + 4 * z] = center + osg::Vec3(
                        (x ? half.x() : -half.x()), (y ? half.y() : -half.y()),
                        (z ? half.z() : -half.z()));

        const int faces[6][4] = {
            { 1, 3, 7, 5 }, { 4, 6, 2, 0 },  // +X, -X
            { 2, 6, 7, 3 }, { 0, 1, 5, 4 },  // +Y, -Y
            { 4, 5, 7, 6 }, { 0, 2, 3, 1 }   // +Z, -Z
        };
        const osg::Vec3 faceNormals[6] = {
            osg::Vec3(1.0f, 0.0f, 0.0f), osg::Vec3(-1.0f, 0.0f, 0.0f),
            osg::Vec3(0.0f, 1.0f, 0.0f), osg::Vec3(0.0f, -1.0f, 0.0f),
            osg::Vec3(0.0f, 0.0f, 1.0f), osg::Vec3(0.0f, 0.0f, -1.0f)
        };
        for (int f = 0; f < 6; ++f)
        {
            const int* i = faces[f];
            const int order[6] = { i[0], i[1], i[2], i[0], i[2], i[3] };
            for (int k = 0; k < 6; ++k)
            {
                vertices->push_back(corners[order[k]]);
                normals->push_back(faceNormals[f]);
                if (colors) colors->push_back(color);
            }
        }
    }

    osg::Node* createObstacles(float size)
    {
        osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array;
        osg::ref_ptr<osg::Vec3Array> normals = new osg::Vec3Array;
        osg::ref_ptr<osg::Vec4Array> colors = new osg::Vec4Array;

        struct Rock { float x, y, sx, sy, sz; osg::Vec4 color; };
        const Rock rocks[] = {
            { -28.0f, 30.0f, 12.0f, 10.0f, 22.0f, osg::Vec4(0.42f, 0.40f, 0.38f, 1.0f) },
            {  32.0f, 18.0f,  9.0f, 11.0f, 18.0f, osg::Vec4(0.46f, 0.43f, 0.39f, 1.0f) },
            {   8.0f,-34.0f, 14.0f,  9.0f, 16.0f, osg::Vec4(0.38f, 0.37f, 0.36f, 1.0f) },
            { -42.0f,-24.0f, 10.0f, 10.0f, 24.0f, osg::Vec4(0.43f, 0.41f, 0.37f, 1.0f) },
            {  48.0f,-30.0f, 11.0f, 12.0f, 20.0f, osg::Vec4(0.40f, 0.38f, 0.35f, 1.0f) }
        };
        for (size_t i = 0; i < sizeof(rocks) / sizeof(rocks[0]); ++i)
        {
            const Rock& r = rocks[i];
            osg::Vec3 center(r.x, r.y, terrainHeight(r.x, r.y) + r.sz * 0.5f - 1.0f);
            appendBox(vertices.get(), normals.get(), colors.get(),
                      center, osg::Vec3(r.sx, r.sy, r.sz) * 0.5f, r.color);
        }

        osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
        geom->setVertexArray(vertices.get());
        geom->setNormalArray(normals.get(), osg::Array::BIND_PER_VERTEX);
        geom->setColorArray(colors.get(), osg::Array::BIND_PER_VERTEX);
        geom->addPrimitiveSet(new osg::DrawArrays(GL_TRIANGLES, 0, vertices->size()));
        geom->setUseDisplayList(false); geom->setUseVertexBufferObjects(true);

        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->addDrawable(geom.get());
        geode->getOrCreateStateSet()->setAttributeAndModes(
            osgVerse::createDefaultProgram(""), osg::StateAttribute::ON);
        return geode.release();
    }

    osg::Node* createFallbackAircraft()
    {
        // Simple vertex/normal mesh used only when no OSG sample cessna model can be found
        osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array;
        osg::ref_ptr<osg::Vec3Array> normals = new osg::Vec3Array;
        osg::ref_ptr<osg::Vec4Array> colors = new osg::Vec4Array;
        appendBox(vertices.get(), normals.get(), colors.get(), osg::Vec3(0.0f, 0.0f, 0.0f),
                  osg::Vec3(5.0f, 0.7f, 0.7f), osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f));
        appendBox(vertices.get(), normals.get(), colors.get(), osg::Vec3(0.0f, 0.0f, 0.2f),
                  osg::Vec3(1.1f, 6.0f, 0.125f), osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f));
        appendBox(vertices.get(), normals.get(), colors.get(), osg::Vec3(-4.2f, 0.0f, 0.9f),
                  osg::Vec3(0.9f, 2.3f, 0.11f), osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f));
        appendBox(vertices.get(), normals.get(), colors.get(), osg::Vec3(-4.4f, 0.0f, 1.8f),
                  osg::Vec3(0.9f, 0.11f, 1.1f), osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f));

        osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
        geom->setVertexArray(vertices.get());
        geom->setNormalArray(normals.get(), osg::Array::BIND_PER_VERTEX);
        geom->setColorArray(colors.get(), osg::Array::BIND_PER_VERTEX);
        geom->addPrimitiveSet(new osg::DrawArrays(GL_TRIANGLES, 0, vertices->size()));
        geom->setUseDisplayList(false); geom->setUseVertexBufferObjects(true);

        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->setName("FallbackAircraft");
        geode->addDrawable(geom.get());
        return geode.release();
    }

    osg::Node* loadAircraft(const std::string& requested)
    {
        std::vector<std::string> files;
        if (!requested.empty()) files.push_back(requested);
        files.push_back("cessna.osg");
        files.push_back("cessna.osgb");
        files.push_back("cessna.osgt");
        files.push_back(BASE_DIR + "/models/cessna.osg");
        for (size_t i = 0; i < files.size(); ++i)
        {
            osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(files[i]);
            if (node.valid())
            {
                std::cout << "[decal_example] Aircraft model: " << files[i] << std::endl;
                return node.release();
            }
        }
        OSG_WARN << "[decal_example] No cessna model found, using placeholder aircraft"
                 << std::endl;
        return createFallbackAircraft();
    }

    osg::Program* createDecalModelProgram()
    {
        const char* vsCode = {
            "void main()\n"
            "{\n"
            "    gl_Position = VERSE_MATRIX_MVP * osg_Vertex;\n"
            "}\n"
        };
        const char* fsCode = {
            "uniform vec4 DecalBaseColor;\n"
            "VERSE_FS_OUT vec4 fragData;\n"
            "void main()\n"
            "{\n"
            "    fragData = DecalBaseColor;\n"
            "    VERSE_FS_FINAL(fragData);\n"
            "}\n"
        };
        int cxtVer = 0, glslVer = 0; osgVerse::guessOpenGLVersions(cxtVer, glslVer);
        osg::ref_ptr<osg::Shader> vs = new osg::Shader(osg::Shader::VERTEX, vsCode);
        osg::ref_ptr<osg::Shader> fs = new osg::Shader(osg::Shader::FRAGMENT, fsCode);
        osgVerse::Pipeline::createShaderDefinitions(vs.get(), cxtVer, glslVer);
        osgVerse::Pipeline::createShaderDefinitions(fs.get(), cxtVer, glslVer);
        osg::ref_ptr<osg::Program> prog = new osg::Program;
        prog->addShader(vs.get()); prog->addShader(fs.get());
        return prog.release();
    }

    void configureAircraftState(osg::StateSet* ss, osg::Program* prog,
                                const osg::Vec4& color, bool depthTest)
    {
        ss->setAttributeAndModes(prog, osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
        ss->setMode(GL_LIGHTING, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
        ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
        ss->setMode(GL_DEPTH_TEST, (depthTest ? osg::StateAttribute::ON : osg::StateAttribute::OFF)
                    | osg::StateAttribute::OVERRIDE);
        ss->addUniform(new osg::Uniform("DecalBaseColor", color));
    }

    // Copies the main camera setup to a nested camera rendered after the decal composite.
    class CameraCopyCallback : public osg::NodeCallback
    {
    public:
        CameraCopyCallback(osg::Camera* src, osg::Camera* dst) : _src(src), _dst(dst) {}
        virtual void operator()(osg::Node* node, osg::NodeVisitor* nv)
        {
            osg::ref_ptr<osg::Camera> src, dst;
            if (_src.lock(src) && _dst.lock(dst) && src.valid() && dst.valid())
            {
                dst->setViewMatrix(src->getViewMatrix());
                dst->setProjectionMatrix(src->getProjectionMatrix());
                osg::Viewport* svp = src->getViewport();
                if (svp)
                {
                    osg::Viewport* dvp = dst->getViewport();
                    if (!dvp) dst->setViewport(new osg::Viewport(*svp));
                    else if (dvp->x() != svp->x() || dvp->y() != svp->y() ||
                             dvp->width() != svp->width() || dvp->height() != svp->height())
                        *dvp = *svp;
                }
            }
            if (node && nv) traverse(node, nv);
        }

    protected:
        osg::observer_ptr<osg::Camera> _src, _dst;
    };

    class DecalViewer : public osgViewer::Viewer
    {
    public:
        DecalViewer(double fovDeg = 45.0, double zn = 0.5, double zf = 800.0)
        :   _fov(fovDeg), _near(zn), _far(zf) {}

        void updateProjection()
        {
            osg::Camera* cam = getCamera();
            if (!cam) return;
            osg::Viewport* vp = cam->getViewport();
            double aspect = (vp && vp->height() > 0.0) ? vp->width() / vp->height() : 1.0;
            cam->setProjectionMatrixAsPerspective(_fov, aspect, _near, _far);
        }

        virtual void updateTraversal()
        {
            osgViewer::Viewer::updateTraversal();
            updateProjection();
        }

    protected:
        double _fov, _near, _far;
    };
}

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments = osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    osg::setNotifyHandler(new osgVerse::ConsoleHandler);

    float terrainSize = 200.0f; arguments.read("--terrain-size", terrainSize);
    float decalBias = 0.05f; arguments.read("--decal-bias", decalBias);
    float resolutionScale = 1.0f; arguments.read("--resolution-scale", resolutionScale);
    float intensity = 0.95f; arguments.read("--intensity", intensity);
    bool noDepthTest = arguments.read("--no-depth-test");
    bool noComposite = arguments.read("--no-composite");
    std::string modelFile; arguments.read("--model", modelFile);
    float fixedTime = -1.0f; arguments.read("--time", fixedTime);
    bool noObstacles = arguments.read("--no-obstacles");
    bool noBody = arguments.read("--no-body");
    float projectorSize = 28.0f; arguments.read("--projector-size", projectorSize);
    int cells = 192; arguments.read("--terrain-cells", cells);
    if (cells < 8) cells = 8;
    int decalRes = (int)osg::clampBetween(1024.0f * resolutionScale, 128.0f, 2048.0f);

    osg::ref_ptr<osg::Group> root = new osg::Group;
    root->setName("DecalExampleRoot");
    osg::ref_ptr<osg::Group> mainScene = new osg::Group;
    mainScene->setName("DecalMainScene");
    mainScene->addChild(createRandomTerrain(terrainSize, cells));
    if (!noObstacles) mainScene->addChild(createObstacles(terrainSize));

    osg::ref_ptr<osg::Node> aircraft = loadAircraft(modelFile);
    osg::BoundingSphere bs = aircraft->getBound();
    float aircraftScale = (bs.valid() && bs.radius() > 1e-4f) ? (18.0f / bs.radius()) : 1.0f;
    osg::Vec3 aircraftCenter = bs.valid() ? bs.center() : osg::Vec3(0.0f, 0.0f, 0.0f);

    osg::ref_ptr<osg::Program> modelProgram = createDecalModelProgram();
    osg::ref_ptr<osg::MatrixTransform> decalAircraftMT = new osg::MatrixTransform;
    decalAircraftMT->setName("DecalCessna");
    decalAircraftMT->addChild(aircraft.get());
    configureAircraftState(decalAircraftMT->getOrCreateStateSet(), modelProgram.get(),
                           osg::Vec4(1.0f, 0.72f, 0.22f, 0.95f), true);

    osg::ref_ptr<osg::MatrixTransform> bodyAircraftMT = new osg::MatrixTransform;
    bodyAircraftMT->setName("BodyCessna");
    bodyAircraftMT->addChild(aircraft.get());
    configureAircraftState(bodyAircraftMT->getOrCreateStateSet(), modelProgram.get(),
                           osg::Vec4(0.25f, 0.55f, 0.95f, 1.0f), true);

    // A deferred-decal style projector looking straight down: the aircraft is rendered from
    // the projector view into a decal map, and scene points reconstructed from the main depth
    // are projected into the same volume to sample it. The resulting projection is painted on
    // the terrain below the aircraft instead of looking like the aircraft body itself.
    osg::ref_ptr<osgVerse::DecalModule> decal = new osgVerse::DecalModule("Decal", NULL);
    decal->setMode(osgVerse::DecalModule::Projector);
    decal->setDecalScene(decalAircraftMT.get());
    decal->setDecalResolution(decalRes, decalRes);
    decal->setDepthBias(decalBias);
    decal->setIntensity(intensity);
    if (noDepthTest) decal->setDepthTestEnabled(false);
    if (noComposite) decal->setCompositeEnabled(false);

    // Render the real aircraft body after the decal composite with depth test against the main
    // scene, so the ground projection and the flying model are both visible and distinct.
    osg::ref_ptr<osg::Camera> bodyCamera;
    osg::ref_ptr<osg::Node> bodySyncNode;
    if (!noBody)
    {
        bodyCamera = new osg::Camera;
        bodyCamera->setName("DecalBodyCamera");
        bodyCamera->setClearMask(0);
        bodyCamera->setRenderOrder(osg::Camera::POST_RENDER, 10001);
        bodyCamera->setReferenceFrame(osg::Transform::ABSOLUTE_RF);
        bodyCamera->setComputeNearFarMode(osg::Camera::DO_NOT_COMPUTE_NEAR_FAR);
        bodyCamera->setAllowEventFocus(false);
        bodyCamera->setImplicitBufferAttachmentMask(0, 0);
        osg::StateSet* bss = bodyCamera->getOrCreateStateSet();
        bss->setMode(GL_DEPTH_TEST, osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
        bss->setAttributeAndModes(new osg::Depth(osg::Depth::LEQUAL, 0.0, 1.0, true),
            osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
        bss->setMode(GL_BLEND, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
        bodyCamera->addChild(bodyAircraftMT.get());

        bodySyncNode = new osg::Node;
        bodySyncNode->setName("BodySync");
        root->addChild(bodySyncNode.get());
    }
    root->addChild(mainScene.get());
    root->addChild(decal->getStandaloneRoot());
    if (bodyCamera.valid()) root->addChild(bodyCamera.get());

    DecalViewer viewer(45.0, 0.5, 800.0);
    if (bodySyncNode.valid())
        bodySyncNode->setCullCallback(new CameraCopyCallback(viewer.getCamera(), bodyCamera.get()));
    // The standalone decal sync node updates camera matrices during cull, so keep cull and draw
    // synchronized (SingleThreaded) instead of letting OSG spawn a separate draw thread
    viewer.setThreadingModel(osgViewer::Viewer::SingleThreaded);
    viewer.getCamera()->setComputeNearFarMode(osg::Camera::DO_NOT_COMPUTE_NEAR_FAR);
    viewer.addEventHandler(new osgViewer::StatsHandler);
    viewer.addEventHandler(new osgViewer::WindowSizeHandler);
    viewer.addEventHandler(new osgGA::StateSetManipulator(viewer.getCamera()->getOrCreateStateSet()));

    osg::ref_ptr<osgGA::TrackballManipulator> manipulator = new osgGA::TrackballManipulator;
    osg::Vec3 eye(0.0f, -122.0f, 86.0f), center(0.0f, 0.0f, 0.0f), up(0.0f, 0.0f, 1.0f);
    manipulator->setHomePosition(eye, center, up, false);
    viewer.setCameraManipulator(manipulator.get());
    viewer.setSceneData(root.get());
    viewer.setUpViewOnSingleScreen(0);
    viewer.realize();
    decal->setMainCamera(viewer.getCamera());

    osgVerse::configureViewerForAgent(arguments, &viewer);

    std::cout << "[decal_example] Projector decal test: terrain=" << terrainSize
              << ", cells=" << cells << ", projectorSize=" << projectorSize
              << ", map=" << decalRes << ", resolutionScale=" << resolutionScale << std::endl;

    unsigned int frameNumber = 0;
    while (!viewer.done())
    {
        // Frame-based time keeps captures deterministic for A/B comparison
        double t = (fixedTime >= 0.0f) ? fixedTime : (frameNumber / 60.0); ++frameNumber;
        float angle = static_cast<float>(t * 0.35);
        float radius = terrainSize * 0.23f;
        float px = std::cos(angle) * radius, py = std::sin(angle) * radius;
        float pz = terrainHeight(px, py) + 14.0f + 5.0f * std::sin(static_cast<float>(t) * 1.1f);

        osg::Matrix world = osg::Matrix::translate(-aircraftCenter)
                          * osg::Matrix::scale(aircraftScale, aircraftScale, aircraftScale)
                          * osg::Matrix::rotate(0.25f * std::sin(static_cast<float>(t) * 1.3f),
                                                osg::X_AXIS)
                          * osg::Matrix::rotate(angle + osg::PI_2, osg::Z_AXIS)
                          * osg::Matrix::translate(px, py, pz);
        decalAircraftMT->setMatrix(world);
        bodyAircraftMT->setMatrix(world);

        osg::Vec3 projEye(px, py, pz + 50.0f), projLook(px, py, pz - 1.0f);
        osg::Matrix projView = osg::Matrix::lookAt(projEye, projLook, osg::Vec3(0.0f, 1.0f, 0.0f));
        osg::Matrix projProj = osg::Matrix::ortho(
            -projectorSize, projectorSize, -projectorSize, projectorSize, 1.0f, 140.0f);
        decal->setProjectorMatrices(projView, projProj);
        viewer.frame();
    }
    return osgVerse::getAgentExitCode();
}
