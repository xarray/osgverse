#ifndef MANA_READERWRITER_VECTORTILECREATOR_HPP
#define MANA_READERWRITER_VECTORTILECREATOR_HPP

#include <osg/Node>
#include <osg/Geometry>
#include <string>
#include <vector>
#include "FeatureDefinition.h"
#include "Export.h"
#include "TileTopGrid.h"

namespace osgVerse
{
    /** VectorTileCreator: splits a FeatureCollection (points / polylines / polygons with
        attributes) into a scheduled quadtree tile pyramid, in the same way OsgbTileCreator
        handles meshes and GaussianTileCreator handles gaussians.

        - Work in a planar frame: geographic (degree) input is converted to local ENU meters
          around the collection center; planar input is used as-is. The origin is recorded
          in each tile as the "OriginLLA" UserValue (lon, lat, height degrees/meters).
        - Quadtree split by feature-count median; features crossing a tile boundary are
          clipped (Sutherland-Hodgman for polygons, segment clipping for lines) and duplicated
          into the neighbouring tile(s) expanded by a buffer, like tippecanoe does.
        - Each tile geometry keeps all attributes of its source feature (UserValues are
          copied onto the per-feature osg::Geometry, feature name kept as node name).
        - Tiles are written as osgb with PagedLOD scheduling (REPLACE refinement, children
          fully covering the parent rect), ready for both DatabasePager and 3D Tiles export
          via SaveScene3dtiles.
    */
    class OSGVERSE_RW_EXPORT VectorTileCreator : public osg::Referenced
    {
    public:
        struct Parameters
        {
            Parameters()
                : maxFeaturesPerTile(200), maxSplitLevels(6), pixelSizeThreshold(512.f),
                  bufferRatio(0.02f), writeFeatureObjects(false), rootTileName("Tile_+000_+000")
            {}
            int maxFeaturesPerTile;    // leaf tile feature threshold for further splitting
            int maxSplitLevels;        // max quadtree split depth
            float pixelSizeThreshold;  // base screen-pixel threshold for PagedLOD ranges
            float bufferRatio;         // tile buffer ratio for cross-boundary duplication
            bool writeFeatureObjects;  // additionally write a FeatureCollection osgb per tile
            std::string rootTileName;
            /** Top-level NxM grid: how many root pyramids to create before the
                recursive quadtree starts. GEOGRAPHIC mode uses the degree-space
                bounds, i.e. it must be applied before the degree -> meter conversion. */
            TileTopGridOptions topGrid;
        };

        VectorTileCreator();

        void setParameters(const Parameters& p) { _params = p; }
        const Parameters& getParameters() const { return _params; }

        /** Build the tile pyramid under outputDir from a feature collection. */
        bool run(osgVerse::FeatureCollection* features, const std::string& outputDir);

        /** File name of the root tile (valid after a successful run())
            With a top-level NxM grid this is the first root; see getRootTileFileNames() */
        const std::string& getRootTileFileName() const { return _rootTileFileName; }

        /** All root tiles written by run() (one per top-grid cell, SINGLE mode: one entry) */
        const std::vector<std::string>& getRootTileFileNames() const { return _rootTileFileNames; }

        int getNumTiles() const { return _numTiles; }

        /** Whether the source features are in geographic degrees (lon, lat, meters) */
        bool isGeographic() const { return _geographic; }

        /** The georeferencing origin: lon/lat degrees + height meters, of the local ENU frame */
        const osg::Vec3d& getOriginLLA() const { return _originLLA; }

    protected:
        virtual ~VectorTileCreator();
        Parameters _params;
        std::string _rootTileFileName;
        std::vector<std::string> _rootTileFileNames;
        int _numTiles;
        bool _geographic;
        osg::Vec3d _originLLA;
    };
}

#endif
