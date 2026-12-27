#include <osg/io_utils>
#include <osg/ComputeBoundsVisitor>
#include <osg/LightSource>
#include <osg/Texture2D>
#include <osg/ShapeDrawable>
#include <osg/MatrixTransform>
#include <osgDB/FileNameUtils>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>
#include <osgGA/TrackballManipulator>
#include <osgGA/StateSetManipulator>
#include <osgUtil/CullVisitor>

#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>
#include <pipeline/Pipeline.h>
#include <pipeline/UserInputModule.h>
#include <pipeline/HistoryBufferCallback.h>
#include <pipeline/RenderCallbackXR.h>
#include <pipeline/PerfProfiler.h>
#include <pipeline/PerfAnalyzer.h>
#include <pipeline/Utilities.h>
#include <readerwriter/Utilities.h>
#include <iostream>
#include <sstream>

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

// Prints the PerfProfiler table every N frames when --perf is given
class PerfPrintHandler : public osgGA::GUIEventHandler
{
public:
    PerfPrintHandler(osgVerse::PerfProfiler* p) : _perf(p), _count(0) {}

    virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&)
    {
        if (ea.getEventType() != osgGA::GUIEventAdapter::FRAME) return false;
        if ((++_count % 60) == 0)
        {   // raw numbers plus the derived pressure analysis
            OSG_NOTICE << _perf->toString();
            OSG_NOTICE << osgVerse::PerfAnalyzer::toString(*_perf);
        }
        return false;
    }

protected:
    osg::ref_ptr<osgVerse::PerfProfiler> _perf;
    int _count;
};


// osgVerse defines some built-in shader variables for compatibility use:
// - matrics: VERSE_MATRIX_MVP, VERSE_MATRIX_MV, VERSE_MATRIX_P, VERSE_MATRIX_N
// - texel retrievers: VERSE_TEX1D, VERSE_TEX2D, VERSE_TEX3D, VERSE_TEXCUBE
// - qualifiers: VERSE_VS_IN, VERSE_VS_OUT, VERSE_FS_IN, VERSE_VS_OUT
// - alternative of gl_FragColor: VERSE_FS_FINAL
// Try to use them instead of GLSL ones to make osgVerse work smoothly!

static const char* middleFragmentShaderCode =
{
    "uniform sampler2D DiffuseMetallicBuffer;\n"
    "uniform sampler2D HistoryBuffer;\n"
    "uniform bool UseHistory;"
    "VERSE_FS_IN vec4 texCoord0;\n"
    "VERSE_FS_OUT vec4 fragData;\n"
    "void main() {\n"
    "    vec2 uv0 = texCoord0.xy;\n"
    "    vec4 color = VERSE_TEX2D(DiffuseMetallicBuffer, uv0);\n"
    "    if (UseHistory) {\n"
    "        vec4 history = VERSE_TEX2D(HistoryBuffer, uv0);\n"
    "        color = (color + history) * 0.5;\n"
    "    }\n"
    "    fragData = color.bgra;\n"  // some very simple trick...
    "    VERSE_FS_FINAL(fragData);\n"
    "}\n"
};

static const char* displayFragmentShaderCode =
{
    "uniform sampler2D ColorBuffer;\n"
    "uniform sampler2D DepthBuffer;\n"
    "VERSE_FS_IN vec4 texCoord0;\n"
    "VERSE_FS_OUT vec4 fragData;\n"
    "void main() {\n"
    "    vec2 uv0 = texCoord0.xy;\n"
    "    vec4 color = VERSE_TEX2D(ColorBuffer, uv0);\n"
    "    vec4 depth = VERSE_TEX2D(DepthBuffer, uv0);\n"
    "    fragData = gl_FragCoord.y < 500.0 ? depth : color;\n"
    "    VERSE_FS_FINAL(fragData);\n"
    "}\n"
};

static const char* inputFragmentShaderCode =
{
    "uniform sampler2D DiffuseMap;\n"
    "varying vec4 gl_TexCoord[gl_MaxTextureCoords];\n"
    "void main() {\n"
    "    gl_FragColor = texture2D(DiffuseMap, gl_TexCoord[0].xy);\n"
    "}\n"
};

class UpdateHandlerXR : public osgGA::GUIEventHandler
{
public:
    UpdateHandlerXR(osgVerse::Pipeline* p, osgVerse::Pipeline::Stage* s, osgVerse::RenderCallbackXR* xr)
        : _pipeline(p), _gbuffer(s), _xr(xr) {}

    bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter& aa)
    {
        if (_pipeline.valid() && _xr.valid())
        {
            osgViewer::View* view = static_cast<osgViewer::View*>(&aa);
            if (ea.getEventType() == osgGA::GUIEventAdapter::FRAME)
            {
                osg::Matrix vMatrix, pMatrix; _xr->handleEvents(view->getEventQueue());
                if (_pipeline->updateMatricesForStereoVR(_gbuffer.get(), _xr.get(), vMatrix, pMatrix))
                {
                    // Also apply to main camera
                    osg::Camera* cam = view->getCamera();
                    osgGA::CameraManipulator* mani = view->getCameraManipulator();
                    if (mani) mani->setByInverseMatrix(vMatrix);
                    else cam->setViewMatrix(vMatrix);
                    cam->setProjectionMatrix(pMatrix);
                }
            }
        }
        return false;
    }

protected:
    osg::observer_ptr<osgVerse::Pipeline> _pipeline;
    osg::observer_ptr<osgVerse::Pipeline::Stage> _gbuffer;
    osg::observer_ptr<osgVerse::RenderCallbackXR> _xr;
};

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments = osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    osg::setNotifyHandler(new osgVerse::ConsoleHandler);
    osgVerse::AgentOptions agentOptions = osgVerse::parseAgentOptions(arguments);

    osg::ref_ptr<osg::Node> scene = osgDB::readNodeFiles(arguments); bool customScene = scene.valid();
    if (!scene) scene = osgDB::readNodeFile(BASE_DIR + "/models/Sponza/Sponza.gltf.125,125,125.scale");
    if (!scene) { OSG_WARN << "Failed to load scene model"; return 1; }

    // The scene graph
    osg::ref_ptr<osg::MatrixTransform> sceneRoot = new osg::MatrixTransform;
    sceneRoot->addChild(scene.get());
    osgVerse::Pipeline::setPipelineMask(*sceneRoot, DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK);

    osg::ref_ptr<osg::Node> otherSceneRoot = osgDB::readNodeFile("lz.osg.15,15,1.scale.0,0,-300.trans");
    if (otherSceneRoot.valid())
    {
        otherSceneRoot->getOrCreateStateSet()->addUniform(new osg::Uniform("DiffuseMap", 0));
        osgVerse::Pipeline::setPipelineMask(*otherSceneRoot, CUSTOM_INPUT_MASK);
    }

    // Post-HUD display
    osg::ref_ptr<osg::Camera> postCamera = new osg::Camera;
    postCamera->setClearMask(GL_DEPTH_BUFFER_BIT);
    postCamera->setReferenceFrame(osg::Transform::ABSOLUTE_RF);
    postCamera->setProjectionMatrix(osg::Matrix::ortho2D(0.0, 1.0, 0.0, 1.0));
    postCamera->setViewMatrix(osg::Matrix::identity());
    postCamera->setRenderOrder(osg::Camera::POST_RENDER, 10000);
    postCamera->setComputeNearFarMode(osg::Camera::DO_NOT_COMPUTE_NEAR_FAR);
    osgVerse::Pipeline::setPipelineMask(*postCamera, FORWARD_SCENE_MASK);

    osg::ref_ptr<osg::Group> root = new osg::Group;
    root->addChild(sceneRoot.get());
    if (!customScene) root->addChild(otherSceneRoot.get());
    
    // Create the pipeline and the viewer
    osg::ref_ptr<osgVerse::Pipeline> pipeline = new osgVerse::Pipeline;
    MyViewer viewer(pipeline.get());

    int screenNo = 0; arguments.read("--screen", screenNo);
    viewer.setUpViewOnSingleScreen(screenNo);

    osg::GraphicsContext* gc = viewer.getCamera()->getGraphicsContext();
    if (gc != NULL)
    {
        // 1. Checking GL version is always a good start
        osgVerse::GLVersionData* glData = osgVerse::queryOpenGLVersion(pipeline.get(), true, gc);
        if (glData && (!glData->glslSupported || !glData->fboSupported))
        {
            OSG_FATAL << "[SimplePipeline] Necessary OpenGL features missing. The pipeline "
                      << "can not work on your machine at present." << std::endl;
            return false;
        }

        // 2. Start configuring stages: its resolution and graphics context
        pipeline->startStages(1920, 1080, gc);

        // 3. Add gbuffer stage: this will require the hardware to support MRT
        osgVerse::Pipeline::Stage* gbuffer = pipeline->addInputStage(
            "GBuffer", DEFERRED_SCENE_MASK, 0,
            osgDB::readShaderFile(osg::Shader::VERTEX, SHADER_DIR + "deferred/std_gbuffer.vert.glsl"),
            osgDB::readShaderFile(osg::Shader::FRAGMENT, SHADER_DIR + "deferred/std_gbuffer.frag.glsl"), 5,
            "NormalBuffer", osgVerse::Pipeline::RGBA_INT8,
            "DiffuseMetallicBuffer", osgVerse::Pipeline::RGBA_INT8,
            "SpecularRoughnessBuffer", osgVerse::Pipeline::RGBA_INT8,
            "EmissionOcclusionBuffer", osgVerse::Pipeline::RGBA_FLOAT16,
            "DepthBuffer", osgVerse::Pipeline::DEPTH24_STENCIL8);

        if (arguments.read("--user-module-pre"))
        {
            // Optional, add another custom input pass, which may use forward pipeline to render
            // transparent objects and third party nodekits.
            osgVerse::UserInputModule* inModule = new osgVerse::UserInputModule("Forward", pipeline.get());
            {
                osgVerse::Pipeline::Stage* customIn = inModule->createStages(
                    NULL, NULL,//new osg::Shader(osg::Shader::FRAGMENT, inputFragmentShaderCode),
                    NULL, CUSTOM_INPUT_MASK,
                    "ColorBuffer", gbuffer->getBufferTexture("DiffuseMetallicBuffer"),
                    "DepthBuffer", gbuffer->getBufferTexture(osg::Camera::DEPTH_BUFFER));
            }
            viewer.getCamera()->addUpdateCallback(inModule);
        }

        // 4. Add a custom middle stage
        osgVerse::Pipeline::Stage* testStage = pipeline->addWorkStage("TestStage", 1.0f,
            osgDB::readShaderFile(osg::Shader::VERTEX, SHADER_DIR + "std_common_quad.vert.glsl"),
            new osg::Shader(osg::Shader::FRAGMENT, middleFragmentShaderCode), 1,
            "MiddleBuffer", osgVerse::Pipeline::RGB_INT8);
        //testStage->applyBuffer("ColorBuffer", 0, pipeline.get());  // get last buffer
        testStage->applyBuffer(*gbuffer, "DiffuseMetallicBuffer", 0);

        if (arguments.read("--with-history"))
        {
            // Optional, a stage can record its history buffer data and re-use it at any time.
            // The history buffer is always helpful for post effects like motion-blur or TAA.
            osg::ref_ptr<osgVerse::HistoryBufferCallback> history = new osgVerse::HistoryBufferCallback;
            history->setup(testStage, "MiddleBuffer");
            history->applyStageTexture("HistoryBuffer", 1);
            testStage->applyUniform(new osg::Uniform("UseHistory", true));
        }
        else
            testStage->applyUniform(new osg::Uniform("UseHistory", false));

        if (arguments.read("--user-module-post"))
        {
            // Optional, add another custom input pass, which may use forward pipeline to render
            // transparent objects and third party nodekits.
            osgVerse::UserInputModule* inModule = new osgVerse::UserInputModule("Forward", pipeline.get());
            {
                osgVerse::Pipeline::Stage* customIn = inModule->createStages(
                    NULL, NULL,//new osg::Shader(osg::Shader::FRAGMENT, inputFragmentShaderCode),
                    NULL, CUSTOM_INPUT_MASK,
                    "ColorBuffer", testStage->getBufferTexture("MiddleBuffer"),
                    "DepthBuffer", gbuffer->getBufferTexture(osg::Camera::DEPTH_BUFFER));
            }
            viewer.getCamera()->addUpdateCallback(inModule);
        }

        // 5. Add a custom display stage
        osgVerse::Pipeline::Stage* output = pipeline->addDisplayStage("Final",
            osgDB::readShaderFile(osg::Shader::VERTEX, SHADER_DIR + "std_common_quad.vert.glsl"),
            new osg::Shader(osg::Shader::FRAGMENT, displayFragmentShaderCode),
            osg::Vec4(0.0f, 0.0f, 1.0f, 1.0f));
        output->applyBuffer(*testStage, "MiddleBuffer", "ColorBuffer", 0);
        output->applyBuffer(*gbuffer, "DepthBuffer", 1);

        if (arguments.read("--openxr"))
        {
            // Optional, VR mode
            osgVerse::RenderCallbackXR* xr = new osgVerse::RenderCallbackXR;
#ifdef COPY_MIDDLE_STAGE_TEXTURE_TO_VR
            xr->setup(testStage->camera.get(), 2);  // post-draw callback to endFrame() and submit current stage to VR
#else // COPY_LAST_FRAME_BUFFER_TO_VR
            xr->setup(output->camera.get(), 2);  // post-draw callback to endFrame() and submit last stage (default FB) to VR
#endif
            viewer.addEventHandler(new UpdateHandlerXR(pipeline.get(), gbuffer, xr));  // frame event to beginFrame()

            osg::ref_ptr<osg::Shader> gs = osgDB::readShaderFile(osg::Shader::GEOMETRY, SHADER_DIR + "deferred/std_gbuffer.geom.glsl");
            if (gs.valid()) pipeline->updateStageForStereoVR(gbuffer, gs.get(), true);  // apply single-pass stereo

            // Move the model far from the HMD position to make it visible at first
            sceneRoot->setMatrix(osg::Matrix::translate(0.0f, 0.0f, -scene->getBound().radius()));
        }

        // 6. Apply stages to viewer's slaves, also finish stage configuring
        pipeline->applyStagesToView(&viewer, FORWARD_SCENE_MASK);

        // 7. Add gbuffer stage to depth bliting list
        pipeline->requireDepthBlit(gbuffer, true);
    }

    // Optional: per-pass (camera) and per-node (subgraph) rendering statistics.
    // Only core OSG hooks are used, so the same class also works with a plain forward viewer.
    if (arguments.read("--perf"))
    {
        osgVerse::PerfProfiler* perf = osgVerse::PerfProfiler::instance();
        osgVerse::Pipeline::Stage* gbufferStage = pipeline->getStage("GBuffer");
        osgVerse::Pipeline::Stage* testStagePtr = pipeline->getStage("TestStage");
        if (gbufferStage) perf->watchCamera(gbufferStage->camera.get(), "GBuffer");
        if (testStagePtr) perf->watchCamera(testStagePtr->camera.get(), "TestStage");
        perf->watchNode(sceneRoot.get(), "Scene", osgVerse::PerfProfiler::ALL, root.get());
        viewer.addEventHandler(new PerfPrintHandler(perf));
    }

    // Start the viewer
    viewer.addEventHandler(new osgViewer::StatsHandler);
    viewer.addEventHandler(new osgViewer::WindowSizeHandler);
    viewer.addEventHandler(new osgGA::StateSetManipulator(viewer.getCamera()->getOrCreateStateSet()));
    viewer.setCameraManipulator(new osgGA::TrackballManipulator);
    viewer.setSceneData(root.get());

    // Must use single-threaded if you share buffers between stages!
    viewer.setThreadingModel(osgViewer::Viewer::SingleThreaded);

    // Optional automation for AI agent / scripted testing: set the view, capture and quit
    osgVerse::applyAgentOptions(&viewer, agentOptions);
    return viewer.run();
}
