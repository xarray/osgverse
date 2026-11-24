#ifndef MANA_PP_PIPELINE_PATH_TRACING_HPP
#define MANA_PP_PIPELINE_PATH_TRACING_HPP

#include "Pipeline.h"
#include "PathTracingMaterial.h"
#include <osg/TextureBuffer>
#include <osg/Texture2D>
#include <osg/MatrixTransform>

namespace osgVerse
{
    /** An independent path-tracing pipeline: it renders the given scene with a progressive
        GPU path tracer (see assets/shaders/pathtrace.frag.glsl) and displays the result on
        a full-screen stage, without touching the main scene graph at all.

        Scene data is extracted once from a NodeVisitor (world transforms baked into the
        vertices, PathTracingMaterial / osg::Material parameters collected), built into a
        single BVH (the embedded RadeonRays split-BVH of osgVerseDependency) and uploaded
        as RGBA32F texture buffers. Every frame two chained work stages trace one sample
        per pixel each and accumulate; the display stage averages, tone-maps and shows the
        result. The accumulation resets automatically when the camera moves or the scene
        changes (markSceneDirty()).

        Diffuse textures (osg::Texture2D attached to a Stateset, e.g. loaded from GLTF)
        and TEXCOORD_0 UVs are supported: all images are packed into one RGBA8 atlas by
        the CPU extractor and sampled by the trace shader with repeat wrapping.

        Usage:
            osgVerse::PipelinePathTracing* pt = new osgVerse::PipelinePathTracing(cxtVer, glslVer);
            pt->setScene(sceneRoot);
            pt->setSunLight(...); pt->setSkyColor(...);
            pt->setup(&viewer, w, h, gc);   // viewer must be realized
            sceneRoot->setNodeMask(0);      // hide it from the raster forward pass (see below)
            viewer.run();

        The pipeline itself NEVER modifies the scene graph: all stages are slave cameras
        rendering full-screen quads. Since the compatibility forward pass would still
        rasterize the scene over the path-traced image, the caller should hide the scene
        from the raster cull traversals (e.g. setNodeMask(0) on the root, which does not
        affect the CPU-side extractor thanks to setNodeMaskOverride(~0u)), or hand the
        pipeline a separate, invisible copy of the scene graph. See pathtrace_test.cpp.

        Requires a GL 3.3+ (compatibility or core) context with texture buffers; setup()
        returns false with a notice when the machine cannot provide that. */
    class PipelinePathTracing : public Pipeline
    {
    public:
        PipelinePathTracing(int glContextVer = 100, int glslVer = 120);
        virtual ~PipelinePathTracing();

        /** The scene graph to trace. The traversal itself happens lazily in the first
            update; call markSceneDirty() after modifying the subgraph */
        void setScene(osg::Node* scene) { _scene = scene; markSceneDirty(); }

        /** Directional sun light. dir points from the scene towards the sun; radiance is
            the sun radiance in linear units (0, 0, 0) disables it */
        void setSunLight(const osg::Vec3& dir, const osg::Vec3& radiance);

        /** Uniform sky radiance returned by escaped rays (use small values for interiors) */
        void setSkyColor(const osg::Vec3& color);

        /** Maximum path bounces (2 by default, 16 internally capped) */
        void setMaxBounces(int b) { _maxBounces = b; }

        /** Linear exposure multiplier of the display pass */
        void setExposure(float e) { _exposure = e; }

        /** Real-time denoising with Intel Open Image Denoise. Available only when the
            OIDN dependency is found at build time (VERSE_WITH_OIDN) and the build is
            not GLES (the snapshot readback needs glGetTexImage, which GLES lacks),
            enabled by default then. While the accumulation is not converged yet
            (camera moving or sample
            count below denoiseSampleLimit), the display shows the denoised snapshot of
            the previous frame, computed asynchronously on a CPU worker thread; once the
            progressive average converges, the raw accumulation is shown again */
        bool isDenoiseAvailable() const;
        void setDenoiseEnabled(bool b);
        bool isDenoiseEnabled() const { return _denoiseEnabled; }
        /** Total sample count below which the denoiser output is preferred (<= 0 disables) */
        void setDenoiseSampleLimit(int n) { _denoiseSampleLimit = n; }
        int getDenoiseSampleLimit() const { return _denoiseSampleLimit; }

        /** Discard the accumulated image (called automatically on camera moves) */
        void resetAccumulation() { _frameCount = 0; }

        /** Re-extract the scene data before the next frame */
        void markSceneDirty() { _sceneDirty = true; }

        /** Create all stages, upload the scene and attach the pipeline to the view.
            forwardMask is the cull mask of the (empty) forward pass; the path-traced
            image is shown by the final display stage */
        bool setup(osgViewer::View* view, int w, int h, osg::GraphicsContext* gc,
                   unsigned int forwardMask = 0);

        bool isReady() const { return _ready; }
        osg::Texture* getResultBuffer() const;

        /** Diagnostics of the last rebuildSceneData() */
        int getNumTriangles() const { return _numTris; }
        int getNumMaterials() const { return _numMaterials; }
        int getNumLights() const { return _numLights; }

    protected:
        friend class PathTracingUpdater;
        friend class PathTracingDenoiseCallback;
        bool rebuildSceneData();
        void updateFrame(osg::Camera* mainCam);
        void updateTbo(osg::TextureBuffer* tbo, const std::vector<float>& data);
        void applyCommonUniforms(Pipeline::Stage* stage, bool display);
        bool initDenoiser();
        void denoiseFrame(const osg::GraphicsContext* gc);
        /** True if the last finished denoised snapshot was computed for the current
            camera pose; stale snapshots must not be shown while the camera moves */
        bool snapshotMatchesView() const;

        /** Opaque OIDN worker state (device, filter, buffers, worker thread); only
            defined when compiled with VERSE_WITH_OIDN on a desktop-GL build (see
            VERSE_PT_DENOISER in PipelinePathTracing.cpp), otherwise always NULL */
        struct OidnData;
        OidnData* _oidn;
        bool _denoiseEnabled;
        int _denoiseSampleLimit;
        bool _denoiseShow;      // the current frame's cull shows the denoised snapshot
        bool _denoiseUpload;    // ... and its data must be uploaded in the pre-draw callback
        bool _denoiseRequest;   // a new denoising job may be enqueued this frame
        osg::ref_ptr<osg::Uniform> _ptDenoiseEnabled;
        osg::ref_ptr<osg::Texture2D> _denoiseTexture;
        int _stageW, _stageH;

        osg::ref_ptr<osg::Node> _scene;
        osg::ref_ptr<osg::NodeCallback> _updater;
        osg::observer_ptr<Pipeline::Stage> _traceStage0, _traceStage1, _displayStage;

        // Scene data buffers (the shader layout is documented in pathtrace.frag.glsl)
        osg::ref_ptr<osg::TextureBuffer> _tboNodes, _tboTris, _tboNorms, _tboUVs, _tboMats, _tboLights;
        osg::ref_ptr<osg::Texture2D> _atlasTexture;   // packed diffuse textures of the scene
        int _numTris, _numMaterials, _numLights;
        float _lightTotalArea;

        // Shared uniforms
        osg::ref_ptr<osg::Uniform> _ptCamPos, _ptCamBasis, _ptTanHalfFov, _ptAspect;
        osg::ref_ptr<osg::Uniform> _ptFrameCountTrace, _ptFrameCountDisplay;
        osg::ref_ptr<osg::Uniform> _ptSkyColor, _ptSunDir, _ptSunRadiance;
        osg::ref_ptr<osg::Uniform> _ptMaxBounces, _ptNumLights, _ptLightTotalArea;
        osg::ref_ptr<osg::Uniform> _ptExposure;

        // Values configured before setup()
        osg::Vec3 _pendingSunDir, _pendingSunRadiance, _pendingSkyColor;
        osg::Vec3 _lastCamPos, _lastCamFwd;
        int _frameCount, _maxBounces;
        float _exposure;
        bool _sceneDirty, _ready;
    };
}

#endif
