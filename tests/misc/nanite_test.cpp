#include PREPENDED_HEADER
#include <osg/io_utils>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/PolygonMode>
#include <osg/Program>
#include <osg/Timer>
#include <osg/MatrixTransform>
#include <osgDB/ReadFile>
#include <osgGA/TrackballManipulator>
#include <osgGA/StateSetManipulator>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>
#include <osgText/Text>

#include <pipeline/Global.h>
#include <pipeline/NaniteRenderer.h>
#include <pipeline/Pipeline.h>
#include <pipeline/ShaderLibrary.h>
#include <pipeline/Utilities.h>
#include <readerwriter/Utilities.h>
#include <modeling/NaniteGeometry.h>
#include <modeling/Utilities.h>
#include <ui/Utilities.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <map>
#include <sstream>

#ifdef OSG_LIBRARY_STATIC
USE_OSG_PLUGINS()
USE_VERSE_PLUGINS()
#endif
USE_GRAPICSWINDOW_IMPLEMENTATION(SDL)
USE_GRAPICSWINDOW_IMPLEMENTATION(GLFW)

// Nanite-like cluster LOD visualization / fallback renderer.
//
// Phase 0: the CPU cluster DAG and fixed cut data now live in modeling/NaniteGeometry.
// Phase 1: the fallback renderer (pipeline/NaniteFallbackRenderer) precomputes fixed DAG
//          cuts; by default it uses the phase 2 GPU-driven path (compute culling +
//          merged per-level multi-draw indirect) and falls back to the CPU path
//          automatically when GPU support is unavailable (--renderer cpu / --cpu forces CPU).
// The legacy exact view-driven CPU cut and cluster bounds views are still available
// with --mode viewcut and --mode clusters for comparison/debugging.

class DynamicCutGeometry : public osg::Referenced
{
public:
    DynamicCutGeometry(osgVerse::NaniteGeometry* dag, int colorMode)
        : _dag(dag), _geometry(new osg::Geometry), _colorMode(colorMode),
          _clusters(0), _triangles(0)
    {
        _geometry->setUseDisplayList(false);
        _geometry->setUseVertexBufferObjects(true);
        _geometry->addPrimitiveSet(new osg::DrawElementsUInt(GL_TRIANGLES));
    }

    osg::Geometry* getGeometry() const { return _geometry.get(); }
    unsigned int getClusterCount() const { return _clusters; }
    unsigned int getTriangleCount() const { return _triangles; }

    bool update(const std::vector<unsigned int>& cut)
    {
        if (cut == _cut) return false;
        _cut = cut;
        osgVerse::NaniteCutMesh mesh = _dag->buildCutMesh(cut);

        osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array(mesh.vertices.size());
        osg::ref_ptr<osg::Vec3Array> na = new osg::Vec3Array(mesh.vertices.size());
        osg::ref_ptr<osg::Vec2Array> ta = new osg::Vec2Array(mesh.vertices.size());
        osg::ref_ptr<osg::Vec4Array> ca = new osg::Vec4Array(mesh.vertices.size());
        for (size_t i = 0; i < mesh.vertices.size(); ++i)
        {
            const osgVerse::NaniteVertex& v = mesh.vertices[i];
            (*va)[i] = osg::Vec3(v.px, v.py, v.pz);
            (*na)[i] = osg::Vec3(v.nx, v.ny, v.nz);
            (*ta)[i] = osg::Vec2(v.tx, v.ty);
            if (_colorMode == osgVerse::NaniteFallbackRenderer::COLOR_DEPTH)
                (*ca)[i] = osgVerse::naniteLevelColor(mesh.levels[i]);
            else if (_colorMode == osgVerse::NaniteFallbackRenderer::COLOR_WHITE)
                (*ca)[i] = osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f);
            else
                (*ca)[i] = osgVerse::naniteClusterColor(mesh.clusterIds[i]);
        }

        osg::DrawElementsUInt* de = static_cast<osg::DrawElementsUInt*>(_geometry->getPrimitiveSet(0));
        de->resize(mesh.indices.size());
        if (!mesh.indices.empty())
            std::memcpy(&(*de)[0], mesh.indices.data(), sizeof(unsigned int) * mesh.indices.size());

        _geometry->setVertexArray(va.get());
        _geometry->setNormalArray(na.get(), osg::Array::BIND_PER_VERTEX);
        _geometry->setTexCoordArray(0, ta.get());
        _geometry->setColorArray(ca.get(), osg::Array::BIND_PER_VERTEX);
        _geometry->dirtyBound();
        _clusters = unsigned(mesh.clusterList.size());
        _triangles = mesh.triangles;
        return true;
    }

protected:
    osg::ref_ptr<osgVerse::NaniteGeometry> _dag;
    osg::ref_ptr<osg::Geometry> _geometry;
    std::vector<unsigned int> _cut;
    int _colorMode;
    unsigned int _clusters, _triangles;
};

// Render cluster bounds as wireframe circles, colored by DAG level
static osg::Geometry* createClusterBoundsGeometry(const osgVerse::NaniteGeometry* dag,
                                                  int maxLevel, int segments)
{
    osg::Vec3Array* va = new osg::Vec3Array;
    osg::Vec4Array* ca = new osg::Vec4Array;
    const float pi2 = 6.2831853f;
    const std::vector<osgVerse::NaniteCluster>& clusters = dag->getClusters();
    const std::vector<osgVerse::NaniteGroup>& groups = dag->getGroups();
    for (size_t i = 0; i < clusters.size(); ++i)
    {
        const osgVerse::NaniteCluster& c = clusters[i];
        int depth = groups[c.group].depth;
        if (maxLevel >= 0 && depth > maxLevel) continue;

        osg::Vec4 color = osgVerse::naniteLevelColor(depth);
        osg::Vec3 center(c.center[0], c.center[1], c.center[2]);
        for (int axis = 0; axis < 3; ++axis)
            for (int s = 0; s < segments; ++s)
            {
                float a0 = float(s) / float(segments) * pi2;
                float a1 = float(s + 1) / float(segments) * pi2;
                osg::Vec3 d0, d1;
                if (axis == 0)
                    { d0 = osg::Vec3(0.0f, cosf(a0), sinf(a0)); d1 = osg::Vec3(0.0f, cosf(a1), sinf(a1)); }
                else if (axis == 1)
                    { d0 = osg::Vec3(cosf(a0), 0.0f, sinf(a0)); d1 = osg::Vec3(cosf(a1), 0.0f, sinf(a1)); }
                else
                    { d0 = osg::Vec3(cosf(a0), sinf(a0), 0.0f); d1 = osg::Vec3(cosf(a1), sinf(a1), 0.0f); }

                va->push_back(center + d0 * c.radius);
                va->push_back(center + d1 * c.radius);
                ca->push_back(color); ca->push_back(color);
            }
    }

    // a constant normal array is needed because the shared shader reads osg_Normal
    osg::Vec3Array* na = new osg::Vec3Array;
    na->resize(va->size());
    for (size_t i = 0; i < na->size(); ++i) (*na)[i] = osg::Vec3(0.0f, 0.0f, 1.0f);

    osg::Geometry* geom = new osg::Geometry;
    geom->setUseDisplayList(false);
    geom->setUseVertexBufferObjects(true);
    geom->setVertexArray(va);
    geom->setNormalArray(na, osg::Array::BIND_PER_VERTEX);
    geom->setColorArray(ca, osg::Array::BIND_PER_VERTEX);
    geom->addPrimitiveSet(new osg::DrawArrays(GL_LINES, 0, va->size()));
    return geom;
}

static osg::Program* createSimpleProgram()
{
    osg::ref_ptr<osg::Program> program = new osg::Program;
    osg::Shader* vs = osgDB::readShaderFile(osg::Shader::VERTEX, SHADER_DIR + "nanite/fallback.vert.glsl");
    osg::Shader* fs = osgDB::readShaderFile(osg::Shader::FRAGMENT, SHADER_DIR + "nanite/fallback.frag.glsl");
    if (!vs || !fs)
    {
        OSG_WARN << "[Nanite] Failed to load shaders under " << SHADER_DIR << "nanite/" << std::endl;
        return NULL;
    }
    program->addShader(vs); program->addShader(fs);
    osgVerse::ShaderLibrary::instance()->updateProgram(*program, NULL, 0);
    return program.release();
}

static void setupSimpleStateSet(osg::StateSet* ss, osg::Program* program,
                                bool wireframe, bool unlit)
{
    ss->setAttributeAndModes(program, osg::StateAttribute::ON);
    ss->addUniform(new osg::Uniform("lightDir", osg::Vec3(0.2f, 0.3f, 0.9f)));
    ss->addUniform(new osg::Uniform("shadeMix", unlit ? 0.0f : 1.0f));
    ss->addUniform(new osg::Uniform("useInstancing", 0));
    osg::Uniform* matrices = ss->getOrCreateUniform(
        "instanceMatrices", osg::Uniform::FLOAT_MAT4, osgVerse::NaniteFallbackRenderer::MAX_INSTANCES);
    for (int i = 0; i < osgVerse::NaniteFallbackRenderer::MAX_INSTANCES; ++i)
        matrices->setElement(unsigned(i), osg::Matrix::identity());
    ss->setAttributeAndModes(new osg::PolygonMode(
        osg::PolygonMode::FRONT_AND_BACK,
        wireframe ? osg::PolygonMode::LINE : osg::PolygonMode::FILL));
}

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments = osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    double mainStartTime = osg::Timer::instance()->tick();
    double setupSeconds = 0.0;

    std::string mode("fallback"); arguments.read("--mode", mode);
    if (mode == "cut") mode = "fallback";  // backwards compatible alias
    std::string colorMode("cluster"); arguments.read("--color", colorMode);
    int maxTriangles = 128; arguments.read("--max-tris", maxTriangles);
    int cutLevel = -1; arguments.read("--level", cutLevel);
    int levels = 5; arguments.read("--levels", levels);
    int instances = 1; arguments.read("--instances", instances);
    std::string chunkMode("grid"); arguments.read("--chunk", chunkMode);  // none|grid|octree
    int gridResolution = 4; arguments.read("--grid", gridResolution);
    int chunkTriangles = 0; arguments.read("--chunk-tris", chunkTriangles);
    int octreeDepth = 8; arguments.read("--octree-depth", octreeDepth);
    bool noFrustumCull = arguments.read("--no-frustum-cull");
    // GPU-driven rendering is the default; it falls back to the CPU renderer automatically
    // (e.g. in GLES/WebGL builds or on contexts without OpenGL 4.3 compute support).
    std::string rendererMode("gpu");
    bool hasRendererMode = arguments.read("--renderer", rendererMode);
    bool gpuRenderer = true;
    if (arguments.read("--cpu")) gpuRenderer = false;
    if (arguments.read("--gpu")) gpuRenderer = true;
    if (hasRendererMode)
    {
        if (rendererMode == "gpu" || rendererMode == "gpu-driven" || rendererMode == "gpu_driven")
            gpuRenderer = true;
        else if (rendererMode == "cpu")
            gpuRenderer = false;
    }
    bool noGpuStats = arguments.read("--no-gpu-stats");
    bool benchmark = arguments.read("--benchmark");
    std::string glVersion("4.3"); arguments.read("--gl-version", glVersion);
    int maxLevel = -1; arguments.read("--max-level", maxLevel);
    int interval = 5; arguments.read("--interval", interval);
    int segments = 12; arguments.read("--segments", segments);
    int screenNo = 0; arguments.read("--screen", screenNo);
    int maxFrames = -1; arguments.read("--frames", maxFrames);
    std::string screenshot; arguments.read("--screenshot", screenshot);
    float pixels = 2.0f; arguments.read("--error", pixels);
    bool wireframe = arguments.read("--wireframe");
    bool unlit = arguments.read("--unlit");
    bool verbose = arguments.read("--quiet") ? false : true;

    if (maxTriangles < 4) maxTriangles = 4;
    else if (maxTriangles > 256) maxTriangles = 256;
    if (levels < 1) levels = 1;

    osgVerse::NaniteChunkStrategy chunkStrategy = osgVerse::NANITE_CHUNK_GRID;
    if (chunkMode == "none" || chunkMode == "off" || chunkMode == "0")
        chunkStrategy = osgVerse::NANITE_CHUNK_NONE;
    else if (chunkMode == "octree" || chunkMode == "tree" || chunkMode == "2")
        chunkStrategy = osgVerse::NANITE_CHUNK_OCTREE;
    else
        chunkStrategy = osgVerse::NANITE_CHUNK_GRID;

    int renderColorMode = osgVerse::NaniteFallbackRenderer::COLOR_CLUSTER;
    if (colorMode == "depth") renderColorMode = osgVerse::NaniteFallbackRenderer::COLOR_DEPTH;
    else if (colorMode == "white" || colorMode == "none") renderColorMode = osgVerse::NaniteFallbackRenderer::COLOR_WHITE;

    // Load the model and collect it into a single indexed mesh
    osg::ref_ptr<osg::Node> scene = osgDB::readNodeFiles(arguments);
    if (!scene) scene = osgDB::readNodeFile(BASE_DIR + "/models/Sponza/Sponza.gltf");
    if (!scene)
    {
        OSG_WARN << "[Nanite] Failed to load scene model. "
                 << "Please provide one as argument" << std::endl; return 1;
    }

    osgVerse::MeshCollector collector;
    collector.setWeldingVertices(true);
    collector.setUseGlobalVertices(true);
    scene->accept(collector);

    const std::vector<osg::Vec3>& positions = collector.getVertices();
    const std::vector<unsigned int>& triangles = collector.getTriangles();
    if (positions.empty() || triangles.empty())
    {
        OSG_WARN << "[Nanite] No triangle found in the model" << std::endl;
        return 1;
    }

    // Attributes are only usable if they match the vertex count, otherwise the model has
    // inconsistent attributes across geometries and we simply ignore them
    std::vector<osg::Vec4>& normals = collector.getAttributes(osgVerse::MeshCollector::NormalAttr);
    std::vector<osg::Vec4>& uvs = collector.getAttributes(osgVerse::MeshCollector::UvAttr);
    bool hasNormals = (normals.size() == positions.size());
    bool hasUvs = (uvs.size() == positions.size());

    std::vector<osgVerse::NaniteVertex> vertices(positions.size());
    for (size_t i = 0; i < positions.size(); ++i)
    {
        osgVerse::NaniteVertex& v = vertices[i];
        v.px = positions[i][0]; v.py = positions[i][1]; v.pz = positions[i][2];
        if (hasNormals) { v.nx = normals[i][0]; v.ny = normals[i][1]; v.nz = normals[i][2]; }
        else { v.nx = 0.0f; v.ny = 0.0f; v.nz = 1.0f; }
        if (hasUvs) { v.tx = uvs[i][0]; v.ty = uvs[i][1]; }
        else { v.tx = 0.0f; v.ty = 0.0f; }
    }

    std::cout << "[Nanite] Input mesh: " << vertices.size() << " vertices, "
              << triangles.size() / 3 << " triangles; normals=" << (hasNormals ? "yes" : "no")
              << ", texcoords=" << (hasUvs ? "yes" : "no") << std::endl;

    // Bake the cluster DAG(s) (phase 0 data layer). Fallback mode supports splitting the
    // model into spatial chunks selected through NaniteBuildOptions::chunkStrategy.
    osgVerse::NaniteBuildOptions buildOptions;
    buildOptions.maxTriangles = size_t(maxTriangles);
    buildOptions.chunkStrategy = (mode == "fallback") ? chunkStrategy : osgVerse::NANITE_CHUNK_NONE;
    buildOptions.gridResolution = gridResolution;
    buildOptions.targetChunkTriangles = size_t(std::max(chunkTriangles, 0));
    buildOptions.octreeMaxDepth = octreeDepth;
    buildOptions.verbose = verbose;

    osg::ref_ptr<osgVerse::NaniteGeometry> dag;
    std::vector<osg::ref_ptr<osgVerse::NaniteGeometry>> chunks;
    if (mode == "fallback")
    {
        chunks = osgVerse::NaniteGeometry::buildChunks(vertices, triangles, buildOptions);
        if (chunks.empty())
        {
            OSG_WARN << "[Nanite] Failed to build Nanite chunks" << std::endl;
            return 1;
        }
    }
    else
    {
        dag = new osgVerse::NaniteGeometry;
        if (!dag->build(vertices, triangles, buildOptions)) return 1;
    }

    osg::ref_ptr<osg::Program> program = createSimpleProgram();
    if (!program.valid()) return 1;

    osg::ref_ptr<osg::Group> root = new osg::Group;
    osg::ref_ptr<osgVerse::NaniteFallbackRenderer> fallback;
    osg::ref_ptr<DynamicCutGeometry> dynamicCut;
    osg::ref_ptr<osg::Geode> legacyGeode;
    VERSE_BOUNDINGBOX_TYPE bounds;
    if (dag.valid()) bounds = dag->getBoundingBox();

    if (mode == "clusters")
    {
        osg::Geometry* boundsGeometry = createClusterBoundsGeometry(dag.get(), maxLevel, segments);
        legacyGeode = new osg::Geode;
        legacyGeode->addDrawable(boundsGeometry);
        setupSimpleStateSet(legacyGeode->getOrCreateStateSet(), program.get(), wireframe, unlit);
        root->addChild(legacyGeode.get());
    }
    else if (mode == "viewcut")
    {
        dynamicCut = new DynamicCutGeometry(dag.get(), renderColorMode);
        legacyGeode = new osg::Geode;
        legacyGeode->addDrawable(dynamicCut->getGeometry());
        setupSimpleStateSet(legacyGeode->getOrCreateStateSet(), program.get(), wireframe, unlit);
        root->addChild(legacyGeode.get());
    }
    else
    {
        osgVerse::NaniteFallbackRenderer::Options options;
        options.colorMode = renderColorMode;
        options.wireframe = wireframe;
        options.unlit = unlit;
        options.fixedLevel = cutLevel;
        options.pixelError = pixels;
        options.instances = instances;
        options.levels = levels;
        options.frustumCulling = !noFrustumCull;
        options.gpuDriven = gpuRenderer;
        options.gpuStats = !noGpuStats;
        options.verbose = verbose;
        fallback = new osgVerse::NaniteFallbackRenderer(chunks, options, SHADER_DIR);
        if (!fallback->isValid()) return 1;
        root->addChild(fallback->getRoot());
        bounds = fallback->getBoundingBox();
        setupSeconds = osg::Timer::instance()->delta_s(mainStartTime, osg::Timer::instance()->tick());
    }

    // On-screen information
    osgVerse::HeadUpDisplayCanvas hudCanvas;
    osg::Camera* hudCamera = hudCanvas.create(1920, 1080);
    hudCanvas.createText("main", L"", 20, 1200, 40, "root",
                         osgVerse::HeadUpDisplayCanvas::FREE,
                         osgVerse::HeadUpDisplayCanvas::BOTTOM | osgVerse::HeadUpDisplayCanvas::LEFT);
    osgText::Text* text = hudCanvas.texts["main"].get();
    root->addChild(hudCamera);

    osg::ref_ptr<osg::Camera> camera;
    int frameCount = 0;
    bool printedStats = false;
    auto refresh = [&](bool force)
    {
        std::ostringstream info;
        if (mode == "clusters")
        {
            info << "Nanite cluster view: " << dag->getGroups().size() << " groups, "
                 << dag->getClusters().size() << " clusters total";
        }
        else
        {
            osg::Vec3 eye = camera->getInverseViewMatrix().getTrans();
            osg::Matrix projM = camera->getProjectionMatrix();
            float proj = float(projM(1, 1));
            float znear = float(projM(3, 2) / (projM(2, 2) - 1.0));
            int height = (camera->getViewport() != NULL) ? int(camera->getViewport()->height()) : 1080;

            if (mode == "viewcut")
            {
                float threshold = pixels / float(height);
                std::vector<unsigned int> cut;
                dag->collectCutByView(eye, proj, znear, threshold, cut);
                bool changed = dynamicCut->update(cut);
                if (force || changed)
                {
                    info << "Nanite DAG cut (view-driven, " << pixels << "px): "
                         << dynamicCut->getClusterCount() << " clusters, "
                         << dynamicCut->getTriangleCount() << " triangles / "
                         << triangles.size() / 3 << " total";
                    if (force) std::cout << info.str() << std::endl;
                }
            }
            else if (fallback.valid())
            {
                osg::Matrixd viewM = camera->getViewMatrix();
                osg::Matrixd vp = viewM * camera->getProjectionMatrix();
                fallback->update(eye, proj, znear, height, &vp);
                osgVerse::NaniteFallbackRenderer::Stats stats = fallback->getStats();
                info << "Nanite fallback" << (fallback->isGpuDriven() ? " [GPU]" : " [CPU]");
                const std::string& fallbackReason = fallback->getFallbackReason();
                if (!fallbackReason.empty()) info << " [" << fallbackReason << "]";
                info << " (" << fallback->getNumLevels() << " fixed cuts, "
                     << stats.activeChunks << "/" << stats.totalChunks << " chunks, ";
                if (cutLevel >= 0) info << "fixed level " << cutLevel;
                else info << "view-driven " << pixels << "px";
                info << "): " << (stats.level >= 0 ? "level " + std::to_string(stats.level) : std::string("mixed levels"))
                     << ", " << stats.clusters << " clusters, "
                     << stats.triangles << " triangles, " << stats.totalInstances << " instances, "
                     << stats.drawCalls << " draws / " << triangles.size() / 3 << " total per instance";
                bool statsReady = !fallback->isGpuDriven() || stats.totalChunks > 0;
                if (force && statsReady && !printedStats)
                {
                    std::cout << info.str() << std::endl;
                    printedStats = true;
                }
            }
        }
        if (!info.str().empty()) text->setText(info.str());
    };

    // Create the viewer with an explicit perspective camera aimed at the model bounds.
    // The TrackballManipulator's auto-computed home position depends on the scene graph
    // bounds, which can be inconsistent with the orthographic alignCameraToBox() pose used
    // before; setting an explicit home position keeps manipulator and camera in sync.
    const double fovY = 45.0, aspect = 1280.0 / 720.0;
    double radius = std::max(bounds.radius(), 1e-3);
    double distance = radius / sin(osg::DegreesToRadians(fovY * 0.5)) * 1.15;
    osg::Vec3d center = bounds.center();
    osg::Vec3d viewDir(0.6, -1.0, 0.45);
    viewDir.normalize();
    osg::Vec3d eyePos = center + viewDir * distance;
    osg::Vec3d upVec = osg::Z_AXIS;

    osg::ref_ptr<osgGA::TrackballManipulator> manipulator = new osgGA::TrackballManipulator;
    manipulator->setAutoComputeHomePosition(false);
    manipulator->setHomePosition(eyePos, center, upVec);

    // The GPU-driven fallback path uses compute shaders, SSBO and multi-draw indirect, which
    // exist in desktop OpenGL 4.3+ contexts including the compatibility profile of GL2-only
    // builds (same approach as the NIS upscaler). GLES/WebGL builds have no such path.
#if defined(OSG_GLES2_AVAILABLE) || defined(OSG_GLES3_AVAILABLE)
    if (gpuRenderer && mode == "fallback")
        OSG_WARN << "[Nanite] GPU-driven path requires desktop OpenGL 4.3+, GLES/WebGL build "
                 << "will fall back to the CPU renderer" << std::endl;
#else
    if (gpuRenderer && mode == "fallback")
        osgVerse::NaniteFallbackRenderer::requestGpuContext(glVersion.c_str());
#endif

    osgViewer::Viewer viewer;
    // Single-threaded drawing keeps the GPU stats readback in sync with frame() for the HUD
    viewer.setThreadingModel(osgViewer::ViewerBase::SingleThreaded);
    viewer.addEventHandler(new osgViewer::StatsHandler);
    viewer.addEventHandler(new osgViewer::WindowSizeHandler);
    viewer.addEventHandler(new osgGA::StateSetManipulator(viewer.getCamera()->getOrCreateStateSet()));
    viewer.setCameraManipulator(manipulator.get());
    viewer.setSceneData(root.get());
    viewer.setUpViewOnSingleScreen(screenNo);
    viewer.setRealizeOperation(new osgVerse::RealizeOperation);
    viewer.realize();

    camera = viewer.getCamera();
    manipulator->home(0.0);
    camera->setViewMatrixAsLookAt(eyePos, center, upVec);
    camera->setProjectionMatrixAsPerspective(
        fovY, aspect, std::max(radius * 0.01, 0.001), radius * 100.0);
    camera->setComputeNearFarMode(osg::Camera::DO_NOT_COMPUTE_NEAR_FAR);
    if (!fallback.valid() || !fallback->isGpuDriven())
        refresh(true);  // GPU stats are produced by the first draw

    osg::ref_ptr<osgViewer::ScreenCaptureHandler> capture;
    if (!screenshot.empty())
    {
        capture = new osgViewer::ScreenCaptureHandler(
            new osgViewer::ScreenCaptureHandler::WriteToFile(
                screenshot, "png", osgViewer::ScreenCaptureHandler::WriteToFile::OVERWRITE), 1);
        viewer.addEventHandler(capture);
        capture->captureNextFrame(viewer);
        if (maxFrames <= 0) maxFrames = 3;
    }

    osg::Timer* timer = osg::Timer::instance();
    double frameTotalSeconds = 0.0, firstFrameSeconds = 0.0, steadyTotalSeconds = 0.0;
    int timedFrames = 0, steadyFrames = 0;
    while (!viewer.done())
    {
        double frameStart = timer->tick();
        viewer.frame();
        double frameSeconds = timer->delta_s(frameStart, timer->tick());
        if (timedFrames == 0) firstFrameSeconds = frameSeconds;
        else { steadyTotalSeconds += frameSeconds; steadyFrames++; }
        frameTotalSeconds += frameSeconds; timedFrames++;
        if (mode == "fallback")
            refresh(frameCount == 0 || !printedStats);
        else if (interval <= 1 || (frameCount % interval) == 0)
            refresh(frameCount == 0);
        frameCount++;
        if (maxFrames > 0 && frameCount >= maxFrames) break;
    }
    if (benchmark && timedFrames > 0)
    {
        double avgMs = frameTotalSeconds / double(timedFrames) * 1000.0;
        double steadyMs = (steadyFrames > 0) ?
            steadyTotalSeconds / double(steadyFrames) * 1000.0 : avgMs;
        const char* pathName = (fallback.valid() && fallback->isGpuDriven()) ? "GPU" : "CPU";
        if (mode != "fallback") pathName = mode.c_str();
        std::printf("[Bench] renderer=%s chunks=%d frames=%d firstFrame=%.3fms steadyAvg=%.3fms avg=%.3fms total=%.3fs setup=%.3fs\n",
                    pathName, fallback.valid() ? fallback->getStats().totalChunks : 0,
                    timedFrames, firstFrameSeconds * 1000.0, steadyMs, avgMs,
                    timer->delta_s(mainStartTime, timer->tick()), setupSeconds);
        std::fflush(stdout);
    }
    return 0;
}
