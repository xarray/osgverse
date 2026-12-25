#ifndef OSGDB_BIM_FRAGMENTS_INSTANCING_HPP
#define OSGDB_BIM_FRAGMENTS_INSTANCING_HPP

#include <osg/Geometry>
#include <osg/Group>
#include <osg/Matrix>
#include <osg/MatrixTransform>
#include <osg/StateSet>
#include <cstddef>
#include <vector>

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

    Requires osgVerse::InstancingData to be created and enabled
    (instance()->setFlag(osgVerse::Instancing_Pipeline)) before the scene is read,
    plus enableInstancing in StandardPipelineParameters before shaders are created.
    Returns valid=false without modifying the scene when instancing is not enabled. */
FragmentsInstancingStats buildFragmentsInstancingLayer(osg::Group* root, bool verbose = true);

/** One collected batch: a prototype geometry shared by one or more part nodes with
    the same material signature, plus the part transforms relative to the scene root
    (worldMatrices) and to the cell/root holder (matrices). */
struct FragmentsBatchItem
{
    FragmentsBatchItem()
        : geometry(NULL), holder(NULL), materialState(NULL), doubleSided(false), transparent(false)
    { color[0] = color[1] = color[2] = 0.0f; color[3] = 1.0f; }

    osg::Geometry* geometry;
    osg::Group* holder;
    osg::StateSet* materialState;
    float color[4];
    bool doubleSided;
    bool transparent;
    std::vector<osg::Matrixd> matrices;       //!< relative to holder (cell/root)
    std::vector<osg::Matrixd> worldMatrices;  //!< relative to the scene root
    std::vector<osg::ref_ptr<osg::MatrixTransform>> parts;
};

/** Collects the same part/batch information used by buildFragmentsInstancingLayer()
    without modifying the scene; shared by the A/B and GPU-driven layers. */
void collectFragmentsBatches(osg::Group* root, std::vector<FragmentsBatchItem>& batches,
                             size_t* partCount = NULL);

} // namespace bim_plugin

#endif
