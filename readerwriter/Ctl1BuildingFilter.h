#ifndef OSGVERSE_CTL1_BUILDING_FILTER_H
#define OSGVERSE_CTL1_BUILDING_FILTER_H

#include <readerwriter/Export.h>

namespace osgVerse
{
    /** Excludes individual compiled building records from CTL1 tiles inside
        small circular footprints.

        The client compiler extrudes every building footprint, including the
        small structures a scene layer replaces with hand-built geometry: the
        TKTS booth in Duffy Square, for instance, is compiled as a 5 m shop box
        whose volume contains the red glass steps built on top of it. The
        app registers such footprints before the first tile is read, and
        makeBuildings() drops the matching records (matched by footprint
        centroid, height and area, so a tower that happens to stand on the
        same spot is never removed).

        Coordinates are the tile world system (x east, y north, z up). */
    class OSGVERSE_RW_EXPORT Ctl1BuildingFilter
    {
    public:
        static void addSkip(float x, float y, float radius, float maxHeight, float maxArea);
        static void clear();
        static bool shouldSkip(float x, float y, float height, float area);
    };
}

#endif
