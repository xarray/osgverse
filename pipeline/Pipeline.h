#ifndef MANA_PP_PIPELINE_HPP
#define MANA_PP_PIPELINE_HPP

#include <osg/Vec2s>
#include <osg/ImageSequence>
#include <osg/Depth>
#include <osg/FrameBufferObject>
#include <osg/Program>
#include <osg/Texture2D>
#include <osg/Group>
#include <osg/Geode>
#include <osgViewer/Viewer>
#include <string>
#include <cstdlib>
#include "DeferredCallback.h"

/** Pipeline mask range:
    - Deferred attributes: Bit 24-32
    - Shadow & misc:       Bit 16-31
    - User reserved:       Bit 8-15
    - Forward reserved:    Bit 0-7
*/
#define DEFERRED_SCENE_MASK   0xff000000
#define FORWARD_SCENE_MASK    0x000000ff
#define SHADOW_CASTER_MASK    0x00100000
#define CUSTOM_INPUT_MASK     0x00010000

#ifndef GL_HALF_FLOAT
    #define GL_HALF_FLOAT                     0x140B
#endif

#ifndef GL_HALF_FLOAT_OES
    #define GL_HALF_FLOAT_OES                 0x8D61
#endif

#ifndef GL_MAX_TEXTURE_BUFFER_SIZE
    #define GL_MAX_TEXTURE_BUFFER_SIZE        0x8C2B
#endif

#ifndef GL_ARB_texture_rg
    #define GL_RG                             0x8227
    #define GL_R8                             0x8229
    #define GL_R16                            0x822A
    #define GL_RG8                            0x822B
    #define GL_RG16                           0x822C
    #define GL_R16F                           0x822D
    #define GL_R32F                           0x822E
    #define GL_RG16F                          0x822F
    #define GL_RG32F                          0x8230
#endif

namespace osgVerse
{
    class LightModule;
    class ShadowModule;
    class DecalModule;
    class UserInputModule;
    class VirtualShadowModule;
    class ScriptableProgram;
    class RenderCallbackXR;
    class ExposureController;
    class NISUpscalerModule;
    class VRSImageModule;

    /** Texture buffer objects (samplerBuffer) are core since desktop GL 3.1 / GLSL 1.40 and
        GLES 3.1, and are what LightModule uploads the light parameter table and the light cluster
        index / offset buffers with by default. The decision is taken from the runtime GL & GLSL
        versions (see Pipeline::getContextTargetVersion() / getGlslTargetVersion()), not from the
        build configuration: a compatibility profile context on a modern driver reports a version
        which supports them, and a GLES2/WebGL1 context does not. Applications can still force
        the plain Texture2D path with LightModule::setUseTextureBuffer(false). A backend that
        reports a modern version but cannot represent buffer textures at all (the WebGPU flavour
        of GLES: WGSL has no samplerBuffer) has to set g_disableTextureBuffer before creating the
        Pipeline, which makes both ShaderLibrary (no VERSE_LIGHT_BUFFER define) and LightModule
        choose the Texture2D light table. */
    extern bool g_disableTextureBuffer;
    
    /** OpenGL version data for graphics hardware adpation.
        OpenGL Version: GLSL Version
        - 2.0: #version 110
        - 2.1: #version 120
        - 3.0: #version 130    // use in/out instead of attribute/varying, supports 'int'
        - 3.1: #version 140
        - 3.2: #version 150    // use generic 'texture()'
        - 3.3: #version 330    // use layout qualifiers
        - 4.0: #version 400...
        - ES 2.0: #version 100 es
        - ES 3.0: #version 300 es
    */
    struct GLVersionData : public osg::Referenced
    {
        std::map<std::string, int> capabilities;
        std::vector<std::string> extensions;
        std::string version, renderer;
        int glVersion, glslVersion;
        bool glslSupported, fboSupported;
        bool drawBuffersSupported, depthStencilSupported;
        bool vrsSupported;       // GL_NV_shading_rate_image (NVIDIA Turing+ desktop GL)
        bool meshShaderSupported;// GL_NV_mesh_shader (NVIDIA Turing+ desktop GL 4.5)

        GLVersionData() : glVersion(0), glslVersion(0), glslSupported(false), fboSupported(false),
                          drawBuffersSupported(false), depthStencilSupported(false),
                          vrsSupported(false), meshShaderSupported(false) {}
        void copy(GLVersionData* data);  // copy from another version checker

        /** Lightweight capability-only score in [0, 100]. No rendering benchmark is run; the
            value is derived from the GL limits already queried at startup. It is calibrated
            against the hardware table in README.md and maps to four tiers:
              >= 90  high     : Viewer with all effects at 60 fps, path tracing at ~30 fps
              >= 75  good     : Viewer with all effects at 30 fps, path tracing barely usable
              >= 60  minimum  : Viewer only with degraded effects, path tracing unlikely
              <  60  low      : degraded effects mandatory, possibly below 5 fps
            Frame rates also depend on the scene and the driver, so the tiers are guidance,
            not a guarantee. */
        int score() const;
        int performanceTier() const;  // 3: >=90, 2: >=75, 1: >=60, 0: <60
        static const char* performanceTierName(int tier);
    };

    inline bool isTextureBufferSupported(int glVersion, int glslVersion)
    { return !g_disableTextureBuffer && (glVersion >= 310 && glslVersion >= 140); }

    /** Clustered light culling is available with the TBO path, and with a plain Texture2D
        fallback on GLES3 / desktop GLSL 3.00+ contexts that cannot bind samplerBuffer
        (WebGPU). Keep this in sync with ShaderLibrary's VERSE_LIGHT_CLUSTER define and
        LightCluster::setUseTextureBuffer(). */
    inline bool isLightClusterSupported(int glVersion, int glslVersion)
    { return isTextureBufferSupported(glVersion, glslVersion) ||
             (glVersion >= 300 && glslVersion >= 300); }

    /** Module to be used in pipeline */
    class RenderingModuleBase : public osg::NodeCallback
    {
    public:
        virtual LightModule* asLightModule() { return NULL; }
        virtual ShadowModule* asShadowModule() { return NULL; }
        virtual DecalModule* asDecalModule() { return NULL; }
        virtual UserInputModule* asUserInputModule() { return NULL; }
        virtual VirtualShadowModule* asVirtualShadowModule() { return NULL; }
        virtual NISUpscalerModule* asNISUpscalerModule() { return NULL; }
        virtual VRSImageModule* asVRSImageModule() { return NULL; }
    };

    /** Effect pipeline using a list of slave cameras, without invading main scene graph
        Some uniforms will be set automatically for internal stages:
        - sampler2d DiffuseMap: diffuse/albedo RGB texture of input scene
        - sampler2d NormalMap: tangent-space normal texture of input scene
        - sampler2d SpecularMap: specular RGB texture of input scene
        - sampler2d ShininessMap: occlusion/roughness/metallic (RGB) texture of input scene
        - sampler2d AmbientMap: ambient texture of input scene (FIXME: NOT USED)
        - sampler2d EmissiveMap: emissive RGB texture of input scene
        - sampler2d ReflectionMap: reflection RGB texture of input scene
        - mat4 <StageName>Matrices: matrices of specified input stage for rebuilding vertex attributes
                                    Including: world-to-view, view-to-world, view-to-proj, proj-to-view
        - vec2 NearFarPlanes: calculated near/far values of entire scene
        - vec2 InvScreenResolution: (1.0 / view-width, 1.0 / view-height)

        Vertex attribute mapping suggestions:
        - osg_Vertex: 0
        - osg_BoneWeight (Custom): 1
        - osg_Normal: 2
        - osg_Color: 3
        - osg_SecondaryColor: 4
        - osg_FogCoord: 5
        - osg_Tangent (Custom): 6
        - osg_Binormal (Custom): 7
        - osg_MultiTexCoord0 - osg_MultiTexCoord7: 8-15
    */
    class Pipeline : public osg::Referenced
    {
    public:
        enum BufferType
        {
            RGB_INT8 = 0/*24bit*/, RGB_INT5/*16bit*/, RGB_INT10/*32bit*/,
            RGB_FLOAT16/*48bit*/, RGB_FLOAT32/*96bit*/, SRGB_INT8/*24bit*/,
            RGBA_INT8/*32bit*/, RGBA_INT5_1/*16bit*/, RGBA_INT10_2/*32bit*/,
            RGBA_FLOAT16/*64bit*/, RGBA_FLOAT32/*128bit*/, SRGBA_INT8/*24bit*/,
            R_INT8/*8bit*/, R_FLOAT16/*16bit*/, R_FLOAT32/*32bit*/,
            RG_INT8/*16bit*/, RG_FLOAT16/*32bit*/, RG_FLOAT32/*64bit*/,
            DEPTH16/*16bit*/, DEPTH24_STENCIL8/*32bit*/, DEPTH32/*32bit*/,
            DEPTH32_STENCIL8/*32bit*/
        };

        enum InputFlag
        {
            NO_DEFAULT_TEXTURES  = 0x0010,
            USE_COVERAGE_SAMPLES = 0x0020,
            COVERAGE_SAMPLES_2X  = 0x0022,  // low 4 bits hold the wanted sample number
            COVERAGE_SAMPLES_4X  = 0x0024,
            COVERAGE_SAMPLES_8X  = 0x0028,
            COVERAGE_SAMPLES_16X = 0x0060   // 16 can't be stored in the low 4 bits, use 0x0040
        };
        
        struct Stage : public osg::Referenced
        {
            std::map<std::string, osg::observer_ptr<osg::Texture>> outputs;
            std::map<std::string, osg::observer_ptr<osg::Uniform>> uniforms;
            osg::observer_ptr<RenderingModuleBase> parentModule;
            osg::ref_ptr<osgVerse::DeferredRenderCallback::RttGeometryRunner> runner;
            osg::ref_ptr<osg::Camera> camera; std::string name;
            osg::Matrix projectionOffset, viewOffset;
            osg::Vec2d depthPartition;  // x: 0=none, 1=front, 2=back; y: global near
            bool inputStage, deferred, overridedPrograms, jitterProjection;

            void applyBuffer(Stage& s, const std::string& buffer, int unit,
                             osg::Texture::WrapMode wp = (osg::Texture::WrapMode)0);
            void applyBuffer(Stage& s, const std::string& buffer, const std::string& name, int unit,
                             osg::Texture::WrapMode wp = (osg::Texture::WrapMode)0);
            void applyBuffer(const std::string& name, int unit, Pipeline* p,
                             int stageID = -1, const std::string& buffer = "",
                             osg::Texture::WrapMode wp = (osg::Texture::WrapMode)0);

            void applyUniform(osg::Uniform* u);
            void applyTexture(osg::Texture* tex, const std::string& buffer, int u);
            void applyDefaultTexture(const osg::Vec4& color, const std::string& buffer, int u);

            ScriptableProgram* getProgram();
            const ScriptableProgram* getProgram() const;

            osg::StateSet* getOrCreateStateSet()
            { return deferred ? runner->geometry->getOrCreateStateSet() : camera->getOrCreateStateSet(); }

            osg::StateSet::UniformList getUniforms() const;
            osg::Uniform* getUniform(const std::string& name) const;
            osg::Texture* getTexture(const std::string& name) const;
            osg::Texture* getBufferTexture(osg::Camera::BufferComponent bc);

            osg::Texture* getBufferTexture(const std::string& name)
            { return (outputs.find(name) != outputs.end()) ? outputs[name].get() : NULL; }

            Stage() : name("Undefined"), inputStage(false), deferred(false), overridedPrograms(false),
                      jitterProjection(false) {}
            Stage(const Stage& s)
                : outputs(s.outputs), uniforms(s.uniforms), runner(s.runner),
                  camera(s.camera), name(s.name), depthPartition(s.depthPartition),
                  inputStage(s.inputStage), deferred(s.deferred), overridedPrograms(s.overridedPrograms),
                  jitterProjection(s.jitterProjection) {}
        };

        Pipeline(int glContextVer = 100, int glslVer = 120);
        static osg::GraphicsContext* createGraphicsContext(int w, int h, const std::string& glContext,
                                                           osg::GraphicsContext* shared = NULL, int flags = 0);

        /** Create RTT texture of specific buffer type */
        static osg::Texture* createTexture(BufferType type, int w, int h, int glVer = 0);
        static void setTextureBuffer(osg::Texture* tex, BufferType type, int glVer = 0);

        /** Add necessaray definitions for each Pipeline related shader
            See ShaderLibrary::createShaderDefinitions() for details */
        static void createShaderDefinitions(osg::Shader* s, int glVer, int glslVer,
                                            const std::vector<std::string>& defs = std::vector<std::string>());
        void createShaderDefinitionsFromPipeline(
            osg::Shader* s, const std::vector<std::string>& defs = std::vector<std::string>());

        /** Set pipeline mask of scene graph nodes */
        static void setPipelineMask(osg::Object& node, unsigned int mask,
                                    unsigned int flags = osg::StateAttribute::ON);
        static unsigned int getPipelineMask(osg::Object& node);
        static unsigned int getPipelineMaskFlags(osg::Object& node);

        /** EXT_mesh_gpu_instancing support, disabled by default as it takes 3 vertex attribute
            slots. This state is per-pipeline: the host syncs it from osgVerse::InstancingData
            (declared in readerwriter/Utilities.h: set flag and slots before loading models)
            and passes the enabled state to the pipeline during setup, while model readers and
            plugins query InstancingData::get() before any Pipeline instance exists. The slots
            are allocated right after the aliased arrays of the compact attribute layout, so
            they never conflict with the built-in ones (13/14/15 with the standard 8 texcoord
            units) */
        void setInstancingEnabled(bool b);
        bool isInstancingEnabled() const;
        int getInstancingAttributeSlot(int index) const;  // 0=translation, 1=rotation, 2=scale

        void addStage(Stage* s) { _stages.push_back(s); }
        void removeStage(unsigned int index) { _stages.erase(_stages.begin() + index); }

        unsigned int getNumStages() const { return _stages.size(); }
        Stage* getStage(unsigned int index) { return _stages[index].get(); }
        Stage* getStage(const std::string& name);

        Stage* getStage(osg::Camera* camera);
        const Stage* getStage(osg::Camera* camera) const;

        /** Start adding pipeline stages after this function */
        void startStages(int w, int h, osg::GraphicsContext* gc = NULL);

        /** Finish all pipeline stages in this function. It will automatically add
            a forward pass for normal scene object rendering */
        void applyStagesToView(osgViewer::View* view, osg::Camera* mainCam, unsigned int defForwardMask);
        
        /** Convenient method to finish pipeline stages */
        void applyStagesToView(osgViewer::View* view, unsigned int forwardMask)
        { applyStagesToView(view, view->getCamera(), forwardMask); }

        /** Remove all stages and reset the viewer to default (clear all slaves) */
        void clearStagesFromView(osgViewer::View* view, osg::Camera* mainCam = NULL);

        /** Apply initial attributes (single-pass stereo geometry shader) for VR mode */
        bool updateStageForStereoVR(Stage* s, osg::Shader* geomShader, bool useClip);

        /** Apply HMD matrices from RenderCallbackXR and begin new XR frame for VR mode */
        bool updateMatricesForStereoVR(Stage* s, RenderCallbackXR* callbackXR, osg::Matrix& view, osg::Matrix& proj,
                                       double presetZnear = 0.0, double presetZfar = 0.0);

        /** Require depth buffer of specific stage to blit to default forward pass */
        void requireDepthBlit(Stage* s, bool addToList)
        { _deferredCallback->requireDepthBlit(s->camera, addToList); }

        /** Use it in a cusom osgViewer::View class! */
        osg::GraphicsOperation* createRenderer(osg::Camera* camera);

        /** The buffer description */
        struct BufferDescription
        {
            osg::Texture* bufferToShare;
            std::string bufferName; BufferType type;

            BufferDescription() : bufferToShare(NULL), type(RGBA_INT8) {}
            BufferDescription(const std::string& s, BufferType t, osg::Texture* tex = NULL)
                : bufferToShare(tex), bufferName(s), type(t) {}
        };
        typedef std::vector<BufferDescription> BufferDescriptions;

        /** Add input stage which uses main scene graph for initial shading and rendering-to-texture */
        Stage* addInputStage(const std::string& n, unsigned int cullMask, int flags,
                             osg::Shader* vs, osg::Shader* fs, int buffers, ...);
        Stage* addInputStage(const std::string& n, unsigned int cullMask, int flags,
                             osg::Shader* vs, osg::Shader* fs, const BufferDescriptions& buffers);

        /** Add textures and use an internal screen-sized buffer for shading */
        Stage* addWorkStage(const std::string& n, float sizeScale,
                            osg::Shader* vs, osg::Shader* fs, int buffers, ...);
        Stage* addWorkStage(const std::string& n, float sizeScale,
                            osg::Shader* vs, osg::Shader* fs, const BufferDescriptions& buffers);

        /** Similar to WorkStage, but will use DeferredRenderCallback::Runner instead of a camera
            Note: it doesn't support <name>ProjectionToWorld which helps rebuild world vertex */
        Stage* addDeferredStage(const std::string& n, float sizeScale, bool runOnce,
                                osg::Shader* vs, osg::Shader* fs, int buffers, ...);
        Stage* addDeferredStage(const std::string& n, float sizeScale, bool runOnce,
                                osg::Shader* vs, osg::Shader* fs, const BufferDescriptions& buffers);

        /** Display shading results on a screen-sized quad */
        Stage* addDisplayStage(const std::string& n, osg::Shader* vs, osg::Shader* fs,
                               const osg::Vec4& screenGeom);

        /** Make deferred stage active/inactive (one-time stage will re-run only once) */
        void activateDeferredStage(const std::string& n, bool active);

        osgVerse::DeferredRenderCallback* getDeferredCallback() { return _deferredCallback.get(); }
        const osgVerse::DeferredRenderCallback* getDeferredCallback() const { return _deferredCallback.get(); }

        /** Invalidate the history of the temporal anti-aliasing pass for one frame, so that it
            is resolved from the current frame only. The application should call it whenever the
            content of the scene changes while the camera stays still, as the pipeline can not
            detect such a case by itself: switching to another scene, loading or removing a
            model, resetting the view... Camera cuts (manipulator jumps), skipped frames, window
            resizing and the very first frame are detected automatically. It does nothing if
            temporal anti-aliasing is not enabled */
        void resetTAAHistory();

        osg::GraphicsContext* getContext() { return _stageContext.get(); }
        const osg::GraphicsContext* getContext() const { return _stageContext.get(); }

        osg::Camera* getForwardCamera() { return _forwardCamera.get(); }
        const osg::Camera* getForwardCamera() const { return _forwardCamera.get(); }

        osg::Uniform* getInvScreenResolution() { return _invScreenResolution.get(); }
        osg::Vec2s getStageSize() const { return _stageSize; }

        /** Scale factor applied to every intermediate stage buffer (1.0 by default): a value
            below 1 makes the pipeline render at a lower resolution, which is what a final
            upscaling pass needs (see StandardPipelineParameters::upscaling). Set it before the
            stages are created; the display stage is always full-sized */
        void setRenderScale(float scale) { _renderScale = (scale > 0.0f) ? scale : 1.0f; }
        float getRenderScale() const { return _renderScale; }

        void setVersionData(GLVersionData* d);
        GLVersionData* getVersionData() { return _glVersionData.get(); }
        int getContextTargetVersion() const { return _glContextVersion; }
        int getGlslTargetVersion() const { return _glslTargetVersion; }
        int getGlCurrentVersion() const { return _glVersion; }

        /** Eye adaptation controller of the standard pipeline (NULL if the pipeline was created
            without post effects, or without using setupStandardPipeline()) */
        void setExposureController(ExposureController* c);
        ExposureController* getExposureController() { return _exposureController.get(); }
        const ExposureController* getExposureController() const { return _exposureController.get(); }

        /** Check if a camera is created by this pipeline (stage or forward) */
        bool isValidCamera(osg::Camera* cam) const
        { return getStage(cam) != NULL || (_forwardCamera == cam); }

        /** Add user modules to this pipeline */
        void addModule(const std::string& n, RenderingModuleBase* cb) { _modules[n] = cb; }
        void removeModule(RenderingModuleBase* cb);
        RenderingModuleBase* getModule(const std::string& n) { return _modules[n].get(); }
        const std::map<std::string, osg::ref_ptr<RenderingModuleBase>>& getModules() const { return _modules; }

        /** Create forward shading stateset which can make use of PBR and lighting functonalities */
        osg::StateSet* createForwardStateSet(osg::Shader* vs, osg::Shader* fs);

        /** Load pipeline preset from stream */
        bool load(std::istream& in, osgViewer::View* view,
                  osg::Camera* mainCam = NULL, bool asEmbedded = false);

    protected:
        void applyDefaultStageData(Stage& s, const std::string& name, osg::Shader* vs, osg::Shader* fs);
        int applyDefaultInputStateSet(osg::StateSet& ss, bool applyDefTextures, bool blendOff);
        int getNumNonDepthBuffers(const BufferDescriptions& buffers);
        
        std::vector<osg::ref_ptr<Stage>> _stages;
        std::map<std::string, osg::ref_ptr<RenderingModuleBase>> _modules;
        osg::ref_ptr<osgVerse::DeferredRenderCallback> _deferredCallback;
        osg::ref_ptr<osg::GraphicsContext> _stageContext;
        osg::ref_ptr<osg::Depth> _deferredDepth;
        osg::ref_ptr<osg::Uniform> _invScreenResolution;
        osg::ref_ptr<GLVersionData> _glVersionData;
        osg::ref_ptr<ExposureController> _exposureController;
        osg::observer_ptr<osg::Camera> _forwardCamera;
        osg::Vec2s _stageSize;
        float _renderScale;
        int _glContextVersion, _glVersion, _glslTargetVersion;
        // Set to false by pipelines that present their own image (e.g. PipelinePathTracing):
        // applyStagesToView() then skips installing the deferred callback, the depth blit
        // camera and the near/far clamp callback on the compatibility forward pass
        bool _deferredMachineryEnabled;
        bool _instancingEnabled;
        int _instancingSlots[3];  // 0=translation, 1=rotation, 2=scale
    };

    /** Eye adaptation (auto exposure) controller of the standard pipeline. The adaptation itself
        runs on the GPU: a pair of 1x1 stages (see the "EyeAdaptation0/1" stages which
        setupStandardPipeline creates, and std_exposure_adaptation.frag.glsl) ping-pong the state
        of the adaptation, one of them reading the state which the other one wrote during the
        previous frame. This controller only drives them from the CPU side, once per frame: it
        uploads the frame delta time and the tuning values, swaps which stage of the pair is
        active, and points the tone mapping stage to the exposure of the frame. Nothing is ever
        read back from the GPU, so there is neither a synchronization point nor a stall here.

        Everything is tunable at runtime: target middle gray (key value), manual compensation in
        stops (EV), the adaptation speeds used when the exposure has to increase or decrease, and
        the exposure limits. Note it is declared after Pipeline because it names Pipeline::Stage */
    class ExposureController : public osg::Camera::DrawCallback
    {
    public:
        /** - stage0, stage1: the two 1x1 stages which hold the adaptation state. Their output
                              buffers hold the exposure encoded in log2 space, see the shader
            - tonemapping: the stage which has to sample the exposure of the current frame */
        ExposureController(Pipeline::Stage* stage0, Pipeline::Stage* stage1,
                           Pipeline::Stage* tonemapping);

        /** Target middle gray of the adapted image: exposure = keyValue / averageLuminance */
        void setKeyValue(float k) { _keyValue = k; }
        float getKeyValue() const { return _keyValue; }

        /** Manual exposure compensation, in stops (EV), can be changed at any time */
        void setCompensation(float stops) { _compensation = stops; }
        float getCompensation() const { return _compensation; }

        /** Speeds, in 1/second, of the exponential approach used when the exposure has to
            increase (the image is too dark) or to decrease (the image is too bright) */
        void setAdaptationSpeeds(float increase, float decrease)
        { _speedIncrease = increase; _speedDecrease = decrease; }

        /** Limits of the exposure, to avoid extreme values on unusual frames */
        void setExposureLimits(float mn, float mx) { _minExposure = mn; _maxExposure = mx; }
        float getMinExposure() const { return _minExposure; }
        float getMaxExposure() const { return _maxExposure; }

        /** The 1x1 buffer which holds the exposure adapted by the last frame, encoded over the
            log2 range documented in std_exposure_adaptation.frag.glsl. Sample it (in a HUD or a
            debug pass for instance) to display the exposure: as the whole adaptation runs on the
            GPU, there is no CPU side value to read here */
        osg::Texture* getExposureBuffer() const;

        /** An extra state set (typically of the forward-pass camera) which samples the current
            exposure buffer at a fixed unit: as the adaptation buffers ping-pong every frame,
            the binding has to be updated per frame exactly like the tonemapping stage one */
        void setForwardStateSet(osg::StateSet* ss, int unit) { _forwardSS = ss; _forwardUnit = unit; }

        /** Turn the forward-pass exposure mapping on/off at runtime: the adaptation only runs
            while the deferred chain is alive, so an application that switches it off (many_lights
           _test render modes for instance) must also switch the forward tonemapping off,
            otherwise the forward pass reads a stale exposure and outputs a blown-out image */
        void setForwardExposureEnabled(bool on);

        /** The forward-pass camera, recorded by applyStagesToView() so the exposure mapping can
            be toggled at runtime (see setForwardExposureEnabled) */
        void setForwardCamera(osg::Camera* cam) { _forwardCam = cam; }

        virtual void operator()(osg::RenderInfo& renderInfo) const;

    protected:
        /** The two stages of the ping-pong pair, and the stage which samples their result */
        osg::observer_ptr<Pipeline::Stage> _stages[2];
        osg::observer_ptr<Pipeline::Stage> _tonemapping;
        osg::observer_ptr<osg::StateSet> _forwardSS; int _forwardUnit;
        osg::observer_ptr<osg::Camera> _forwardCam;
        float _keyValue, _compensation, _speedIncrease, _speedDecrease;
        float _minExposure, _maxExposure;
        mutable double _lastTime; mutable unsigned int _frames;
        mutable int _active;
    };

    /** Standard pipeline parameters */
    struct StandardPipelineParameters
    {
        enum UserInputOccasion
        {
            BEFORE_DEFERRED_PASSES,  // After GBuffer, will be affected by PBR lighting
            BEFORE_POSTEFFECTS,      // After shadow composition, will have light reflections
            BEFORE_FINAL_STAGE       // After post-effects, before final display pass
        };

        enum UserInputType
        {
            DEFAULT_INPUT,
            DEPTH_PARTITION_FRONT,
            DEPTH_PARTITION_BACK
        };

        /** User input stage information */
        struct UserInputStageData
        {
            std::string stageName;
            unsigned int mask;
            UserInputType type;

            UserInputStageData() : mask(0), type(DEFAULT_INPUT) { stageName = "Forward"; }
            UserInputStageData(const std::string& n, unsigned int m,
                               UserInputType t = DEFAULT_INPUT) : stageName(n), mask(m), type(t) {}
        };

        /** Shader configuations */
        struct ShaderParameters
        {
            osg::ref_ptr<osg::Shader> gbufferVS, gbufferGS, shadowCastVS, shadowCastGS;
            osg::ref_ptr<osg::Shader> gbufferFS, shadowCastFS, ssaoFS, ssaoBlurFS;
            osg::ref_ptr<osg::Shader> ssgiFS, ssgiBlurFS;
            osg::ref_ptr<osg::Shader> pbrLightingFS, shadowCombineFS, shadowDebugCombineFS;
            osg::ref_ptr<osg::Shader> downsampleFS, luminanceFS, brightnessFS, brightnessCombineFS, bloomFS;
            osg::ref_ptr<osg::Shader> exposureAdaptationFS;
            osg::ref_ptr<osg::Shader> tonemappingFS, antiAliasingFS, taaFS, displayFS, quadFS;
            osg::ref_ptr<osg::Shader> skyboxFS;
            osg::ref_ptr<osg::Shader> brdfLutFS, envPrefilterFS, irrConvolutionFS;
            osg::ref_ptr<osg::Shader> forwardVS, forwardFS, quadVS;
        };

        typedef std::vector<UserInputStageData> UserInputStageList;
        std::map<UserInputOccasion, UserInputStageList> userInputs;
        ShaderParameters shaders;

        osg::ref_ptr<osg::ImageSequence> skyboxIBL;
        osg::ref_ptr<osg::Texture2D> skyboxMap;
        unsigned int originWidth, originHeight, deferredMask, forwardMask;
        unsigned int shadowCastMask, shadowNumber, shadowResolution, shadowTechnique, coverageSamples;
        /** Receiver-side bias of the shadow lookup, forwarded to ShadowModule::setShadowBias().
            All three values are multiples of one shadow-map texel, so they stay valid when
            shadowResolution, shadowNumber or the scene size change:
            - shadowConstantBias: bias applied everywhere, in shadow-map texels
            - shadowSlopeScale: extra bias per unit of depth slope (grazing surfaces)
            - shadowNormalOffsetScale: offset of the lookup position along the receiver normal
            All three default to 0 (the plain hard comparison). Enable them only when one shadow
            texel is small in world space, otherwise the bias removes valid shadows */
        float shadowConstantBias, shadowSlopeScale, shadowNormalOffsetScale;
        /** Receiver-plane depth bias, forwarded to ShadowModule::setReceiverPlaneBias(). The
            light-space depth of the receiver is projected onto its surface plane at every
            filter tap, removing the acne of grazing surfaces without the peter-panning of a
            single large constant bias:
            - shadowPlaneFixedBias: constant part, in the units of the compared depth; sized
              to the depth quantization of the shadow map storage
            - shadowPlaneBiasClamp: limit of the per-texel plane bias, in multiples of one
              texel's depth delta
            Both default to (5e-4, 10.0), which enables the effect; (0, 0) disables it */
        float shadowPlaneFixedBias, shadowPlaneBiasClamp;
        /** Separable box-blur kernel size (in texels) applied to VSM and EVSM shadow maps
            before the combine shader reads them. 0 (default) leaves the original unblurred
            cast output in place; values < 3 do the same. For values >= 3, a pair of full-screen
            horizontal/vertical blur stages is added per cascade, which is what the original
            implementation was missing (the hard comparison on unblurred moments is too noisy
            for VSM/EVSM to look right). The other techniques (PCF variants, ESM) ignore this
            value: ESM because the cast output is non-linear in depth, PCF variants because
            they already have their own fixed kernels. The value is the blur *radius* in
            world units (not in shadow-map texels); the module converts it to a per-cascade
            texel radius at draw time, so a single number stays meaningful across shadow
            resolutions. Forwarded to ShadowModule::setShadowFilterSize() */
        float shadowFilterSize;
        /** VSM / ESM / EVSM shape parameters, forwarded to ShadowModule::setShadowESMExponents().
            Only the values relevant to the active technique are read by the GPU; defaults
            (0.0008, 0.33, 15.0, 0.33, 15.0) reproduce the hardcoded constants of the
            original cast and combine shaders:
            - shadowVSMEpsilon: minimum variance floor of ChebyshevUpperBound() for VSM/EVSM
            - shadowESMOverDarkening: multiplier on the ESM receiver-side exp() result
            - shadowESMDepthScale: depth multiplier in the ESM exp() call
            - shadowEVSMPositiveExponent / shadowEVSMNegativeExponent: warp depth scales for
              EVSM, capped at ~5.54 on half-float shadow maps */
        float shadowVSMEpsilon, shadowESMOverDarkening, shadowESMDepthScale,
              shadowEVSMPositiveExponent, shadowEVSMNegativeExponent;
        /** Limit the shadow distance in world units in front of the camera, forwarded to
            LightModule::setShadowMaxDistance(). Casters and receivers farther than it are left
            unshadowed, which is what a scene with a camera far plane far wider than the
            interesting area needs (a city on a globe, for instance). A negative value lets the
            shadow module derive the range from the scene bounds instead */
        double shadowMaxDistance;
        /** Screen-space contact shadows, forwarded to ShadowModule::setContactShadow().
            contactShadowLength is in world units and 0 (the default) leaves the effect off: it
            has to be sized to the details the shadow map misses, which depends on the scene */
        float contactShadowLength, contactShadowStrength;
        double depthPartitionNearValue;
        bool withEmbeddedViewer, debugShadowModule, debugShadowCombination, enableVSync, enableMRT;
        bool enableAO, enablePostEffects, enableUserInput, enableDepthPartition, enableVR, enable3DGS;
        /** EXT_mesh_gpu_instancing, forwarded to Pipeline::setInstancingEnabled() when the
            standard pipeline is set up. Readers decide whether to create the per-instance arrays
            when a model is read, so applications that load their scene before calling
            setupStandardPipeline() should create osgVerse::InstancingData at startup
            (instance()->setFlag(osgVerse::Instancing_Pipeline)) and pass the same state in here */
        bool enableInstancing;
        /** Sub-pixel projection jitter of the TAA (--taa-jitter): smoother geometric edges, but
            the 3x3 neighborhood clamp of the resolve shimmers on 1-texel texture detail (brick
            joints, cloth weave), so it is off by default (see PipelineStandard.cpp) */
        bool taaJitter;
        /** Screen-space global illumination (std_ssgi.frag.glsl): a stochastic screen-space
            sampling of the hemisphere which produces the one-bounce diffuse radiance and the
            coverage of the hemisphere the trace resolved. The tone mapping combines it with the
            IBL diffuse fallback as "GI + (1 - coverage) * IBL" (see std_tonemapping.frag.glsl).
            It is created after the shadow combining stage, whose shadowed direct lighting is the
            radiance the GI rays pick up. Ignored on the GLES2 builds and together with
            debugShadowCombination (their combined buffer does not hold the real radiance) */
        bool enableGI;
        /** Temporal anti-aliasing (opt-in, disabled by default). It needs the jittered
            projection & history buffer of the G-Buffer; an explicit enable request is not
            downgraded automatically on low-performance devices */
        bool enableTAA;
        /** Bloom (brightness extraction -> downsampled chain -> combine). It is independent of
            the eye adaptation below: turning the bloom off keeps the auto exposure alive, and
            the tone mapping simply receives a black bloom buffer */
        bool enableBloom;
        /** Eye adaptation (auto exposure) and its luminance metering chain. When it is disabled
            the tone mapping receives a fixed neutral exposure and the image is displayed as-is
            (no bloom is assumed here either way: the two features are controlled separately) */
        bool enableExposure;
        /** Draw the sky as a full-screen stage inside the deferred pipeline (using skyboxMap
            and skyboxFS), so that it takes part in bloom, tone mapping and TAA instead of
            being painted by a sky box camera after the deferred stages */
        bool useDeferredSky;
        /** NVIDIA Image Scaling (NIS), applied as the last pass before the final display stage.
            The value is the upscaling factor: 0 (default) adds no pass, 1 keeps the render
            resolution (sharpening only), 2 renders the whole pipeline at half resolution and
            upscales it back. It needs a desktop OpenGL 4.3+ context (compute shaders) and the
            post effects (tone mapping) stages; it is ignored on the GLES/WebGL builds or
            without them */
        int upscaling;
        /** Variable Rate Shading (GL_NV_shading_rate_image) module. When enabled,
            setupStandardPipeline() creates a VRSImageModule attached to the GBuffer and
            forward cameras: the user supplies an R8UI shading rate image (one palette index
            per 16x16 tile) via vrsRateImage, or leaves it NULL to get a default foveated
            image. It is a no-op when the extension is absent (AMD/Intel/Mesa/GLES/WebGL) */
        bool enableVRS;
        /** User-supplied R8UI shading rate image (GL_R8UI / GL_RED_INTEGER / GL_UNSIGNED_BYTE),
            sized ceil(stageWidth / texelWidth) x ceil(stageHeight / texelHeight). Each byte
            indexes the palette configured on VRSImageModule (0=none, 1=1x1, 2=2x2, 3=4x4) */
        osg::ref_ptr<osg::Image> vrsRateImage;
        /** Virtual shadow map (VSM) component. When enabled, setupStandardPipeline() creates a
            VirtualShadowModule next to the cascade ShadowModule: it rasterises the pages of a
            world-anchored page table and the per-light loop of the PBR lighting shader samples
            them. The cascade ShadowModule is kept (opt-in VSM never replaces it) and the
            "Shadowing" combine stage skips its cascade lookup while VSM is active. It needs
            samplerBuffer / sampler2DArray (desktop GL3 / GLES3.1); the GLES2/WebGL1 builds
            ignore it and keep the cascade path */
        bool enableVirtualShadowMap;

        StandardPipelineParameters();
        StandardPipelineParameters(const std::string& shaderDir, const std::string& skyboxFile);
        void addUserInputStage(const std::string& name, unsigned int mask,
                               UserInputOccasion occasion, UserInputType t = DEFAULT_INPUT);
        void applyUserInputStages(osg::Camera* mainCam, Pipeline* pipeline, UserInputOccasion occ,
                                  bool sameStage, osg::Texture* colorBuffer, osg::Texture* depthBuffer) const;
    };

    /** Create standard pipeline */
    extern bool setupStandardPipeline(Pipeline* p, osgViewer::View* view,
                                      const StandardPipelineParameters& spp);
    extern bool setupStandardPipelineEx(Pipeline* p, osgViewer::View* view, osg::Camera* mainCam,
                                        const StandardPipelineParameters& spp);

    /** Setup a OpenGL version tester and save the result to user-data of the pipeline */
    extern GLVersionData* queryOpenGLVersion(Pipeline* p, bool asEmbedded,
                                             osg::GraphicsContext* embeddedGC = NULL);

    /** Create a quick PBR+deferred pipeline viewer */
    class StandardPipelineViewer : public osgViewer::Viewer
    {
    public:
        StandardPipelineViewer(bool withSky = true, bool withSelector = true, bool withDebugShadow = false);
        StandardPipelineViewer(const StandardPipelineParameters& spp,
                               bool withSky = true, bool withSelector = true);

        void setMainLight(const osg::Vec3& color, const osg::Vec3& dir);
        osg::Geode* getLightRoot() { return _lightGeode.get(); }
        StandardPipelineParameters& getParameters() { return _parameters; }
        Pipeline* getPipeline() { return _pipeline.get(); }

        virtual void setSceneData(osg::Node* node);
        virtual void realize();

    protected:
        virtual osg::GraphicsOperation* createRenderer(osg::Camera* camera);
        void initialize(const StandardPipelineParameters& spp, bool withSky, bool withSelector);

        osg::ref_ptr<Pipeline> _pipeline;
        osg::ref_ptr<osg::Group> _root;
        osg::ref_ptr<osg::Geode> _lightGeode, _textGeode;
        osg::observer_ptr<osg::Node> _scene;
        StandardPipelineParameters _parameters;
        bool _withSky, _withSelector;
    };

    /** Realize operation for viewer to check OpenGL states before rendering */
    class RealizeOperation : public osg::Operation
    {
    public:
        RealizeOperation(bool checkGL = true) { if (checkGL) _glVersionData = new GLVersionData; }
        GLVersionData* getVersionData() { return _glVersionData.get(); }
        virtual void operator()(osg::Object* object);

    protected:
        osg::ref_ptr<GLVersionData> _glVersionData;
    };
}

#endif
