#ifndef MANA_READERWRITER_OSGBTILECREATOR_HPP
#define MANA_READERWRITER_OSGBTILECREATOR_HPP

#include <osg/Node>
#include <string>
#include <vector>
#include "Export.h"
#include "TileTopGrid.h"

namespace osgVerse
{
    /** OsgbTileCreator: converts an arbitrary scene graph into a tiled, LOD-ed osgb
        dataset (similar to oblique-photography tile pyramids) scheduled with PagedLOD.

        Pipeline (inspired by Obj2Tiles / tippecanoe):
        1. Collection: all geometries of the input node are gathered as independent
           "objects" (transform baked, vertices optionally welded). Non-rendering
           attributes (StateSet, UserDataContainer, name) are kept.
        2. Splitting: quadtree (X/Y alternating, median of triangle centroids) or
           octree (X/Y/Z). Triangles crossing a split plane are REALLY cut
           (Sutherland-Hodgman), and cut vertices on the plane are shared through an
           edge cache, so adjacent tiles have bit-identical border vertices.
        3. LOD: each tile is simplified per LOD level with meshoptimizer and
           meshopt_SimplifyLockBorder. Since all border vertices lie exactly on the
           tile planes and are locked, neighbouring tiles never crack, whatever the
           interior simplification does.
        4. Output: Tile_+000_+000.osgb style pyramid with PagedLOD
           (PIXEL_SIZE_ON_SCREEN), each tile keeping its own LOD chain files
           (_LOD0.._LODk) and split children (_L{depth}_{i}), writable and schedulable
           directly as osgb files.
    */
    class OSGVERSE_RW_EXPORT OsgbTileCreator : public osg::Referenced
    {
    public:
        struct Parameters
        {
            Parameters()
                : maxTrianglesPerTile(10000), minTrianglesToSplit(500), maxSplitLevels(8),
                  maxLodLevels(4), minTrianglesPerLod(64), lodSimplifyRatio(0.5f),
                  lodSimplifyMaxError(1.0f), pixelSizeThreshold(512.f), useOctree(false),
                  weldVertices(true), withDraco(false), writeImagesEmbedded(true)
            {}
            int maxTrianglesPerTile;    // tile triangle threshold for further splitting
            int minTrianglesToSplit;    // buckets smaller than this won't be split
            int maxSplitLevels;         // max quadtree/octree split depth
            int maxLodLevels;           // max LOD chain length per tile
            int minTrianglesPerLod;     // stop generating coarser LODs below this count
            float lodSimplifyRatio;     // target triangle ratio per LOD level
            float lodSimplifyMaxError;  // simplifier error limit (relative to extents)
            float pixelSizeThreshold;   // base screen-pixel threshold for PagedLOD ranges
            bool useOctree;             // false: quadtree in X/Y (oblique-photography style)
            bool weldVertices;          // weld identical vertices before splitting
            bool withDraco;             // encode tile geometry with DracoGeometry
            bool writeImagesEmbedded;   // WriteImageHint=IncludeFile, else WriteOut
            /** Top-level NxM grid: how many root pyramids to create before the
                recursive quadtree/octree starts (oblique-photography style). */
            TileTopGridOptions topGrid;
        };

        OsgbTileCreator();

        void setParameters(const Parameters& p) { _params = p; }
        const Parameters& getParameters() const { return _params; }

        /** Process the scene and write tile osgb files under outputDir.
            Returns false if the scene has no renderable triangle data. */
        bool run(osg::Node* scene, const std::string& outputDir,
                 const std::string& rootTileName = "Tile_+000_+000");

        /** File name of the schedulable root tile (valid after a successful run())
            With a top-level NxM grid this is the first root; see getRootTileFileNames() */
        const std::string& getRootTileFileName() const { return _rootFileName; }

        /** All root tiles written by run() (one per top-grid cell, SINGLE mode: one entry) */
        const std::vector<std::string>& getRootTileFileNames() const { return _rootFileNames; }

        int getNumTiles() const { return _numTiles; }
        size_t getNumTriangles() const { return _numTriangles; }

        /** Called internally once per written tile file */
        void notifyTileWritten() { _numTiles++; }

    protected:
        virtual ~OsgbTileCreator();
        Parameters _params;
        std::string _rootFileName;
        std::vector<std::string> _rootFileNames;
        int _numTiles;
        size_t _numTriangles;
    };

}

#endif
