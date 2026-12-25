/* fragments_instancing_example.cpp -- forward-only benchmark/capture harness for the
   Fragments (osgdb_bim) instancing layer without the osgVerse post-processing pipeline.

   Modes:
     default            B scheme: read with FragmentsInstancing=1 (GPU instanced batches)
     --no-instancing    A scheme: plain per-part MatrixTransform -> Geometry drawing

   Other options:
     --cell-size X      pass FragmentsCellSize=X to the reader (default: reader default 0)
     --cell-distance X  pass FragmentsCellDistance=X (default: reader default 0)
     --size W H         window size (default: single screen)
     --frames N         benchmark: render N frames after a warmup and print average FPS
     --warmup N         frames rendered before the benchmark timer starts (default 5)
     --screen N         screen number for --size-less interactive runs
     --agent*           forwarded to osgVerse::applyAgentOptions (screenshots / quit)
   The rendering uses a plain osgViewer::Viewer with a tiny forward shader (no GBuffer,
   shadows, post effects or osgVerse pipeline stages). */
#include <osg/io_utils>
#include <osg/DisplaySettings>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/MatrixTransform>
#include <osg/Program>
#include <osg/State>
#include <osg/StateSet>
#include <osg/UserDataContainer>
#include <osg/Timer>
#include <osgDB/FileUtils>
#include <osgDB/Options>
#include <osgDB/ReadFile>
#include <osgGA/StateSetManipulator>
#include <osgGA/TrackballManipulator>
#include <osgViewer/GraphicsWindow>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>

#include <pipeline/Global.h>
#include <pipeline/Pipeline.h>
#include <pipeline/ShaderLibrary.h>
#include <pipeline/Utilities.h>
#include <readerwriter/Utilities.h>
#include <bim/BimScene.h>

#include <algorithm>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#ifdef OSG_LIBRARY_STATIC
USE_OSG_PLUGINS()
USE_VERSE_PLUGINS()
#endif
USE_GRAPICSWINDOW_IMPLEMENTATION(SDL)
USE_GRAPICSWINDOW_IMPLEMENTATION(GLFW)

namespace
{

template <typename T>
const T* findBimUser(const osg::Node* node)
{
    if (!node) return NULL;
    const osg::UserDataContainer* container = node->getUserDataContainer();
    if (!container) return NULL;
    for (unsigned int i = 0; i < container->getNumUserObjects(); ++i)
    {
        const T* typed = dynamic_cast<const T*>(container->getUserObject(i));
        if (typed) return typed;
    }
    return NULL;
}

std::string extraValue(const osg::Node& node, const char* key)
{
    const bim::ModelInfoObject* info = findBimUser<bim::ModelInfoObject>(&node);
    if (!info) return std::string();
    std::map<std::string, std::string>::const_iterator it = info->info.extra.find(key);
    return it == info->info.extra.end() ? std::string() : it->second;
}

struct SceneDrawStats
{
    SceneDrawStats() : drawables(0), drawCalls(0), triangles(0), instances(0) {}
    size_t drawables, drawCalls, triangles, instances;
};

// Counts what the forward pass submits. Hidden part nodes (NodeMask == 0, merged into a
// batch by FragmentsInstancing) and their children are skipped; an instanced primitive
// counts as one draw call with N instances.
class DrawStatsVisitor : public osg::NodeVisitor
{
public:
    DrawStatsVisitor() : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN) {}

    virtual void apply(osg::Node& node)
    {
        if (node.getNodeMask() == 0) return;
        traverse(node);
    }

    virtual void apply(osg::Drawable& drawable)
    {
        osg::Geometry* geom = dynamic_cast<osg::Geometry*>(&drawable);
        if (!geom)
        {
            if (drawable.getName() == "fragment_gpu_batch")
            { ++stats.drawables; ++stats.drawCalls; }
            return;
        }
        bool used = false;
        for (unsigned int p = 0; p < geom->getNumPrimitiveSets(); ++p)
        {
            const osg::PrimitiveSet* ps = geom->getPrimitiveSet(p);
            if (!ps || ps->getNumIndices() == 0) continue;
            const size_t count = ps->getNumIndices();
            const size_t numInstances = ps->getNumInstances() > 0 ? size_t(ps->getNumInstances()) : 1;
            size_t tris = 0;
            if (ps->getMode() == GL_TRIANGLES) tris = count / 3;
            else if (ps->getMode() == GL_TRIANGLE_STRIP || ps->getMode() == GL_TRIANGLE_FAN)
                tris = count > 2 ? count - 2 : 0;
            stats.drawCalls += 1;
            stats.instances += numInstances;
            stats.triangles += tris * numInstances;
            used = true;
        }
        if (used) stats.drawables += 1;
    }

    SceneDrawStats stats;
};

// Attaches the instanced program to every Geometry that carries per-instance attributes
// (the batches produced by FragmentsInstancing). Other geometries keep the plain program
// inherited from the root StateSet.
class InstancedProgramVisitor : public osg::NodeVisitor
{
public:
    InstancedProgramVisitor(osg::Program* program, int slot)
        : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN), _program(program), _slot(slot), batches(0) {}

    virtual void apply(osg::Drawable& drawable)
    {
        osg::Geometry* geom = dynamic_cast<osg::Geometry*>(&drawable);
        if (!geom || _slot < 0 || !geom->getVertexAttribArray(_slot)) return;
        geom->getOrCreateStateSet()->setAttributeAndModes(_program.get(), osg::StateAttribute::ON);
        ++batches;
    }

    osg::ref_ptr<osg::Program> _program;
    int _slot;
    size_t batches;
};

// Mirrors the small part of Pipeline::startStages() needed for standalone rendering:
// enables osg_* attribute aliasing on core builds and grows the vertex attribute
// dispatcher so the instancing slots (13..15 by default) are valid.
class InstancingRealizeOperation : public osg::Operation
{
public:
    InstancingRealizeOperation() : osg::Operation("FragmentsInstancingRealize", false) {}

    virtual void operator()(osg::Object* object)
    {
        osg::GraphicsContext* gc = dynamic_cast<osg::GraphicsContext*>(object);
        osg::State* state = gc ? gc->getState() : NULL;
        if (!state) return;
        int cxtVer = 0, glslVer = 0; osgVerse::guessOpenGLVersions(cxtVer, glslVer);
        if (osgVerse::isAliasedVertexIO(cxtVer, glslVer))
        {
            state->setUseModelViewAndProjectionUniforms(true);
            state->setUseVertexAttributeAliasing(true);
        }
        osgVerse::InstancingData* inst = osgVerse::InstancingData::get();
        const int slot = inst ? inst->getSlot(2) : -1;
#if OSG_VERSION_GREATER_THAN(3, 5, 9)
        if (slot >= 0 && state->getCurrentVertexArrayState())
            state->getCurrentVertexArrayState()->assignVertexAttribArrayDispatcher(slot + 1);
#else
        if (slot >= 0)
            OSG_WARN << "[FragmentsInstancing] Attribute dispatcher expansion requires OSG 3.6.0+"
                     << std::endl;
#endif
    }
};

osg::Program* createSimpleProgram(const std::string& vsFile, const std::string& fsFile)
{
    osg::Shader* vs = osgDB::readShaderFile(osg::Shader::VERTEX, SHADER_DIR + vsFile);
    osg::Shader* fs = osgDB::readShaderFile(osg::Shader::FRAGMENT, SHADER_DIR + fsFile);
    if (!vs || !fs) return NULL;

    osg::ref_ptr<osg::Program> program = new osg::Program;
    program->addShader(vs); program->addShader(fs);
    // NULL pipeline: still emits the shader definitions and, because global instancing
    // was enabled before loading, binds osg_Instance* to the instancing attribute slots.
    osgVerse::InstancingData* inst = osgVerse::InstancingData::get();
    int instSlots[3] = { inst ? inst->getSlot(0) : -1, inst ? inst->getSlot(1) : -1,
                         inst ? inst->getSlot(2) : -1 };
    osgVerse::ShaderLibrary::instance()->updateProgram(*program, NULL, 0, true, instSlots);
    return program.release();
}

} // namespace

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments = osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    osg::setNotifyHandler(new osgVerse::ConsoleHandler);
    osgVerse::AgentOptions agentOptions = osgVerse::parseAgentOptions(arguments);

    bool gpuDriven = arguments.read("--gpu-driven");
    bool gpuCulling = !arguments.read("--no-culling");
    bool useInstancing = true;
    if (arguments.read("--no-instancing") || arguments.read("--a")) useInstancing = false;
    if (gpuDriven) useInstancing = false;

    float cellSize = 0.0f;
    bool hasCellSize = arguments.read("--cell-size", cellSize);
    float cellDistance = 0.0f;
    bool hasCellDistance = arguments.read("--cell-distance", cellDistance);

    int frames = 0; arguments.read("--frames", frames);
    int warmup = 5; arguments.read("--warmup", warmup);
    int width = 0, height = 0; arguments.read("--size", width, height);
    int screenNo = 0; arguments.read("--screen", screenNo);
    bool printStats = !arguments.read("--quiet");
    osg::Vec3 eye, center(0.0f, 0.0f, 0.0f), up(0.0f, 0.0f, 1.0f);
    bool hasEye = arguments.read("--eye", eye.x(), eye.y(), eye.z());
    if (hasEye) arguments.read("--center", center.x(), center.y(), center.z());
    arguments.read("--up", up.x(), up.y(), up.z());

    std::vector<std::string> sceneFiles;
    for (int i = 1; i < arguments.argc(); ++i)
    {
        std::string name = arguments[i];
        if (!osg::ArgumentParser::isOption(name.c_str()) && osgDB::fileExists(name))
            sceneFiles.push_back(name);
    }
    if (sceneFiles.empty())
    {
        OSG_WARN << "Usage: osgVerse_Test_Fragments_Instancing <model.frag> [--gpu-driven] "
                 << "[--no-instancing] [--cell-size X] [--cell-distance X] [--size W H] "
                 << "[--frames N] [--warmup N] [--eye X Y Z --center X Y Z]" << std::endl;
        return 1;
    }

    // The plugin builds the instanced batches only when instancing is enabled globally
    // (and the read option FragmentsInstancing=1 is given); do both before reading.
    if (useInstancing)
        osgVerse::InstancingData::instance()->setFlag(osgVerse::Instancing_Pipeline);
    std::string optText;
    if (gpuDriven)
    {
        optText += "FragmentsGpuDriven=1 ";
        if (!gpuCulling) optText += "FragmentsGpuCulling=0 ";
    }
    else if (useInstancing) optText += "FragmentsInstancing=1 ";
    if (hasCellSize) optText += "FragmentsCellSize=" + std::to_string(cellSize) + " ";
    if (hasCellDistance) optText += "FragmentsCellDistance=" + std::to_string(cellDistance) + " ";
    osg::ref_ptr<osgDB::Options> readOptions = optText.empty() ? NULL : new osgDB::Options(optText);

    osg::Timer_t readStart = osg::Timer::instance()->tick();
    osg::ref_ptr<osg::Node> scene;
    if (sceneFiles.size() == 1) scene = osgDB::readNodeFile(sceneFiles[0], readOptions.get());
    else scene = osgDB::readNodeFiles(sceneFiles, readOptions.get());
    double readSeconds = osg::Timer::instance()->delta_s(readStart, osg::Timer::instance()->tick());
    if (!scene.valid()) { OSG_WARN << "[FragmentsInstancing] Failed to load scene" << std::endl; return 1; }

    osg::ref_ptr<osg::Program> plainProgram =
        createSimpleProgram("fragments_instancing_simple.vert.glsl", "fragments_basic.frag.glsl");
    osg::ref_ptr<osg::Program> instancedProgram =
        createSimpleProgram("fragments_instancing.vert.glsl", "fragments_basic.frag.glsl");
    if (!plainProgram.valid() || !instancedProgram.valid())
    {
        OSG_WARN << "[FragmentsInstancing] Failed to load forward shaders under " << SHADER_DIR << std::endl;
        return 1;
    }

    osg::ref_ptr<osg::Group> root = new osg::Group;
    root->setName("FragmentsInstancingRoot");
    root->addChild(scene.get());
    osg::StateSet* rootState = root->getOrCreateStateSet();
    rootState->setAttributeAndModes(plainProgram.get(), osg::StateAttribute::ON);
    rootState->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
    rootState->addUniform(new osg::Uniform("lightDir", osg::Vec3(0.2f, 0.3f, 0.9f)));
    rootState->addUniform(new osg::Uniform("baseColor", osg::Vec4(0.72f, 0.75f, 0.78f, 1.0f)));

    size_t instancedBatches = 0;
    osgVerse::InstancingData* inst = osgVerse::InstancingData::get();
    const int slotT = inst ? inst->getSlot(0) : -1;
    if (useInstancing)
    {
        InstancedProgramVisitor visitor(instancedProgram.get(), slotT);
        root->accept(visitor);
        instancedBatches = visitor.batches;
    }

    DrawStatsVisitor statsVisitor;
    root->accept(statsVisitor);
    const SceneDrawStats& drawStats = statsVisitor.stats;
    if (printStats)
    {
        const osg::BoundingSphere& bs = root->getBound();
        OSG_NOTICE << "[FragmentsInstancing] bound center=" << bs.center()
                   << " radius=" << bs.radius() << std::endl;
        const char* modeName = gpuDriven ? "gpu-driven" : (useInstancing ? "instanced(B)" : "standard(A)");
        OSG_NOTICE << "[FragmentsInstancing] mode=" << modeName
                   << " cells=" << extraValue(*scene, "fragments.cells")
                   << " instancing=" << extraValue(*scene, "fragments.instancing.valid")
                   << " batches=" << extraValue(*scene, "fragments.instancing.batches")
                   << " gpuDriven=" << extraValue(*scene, "fragments.gpuDriven.valid")
                   << " gpuBatches=" << extraValue(*scene, "fragments.gpuDriven.batches")
                   << " gpuInstances=" << extraValue(*scene, "fragments.gpuDriven.instances")
                   << " gpuGroups=" << extraValue(*scene, "fragments.gpuDriven.groups")
                   << " read=" << std::fixed << std::setprecision(3) << readSeconds << "s" << std::endl;
        OSG_NOTICE << "[FragmentsInstancing] drawables=" << drawStats.drawables
                   << " drawCalls=" << drawStats.drawCalls
                   << " instances=" << drawStats.instances
                   << " triangles=" << drawStats.triangles
                   << " instancedBatches=" << instancedBatches << std::endl;
    }

    // Benchmark runs must not be capped at the display refresh rate: ask the GL drivers
    // (NVIDIA / Mesa) to disable vblank sync before the window and context are created.
    if (frames > 0)
    {
#if defined(__linux__)
        setenv("__GL_SYNC_TO_VBLANK", "0", 1);
        setenv("vblank_mode", "0", 1);
#endif
    }

    osgViewer::Viewer viewer;
    viewer.getCamera()->setClearColor(osg::Vec4(0.12f, 0.13f, 0.15f, 1.0f));
    viewer.addEventHandler(new osgViewer::WindowSizeHandler);
    viewer.addEventHandler(new osgGA::StateSetManipulator(viewer.getCamera()->getOrCreateStateSet()));
    viewer.setCameraManipulator(new osgGA::TrackballManipulator);
    viewer.setSceneData(root.get());
    viewer.setThreadingModel(osgViewer::Viewer::SingleThreaded);
    viewer.setRealizeOperation(new InstancingRealizeOperation);

    if (width > 0 && height > 0) viewer.setUpViewInWindow(0, 0, width, height);
    else viewer.setUpViewOnSingleScreen(screenNo);
    if (hasEye)
    {   // Fixed benchmark camera, identical for the A and B runs
        viewer.setCameraManipulator(NULL);
        viewer.getCamera()->setAllowEventFocus(false);
        viewer.getCamera()->setViewMatrix(osg::Matrixd::lookAt(eye, center, up));
    }

    if (osgVerse::applyAgentOptions(&viewer, agentOptions))
    {
        viewer.run();
        if (osgVerse::InstancingData* inst = osgVerse::InstancingData::get())
            inst->setFlag(osgVerse::Instancing_None);
        return osgVerse::getAgentExitCode();
    }

    viewer.realize();
    viewer.home();
    // Disable vsync for frame-time measurements (otherwise the benchmark is capped at the
    // display refresh rate and fast paths all show 60 fps)
    if (osgViewer::GraphicsWindow* gw = dynamic_cast<osgViewer::GraphicsWindow*>(
            viewer.getCamera()->getGraphicsContext()))
    {
        gw->makeCurrent();
        gw->setSyncToVBlank(false);
        gw->releaseContext();
    }
    if (frames > 0)
    {
        for (int i = 0; i < warmup && !viewer.done(); ++i) viewer.frame();
        osg::Timer_t start = osg::Timer::instance()->tick();
        for (int i = 0; i < frames && !viewer.done(); ++i) viewer.frame();
        double seconds = osg::Timer::instance()->delta_s(start, osg::Timer::instance()->tick());
        if (seconds > 0.0)
            OSG_NOTICE << "[FragmentsInstancing] benchmark: frames=" << frames
                       << " seconds=" << std::fixed << std::setprecision(3) << seconds
                       << " fps=" << std::setprecision(2) << double(frames) / seconds
                       << " ms/frame=" << (1000.0 * seconds) / double(frames) << std::endl;
    }
    else
    {
        while (!viewer.done()) viewer.frame();
    }
    if (osgVerse::InstancingData* inst = osgVerse::InstancingData::get())
        inst->setFlag(osgVerse::Instancing_None);
    return 0;
}
