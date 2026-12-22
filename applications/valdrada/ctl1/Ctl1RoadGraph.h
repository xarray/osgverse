#ifndef OSGVERSE_CTL1_ROAD_GRAPH_H
#define OSGVERSE_CTL1_ROAD_GRAPH_H

#include <osg/Referenced>
#include <osg/ref_ptr>
#include <osg/Vec2>
#include <osg/Vec3>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace osgVerse
{
    // Simulation road-network data decoded from CTL1 tiles (24B records).
    struct Ctl1RoadRecord
    {
        unsigned int start; unsigned short len;
        unsigned char rclass; signed char oneway; float width;
        unsigned char lanes, park, level, speed;
        unsigned short nameIdx; float mouthA, mouthB; unsigned int segId;
        bool noTraffic() const { return (rclass & 0x80) != 0; }
        unsigned char roadClass() const { return rclass & 0x7f; }
    };

    struct Ctl1RoadEdge
    {
        unsigned int id;
        std::vector<osg::Vec3> pts;
        std::vector<float> cum;
        float length, width, speed, mouthA, mouthB;
        int lanes, level;
        signed char oneway;
        unsigned char rclass;
        unsigned int segId;
        std::string name;
        long long nodeA, nodeB;
        unsigned char park;   // 0 none, 1 one kerb, 2 both kerbs
        // CSCL marks non-vehicular records (pedestrian streets such as the
        // Broadway plaza, park paths) with bit 7 of rclass. They are kept for
        // the ground/furniture layers, but no traffic is ever placed on them.
        bool pedestrian;
        Ctl1RoadEdge() : id(0), length(0), width(0), speed(0), mouthA(0), mouthB(0),
                         lanes(1), level(0), oneway(0), rclass(0), segId(0),
                         nodeA(-1), nodeB(-1), park(0), pedestrian(false) {}
    };

    struct Ctl1RoadNode
    {
        long long key;
        osg::Vec3 pos;
        bool signal;
        std::vector<std::pair<unsigned int, int> > out;  // (edgeId, dir)
        Ctl1RoadNode() : key(-1), signal(false) {}
    };

    // Global road network that accumulates per-tile segments. Nodes are keyed
    // canonically (1m quantisation) so edges from neighbouring tiles join up.
    class Ctl1RoadGraphManager : public osg::Referenced
    {
    public:
        static Ctl1RoadGraphManager* instance();

        void addSegment(unsigned int tileId, const std::vector<Ctl1RoadEdge>& edges,
                        const std::vector<Ctl1RoadNode>& nodes);
        void removeSegment(unsigned int tileId);
        void clear();

        size_t getEdgeCount() const { return _edges.size(); }
        size_t getNodeCount() const { return _nodes.size(); }
        const std::vector<Ctl1RoadEdge>& getEdges() const { return _edges; }
        const std::vector<Ctl1RoadNode>& getNodes() const { return _nodes; }

        // Look up a node by canonical key; returns NULL if unknown.
        const Ctl1RoadNode* findNode(long long key) const;
        // Sample an edge at arc-length distance d; returns false if out of range.
        bool sampleEdge(unsigned int edgeId, float d, osg::Vec3& pos, osg::Vec2& dir) const;

        // Serialises tile paging (add/removeSegment from the pager thread) against
        // frame-side readers of getEdges()/getNodes().
        std::recursive_mutex& mutex() const { return _mutex; }

    protected:
        Ctl1RoadGraphManager() {}
        virtual ~Ctl1RoadGraphManager() {}

        mutable std::recursive_mutex _mutex;
        std::vector<Ctl1RoadEdge> _edges;
        std::vector<Ctl1RoadNode> _nodes;
        std::map<long long, unsigned int> _nodeIndex;
        std::map<unsigned int, std::vector<unsigned int> > _tileEdges;
        std::map<unsigned int, std::vector<Ctl1RoadNode> > _tileNodes;
    };
}

#endif
