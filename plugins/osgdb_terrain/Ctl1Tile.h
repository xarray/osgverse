#ifndef OSGVERSE_CTL1_TILE_H
#define OSGVERSE_CTL1_TILE_H

#include <osg/Geode>
#include <osg/Vec2>
#include <osg/Vec4>
#include <osgDB/ReaderWriter>
#include <istream>
#include <map>
#include <string>
#include <vector>

namespace osgVerseCtl1
{
    // The valdrada compiled city tile format (magic 'CTL1'): a tiny container of
    //   magic u32 LE | headerLen u32 LE | header JSON (UTF-8, padded to 4) | sections
    // written by client/tools/pipeline/binio.mjs and read by the WebGL client in
    // client/src/world/tiledata.js (parseTile). A 512m tile holds a carved terrain
    // heightfield (res+1)^2, unindexed triangle soups of ground material sections
    // (asphalt, sidewalk, ...), and procedural building records (2D footprint rings
    // + parameters; the client extrudes them at runtime, so do we here).
    struct Section
    {
        std::string name, type;
        unsigned int offset, bytes, length;
        Section() : offset(0), bytes(0), length(0) {}
    };

    struct Tile
    {
        int v, tx, tz, res;
        double origin[2];              // [x0, z0] world planar metres of tile corner
        std::vector<std::string> names;  // street-name table (roads refer by nameIdx)
        std::vector<std::vector<double>> nodes;  // junction nodes [x, z, kind]
        std::vector<unsigned char> buffer;
        std::map<std::string, Section> sections;
        unsigned int headerBase;  // offset of the sections area within buffer

        Tile() : v(0), tx(0), tz(0), res(32), headerBase(0)
        { origin[0] = origin[1] = 0.0; }

        template<typename T> const T* data(const std::string& name, size_t& count) const;
    };

    bool load(std::istream& in, Tile& tile);

    // Builds the whole tile as a Geode of separate geometries: terrain grid,
    // ground material sections, extruded buildings. Vertices use osgVerse
    // Z-up coordinates: X = ox + x, Y = -(oz + z), Z = elevation.
    osg::Geode* buildGeode(const Tile& tile);

    // Terrain heightfield only, for the TileManager handler path
    osg::Geometry* buildTerrainGeometry(const Tile& tile);
}

#endif
