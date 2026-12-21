#ifndef OSGDB_BIM_FRAGMENTS_INSTANCING_HPP
#define OSGDB_BIM_FRAGMENTS_INSTANCING_HPP

#include <osg/Group>
#include <cstddef>

namespace bim_plugin
{

/** Diagnostics returned by buildFragmentsInstancingLayer(). */
struct FragmentsInstancingStats
{
    FragmentsInstancingStats()
        : valid(false), parts(0), batches(0), instances(0), hiddenParts(0),
          drawCallsBefore(0), drawCallsAfter(0) {}

    bool valid;                  //!< true when the instanced layer was built
    size_t parts;                //!< parts with a single geometry found in the scene
    size_t batches;              //!< instanced batch drawables created
    size_t instances;            //!< total instances stored in the batches
    size_t hiddenParts;          //!< original part nodes hidden behind the batches
    size_t drawCallsBefore;      //!< parts (one draw call per part geometry)
    size_t drawCallsAfter;       //!< batches + unbatched parts
};

/** Builds GPU-instanced render batches for Fragments part nodes below root.

    The semantic tree is left in place (element nodes, GUIDs/properties and the
    SceneBuilder writer still walk MatrixTransform -> Geode -> shared Geometry);
    only the original part MatrixTransform nodes that were merged into a batch
    get NodeMask 0, while a standard osg::Geometry with per-instance TRS vertex
    attributes is attached next to them under the same cell/spatial group.

    Requires osgVerse::Pipeline::setInstancingEnabled(true) before the scene is
    read (and enableInstancing in StandardPipelineParameters before shaders are
    created). Returns valid=false without modifying the scene when instancing
    is not enabled. */
FragmentsInstancingStats buildFragmentsInstancingLayer(osg::Group* root, bool verbose = true);

} // namespace bim_plugin

#endif
