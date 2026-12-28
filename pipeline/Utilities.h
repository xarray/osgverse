#ifndef MANA_PP_UTILITIES_HPP
#define MANA_PP_UTILITIES_HPP

#ifndef VERSE_BOUNDINGBOX_TYPE
#   define VERSE_BOUNDINGBOX_TYPE osg::BoundingBoxd
#endif
#ifndef ONLY_CUDA_DEFINITIONS
#include <osg/Polytope>
#include <osg/BufferObject>
#include <osg/Geometry>
#include <osg/ShapeDrawable>
#include <osg/CullStack>
#include <osg/FrameBufferObject>
#include <osg/Texture1D>
#include <osg/Texture2D>
#include <osg/Texture2DArray>
#include <osg/Texture3D>
#include <osg/TextureCubeMap>
#include <osg/Camera>
#include <osgGA/GUIEventHandler>
#include "Global.h"
#include <functional>
#include <mutex>

struct SMikkTSpaceContext;
struct lay_context;
#endif

#include <osg/Texture2D>
#include <vector>
#ifdef VERSE_ENABLE_MTT
typedef struct MUctx_st* CUcontext;
typedef struct MUgraphicsResource_st* CUgraphicsResource;
#else
typedef struct CUctx_st* CUcontext;
typedef struct CUgraphicsResource_st* CUgraphicsResource;
#endif

#if defined(_WIN64) || defined(__LP64__)
typedef unsigned long long CUdeviceptr_v2;
#else
typedef unsigned int CUdeviceptr_v2;
#endif
typedef CUdeviceptr_v2 CUdeviceptr;

namespace osgViewer { class View; }

namespace osgVerse
{

    /** CUDA/MUSA related algorithms */
    struct CudaAlgorithm
    {
        static CUcontext initializeContext(int gpuID);
        static void deinitializeContext(CUcontext context);

        static bool radixSort(const std::vector<unsigned int>& inValues, const std::vector<unsigned int>& inIDs,
                              std::vector<unsigned int>& outIDs);

        /** Convert an OpenGL RGBA8 2D texture into a contiguous CUDA tensor buffer.
            The GL texture is registered with CUDA graphics interop, copied to a device
            buffer, and converted (resized / channel-reordered / normalized) by a device
            kernel. The returned pointer is allocated with cuMemAlloc and must be released
            with freeDeviceMemory(). outputType: 0 = unsigned char, 1 = float (normalized to [0, 1]).
            For float output, optional mean/std (3 values in model channel order) apply per-channel
            (x / 255 - mean) / std; flipY flips the source texture vertically (GL bottom-up to top-down). */
        static CUdeviceptr convertGLTextureToTensor(unsigned int textureId, int srcWidth, int srcHeight,
                                                   int channels, int dstWidth, int dstHeight,
                                                   bool nhwc, int outputType, bool asBGR,
                                                   size_t* outBytes = NULL,
                                                   const float* mean = NULL, const float* std = NULL,
                                                   bool flipY = false);
        static void freeDeviceMemory(CUdeviceptr ptr);

        class TextureResource : public osg::Referenced
        {
        public:
            TextureResource(osg::Texture* tex, int contextID, bool copyFromTexture);
            CUdeviceptr map(size_t& size, int contextID, bool copyFromTexture);
            void unmap(int contextID, bool copyToTexture);

            int getWidth() const { return (int)width; }
            int getHeight() const { return (int)height; }
            int getDataSize() const { return (int)dataSize; }
            GLenum getPixelFormat() const { return pixelFormat; }
            GLenum getDataType() const { return dataType; }

        protected:
            virtual ~TextureResource();

            osg::ref_ptr<osg::Texture> texture;
            CUgraphicsResource resource;
            GLuint pbo, width, height, dataSize;
            GLenum pixelFormat, dataType;
        };
    };

#ifndef ONLY_CUDA_DEFINITIONS
    class Pipeline;

    /** One capture point of a multi-shot agent run (--agent-shots). Several shots in the same
        process make A/B comparisons meaningful: only the keys differ, so the difference between
        two images can not come from a different process, cache or window state. */
    struct AgentShot
    {
        int frame;                      // frame index at which the keys are posted
        std::vector<int> keys;          // key codes pressed and released for this shot
        std::string name;               // optional file suffix, defaults to "shot<N>"
    };

    /** Parsed form of the agent options. Programs can inspect the values, override them and apply
        them later with applyAgentOptions(), which is also what configureViewerForAgent() does. */
    struct AgentOptions
    {
        bool enabled, keepOpen, record;
        int frames, fps, width, height, timeoutSeconds;
        double orbitDeg;
        bool hasEye;
        osg::Vec3 eye, center, up;
        std::string output, keys, report;
        std::vector<AgentShot> shots;

        AgentOptions();
    };

    /** Parse (and always consume) all --agent* options from the command line. Consuming them even
        when the mode stays disabled is what keeps them from leaking into
        osgDB::readNodeFiles() and being mistaken for file names. */
    extern AgentOptions parseAgentOptions(osg::ArgumentParser& arguments);

    /** Apply parsed options to a viewer: window size, initial view, snapshot callback, automation
        driver and optional orbit motion. Call it once before the rendering loop. Returns true if
        the agent mode is enabled. */
    extern bool applyAgentOptions(osgViewer::View* viewer, const AgentOptions& options);

    /** Configure a viewer for automated (AI agent) testing: parseAgentOptions() followed by
        applyAgentOptions(). It optionally sets the initial camera view, captures screenshot(s)
        after a number of frames, and quits automatically, so that an AI agent (or a script) is
        able to launch a case, look at a wanted view and inspect the output without any manual
        interaction. Returns true if the agent mode is enabled.

        Supported command line options:
        - --agent / --ai          : enable the agent automation mode
        - --agent-frames N        : frames to render before capturing (default 60)
        - --agent-output PREFIX   : output image prefix; files are written as PREFIX_<idx>.png
        - --agent-fps N           : capture frequency; 0 means capture every frame (default 0)
        - --agent-eye X Y Z       : eye position of the initial view
        - --agent-center X Y Z    : center (look-at) position of the initial view
        - --agent-up X Y Z        : up vector of the initial view (default 0 0 1)
        - --agent-size W H        : window size; applied on the first frame (the window does not
                                    exist before realize()) and the screenshots are viewport sized
        - --agent-keys "c,s"      : keys pressed right before capturing, to toggle features
        - --agent-keep            : do not quit after capturing (keep the window open)
        - --agent-shots "F[:K]"   : multi-shot A/B mode, ';' separated, e.g. "60:c;120:e";
                                    frame F posts the optional keys K, the image is written as
                                    PREFIX_<shot name>_<idx>.png; overrides --agent-frames
        - --agent-timeout SEC     : quit with a timeout (and exit code 2) after SEC seconds
        - --agent-report FILE     : write the run state as JSON (frames, images, exit reason)
        - --agent-record          : record every frame from frame 10 on (for delta analysis)
        - --agent-orbit DEG       : rotate the camera DEG degrees per frame between frames 30-130

        Programs should return getAgentExitCode() instead of 0 at the end of main(), so that a
        failed capture becomes a non-zero exit code for ctest and CI.
    */
    extern bool configureViewerForAgent(osg::ArgumentParser& arguments, osgViewer::View* viewer);

    /** State of the single agent run of this process, updated by the automation driver. */
    struct AgentRunState
    {
        bool enabled, captureRequested, captureDone, timedOut;
        int framesRendered, failedSnapshots;
        double seconds;
        std::string exitReason;                 // completed / timeout / no-capture / not-enabled
        std::vector<std::string> snapshotFiles;

        AgentRunState();
        bool succeeded() const;                 // captureDone && failedSnapshots == 0
    };
    extern AgentRunState& getAgentRunState();

    /** Exit code that main() should return, so that ctest/CI sees automation failures:
        0 = agent mode off or every snapshot written, 1 = capture/write failed or nothing was
        captured, 2 = timeout (--agent-timeout). */
    extern int getAgentExitCode();

    /** Write the run state as JSON, for CI logs and AI agents to read without parsing stdout.
        Returns false if the file can not be opened. */
    extern bool writeAgentReport(const std::string& file, const AgentRunState& state = getAgentRunState());

    /** Get unique node-path like name (e.g. rootName/childA/subChildB/0) */
    extern std::string getNodePathID(osg::Object& obj, osg::Node* root = NULL, char sep = '/');

    /** Get object from root node and path ID */
    extern osg::Object* getFromPathID(const std::string& id, osg::Object* root, char sep = '/');

    /** Create 2D noises. e.g. for SSAO use */
    extern osg::Texture* generateNoises2D(int numCols, int numRows);

    /** Create poisson noises. e.g. for PCF shadow use */
    extern osg::Texture* generatePoissonDiscDistribution(int numCols, int numRows = 1);

    /** Generate 1D transfer function texture for volume rendering
    *   Type = tinycolormap::ColormapType
    *     Parula = 0, Heat = 1, Jet = 2, Turbo = 3, Hot = 4, Gray = 5, Magma = 6, Inferno = 7,
    *     Plasma = 8, Viridis = 9, Cividis = 10, Github = 11, Cubehelix = 12, HSV = 13
    */
    extern osg::Image* generateTransferFunction(int type, int resolution = 64, int alpha = 255);

    /** Generate a heatmap image from a list of points, for overlay or debug visualization.
    *   points: x/y coordinates in [0, 1]; (0, 0) is the bottom-left corner of the image
    *   radius: stamp radius of each point in pixels, <= 0 to use the library default stamp
    *   type:   color scheme, same values as tinycolormap::ColormapType above
    *   alpha:  alpha of heated pixels; pixels without any point stay fully transparent
    */
    extern osg::Image* generateHeatmapImage(const std::vector<osg::Vec2>& points,
                                            int width, int height, int radius = 0,
                                            int type = 1, int alpha = 255);

    /** Simplified parameters of the lightmap baker */
    struct LightmapParameters
    {
        int hemisphereSize;           // resolution of each hemisphere rendering, power of two
        float zNear, zFar;            // min/max draw distance of the hemisphere rendering
        osg::Vec4 clearColor;         // background (sky) color of the hemisphere rendering
        int interpolationPasses;      // 0-8 hierarchical interpolation passes
        float interpolationThreshold; // error below which a lightmap pixel is interpolated
        float distanceModifier;       // height modifier of the rendered hemispheres
        int width, height;            // output lightmap size

        LightmapParameters();
    };

    /** Simplified wrapper of the lightmapper library (https://github.com/ands/lightmapper).
        Call setGeometry() once, then begin()/end() in a loop and render the scene with the
        returned camera until begin() returns false; createImage() gives the baked HDR lightmap.
        It requires a current desktop GL3 context, as the library uses GLSL 150, VAO and FBO.
    */
    class LightmapBaker : public osg::Referenced
    {
    public:
        LightmapBaker(const LightmapParameters& param = LightmapParameters());
        bool isValid() const;

        /** Set the triangle mesh to bake. normals can be NULL for flat surfaces, while a
            lightmap UV set (usually the second texture coordinate) is always required. */
        bool setGeometry(const osg::Vec3Array* positions, const osg::Vec3Array* normals,
                         const osg::Vec2Array* lightmapUVs,
                         const osg::DrawElements* indices = NULL);

        /** Begin one hemisphere rendering pass. Render the scene with viewMatrix/projMatrix
            into the current framebuffer after this returns true, then call end() */
        bool begin(int viewport[4], osg::Matrixf& viewMatrix, osg::Matrixf& projMatrix);
        void end();

        /** Progress of the current baking, in [0, 1] */
        float getProgress() const;

        /** Create an HDR (GL_RGB32F) image of the baked lightmap */
        osg::Image* createImage();

    protected:
        virtual ~LightmapBaker();
        struct Impl; Impl* _impl;
    };

    /** Guess GL context and GLSL versions */
    extern void guessOpenGLVersions(int& contextVersion, int& glslVersion);

    /** Create default unlit shader for GLCore/GLES use */
    extern osg::Program* createDefaultProgram(const std::string& texSamplerName, Pipeline* pipeline = NULL);

    /** Create default texture for untextured model */
    extern osg::Texture2D* createDefaultTexture(const osg::Vec4& color = osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f));

    /** Create default texture array for untextured model */
    extern osg::Texture2DArray* createDefaultTextureArray(
        const osg::Vec4& color = osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f), int layers = 1);

    /** Create 2D texture from an input image */
    extern osg::Texture2D* createTexture2D(osg::Image* img, osg::Texture::WrapMode m = osg::Texture::REPEAT);

    /** Apply a texture to a texture unit of a state set. The fixed-function texture enables
        (GL_TEXTURE_2D and its 1D/3D/cube/rectangle siblings) do not exist in a desktop GL core
        profile, nor in GLES and WebGL: setting them makes the driver report an invalid enum for
        every draw using the state set, so GL3/GLES builds bind the texture attribute without its
        mode (a shader samples the texture from its sampler uniform instead) */
    extern void applyTextureAttributeAndModes(osg::StateSet* ss, int unit, osg::Texture* tex,
                                              int values = osg::StateAttribute::ON);

    /** Replace every 8-bit index primitive set of a geometry with an equivalent 16-bit one.
        OSG builds many primitives with 8-bit indices (osg::createTexturedQuadGeometry() does), and
        WebGPU has no 8-bit index format: gles-on-webgpu widens such indices on the CPU after
        reading them back from the GPU, and each readback suspends the Emscripten/Asyncify frame
        that is drawing them. For a quad that is drawn every frame this round trip repeats forever,
        so carrying the same indices as 16-bit removes it. Returns true if anything was changed. */
    extern bool promoteIndicesTo16Bit(osg::Geometry* geom);

    /** Create a XOY quad, often for screen-rendering use */
    extern osg::Geode* createScreenQuad(const osg::Vec3& corner, float width, float height,
                                        const osg::Vec4& uvRange);

    /** Create a pre-render RTT camera for capturing sub-scene to image */
    extern osg::Camera* createRTTCamera(osg::Camera::BufferComponent buffer, osg::Image* image,
                                        osg::Node* child, osg::GraphicsContext* gc = NULL);

    /** Create a pre-render RTT camera, which may contain a quad for deferred use */
    extern osg::Camera* createRTTCamera(osg::Camera::BufferComponent buffer, osg::Texture* tex,
                                        osg::GraphicsContext* gc, bool screenSpaced);

    /** Create a list of RTT cameras to render a cubemap */
    extern osg::Group* createRTTCube(osg::Camera::BufferComponent buffer, osg::TextureCubeMap* tex,
                                     osg::Node* child, osg::GraphicsContext* gc = NULL);

    /** Create a post-render HUD camera, for displaying UI in (0,0,-1) - (w,h,1) range */
    extern osg::Camera* createHUDCamera(osg::GraphicsContext* gc, int w, int h);

    /** Create a post-render HUD camera, which may contain a quad for display use */
    extern osg::Camera* createHUDCamera(osg::GraphicsContext* gc, int w, int h, const osg::Vec3& quadPt,
                                        float quadW, float quadH, const osg::Vec4& texcoord,
                                        bool screenSpaced = true, bool clearColor = true);

    /** Get the resolution of the default display / desktop, used for full-screen initialization */
    extern void obtainScreenResolution(unsigned int& w, unsigned int& h);

    /** Align the camera (usually RTT) to a bounding box to capture one of its face exactly */
    extern void alignCameraToBox(osg::Camera* camera, const VERSE_BOUNDINGBOX_TYPE& bb, int resW, int resH,
                                 osg::TextureCubeMap::Face face = osg::TextureCubeMap::POSITIVE_Z);

    /** A camera view orbiting around a model, used by orbit-based analysis and rendering */
    struct OrbitView
    {
        osg::Vec3 eye, center, up;
        osg::Matrix view, proj;
        float azimuth, elevation;  // in degrees
    };

    /** Create camera views orbiting around a bounding sphere, the Z axis is taken as world up.
        Every generated view frames the whole model (the eye direction is pointing to the center).
        @param stepDegrees angular step of both directions, must be > 0 (default 30)
        @param horizontalStart/horizontalRange azimuth start angle and range (default 0 / 360)
        @param verticalStart/verticalRange elevation start angle and range (default -90 / 180);
               e.g. use (0, 90) to skip the bottom of a ground-standing building model
        @param fov vertical field of view in degrees, aspect = width / height
        @param distanceScale distance multiplier, values > 1 add margin around the model
        @return generated views; a full 360 degrees range does not repeat the start angle, and
                the top/bottom pole directions are generated only once */
    extern std::vector<OrbitView> createOrbitViews(const osg::BoundingSphere& bs, float stepDegrees = 30.0f,
                                                   float horizontalStart = 0.0f, float horizontalRange = 360.0f,
                                                   float verticalStart = -90.0f, float verticalRange = 180.0f,
                                                   float fov = 60.0f, float aspect = 1.0f,
                                                   float distanceScale = 1.05f);

    /** Create heightmap from given scene graph */
    extern osg::HeightField* createHeightField(osg::Node* node, int resX, int resY, osg::View* viewer = NULL);

    /** Create snapshot from given scene graph, may work as texture part of createHeightField() */
    extern osg::Image* createSnapshot(osg::Node* node, int resX, int resY, osg::View* viewer = NULL);

    /** Create image from given stateset/shaders */
    extern osg::Image* createShadingResult(osg::StateSet& ss, int resX, int resY, osg::View* viewer = NULL);

    /** Create image from given 2D point and attributes */
    extern osg::Image* createInterpolatedMap(const std::vector<osg::Vec2>& points, const std::vector<osg::Vec4>& values,
                                             int resX, int resY, int valueComponents, bool toInt8 = false, osg::View* viewer = NULL);

    /** The screen snapshot capture */
    class ScreenSnapshotCallback : public CameraDrawCallback
    {
    public:
        ScreenSnapshotCallback(bool c = true, int fps = 25);
        virtual void operator()(const osg::Camera& camera) const;
        void flush(const std::string& prefix);

        /** Files written by the last flush() calls, and how many images failed to be written.
            Automation uses them to decide whether a run really produced its screenshots. */
        const std::vector<std::string>& getWrittenFiles() const { return _writtenFiles; }
        int getFailedCount() const { return _failedCount; }
        void clearFileHistory() { _writtenFiles.clear(); _failedCount = 0; }

        void setCapturing(bool c) { _capturing = c; if (!c) _count = 0; }
        bool getCapturing() const { return _capturing; }

        void setCaptureFrequency(int fps) { _interval = (fps > 0) ? (1000 / fps) : 0.0; }
        int getCaptureFrequency() const { return (int)(_interval > 0.0 ? (1000.0 / _interval) : 0); }

        void setFilePrefix(const std::string& f) { _filePrefix = f; }
        const std::string& getFilePrefix() const { return _filePrefix; }

        osg::Image* getImage() { return _image.get(); }
        const osg::Image* getImage() const { return _image.get(); }

    protected:
        std::map<std::string, osg::ref_ptr<osg::Image>> _outputList;
        osg::ref_ptr<osg::Image> _image;
        std::string _filePrefix;
        std::vector<std::string> _writtenFiles;
        int _failedCount;
        mutable osg::Timer_t _lastTime; mutable int _count;
        double _interval; bool _capturing;
    };

    /** The tangent/binormal computing visitor.
        It only collects visitable geometries during the traversal, and generates the tangent
        arrays for them in parallel when flush() is called (which also happens in the destructor,
        so "TangentSpaceVisitor tsv; scene->accept(tsv);" keeps working as before).
        Non-indexed geometries ("triangle soup", which is common for CAD/BIM exports) are handled
        with a much faster O(N) per-face algorithm; other geometries still use MikkTSpace. */
    class TangentSpaceVisitor : public osg::NodeVisitor
    {
    public:
        TangentSpaceVisitor(const float angularThreshold = 180.0f);
        virtual ~TangentSpaceVisitor();
        virtual void apply(osg::Geode& node);
        virtual void apply(osg::Geometry& geometry);

        /** Generate tangent arrays for all collected geometries in parallel;
            calling it more than once is safe as it does nothing after the first time */
        void flush();

        /** Set the number of worker threads; <= 0 means using all hardware threads */
        void setNumThreads(int num) { _numThreads = num; }
        int getNumThreads() const { return _numThreads; }

    protected:
        std::vector<osg::ref_ptr<osg::Geometry>> _geometries;
        float _angularThreshold; int _numThreads;
    };

    /** The normal-map & specular-map generator */
    class NormalMapGenerator : public osg::NodeVisitor
    {
    public:
        NormalMapGenerator(double nStrength = 2.0, double spScale = 0.2,
                           double spContrast = 1.0, bool nInvert = false);
        void setTextureUnits(int n, int sp) { _normalMapUnit = n; _specMapUnit = sp; }
        void setCacheFolder(const std::string& folder) { _cacheFolder = folder; }

        virtual void apply(osg::Node& node);
        virtual void apply(osg::Geode& node);
        virtual void apply(osg::Drawable& geometry);
        void apply(osg::StateSet& ss);

    protected:
        std::string _cacheFolder;
        double _nStrength, _spScale, _spContrast;
        int _normalMapUnit, _specMapUnit;
        bool _nInvert;
    };

    /** The node visitor needs view/projection matrix inputs and can traverse only active nodes */
    class ActiveNodeVisitor : public osg::NodeVisitor, public osg::CullStack
    {
    public:
        ActiveNodeVisitor() : osg::NodeVisitor(TRAVERSE_ACTIVE_CHILDREN) {}
        virtual osg::CullStack* asCullStack() { return this; }
        virtual const osg::CullStack* asCullStack() const { return this; }

        virtual osg::Vec3 getEyePoint() const { return getEyeLocal(); }
        virtual osg::Vec3 getViewPoint() const { return getViewPointLocal(); }
        virtual float getDistanceToEyePoint(const osg::Vec3& pos, bool useLODScale) const;
        virtual float getDistanceFromEyePoint(const osg::Vec3& pos, bool useLODScale) const;
        virtual float getDistanceToViewPoint(const osg::Vec3& pos, bool useLODScale) const;

        void setViewParameters(const osg::Matrix& modelView, const osg::Matrix& projection, osg::Viewport* vp,
                               int refFrame = (int)osg::Camera::RELATIVE_RF,
                               int refOrder = (int)osg::Camera::POST_MULTIPLY, bool toReset = true);
        virtual void apply(osg::Camera& node);
    };

    /** The frustum geometry which is used by shadow computation */
    struct Frustum
    {
        typedef std::pair<osg::Vec3d, osg::Vec3d> AABB;
        osg::Vec3d corners[8];
        osg::Vec3d centerNearPlane, centerFarPlane;
        osg::Vec3d center, frustumDir;

        /** Create frustum polytope from given MVP matrices, may change near/far if needed */
        void create(const osg::Matrix& modelview, const osg::Matrix& proj,
                    double preferredNear = -1.0, double preferredFar = -1.0);

        /** Compute minimum light-space bounding box from given frustum and some reference points.
            Result in light-space can be used for setting shadow camera pojection matrix */
        AABB createShadowBound(const std::vector<osg::Vec3d>& refPoints, const osg::Matrix& worldToLocal);
    };

    /** The precomputed atmosphere scattering and global ocean data creator */
    struct EarthAtmosphereOcean
    {
        std::map<std::string, osg::ref_ptr<osg::Uniform>> commonUniforms;
        std::map<std::string, osg::ref_ptr<osg::Uniform>> oceanUniforms;
        osg::ref_ptr<osg::Texture> transmittance, irradiance, inscatter, glare;
        osg::Matrix oceanFromLocal; osg::Vec3d oceanOffset;
        osg::Vec4 oceanLambdaAndHeight;  // lambdaMin, lambdaMax, heightMean, heightMax
        double oceanMinZ, oceanPixelScale; int oceanWaveCount, oceanGridResolution;

        EarthAtmosphereOcean()
        {
            oceanLambdaAndHeight.set(0.02f, 30.0f, 0.0f, 0.4f);
            oceanMinZ = 20000.0; oceanPixelScale = 0.5;
            oceanWaveCount = 60; oceanGridResolution = 8;
        }

        /** Apply stateset to earth globe to render it with scattering and fog effects */
        void applyToGlobe(osg::StateSet* ss, osg::Texture* baseTex, osg::Texture* oceanMaskTex,
                          osg::Texture* extraTex, osg::Shader* vs, osg::Shader* fs, Pipeline* ref = NULL);

        /** Apply stateset to post-process ocean quad to render waves and colors */
        void applyToOcean(osg::StateSet* ss, osg::Texture* postMaskTex, osg::Texture* waveTex,
                          osg::Shader* vs, osg::Shader* fs, Pipeline* ref = NULL);

        /** Apply stateset to post-process atmosphere quad to render sky effects */
        void applyToAtmosphere(osg::StateSet* ss, osg::Texture* postSceneTex,
                               osg::Shader* vs, osg::Shader* fs, Pipeline* ref = NULL);

        /** Set shared textures and uniforms to stateset, and apply shaders as well */
        osg::Program* apply(osg::StateSet* ss, osg::Shader* vs, osg::Shader* fs,
                            unsigned int startTexUnit, Pipeline* refPipeline = NULL);

        /** Update uniforms according to scene camera */
        void update(osg::Camera* camera);
        void updateOcean(osg::Camera* camera);

        /** Create public textures and uniforms (no shaders) */
        bool create(const std::string& transmit, const std::string& irradiance,
                    const std::string& glare, const std::string& inscatter);
        bool create(osg::Texture* transmit, osg::Texture* irradiance,
                    osg::Texture* glare, osg::Texture* inscatter);

        /** Create ocean mesh and wave texture */
        osg::Geometry* createOceanGrid(int width, int height);
        osg::Texture* createOceanWaves(float& seaRoughness);

        /** Helper functions to load raw floating texture data */
        static osg::Texture* rawFloatingTexture2D(unsigned char* data, int w, int h, bool rgb);
        static osg::Texture* rawFloatingTexture3D(unsigned char* data, int w, int h, int d, bool rgb);
    };
#define GLOBE_ATTRIBUTE_INDEX 5

    /** Quick event handler for convenience */
    class QuickEventHandler : public osgGA::GUIEventHandler
    {
    public:
        typedef std::function<bool(const osgGA::GUIEventAdapter&, osgGA::GUIActionAdapter&)> HandleCallback;
        typedef std::function<void(int, int)> MouseCallback;
        typedef std::function<void (int)> KeyCallback;

        virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter& aa);
        void setHandleCallback(HandleCallback cb) { _handleCallback = cb; }

        void addMouseDownCallback(int btn, MouseCallback cb) { _pushCallbacks[btn] = cb; }
        void addMouseUpCallback(int btn, MouseCallback cb) { _clickCallbacks[btn] = cb; }
        void addDoubleClickCallback(int btn, MouseCallback cb) { _dbClickCallbacks[btn] = cb; }

        void addKeyDownCallback(int key, KeyCallback cb) { _keyCallbacks0[key] = cb; }
        void addKeyUpCallback(int key, KeyCallback cb) { _keyCallbacks1[key] = cb; }

        void addKeyDownCallback(int* keys, int num, KeyCallback cb)
        { for (int i = 0; i < num; ++i) _keyCallbacks0[keys[i]] = cb; }
        void addKeyUpCallback(int* keys, int num, KeyCallback cb)
        { for (int i = 0; i < num; ++i) _keyCallbacks1[keys[i]] = cb; }

    protected:
        std::map<int, MouseCallback> _pushCallbacks, _clickCallbacks, _dbClickCallbacks;
        std::map<int, KeyCallback> _keyCallbacks0, _keyCallbacks1;
        HandleCallback _handleCallback;
    };

    /** Quick thread processor for convenience */
    class QuickThread : public OpenThreads::Thread
    {
    public:
        typedef std::function<void()> ThreadCallback;
        void setPreProcessor(ThreadCallback cb) { _preprocessor = cb; }
        void setProcessor(ThreadCallback cb) { _runner = cb; }
        void setPostProcessor(ThreadCallback cb) { _postprocessor = cb; }

        virtual int cancel()
        { _running = false; return OpenThreads::Thread::cancel(); }

        virtual void quit()
        { cancel(); while (isRunning()) YieldCurrentThread(); join(); }

        virtual void run()
        {
            _running = true;
            if (_preprocessor) _preprocessor();
            while (_running)
            {
                if (_runner) _runner();
                OpenThreads::Thread::YieldCurrentThread();
            }
            if (_postprocessor) _postprocessor();
        }

    protected:
        ThreadCallback _preprocessor, _runner, _postprocessor;
        bool _running;
    };

    /** Colorized LOG handler that can help display shader information */
    class ConsoleHandler : public osg::NotifyHandler
    {
    public:
        ConsoleHandler(bool showStack = false);
        virtual void notifyLevel0(osg::NotifySeverity severity, const std::string& message);
        virtual void notifyLevel1(osg::NotifySeverity severity, const std::string& message);
        virtual void notifyLevel2(osg::NotifySeverity severity, const std::string& message);
        virtual void notifyLevel3(osg::NotifySeverity severity, const std::string& message) {}

        void setShowStackTrace(bool b) { _showStackTrace = b; }
        bool getShowStackTrace() const { return _showStackTrace; }

        typedef std::function<std::string(GLenum, const std::string&, const std::string&)> ShaderLogCallback;
        typedef std::function<std::string(const std::string&, const std::string&)> ProgramLogCallback;

        void setShaderLogCallback(ShaderLogCallback cb) { _shaderCallback = cb; }
        void setProgramLogCallback(ProgramLogCallback cb) { _programCallback = cb; }

    protected:
        virtual void notify(osg::NotifySeverity severity, const char* message);
        std::string convertInformation(const std::string& msg);
        std::string getDateTimeTick();

        ShaderLogCallback _shaderCallback;
        ProgramLogCallback _programCallback;
        void* _handle; bool _showStackTrace;
    };

    /** Handle IME events under Windows */
#ifdef VERSE_WINDOWS
    class TextInputMethodManager : public osg::Referenced
    {
    public:
        static TextInputMethodManager* instance();
        static void disable(osg::GraphicsContext* gc);
        virtual void bind(osg::GraphicsContext* gc) = 0;
        virtual void unbind() = 0;
        virtual void updateNotifier() = 0;
        virtual void setFocus(bool b) = 0;
    };
#endif

    class DisableBoundingBoxCallback : public osg::Drawable::ComputeBoundingBoxCallback
    {
    public:
        virtual osg::BoundingBox computeBound(const osg::Drawable&) const
        { return osg::BoundingBox(); }
    };

    class DisableDrawableCallback : public osg::Drawable::CullCallback
    {
    public:
        virtual bool cull(osg::NodeVisitor*, osg::Drawable* drawable, osg::State*) const
        { return true; }
    };

    class DisableNodeCallback : public osg::NodeCallback
    {
    public:
        virtual void operator()(osg::Node* node, osg::NodeVisitor* nv)
        { /*traverse(node, nv);*/ }
    };

    /** Texture copying handler */
    class TextureCopier : public osg::Referenced
    {
    public:
        static TextureCopier* instance();
        bool operator()(osg::Texture2D& srcTexture, osg::FrameBufferObject* srcFBO,
                        osg::Texture2D& dstTexture, osg::State* state) const;
        virtual bool operator()(osg::Texture2D& srcTexture, osg::FrameBufferObject* srcFBO,
                                int srcX, int srcY, int srcW, int srcH,
                                osg::Texture2D& dstTexture, int dstX, int dstY, osg::State* state) const;
        virtual bool operator()(unsigned int srcTexture, unsigned int srcFBO, int srcX, int srcY, int srcW, int srcH,
                                unsigned int dstTexture, int dstX, int dstY, osg::State* state) const;

        struct CopyRegion
        {
            int srcX, srcY, srcWidth, srcHeight;
            int dstX, dstY, dstWidth, dstHeight;
        };
        static CopyRegion calculateCenteredCopyRegion(int srcW, int srcH, int dstW, int dstH);

    protected:
        TextureCopier() : _glCopyImageSubDataPtr(NULL), _initialized(false) {}
        virtual ~TextureCopier() {}

        mutable std::map<unsigned int, unsigned int> _texToFboMap;
        mutable void* _glCopyImageSubDataPtr;
        mutable bool _initialized;
    };

    /** Compute SSIM (structural similarity index measure) of two input image list */
    struct SSIM
    {
        struct Result
        {
            std::vector<float> ssim_map;
            int width, height; float ssim;  // [0, 1]
            Result() : width(0), height(0), ssim(-1.0f) {}
        };

        static Result compute(const osg::Image& img0, const osg::Image& img1,
                              float C1 = 0.0001f, float C2 = 0.0009f, int winSize = 11, float sigma = 1.5f);
    };

    /** Some string-related helper functions and algorithms */
    struct StringAuxiliary
    {
        /** Convert from string like #ff00ff to a color */
        static osg::Vec4 hexColorToRGB(const std::string& hexColor, bool withAlpha = false);

        /** Split a string into parts */
        static void split(const std::string& src, std::vector<std::string>& slist, char sep, bool ignoreEmpty = true);

        /** Split a string into parts by any character in separators (quote aware) */
        static void split(const std::string& src, std::vector<std::string>& slist,
                          const std::string& separators, bool ignoreEmpty = true);

        /** Check whether a string starts with the given prefix */
        static bool startsWith(const std::string& str, const std::string& prefix,
                               bool ignoreCase = false);

        /** Check whether a string ends with the given suffix */
        static bool endsWith(const std::string& str, const std::string& suffix,
                             bool ignoreCase = false);

        /** Match a string against a wildcard pattern: '*' matches any sequence,
            '?' matches a single character. e.g. wildcardMatch("a.json", "*.json") == true */
        static bool wildcardMatch(const std::string& str, const std::string& pattern,
                                  bool ignoreCase = false);

        /** Trim leading and trailing spaces of a string */
        static std::string trim(const std::string& str);

        /** Convert input file path to native format (with native path separators) */
        static std::string convertNativePath(const std::string& inputPath);

        /** Cross-platform version of osgDB::convertUTF16toUTF8() */
        static std::string convertUTF16toUTF8(const wchar_t* source, unsigned sourceLength);

        /** Cross-platform version of osgDB::convertUTF8toUTF16() */
        static std::wstring convertUTF8toUTF16(const char* source, unsigned sourceLength);

        /** Cross-platform version of osgDB::convertUTF8toUTF16() */
        static std::string convertUTF16toUTF8(const std::wstring& s){return convertUTF16toUTF8(s.c_str(), s.length());}

        /** Cross-platform version of osgDB::convertUTF8toUTF16() */
        static std::wstring convertUTF8toUTF16(const std::string& s){return convertUTF8toUTF16(s.c_str(), s.length());}
    };

    /** Get hash value of any binary data for comparing and sharing scene objects */
    struct Hash
    {
        /** Start a hash computation stream */
        static void* startStream();

        /** Add new data to the computation stream */
        static bool addToStream(void* s, const char* data, unsigned int size);

        /** Get hash result of the stream and finish it or not */
        static unsigned long long getStream(void* s, bool toFinish);

        /** Get hash of some input data directly */
        static unsigned long long get(const char* data, unsigned int size);

        /** Get hash of an image object */
        static unsigned long long getImage(osg::Image& image);

        /** Get hash of a buffer object */
        static unsigned long long getBuffer(osg::BufferData& buffer);

        /** Get hash of a shader object (type and source/binary are included) */
        static unsigned long long getShader(osg::Shader& shader);

        /** Get hash of a texture object (state parameters and images are included;
            includeImageData=false gives a cheap layout hash with file names/metadata) */
        static unsigned long long getTexture(osg::Texture& texture, bool includeImageData = true);
    };
#endif

}

#ifdef OSG_LIBRARY_STATIC
#   define USE_OSG_PLUGINS_ONLY() \
    USE_OSGPLUGIN(glsl) \
    USE_OSGPLUGIN(trans) \
    USE_OSGPLUGIN(rot) \
    USE_OSGPLUGIN(scale) \
    USE_OSGPLUGIN(osg) \
    USE_OSGPLUGIN(osg2) \
    USE_OSGPLUGIN(rgb) \
    USE_OSGPLUGIN(bmp) \
    USE_DOTOSGWRAPPER_LIBRARY(osg) \
    USE_SERIALIZER_WRAPPER_LIBRARY(osg) \
    USE_SERIALIZER_WRAPPER_LIBRARY(osgSim) \
    USE_SERIALIZER_WRAPPER_LIBRARY(osgTerrain) \
    USE_SERIALIZER_WRAPPER_LIBRARY(osgText)
// Note: plugins depending on external libraries should be called manually
//  USE_OSGPLUGIN(jpg)
//  USE_OSGPLUGIN(png)
//  USE_OSGPLUGIN(freetype)
#   if defined(VERSE_WASM) || defined(VERSE_NO_NATIVE_WINDOW)
#       define USE_OSG_PLUGINS() USE_OSG_PLUGINS_ONLY()
#   else
#       define USE_OSG_PLUGINS() \
            USE_OSG_PLUGINS_ONLY() \
            USE_GRAPHICSWINDOW()
#   endif
#else
#   define USE_OSG_PLUGINS()
#endif

#ifdef VERSE_STATIC_BUILD
#   ifdef VERSE_SUPPORT_CPP17
#       define USE_VERSE_USD_PLUGIN() USE_OSGPLUGIN(verse_usd)
#   else
#       define USE_VERSE_USD_PLUGIN()
#   endif
#   define USE_VERSE_PLUGINS() \
    USE_OSGPLUGIN(verse_3dgs) \
    USE_OSGPLUGIN(verse_ept) \
    USE_OSGPLUGIN(verse_fbx) \
    USE_OSGPLUGIN(verse_gltf) \
    USE_VERSE_USD_PLUGIN() \
    USE_OSGPLUGIN(verse_mesh) \
    USE_OSGPLUGIN(verse_leveldb) \
    USE_OSGPLUGIN(verse_mbtiles) \
    USE_OSGPLUGIN(verse_tiles) \
    USE_OSGPLUGIN(verse_terrain) \
    USE_OSGPLUGIN(verse_tms) \
    USE_OSGPLUGIN(verse_raster) \
    USE_OSGPLUGIN(verse_mvt) \
    USE_OSGPLUGIN(verse_shp) \
    USE_OSGPLUGIN(verse_geojson) \
    USE_OSGPLUGIN(verse_image) \
    USE_OSGPLUGIN(verse_ktx) \
    USE_OSGPLUGIN(verse_lottie) \
    USE_OSGPLUGIN(verse_exr) \
    USE_OSGPLUGIN(verse_video) \
    USE_OSGPLUGIN(verse_web) \
    USE_OSGPLUGIN(verse_ros) \
    USE_OSGPLUGIN(verse_iot) \
    USE_OSGPLUGIN(pbrlayout)
// Note: plugins depending on external libraries should be called manually
//  USE_OSGPLUGIN(verse_webp)
//  USE_OSGPLUGIN(verse_ms)
//  USE_OSGPLUGIN(verse_vdb)
#else
#   define USE_VERSE_PLUGINS()
#endif

#endif
