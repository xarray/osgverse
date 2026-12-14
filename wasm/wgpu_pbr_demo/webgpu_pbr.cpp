//
// osgVerse on WebGPU: the deferred PBR pipeline of osgVerse_Viewer.
//
// This is the second WebGPU example. Instead of a hand written program it builds
// the same standard pipeline as applications/viewer (osgVerse::StandardPipelineViewer
// -> setupStandardPipeline): G-Buffer, cascaded shadows, SSAO, clustered PBR
// lighting with the baked IBL of assets/skyboxes/barcelona.ibl.rseq, bloom, eye
// adaptation, tone mapping and FXAA, all rendered by OSG's FBO cameras through
//
//     osgViewer -> Pipeline -> GraphicsWindowWGPU -> EGL -> gles-on-webgpu -> WebGPU
//
// Passes the WebGPU back-end cannot run yet are compiled out with VERSE_WEBGPU
// (see pipeline/PipelineStandard.cpp), which is why the deferred PBR path here
// may differ slightly from the desktop one. Everything is behind that macro, so
// the OpenGL/GLES builds are untouched.
//
// WORK IN PROGRESS: the deferred chain samples the G-Buffer depth texture from
// the SSAO/SSGI/Lighting passes, and gles-on-webgpu cannot bind a depth texture
// to a sampler2D yet (WebGPU only allows texture_depth_2d there). Until that
// lands - see gles-on-webgpu/TODO_DEFERRED_PIPELINE.md, items P0-1..P0-4 - this
// page renders the G-Buffer but not the lit image.
//

#include <osg/ComputeBoundsVisitor>
#include <osg/Image>
#include <osg/MatrixTransform>
#include <osg/Notify>
#include <osg/Texture2D>
#include <osgGA/TrackballManipulator>
#include <osgDB/ReadFile>
#include <osgViewer/GraphicsWindow>
#include <osgViewer/Viewer>

#ifdef WEBGPU_OFFSCREEN
#    include <osg/Program>
#    include <osg/Shader>
#    include <osgDB/WriteFile>
#    include <readerwriter/GraphicsWindowWGPU.h>
#endif

#include <pipeline/LightModule.h>
#include <pipeline/Pipeline.h>
#include <pipeline/ShadowModule.h>
#include <pipeline/Utilities.h>
#include <readerwriter/Utilities.h>

#include <emscripten.h>
#include <emscripten/html5.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

USE_OSG_PLUGINS()
USE_VERSE_PLUGINS()
// USE_OSG_PLUGINS() leaves out plug-ins with external dependencies; these are
// needed to decode the images embedded in Sponza.osgb.
USE_OSGPLUGIN(png)
// Decodes the KTX blobs embedded in Sponza.osgb ("*.ktx.verse_ktx") and the
// GLSL modules loaded through SHADER_DIR at run time.
USE_OSGPLUGIN(verse_ktx)
// Reads the Radiance .hdr sky image (assets/skyboxes/barcelona.hdr).
USE_OSGPLUGIN(hdr)
// Reads the baked IBL ("barcelona.ibl.rseq", a multi-frame raw image sequence) and
// the other image formats through the osgVerse image reader.
USE_OSGPLUGIN(verse_image)
// Registers osgVerse::GraphicsWindowWGPU under the "WGPU" windowing system name.
USE_GRAPICSWINDOW_IMPLEMENTATION(WGPU)

namespace
{

constexpr int kWidth  = 800;
constexpr int kHeight = 600;

osg::ref_ptr<osgViewer::Viewer> gViewer;
int gFrameCount = 0;

// --------------------------------------------------------------- input -----
// osgVerse's SDL window feeds these through SDL; the canvas surface has no SDL,
// so the page's mouse events are translated here.
struct InputBridge
{
    osgViewer::Viewer *viewer = nullptr;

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
        gInput.send(osgGA::GUIEventAdapter::PUSH, x, y, mask);
    else if (isUp)
        gInput.send(osgGA::GUIEventAdapter::RELEASE, x, y, mask);
    else
        gInput.send(osgGA::GUIEventAdapter::DRAG, x, y, mask);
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
#ifdef WEBGPU_OFFSCREEN
// Offscreen builds are the headless verification path: the pbuffer is read back
// with glReadPixels, the frame is written to frame.png (fetch it with
// Module.FS.readFile from the page) and a coarse luminance map is printed, so a
// CI log alone shows whether the deferred chain produced an image at all.
void DumpFrame(int frame, const char *fileName)
{
    osg::ref_ptr<osg::Image> image = new osg::Image;
    image->allocateImage(kWidth, kHeight, 1, GL_RGBA, GL_UNSIGNED_BYTE);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, kWidth, kHeight, GL_RGBA, GL_UNSIGNED_BYTE, image->data());
    const unsigned int error = glGetError();
    if (error != GL_NO_ERROR)
        std::printf("[wgpu_pbr_demo] glReadPixels error 0x%x\n", error);

    const unsigned char *data = image->data();
    const size_t pixelCount = size_t(kWidth) * kHeight;
    double sum[3] = { 0.0, 0.0, 0.0 };
    double minLum = 1.0e9, maxLum = -1.0e9;
    size_t nonClear = 0;
    for (size_t i = 0; i < pixelCount; ++i)
    {
        const unsigned char *p = data + i * 4;
        for (int c = 0; c < 3; ++c) sum[c] += p[c];
        const double lum = (0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2]) / 255.0;
        minLum = std::min(minLum, lum); maxLum = std::max(maxLum, lum);
        // The pipeline clears the G-Buffer, the display stage tone-maps it, so
        // only pixels that differ from the viewer clear colour (46, 51, 61) say
        // something about the render
        if (std::abs(p[0] - 46) > 8 || std::abs(p[1] - 51) > 8 || std::abs(p[2] - 61) > 8)
            ++nonClear;
    }
    std::printf("[wgpu_pbr_demo] frame %d readback: mean=(%.1f,%.1f,%.1f) minLum=%.3f "
                "maxLum=%.3f nonClear=%.1f%%\n",
                frame, sum[0] / pixelCount, sum[1] / pixelCount, sum[2] / pixelCount, minLum,
                maxLum, 100.0 * double(nonClear) / double(pixelCount));

    // 64x24 luminance map, printed top row first (glReadPixels is bottom-up)
    static const char *kRamp = " .:-=+*#%@";
    const int cols = 64, rows = 24;
    std::printf("[wgpu_pbr_demo] frame %d map:\n", frame);
    for (int row = rows - 1; row >= 0; --row)
    {
        std::string line;
        for (int col = 0; col < cols; ++col)
        {
            const int x = std::min(kWidth - 1, (col * kWidth + kWidth / 2) / cols);
            const int y = std::min(kHeight - 1, (row * kHeight + kHeight / 2) / rows);
            const unsigned char *p = data + (size_t(y) * kWidth + x) * 4;
            const double lum = (0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2]) / 255.0;
            const int level = std::max(0, std::min(9, int(lum * 9.999)));
            line += kRamp[level];
        }
        std::printf("  |%s|\n", line.c_str());
    }

    if (osgDB::writeImageFile(*image, fileName))
        std::printf("[wgpu_pbr_demo] frame %d written to %s\n", frame, fileName);
    else
        std::printf("[wgpu_pbr_demo] could not write %s\n", fileName);
}

// The lit image alone cannot tell which deferred stage broke, so a 2x2 grid
// sampling the G-Buffer channels (normal, albedo+metallic, specular+roughness
// and the depth texture itself) is drawn for a few frames after the first
// readback. Sampling DepthBuffer through a sampler2D is also the end-to-end
// check of the back-end's depth mirror.
osg::ref_ptr<osg::Camera> gDebugGrid;

void AddDebugGrid()
{
    osgVerse::StandardPipelineViewer *viewer =
        static_cast<osgVerse::StandardPipelineViewer *>(gViewer.get());
    osgVerse::Pipeline *pipeline = viewer ? viewer->getPipeline() : NULL;
    if (!pipeline) return;

    osg::ref_ptr<osg::Shader> vs =
        osgDB::readShaderFile(osg::Shader::VERTEX, SHADER_DIR + "std_common_quad.vert.glsl");
    osg::ref_ptr<osg::Shader> fs =
        osgDB::readShaderFile(osg::Shader::FRAGMENT, SHADER_DIR + "std_common_quad.frag.glsl");
    if (!vs.valid() || !fs.valid())
    {
        std::printf("[wgpu_pbr_demo] could not read the debug quad shaders\n");
        return;
    }
    pipeline->createShaderDefinitionsFromPipeline(vs.get());
    pipeline->createShaderDefinitionsFromPipeline(fs.get());

    osg::ref_ptr<osg::Program> program = new osg::Program;
    program->addShader(vs.get());
    program->addShader(fs.get());

    osg::ref_ptr<osg::Camera> camera = new osg::Camera;
    camera->setName("WgpuDebugGrid");
    camera->setReferenceFrame(osg::Transform::ABSOLUTE_RF);
    camera->setProjectionMatrix(osg::Matrix::ortho2D(0.0, 1.0, 0.0, 1.0));
    camera->setViewMatrix(osg::Matrix::identity());
    // The pipeline's last stage draws at POST_RENDER 10000, so this lands on top.
    camera->setRenderOrder(osg::Camera::POST_RENDER, 10001);
    camera->setClearMask(0);
    camera->setAllowEventFocus(false);
    camera->setComputeNearFarMode(osg::Camera::DO_NOT_COMPUTE_NEAR_FAR);

    const char *kViews[4][2] = {{"GBuffer", "NormalBuffer"},
                                {"GBuffer", "DiffuseMetallicBuffer"},
                                {"GBuffer", "SpecularRoughnessBuffer"},
                                {"GBuffer", "DepthBuffer"}};
    for (int i = 0; i < 4; ++i)
    {
        osgVerse::Pipeline::Stage *stage = pipeline->getStage(kViews[i][0]);
        osg::Texture *texture = stage ? stage->getBufferTexture(kViews[i][1]) : NULL;
        if (!texture)
        {
            std::printf("[wgpu_pbr_demo] debug grid: no %s.%s\n", kViews[i][0], kViews[i][1]);
            continue;
        }

        osg::ref_ptr<osg::Geode> quad = osgVerse::createScreenQuad(
            osg::Vec3((i % 2) * 0.5f, (i / 2) * 0.5f, 0.0f), 0.5f, 0.5f,
            osg::Vec4(0.0f, 0.0f, 1.0f, 1.0f));
        osg::StateSet *ss = quad->getOrCreateStateSet();
        ss->setAttributeAndModes(program.get(), osg::StateAttribute::ON);
        ss->setTextureAttributeAndModes(0, texture, osg::StateAttribute::ON);
        ss->addUniform(new osg::Uniform("ColorBuffer", 0));
        ss->setMode(GL_DEPTH_TEST, osg::StateAttribute::OFF);
        ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
        camera->addChild(quad.get());
    }

    osg::Group *root = dynamic_cast<osg::Group *>(gViewer->getSceneData());
    if (root) root->addChild(camera.get());
    gDebugGrid = camera;
}

void RemoveDebugGrid()
{
    osg::Group *root = gViewer.valid() ? dynamic_cast<osg::Group *>(gViewer->getSceneData()) : NULL;
    if (root && gDebugGrid.valid()) root->removeChild(gDebugGrid.get());
    gDebugGrid = NULL;
}

// TEMP diagnostic: draw the two shadow maps side by side, raw (R is always 1, G is the stored
// light-space y, B the stored depth), so the content can be compared with the desktop render
osg::ref_ptr<osg::Camera> gShadowDebug;

void AddShadowMapDebug()
{
    osgVerse::StandardPipelineViewer *viewer =
        static_cast<osgVerse::StandardPipelineViewer *>(gViewer.get());
    osgVerse::Pipeline *pipeline = viewer ? viewer->getPipeline() : NULL;
    osgVerse::ShadowModule *shadow = pipeline ?
        static_cast<osgVerse::ShadowModule *>(pipeline->getModule("Shadow")) : NULL;
    if (!shadow) { std::printf("[wgpu_pbr_demo] shadow-map debug: no Shadow module\n"); return; }

    osg::ref_ptr<osg::Shader> vs =
        osgDB::readShaderFile(osg::Shader::VERTEX, SHADER_DIR + "std_common_quad.vert.glsl");
    osg::ref_ptr<osg::Shader> fs =
        osgDB::readShaderFile(osg::Shader::FRAGMENT, SHADER_DIR + "std_common_quad.frag.glsl");
    if (!vs.valid() || !fs.valid()) return;
    pipeline->createShaderDefinitionsFromPipeline(vs.get());
    pipeline->createShaderDefinitionsFromPipeline(fs.get());
    osg::ref_ptr<osg::Program> program = new osg::Program;
    program->addShader(vs.get()); program->addShader(fs.get());

    osg::ref_ptr<osg::Camera> camera = new osg::Camera;
    camera->setName("WgpuShadowDebug");
    camera->setReferenceFrame(osg::Transform::ABSOLUTE_RF);
    camera->setProjectionMatrix(osg::Matrix::ortho2D(0.0, 1.0, 0.0, 1.0));
    camera->setViewMatrix(osg::Matrix::identity());
    camera->setRenderOrder(osg::Camera::POST_RENDER, 10001);
    camera->setClearMask(0);
    camera->setAllowEventFocus(false);
    camera->setComputeNearFarMode(osg::Camera::DO_NOT_COMPUTE_NEAR_FAR);

    for (int i = 0; i < 2; ++i)
    {
        osg::Texture2D *tex = shadow->getFilterableTexture(i);
        if (!tex) continue;
        osg::ref_ptr<osg::Geode> quad = osgVerse::createScreenQuad(
            osg::Vec3(float(i) * 0.5f, 0.0f, 0.0f), 0.5f, 1.0f, osg::Vec4(0, 0, 0, 1));
        osg::StateSet *ss = quad->getOrCreateStateSet();
        ss->setAttributeAndModes(program.get(), osg::StateAttribute::ON);
        ss->setTextureAttributeAndModes(0, tex, osg::StateAttribute::ON);
        ss->addUniform(new osg::Uniform("ColorBuffer", 0));
        ss->setMode(GL_DEPTH_TEST, osg::StateAttribute::OFF);
        ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
        camera->addChild(quad.get());
    }
    osg::Group *root = dynamic_cast<osg::Group *>(gViewer->getSceneData());
    if (root) root->addChild(camera.get());
    gShadowDebug = camera;
}

void RemoveShadowMapDebug()
{
    osg::Group *root = gViewer.valid() ? dynamic_cast<osg::Group *>(gViewer->getSceneData()) : NULL;
    if (root && gShadowDebug.valid()) root->removeChild(gShadowDebug.get());
    gShadowDebug = NULL;
}


// Camera angles the offscreen build renders for the shadow review: azimuth/elevation in degrees
// around the scene centre, and the distance as a multiple of the scene radius. The last three
// come close to the wall so grazing-sun acne, if any, shows up.
struct ShotView { double azimuth, elevation, distance; };
const ShotView kShotViews[] = {
    { -30.0, 22.0, 2.4 },   // overview, the interactive home position
    {  35.0, 18.0, 2.2 },   // opposite corner
    { 150.0, 25.0, 2.4 },   // back
    { -70.0,  8.0, 1.25 },  // low + close, sun grazing the wall
    {  20.0, 50.0, 1.9 },   // high, looking into the courtyard
    { -150.0, 12.0, 1.4 },  // close corner from the far side
};
const int kNumShotViews = int(sizeof(kShotViews) / sizeof(kShotViews[0]));
const int kShotStart = 12;  // first frame of the angle sweep, after the G-Buffer sanity shots
const int kShotBlock = 6;   // frames per angle: warm-up, then a readback on the last one

osg::Vec3d gShotCenter;
double gShotRadius = 1.0;

void SetShotView(int i)
{
    const double d2r = 3.14159265358979323846 / 180.0;
    const ShotView& v = kShotViews[i];
    const double az = v.azimuth * d2r, el = v.elevation * d2r;
    const osg::Vec3d dir(std::cos(el) * std::cos(az), std::cos(el) * std::sin(az), std::sin(el));
    const osg::Vec3d eye = gShotCenter + dir * (gShotRadius * v.distance);
    gViewer->getCamera()->setViewMatrixAsLookAt(eye, gShotCenter, osg::Vec3d(0.0, 0.0, 1.0));
}
#endif

void Tick()
{
    if (!gViewer || gViewer->done())
    {
        emscripten_cancel_main_loop();
        return;
    }

    ++gFrameCount;
    gViewer->frame();

    if (gFrameCount == 1) std::printf("[wgpu_pbr_demo] first frame submitted\n");
    else if (gFrameCount % 300 == 0)
        std::printf("[wgpu_pbr_demo] frame %d submitted\n", gFrameCount);

#ifdef WEBGPU_OFFSCREEN
    // TEMP diagnostic: install shot 0 on the very first frame, so every frame of the run uses the
    // same view. If the shadow result then matches the desktop, the per-frame light-matrix update
    // (ShadowSpaceMatrices) is not reaching the combine shader, and the shadow map/lookup only
    // agree when the camera has not moved since the first upload.
    if (gFrameCount == 1) SetShotView(0);

    // TEMP diagnostic: the camera depth range decides how much of the (16-bit) depth mirror
    // resolves the scene
    if (gFrameCount == 15)
    {
        double fov, ratio, zn, zf;
        gViewer->getCamera()->getProjectionMatrix().getPerspective(fov, ratio, zn, zf);
        osgVerse::DeferredRenderCallback* cb =
            static_cast<osgVerse::StandardPipelineViewer*>(gViewer.get())->getPipeline()
                ->getDeferredCallback();
        osg::Vec2d nf = cb ? cb->getCalculatedNearFar() : osg::Vec2d(-1.0, -1.0);
        osg::Vec3d eye = osg::Matrix::inverse(gViewer->getCamera()->getViewMatrix()).getTrans();
        std::printf("[wgpu_pbr_demo] eye=(%.4f %.4f %.4f) center=(%.4f %.4f %.4f)\n",
                    eye.x(), eye.y(), eye.z(), gShotCenter.x(), gShotCenter.y(), gShotCenter.z());
        std::printf("[wgpu_pbr_demo] proj fov=%.3f ratio=%.3f zn=%.2f zf=%.2f radius=%.2f "
                    "calcNearFar=%.2f/%.2f cnearfar=%d\n",
                    fov, ratio, zn, zf, gShotRadius, nf[0], nf[1],
                    int(gViewer->getCamera()->getComputeNearFarMode()));
    }
    // The early readback catches states that depend on the run-once IBL stages, and
    // the debug grid in between saves the G-Buffer channels.
    if (gFrameCount == 6) AddDebugGrid();
    else if (gFrameCount == 8) DumpFrame(gFrameCount, "gbuffer.png");
    else if (gFrameCount == 10) RemoveDebugGrid();
    else if (gFrameCount == 13) AddShadowMapDebug();          // TEMP shadow-map dump
    else if (gFrameCount == 14) DumpFrame(gFrameCount, "shadowmaps.png");
    else if (gFrameCount == 15) RemoveShadowMapDebug();

    // Then one readback per camera angle for the shadow review. The view is installed on the
    // first frame of each block so the cascades are refitted and re-rasterised for that framing,
    // and the image is taken on the last, after kShotBlock - 1 frames of warm-up.
    const int shotFrame = gFrameCount - kShotStart;
    if (shotFrame >= 0 && shotFrame < kNumShotViews * kShotBlock)
    {
        const int shot = shotFrame / kShotBlock, phase = shotFrame % kShotBlock;
        if (phase == 0) SetShotView(shot);
        else if (phase == kShotBlock - 1)
        {
            char name[32];
            std::snprintf(name, sizeof(name), "shot_%d.png", shot);
            DumpFrame(gFrameCount, name);
        }
    }
    if (gFrameCount >= kShotStart + kNumShotViews * kShotBlock) emscripten_cancel_main_loop();
#endif
}

}  // namespace

int main(int argc, char **argv)
{
    // DefaultParameters also adds tangents (PBR needs them for normal mapping)
    // and strips Sponza's fixed-function state, which GLES 3 rejects.
    osgVerse::InitParameters params = osgVerse::defaultInitParameters();
    osgVerse::globalInitialize(argc, argv, params);

    osg::ref_ptr<osg::Node> scene = osgDB::readNodeFile("assets/models/Sponza.osgb");
    if (!scene.valid())
    {
        std::printf("[wgpu_pbr_demo] could not read assets/models/Sponza.osgb\n");
        return 1;
    }

    // The pipeline renders the DEFERRED_SCENE_MASK cameras; the shadow module
    // additionally rasterizes everything marked as a caster.
    osg::ref_ptr<osg::MatrixTransform> sceneRoot = new osg::MatrixTransform;
    sceneRoot->setName("PbrSceneRoot");
    sceneRoot->addChild(scene.get());
    osgVerse::Pipeline::setPipelineMask(*sceneRoot, DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK);

    // Same pipeline parameters as osgVerse_Viewer. The windowing system is
    // passed in before realize(), and withEmbeddedViewer lets queryOpenGLVersion()
    // use that context instead of opening a second EGL window for the capability
    // probe (a second GraphicsWindowWGPU would create another EGL surface on the
    // same canvas).
    // WGSL has no samplerBuffer (buffer textures), and gles-on-webgpu's WGSL translator cannot
    // express one either, so the light table has to use the sampler2D fallback path. The switch
    // has to be set before the pipeline is created: ShaderLibrary stops defining
    // VERSE_LIGHT_BUFFER and LightModule uploads the table as a texture instead of a TBO, so the
    // shader and the GL side always agree.
    osgVerse::g_disableTextureBuffer = true;

    // The sky image and its baked IBL come from assets/skyboxes, exactly as osgVerse_Viewer does:
    // passing the .hdr name makes StandardPipelineParameters load "barcelona.ibl.rseq" sitting next
    // to it (BRDF LUT + prefiltered environment + irradiance convolution). skyboxIBL is then valid,
    // so the run-once Prefilter/IrrConvolution stages are not created and no IBL is generated at
    // run time.
    osgVerse::StandardPipelineParameters spp(SHADER_DIR, SKYBOX_DIR + "barcelona.hdr");
    spp.originWidth = kWidth; spp.originHeight = kHeight;
    spp.withEmbeddedViewer = true;
    spp.enablePostEffects = true;
    spp.enableAO = true;
    // No 3DGS content is loaded here, so the sorter has nothing to do; leaving it on would only
    // start a worker thread and wait on a GL fence every frame, which the WebGPU path cannot
    // afford (it blocks the browser's main thread).
    spp.enable3DGS = false;
    // The WebGPU path cannot afford the desktop defaults. The two-costs to cut are:
    //  * the three 4096x4096 shadow cascades: each is a full re-rasterisation of the scene into
    //    an RGBA16F colour target plus its blur chain, and the WebGPU back-end adds a depth
    //    mirror pass on top. Two 2048 cascades keep the shadow quality where it is visible
    //    (cascade 0 covers the near range at the same texel density as one 4096 cascade over
    //    half its range) at a quarter of the fill cost.
    //  * SSGI: the screen-space GI pass marches the depth buffer every frame and is the pass
    //    the back-end is slowest at; the ambient term already comes from the baked IBL, so the
    //    difference is mostly contact brightness.
    spp.shadowResolution = 2048;
    spp.shadowNumber = 2;
    spp.enableGI = false;
    // WebGPU-specific shadow bias. The shadow depth lives in an RGBA16F colour channel, whose
    // half-float quantization step around |z| == 1 is ~4.9e-4 - the same order as the desktop
    // default plane-fixed bias (5e-4). One rounding step of the storage is then enough to make a
    // stored texel read as an occluder, i.e. the close-range acne the desktop GL path does not
    // show. Raising the constant part of the receiver-plane bias to a few quantization steps
    // gives the comparison that margin without the peter-panning a large constant bias adds,
    // because it is still projected along the receiver plane at every filter tap.
    spp.shadowPlaneFixedBias = 5.0e-4f;  // desktop default, under investigation

    // TEMP diagnostic: report what the combine shader actually samples from the shadow map.
    // Green = a stored depth above 0.5 (map content reached the shader), red = 0.5 or below
    // (a cleared-to-1 map would be green everywhere; a failed/zero binding would be red)
    {
        std::string src = spp.shaders.shadowCombineFS->getShaderSource();
        const std::string s1 = "float getCascadeShadowValue(";
        const std::string r1 = "float gDiagStored = -9.0, gDiagRecv = -9.0;\nfloat getCascadeShadowValue(";
        const std::string s2 = "float texelDepthDelta = getShadowBiasScale(cascade);";
        const std::string r2 = s2 + "\n    gDiagStored = GetDepthFromShadowMap(shadowMap, lightProjUV.xy);"
                                    "\n    gDiagRecv = depth;";
        const std::string s3 = "fragData = colorData;";
        const std::string r3 =
            "float dd = gDiagStored - gDiagRecv; float rr = 0.0, gg = 0.0, bb = 0.0;\n"
            "    if (dd < -0.1) rr = 1.0; else if (dd < -0.003) rr = 1.0, gg = 1.0;\n"
            "    else if (dd < 0.003) bb = 1.0; else gg = 1.0;\n"
            "    fragData = vec4(rr, gg, bb, 1.0);";
        size_t p1 = src.find(s1), p2 = src.find(s2), p3 = src.find(s3);
        std::printf("[wgpu_pbr_demo] diag patch: %d %d %d\n", p1 != std::string::npos,
                    p2 != std::string::npos, p3 != std::string::npos);
        if (p1 != std::string::npos) src.replace(p1, s1.size(), r1);
        if (p2 != std::string::npos) src.replace(src.find(s2), s2.size(), r2);
        if (p3 != std::string::npos) src.replace(src.find(s3), s3.size(), r3);
        spp.shaders.shadowCombineFS = new osg::Shader(osg::Shader::FRAGMENT, src);
    }
    // The forward sky-box camera paints over the deferred result on the WebGPU back-end (it is
    // not depth-tested against the G-Buffer, so the sky ends up covering the model), so the sky
    // stays off until that is fixed. The desktop comparison runs with --no-sky as well, which
    // leaves the model lighting of both paths directly comparable.
    osg::ref_ptr<osgVerse::StandardPipelineViewer> viewer =
        new osgVerse::StandardPipelineViewer(spp, false, false);
    viewer->setThreadingModel(osgViewer::Viewer::SingleThreaded);

    const osg::BoundingSphere bound = sceneRoot->getBound();
    const double radius = std::max(double(bound.radius()), 1.0);
    const osg::Vec3d homeEye =
        bound.center() + osg::Vec3d(-radius * 2.4, -radius * 0.6, radius * 0.7);

#ifdef WEBGPU_OFFSCREEN
    // The shot sweep in Tick() orbits this centre at this radius.
    gShotCenter = bound.center();
    gShotRadius = radius;
#endif

#ifdef WEBGPU_OFFSCREEN
    // Deterministic framing for the readback: no manipulator, the view matrix is
    // set once and stays put, so two runs produce the same image.
    osg::Vec3d forward = bound.center() - homeEye; forward.normalize();
    osg::Vec3d side = forward ^ osg::Vec3d(0.0, 0.0, 1.0);
    if (side.length() < 1.0e-6) side.set(1.0, 0.0, 0.0);
    side.normalize();
    const osg::Vec3d up = side ^ forward;
    viewer->getCamera()->setViewMatrixAsLookAt(homeEye, bound.center(), up);
#else
    // setTransformation() puts the manipulator where setHomePosition() asked for:
    // without it the first frames use the manipulator's internal default view.
    osg::ref_ptr<osgGA::TrackballManipulator> manipulator = new osgGA::TrackballManipulator;
    manipulator->setAutoComputeHomePosition(false);
    manipulator->setHomePosition(homeEye, bound.center(), osg::Vec3d(0.0, 0.0, 1.0));
    manipulator->setTransformation(homeEye, bound.center(), osg::Vec3d(0.0, 0.0, 1.0));
    viewer->setCameraManipulator(manipulator);
#endif

    osg::ref_ptr<osg::GraphicsContext::Traits> traits = new osg::GraphicsContext::Traits;
    traits->x = 0; traits->y = 0; traits->width = kWidth; traits->height = kHeight;
    traits->alpha = 8; traits->depth = 24; traits->stencil = 8;
    traits->windowDecoration = false; traits->doubleBuffer = true;
    traits->readDISPLAY(); traits->setUndefinedScreenDetailsToDefaultScreen();
    traits->windowingSystemPreference = "WGPU";

#ifdef WEBGPU_OFFSCREEN
    // Headless path: an EGL pbuffer instead of the canvas surface. Chrome cannot
    // create a WebGPU canvas swap chain headlessly, a pbuffer needs none.
    osg::ref_ptr<osgVerse::GraphicsWindowWGPU> window =
        new osgVerse::GraphicsWindowWGPU(traits.get());
    window->setOffscreen(true);
    osg::ref_ptr<osg::GraphicsContext> gc = window;
#else
    osg::ref_ptr<osg::GraphicsContext> gc =
        osg::GraphicsContext::createGraphicsContext(traits.get());
#endif
    if (!gc.valid())
    {
        std::printf("[wgpu_pbr_demo] could not create the WGPU graphics context\n");
        return 1;
    }

    osg::Camera *camera = viewer->getCamera();
    camera->setGraphicsContext(gc.get());
    camera->setViewport(0, 0, traits->width, traits->height);
    // 30 degrees matches the projection osgViewer::Viewer gives osgVerse_Viewer (see the default
    // vfov in osg::View), so both paths frame the same scene the same way
    camera->setProjectionMatrixAsPerspective(30.0, double(traits->width) / traits->height,
                                             radius * 0.01, radius * 20.0);

    // setupStandardPipeline() probes the GL/GLES capabilities through this context before the
    // viewer creates the stages. The probe realizes and makes current the GC attached to the main
    // camera (spp.withEmbeddedViewer), so the surface must NOT be realized here:
    // osgViewer::Viewer::isRealized() reports true as soon as any of its contexts is realized,
    // and StandardPipelineViewer::realize() then returns early without calling initialize(), i.e.
    // without ever creating the pipeline.
    viewer->setSceneData(sceneRoot.get());
    viewer->realize();
    gViewer = viewer;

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
