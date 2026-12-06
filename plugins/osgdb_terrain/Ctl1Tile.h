#ifndef OSGVERSE_CTL1_TILE_H
#define OSGVERSE_CTL1_TILE_H

#include <osg/Geode>
#include <osg/Vec2>
#include <osg/Vec4>
#include <osgDB/ReaderWriter>
#include <readerwriter/Ctl1RoadGraph.h>
#include <istream>
#include <map>
#include <string>
#include <vector>

namespace osgVerseCtl1
{
    // The valdrada compiled city tile format (container magic '1LTC', i.e. "CTL1"
    // written reversed): magic u32 LE | headerLen u32 LE | header JSON (UTF-8,
    // padded to 4) | sections. Two header schemas share the container:
    //   near tile (512m, written by client/tools/pipeline/compile.mjs): v/tx/tz/res/
    //     origin + terrain heightfield (res+1)^2, unindexed triangle soups of ground
    //     material sections, procedural building records; read by tiledata.js
    //   macro tile (2048m far LoD, header has mx/mz/scale instead): pos (Int16 x3,
    //     quantized by 'scale' metres), col (Uint8 x4 sRGB) triangle soup of the far
    //     city and terr (Float32 (33)^2 ground relief); read by world/streamer.js
    //     _fetchMacro (metres = raw * scale, drawn with position * uScale = 1/scale)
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
        // Macro (far LoD) schema fields; isMacro is set when the header has mx/mz/scale
        bool isMacro;
        int mx, mz;
        double scale;  // metres per pos Int16 unit (always 0.125 in current data)

        Tile() : v(0), tx(0), tz(0), res(32), headerBase(0), isMacro(false), mx(0), mz(0), scale(1.0)
        { origin[0] = origin[1] = 0.0; }

        template<typename T> const T* data(const std::string& name, size_t& count) const
        {
            std::map<std::string, Section>::const_iterator itr = sections.find(name);
            if (itr == sections.end() || itr->second.bytes == 0) { count = 0; return NULL; }
            count = itr->second.length;
            return reinterpret_cast<const T*>(&(buffer[0]) + headerBase + itr->second.offset);
        }
    };

    bool load(std::istream& in, Tile& tile);

    // ---- Road graph (simulation foundation) ---------------------------------
    // Road graph data structures are defined in readerwriter/Ctl1RoadGraph.h
    // and shared with the global Ctl1RoadGraphManager singleton.
    typedef osgVerse::Ctl1RoadRecord RoadRecord;
    typedef osgVerse::Ctl1RoadEdge RoadEdge;
    typedef osgVerse::Ctl1RoadNode RoadNode;

    struct RoadGraph
    {
        std::vector<RoadEdge> edges;
        std::vector<RoadNode> nodes;
    };

    // Parse all 24-byte road records with full field decoding.
    bool parseRoadRecords(const Tile& tile, std::vector<RoadRecord>& out);
    // Build the per-tile graph: edges (world polylines + cum table), canonical
    // nodes (6m grid / 12m snap / 3m height gate), and junction out-lists.
    RoadGraph buildRoadGraph(const Tile& tile);
    // Canonical node key for a world position (matches client _canon).
    long long roadNodeKey(float x, float y, float z);

    // Builds the whole tile as a Geode of separate geometries: terrain grid,
    // ground material sections, extruded buildings (near schema), or the far
    // city triangle soup + ground relief grid (macro schema). Vertices use
    // osgVerse Z-up coordinates: X = ox + x, Y = -(oz + z), Z = elevation.
    osg::Geode* buildGeode(const Tile& tile);

    // Terrain heightfield only, for the TileManager handler path (both schemas)
    osg::Geometry* buildTerrainGeometry(const Tile& tile);
}

#endif
