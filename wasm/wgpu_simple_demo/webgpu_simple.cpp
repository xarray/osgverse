//
// osgVerse on WebGPU: the smallest possible scene graph.
//
// Draws assets/models/Sponza.osgb (preloaded into the page's virtual file
// system) through
//
//     osgViewer -> GraphicsWindowWGPU -> EGL -> gles-on-webgpu -> WebGPU
//
// instead of Emscripten's WebGL 2 emulation. Everything below is ordinary
// osgVerse/OSG code: the only WebGPU-specific statement is the windowing system
// preference on the traits.
//
// Build with -DWEBGPU_SIMPLE_MODEL="http://host/path/model.glb" to load another
// model instead; its textures use unit 0, which is what GraphicsWindowWGPU's
// context supports out of the box.
//

#include <osg/Camera>
#include <osg/ComputeBoundsVisitor>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Image>
#include <osg/MatrixTransform>
#include <osg/Notify>
#include <osg/Program>
#include <osg/Shader>
#include <osg/Texture2D>
#include <osg/Uniform>
#include <osgGA/TrackballManipulator>
#include <osgDB/ReadFile>
#include <osgViewer/GraphicsWindow>
#include <osgViewer/Viewer>

#include <pipeline/Utilities.h>
#include <readerwriter/Utilities.h>

#include <emscripten.h>
#include <emscripten/html5.h>

#include <algorithm>
#include <cstdio>

USE_OSG_PLUGINS()
USE_VERSE_PLUGINS()
// USE_OSG_PLUGINS() leaves out plug-ins with external dependencies; these two
// are needed to decode the images embedded in Sponza.osgb.
USE_OSGPLUGIN(png)
// Decodes the KTX blobs embedded in Sponza.osgb ("*.ktx.verse_ktx").
USE_OSGPLUGIN(verse_ktx)
// Registers osgVerse::GraphicsWindowWGPU under the "WGPU" windowing system name.
USE_GRAPICSWINDOW_IMPLEMENTATION(WGPU)

namespace
{

constexpr int kWidth  = 800;
constexpr int kHeight = 600;

osg::ref_ptr<osgViewer::Viewer> gViewer;
int gFrameCount = 0;

// --------------------------------------------------------------- scene -----
// The fallback scene. It is only used when Sponza.osgb is not available, so the
// page still shows that the context works.
osg::Node *CreateTriangle()
{
    osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array;
    vertices->push_back(osg::Vec3(0.0f, 0.7f, 0.0f));
    vertices->push_back(osg::Vec3(-0.65f, -0.5f, 0.0f));
    vertices->push_back(osg::Vec3(0.65f, -0.5f, 0.0f));

    osg::ref_ptr<osg::Vec4Array> colors = new osg::Vec4Array;
    colors->push_back(osg::Vec4(1.0f, 0.35f, 0.25f, 1.0f));
    colors->push_back(osg::Vec4(0.25f, 1.0f, 0.45f, 1.0f));
    colors->push_back(osg::Vec4(0.30f, 0.55f, 1.0f, 1.0f));

    osg::ref_ptr<osg::Geometry> geometry = new osg::Geometry;
    geometry->setVertexArray(vertices.get());
    geometry->setColorArray(colors.get(), osg::Array::BIND_PER_VERTEX);
    geometry->addPrimitiveSet(new osg::DrawArrays(GL_TRIANGLES, 0, 3));

    // GLES 3 has no fixed-function pipeline, so even this needs a program.
    osg::ref_ptr<osg::Program> program = new osg::Program;
    program->addShader(new osg::Shader(osg::Shader::VERTEX, R"(#version 300 es
precision highp float;
in vec4 osg_Vertex;
in vec4 osg_Color;
uniform mat4 osg_ModelViewProjectionMatrix;
out vec4 vColor;
void main() { vColor = osg_Color; gl_Position = osg_ModelViewProjectionMatrix * osg_Vertex; }
)"));
    program->addShader(new osg::Shader(osg::Shader::FRAGMENT, R"(#version 300 es
precision mediump float;
in vec4 vColor;
out vec4 fragColor;
void main() { fragColor = vColor; }
)"));

    osg::StateSet *ss = geometry->getOrCreateStateSet();
    ss->setAttributeAndModes(program.get(), osg::StateAttribute::ON);
    ss->setMode(GL_DEPTH_TEST, osg::StateAttribute::ON);

    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->addDrawable(geometry.get());
    geode->setName("Triangle");
    return geode.release();
}

// Sponza.osgb stores no shaders, and GLES 3 has no fixed-function pipeline, so
// a minimal program is attached to the root: one texture unit, one directional
// light. Drawables overriding the program (or unit 0) keep their own settings.
osg::Program *CreateSimpleProgram()
{
    osg::ref_ptr<osg::Program> program = new osg::Program;
    program->addShader(new osg::Shader(osg::Shader::VERTEX, R"(#version 300 es
precision highp float;
in vec4 osg_Vertex;
in vec3 osg_Normal;
in vec2 osg_MultiTexCoord0;
uniform mat4 osg_ModelViewProjectionMatrix;
uniform mat4 osg_ModelViewMatrix;
out vec3 vNormal;
out vec2 vTexCoord;
void main()
{
    vNormal = mat3(osg_ModelViewMatrix) * osg_Normal;
    vTexCoord = osg_MultiTexCoord0;
    gl_Position = osg_ModelViewProjectionMatrix * osg_Vertex;
}
)"));
    program->addShader(new osg::Shader(osg::Shader::FRAGMENT, R"(#version 300 es
precision mediump float;
in vec3 vNormal;
in vec2 vTexCoord;
uniform sampler2D diffuseMap;
out vec4 fragColor;
void main()
{
    vec4 albedo = texture(diffuseMap, vTexCoord);
    vec3 lightDir = normalize(vec3(0.45, 0.55, 0.85));
    float ndl = max(dot(normalize(vNormal), lightDir), 0.0);
    fragColor = vec4(albedo.rgb * (0.35 + 0.65 * ndl), 1.0);
}
)"));
    return program.release();
}

// Geometry without a texture still samples unit 0; a white pixel keeps it lit
// instead of black.
osg::Texture2D *CreateWhiteTexture()
{
    osg::ref_ptr<osg::Image> image = new osg::Image;
    image->allocateImage(1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE);
    unsigned char *pixel = image->data();
    pixel[0] = pixel[1] = pixel[2] = pixel[3] = 255;

    osg::ref_ptr<osg::Texture2D> texture = new osg::Texture2D(image.get());
    texture->setFilter(osg::Texture2D::MIN_FILTER, osg::Texture2D::LINEAR);
    texture->setFilter(osg::Texture2D::MAG_FILTER, osg::Texture2D::LINEAR);
    return texture.release();
}

// --------------------------------------------------------------- input -----
// osgVerse's SDL window feeds these through SDL; the canvas surface has no SDL,
// so the page's mouse events are translated here.
struct InputBridge
{
    osgViewer::Viewer *viewer = nullptr;
    int lastX = 0;
    int lastY = 0;
    int button = -1;

    void send(osgGA::GUIEventAdapter::EventType type, float x, float y, unsigned int mask = 0)
    {
        if (!viewer) return;
        osgGA::GUIEventAdapter *ea = new osgGA::GUIEventAdapter;
        ea->setEventType(type);
        ea->setX(x); ea->setY(y);
        ea->setXmin(0.0f); ea->setXmax(float(kWidth));
        ea->setYmin(0.0f); ea->setYmax(float(kHeight));
        // y is already a bottom-left origin coordinate (see OnMouse), so the adapter has to be
        // told that: with the default Y_INCREASING_DOWNWARDS, getYnormalized() negates it a
        // second time and a drag moves the camera the wrong way vertically
        ea->setMouseYOrientation(osgGA::GUIEventAdapter::Y_INCREASING_UPWARDS);
        ea->setButtonMask(mask);
        viewer->getEventQueue()->addEvent(ea);
    }

    void sendWheel(osgGA::GUIEventAdapter::ScrollingMotion motion, float x, float y)
    {
        if (!viewer) return;
        osgGA::GUIEventAdapter *ea = new osgGA::GUIEventAdapter;
        ea->setEventType(osgGA::GUIEventAdapter::SCROLL);
        ea->setScrollingMotion(motion);
        ea->setX(x); ea->setY(y);
        ea->setXmin(0.0f); ea->setXmax(float(kWidth));
        ea->setYmin(0.0f); ea->setYmax(float(kHeight));
        ea->setMouseYOrientation(osgGA::GUIEventAdapter::Y_INCREASING_UPWARDS);
        viewer->getEventQueue()->addEvent(ea);
    }
};

InputBridge gInput;

EM_BOOL OnMouse(int eventType, const EmscriptenMouseEvent *e, void *userData)
{
    const bool isDown = eventType == EMSCRIPTEN_EVENT_MOUSEDOWN;
    const bool isUp   = eventType == EMSCRIPTEN_EVENT_MOUSEUP;
    gInput.viewer = gViewer.get();
    gInput.lastX = e->targetX; gInput.lastY = e->targetY;

    // Emscripten stopped filling canvasX/canvasY, so they stay 0 and every event
    // used to arrive at the same point. targetX/targetY are the pointer position
    // relative to the canvas (top-left origin), and OSG expects a bottom-left
    // origin, hence the flipped y.
    const float x = float(e->targetX);
    const float y = float(kHeight - e->targetY);

    // The DOM reports the currently pressed buttons as 1 = left, 2 = right,
    // 4 = middle; osgGA::TrackballManipulator picks its drag mode from this mask.
    unsigned int mask = 0;
    if (e->buttons & 1) mask |= osgGA::GUIEventAdapter::LEFT_MOUSE_BUTTON;
    if (e->buttons & 4) mask |= osgGA::GUIEventAdapter::MIDDLE_MOUSE_BUTTON;
    if (e->buttons & 2) mask |= osgGA::GUIEventAdapter::RIGHT_MOUSE_BUTTON;

    if (isDown)
    {
        gInput.button = (e->button == 2) ? 3 : (e->button == 1 ? 2 : 1);
        gInput.send(osgGA::GUIEventAdapter::PUSH, x, y, mask);
    }
    else if (isUp)
    {
        gInput.send(osgGA::GUIEventAdapter::RELEASE, x, y, mask);
    }
    else
    {
        gInput.send(osgGA::GUIEventAdapter::DRAG, x, y, mask);
    }
    return EM_TRUE;
}

EM_BOOL OnWheel(int, const EmscriptenWheelEvent *e, void *)
{
    gInput.viewer = gViewer.get();
    gInput.sendWheel(e->deltaY > 0 ? osgGA::GUIEventAdapter::SCROLL_UP
                                   : osgGA::GUIEventAdapter::SCROLL_DOWN,
                     float(e->mouse.targetX), float(kHeight - e->mouse.targetY));
    return EM_TRUE;
}

// ---------------------------------------------------------------- loop -----
void Tick()
{
    if (!gViewer || gViewer->done())
    {
        emscripten_cancel_main_loop();
        return;
    }

    ++gFrameCount;
    gViewer->frame();

    if (gFrameCount == 1) std::printf("[wgpu_simple_demo] first frame submitted\n");
    else if (gFrameCount % 300 == 0)
        std::printf("[wgpu_simple_demo] frame %d submitted\n", gFrameCount);
}

}  // namespace

int main(int argc, char **argv)
{
    // Let the read-file callback strip Sponza's fixed-function state
    // (GL_TEXTURE_2D, GL_NORMALIZE, materials and so on) while the model is
    // loaded: GLES 3 rejects those modes with GL_INVALID_ENUM.
    osgVerse::InitParameters params =
        osgVerse::defaultInitParameters(osgVerse::FixedFunctionRemoval);
    osgVerse::globalInitialize(argc, argv, params);

    osg::ref_ptr<osg::Group> root = new osg::Group;
    osg::ref_ptr<osg::Node> scene;
    bool fallbackTriangle = false;
#ifdef WEBGPU_SIMPLE_MODEL
    scene = osgDB::readNodeFile(WEBGPU_SIMPLE_MODEL);
    if (!scene.valid())
        std::printf("[wgpu_simple_demo] could not read %s\n", WEBGPU_SIMPLE_MODEL);
#else
    scene = osgDB::readNodeFile("assets/models/Sponza.osgb");
    if (!scene.valid())
        std::printf("[wgpu_simple_demo] could not read assets/models/Sponza.osgb\n");
#endif
    if (!scene.valid())
    {
        scene = CreateTriangle();
        fallbackTriangle = true;
    }
    root->addChild(scene.get());

    // One texture unit is enough for the current WebGPU context: unit 0 is the
    // base color of every Sponza drawable (units 1 and 3 are ORM / normal maps
    // and are ignored by the simple program).
    osg::StateSet *states = root->getOrCreateStateSet();
    states->setAttributeAndModes(CreateSimpleProgram(), osg::StateAttribute::ON);
    states->addUniform(new osg::Uniform("diffuseMap", 0));
    states->setTextureAttributeAndModes(0, CreateWhiteTexture(), osg::StateAttribute::ON);

    const osg::BoundingSphere bound = root->getBound();
    const double radius = std::max(double(bound.radius()), 1.0);

    osg::ref_ptr<osgViewer::Viewer> viewer = new osgViewer::Viewer;
    viewer->setThreadingModel(osgViewer::Viewer::SingleThreaded);
    viewer->setSceneData(root.get());

    // Sponza is Z-up and much longer along X, so a three-quarter view from one
    // end of the courtyard reads better than OSG's default -Y home position.
    osg::Vec3d homeEye(0.0, 0.0, 2.6), homeCenter(0.0, 0.0, 0.0), homeUp(0.0, 1.0, 0.0);
    if (!fallbackTriangle)
    {
        homeEye = bound.center() + osg::Vec3d(-radius * 2.4, -radius * 0.6, radius * 0.7);
        homeCenter = bound.center(); homeUp.set(0.0, 0.0, 1.0);
    }

    osg::ref_ptr<osgGA::TrackballManipulator> manipulator = new osgGA::TrackballManipulator;
    manipulator->setAutoComputeHomePosition(false);
    manipulator->setHomePosition(homeEye, homeCenter, homeUp);
    viewer->setCameraManipulator(manipulator);

    osg::ref_ptr<osg::GraphicsContext::Traits> traits = new osg::GraphicsContext::Traits;
    traits->x = 0; traits->y = 0; traits->width = kWidth; traits->height = kHeight;
    traits->alpha = 8; traits->depth = 24; traits->stencil = 8;
    traits->windowDecoration = false; traits->doubleBuffer = true;
    traits->readDISPLAY(); traits->setUndefinedScreenDetailsToDefaultScreen();
    traits->windowingSystemPreference = "WGPU";

    osg::ref_ptr<osg::GraphicsContext> gc = osg::GraphicsContext::createGraphicsContext(traits.get());
    if (!gc.valid())
    {
        std::printf("[wgpu_simple_demo] could not create the WGPU graphics context\n");
        return 1;
    }

    osg::Camera *camera = viewer->getCamera();
    camera->setGraphicsContext(gc.get());
    camera->setViewport(0, 0, traits->width, traits->height);
    camera->setProjectionMatrixAsPerspective(45.0, double(traits->width) / traits->height,
                                             radius * 0.01, radius * 20.0);
    camera->setClearColor(osg::Vec4(0.18f, 0.20f, 0.24f, 1.0f));

    viewer->realize();
    gViewer = viewer;

    // The canvas texture taken while EGL was initialized belongs to this task;
    // submit whatever realize() recorded before the first animation frame.
    glFlush();

    gInput.viewer = viewer;
    // "#canvas" is the selector the WebGPU surface was created from; html5.h has
    // no EMSCRIPTEN_EVENT_TARGET_CANVAS, so the element is named directly.
    emscripten_set_mousedown_callback("#canvas", NULL, 1, OnMouse);
    emscripten_set_mouseup_callback("#canvas", NULL, 1, OnMouse);
    emscripten_set_mousemove_callback("#canvas", NULL, 1, OnMouse);
    emscripten_set_wheel_callback("#canvas", NULL, 1, OnWheel);

    emscripten_set_main_loop(Tick, 0, 0);
    return 0;
}
