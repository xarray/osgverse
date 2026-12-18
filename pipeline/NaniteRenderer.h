#ifndef OSGVERSE_NANITE_RENDERER_HPP
#define OSGVERSE_NANITE_RENDERER_HPP

#ifndef VERSE_BOUNDINGBOX_TYPE
#   define VERSE_BOUNDINGBOX_TYPE osg::BoundingBoxd
#endif
#include <osg/Referenced>
#include <osg/Group>
#include <osg/Geometry>
#include <osg/Geode>
#include <osg/Program>
#include <osg/Uniform>
#include <osg/Matrix>
#include <osg/BoundingBox>
#include <modeling/NaniteGeometry.h>
#include <string>
#include <vector>

namespace osgVerse
{
    /** Shared debug palette helpers used by the nanite test program and the fallback renderer. */
    osg::Vec4 naniteClusterColor(unsigned int id);
    osg::Vec4 naniteLevelColor(int depth);

    struct GpuData;

    /** Phase 1 fallback renderer with an optional phase 2 GPU-driven path.
        It precomputes several fixed DAG cuts; the CPU path draws each chunk as instanced
        meshes and selects cut levels per frame, while the GPU-driven path merges all chunks
        per level, culls/selects them in a compute shader and batches each level into one
        multi-draw indirect call. */
    class NaniteFallbackRenderer : public osg::Referenced
    {
    public:
        enum ColorMode
        {
            COLOR_CLUSTER = 0,
            COLOR_DEPTH = 1,
            COLOR_WHITE = 2
        };
        static const int MAX_INSTANCES = 64;

        struct Options
        {
            Options()
                : colorMode(COLOR_CLUSTER), wireframe(false), unlit(false), fixedLevel(-1),
                  pixelError(2.0f), instances(1), levels(5), frustumCulling(true),
                  gpuDriven(false), gpuStats(true), verbose(true)
            { lightDir[0] = 0.2f; lightDir[1] = 0.3f; lightDir[2] = 0.9f; }

            int colorMode;
            bool wireframe;
            bool unlit;
            int fixedLevel;       //!< -1: view-driven level selection, otherwise force this fixed cut
            float pixelError;     //!< screen-space error threshold in pixels
            int instances;        //!< number of instanced copies (1..MAX_INSTANCES)
            int levels;           //!< number of fixed cut levels
            bool frustumCulling;  //!< cull chunks outside the view frustum
            bool gpuDriven;       //!< use compute culling + merged per-level multi-draw (needs GL 4.3+)
            bool gpuStats;        //!< asynchronously read GPU culling stats for getStats()
            float lightDir[3];
            bool verbose;
        };

        struct Stats
        {
            Stats() : level(-1), triangles(0), clusters(0), totalInstances(0), activeLevels(0),
                      activeChunks(0), totalChunks(0), drawCalls(0) {}
            int level;                         //!< selected level if all active chunks/instances agree, otherwise -1
            unsigned int triangles, clusters;  //!< drawn triangles / clusters (including all instances)
            int totalInstances, activeLevels;
            int activeChunks, totalChunks;
            unsigned int drawCalls;            //!< draw calls issued by the selected renderer path
            std::vector<int> levelInstances;
        };

        /** Call before creating the graphics context when gpuDriven is requested. On
            desktop GL2-only (compatibility profile) builds this requests OpenGL 4.3 with a
            compatibility profile mask, like the NIS upscaler: compatibility does not mean
            OpenGL 4 compute/SSBO cannot be used. No-op on GLES/WebGL builds. */
        static void requestGpuContext(const char* version = "4.3");

        /** Build a renderer from one or more spatial chunks. All chunks share the same
            fixed-cut error thresholds, but each chunk selects/culls its cut independently. */
        NaniteFallbackRenderer(const std::vector<osg::ref_ptr<NaniteGeometry>>& chunks,
                               const Options& options, const std::string& shaderDir);

        /** Convenience constructor for a single NaniteGeometry (no chunking). */
        NaniteFallbackRenderer(NaniteGeometry* geometry, const Options& options,
                               const std::string& shaderDir);

        osg::Group* getRoot() const { return _root.get(); }
        bool isValid() const { return _valid; }
        bool isGpuDriven() const;

        /** Empty unless gpuDriven was requested but could not be used, in which case it
            explains why the CPU fallback renderer is active. */
        const std::string& getFallbackReason() const { return _fallbackReason; }

        /** Per-frame update: cull chunks/instances, assign fixed cut levels and upload
            their matrices. viewProjection is optional (used for CPU frustum culling);
            the GPU path reads camera matrices from the OSG render state directly. */
        void update(const osg::Vec3& eye, float projScale, float znear, int viewportHeight,
                    const osg::Matrixd* viewProjection = NULL);

        Stats getStats() const { return _stats; }
        const VERSE_BOUNDINGBOX_TYPE& getBoundingBox() const { return _bounds; }
        int getNumLevels() const { return int(_levelErrors.size()); }
        const std::vector<float>& getLevelErrors() const { return _levelErrors; }
        const std::vector<unsigned int>& getLevelTriangles() const { return _levelTriangles; }
        const std::vector<unsigned int>& getLevelClusters() const { return _levelClusters; }

        void setFixedLevel(int level) { _options.fixedLevel = level; _lastEye.set(1e9, 0, 0); }
        void setPixelError(float pixels) { _options.pixelError = pixels; }

    protected:
        virtual ~NaniteFallbackRenderer();

        struct Level
        {
            Level() : error(0.0f), triangles(0), clusters(0), instanceCount(0) {}
            float error;
            unsigned int triangles, clusters;
            osg::ref_ptr<osg::Vec3Array> vertices;
            osg::ref_ptr<osg::Vec3Array> normals;
            osg::ref_ptr<osg::Vec2Array> uvs;
            osg::ref_ptr<osg::Vec4Array> colors;
            osg::ref_ptr<osg::DrawElementsUInt> primitive;
            osg::ref_ptr<osg::Geometry> geometry;
            osg::ref_ptr<osg::Geode> geode;
            osg::ref_ptr<osg::Uniform> matrices;
            int instanceCount;
        };

        struct Chunk
        {
            Chunk() {}
            osg::ref_ptr<NaniteGeometry> dag;
            VERSE_BOUNDINGBOX_TYPE bounds;
            std::vector<Level> levels;
        };

        void initialize(const std::vector<osg::ref_ptr<NaniteGeometry>>& chunks,
                        const std::string& shaderDir);
        bool loadCpuProgram();
        void buildCpuGeometry();

        Options _options;
        osg::ref_ptr<osg::Group> _root;
        osg::ref_ptr<osg::Program> _program;
        osg::ref_ptr<osg::Node> _gpuNode;
        std::string _shaderDir;
        std::string _fallbackReason;
        bool _cpuFallbackBuilt;
        std::vector<Chunk> _chunks;
        std::vector<float> _levelErrors;
        std::vector<unsigned int> _levelTriangles, _levelClusters;
        std::vector<osg::Matrix> _instanceMatrices;
        std::vector<osg::Vec3> _instanceCenters;
        VERSE_BOUNDINGBOX_TYPE _bounds;
        osg::Vec3 _lastEye;
        bool _useInstancing;
        bool _valid;
        Stats _stats;
        GpuData* _gpu;
    };
}

#endif
