#ifndef OSGVERSE_NANITE_RENDERER_HPP
#define OSGVERSE_NANITE_RENDERER_HPP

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

    /** Phase 1, no-compute fallback renderer.
        It precomputes several fixed DAG cuts on the CPU and draws them as instanced meshes.
        Per frame the CPU assigns each instance to a fixed cut level by its screen-space
        error budget; no per-cluster compute culling is used here (that is phase 2). */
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
                  pixelError(2.0f), instances(1), levels(5), verbose(true)
            { lightDir[0] = 0.2f; lightDir[1] = 0.3f; lightDir[2] = 0.9f; }

            int colorMode;
            bool wireframe;
            bool unlit;
            int fixedLevel;       //!< -1: view-driven level selection, otherwise force this fixed cut
            float pixelError;     //!< screen-space error threshold in pixels
            int instances;        //!< number of instanced copies (1..MAX_INSTANCES)
            int levels;           //!< number of fixed cut levels
            float lightDir[3];
            bool verbose;
        };

        struct Stats
        {
            Stats() : level(-1), triangles(0), clusters(0), totalInstances(0), activeLevels(0) {}
            int level;                         //!< selected level for a single instance / all equal, -1 if mixed
            unsigned int triangles, clusters;  //!< drawn triangles / clusters (including all instances)
            int totalInstances, activeLevels;
            std::vector<int> levelInstances;
        };

        NaniteFallbackRenderer(NaniteGeometry* geometry, const Options& options,
                               const std::string& shaderDir);

        osg::Group* getRoot() const { return _root.get(); }
        bool isValid() const { return _valid; }

        /** Per-frame CPU update: assign instances to fixed cut levels and upload their matrices. */
        void update(const osg::Vec3& eye, float projScale, float znear, int viewportHeight);

        Stats getStats() const { return _stats; }
        const osg::BoundingBoxd& getBoundingBox() const { return _bounds; }
        int getNumLevels() const { return int(_levels.size()); }
        const std::vector<float>& getLevelErrors() const { return _levelErrors; }
        const std::vector<unsigned int>& getLevelTriangles() const { return _levelTriangles; }
        const std::vector<unsigned int>& getLevelClusters() const { return _levelClusters; }

        void setFixedLevel(int level) { _options.fixedLevel = level; _lastEye.set(1e9, 0, 0); }
        void setPixelError(float pixels) { _options.pixelError = pixels; }

    protected:
        virtual ~NaniteFallbackRenderer() {}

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

        osg::ref_ptr<NaniteGeometry> _dag;
        Options _options;
        osg::ref_ptr<osg::Group> _root;
        osg::ref_ptr<osg::Program> _program;
        std::vector<Level> _levels;
        std::vector<float> _levelErrors;
        std::vector<unsigned int> _levelTriangles, _levelClusters;
        std::vector<osg::Matrix> _instanceMatrices;
        std::vector<osg::Vec3> _instanceCenters;
        osg::BoundingBoxd _bounds;
        osg::Vec3 _lastEye;
        float _modelRadius;
        bool _useInstancing;
        bool _valid;
        Stats _stats;
    };
}

#endif
