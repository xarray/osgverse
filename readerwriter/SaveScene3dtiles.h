#ifndef MANA_READERWRITER_SAVESCENE_3DTILES_HPP
#define MANA_READERWRITER_SAVESCENE_3DTILES_HPP

#include <osg/Node>
#include <string>
#include <vector>
#include "Export.h"

namespace osgVerse
{
    /** SaveScene3dtiles: converts a PagedLOD-based tile pyramid (e.g. one produced by
        OsgbTileCreator / GaussianTileCreator, or a ContextCapture-style osgb dataset)
        into a Cesium 3D Tiles tileset (tileset.json + b3dm / glb / osgb tile contents).

        Reference: the osgb -> 3dtiles pipeline of github.com/fanvanzh/3dtiles.
        - Tile contents are converted to GLB (Z-up, declared by asset.gltfUpAxis = "Z")
          and wrapped as b3dm (empty feature/batch tables), or kept as osgb files for
          osgVerse-native scheduling.
        - boundingVolume.box values are in the tile pyramid's local coordinates. When an
          ENU origin (lon/lat/height) is given, the root tile carries the ENU -> ECEF
          transform so the tileset is directly georeferenced in Cesium.
        - geometricError follows the fanvanzh convention: leaf = maxExtent / 2 * scale,
          parent = 2 * max(child). REPLACE refinement is written on the root.
    */
    class OSGVERSE_RW_EXPORT SaveScene3dtiles : public osg::Referenced
    {
    public:
        enum ContentFormat { B3DM_CONTENT, OSGB_CONTENT };

        struct Parameters
        {
            Parameters()
                : format(B3DM_CONTENT), hasOrigin(false), lonDeg(0.0), latDeg(0.0), heightM(0.0),
                  geometricErrorScale(0.03125f), textureImageHint(""),
                  maxTrianglesPerContent(0), simplifyContentRatio(0.0f), tileSubdirectories(true),
                  generateNormals(false), writeBatchTable(false), batchTableName("user_data"),
                  metadataUserValue("MetadataJSON"), mergeBatches(false)
            {}
            ContentFormat format;          // B3DM_CONTENT: Cesium-compatible; OSGB_CONTENT: osgVerse-native
            bool hasOrigin;                // georeference the tileset with an ENU origin
            double lonDeg, latDeg, heightM;
            /** GE = boundingRadius * scale. The 3D Tiles reader refines a tile when
                its screen size exceeds switchPixels = 2 * SSE / scale (SSE default 16),
                so 0.03125 gives ~1024px: distant tiles stay on their coarse proxy and
                the pager no longer requests the whole database. */
            float geometricErrorScale;
            std::string textureImageHint;  // image hint passed to SaverGLTF (default: embedded)
            /** Optional triangle threshold per b3dm content: geometry beyond this count is
                simplified before GLB writing (0 = never simplify). */
            int maxTrianglesPerContent;
            float simplifyContentRatio;    // target ratio when simplifying content geometry
            /** Oblique-photography style layout: the top-level grid cell is the only
                directory level, e.g. <outputDir>/<TopGridRoot>/<TileName>.b3dm for every
                LOD/quadtree tile of that cell. OSGB_CONTENT keeps its files flat because
                PagedLOD children resolve by bare filename. */
            bool tileSubdirectories;
            /** BIM models often come without normals (flat white/gray under any
                lighting). When enabled, per-vertex normals are computed for every
                geometry before merging/writing: area-weighted smooth normals from
                adjacent triangles, falling back to face normals on degenerate cases. */
            bool generateNormals;
            /** Write one b3dm batch-table entry per tile Drawable, under
                Parameters::batchTableName ("user_data": [{}, {}, ...]). The entry is
                taken from the geometry's Parameters::metadataUserValue user value
                (BIM elements), falling back to its descriptions / user values. */
            bool writeBatchTable;
            std::string batchTableName;      // batch table array name, default "user_data"
            std::string metadataUserValue;   // user value holding the element JSON
            /** Merge all per-object geometries of a tile into one drawable. Each vertex
                keeps its batch id as _BATCHID, so the batch table and picking still work
                while the number of draw calls drops from O(objects) to 1 per tile. */
            bool mergeBatches;
        };

        SaveScene3dtiles();

        void setParameters(const Parameters& p) { _params = p; }
        const Parameters& getParameters() const { return _params; }

        /** Convert the tile pyramid under rootTileFile (a PagedLOD osgb root, possibly
            written by OsgbTileCreator) into a 3D Tiles tileset under outputDir. */
        bool run(const std::string& rootTileFile, const std::string& outputDir);

        /** Multi-root version (oblique-photography style top-level NxM grid): every
            root pyramid becomes a child of a virtual tileset root. All roots are
            expected to be PagedLOD osgb files. */
        bool run(const std::vector<std::string>& rootTileFiles, const std::string& outputDir);

        /** File name of the written tileset.json (valid after a successful run()) */
        const std::string& getTilesetFileName() const { return _tilesetFileName; }

        int getNumTiles() const { return _numTiles; }

    protected:
        virtual ~SaveScene3dtiles();
        Parameters _params;
        std::string _tilesetFileName;
        int _numTiles;
    };
}

#endif
