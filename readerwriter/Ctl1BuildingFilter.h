#ifndef OSGVERSE_CTL1_BUILDING_FILTER_H
#define OSGVERSE_CTL1_BUILDING_FILTER_H

#include <osg/Vec2>
#include <readerwriter/Export.h>
#include <vector>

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

    /** One compiled building record handed back to the app: its footprint ring
        in world coordinates (x east, y north), its base elevation and height. */
    struct Ctl1BuildingInfo
    {
        std::vector<osg::Vec2> ring;
        float baseY, height;
        unsigned char style;
        float colorVar;
        Ctl1BuildingInfo() : baseY(0.0f), height(0.0f), style(0), colorVar(0.0f) {}
    };

    /** Collects the compiled building records whose centroid lies in one of the
        registered rectangles, so a scene layer can dress the real frontages it
        has no other way of seeing: the Times Square billboards pick the tall
        faces looking onto the square exactly as the client does at runtime.

        The tiles stream in as the DatabasePager runs, so a layer built from
        these records asks getRevision() and rebuilds when it changes. */
    class OSGVERSE_RW_EXPORT Ctl1BuildingCollector
    {
    public:
        static void addRegion(float x0, float y0, float x1, float y1);
        static void clear();
        static void collect(const std::vector<osg::Vec2>& ring, float baseY, float height,
                            unsigned char style, float colorVar);

        static const std::vector<Ctl1BuildingInfo>& getBuildings();
        /** Increases whenever a new record is added (a re-read tile is deduped). */
        static unsigned int getRevision();
    };
}

#endif
