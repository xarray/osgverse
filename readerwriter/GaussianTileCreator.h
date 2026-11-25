#ifndef MANA_READERWRITER_GAUSSIANTILECREATOR_HPP
#define MANA_READERWRITER_GAUSSIANTILECREATOR_HPP

#include <osg/Node>
#include <osg/Vec3d>
#include <string>
#include <vector>
#include "Export.h"
#include "TileTopGrid.h"

namespace osgVerse
{
    struct GaussianSplatCloud;
    /** GaussianTileCreator: converts a 3D Gaussian splatting model (any format readable
        by the verse_3dgs plugin: ply/spz/splat/ksplat/sog/lcc/lcc2) into a tiled, LOD-ed
        osgb dataset scheduled with PagedLOD.

        Unlike OsgbTileCreator there are no triangles to cut: a splat belongs to exactly
        one tile (by its center), and each tile stores its own GaussianGeometry. The LOD
        of a tile is produced by splat simplification/merging (GaussianSimplifier, NanoGS
        style moment matching), so the coarse levels keep coverage and color instead of
        just dropping points.

        Pipeline:
        1. Collection: every GaussianGeometry of the input node is read back to a full
           precision splat cloud (positions/scale/rotation/opacity/SH) with its transform
           baked to world space. Non-similarity transforms are handled by transforming the
           splat covariance and re-decomposing it.
        2. Splitting: recursive quadtree (X/Y, default) or octree (X/Y/Z) on splat centers.
           The split axis is chosen by the largest extent and the split plane is the median
           position, so every tile gets a balanced, spatially compact splat set.
        3. LOD: leaf tiles keep a chain of simplified levels (ratio per level). Parent tiles
           are built bottom-up from the coarsest children clouds and simplified once more,
           which keeps the root content small without ever simplifying the whole scene.
        4. Output: GaussianTile_+000_+000-style PagedLOD pyramid (PIXEL_SIZE_ON_SCREEN), each
           tile being a standalone file with inline coarse content and file references to
           its LOD chain and/or split children. Parameters::tileFormat selects the payload
           format: "osgb" keeps the previous all-osgb layout, while a gaussian extension
           (spz/splat/ksplat/ply) writes every splat level with that extension and keeps
           only the small PagedLOD graph as osgb index files.
    */
    class OSGVERSE_RW_EXPORT GaussianTileCreator : public osg::Referenced
    {
    public:
        struct Parameters
        {
            Parameters()
                : maxSplatsPerTile(200000), minSplatsToSplit(4096), maxSplitLevels(8),
                  maxLodLevels(4), minSplatsPerLod(2048), lodSimplifyRatio(0.5f),
                  mergeCapRatio(0.5f), opacityThreshold(0.02f), kNeighbors(16),
                  pixelSizeThreshold(512.0f), useOctree(false), numThreads(0),
                  verbose(false), tileFormat("osgb"), streamPly(true),
                  writeLcc2Meta(false)
            {}
            int maxSplatsPerTile;       // tile splat threshold for further splitting
            int minSplatsToSplit;       // buckets smaller than this won't be split
            int maxSplitLevels;         // max quadtree/octree split depth
            int maxLodLevels;           // max LOD chain length of a leaf tile
            int minSplatsPerLod;        // stop generating coarser LODs below this count
            float lodSimplifyRatio;     // target splat ratio per LOD level
            float mergeCapRatio;        // max merges of one simplifier pass (relative)
            float opacityThreshold;     // splats below min(threshold, median) are pruned
            int kNeighbors;             // k of the kNN merge graph used by the simplifier
            float pixelSizeThreshold;   // base screen-pixel threshold for PagedLOD ranges
            bool useOctree;             // false: quadtree in X/Y; true: octree in X/Y/Z
            int numThreads;             // 0 means OpenMP default thread number
            bool verbose;               // print per-level simplification information
            /** Payload format of the written splat tiles: "osgb" (default, inline content)
                or a GaussForge gaussian format such as "spz", "splat", "ksplat", "ply".
                In a non-osgb mode the PagedLOD graph itself is still stored as (small)
                osgb index files, while every splat payload uses the given extension. */
            std::string tileFormat;
            /** Stream GraphDECO binary PLY inputs row by row instead of reading them
                through osgDB. This keeps the peak memory at one full-precision cloud
                (no GaussForge IR + osg scene double buffering) and is required for
                multi-gigabyte inputs. */
            bool streamPly;
            /** Also write "meta.lcc2", an XGrids LCC2-style JSON index over the written
                payload files, so the 3DGS reader can load and page the tile set directly
                (osgDB::readNodeFile("<outputDir>/meta.lcc2")). Requires a gaussian payload
                format (spz/splat/ksplat/ply), not osgb. Only supported with a single
                root tile (a top-level NxM grid produces several independent pyramids). */
            bool writeLcc2Meta;
            /** Top-level NxM grid: how many root pyramids to create before the
                recursive quadtree/octree starts (oblique-photography style). */
            TileTopGridOptions topGrid;
        };

        GaussianTileCreator();

        void setParameters(const Parameters& p) { _params = p; }
        const Parameters& getParameters() const { return _params; }

        /** Process the input scene and write tile files under outputDir.
            Returns false if the scene has no renderable gaussian splat data. */
        bool run(osg::Node* scene, const std::string& outputDir,
                 const std::string& rootTileName = "GaussianTile_+000_+000");

        /** Process a model file directly. GraphDECO binary PLY inputs are streamed when
            Parameters::streamPly is set; other formats go through osgDB. */
        bool run(const std::string& inputFile, const std::string& outputDir,
                 const std::string& rootTileName = "GaussianTile_+000_+000");

        /** File name of the schedulable root tile (valid after a successful run())
            With a top-level NxM grid this is the first root; see getRootTileFileNames() */
        const std::string& getRootTileFileName() const { return _rootFileName; }

        /** All root tiles written by run() (one per top-grid cell, SINGLE mode: one entry) */
        const std::vector<std::string>& getRootTileFileNames() const { return _rootFileNames; }

        /** File name of the LCC2 index (valid after a successful run with writeLcc2Meta) */
        const std::string& getLcc2MetaFileName() const { return _lcc2MetaFileName; }

        int getNumTiles() const { return _numTiles; }
        int getNumSplitLevels() const { return _numSplitLevels; }
        size_t getNumSplats() const { return _numSplats; }

    protected:
        virtual ~GaussianTileCreator();
        bool buildTiles(const GaussianSplatCloud& cloud,
                        int renderMethod, const std::string& outputDir,
                        const std::string& rootTileName,
                        const osg::Vec3d& sceneOffset, int epsg);

        Parameters _params;
        std::string _rootFileName, _lcc2MetaFileName;
        std::vector<std::string> _rootFileNames;
        int _numTiles, _numSplitLevels;
        size_t _numSplats;
    };

}

#endif
