#include "modeling/GaussianGeometry.h"
#include "Pipeline.h"
#include "SkyBox.h"
#include "ShaderLibrary.h"
#include "UserInputModule.h"
#include "ShadowModule.h"
#include "vsm/VirtualShadowModule.h"
#include "LightModule.h"
#include "HistoryBufferCallback.h"
#include "IntersectionManager.h"
#include "NodeSelector.h"
#include "NISUpscaler.h"
#include "Utilities.h"
#include "Global.h"

#include <osg/GLExtensions>
#include <osg/DisplaySettings>
#include <osg/BlendFunc>
#include <osg/FrameStamp>
#include <osg/Timer>
#include <cmath>
#include <map>
#include <mutex>
#include <osgDB/ReadFile>
#include <osgDB/FileNameUtils>
#include <osgDB/ConvertUTF>
#include <osgText/Font>
#include <osgText/Text>
#include <osgViewer/Viewer>

#define VERT osg::Shader::VERTEX
#define FRAG osg::Shader::FRAGMENT
#define GEOM osg::Shader::GEOMETRY

#define GL_MAX_COLOR_ATTACHMENTS                         0x8CDF
#define GL_MAX_UNIFORM_LOCATIONS                         0x826E
#define GL_MAX_VERTEX_UNIFORM_COMPONENTS                 0x8B4A
#define GL_MAX_FRAGMENT_UNIFORM_COMPONENTS               0x8B49
#define GL_MAX_TRANSFORM_FEEDBACK_BUFFERS                0x8E70
#define GL_MAX_TESS_PATCH_COMPONENTS                     0x8E84
#define GL_MAX_MESH_TOTAL_MEMORY_SIZE_NV                 0x9536
#define GL_MAX_TASK_TOTAL_MEMORY_SIZE_NV                 0x9537
#define GL_GPU_MEMORY_INFO_TOTAL_AVAILABLE_MEMORY_NVX    0x9048
#define GL_GPU_MEMORY_INFO_CURRENT_AVAILABLE_VIDMEM_NVX  0x9049

#ifndef GL_MAX_GEOMETRY_OUTPUT_VERTICES
#   define GL_MAX_GEOMETRY_OUTPUT_VERTICES               0x8DE0
#endif

#ifndef GL_MAX_COMPUTE_SHARED_MEMORY_SIZE
#   define GL_MAX_COMPUTE_SHARED_MEMORY_SIZE             0x8262
#endif

#ifndef GL_ARB_shader_storage_buffer_object
#   define GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS           0x90D6
#   define GL_MAX_GEOMETRY_SHADER_STORAGE_BLOCKS         0x90D7
#   define GL_MAX_TESS_CONTROL_SHADER_STORAGE_BLOCKS     0x90D8
#   define GL_MAX_TESS_EVALUATION_SHADER_STORAGE_BLOCKS  0x90D9
#   define GL_MAX_FRAGMENT_SHADER_STORAGE_BLOCKS         0x90DA
#   define GL_MAX_COMPUTE_SHADER_STORAGE_BLOCKS          0x90DB
#endif

#ifndef GL_VERSION_4_3
typedef void (APIENTRY* GLDEBUGPROC)(GLenum source, GLenum type, GLuint id, GLenum severity,
                                     GLsizei length, const GLchar* message, const void* userParam);
#   define GL_INVALID_FRAMEBUFFER_OPERATION  0x0506
#   define GL_DEBUG_SOURCE_API               0x8246
#   define GL_DEBUG_SOURCE_WINDOW_SYSTEM     0x8247
#   define GL_DEBUG_SOURCE_SHADER_COMPILER   0x8248
#   define GL_DEBUG_SOURCE_THIRD_PARTY       0x8249
#   define GL_DEBUG_SOURCE_APPLICATION       0x824A
#   define GL_DEBUG_SOURCE_OTHER             0x824B
#   define GL_DEBUG_TYPE_ERROR               0x824C
#   define GL_DEBUG_TYPE_DEPRECATED_BEHAVIOR 0x824D
#   define GL_DEBUG_TYPE_UNDEFINED_BEHAVIOR  0x824E
#   define GL_DEBUG_TYPE_PORTABILITY         0x824F
#   define GL_DEBUG_TYPE_PERFORMANCE         0x8250
#   define GL_DEBUG_TYPE_OTHER               0x8251
#   define GL_DEBUG_SEVERITY_HIGH            0x9146
#   define GL_DEBUG_SEVERITY_MEDIUM          0x9147
#   define GL_DEBUG_SEVERITY_LOW             0x9148
#   define GL_DEBUG_TYPE_MARKER              0x8268
#   define GL_DEBUG_TYPE_PUSH_GROUP          0x8269
#   define GL_DEBUG_TYPE_POP_GROUP           0x826A
#endif

#ifndef GL_VERSION_4_5
#   define GL_CONTEXT_LOST                   0x0507
#endif

namespace
{
#if defined(OSG_GL3_AVAILABLE)
    typedef void (APIENTRY* glDebugMessageCallbackPtr)(GLDEBUGPROC callback, const void* userParam);
    typedef void (APIENTRY* glDebugMessageControlPtr)(GLenum source, GLenum type, GLenum severity, GLsizei count,
                                                      const GLuint* ids, GLboolean enabled);
    static glDebugMessageCallbackPtr _glDebugMessageCallback = NULL;
    static glDebugMessageControlPtr _glDebugMessageControl = NULL;

    static void glDebugCallback(GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length,
                                const GLchar* message, const void* userParam)
    {
        std::string srcInfo, typeInfo, idInfo;
        switch (source)
        {
        case GL_DEBUG_SOURCE_API: srcInfo = "API"; break;
        case GL_DEBUG_SOURCE_WINDOW_SYSTEM: srcInfo = "WINDOW_SYSTEM"; break;
        case GL_DEBUG_SOURCE_SHADER_COMPILER: srcInfo = "SHADER_COMPILER"; break;
        case GL_DEBUG_SOURCE_THIRD_PARTY: srcInfo = "THIRD_PARTY"; break;
        case GL_DEBUG_SOURCE_APPLICATION: srcInfo = "APPLICATION"; break;
        case GL_DEBUG_SOURCE_OTHER: srcInfo = "OTHER"; break;
        default: srcInfo = "UNKNOWN_" + std::to_string(source); break;
        }

        switch (type)
        {
        case GL_DEBUG_TYPE_ERROR: typeInfo = "ERROR"; break;
        case GL_DEBUG_TYPE_DEPRECATED_BEHAVIOR: typeInfo = "DEPRECATED_BEHAVIOR"; break;
        case GL_DEBUG_TYPE_UNDEFINED_BEHAVIOR: typeInfo = "UNDEFINED_BEHAVIOR"; break;
        case GL_DEBUG_TYPE_PORTABILITY: typeInfo = "PORTABILITY"; break;
        case GL_DEBUG_TYPE_PERFORMANCE: typeInfo = "PERFORMANCE"; break;
        case GL_DEBUG_TYPE_MARKER: typeInfo = "MARKER"; break;
        case GL_DEBUG_TYPE_PUSH_GROUP: typeInfo = "PUSH_GROUP"; break;
        case GL_DEBUG_TYPE_POP_GROUP: typeInfo = "POP_GROUP"; break;
        case GL_DEBUG_TYPE_OTHER: typeInfo = "OTHER"; break;
        default: typeInfo = "UNKNOWN_" + std::to_string(type); break;
        }

        switch (id)
        {
        case GL_NO_ERROR: idInfo = "NO_ERROR"; return;
        case GL_INVALID_ENUM: idInfo = "INVALID_ENUM"; break;
        case GL_INVALID_VALUE: idInfo = "INVALID_VALUE"; break;
        case GL_INVALID_OPERATION: idInfo = "INVALID_OPERATION"; break;
        case GL_STACK_OVERFLOW: idInfo = "STACK_OVERFLOW"; break;
        case GL_STACK_UNDERFLOW: idInfo = "STACK_UNDERFLOW"; break;
        case GL_OUT_OF_MEMORY: idInfo = "OUT_OF_MEMORY"; break;
        case GL_INVALID_FRAMEBUFFER_OPERATION: idInfo = "INVALID_FRAMEBUFFER_OPERATION"; break;
        case GL_CONTEXT_LOST: idInfo = "CONTEXT_LOST"; break;
        //case GL_TABLE_TOO_LARGE: idInfo = "TABLE_TOO_LARGE"; break;
        default: idInfo = "UNKNOWN_" + std::to_string(id); break;
        }

        std::string msgData = "ID = " + idInfo + "\n" + std::string(message)
                            + " (Source = " + srcInfo + ", Type = " + typeInfo + ")";

        // A single misuse of the context -- a fixed-function capability which the core profile has
        // removed, a primitive mode which no longer exists, ... -- is reported by the driver for
        // every draw which triggers it, which can reach tens of thousands of messages in a few
        // seconds of rendering. Each unique message is therefore printed once in full, and only its
        // repeat count is reported afterwards, so that a genuine error stays visible without
        // burying the rest of the log
        static std::mutex s_debugMutex;
        static std::map<std::string, unsigned int> s_debugRepeats;
        unsigned int repeats = 0;
        {
            std::lock_guard<std::mutex> lock(s_debugMutex);
            unsigned int& counter = s_debugRepeats[msgData]; repeats = counter++;
        }

        if (repeats > 0)
        {
            if (repeats == 9 || repeats == 99 || repeats == 999 || repeats == 9999)
                OSG_NOTICE << "[GLDebug] The last message has been repeated "
                           << (repeats + 1) << " times" << std::endl;
            return;
        }

        switch (severity)
        {
        case GL_DEBUG_SEVERITY_HIGH: OSG_WARN << "[GLDebug HIGH] " << msgData << std::endl; break;
        case GL_DEBUG_SEVERITY_MEDIUM: OSG_NOTICE << "[GLDebug MEDIUM] " << msgData << std::endl; break;
        case GL_DEBUG_SEVERITY_LOW: OSG_INFO << "[GLDebug LOW] " << msgData << std::endl; break;
        case GL_DEBUG_SEVERITY_NOTIFICATION: OSG_INFO << "[GLDebug NOTIFY] " << msgData << std::endl; break;
        default: OSG_NOTICE << "[GLDebug DEFAULT] " << msgData << std::endl; break;
        }
    }
#endif

    static inline std::vector<std::string> splitExtensions(const char* extString)
    {
        std::vector<std::string> result;
        if (!extString || !extString[0]) return result;
        
        std::istringstream iss(extString); std::string token;
        while (iss >> token) { if (!token.empty()) result.push_back(std::move(token)); }
        return result;
    }
}

class GLExtensionTester : public osg::Camera::DrawCallback
{
public:
    GLExtensionTester(osgVerse::Pipeline* p)
    {
        _data = new osgVerse::GLVersionData;
        _data->glVersion = 0.0f; _data->glslVersion = 0.0f;
        _data->glslSupported = false; _data->fboSupported = false;
        _pipeline = p; if (p) p->setVersionData(_data.get());
    }

    virtual void operator()(osg::RenderInfo& renderInfo) const { check(renderInfo.getState()); }
    osgVerse::GLVersionData* getVersionData() { return _data.get(); }

    void check(osg::State* state) const
    {
        osgVerse::GLVersionData* d = const_cast<osgVerse::GLVersionData*>(_data.get());
#if OSG_VERSION_GREATER_THAN(3, 3, 2)
        osg::GLExtensions* ext = state->get<osg::GLExtensions>();
        d->glVersion = ext->glVersion * 100;
        d->glslVersion = ext->glslLanguageVersion * 100;
        d->glslSupported = ext->isGlslSupported;
        d->fboSupported = ext->isFrameBufferObjectSupported;
        d->drawBuffersSupported = (ext->glDrawBuffers != NULL);
        d->depthStencilSupported = ext->isPackedDepthStencilSupported;
#else
        osg::GL2Extensions* ext = osg::GL2Extensions::Get(state->getContextID(), true);
        d->glVersion = ext->getGlVersion() * 100;
        d->glslVersion = ext->getLanguageVersion() * 100;
        d->glslSupported = ext->isGlslSupported();

        typedef void (GL_APIENTRY* DrawBuffersProc)(GLsizei n, const GLenum *bufs);
        DrawBuffersProc glDrawBuffersTemp = NULL;
        osg::setGLExtensionFuncPtr(glDrawBuffersTemp, "glDrawBuffers", "glDrawBuffersARB");
        d->drawBuffersSupported = (glDrawBuffersTemp != NULL);
        d->depthStencilSupported = false;  // TODO

        osg::FBOExtensions* ext2 = osg::FBOExtensions::instance(state->getContextID(), true);
        d->fboSupported = ext2->isSupported();
#endif

        const char* versionString = (const char*)glGetString(GL_VERSION);
        const char* rendererString = (const char*)glGetString(GL_RENDERER);
        const char* extensions = (const char*)glGetString(GL_EXTENSIONS);
        if (versionString != NULL) d->version = versionString;
        if (rendererString != NULL) d->renderer = rendererString;
        if (extensions != NULL) d->extensions = splitExtensions(extensions);
        if (!d->capabilities.empty()) return;  // query only once

        // Check graphics card performance
        GLint totalMemMB = 0, maxTexSize = 0, maxColorAtt = 0, maxSsboVS = 0, maxSsboFS = 0, maxFboDim[2] = {0};
        GLint maxUniforms = 0, maxUniformVS = 0, maxUniformFS = 0, maxUboBlockSize = 0, maxUboBinds = 0;
        glGetIntegerv(GL_GPU_MEMORY_INFO_TOTAL_AVAILABLE_MEMORY_NVX, &totalMemMB);
        glGetIntegerv(GL_MAX_VIEWPORT_DIMS, maxFboDim);
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTexSize);
        glGetIntegerv(GL_MAX_COLOR_ATTACHMENTS, &maxColorAtt);
        glGetIntegerv(GL_MAX_UNIFORM_LOCATIONS, &maxUniforms);
        glGetIntegerv(GL_MAX_VERTEX_UNIFORM_COMPONENTS, &maxUniformVS);
        glGetIntegerv(GL_MAX_FRAGMENT_UNIFORM_COMPONENTS, &maxUniformFS);
        glGetIntegerv(GL_MAX_UNIFORM_BLOCK_SIZE, &maxUboBlockSize);
        glGetIntegerv(GL_MAX_UNIFORM_BUFFER_BINDINGS, &maxUboBinds);
        glGetIntegerv(GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS, &maxSsboVS);
        glGetIntegerv(GL_MAX_FRAGMENT_SHADER_STORAGE_BLOCKS, &maxSsboFS);

        // Texture buffer objects (samplerBuffer) are what the light module uploads its parameter
        // table and light cluster buffers with by default (see isTextureBufferSupported()): a
        // non-zero maximum size means they are available, so a driver which reports a supporting
        // GL version but fails the query can still make the light module fall back to Texture2D
        GLint maxTexBufferSize = 0;
        glGetIntegerv(GL_MAX_TEXTURE_BUFFER_SIZE, &maxTexBufferSize);

        GLint maxTransFeedback = 0, maxOutVecGS = 0, maxPatchTS = 0;
        GLint maxComputeMemTS = 0, maxMeshMemTS = 0, maxTaskMemTS = 0;
        glGetIntegerv(GL_MAX_TRANSFORM_FEEDBACK_BUFFERS, &maxTransFeedback);
        glGetIntegerv(GL_MAX_GEOMETRY_OUTPUT_VERTICES, &maxOutVecGS);
        glGetIntegerv(GL_MAX_TESS_PATCH_COMPONENTS, &maxPatchTS);
        glGetIntegerv(GL_MAX_COMPUTE_SHARED_MEMORY_SIZE, &maxComputeMemTS);
        glGetIntegerv(GL_MAX_MESH_TOTAL_MEMORY_SIZE_NV, &maxMeshMemTS);
        glGetIntegerv(GL_MAX_TASK_TOTAL_MEMORY_SIZE_NV, &maxTaskMemTS);

        // GL_GPU_MEMORY_INFO_TOTAL_AVAILABLE_MEMORY_NVX reports kilobytes. Normalize to MB on
        // every platform: the old Windows-only division left Linux values in KB, which made
        // the memory term saturate unconditionally there. Drivers without the NVX extension
        // leave the value at zero; score() treats that as "unknown" instead of penalizing
        // every non-NVIDIA card.
        totalMemMB /= 1024;
        while (glGetError() != GL_NO_ERROR) {}  // clear all errors
        d->capabilities["total_memory"] = totalMemMB;                     // MB, 0 = NVX unavailable
        d->capabilities["max_fbo_size"] =
            osg::minimum(maxFboDim[0], maxFboDim[1]);                     // Low => [4096, 16384] => High
        d->capabilities["max_texture_size"] = maxTexSize;                 // Low => [8192, 16384] => High
        d->capabilities["max_attachments"] = maxColorAtt;                 // Low => [4, 8] => High
        d->capabilities["max_uniform_locations"] = maxUniforms;           // Low => [1024, 4096] => High
        d->capabilities["max_uniform_floats"] =
            osg::minimum(maxUniformVS, maxUniformFS);                     // Low => [1024, 16384] => High
        d->capabilities["max_ubo_blocksize"] = maxUboBlockSize;           // Low => [16384, 131072] => High
        d->capabilities["max_ubo_bindings"] = maxUboBinds;                // Low => [36, 96] => High
        d->capabilities["max_ssbo_bindings"] =
            osg::minimum(maxSsboVS, maxSsboFS);                           // Low => [0, 16] => High
        d->capabilities["max_texture_buffer_size"] = maxTexBufferSize;    // samplerBuffer support: >0
        d->capabilities["transform_feedback"] = maxTransFeedback;         // Transform feedback buffers: >4
        d->capabilities["geometry_shader"] = maxOutVecGS;                 // Geometry shader outputs: 256
        d->capabilities["tess_shader"] = maxPatchTS;                      // Tess shader patches: 120
        d->capabilities["compute_shader"] = maxComputeMemTS;              // Compute shader memory: >16384
        d->capabilities["mesh_shader"] = maxMeshMemTS;                    // Mesh shader memory: >16384
        d->capabilities["task_shader"] = maxTaskMemTS;                    // Mesh shader memory: >16384

        // Re-publish the (now filled) version data: the pipeline derives its effective GL & GLSL
        // versions from it, and everything which depends on them (shader #version and feature
        // macros, osg_* matrix uniforms, the texture buffer path of the light module...) is thus
        // decided by what the driver really provides. A compatibility profile context on a modern
        // driver reports a modern version here, so it gets the TBO / clustered light path as well,
        // instead of being limited to the version implied by the build configuration. Setting the
        // VERSE_NO_RUNTIME_VERSION environment variable opts out and keeps the conservative
        // behaviour (GLSL 120 on a compatibility build), in case a driver misreports its version
        if (_pipeline.valid() && !getenv("VERSE_NO_RUNTIME_VERSION")) _pipeline->setVersionData(_data.get());
    }

protected:
    osg::ref_ptr<osgVerse::GLVersionData> _data;
    osg::observer_ptr<osgVerse::Pipeline> _pipeline;
};

/** Beyond this screen-space displacement (in pixels) of the reprojected history, the motion could
    not come from any continuous camera movement: it is a camera cut (teleport, manipulator jump,
    scene switching) and the recorded history has to be dropped. Note that moving objects don't
    need to be detected here, as their reprojection is computed as if they were static */
static const double MAX_HISTORY_DISPLACEMENT_PIXELS = 128.0;

/** Update the uniforms of the TAA resolve pass before its stage draws: the view-projection matrix
    of the previous frame, so that the shader is able to reproject its history data correctly, and
    whether the recorded history is still usable. The latter is the "camera cut" detection: the
    history is dropped when frames were skipped (paused, loading...) or when the application asked
    for it (switching the scene, see Pipeline::resetTAAHistory) */
class TaaMatrixCallback : public osg::Camera::DrawCallback
{
public:
    TaaMatrixCallback(osgVerse::Pipeline* p, osgVerse::Pipeline::Stage* s, osg::Camera* srcCam)
        : _pipeline(p), _stage(s), _sourceCamera(srcCam),
          _firstFrame(true), _lastFrameNumber(~0u) {}

    virtual void operator()(osg::RenderInfo& renderInfo) const
    {
        osgVerse::DeferredRenderCallback* cb =
            _pipeline.valid() ? _pipeline->getDeferredCallback() : NULL;
        if (cb == NULL || !_stage.valid() || !_sourceCamera.valid()) return;

        osg::StateSet* ss = _stage->getOrCreateStateSet();
        osg::Uniform* u = ss->getUniform("PreviousViewProj");
        if (u != NULL) u->set(cb->getPreviousViewProj(_sourceCamera.get()));

        // The single-matrix form used by the g-buffer vertex shader to rebuild the previous
        // clip position from the eye-space vertex (see getPreviousWorldToClip)
        osg::Uniform* uw = ss->getOrCreateUniform("PrevWorldToClip", osg::Uniform::FLOAT_MAT4);
        if (uw != NULL) uw->set(cb->getPreviousWorldToClip(_sourceCamera.get()));

        // The camera-cut threshold is converted from pixels to UV here, so that the shader doesn't
        // have to rely on InvScreenResolution being in sync with the buffer it is resolving
        osg::Viewport* vp = (renderInfo.getCurrentCamera() != NULL)
                          ? renderInfo.getCurrentCamera()->getViewport() : NULL;
        osg::Uniform* um = ss->getUniform("MaxHistoryDisplacement");
        if (um != NULL && vp != NULL && vp->width() > 0.0 && vp->height() > 0.0)
            um->set(osg::Vec2((float)(MAX_HISTORY_DISPLACEMENT_PIXELS / vp->width()),
                              (float)(MAX_HISTORY_DISPLACEMENT_PIXELS / vp->height())));

        // The first frame has no history buffer at all, and skipped frames (paused, loading,
        // scene rebuilding...) leave a history describing an older state of the scene
        bool reset = _firstFrame; _firstFrame = false;
        const osg::FrameStamp* fs = (renderInfo.getState() != NULL)
                                  ? renderInfo.getState()->getFrameStamp() : NULL;
        if (fs != NULL)
        {
            // Note that the same frame number is seen again when a stage is drawn more than once
            // per frame (stereo / multiple views): only real jumps have to drop the history
            unsigned int frameNumber = fs->getFrameNumber();
            if (_lastFrameNumber != ~0u && frameNumber != _lastFrameNumber &&
                frameNumber != _lastFrameNumber + 1)
                reset = true;
            _lastFrameNumber = frameNumber;
        }
        if (cb->getAndClearHistoryResetRequest()) reset = true;

        osg::Uniform* ur = ss->getUniform("ResetHistory");
        if (ur != NULL) ur->set(reset ? 1.0f : 0.0f);

        // Tracer stages of the screen-space effects (SSAO/SSGI) rotate their sampling pattern
        // once per frame (see the TemporalOffset uniforms of their shaders): the noise then
        // decorrelates between frames, which is what makes the temporal accumulation pass
        // able to average it out
        osg::Uniform* uo = ss->getUniform("TemporalOffset");
        if (uo != NULL && fs != NULL)
            uo->set((float)(fs->getFrameNumber() % 64) / 64.0f);
    }

protected:
    osg::observer_ptr<osgVerse::Pipeline> _pipeline;
    osg::observer_ptr<osgVerse::Pipeline::Stage> _stage;
    osg::observer_ptr<osg::Camera> _sourceCamera;
    mutable bool _firstFrame;
    mutable unsigned int _lastFrameNumber;
};

namespace osgVerse
{
    // Range over which the state of the eye adaptation is encoded in its 1x1 buffer, see
    // std_exposure_adaptation.frag.glsl. The exposure limits are clamped to it so that the
    // adaptation can never store an exposure which the encoding would not survive
    static const float EXPOSURE_ENCODE_MIN = -10.0f, EXPOSURE_ENCODE_MAX = 6.0f;

    // Name of the output buffer of one of the two stages of the eye adaptation pair; they
    // ping-pong it, see ExposureController and the "EyeAdaptation0/1" stages
    static std::string getExposureBufferName(int index)
    { return std::string("ExposureBuffer") + (index ? "1" : "0"); }

    // Upload a value to one of the stages of the eye adaptation pair. Both of them declare the
    // same uniforms while only the one which is drawn reads them, so only that one is updated
    static void setExposureUniform(Pipeline::Stage* s, const char* name, float value)
    {
        osg::Uniform* u = s ? s->getUniform(name) : NULL;
        if (u != NULL) u->set(value);
    }

    // Parameters the controller uploads to the stage which is drawn on every frame. They have to
    // be part of its state set from the start: a uniform which the shader declares but which was
    // never added to a state set keeps the zero value it is created with, and a zero frame time
    // for instance would freeze the adaptation completely
    static const char* EXPOSURE_PARAMETERS[] = {
        "Initialized", "DeltaTime", "KeyValue", "Compensation",
        "SpeedIncrease", "SpeedDecrease", "MinLogExposure", "MaxLogExposure"
    };
    static const int NUM_EXPOSURE_PARAMETERS = 8;

    static void createExposureParameters(Pipeline::Stage* s)
    {
        for (int i = 0; s != NULL && i < NUM_EXPOSURE_PARAMETERS; ++i)
            s->applyUniform(new osg::Uniform(EXPOSURE_PARAMETERS[i], 0.0f));
    }

    void GLVersionData::copy(GLVersionData* data)
    {
        if (!data) return; capabilities = data->capabilities;
        version = data->version; renderer = data->renderer;
        glVersion = data->glVersion; glslVersion = data->glslVersion;
        glslSupported = data->glslSupported; fboSupported = data->fboSupported;
        drawBuffersSupported = data->drawBuffersSupported;
        depthStencilSupported = data->depthStencilSupported;
    }

    int GLVersionData::score() const
    {
        // All inputs are the limits already read by GLExtensionTester at startup: this is a
        // classification heuristic, not a benchmark (no extra GL calls, no rendering test).
        // The weights are tuned so the four documented bands line up with the cards listed
        // in README.md; see GLVersionData::score() in Pipeline.h for the band descriptions.
        struct Capability
        {
            const char* name;
            float low, high;
            float weight, unknown;  // value used when the driver did not report the limit
        };
        static const Capability caps[] = {
            { "total_memory",            1024.0f,  8192.0f, 12.0f, 1.0f },  // MB, 0 => unknown
            { "max_texture_size",        4096.0f, 16384.0f,  7.0f, 0.0f },
            { "max_fbo_size",            4096.0f, 16384.0f,  6.0f, 0.0f },
            { "max_attachments",            4.0f,     8.0f,  4.0f, 0.0f },
            { "max_uniform_locations",   1024.0f,  4096.0f,  4.0f, 0.0f },
            { "max_uniform_floats",      1024.0f, 16384.0f,  4.0f, 0.0f },
            { "max_ubo_bindings",          36.0f,    96.0f,  4.0f, 0.0f },
            { "max_ssbo_bindings",          0.0f,    16.0f,  6.0f, 0.0f },
            { "max_texture_buffer_size",    0.0f, 65536.0f,  6.0f, 0.0f },  // needed by path tracing
            { "compute_shader",             0.0f, 16384.0f,  4.0f, 0.0f },
        };
        const int numCaps = (int)(sizeof(caps) / sizeof(caps[0]));

        float result = 0.0f;
        for (int i = 0; i < numCaps; ++i)
        {
            const Capability& c = caps[i];
            std::map<std::string, int>::const_iterator itr = capabilities.find(c.name);
            float v = (itr == capabilities.end()) ? c.unknown : (float)itr->second;
            if (v <= 0.0f) v = c.unknown;  // query failed / extension not present
            float normalized = (v <= c.low) ? 0.0f :
                               (v >= c.high) ? 1.0f : (v - c.low) / (c.high - c.low);
            result += normalized * c.weight;
        }

        // Shader model: GL 4.1 / GLSL 4.1 already runs the full deferred chain on the
        // VirtualBox entry of the README table, while 3.0 / 1.30 is the bare minimum
        result += osg::minimum(osg::maximum(((float)glVersion - 300.0f) / 110.0f, 0.0f), 1.0f) * 18.0f;
        result += osg::minimum(osg::maximum(((float)glslVersion - 130.0f) / 280.0f, 0.0f), 1.0f) * 10.0f;

        // Feature gates (15 points): these are what make the deferred pipeline run at all
        if (glslSupported) result += 3.75f;
        if (fboSupported) result += 3.75f;
        if (drawBuffersSupported) result += 3.75f;
        if (depthStencilSupported) result += 3.75f;

        // Cards with identical GL limits can differ wildly in real throughput (the README
        // table lists GL 4.6 cards from 60 fps down to < 12 fps). The renderer string is
        // already collected at startup, so apply a modest correction for the known software
        // rasterizers and low-end/integrated families. Unlisted devices keep their score.
        static const struct { const char* token; float penalty; } rendererPenalties[] = {
            { "SwiftShader", 55.0f }, { "llvmpipe", 55.0f }, { "softpipe", 55.0f },
            { "Software Rasterizer", 55.0f }, { "Microsoft Basic Render", 55.0f },
            { "Mesa OffScreen", 45.0f },
            { "UHD Graphics", 12.0f }, { "HD Graphics", 30.0f }, { "Iris", 10.0f },
            { "GT720", 42.0f }, { "GT 720", 42.0f }, { "GT610", 45.0f }, { "GT 610", 45.0f },
            { "GeForce GT", 28.0f }, { "GTS", 32.0f },
            { "Radeon (TM) Graphics", 45.0f }, { "Nouveau", 10.0f },
            { "S80", 15.0f }, { "S1000", 15.0f }, { "LISUAN", 15.0f }, { "FUXI", 18.0f },
            { "Phytium", 30.0f }, { "JM7201", 40.0f }, { "LJmicro", 30.0f }, { "Zhaoxin", 45.0f },
        };
        for (size_t i = 0; i < sizeof(rendererPenalties) / sizeof(rendererPenalties[0]); ++i)
        {
            if (renderer.find(rendererPenalties[i].token) != std::string::npos)
            { result -= rendererPenalties[i].penalty; break; }
        }

        return (int)osg::minimum(osg::maximum(result, 0.0f), 100.0f);
    }

    int GLVersionData::performanceTier() const
    {
        int s = score();
        if (s >= 90) return 3;
        if (s >= 75) return 2;
        if (s >= 60) return 1;
        return 0;
    }

    const char* GLVersionData::performanceTierName(int tier)
    {
        static const char* names[] = {
            "low (degraded effects required)",
            "minimum (Viewer only, degraded)",
            "good (Viewer 30fps, PathTrace marginal)",
            "high (Viewer 60fps, PathTrace 30fps)"
        };
        return (tier >= 0 && tier < 4) ? names[tier] : "unknown";
    }

    ExposureController::ExposureController(Pipeline::Stage* stage0, Pipeline::Stage* stage1,
                                           Pipeline::Stage* tonemapping)
    :   _keyValue(0.18f), _compensation(0.0f), _speedIncrease(3.0f), _speedDecrease(1.0f),
        // The limits are a safety net: without them a scene which is almost unlit would be
        // lifted until its noise looks like washed out gray, instead of simply staying dark
        _minExposure(0.01f), _maxExposure(20.0f), _lastTime(0.0), _frames(0), _active(0)
    {
        _stages[0] = stage0; _stages[1] = stage1; _tonemapping = tonemapping;
        _forwardUnit = 8;
        // Only one of the pair is drawn per frame (see operator() below): both start inactive, as
        // activating the wrong one would make it read a state which is written in the same frame
        for (int i = 0; i < 2; ++i)
        {
            if (!_stages[i].valid()) continue;
            createExposureParameters(_stages[i].get());
            if (_stages[i]->runner.valid()) _stages[i]->runner->active = false;
        }
    }

    osg::Texture* ExposureController::getExposureBuffer() const
    {
        Pipeline::Stage* s = _stages[_active].get();
        return s ? s->getBufferTexture(getExposureBufferName(_active)) : NULL;
    }

    void ExposureController::operator()(osg::RenderInfo& renderInfo) const
    {
        // The pair is ping-ponged before the frame is drawn: the stage which runs now writes the
        // state of this frame while reading the one the other stage wrote during the previous
        // frame, and the tone mapping stage has to sample the one which is written now
        _active = 1 - _active;
        Pipeline::Stage* current = _stages[_active].get();
        Pipeline::Stage* previous = _stages[1 - _active].get();
        if (current == NULL || previous == NULL) return;

        if (current->runner.valid()) current->runner->active = true;
        if (previous->runner.valid()) previous->runner->active = false;
        if (_tonemapping.valid())
        {
            osg::Texture* exposureBuffer = current->getBufferTexture(getExposureBufferName(_active));
            osg::Uniform* sampler = _tonemapping->getUniform("ExposureBuffer");
            int unit = -1;
            if (exposureBuffer != NULL && sampler != NULL && sampler->get(unit))
            {
                // Replacing the texture bound to the sampler is enough: the state set of the
                // stage is applied again on every draw (see DeferredRenderCallback::drawInner)
                _tonemapping->getOrCreateStateSet()->setTextureAttribute(unit, exposureBuffer);
            }
            // The forward pass samples the same buffer at its own fixed unit, so that its
            // output (drawn over the display output after the post effects) is tone mapped
            // exactly like the deferred one
            if (exposureBuffer != NULL && _forwardSS.valid())
                _forwardSS->setTextureAttribute(_forwardUnit, exposureBuffer);
        }

        // Frame time of the adaptation, clamped to ignore hitches and the very first frames
        double now = osg::Timer::instance()->time_s();
        double dt = (_lastTime > 0.0) ? (now - _lastTime) : (1.0 / 60.0); _lastTime = now;
        dt = osg::minimum(osg::maximum(dt, 0.001), 0.1);

        // The stage which is drawn reads the state which the other one wrote during the previous
        // frame, so that state is only meaningful from the second frame on: during the first one
        // the adaptation is told to jump directly to the measured exposure. The shader keeps the
        // validity of the state in the buffer itself, which covers the frames without any usable
        // measurement as well, so nothing is ever read back to the CPU to know where it stands
        float initialized = (_frames++ > 0) ? 1.0f : 0.0f;
        setExposureUniform(current, "Initialized", initialized);
        setExposureUniform(current, "DeltaTime", (float)dt);
        setExposureUniform(current, "KeyValue", _keyValue);
        setExposureUniform(current, "Compensation", _compensation);
        setExposureUniform(current, "SpeedIncrease", _speedIncrease);
        setExposureUniform(current, "SpeedDecrease", _speedDecrease);

        // The state is the log2 of the exposure, so the limits are converted, and clamped to the
        // range the state is encoded over (see std_exposure_adaptation.frag.glsl)
        setExposureUniform(current, "MinLogExposure",
                           osg::maximum((float)std::log2(_minExposure), EXPOSURE_ENCODE_MIN));
        setExposureUniform(current, "MaxLogExposure",
                           osg::minimum((float)std::log2(_maxExposure), EXPOSURE_ENCODE_MAX));
    }

    void ExposureController::setForwardExposureEnabled(bool on)
    {
        if (_forwardCam.valid())
        {
            osg::StateSet* ss = _forwardCam->getOrCreateStateSet();
            osg::Uniform* u = ss->getUniform("ForwardExposureEnabled");
            if (u != NULL) u->set(on ? 1.0f : 0.0f);
        }
    }

    void RealizeOperation::operator()(osg::Object* object)
    {
        osg::GraphicsContext* context = dynamic_cast<osg::GraphicsContext*>(object);
        osg::State* state = (context != NULL) ? context->getState() : NULL;
        if (!state) { OSG_WARN << "[RealizeOperation] Failed to realize context\n"; return; }

        if (_glVersionData.valid())
        {
            osg::ref_ptr<GLExtensionTester> tester = new GLExtensionTester(NULL);
            tester->check(state); _glVersionData->copy(tester->getVersionData());
            OSG_NOTICE << "[RealizeOperation] OpenGL Driver: " << _glVersionData->version << "; GLSL: "
                       << _glVersionData->glslVersion << "; Renderer: " << _glVersionData->renderer << std::endl
                       << "Performance score: " << _glVersionData->score() << " / 100 (tier "
                       << _glVersionData->performanceTier() << ": "
                       << GLVersionData::performanceTierName(_glVersionData->performanceTier()) << ")" << std::endl;
        }

#if defined(OSG_GLES2_AVAILABLE) || defined(OSG_GLES3_AVAILABLE)
        osg::GLExtensions* ext = state->get<osg::GLExtensions>();
        if (ext)
        {
#   if OSG_VERSION_GREATER_THAN(3, 6, 5)
            // Re-check some extensions as they may fail in GLES and other situations
            ext->isTextureLODBiasSupported =
                osg::isGLExtensionSupported(state->getContextID(), "GL_EXT_texture_lod_bias");
#   endif
        }
#endif

#if defined(OSG_GL3_AVAILABLE)
        _glDebugMessageCallback = (glDebugMessageCallbackPtr)osg::getGLExtensionFuncPtr("glDebugMessageCallback");
        _glDebugMessageControl = (glDebugMessageControlPtr)osg::getGLExtensionFuncPtr("glDebugMessageControl");
        if (_glDebugMessageCallback == NULL || _glDebugMessageControl == NULL)
        { OSG_WARN << "[RealizeOperation] Debug callback function not found" << std::endl; return; }

        glEnable(GL_DEBUG_OUTPUT);
        _glDebugMessageCallback((GLDEBUGPROC)&glDebugCallback, NULL);
        _glDebugMessageControl(GL_DONT_CARE, GL_DONT_CARE, GL_DEBUG_SEVERITY_NOTIFICATION, 0, 0, GL_FALSE);
#endif
    }

    StandardPipelineParameters::StandardPipelineParameters()
    :   deferredMask(DEFERRED_SCENE_MASK), forwardMask(FORWARD_SCENE_MASK),
        shadowCastMask(SHADOW_CASTER_MASK), shadowNumber(0), shadowResolution(4096),
        shadowTechnique(ShadowModule::PossionPCF), coverageSamples(0),
        shadowConstantBias(0.0f), shadowSlopeScale(0.0f), shadowNormalOffsetScale(0.0f),
        shadowPlaneFixedBias(5e-4f), shadowPlaneBiasClamp(10.0f),
        shadowFilterSize(0.0f),
        shadowVSMEpsilon(8e-4f), shadowESMOverDarkening(0.33f), shadowESMDepthScale(15.0f),
        // fp16 shadow maps clip exp(-exponent * depth) for exponents above ~5.54; using 15.0
        // (the osgjs hardcoded value) here would zero the negative moment channel for any
        // depth above ~0.4 and turn the shadow map into pure garbage. 5.54 is the DiligentFX
        // reference value for half-float storage
        shadowEVSMPositiveExponent(5.54f), shadowEVSMNegativeExponent(5.54f),
        shadowMaxDistance(-1.0), contactShadowLength(0.0f), contactShadowStrength(1.0f),
        depthPartitionNearValue(0.1),
        withEmbeddedViewer(false), debugShadowModule(false), debugShadowCombination(false),
        enableVSync(true), enableMRT(true), enableAO(true), enablePostEffects(true),
        enableUserInput(false), enableDepthPartition(false), enableVR(false), enable3DGS(true),
        enableTAA(false), enableBloom(true), enableExposure(true), useDeferredSky(false),
        enableInstancing(false), upscaling(0), enableGI(true), taaJitter(false),
        enableVirtualShadowMap(false)
    {
        obtainScreenResolution(originWidth, originHeight);
        if (!originWidth) originWidth = 1920; if (!originHeight) originHeight = 1080;
    }

    StandardPipelineParameters::StandardPipelineParameters(const std::string& dir, const std::string& sky)
    :   deferredMask(DEFERRED_SCENE_MASK), forwardMask(FORWARD_SCENE_MASK),
        shadowCastMask(SHADOW_CASTER_MASK), shadowNumber(3), shadowResolution(4096),
        shadowTechnique(ShadowModule::PossionPCF), coverageSamples(0),
        shadowConstantBias(0.0f), shadowSlopeScale(0.0f), shadowNormalOffsetScale(0.0f),
        shadowPlaneFixedBias(5e-4f), shadowPlaneBiasClamp(10.0f),
        shadowFilterSize(0.0f),
        shadowVSMEpsilon(8e-4f), shadowESMOverDarkening(0.33f), shadowESMDepthScale(15.0f),
        // fp16 shadow maps clip exp(-exponent * depth) for exponents above ~5.54; using 15.0
        // (the osgjs hardcoded value) here would zero the negative moment channel for any
        // depth above ~0.4 and turn the shadow map into pure garbage. 5.54 is the DiligentFX
        // reference value for half-float storage
        shadowEVSMPositiveExponent(5.54f), shadowEVSMNegativeExponent(5.54f),
        shadowMaxDistance(-1.0), contactShadowLength(0.0f), contactShadowStrength(1.0f),
        depthPartitionNearValue(0.1),
        withEmbeddedViewer(false), debugShadowModule(false), debugShadowCombination(false),
        enableVSync(true), enableMRT(true), enableAO(true), enablePostEffects(true),
        enableUserInput(false), enableDepthPartition(false), enableVR(false), enable3DGS(true),
        enableTAA(false), enableBloom(true), enableExposure(true), useDeferredSky(false),
        enableInstancing(false), upscaling(0), enableGI(true), taaJitter(false),
        enableVirtualShadowMap(false)
    {
        obtainScreenResolution(originWidth, originHeight);
        if (!originWidth) originWidth = 1920; if (!originHeight) originHeight = 1080;

        osgDB::ReaderWriter* rw = osgDB::Registry::instance()->getReaderWriterForExtension("glsl");
        if (rw != NULL)
        {
#define READ_SHADER(var, type, name) \
    var = rw->readShader(name).getShader(); \
    if (var != NULL) var->setType(type);

            // The per-frame stages of this deferred pipeline live in shaders/deferred/, the
            // forward path shaders in shaders/forward/; the IBL precomputation and the shared
            // quad shaders stay in the shader root as they serve both paths
            const std::string defDir = dir + "deferred/", fwdDir = dir + "forward/";

            READ_SHADER(shaders.gbufferVS, VERT, defDir + "std_gbuffer.vert.glsl");
            READ_SHADER(shaders.gbufferGS, GEOM, defDir + "std_gbuffer.geom.glsl");
            READ_SHADER(shaders.shadowCastVS, VERT, defDir + "std_shadow_cast.vert.glsl");
            READ_SHADER(shaders.shadowCastGS, GEOM, defDir + "std_shadow_cast.geom.glsl");

            READ_SHADER(shaders.gbufferFS, FRAG, defDir + "std_gbuffer.frag.glsl");
            READ_SHADER(shaders.shadowCastFS, FRAG, defDir + "std_shadow_cast.frag.glsl");
            READ_SHADER(shaders.ssaoFS, FRAG, defDir + "std_ssao.frag.glsl");
            READ_SHADER(shaders.ssaoBlurFS, FRAG, defDir + "std_ssao_blur.frag.glsl");
            READ_SHADER(shaders.ssgiFS, FRAG, defDir + "std_ssgi.frag.glsl");
            READ_SHADER(shaders.ssgiBlurFS, FRAG, defDir + "std_ssgi_blur.frag.glsl");
            READ_SHADER(shaders.pbrLightingFS, FRAG, defDir + "std_pbr_lighting.frag.glsl");
            READ_SHADER(shaders.shadowCombineFS, FRAG, defDir + "std_shadow_combine.frag.glsl");
            READ_SHADER(shaders.shadowDebugCombineFS, FRAG, defDir + "std_shadow_debug_combine.frag.glsl");
            READ_SHADER(shaders.downsampleFS, FRAG, defDir + "std_luminance_downsample.frag.glsl");
            READ_SHADER(shaders.luminanceFS, FRAG, defDir + "std_luminance_extraction.frag.glsl");
            READ_SHADER(shaders.exposureAdaptationFS, FRAG, defDir + "std_exposure_adaptation.frag.glsl");
            READ_SHADER(shaders.brightnessFS, FRAG, defDir + "std_brightness_extraction.frag.glsl");
            READ_SHADER(shaders.brightnessCombineFS, FRAG, defDir + "std_brightness_combine.frag.glsl");
            READ_SHADER(shaders.bloomFS, FRAG, defDir + "std_brightness_bloom.frag.glsl");
            READ_SHADER(shaders.tonemappingFS, FRAG, defDir + "std_tonemapping.frag.glsl");
            READ_SHADER(shaders.antiAliasingFS, FRAG, defDir + "std_antialiasing.frag.glsl");
            READ_SHADER(shaders.taaFS, FRAG, defDir + "std_taa.frag.glsl");
            READ_SHADER(shaders.skyboxFS, FRAG, dir + "skybox.frag.glsl");
            READ_SHADER(shaders.brdfLutFS, FRAG, dir + "std_brdf_lut.frag.glsl");
            READ_SHADER(shaders.envPrefilterFS, FRAG, dir + "std_environment_prefiltering.frag.glsl");
            READ_SHADER(shaders.irrConvolutionFS, FRAG, dir + "std_irradiance_convolution.frag.glsl");
            READ_SHADER(shaders.quadFS, FRAG, dir + "std_common_quad.frag.glsl");
            READ_SHADER(shaders.displayFS, FRAG, defDir + "std_display.frag.glsl");

            READ_SHADER(shaders.forwardVS, VERT, fwdDir + "std_forward_render.vert.glsl");
            READ_SHADER(shaders.forwardFS, FRAG, fwdDir + "std_forward_render.frag.glsl");
            READ_SHADER(shaders.quadVS, VERT, dir + "std_common_quad.vert.glsl");
        }

        std::string iblFile = osgDB::getNameLessExtension(sky) + ".ibl.rseq";
        skyboxIBL = dynamic_cast<osg::ImageSequence*>(osgDB::readImageFile(iblFile));
        skyboxMap = osgVerse::createTexture2D(osgDB::readImageFile(sky), osg::Texture::MIRROR);
        if (!skyboxMap || !skyboxIBL)
        {
            OSG_NOTICE << "[StandardPipelineParameters] Skybox " << sky
                       << " or its IBL data is invalid. Will try generating IBL data at runtime.";
        }
        else if (skyboxMap.valid())
        {
            skyboxMap->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
            skyboxMap->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
        }
    }

    void StandardPipelineParameters::addUserInputStage(const std::string& name, unsigned int mask,
                                                       UserInputOccasion occasion, UserInputType t)
    {
        userInputs[occasion].push_back(UserInputStageData(name, mask, t));
        if (t > UserInputType::DEFAULT_INPUT) enableDepthPartition = true;
    }

    void StandardPipelineParameters::applyUserInputStages(
            osg::Camera* mainCam, Pipeline* p, UserInputOccasion occasion, bool sameStage,
            osg::Texture* colorBuffer, osg::Texture* depthBuffer) const
    {
        std::map<UserInputOccasion, UserInputStageList>::const_iterator itr = userInputs.find(occasion);
        const StandardPipelineParameters::UserInputStageList& userStages = itr->second;
        osgVerse::Pipeline::Stage* bypass = NULL;
        if (!sameStage && !userStages.empty())
        {
            // If input color and depth are not from the same stage, they may be reset to different
            // sizes when graphics context is resizing, which makes the result incorrect.
            // We have to create a bypass stage to copy color buffer first
            std::string stageName = "Bypass" + std::to_string((int)occasion);
            bypass = p->addWorkStage(stageName, 1.0f, shaders.quadVS, shaders.quadFS, 1,
                                     "CopiedColorBuffer", osgVerse::Pipeline::RGB_INT8);
            bypass->applyTexture(colorBuffer, "ColorBuffer", 0);
            colorBuffer = bypass->getBufferTexture("CopiedColorBuffer");
        }

        for (size_t u = 0; u < userStages.size(); ++u)
        {
            const StandardPipelineParameters::UserInputStageData usd = userStages[u];
            osgVerse::UserInputModule* inModule =
                new osgVerse::UserInputModule(usd.stageName, p, coverageSamples);
            Pipeline::Stage* stage = inModule->createStages(
                NULL, NULL, bypass, usd.mask, "ColorBuffer", colorBuffer, "DepthBuffer", depthBuffer);

            switch (usd.type)
            {
            case UserInputType::DEPTH_PARTITION_FRONT:
                stage->depthPartition = osg::Vec2(1.0, depthPartitionNearValue); break;
            case UserInputType::DEPTH_PARTITION_BACK:
                stage->depthPartition = osg::Vec2(2.0, depthPartitionNearValue); break;
            default: break;
            }
            mainCam->addUpdateCallback(inModule);
        }
    }

    GLVersionData* queryOpenGLVersion(Pipeline* p, bool asEmbedded, osg::GraphicsContext* embeddedGC)
    {
        osgViewer::Viewer tempViewer;
        GLExtensionTester* tester = new GLExtensionTester(p);
        tempViewer.getCamera()->setPreDrawCallback(tester);
        tempViewer.setSceneData(new osg::Node);
        if (asEmbedded && embeddedGC)
        {
            if (!embeddedGC->makeCurrent())
            {
                if (!embeddedGC->isRealized()) embeddedGC->realize();
                if (!embeddedGC->makeCurrent()) asEmbedded = false;
            }
        }

        if (asEmbedded) tempViewer.setUpViewerAsEmbeddedInWindow(0, 0, 1, 1);
        else tempViewer.setUpViewInWindow(0, 0, 1, 1);
        for (int i = 0; i < 5; ++i) tempViewer.frame();

        tempViewer.setDone(true);
        if (asEmbedded && embeddedGC) embeddedGC->releaseContext();
        return p ? p->getVersionData() : NULL;
    }

    // The offline IBL data (.ibl.rseq) stores the BRDF LUT at index 0, the prefiltered environment
    // map at index 1 and the irradiance convolution at index 2. A prefiltered map has to be built
    // for different roughness values, so osgVerse_Test_Pbr_Prerequisite bakes one image per
    // roughness level and appends them after the above three, each one being half the size of the
    // previous one. Here we pack all these levels into a single image carrying a precomputed
    // mipmap chain, which lets std_pbr_lighting.frag.glsl select the wanted roughness by
    // textureLod(). Otherwise every roughness would sample the same blurry level and all specular
    // reflections would look identical. See https://github.com/xarray/osgverse/issues/7
    static osg::Image* createPrefilteredImage(osg::ImageSequence* seq)
    {
        const unsigned int baseIndex = 1;  // index 1 = prefiltered map of roughness 0
        osg::Image* base = seq->getImage(baseIndex); if (!base) return NULL;

        std::vector<osg::Image*> levels; levels.push_back(base);
#if OSG_VERSION_GREATER_THAN(3, 2, 0)
        unsigned int numImages = seq->getNumImageData();
#else
        unsigned int numImages = seq->getNumImages();
#endif
        for (unsigned int i = baseIndex + 2; i < numImages; ++i)
        {
            osg::Image* img = seq->getImage(i); osg::Image* last = levels.back();
            if (!img || img->getPixelFormat() != base->getPixelFormat() ||
                img->getDataType() != base->getDataType())
            {
                OSG_WARN << "[StandardPipeline] Unmatched prefiltered data at index " << i
                         << ", the remaining roughness levels are ignored." << std::endl; break;
            }

            if (img->s() != (last->s() >> 1) || img->t() != (last->t() >> 1))
            {
                OSG_WARN << "[StandardPipeline] Unexpected size " << img->s() << "x" << img->t()
                         << " of prefiltered roughness level " << levels.size() << std::endl; break;
            }
            levels.push_back(img);
        }

        if (levels.size() < 2)
        {
            OSG_NOTICE << "[StandardPipeline] Prefiltered environment map has only " << levels.size()
                       << " roughness level, no mipmap chain for specular-IBL " << seq->getFileName()
                       << std::endl; return base;
        }
        else
        {
            OSG_INFO << "[StandardPipeline] Prefiltered environment map has " << levels.size()
                     << " roughness levels for generating mipmap chain." << std::endl;
        }

        unsigned int totalSize = 0; osg::Image::MipmapDataType offsets;
        for (size_t i = 0; i < levels.size(); ++i)
        {
            if (i > 0) offsets.push_back(totalSize);
            totalSize += levels[i]->getTotalSizeInBytes();
        }

        unsigned char* data = new unsigned char[totalSize]; unsigned int pos = 0;
        for (size_t i = 0; i < levels.size(); ++i)
        {
            unsigned int size = levels[i]->getTotalSizeInBytes();
            memcpy(data + pos, levels[i]->data(), size); pos += size;
        }

        osg::ref_ptr<osg::Image> newImage = new osg::Image;
        newImage->setImage(base->s(), base->t(), 1, base->getInternalTextureFormat(),
                           base->getPixelFormat(), base->getDataType(), data,
                           osg::Image::USE_NEW_DELETE);
        newImage->setMipmapLevels(offsets); return newImage.release();
    }

    bool setupStandardPipeline(osgVerse::Pipeline* p, osgViewer::View* view,
                               const StandardPipelineParameters& spp)
    {
        if (view) return setupStandardPipelineEx(p, view, view->getCamera(), spp);
        else { OSG_WARN << "[StandardPipeline] No view provided." << std::endl; return false; }
    }

    // A single texel texture standing in for a stage which is not part of the pipeline: the tone
    // mapping always samples its bloom and its exposure, whatever the settings are (see
    // StandardPipelineParameters::enableBloom), so something has to be bound to those samplers
    static osg::Texture* createSingleTexelTexture(float r, float g, float b, float a = 1.0f)
    {
        osg::ref_ptr<osg::Image> img = new osg::Image;
        img->allocateImage(1, 1, 1, GL_RGBA, GL_FLOAT);
        float* data = reinterpret_cast<float*>(img->data());
        data[0] = r; data[1] = g; data[2] = b; data[3] = a;

        osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D(img.get());
        tex->setFilter(osg::Texture2D::MIN_FILTER, osg::Texture2D::NEAREST);
        tex->setFilter(osg::Texture2D::MAG_FILTER, osg::Texture2D::NEAREST);
        tex->setWrap(osg::Texture2D::WRAP_S, osg::Texture2D::CLAMP_TO_EDGE);
        tex->setWrap(osg::Texture2D::WRAP_T, osg::Texture2D::CLAMP_TO_EDGE);
        return tex.release();
    }

    bool setupStandardPipelineEx(Pipeline* p, osgViewer::View* view, osg::Camera* mainCam,
                                 const StandardPipelineParameters& spp)
    {
        bool supportDrawBuffersMRT = spp.enableMRT;
        StandardPipelineParameters::UserInputOccasion occasion;
        if (!mainCam) mainCam = view->getCamera();

        if (!view)
        {
            OSG_WARN << "[StandardPipeline] No view provided." << std::endl;
            return false;
        }
#if OSG_VERSION_GREATER_THAN(3, 2, 3)
        else if (!view->getLastAppliedViewConfig() && !mainCam->getGraphicsContext())
#else
        else if (!mainCam->getGraphicsContext())
#endif
        {
            OSG_NOTICE << "[StandardPipeline] No view config applied. The pipeline will be constructed "
                       << "with provided parameters. Please DO NOT apply any view config like "
                       << "setUpViewInWindow() or setUpViewAcrossAllScreens() AFTER you called "
                       << "setupStandardPipeline(). It may cause problems!!" << std::endl;
        }

        // EXT_mesh_gpu_instancing affects the attribute bindings of all programs created below
        Pipeline::setInstancingEnabled(spp.enableInstancing);

        GLVersionData* data = p->getVersionData();
        if (!data) data = queryOpenGLVersion(p, spp.withEmbeddedViewer, mainCam->getGraphicsContext());

        // NVIDIA Image Scaling is implemented with compute shaders, which need a GL 4.3+ context
        // (a compatibility profile is fine, GLES/WebGL builds are not). The whole pipeline is
        // rendered at 1/upscaling of the screen resolution when the factor is above 1, so the
        // render scale has to be set before the stages are created; the display stage is always
        // full-sized. Without tone mapping (post effects) there is no LDR color to upscale
        int upscaling = spp.upscaling;
        if (upscaling > 2)
        {
            OSG_WARN << "[StandardPipeline] NIS supports at most 2x upscaling, " << upscaling
                     << " is clamped to 2" << std::endl;
            upscaling = 2;
        }
        if (upscaling > 0 && (data == NULL || data->glVersion < 430 || !spp.enablePostEffects))
        {
            OSG_WARN << "[StandardPipeline] NIS upscaling needs a GL 4.3+ context and the post "
                     << "effects (tone mapping) stages; it is disabled." << std::endl;
            upscaling = 0;
        }
        if (upscaling > 1) p->setRenderScale(1.0f / (float)upscaling);

        p->startStages(spp.originWidth, spp.originHeight, mainCam->getGraphicsContext());
        if (data)
        {
            if (!data->glslSupported || !data->fboSupported)
            {
                OSG_FATAL << "[StandardPipeline] Necessary OpenGL features missing. The pipeline "
                          << "can not work on your machine at present." << std::endl;
                return false;
            }
            else if (data->renderer.find("MTT") != std::string::npos)
            {
#ifndef VERSE_ENABLE_MTT
                OSG_WARN << "[StandardPipeline] It seems you are using MooreThreads graphics "
                         << "driver but not setting VERSE_USE_MTT_DRIVER in CMake. It may cause "
                         << "unexpected problems at present." << std::endl;
#endif
            }
            supportDrawBuffersMRT &= data->drawBuffersSupported;
        }

        // Temporal anti-aliasing replaces the FXAA stage and requires the G-Buffer to be
        // rendered with a jittered projection. It is skipped below the "good" tier (score
        // < 75): those devices are the ones where the full-effect Viewer is already down
        // to 30 fps or less, and the extra history pass would not be affordable
        bool useTAA = spp.enableTAA && spp.enablePostEffects && spp.shaders.taaFS.valid();
        if (useTAA && data != NULL && data->performanceTier() < 2)
        {
            useTAA = false;
            OSG_NOTICE << "[StandardPipeline] Temporal anti-aliasing is switched off because of "
                       << "the low performance score of this device (" << data->score()
                       << ", tier " << data->performanceTier() << ")" << std::endl;
        }

        // GBuffer should always be first because it also computes the scene near/far planes
        // for following stages to use
        int msaa = spp.coverageSamples;
        osgVerse::Pipeline::Stage* gbuffer = NULL;
        if (supportDrawBuffersMRT)
        {
#if defined(VERSE_EMBEDDED)
            // The embedded builds have no velocity buffer: GLES2 skips the screen-space GI
            // anyway and GLES3 is already at its 4-render-target limit, so temporal
            // accumulation stays a desktop-only feature there
            gbuffer = p->addInputStage("GBuffer", spp.deferredMask, msaa,
                spp.shaders.gbufferVS, spp.shaders.gbufferFS, 5,
#   if defined(VERSE_EMBEDDED_GLES2)
                "NormalBuffer", osgVerse::Pipeline::RGBA_INT8,
                "DiffuseMetallicBuffer", osgVerse::Pipeline::RGBA_INT8,
                "SpecularRoughnessBuffer", osgVerse::Pipeline::RGBA_INT8,
                "EmissionBuffer", osgVerse::Pipeline::RGBA_INT8,
#   else
                "NormalBuffer", osgVerse::Pipeline::RGBA_FLOAT16,
                "DiffuseMetallicBuffer", osgVerse::Pipeline::RGBA_INT8,
                "SpecularRoughnessBuffer", osgVerse::Pipeline::RGBA_INT8,
                "EmissionBuffer", osgVerse::Pipeline::RGBA_FLOAT16,
#   endif
                "DepthBuffer", osgVerse::Pipeline::DEPTH32);
#else
            // VelocityBuffer (see std_gbuffer.frag.glsl): per-pixel UV displacement between
            // this and the previous frame. It is written every frame but not sampled by the
            // current passes yet (the TAA resolve reprojects with the previous view-projection
            // matrix and the depth buffer, and moving objects are handled by its neighborhood
            // clamp), so it is kept at half precision to halve the bandwidth until a consumer
            // (motion-vector based TAA / temporal GI) really needs it
            gbuffer = p->addInputStage("GBuffer", spp.deferredMask, msaa,
                spp.shaders.gbufferVS, spp.shaders.gbufferFS, 6,
                "NormalBuffer", osgVerse::Pipeline::RGBA_FLOAT16,
                "DiffuseMetallicBuffer", osgVerse::Pipeline::RGBA_INT8,
                "SpecularRoughnessBuffer", osgVerse::Pipeline::RGBA_INT8,
                "EmissionBuffer", osgVerse::Pipeline::RGBA_FLOAT16,
                "VelocityBuffer", osgVerse::Pipeline::RG_FLOAT16,
                "DepthBuffer", osgVerse::Pipeline::DEPTH24_STENCIL8);
#endif
        }
        else
        {
            gbuffer = p->addInputStage("GBuffer", spp.deferredMask, msaa,
                spp.shaders.gbufferVS, spp.shaders.gbufferFS, 2,
                "NormalBuffer", osgVerse::Pipeline::RGBA_INT8,
#if defined(VERSE_EMBEDDED_GLES2) || defined(VERSE_EMBEDDED_GLES3)
                "DepthBuffer", osgVerse::Pipeline::DEPTH32);
#else
                "DepthBuffer", osgVerse::Pipeline::DEPTH24_STENCIL8);
#endif

            // TODO: more gbuffers
            OSG_FATAL << "[StandardPipeline] DrawBuffersMRT doesn't work here. Current "
                      << "pipeline requires MRT; otherwise it will fail." << std::endl;
            return false;
        }

        if (gbuffer && spp.enableDepthPartition)  // GBuffer is always depth-partition front
            gbuffer->depthPartition.set(1.0, spp.depthPartitionNearValue);
        if (gbuffer && useTAA)
        {   // Temporal anti-aliasing: the resolve pass blends the current frame with the
            // reprojected history (see std_taa.frag.glsl). The sub-pixel projection jitter
            // (Stage::jitterProjection + DeferredRenderCallback::setJitterEnabled) once made
            // the whole chain fail on alternating frames (solid washed-out colors) — that was
            // the missing PreviousWorldToClip delivery (see the VelocityBuffer block below),
            // and it runs stably now. It is still OFF by default: the 3x3 neighborhood clamp
            // of the resolve turns the sub-pixel texture-aliasing phase shifts of the jitter
            // into a visible shimmer on 1-texel detail (brick joints, cloth weave), which
            // outweighs the better geometric edges unless a variance-clip style filter
            // replaces the hard clamp. spp.taaJitter (--taa-jitter) turns it on
            if (p->getDeferredCallback())
            {
                if (spp.taaJitter)
                {
                    gbuffer->jitterProjection = true;
                    p->getDeferredCallback()->setJitterEnabled(true);
                }
                p->getDeferredCallback()->setJitteredCamera(gbuffer->camera.get());
            }
        }
#if !defined(VERSE_EMBEDDED)
        if (gbuffer && gbuffer->getBufferTexture("VelocityBuffer") != NULL)
        {   // The velocity output needs the world-to-clip matrix of the previous frame, which
            // the DeferredRenderCallback records per frame for the G-Buffer camera; the same
            // matrix callback TAA uses also detects camera cuts (frame-number jumps) and
            // refreshes ResetHistory, which the temporal accumulation passes consume
            gbuffer->applyUniform(new osg::Uniform("PreviousViewProj", osg::Matrixf()));
            gbuffer->camera->setPreDrawCallback(
                new TaaMatrixCallback(p, gbuffer, gbuffer->camera.get()));
        }
#endif
        if (gbuffer && spp.shaders.gbufferGS.valid() && spp.enableVR)
            p->updateStageForStereoVR(gbuffer, spp.shaders.gbufferGS, true);

        // User input module before any deferred passes
        occasion = StandardPipelineParameters::BEFORE_DEFERRED_PASSES;
        if (spp.enableUserInput && spp.userInputs.find(occasion) != spp.userInputs.end())
        {
            spp.applyUserInputStages(mainCam, p, occasion, true,
                gbuffer->getBufferTexture("DiffuseMetallicBuffer"),
                gbuffer->getBufferTexture(osg::Camera::DEPTH_BUFFER));
        }

        // Shadow module initialization
        osg::ref_ptr<osgVerse::ShadowModule> shadowModule =
            new osgVerse::ShadowModule("Shadow", p, spp.debugShadowModule);
        shadowModule->setTechnique((osgVerse::ShadowModule::Technique)spp.shadowTechnique);
        shadowModule->setShadowBias(spp.shadowConstantBias, spp.shadowSlopeScale,
                                    spp.shadowNormalOffsetScale);
        shadowModule->setReceiverPlaneBias(spp.shadowPlaneFixedBias, spp.shadowPlaneBiasClamp);
        shadowModule->setShadowFilterSize(spp.shadowFilterSize);
        shadowModule->setShadowESMExponents(spp.shadowVSMEpsilon, spp.shadowESMOverDarkening,
                                            spp.shadowESMDepthScale,
                                            spp.shadowEVSMPositiveExponent,
                                            spp.shadowEVSMNegativeExponent);
        shadowModule->setContactShadow(spp.contactShadowLength, spp.contactShadowStrength);
        if (view->getSceneData()) shadowModule->setSceneDataNode(view->getSceneData());
        
        std::vector<Pipeline::Stage*> shadowStages = shadowModule->createStages(
            spp.shadowResolution, spp.shadowNumber,
            spp.shaders.shadowCastVS, spp.shaders.shadowCastFS, spp.shadowCastMask);
        if (spp.shaders.shadowCastGS.valid() && spp.enableVR)
        {
            for (size_t i = 0; i < shadowStages.size(); ++i)
                p->updateStageForStereoVR(shadowStages[i], spp.shaders.shadowCastGS, false);
        }

        // Update shadow matrices at the end of g-buffer (when near/far planes are sync-ed)
        osg::ref_ptr<osgVerse::ShadowDrawCallback> shadowCallback =
                new osgVerse::ShadowDrawCallback(shadowModule.get());
        shadowCallback->setup(gbuffer->camera.get(), FINAL_DRAW);
        mainCam->addUpdateCallback(shadowModule.get());

        // Light module only needs to be added to main camera
        osg::ref_ptr<osgVerse::LightModule> lightModule = new osgVerse::LightModule("Light", p);
        lightModule->setShadowMaxDistance(spp.shadowMaxDistance);
        mainCam->addUpdateCallback(lightModule.get());
        {   // Report how the light table is uploaded, and whether the clustered culling is on: both
            // follow the runtime GL/GLSL versions, so a compatibility profile context on a modern
            // driver gets them, while GLES2/WebGL1 falls back to the plain Texture2D light table
            GLVersionData* glData = p->getVersionData();
            int texBufSize = -1;
            if (glData != NULL)
            {
                std::map<std::string, int>::const_iterator it =
                    glData->capabilities.find("max_texture_buffer_size");
                if (it != glData->capabilities.end()) texBufSize = it->second;
            }
            OSG_NOTICE << "[StandardPipeline] Light table via "
                       << (lightModule->getUseTextureBuffer() ?
                           "texture buffer object (TBO)" : "texture 2D (low-end fallback)")
                       << "; light clustering " << (lightModule->getClusterEnabled() ? "on" : "off");
            if (texBufSize >= 0) OSG_NOTICE << " (GL_MAX_TEXTURE_BUFFER_SIZE = " << texBufSize << ")";
            OSG_NOTICE << std::endl;
        }

        // Optional virtual shadow map component. It is created next to the cascade ShadowModule
        // and never replaces it: when enabled, the per-light loop of the lighting shader samples
        // the VSM atlas and the "Shadowing" combine stage skips its cascade lookup
        osg::ref_ptr<osgVerse::VirtualShadowModule> vsmModule;
        if (spp.enableVirtualShadowMap)
        {
            vsmModule = new osgVerse::VirtualShadowModule("VirtualShadow", p);
            vsmModule->setShadowCastingMask(spp.shadowCastMask);
            vsmModule->setSceneData(view->getSceneData());
            vsmModule->setLightModule(lightModule.get());
            vsmModule->setMaxShadowDistance(spp.shadowMaxDistance);
            if (vsmModule->initialize(view))
            {
                p->addModule("VirtualShadow", vsmModule.get());
                mainCam->addUpdateCallback(vsmModule.get());
            }
            else vsmModule = NULL;
        }

        // Update 3DGS sorter
        if (spp.enable3DGS)
        {
            if (gbuffer->camera->getPostDrawCallback())
            {
                OSG_WARN << "[StandardPipeline] GBuffer camera already has a pre-draw callback, "
                         << "which will be overwritten by GaussianSortCallback. Please check and "
                         << "see if your own callback should be re-applied in some other ways." << std::endl;
            }

            GlobalReadFileCallback* cb = getGlobalFileCallback();
            osgVerse::GaussianSorter* sorter = (cb == NULL) ? new osgVerse::GaussianSorter
                                             : static_cast<osgVerse::GaussianSorter*>(cb->getGaussian()->sorterBase.get());
            gbuffer->camera->setPostDrawCallback(new osgVerse::GaussianSortCallback(sorter));
            OSG_NOTICE << "[StandardPipeline] Gaussian splatting sorter enabled (current queue size = "
                       << sorter->size() << ")" << std::endl;
        }

        // IBL related textures can be read from files or from run-once stages
        osgVerse::Pipeline::Stage *brdfLut = NULL, *prefiltering = NULL, *convolution = NULL;
        osg::Texture *brdfLutTex = NULL, *prefilteringTex = NULL, *convolutionTex = NULL;
        if (!spp.skyboxIBL)
        {
            brdfLut = p->addDeferredStage("BrdfLut", 1.0f, true,
                    spp.shaders.quadVS, spp.shaders.brdfLutFS, 1,
                    "BrdfLutBuffer", osgVerse::Pipeline::RG_FLOAT16);

            prefiltering = p->addDeferredStage("Prefilter", 1.0f, true,
                    spp.shaders.quadVS, spp.shaders.envPrefilterFS, 1,
                    "PrefilterBuffer", osgVerse::Pipeline::RGB_INT8);
            prefiltering->applyTexture(spp.skyboxMap.get(), "EnvironmentMap", 0);

            // Only one roughness level can be generated here, so the specular IBL will not vary
            // with roughness. Use osgVerse_Test_Pbr_Prerequisite to bake a full roughness chain
            // (.ibl.rseq) instead, which is then loaded and used as a mipmap chain above.
            // See https://github.com/xarray/osgverse/issues/7
            prefiltering->applyUniform(new osg::Uniform("GlobalRoughness", 0.0f));

            convolution = p->addDeferredStage("IrrConvolution", 1.0f, true,
                    spp.shaders.quadVS, spp.shaders.irrConvolutionFS, 1,
                    "IrradianceBuffer", osgVerse::Pipeline::RGB_INT8);
            convolution->applyTexture(spp.skyboxMap.get(), "EnvironmentMap", 0);
        }
        else
        {
#if OSG_VERSION_GREATER_THAN(3, 2, 0)
            size_t imgCount = spp.skyboxIBL->getNumImageData();
#else
            size_t imgCount = spp.skyboxIBL->getNumImages();
#endif
            if (imgCount > 0)
            {
#if defined(VERSE_EMBEDDED_GLES2)
                osg::ref_ptr<osg::Image> brdfImg = spp.skyboxIBL->getImage(0);
                unsigned char* data = new unsigned char[brdfImg->getTotalSizeInBytes()];
                memcpy(data, brdfImg->data(), brdfImg->getTotalSizeInBytes());

                osg::ref_ptr<osg::Image> newBrdfImg = new osg::Image;
                newBrdfImg->setImage(brdfImg->s(), brdfImg->t(), brdfImg->r(), GL_RGB,
                    GL_RGB, GL_HALF_FLOAT_OES, data, osg::Image::USE_NEW_DELETE);
                brdfLutTex = createTexture2D(newBrdfImg.get(), osg::Texture::MIRROR);
#else
                brdfLutTex = createTexture2D(spp.skyboxIBL->getImage(0), osg::Texture::MIRROR);
#endif
                brdfLutTex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
                brdfLutTex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
            }

            if (imgCount > 1)
            {
#if defined(VERSE_EMBEDDED_GLES2)
                spp.skyboxIBL->getImage(1)->setInternalTextureFormat(GL_RGB);
#endif
                // Build the roughness based mipmap chain. createTexture2D() uses
                // LINEAR_MIPMAP_LINEAR as the minification filter, which is required by
                // textureLod() in std_pbr_lighting.frag.glsl to pick the wanted roughness level
                prefilteringTex = createTexture2D(createPrefilteredImage(spp.skyboxIBL.get()), osg::Texture::MIRROR);
            }

            if (imgCount > 2)
            {
#if defined(VERSE_EMBEDDED_GLES2)
                spp.skyboxIBL->getImage(2)->setInternalTextureFormat(GL_RGB);
#endif
                convolutionTex = createTexture2D(spp.skyboxIBL->getImage(2), osg::Texture::MIRROR);
                convolutionTex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
                convolutionTex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
            }
        }

        // SSAO stages: AO -> BlurH -> BlurV. They have to be created before the lighting stage,
        // so that the lighting stage can apply the screen-space AO to its ambient/indirect (IBL)
        // term: only G-Buffer outputs are needed here, so this order change is safe
        osgVerse::Pipeline::Stage* lastAoStage = NULL;
        if (spp.enableAO)
        {
            osgVerse::Pipeline::Stage* ssao = p->addWorkStage("Ssao", 1.0f,
                spp.shaders.quadVS, spp.shaders.ssaoFS, 1,
#if defined(VERSE_EMBEDDED_GLES2)
                // Note: RGBA/RGB_INT8 is required (instead of R_INT8) because the blur passes
                // read the window depth from .y; R_INT8 may fall back to LUMINANCE8 on legacy
                // desktop GL / GLES2 drivers, in which case .y would repeat AO instead of depth
                "SsaoBuffer", osgVerse::Pipeline::RGB_INT8);
#else
                "SsaoBuffer", osgVerse::Pipeline::RGBA_INT8);
#endif
            ssao->applyBuffer(*gbuffer, "NormalBuffer", 0);
            ssao->applyBuffer(*gbuffer, "DepthBuffer", 1);
            ssao->applyTexture(generatePoissonDiscDistribution(4, 4), "RandomTexture", 2);
            ssao->applyUniform(new osg::Uniform("AORadius", 12.0f));
            ssao->applyUniform(new osg::Uniform("AOBias", 0.1f));
            // Note: std_ssao.frag.glsl remaps the result as pow(AO, exponent). A large exponent
            // (12.0 was used before) makes AO a nearly binary mask, and its steep transition
            // band amplifies the sampling noise of the interleaved AO kernel into visible
            // speckles, so keep this value moderate
            ssao->applyUniform(new osg::Uniform("AOPowExponent", 2.0f));

            osgVerse::Pipeline::Stage* ssaoBlur1 = p->addWorkStage("SsaoBlur1", 1.0f,
                spp.shaders.quadVS, spp.shaders.ssaoBlurFS, 1,
#if defined(VERSE_EMBEDDED_GLES2)
                "SsaoBlurredBuffer0", osgVerse::Pipeline::RGB_INT8);
#else
                "SsaoBlurredBuffer0", osgVerse::Pipeline::RGBA_INT8);
#endif
            ssaoBlur1->applyBuffer(*ssao, "SsaoBuffer", 0);
            ssaoBlur1->applyUniform(new osg::Uniform("BlurDirection", osg::Vec2(1.0f, 0.0f)));
            ssaoBlur1->applyUniform(new osg::Uniform("BlurSharpness", 40.0f));

            osgVerse::Pipeline::Stage* ssaoBlur2 = p->addWorkStage("SsaoBlur2", 1.0f,
                spp.shaders.quadVS, spp.shaders.ssaoBlurFS, 1,
#if defined(VERSE_EMBEDDED_GLES2)
                "SsaoBlurredBuffer", osgVerse::Pipeline::RGB_INT8);
#else
                "SsaoBlurredBuffer", osgVerse::Pipeline::RGBA_INT8);
#endif
            ssaoBlur2->applyBuffer(*ssaoBlur1, "SsaoBlurredBuffer0", "SsaoBuffer", 0);
            ssaoBlur2->applyUniform(new osg::Uniform("BlurDirection", osg::Vec2(0.0f, 1.0f)));
            ssaoBlur2->applyUniform(new osg::Uniform("BlurSharpness", 40.0f));
            lastAoStage = ssaoBlur2;
        }

        // Deferred lighting stage. Both outputs live in the linear HDR domain: the IBL
        // ambient term can exceed 1.0 as well (bright sky, metal reflections), so it uses a
        // floating point buffer on desktop as the direct lighting result already does.
        // Embedded builds (GLES/WebGL) keep INT8, as half-float render targets are not
        // guaranteed to be color-renderable there
        osgVerse::Pipeline::Stage* lighting = p->addWorkStage("Lighting", 1.0f,
            spp.shaders.quadVS, spp.shaders.pbrLightingFS, 3,
#if defined(VERSE_EMBEDDED)
            "ColorBuffer", osgVerse::Pipeline::RGB_INT8,
            "IblAmbientBuffer", osgVerse::Pipeline::RGB_INT8,
            "IblSpecularBuffer", osgVerse::Pipeline::RGB_INT8);
#else
            "ColorBuffer", osgVerse::Pipeline::RGB_FLOAT16,
            "IblAmbientBuffer", osgVerse::Pipeline::RGBA_FLOAT16,
            "IblSpecularBuffer", osgVerse::Pipeline::RGBA_FLOAT16);
#endif
        lighting->applyBuffer(*gbuffer, "NormalBuffer", 0);
        lighting->applyBuffer(*gbuffer, "DiffuseMetallicBuffer", 1);
        lighting->applyBuffer(*gbuffer, "SpecularRoughnessBuffer", 2);
        lighting->applyBuffer(*gbuffer, "DepthBuffer", 3);
        if (!spp.skyboxIBL)
        {
            lighting->applyBuffer(*brdfLut, "BrdfLutBuffer", 5, osg::Texture::MIRROR);
            lighting->applyBuffer(*prefiltering, "PrefilterBuffer", 6, osg::Texture::MIRROR);
            lighting->applyBuffer(*convolution, "IrradianceBuffer", 7, osg::Texture::MIRROR);
        }
        else
        {
#   if defined(VERSE_EMBEDDED_GLES2)  // FIXME???
            lighting->applyTexture(createDefaultTexture(
                osg::Vec4(0.3f, 0.3f, 0.3f, 1.0f)), "BrdfLutBuffer", 5);
            lighting->applyTexture(createDefaultTexture(
                osg::Vec4(0.3f, 0.3f, 0.3f, 1.0f)), "PrefilterBuffer", 6);
            lighting->applyTexture(createDefaultTexture(
                osg::Vec4(0.3f, 0.3f, 0.3f, 1.0f)), "IrradianceBuffer", 7);
#   else
            lighting->applyTexture(brdfLutTex, "BrdfLutBuffer", 5);
            lighting->applyTexture(prefilteringTex, "PrefilterBuffer", 6);
            lighting->applyTexture(convolutionTex, "IrradianceBuffer", 7);
#   endif
        }
        int lightEndUnit = lightModule->applyTextureAndUniforms(lighting, "LightParameterMap", 8);
        if (vsmModule.valid())
        {   // Sample the virtual shadow pages inside the per-light loop of the lighting shader
            osg::StateSet* lightingSS = lighting->getOrCreateStateSet();
            lightingSS->setDefine("VERSE_VSM");
            vsmModule->applyToStateSet(lightingSS, lightEndUnit);
        }

        // Screen-space AO is used to occlude the ambient/indirect (IBL) term; unit 4 is free here
        if (lastAoStage != NULL)
            lighting->applyBuffer(*lastAoStage, "SsaoBlurredBuffer", 4);
        else lighting->applyTexture(createDefaultTexture(), "SsaoBlurredBuffer", 4);

        // Shadow combining stage. It only multiplies the direct lighting result by the shadow
        // factor, so its output has to keep the HDR range of the lighting stage (RGBA is used
        // here because the deferred sky, which blends into this buffer, needs an alpha
        // channel). Embedding the result in INT8 would clamp every value above 1.0 and give
        // bloom, tone mapping and the sky all the same LDR input
        osgVerse::Pipeline::Stage* shadowing = NULL;
        if (spp.debugShadowCombination)
        {
            shadowing = p->addWorkStage("Shadowing", 1.0f,
                spp.shaders.quadVS, spp.shaders.shadowDebugCombineFS, 2,
#if defined(VERSE_EMBEDDED)
                "CombinedBuffer", osgVerse::Pipeline::RGB_INT8,
#else
                "CombinedBuffer", osgVerse::Pipeline::RGBA_FLOAT16,
#endif
                "DebugDepthBuffer", osgVerse::Pipeline::RGB_INT8);
        }
        else
        {
            shadowing = p->addWorkStage("Shadowing", 1.0f,
                spp.shaders.quadVS, spp.shaders.shadowCombineFS, 1,
#if defined(VERSE_EMBEDDED)
                "CombinedBuffer", osgVerse::Pipeline::RGB_INT8);
#else
                "CombinedBuffer", osgVerse::Pipeline::RGBA_FLOAT16);
#endif
        }
        shadowing->applyBuffer(*lighting, "ColorBuffer", 0);
        shadowing->applyBuffer(*gbuffer, "NormalBuffer", 2);
        shadowing->applyBuffer(*gbuffer, "DepthBuffer", 3);
        shadowing->applyTexture(generatePoissonDiscDistribution(16, 2), "RandomTexture", 4);
        // The emission is added to the combined color by this stage, instead of being summed up
        // at the end of the pipeline: this way emissive objects are part of the buffer which the
        // bloom extraction and the auto-exposure read, and are able to glow. The unit is taken
        // from the shadow module, which uses one per shadow map
        int shadowEndUnit = shadowModule->applyTextureAndUniforms(shadowing, "ShadowMap", 5);
        shadowing->applyBuffer(*gbuffer, "EmissionBuffer", shadowEndUnit);
        shadowModule->applyTechniqueDefines(shadowing->getOrCreateStateSet());
        // The virtual shadow map already shaded the direct light in the Lighting stage, so the
        // combine stage must not multiply the cascade shadow on top of it (emission still added)
        if (vsmModule.valid()) shadowing->getOrCreateStateSet()->setDefine("VERSE_NO_CSM_SHADOW");

        // Screen-space global illumination (see std_ssgi.frag.glsl). It is created right after
        // the shadow combining stage, whose output (the shadowed direct lighting) is the
        // radiance the GI rays pick up at their hits, and before the post effects: the tone
        // mapping stage combines it with the IBL diffuse fallback per the "indirect = screen
        // space -> IBL" chain. The debug combination variant of the shadowing stage draws
        // visualization data into the combined buffer, which would be traced as radiance, so
        // the GI is skipped in that mode
        osgVerse::Pipeline::Stage* lastGiStage = NULL;
#if !defined(VERSE_EMBEDDED_GLES2)  // the GI sampling is too heavy for the GLES2 builds
        if (spp.enableGI && !spp.debugShadowCombination)
        {
#if defined(VERSE_EMBEDDED)
            const osgVerse::Pipeline::BufferType giBuffer = osgVerse::Pipeline::RGBA_INT8;
#else
            // Radiance and coverage of the indirect lighting: HDR values are expected here as
            // well (a bright light bounce can exceed 1.0), so a floating point buffer is used
            const osgVerse::Pipeline::BufferType giBuffer = osgVerse::Pipeline::RGBA_FLOAT16;
#endif
            // Screen-space global illumination (see std_ssgi.frag.glsl). The sampling is
            // deterministic per pixel (a fixed interleaved pattern), so the result is
            // temporally stable by construction; temporal accumulation with a per-frame
            // rotating pattern was tried and reverted: it shimmered visibly without any
            // noticeable quality gain
            osgVerse::Pipeline::Stage* ssgi = p->addWorkStage("Ssgi", 1.0f,
                spp.shaders.quadVS, spp.shaders.ssgiFS, 1, "SsgiBuffer", giBuffer);
            ssgi->applyBuffer(*gbuffer, "NormalBuffer", 0);
            ssgi->applyBuffer(*gbuffer, "DepthBuffer", 1);
            ssgi->applyBuffer(*shadowing, "CombinedBuffer", 2);
            ssgi->applyBuffer(*gbuffer, "DiffuseMetallicBuffer", 4);
            ssgi->applyTexture(generatePoissonDiscDistribution(4, 4), "RandomTexture", 3);
            // 0 lets the shader derive the traced radius from a constant on-screen size, which
            // stays meaningful for scenes of any scale; a positive value is a world-unit radius
            // for scenes where the bounce distance itself is meaningful
            ssgi->applyUniform(new osg::Uniform("GIRadius", 0.0f));
            ssgi->applyUniform(new osg::Uniform("GIIntensity", 1.0f));

            // The sampling is interleaved (a per-pixel random pattern), so a pair of depth-aware
            // separable blur stages removes its noise, exactly as the SSAO chain does above
            osgVerse::Pipeline::Stage* ssgiBlur1 = p->addWorkStage("SsgiBlur1", 1.0f,
                spp.shaders.quadVS, spp.shaders.ssgiBlurFS, 1,
                "SsgiBlurredBuffer0", giBuffer);
            ssgiBlur1->applyBuffer(*ssgi, "SsgiBuffer", 0);
            ssgiBlur1->applyBuffer(*gbuffer, "DepthBuffer", 1);
            ssgiBlur1->applyUniform(new osg::Uniform("BlurDirection", osg::Vec2(1.0f, 0.0f)));
            ssgiBlur1->applyUniform(new osg::Uniform("BlurSharpness", 40.0f));

            osgVerse::Pipeline::Stage* ssgiBlur2 = p->addWorkStage("SsgiBlur2", 1.0f,
                spp.shaders.quadVS, spp.shaders.ssgiBlurFS, 1,
                "SsgiBlurredBuffer", giBuffer);
            ssgiBlur2->applyBuffer(*ssgiBlur1, "SsgiBlurredBuffer0", "SsgiBuffer", 0);
            ssgiBlur2->applyBuffer(*gbuffer, "DepthBuffer", 1);
            ssgiBlur2->applyUniform(new osg::Uniform("BlurDirection", osg::Vec2(0.0f, 1.0f)));
            ssgiBlur2->applyUniform(new osg::Uniform("BlurSharpness", 40.0f));
            lastGiStage = ssgiBlur2;
        }
#endif

        // User input module before post-effects
        occasion = StandardPipelineParameters::BEFORE_POSTEFFECTS;
        if (spp.enableUserInput && spp.userInputs.find(occasion) != spp.userInputs.end())
        {
            spp.applyUserInputStages(mainCam, p, occasion, false,
                                     shadowing->getBufferTexture("CombinedBuffer"),
                                     gbuffer->getBufferTexture(osg::Camera::DEPTH_BUFFER));
        }

        osgVerse::Pipeline::Stage* lastPostStage = shadowing;
        if (spp.enablePostEffects)
        {
            // Bloom stages: Brightness -> Downscaling x N -> Combine -> Bloom
            // The whole chain has to stay in the HDR domain of the shadowing stage, otherwise
            // the extracted highlights (and every downsampled level built from them) would be
            // clamped back to 1.0. Embedded builds keep INT8 as before
            // Bloom and eye adaptation are independent switches (spp.enableBloom and
            // spp.enableExposure). The tone mapping always samples both results, so a black
            // bloom and a neutral exposure are bound in their place when a feature is off
            osgVerse::Pipeline::Stage* blooming = NULL;
            osgVerse::Pipeline::Stage* eyeAdaptation0 = NULL, *eyeAdaptation1 = NULL;
            if (spp.enableBloom)
            {
#if defined(VERSE_EMBEDDED)
                const osgVerse::Pipeline::BufferType bloomBuffer = osgVerse::Pipeline::RGB_INT8;
#else
                const osgVerse::Pipeline::BufferType bloomBuffer = osgVerse::Pipeline::RGBA_FLOAT16;
#endif
                osgVerse::Pipeline::Stage* brighting = p->addDeferredStage("Brighting", 1.0f, false,
                    spp.shaders.quadVS, spp.shaders.brightnessFS, 1,
                    "BrightnessBuffer0", bloomBuffer);
                //brighting->applyBuffer("ColorBuffer", 0, p);
                brighting->applyBuffer(*shadowing, "CombinedBuffer", "ColorBuffer", 0);
                // As the buffers are floating point, highlights above 1.0 are no longer truncated
                // and are kept with their real intensity by the extraction. The threshold is a
                // purely artistic value now: since the eye adaptation is driven by its own chain
                // (see below), it neither changes the exposure nor depends on it. Note it is
                // expressed in scene units and not in exposure ones, so it has to be tuned for the
                // lighting of the scene (the sky or an emissive surface easily reaches 1.0 while a
                // diffuse surface lit by a 1.5 light stays around 0.1-0.2)
                brighting->applyUniform(new osg::Uniform("BrightnessThreshold", 0.7f));
                brighting->applyUniform(new osg::Uniform("BrightnessKnee", 0.5f));

                std::vector<osgVerse::Pipeline::Stage*> downsamples;
                osg::Vec2s stageSize = p->getStageSize();
                int downsampleIndex = 1; float downsampleValue = 1080.0f;
                downsamples.push_back(brighting);
                for (; downsampleValue > 2.0f; ++downsampleIndex)
                {
                    float sizeScale = 1.0f / float(1 << downsampleIndex);
                    downsampleValue = osg::maximum((int)stageSize[1], 1080) * sizeScale;
                    osg::Vec2 invRes(1.0f / osg::maximum((int)stageSize[0], 1920) * sizeScale,
                                     1.0f / downsampleValue);
                    invRes /= p->getRenderScale();  // the buffers are scaled down with the pipeline

                    std::string id = std::to_string(downsampleIndex);
                    std::string lastId = std::to_string(downsampleIndex - 1);
                    osgVerse::Pipeline::Stage* brightDownsampling = p->addDeferredStage(
                        "Downsampling" + id, sizeScale, false, spp.shaders.quadVS,
                        spp.shaders.downsampleFS, 1, ("BrightnessBuffer" + id).c_str(), bloomBuffer);
                    brightDownsampling->applyBuffer(
                        *downsamples.back(), "BrightnessBuffer" + lastId, "ColorBuffer", 0);
                    brightDownsampling->applyUniform(new osg::Uniform("InvBufferResolution", invRes));
                    downsamples.push_back(brightDownsampling);
                }

                osgVerse::Pipeline::Stage* brightCombining = p->addDeferredStage(
                    "BrightCombining", 1.0f, false, spp.shaders.quadVS,
                    spp.shaders.brightnessCombineFS, 1, "BrightnessCombinedBuffer", bloomBuffer);
                // Each of the 4 levels has its own resolution (1/2 .. 1/16 of the screen), so the
                // blur of the combining shader has to use the texel size of the level it filters.
                // The pipeline only injects the full resolution as InvScreenResolution, which would
                // be far smaller than one texel of the coarse levels and would turn the multi-level
                // bloom into a single-resolution blur of the finest level
                osg::ref_ptr<osg::Uniform> levelSizes =
                    new osg::Uniform(osg::Uniform::FLOAT_VEC2, "InvLevelSizes", 4);
                for (size_t i = 1; i <= 4; ++i)
                {
                    std::string id = std::to_string(i);
                    brightCombining->applyBuffer(*downsamples[i], "BrightnessBuffer" + id, (int)i - 1);

                    osg::Texture* tex = downsamples[i]->getBufferTexture("BrightnessBuffer" + id);
                    int tw = tex ? tex->getTextureWidth() : 0;
                    int th = tex ? tex->getTextureHeight() : 0;
                    levelSizes->setElement((unsigned int)i - 1,
                        osg::Vec2(1.0f / osg::maximum(tw, 1), 1.0f / osg::maximum(th, 1)));
                }
                brightCombining->applyUniform(levelSizes.get());
                // Contribution of each downsampled level to the final bloom. The shader normalizes
                // these values, so only their ratio matters and scaling them all has no effect
                brightCombining->applyUniform(new osg::Uniform(
                    "BloomWeights", osg::Vec4(0.4f, 0.3f, 0.2f, 0.1f)));

                blooming = p->addDeferredStage("Blooming", 1.0f, false,
                    spp.shaders.quadVS, spp.shaders.bloomFS, 1,
                    "BloomBuffer", bloomBuffer);
                blooming->applyBuffer(*brightCombining, "BrightnessCombinedBuffer", 0);
                blooming->applyUniform(new osg::Uniform("BloomFactor", 1.0f));
            }



            // Lensflare stages
            // TODO

            // Sky of the deferred pipeline: a full-screen stage which draws the sky into the
            // HDR color buffer (CombinedBuffer) already owned by the shadowing stage, by alpha
            // blending the pixels which have no geometry. Reusing that buffer avoids an extra
            // full-screen render target, which is allowed as the pipeline renders its stages
            // in a single thread. Note the stage never samples the buffer it writes to: only
            // the G-Buffer depth and the sky texture are read, see skybox.frag.glsl
            // FIXME: an alternative implementation, needed if multi-threaded rendering is
            // ever supported, is to render the sky into a dedicated buffer and to make the
            // following stages read it instead of the one of the shadowing stage
            bool deferredSkyUsed = false;
            if (useTAA && spp.useDeferredSky && gbuffer && shadowing && spp.skyboxMap.valid() &&
                spp.shaders.skyboxFS.valid())
            {
                deferredSkyUsed = true;
                // Switch the shader to its deferred variant: the source is copied (instead of
                // modified in place) so that the forward sky box path stays untouched. The
                // defines are always added here as the shader is written with the
                // VERSE_DEFERRED_SKY / VERSE_CUBEMAP_SKYBOX branches: checking the source for
                // the macro name would always find it, as it appears in the #ifdef itself
                std::string src = spp.shaders.skyboxFS->getShaderSource(), defines;
                defines += "#define VERSE_DEFERRED_SKY 1\n";
                defines += (spp.skyboxMap->getTextureTarget() == GL_TEXTURE_CUBE_MAP) ?
                           "#define VERSE_CUBEMAP_SKYBOX 1\n" :
                           "#define VERSE_CUBEMAP_SKYBOX 0\n";
                osg::ref_ptr<osg::Shader> skyFS = new osg::Shader(
                    osg::Shader::FRAGMENT, defines + src);

                osgVerse::Pipeline::Stage* sky = p->addWorkStage("DeferredSky", 1.0f,
                    spp.shaders.quadVS, skyFS.get(), 1,
                    "SkyBuffer", osgVerse::Pipeline::RGB_INT8);
                sky->applyBuffer(*gbuffer, "DepthBuffer", 0);
                sky->applyTexture(spp.skyboxMap.get(), "SkyTexture", 1);

                // The output of a work stage is attached to its camera when it is created (see
                // Pipeline::addWorkStage), so the shared HDR buffer has to be attached here as
                // well: recording it in outputs[] is not enough, as that map is only a lookup
                // table of the buffers. Clearing must also be disabled, otherwise the lighting
                // result already stored in the buffer would be wiped out
                osg::Texture* combinedBuffer = shadowing->getBufferTexture("CombinedBuffer");
                sky->camera->attach(osg::Camera::COLOR_BUFFER0, combinedBuffer);
                sky->camera->setClearMask(0);
                sky->outputs["SkyBuffer"] = combinedBuffer;

                osg::StateSet* ss = sky->getOrCreateStateSet();
                ss->setAttributeAndModes(new osg::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA),
                                         osg::StateAttribute::ON);
                ss->setMode(GL_DEPTH_TEST, osg::StateAttribute::OFF);
            }

            // Eye adaptation: an independent chain reduces the frame to its average luminance,
            // which drives the exposure. Not sharing it with the bloom chain is what makes the
            // bloom threshold an artistic setting again: it neither drives the exposure nor
            // depends on it. The chain is half float on the desktop builds while the embedded ones
            // have to keep 8 bit buffers, which is enough as the scene color they meter is stored
            // in 8 bit buffers itself and therefore never exceeds 1 (see the extraction shader)
            // The chain is independent of the bloom: disabling the bloom (a purely artistic
            // effect) no longer turns the auto exposure into a fixed neutral value
            if (spp.enableExposure)
            {
#if defined(VERSE_EMBEDDED)
                const osgVerse::Pipeline::BufferType luminanceBuffer = osgVerse::Pipeline::RGB_INT8;
#else
                const osgVerse::Pipeline::BufferType luminanceBuffer = osgVerse::Pipeline::RG_FLOAT16;
#endif
                osg::Texture* exposureSource = NULL;
                osg::Vec2s lumSize = p->getStageSize();
                osgVerse::Pipeline::Stage* luminanceStage = p->addDeferredStage(
                    "LogLuminance", 1.0f, false, spp.shaders.quadVS, spp.shaders.luminanceFS, 1,
                    "LogLuminanceBuffer0", luminanceBuffer);
                luminanceStage->applyBuffer(*shadowing, "CombinedBuffer", "ColorBuffer", 0);
                luminanceStage->applyBuffer(*lighting, "IblAmbientBuffer", "AmbientBuffer", 2);
                luminanceStage->applyBuffer(*gbuffer, "DepthBuffer", 1);
                // The metering must see the same radiance the tone mapping sums, EXCEPT for the
                // screen-space GI: the accumulation residual of the GI (a fraction of a percent
                // of the scene luminance) would be continuously integrated by the eye adaptation
                // (a random walk over frames), and the resulting slow exposure wobble reads as
                // the whole image breathing/flickering — far more visible than the metering
                // inaccuracy of leaving the (small) GI contribution out. The specular IBL (kept
                // apart by the lighting stage) still takes part, being temporally stable
                luminanceStage->applyBuffer(*lighting, "IblSpecularBuffer", "AmbientSpecularBuffer", 3);
                luminanceStage->applyTexture(createDefaultTexture(
                    osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f)), "SsgiBuffer", 4);
                // The background of CombinedBuffer only holds valid content when the sky is drawn
                // inside the pipeline: in that case it must take part in the average (it is what
                // the eye adapts to when looking at the horizon). Otherwise it is nothing but the
                // cleared color and is excluded, so that the result does not depend on how much of
                // the screen the geometry covers
                luminanceStage->applyUniform(new osg::Uniform("IncludeBackground",
                                                              deferredSkyUsed ? 1.0f : 0.0f));

                int lumIndex = 1; float lumValue = 1080.0f;
                for (; lumValue > 2.0f; ++lumIndex)
                {
                    float sizeScale = 1.0f / float(1 << lumIndex);
                    lumValue = osg::maximum((int)lumSize[1], 1080) * sizeScale;
                    osg::Vec2 invRes(1.0f / osg::maximum((int)lumSize[0], 1920) * sizeScale,
                                     1.0f / lumValue);
                    invRes /= p->getRenderScale();  // the buffers are scaled down with the pipeline

                    std::string id = std::to_string(lumIndex);
                    std::string lastId = std::to_string(lumIndex - 1);
                    osgVerse::Pipeline::Stage* lumDownsampling = p->addDeferredStage(
                        "LuminanceDownsampling" + id, sizeScale, false, spp.shaders.quadVS,
                        spp.shaders.downsampleFS, 1, ("LogLuminanceBuffer" + id).c_str(),
                        luminanceBuffer);
                    lumDownsampling->applyBuffer(
                        *luminanceStage, "LogLuminanceBuffer" + lastId, "ColorBuffer", 0);
                    lumDownsampling->applyUniform(new osg::Uniform("InvBufferResolution", invRes));
                    luminanceStage = lumDownsampling;
                }
                exposureSource = luminanceStage->getBufferTexture(
                    "LogLuminanceBuffer" + std::to_string(lumIndex - 1));

                // Eye adaptation stages: they are a pair of 1x1 buffers which ping-pong the state
                // of the adaptation (the exposure, in log2). Only one of the two is drawn per frame
                // and it reads the buffer of the other one, which holds the state of the previous
                // frame: a single pass being unable to read and write the same buffer, this is what
                // keeps the whole adaptation on the GPU, with no copy and no readback of it. The
                // shader averages the metering buffer above, so the adaptation only depends on it
#if defined(VERSE_EMBEDDED)
                const osgVerse::Pipeline::BufferType exposureBuffer = osgVerse::Pipeline::RGB_INT8;
#else
                const osgVerse::Pipeline::BufferType exposureBuffer = osgVerse::Pipeline::RGB_FLOAT16;
#endif
                // A size scale of zero gives the smallest buffer the pipeline can create, which is
                // the single texel the adaptation needs whatever the size of the window
                eyeAdaptation0 = p->addDeferredStage("EyeAdaptation0", 0.0f, false,
                    spp.shaders.quadVS, spp.shaders.exposureAdaptationFS, 1,
                    "ExposureBuffer0", exposureBuffer);
                eyeAdaptation1 = p->addDeferredStage("EyeAdaptation1", 0.0f, false,
                    spp.shaders.quadVS, spp.shaders.exposureAdaptationFS, 1,
                    "ExposureBuffer1", exposureBuffer);
                eyeAdaptation0->applyBuffer(*eyeAdaptation1, "ExposureBuffer1", "HistoryBuffer", 0);
                eyeAdaptation1->applyBuffer(*eyeAdaptation0, "ExposureBuffer0", "HistoryBuffer", 0);

                osg::Vec2 meteringSize((float)exposureSource->getTextureWidth(),
                                       (float)exposureSource->getTextureHeight());
                osgVerse::Pipeline::Stage* eyeAdaptations[2] = { eyeAdaptation0, eyeAdaptation1 };
                for (int i = 0; i < 2; ++i)
                {
                    eyeAdaptations[i]->applyTexture(exposureSource, "LuminanceBuffer", 1);
                    // The metering buffer is a fixed part of the setup, so its size is uploaded
                    // once here; everything which can be tuned at runtime is set by the controller
                    // on the stage which is drawn (see ExposureController)
                    eyeAdaptations[i]->applyUniform(new osg::Uniform("MeteringSize", meteringSize));
                }
            }

            osgVerse::Pipeline::Stage* tonemapping = p->addWorkStage("ToneMapping", 1.0f,
                spp.shaders.quadVS, spp.shaders.tonemappingFS, 1,
                "ToneMappedBuffer", osgVerse::Pipeline::RGB_INT8);  // RGB_FLOAT16
            tonemapping->applyBuffer(*shadowing, "CombinedBuffer", "ColorBuffer", 0);
            tonemapping->applyBuffer(*lighting, "IblAmbientBuffer", 4);  // emission is in CombinedBuffer now
            // The indirect diffuse fallback chain (screen-space GI -> IBL, see
            // std_tonemapping.frag.glsl): the specular term is added as it is, the GI radiance
            // + coverage pair fades the diffuse fallback where the trace resolved
            tonemapping->applyBuffer(*lighting, "IblSpecularBuffer", 5);
            if (lastGiStage != NULL)
                tonemapping->applyBuffer(*lastGiStage, "SsgiBlurredBuffer", 6);
            else
                tonemapping->applyTexture(createDefaultTexture(
                    osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f)), "SsgiBlurredBuffer", 6);
            if (blooming)
                tonemapping->applyBuffer(*blooming, "BloomBuffer", 2);
            else
            {   // Nothing has to be added to the color without the bloom chain, and a black texel
                // has exactly that effect: the tone mapping shader needs no switch of its own
                osg::ref_ptr<osg::Texture> black = createSingleTexelTexture(0.0f, 0.0f, 0.0f);
                tonemapping->applyTexture(black.get(), "BloomBuffer", 2);
            }

            // The exposure is not a uniform any more but the 1x1 buffer of the eye adaptation
            // above: the controller points this sampler to the buffer written by the frame
            if (eyeAdaptation0)
                tonemapping->applyBuffer(*eyeAdaptation0, "ExposureBuffer0", "ExposureBuffer", 3);
            else
            {   // Without the eye adaptation the scene is displayed as it is: 0.625 is the encoding
                // of an exposure of 1 over the log2 range of that buffer (see ENCODE_MIN/ENCODE_MAX
                // in std_exposure_adaptation.frag.glsl and in std_tonemapping.frag.glsl)
                osg::ref_ptr<osg::Texture> neutral = createSingleTexelTexture(0.625f, 0.0f, 0.0f);
                tonemapping->applyTexture(neutral.get(), "ExposureBuffer", 3);
            }

            // The controller runs before the first stage of the frame: it swaps the two stages of
            // the eye adaptation pair, points the tone mapping stage above to the one which is
            // written during the frame, and uploads the frame time and the tuning values. Note
            // that the G-Buffer camera has no other pre-draw callback, and that its post-draw one
            // (used by the 3DGS sorter) is left untouched
            if (eyeAdaptation0 && eyeAdaptation1)
            {
                osg::ref_ptr<ExposureController> exposure =
                    new ExposureController(eyeAdaptation0, eyeAdaptation1, tonemapping);
                gbuffer->camera->setPreDrawCallback(exposure.get());
                p->setExposureController(exposure.get());
            }

            // Anti-aliasing: temporal anti-aliasing (TAA) is used when enabled, while FXAA is
            // kept as the fallback for devices or configurations which can not run TAA
            osg::ref_ptr<osg::Shader> aaShader =
                useTAA ? spp.shaders.taaFS.get() : spp.shaders.antiAliasingFS.get();
            osgVerse::Pipeline::Stage* antiAliasing = p->addWorkStage("AntiAliasing", 1.0f,
                spp.shaders.quadVS, aaShader.get(), 1,
                "AntiAliasedBuffer", osgVerse::Pipeline::RGB_INT8);
            antiAliasing->applyBuffer(*tonemapping, "ToneMappedBuffer", "ColorBuffer", 0);
            if (useTAA)
            {
                // A dedicated unit for the depth texture: shared low units have been observed to
                // serve stale/foreign data to the temporal passes (see the velocity samplers of
                // the SSAO/SSGI accumulate stages), which breaks the reprojection silently
                antiAliasing->applyBuffer(*gbuffer, "DepthBuffer", 7);
                // 0.92: a balance between the temporal smoothing and the responsiveness of the
                // clamp to real changes; with the jitter off the output is fully static anyway
                antiAliasing->applyUniform(new osg::Uniform("HistoryWeight", 0.92f));
                antiAliasing->applyUniform(new osg::Uniform("PreviousViewProj", osg::Matrixf()));

                // Both are updated by TaaMatrixCallback before every draw: the displacement above
                // which the history is considered invalid (in UV, filled with the real threshold),
                // and whether the history has to be dropped for this frame. The initial value of
                // ResetHistory is the safe one: without the callback nothing could be trusted
                antiAliasing->applyUniform(new osg::Uniform("MaxHistoryDisplacement",
                                                            osg::Vec2(0.25f, 0.25f)));
                antiAliasing->applyUniform(new osg::Uniform("ResetHistory", 1.0f));

                // The history buffer records the result of this stage and is bound back as an
                // input of the next frame, see HistoryBufferCallback for more details
                osg::ref_ptr<osgVerse::HistoryBufferCallback> history =
                    new osgVerse::HistoryBufferCallback;
                history->setup(antiAliasing, "AntiAliasedBuffer", p->getDeferredCallback());
                // A dedicated unit (see the note on the depth texture above): unit 2 is also
                // used by the SSAO/SSGI accumulate passes for their normal buffer, and the
                // cross-stage sharing has been observed to serve stale textures to the
                // temporal passes
                history->applyStageTexture("HistoryBuffer", 8);
                antiAliasing->camera->setPreDrawCallback(
                    new TaaMatrixCallback(p, antiAliasing, gbuffer->camera.get()));
            }
            lastPostStage = antiAliasing;
        }

        // User input module before final stage
        occasion = StandardPipelineParameters::BEFORE_FINAL_STAGE;
        if (spp.enableUserInput && spp.userInputs.find(occasion) != spp.userInputs.end())
        {
            spp.applyUserInputStages(mainCam, p, occasion, false,
                lastPostStage->getBufferTexture(osg::Camera::COLOR_BUFFER),
                gbuffer->getBufferTexture(osg::Camera::DEPTH_BUFFER));
        }

        // Optional last pass: NVIDIA Image Scaling. Its input is the color buffer of the last
        // stage above, which the pipeline rendered at the reduced render resolution, while its
        // output is a full-sized texture presented by the final stage below
        if (upscaling > 0)
        {
            osgVerse::Pipeline::Stage* colorStage = p->getStage(p->getNumStages() - 1);
            osg::Texture* colorBuffer =
                colorStage ? colorStage->getBufferTexture(osg::Camera::COLOR_BUFFER) : NULL;
            osg::Texture2D* inputTexture = dynamic_cast<osg::Texture2D*>(colorBuffer);
            if (inputTexture != NULL)
            {
                int inW = inputTexture->getTextureWidth(), inH = inputTexture->getTextureHeight();
                int outW = (int)p->getStageSize()[0], outH = (int)p->getStageSize()[1];
                osg::ref_ptr<osg::Texture2D> outputTexture =
                    osgVerse::NISUpscaler::createTexture(outW, outH);
                osg::ref_ptr<osgVerse::NISUpscaler> nis = new osgVerse::NISUpscaler(
                    (upscaling > 1) ? osgVerse::NISUpscaler::SCALER :
                                      osgVerse::NISUpscaler::SHARPEN);
                if (outputTexture.valid() && nis->initialize(inW, inH, outW, outH, 0.5f))
                {
                    nis->setInputTexture(inputTexture);
                    nis->setOutputTexture(outputTexture.get());

                    osgVerse::Pipeline::BufferDescriptions buffers;
                    buffers.push_back(osgVerse::Pipeline::BufferDescription(
                        "UpscaledBuffer", osgVerse::Pipeline::RGBA_INT8, outputTexture.get()));
                    osgVerse::Pipeline::Stage* nisStage =
                        p->addWorkStage("NISUpscaling", 1.0f, NULL, NULL, buffers);

                    // The stage itself draws nothing: its pre-draw callback dispatches the NIS
                    // compute shader, which writes the upscaled texture through an image binding.
                    // The quad of a work stage and the buffer clear are therefore both removed
                    osg::Camera* nisCamera = nisStage->camera.get();
                    nisCamera->removeChildren(0, nisCamera->getNumChildren());
                    nisCamera->setClearMask(0);
                    nisCamera->setPreDrawCallback(new osgVerse::NISDrawCallback(nis.get()));
                }
                else
                {
                    OSG_WARN << "[StandardPipeline] Failed to initialize NIS upscaling from "
                             << inW << "x" << inH << " to " << outW << "x" << outH << std::endl;
                }
            }
            else
                OSG_WARN << "[StandardPipeline] NIS upscaling needs a Texture2D color buffer."
                         << std::endl;
        }

        // Final stage (color grading)
        osgVerse::Pipeline::Stage* output = p->addDisplayStage("Final",
                spp.shaders.quadVS, spp.shaders.displayFS, osg::Vec4(0.0f, 0.0f, 1.0f, 1.0f));
        output->applyBuffer("ColorBuffer", 0, p);
        //output->applyBuffer(*antiAliasing, "AntiAliasedBuffer", "ColorBuffer", 0);
        output->applyBuffer(*gbuffer, "DepthBuffer", 1);
        output->applyUniform(new osg::Uniform("FogDistance", osg::Vec2(0.0f, 0.0f)));
        output->applyUniform(new osg::Uniform("FogColor", osg::Vec3(0.5f, 0.5f, 0.5f)));
        output->applyUniform(new osg::Uniform("ColorAttribute", osg::Vec3(1.0f, 1.0f, 1.0f)));
        output->applyUniform(new osg::Uniform("ColorBalance", osg::Vec3(0.0f, 0.0f, 0.0f)));  // [-1, 1]
        output->applyUniform(new osg::Uniform("ColorBalanceMode", (int)0));
        output->applyUniform(new osg::Uniform("VignetteRadius", 1.0f));
        output->applyUniform(new osg::Uniform("VignetteDarkness", 0.0f));

        // Post operations
        if (p->getContext())
        {
            osgViewer::GraphicsWindow* gw =
                dynamic_cast<osgViewer::GraphicsWindow*>(p->getContext());
#if !defined(VERSE_EMBEDDED_GLES2) && !defined(VERSE_EMBEDDED_GLES3)
            if (gw != NULL) gw->setSyncToVBlank(spp.enableVSync);
#endif
        }
        p->applyStagesToView(view, mainCam, spp.forwardMask);
        p->requireDepthBlit(gbuffer, true);

        // Forward-shading objects (drawn by the main camera with the forwardMask) can use the
        // same PBR lighting as the deferred pass: create a stateset with
        // p->createForwardStateSet(spp.shaders.forwardVS.get(), spp.shaders.forwardFS.get())
        // and feed it with lightModule->applyToStateSet(ss, mainCam, "LightParameterMap", 7),
        // which also binds the cluster buffers. See tests/forward_pbr_test.cpp for a working
        // example; this setup leaves the forward-masked nodes with their own shaders
        return true;
    }

    ////////////////// StandardPipelineViewer
    class SelectSceneHandler : public osgGA::GUIEventHandler
    {
    public:
        SelectSceneHandler(NodeSelector* sel, osg::Geode* tNode)
            : _selector(sel), _textGeode(tNode)
        {
            _condition.nodesToIgnore.insert(_selector->getAuxiliaryRoot());
            _condition.nodesToIgnore.insert(_textGeode.get());
        }

        virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter& aa)
        {
            osgViewer::View* view = static_cast<osgViewer::View*>(&aa);
            if (ea.getEventType() == osgGA::GUIEventAdapter::RELEASE &&
                (ea.getModKeyMask() & osgGA::GUIEventAdapter::MODKEY_CTRL))
            {
                IntersectionResult result = findNearestIntersection(
                    view->getCamera(), ea.getXnormalized(), ea.getYnormalized(), &_condition);
                if (!result.drawable) return false;

                osg::Object* selectedObj = NULL; _selector->clearAllSelectedNodes();
#if OSG_VERSION_LESS_OR_EQUAL(3, 4, 1)
                selectedObj = result.nodePath.back();
                _selector->addSelectedNode(result.nodePath.back());
#else
                selectedObj = result.drawable.get();
                _selector->addSelectedNode(result.drawable.get());
#endif

                osgText::Text* text = NULL;
                if (_textGeode->getNumDrawables() == 0)
                {
                    text = new osgText::Text;
                    text->setPosition(osg::Vec3(10.0f, 1060.0f, 0.0f));
                    text->setCharacterSize(20.0f, 1.0f);
                    text->setFont(MISC_DIR + "LXGWFasmartGothic.ttf");
                    _textGeode->addDrawable(text);
                }
                else
                    text = static_cast<osgText::Text*>(_textGeode->getDrawable(0));

                std::wstring t = osgVerse::StringAuxiliary::convertUTF8toUTF16(getNodePathID(*selectedObj, view->getSceneData()));
                text->setText((t.length() > 80) ? (L"..." + t.substr(t.length() - 80)).c_str() : t.c_str());
            }
            return false;
        }

    protected:
        osg::ref_ptr<NodeSelector> _selector;
        osg::observer_ptr<osg::Geode> _textGeode;
        IntersectionCondition _condition;
    };

    StandardPipelineViewer::StandardPipelineViewer(bool withSky, bool withSelector, bool withDebugShadow)
        : osgViewer::Viewer(), _withSky(withSky), _withSelector(withSelector)
    {
        _parameters = osgVerse::StandardPipelineParameters(SHADER_DIR, SKYBOX_DIR + "barcelona.hdr");
        _parameters.enablePostEffects = true; _parameters.enableAO = true;
        _parameters.debugShadowModule = withDebugShadow; _parameters.debugShadowCombination = withDebugShadow;
        _lightGeode = new osg::Geode; _textGeode = new osg::Geode; _root = new osg::Group;
    }

    StandardPipelineViewer::StandardPipelineViewer(const StandardPipelineParameters& spp,
                                                   bool withSky, bool withSelector)
        : osgViewer::Viewer(), _parameters(spp), _withSky(withSky), _withSelector(withSelector)
    { _lightGeode = new osg::Geode; _textGeode = new osg::Geode; _root = new osg::Group; }

    void StandardPipelineViewer::setSceneData(osg::Node* node)
    {
        if (!_root->containsNode(node)) _root->addChild(node);
        osgViewer::Viewer::setSceneData(_root.get()); _scene = node;
    }

    void StandardPipelineViewer::realize()
    {
        if (isRealized()) return;
        initialize(_parameters, _withSky, _withSelector);
        setMainLight(osg::Vec3(1.5f, 1.5f, 1.2f), osg::Vec3(0.02f, 0.1f, -1.0f));
        setThreadingModel(osgViewer::Viewer::SingleThreaded);
        osgViewer::Viewer::realize();
    }

    void StandardPipelineViewer::setMainLight(const osg::Vec3& color, const osg::Vec3& dir)
    {
        osg::ref_ptr<osgVerse::LightDrawable> light0 = new osgVerse::LightDrawable;
        light0->setColor(color); light0->setDirection(dir);
        light0->setDirectional(true);
        if (_lightGeode->getNumDrawables() > 0) _lightGeode->setDrawable(0, light0.get());
        else _lightGeode->addDrawable(light0.get());
        if (!_pipeline) return;

        osgVerse::LightModule* light = static_cast<osgVerse::LightModule*>(_pipeline->getModule("Light"));
        if (light) light->setMainLight(light0.get(), "Shadow");
    }

    osg::GraphicsOperation* StandardPipelineViewer::createRenderer(osg::Camera* camera)
    {
        if (_pipeline.valid()) return _pipeline->createRenderer(camera);
        else return osgViewer::Viewer::createRenderer(camera);
    }

    void StandardPipelineViewer::initialize(const StandardPipelineParameters& spp,
                                            bool withSky, bool withSelector)
    {
        _pipeline = new osgVerse::Pipeline;
#if true
        setupStandardPipeline(_pipeline.get(), this, spp);
#else
        std::ifstream ppConfig(SHADER_DIR "/standard_pipeline.json");
        _pipeline->load(ppConfig, &viewer);
#endif

        osgVerse::LightModule* light = static_cast<osgVerse::LightModule*>(_pipeline->getModule("Light"));
        if (light && _lightGeode->getNumDrawables() > 0)
            light->setMainLight(static_cast<LightDrawable*>(_lightGeode->getDrawable(0)), "Shadow");
        _root->addChild(_lightGeode.get());

        // The scene may have been set on the viewer after the pipeline was created
        osgVerse::ShadowModule* shadow = static_cast<osgVerse::ShadowModule*>(_pipeline->getModule("Shadow"));
        if (shadow && getSceneData()) shadow->setSceneDataNode(getSceneData());

        // Note: the sky box is drawn by a separate camera after the deferred stages, so it is
        // not part of the input of TAA. Its pixels would then be composited on top of the
        // resolved color without any temporal accumulation, while the objects in front of it
        // are still accumulated: the silhouette against the sky would keep flickering with
        // the projection jitter (especially against a bright sky). It is therefore skipped
        // when TAA is enabled, until a procedural sky rendered inside the pipeline is ready
        if (withSky && _pipeline->getDeferredCallback() &&
            _pipeline->getDeferredCallback()->isJitterEnabled())
        {
            withSky = false;
            OSG_NOTICE << "[StandardPipeline] Sky box is skipped because TAA is enabled."
                       << std::endl;
        }

        if (withSky)
        {
            osg::ref_ptr<osg::Camera> postCamera = SkyBox::createSkyCamera();
            _root->addChild(postCamera.get());

            osg::ref_ptr<SkyBox> skybox = new SkyBox(_pipeline.get());
            skybox->setSkyShaders(osgDB::readShaderFile(osg::Shader::VERTEX, SHADER_DIR + "skybox.vert.glsl"),
                osgDB::readShaderFile(osg::Shader::FRAGMENT, SHADER_DIR + "skybox.frag.glsl"));
            skybox->setEnvironmentMap(spp.skyboxMap.get(), false);
            Pipeline::setPipelineMask(*skybox, FORWARD_SCENE_MASK);
            postCamera->addChild(skybox.get());
        }

        if (withSelector)
        {
            osg::ref_ptr<osg::Camera> postCamera = new osg::Camera;
            postCamera->setClearMask(GL_DEPTH_BUFFER_BIT);
            postCamera->setRenderOrder(osg::Camera::POST_RENDER, 10000);
            postCamera->setComputeNearFarMode(osg::Camera::DO_NOT_COMPUTE_NEAR_FAR);
            _root->addChild(postCamera.get());

            osg::ref_ptr<osg::Camera> postCamera2 = createHUDCamera(NULL, 1920, 1080);
            postCamera2->addChild(_textGeode.get());
            _root->addChild(postCamera2.get());

            osg::ref_ptr<NodeSelector> selector = new NodeSelector;
            selector->setMainCamera(_pipeline->getForwardCamera());
            postCamera->addChild(selector->getAuxiliaryRoot());
            addEventHandler(new SelectSceneHandler(selector.get(), _textGeode.get()));
        }
    }
}

#undef VERT
#undef FRAG
#undef GEOM
