#ifndef OSGVERSE_CTL1_GROUND_FILTER_H
#define OSGVERSE_CTL1_GROUND_FILTER_H

#include <osg/Vec2>
#include <readerwriter/Export.h>
#include <string>
#include <vector>

namespace osgVerse
{
    /** Edits a CTL1 tile's compiled ground before it is meshed.

        The client assembles its tiles at runtime and rewrites the ground there:
        Bethesda Terrace, for instance, lifts the drive round the upper terrace,
        cuts every ground section out of the terrace's footprint and sinks the
        terrain grid under the lower terrace (city/cpBethesda.js apply()). Our
        tile builder holds the same data in Ctl1Tile::buildGeode, so a layer can
        request the same edits here; the builder applies them per section soup
        and to the terrain grid.

        Polygons are convex, in world coordinates (x east, y north), any winding.
        Rectangles for addLevel are world axis aligned and blend their delta to
        zero over `feather` metres inside their edge. */
    class OSGVERSE_RW_EXPORT Ctl1GroundFilter
    {
    public:
        /** Restricts the edits to these ground sections (empty = all of them). */
        static void setSections(const std::vector<std::string>& names);
        static void addCut(const std::vector<osg::Vec2>& polygon);
        static void addLevel(float x0, float y0, float x1, float y1, float delta, float feather);
        /** The same, but only inside a convex polygon (a rotated pit, for instance). */
        static void addLevelPolygon(const std::vector<osg::Vec2>& polygon, float delta);
        static void clear();
        static bool isEmpty();
        /** True when the point is inside a cut or a level polygon: the coarse far
            terrain uses this to drop the cells a layer opens up. */
        static bool insideEdit(float x, float y);

        /** Rewrites a ground section soup (tile-local x, absolute y, tile-local z
            floats) at tile origin (ox, oz). Returns true when `out` differs. */
        static bool applySection(const char* name, const float* in, size_t count,
                                 double ox, double oz, std::vector<float>& out);

        /** Rewrites the terrain grid samples (n = res + 1, absolute heights).
            Returns true when `out` differs from the input. */
        static bool applyTerrain(const float* in, size_t count, int res, double ox, double oz,
                                 std::vector<float>& out);
    };
}

#endif
