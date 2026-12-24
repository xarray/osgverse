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

        Object-preserving mode (BIM / RVT, enabled from Parameters):
        - Every source geometry stays an independent Drawable in every tile
          (objects are never merged across source geometries).
        - Parameters::keepObjectMetadata copies the nearest ancestor UserData /
          name / "MetadataJSON" user value onto each tile Drawable, so element
          identity and BIM properties survive splitting (the BIM reader stores
          its property sets on the element Group, not on the geometry).
        - Parameters::maxObjectTrianglesToCut / maxObjectExtentToCut make small
          objects "snap" to one side of a split plane instead of being cut into
          two pieces.
    */
    class OSGVERSE_RW_EXPORT OsgbTileCreator : public osg::Referenced
    {
    public:
        struct Parameters
        {
            Parameters()
                : maxTrianglesPerTile(10000), minTrianglesToSplit(500), maxSplitLevels(8),
                  maxLodLevels(4), minTrianglesPerLod(64), lodSimplifyRatio(0.5f),
                  lodSimplifyMaxError(1.0f), simplifyMaxExtent(150.0f),
                  pixelSizeThreshold(512.f), useOctree(false),
                  weldVertices(true), withDraco(false), writeImagesEmbedded(true),
                  keepObjectMetadata(false), maxObjectTrianglesToCut(0),
                  maxObjectExtentToCut(0.0f), autoSnapObjects(true),
                  maxRootTiles(0), parentTriangleBudget(10000), lodDropSmallObjects(true),
                  writeImagesExternal(false), footprintPriorityBoost(1.0f),
                  addBaseLayer(true), baseTriangleBudget(150000), tileSubdirectories(true)
            {}
            int maxTrianglesPerTile;    // tile triangle threshold for further splitting
            int minTrianglesToSplit;    // buckets smaller than this won't be split
            int maxSplitLevels;         // max quadtree/octree split depth
            int maxLodLevels;           // max LOD chain length per tile
            int minTrianglesPerLod;     // stop generating coarser LODs below this count
            float lodSimplifyRatio;     // target triangle ratio per LOD level
            float lodSimplifyMaxError;  // simplifier error limit (relative to extents)
            /** Objects whose max XY bounding-box edge exceeds this many metres skip
                meshopt simplification entirely (in leaf LOD chains and parent
                proxies): highway decks, ground plates and ring ramps degenerate
                under locked-border simplification and are cheaper kept whole.
                Their triangles still count toward the parent budget, which only
                squeezes the remaining (simplifiable) groups. 0 disables the skip. */
            float simplifyMaxExtent;
            float pixelSizeThreshold;   // base screen-pixel threshold for PagedLOD ranges
            bool useOctree;             // false: quadtree in X/Y (oblique-photography style)
            bool weldVertices;          // weld identical vertices before splitting
            bool withDraco;             // encode tile geometry with DracoGeometry
            bool writeImagesEmbedded;   // WriteImageHint=IncludeFile, else WriteOut
            /** Object-preserving mode: copy the nearest ancestor node name, UserData
                container and "MetadataJSON" user value onto every tile Drawable.
                Required for BIM data whose properties live on the element Group. */
            bool keepObjectMetadata;
            /** Objects with at most this triangle count are assigned wholly to one
                side of a split plane instead of being cut (0 = always cut). */
            int maxObjectTrianglesToCut;
            /** Objects whose world bounding box largest edge is below this value
                (metres) are assigned wholly to one side of a split plane instead of
                being cut (0 = disabled). Combined with maxObjectTrianglesToCut by OR. */
            float maxObjectExtentToCut;
            /** Automatically keep whole objects on one side of split planes for
                BIM-like scenes (very many small independent objects): no cut vertices,
                no triangle duplication. Disabled when either explicit snapping limit
                above is set. */
            bool autoSnapObjects;
            /** Stop after writing this many top-level root pyramids (0 = all). Useful
                for incremental generation or for testing a huge model on one region. */
            int maxRootTiles;
            /** Triangle budget of the inline content of an INTERNAL (split) node.
                Internal nodes only need a far-view proxy: their geometry is merged by
                StateSet and simplified down to this count instead of keeping the whole
                subtree (which would make Tile_+000_+000.osgb hundreds of MB). Nodes with
                at most 20000 objects keep all parts and rely on simplification; larger
                BIM nodes drop the smallest-footprint objects first to bound memory.
                Leaf tiles keep the normal LOD chain. 0 disables the budget. */
            int parentTriangleBudget;
            /** Keep every object when building leaf LOD levels (only simplify, never drop
                parts). Needed for continuous architectural meshes whose cut border
                vertices would otherwise disappear in coarse levels; BIM datasets want
                the default dropping of the smallest shells instead. */
            bool lodDropSmallObjects;
            /** Write each unique texture once into <output>/textures and reference it from
                every tile by relative path, instead of embedding a copy per tile. Greatly
                reduces the total size of textured (PBR) datasets; tile files reference the
                folder through osgDB's database path, so the tree stays relocatable. */
            bool writeImagesExternal;
            /** Footprint-aware LOD: large objects (terrain, building shells) are kept
                in coarse levels and their tiles are requested first. The PagedLOD
                priority offset becomes boost * (tileFootprint / maxFootprint); the base
                PagedLOD priority is in [-1, 0], so a positive offset favours a tile.
                0 disables the load-priority boost (proxy selection still uses footprint). */
            float footprintPriorityBoost;
            /** Write one extra wrapper <output>/Tile_root.osgb that holds a global
                persistent base layer (coarse terrain + shells, always visible and drawn
                behind the details with PolygonOffset) and pages all top-grid roots.
                This gives a single entry point for a multi-root dataset. */
            bool addBaseLayer;
            /** Triangle budget of the global persistent base layer. Lower values make
                the always-on backdrop cheaper; higher values keep more shells and
                terrain details visible from the first frame. */
            int baseTriangleBudget;
            /** Put every top-grid pyramid in its own subdirectory, e.g.
                <out>/Tile_+000_+000/Tile_+000_+000.osgb and its child/LOD tiles.
                Shared textures stay in <out>/textures (tiles reference ../textures),
                and the optional base wrapper stays at <out>/Tile_root.osgb. */
            bool tileSubdirectories;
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

        /** Source objects that were kept whole (assigned to one tile) instead of
            being cut by a split plane (valid after a successful run()) */
        int getNumSnappedObjects() const { return _numSnappedObjects; }

        /** Called internally once per written tile file */
        void notifyTileWritten() { _numTiles++; }

    protected:
        virtual ~OsgbTileCreator();
        Parameters _params;
        std::string _rootFileName;
        std::vector<std::string> _rootFileNames;
        int _numTiles;
        size_t _numTriangles;
        int _numSnappedObjects;
    };

}

#endif
