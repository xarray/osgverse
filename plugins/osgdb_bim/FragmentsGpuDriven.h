#ifndef OSGDB_BIM_FRAGMENTS_GPU_DRIVEN_HPP
#define OSGDB_BIM_FRAGMENTS_GPU_DRIVEN_HPP

#include <osg/Group>
#include <cstddef>

namespace bim_plugin
{

/** Diagnostics returned by buildFragmentsGpuDrivenLayer(). */
struct FragmentsGpuDrivenStats
{
    FragmentsGpuDrivenStats()
        : valid(false), parts(0), batches(0), instances(0), groups(0), prototypes(0),
          vertices(0), triangles(0), skippedParts(0), maxDistance(0.0) {}

    bool valid;               //!< true when the GPU-driven layer was built
    size_t parts;             //!< part nodes merged into GPU batches (NodeMask set to 0)
    size_t batches;           //!< indirect draw batches (one command per batch)
    size_t instances;         //!< instances in all batches
    size_t groups;            //!< GPU drawables (one per material state group)
    size_t prototypes;        //!< prototype meshes copied into the merged vertex buffers
    size_t vertices;          //!< vertices in the merged vertex buffers (per group)
    size_t triangles;         //!< instanced triangles in all batches
    size_t skippedParts;      //!< parts left untouched (unsupported triangle data)
    double maxDistance;       //!< GPU per-instance distance culling limit (<= 0 disabled)
};

/** Builds a GPU-driven render layer for Fragments part nodes below root.

    Instances of all part nodes are collected into prototype meshes (merged VBO/IBO),
    per-batch indirect commands and per-instance TRS/bounds records. A compute shader
    performs frustum (+ optional distance) culling, compacts visible instances per batch
    and writes DrawElementsIndirectCommand entries; rendering uses one multi-draw indirect
    call per material state group with per-instance records read from an SSBO.

    The semantic tree stays in place (only merged part nodes get NodeMask 0) so GUIDs,
    properties and SceneBuilder export still walk the original MatrixTransform nodes.
    This is a forward-rendering path with its own raw GL shaders (desktop GL 4.6:
    gl_BaseInstance + compute + SSBO + multi-draw indirect). If GL initialization fails
    at draw time the hidden part nodes are restored and the semantic tree renders normally.
    Returns valid=false without modifying the scene when no batch can be prepared. */
FragmentsGpuDrivenStats buildFragmentsGpuDrivenLayer(osg::Group* root, double maxDistance = 0.0,
                                                     bool frustumCulling = true, bool verbose = true);

} // namespace bim_plugin

#endif
