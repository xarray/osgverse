#ifndef OSGVERSE_MESHLET_DRAWABLE_H
#define OSGVERSE_MESHLET_DRAWABLE_H

#include <osg/BoundingBox>
#include <osg/BoundingSphere>
#include <osg/Drawable>
#include <osg/Geometry>
#include <osg/Vec4>
#include <map>
#include <string>
#include <vector>

namespace osgVerse
{
    /** CPU-side meshlet descriptor, laid out to match the std430 block used by the
        task/mesh shaders in MeshletDrawable.cpp (5 x vec4 = 80 bytes). */
    struct MeshletDescGPU
    {
        float bboxMin[4];       // xyz: object-space AABB min, w: cone cutoff (cos half-angle)
        float bboxMax[4];       // xyz: object-space AABB max
        float coneApex[4];      // xyz: cone apex in object space
        float coneAxis[4];      // xyz: cone axis in object space
        unsigned int offsets[4];// vertexOffset, vertexCount, primOffset, primCount
    };

    struct MeshletVertex
    {
        float position[4];
        float normal[4];
    };

    /** Meshlet topology extracted from one osg::Geometry. */
    struct MeshletData
    {
        std::vector<MeshletVertex> vertices;       // shared vertex buffer (position + normal)
        std::vector<unsigned int> vertexIndices;   // global vertex index, grouped per meshlet
        std::vector<unsigned int> primIndices;     // 3 local vertex indices per triangle
        std::vector<MeshletDescGPU> descs;         // one descriptor per meshlet
        osg::Vec4 baseColor;
        osg::BoundingSphere bounds;
        bool coneCulling;
    };

    /** L0: split an osg::Geometry's triangle primitives into meshlets using the bundled
        meshoptimizer. Returns false if the geometry has no usable triangle data. */
    bool buildMeshletsFromGeometry(const osg::Geometry& geometry, MeshletData& out,
                                   unsigned int maxVertices = 64, unsigned int maxPrimitives = 84,
                                   float coneWeight = 0.0f);

    /** GL_NV_mesh_shader capability of a given OSG context (NVIDIA Turing+, desktop GL 4.5+). */
    bool isMeshletSupported(unsigned int contextID);

    /** L1: drawable that renders meshlets through GL_NV_mesh_shader task/mesh shaders.
        Uses raw GL calls inside drawImplementation(), like NaniteGpuDrawable, so it fits
        into the standard OSG scene graph and Pipeline stage masks without changing them. */
    class MeshletDrawable : public osg::Drawable
    {
    public:
        MeshletDrawable();
        MeshletDrawable(const MeshletData& data, const std::string& name = "MeshletDrawable");
        MeshletDrawable(const MeshletDrawable& copy,
                        const osg::CopyOp& copyop = osg::CopyOp::SHALLOW_COPY);

        META_Object(osgVerse, MeshletDrawable)

        virtual void drawImplementation(osg::RenderInfo& renderInfo) const;
        virtual void releaseGLObjects(osg::State* state) const;
        virtual osg::BoundingBox computeBoundingBox() const;
        virtual osg::BoundingSphere computeBoundingSphere() const;

        const MeshletData& getData() const { return _data; }
        void setConeCulling(bool on) { _data.coneCulling = on; }
        bool getConeCulling() const { return _data.coneCulling; }
        unsigned int getNumMeshlets() const { return (unsigned int)_data.descs.size(); }

    protected:
        virtual ~MeshletDrawable();

    private:
        struct ContextResources
        {
            ContextResources()
                : initialized(false), hasTaskStage(false), vao(0), ubo(0), descBuffer(0), vertexBuffer(0),
                  vertexIndexBuffer(0), primIndexBuffer(0), program(0) {}

            bool initialized, hasTaskStage;
            unsigned int vao, ubo, descBuffer, vertexBuffer, vertexIndexBuffer, primIndexBuffer, program;
        };
        bool initializeGL(osg::State& state, ContextResources& res) const;
        void render(osg::State& state, ContextResources& res) const;

        MeshletData _data;
        mutable std::map<unsigned int, ContextResources> _contexts;
        mutable bool _failed;
    };

    struct MeshletConversionStats
    {
        MeshletConversionStats()
            : convertedDrawables(0), totalMeshlets(0), totalTriangles(0), skippedDrawables(0) {}

        unsigned int convertedDrawables;
        unsigned int totalMeshlets;
        unsigned int totalTriangles;
        unsigned int skippedDrawables;
    };

    /** In-place conversion of all triangle geometries under root to MeshletDrawable.
        Non-triangle drawables (points, lines, text, custom drawables) are left untouched. */
    MeshletConversionStats convertSceneToMeshlets(osg::Node* root,
                                                  unsigned int maxVertices = 64,
                                                  unsigned int maxPrimitives = 84,
                                                  bool coneCulling = false);
}

#endif
