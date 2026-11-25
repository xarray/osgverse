#ifndef MANA_READERWRITER_TILETOPGRID_HPP
#define MANA_READERWRITER_TILETOPGRID_HPP

#include <osg/BoundingBox>
#include <cstdlib>
#include <iomanip>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace osgVerse
{

/** Top-level grid splitting shared by OsgbTileCreator / VectorTileCreator /
    GaussianTileCreator. It decides how many NxM root pyramids are created
    (oblique-photography style) before the per-tile recursive quadtree / octree
    starts. Scheduling stays external: 3D Tiles references every root through
    tileset.json children, and the osgb side simply keeps independent pyramids. */
struct TileTopGridOptions
{
    enum Mode
    {
        SINGLE = 0,     /**< one root tile (legacy single-pyramid behavior) */
        AUTO_COUNT,     /**< NxM computed so each top tile holds <= maxItemsPerRoot
                             items (triangles / features / splats) */
        GEOGRAPHIC,     /**< lon/lat aligned grid (x = degrees lon, y = degrees lat);
                             requires the input to be in geographic degrees */
        MANUAL          /**< user-defined gridX x gridY over the scene bounds */
    };

    Mode mode;
    size_t maxItemsPerRoot;  /**< AUTO_COUNT: target item count per top tile */
    int gridX, gridY;        /**< MANUAL: grid dimensions (>= 1) */
    double lonCellDeg;       /**< GEOGRAPHIC: longitude cell size in degrees */
    double latCellDeg;       /**< GEOGRAPHIC: latitude cell size in degrees */

    TileTopGridOptions()
        : mode(SINGLE), maxItemsPerRoot(1000000), gridX(1), gridY(1),
          lonCellDeg(1.0), latCellDeg(1.0)
    {}
};

/** The computed top-level grid: a list of active 2D cell rects over the scene
    bounds, plus fast point-to-cell lookup (uniform grid by construction). */
struct TileTopGrid
{
    struct Cell
    {
        osg::BoundingBox rect;  /**< xy cell, z = scene bound z range */
        int ix, iy;             /**< grid indices, used for tile naming */
        Cell() : ix(0), iy(0) {}
    };

    double originX, originY, cellW, cellH;
    int nx, ny;
    bool geographic;            /**< true: lon/lat aligned grid (GEOGRAPHIC mode) */
    std::vector<Cell> cells;    /**< active cells only (GEOGRAPHIC skips empty ones) */
    std::map<std::pair<int, int>, int> cellLookup;  /**< (ix,iy) -> cells[] index */

    TileTopGrid()
        : originX(0.0), originY(0.0), cellW(1.0), cellH(1.0), nx(1), ny(1),
          geographic(false)
    {}

    /** Heuristic of the vector creator: are the xy coordinates geographic degrees? */
    static bool looksGeographic(const osg::BoundingBox& b)
    {
        return b.valid() && fabs(b.xMin()) <= 180.1 && fabs(b.xMax()) <= 180.1 &&
            fabs(b.yMin()) <= 90.1 && fabs(b.yMax()) <= 90.1;
    }

    /** "Tile_+000_+000" style name for top cell (ix, iy). The last two tokens of
        baseName are replaced; only the prefix is kept ("Tile", "GaussianTile", ...). */
    static std::string tileNameFor(const std::string& baseName, int ix, int iy)
    {
        size_t pos1 = baseName.find_last_of('_');
        size_t pos0 = (pos1 == std::string::npos || pos1 == 0) ? std::string::npos
            : baseName.find_last_of('_', pos1 - 1);
        std::string prefix = (pos0 == std::string::npos) ? baseName : baseName.substr(0, pos0);
        struct Fmt
        {
            static std::string get(int v)
            {
                std::ostringstream t;
                t << (v < 0 ? '-' : '+') << std::setw(3) << std::setfill('0') << std::abs(v);
                return t.str();
            }
        };
        return prefix + "_" + Fmt::get(ix) + "_" + Fmt::get(iy);
    }

    /** Compute the grid over bound (xy only is used). Returns false (and leaves
        *this empty) for invalid input, e.g. GEOGRAPHIC on non-geographic data. */
    bool compute(const osg::BoundingBox& bound, size_t totalCount,
                 const TileTopGridOptions& opt, bool dataIsGeographic)
    {
        cells.clear(); cellLookup.clear(); geographic = false;
        if (!bound.valid()) return false;
        double w = bound.xMax() - bound.xMin();
        double h = bound.yMax() - bound.yMin();
        if (w <= 0.0) w = 1.0;
        if (h <= 0.0) h = 1.0;

        switch (opt.mode)
        {
        case TileTopGridOptions::GEOGRAPHIC:
        {
            if (!dataIsGeographic || opt.lonCellDeg <= 0.0 || opt.latCellDeg <= 0.0)
                return false;
            geographic = true;
            originX = std::floor(bound.xMin() / opt.lonCellDeg) * opt.lonCellDeg;
            originY = std::floor(bound.yMin() / opt.latCellDeg) * opt.latCellDeg;
            cellW = opt.lonCellDeg; cellH = opt.latCellDeg;
            nx = (int)std::ceil((bound.xMax() - originX) / cellW);
            ny = (int)std::ceil((bound.yMax() - originY) / cellH);
            break;
        }
        case TileTopGridOptions::MANUAL:
        {
            nx = opt.gridX > 1 ? opt.gridX : 1;
            ny = opt.gridY > 1 ? opt.gridY : 1;
            originX = bound.xMin(); originY = bound.yMin();
            cellW = w / nx; cellH = h / ny;
            break;
        }
        case TileTopGridOptions::AUTO_COUNT:
        {
            size_t perRoot = (opt.maxItemsPerRoot > 0) ? opt.maxItemsPerRoot : 1;
            size_t numCells = (totalCount + perRoot - 1) / perRoot;
            if (numCells < 1) numCells = 1;
            nx = (int)std::ceil(std::sqrt((double)numCells * (w / h)));
            ny = (int)std::ceil((double)numCells / (double)nx);
            if (nx < 1) nx = 1;
            if (ny < 1) ny = 1;
            originX = bound.xMin(); originY = bound.yMin();
            cellW = w / nx; cellH = h / ny;
            break;
        }
        default:  // SINGLE
        {
            nx = 1; ny = 1;
            originX = bound.xMin(); originY = bound.yMin();
            cellW = w; cellH = h;
            break;
        }
        }

        const int maxCells = 4096;  // safety cap against pathological cell sizes
        if ((double)nx * (double)ny > (double)maxCells) return false;

        for (int j = 0; j < ny; ++j)
        {
            for (int i = 0; i < nx; ++i)
            {
                Cell c; c.ix = i; c.iy = j;
                c.rect.set(osg::Vec3((float)(originX + i * cellW),
                                     (float)(originY + j * cellH), bound.zMin()),
                           osg::Vec3((float)(originX + (i + 1) * cellW),
                                     (float)(originY + (j + 1) * cellH), bound.zMax()));
                if (geographic && !bound.intersects(c.rect)) continue;  // empty cell
                cellLookup[std::make_pair(i, j)] = (int)cells.size();
                cells.push_back(c);
            }
        }
        return !cells.empty();
    }

    /** Uniform-grid lookup for a point; returns -1 when the point lies outside
        the grid or inside a skipped (empty) cell. */
    int cellIndexAt(float x, float y) const
    {
        int ix = (int)std::floor(((double)x - originX) / cellW);
        int iy = (int)std::floor(((double)y - originY) / cellH);
        if (ix < 0 || iy < 0 || ix >= nx || iy >= ny) return -1;
        std::map<std::pair<int, int>, int>::const_iterator itr =
            cellLookup.find(std::make_pair(ix, iy));
        return (itr == cellLookup.end()) ? -1 : itr->second;
    }
};

}
#endif
