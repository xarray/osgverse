#include <readerwriter/Ctl1RoadGraph.h>
#include <osg/Math>
#include <algorithm>

namespace osgVerse
{
    Ctl1RoadGraphManager* Ctl1RoadGraphManager::instance()
    {
        static osg::ref_ptr<Ctl1RoadGraphManager> s_instance = new Ctl1RoadGraphManager;
        return s_instance.get();
    }

    void Ctl1RoadGraphManager::addSegment(unsigned int tileId,
        const std::vector<Ctl1RoadEdge>& edges, const std::vector<Ctl1RoadNode>& nodes)
    {
        removeSegment(tileId);
        std::vector<unsigned int> addedEdges;
        // Merge nodes: existing canonical key wins; new nodes are appended.
        for (size_t i = 0; i < nodes.size(); ++i)
        {
            const Ctl1RoadNode& n = nodes[i];
            std::map<long long, unsigned int>::iterator itr = _nodeIndex.find(n.key);
            if (itr == _nodeIndex.end())
            {
                unsigned int idx = (unsigned int)_nodes.size();
                _nodes.push_back(n);
                _nodeIndex[n.key] = idx;
            }
            else
            {
                Ctl1RoadNode& dst = _nodes[itr->second];
                if (n.signal) dst.signal = true;
                dst.out.insert(dst.out.end(), n.out.begin(), n.out.end());
            }
        }
        // Merge edges with globally unique ids.
        for (size_t i = 0; i < edges.size(); ++i)
        {
            Ctl1RoadEdge e = edges[i];
            e.id = (unsigned int)_edges.size();
            unsigned int idx = (unsigned int)_edges.size();
            _edges.push_back(e);
            addedEdges.push_back(idx);
            // Rewire endpoint out-lists from local ids to global ids.
            if (_nodeIndex.count(e.nodeA))
            {
                Ctl1RoadNode& na = _nodes[_nodeIndex[e.nodeA]];
                na.out.push_back(std::make_pair(e.id, 1));
            }
            if (_nodeIndex.count(e.nodeB))
            {
                Ctl1RoadNode& nb = _nodes[_nodeIndex[e.nodeB]];
                nb.out.push_back(std::make_pair(e.id, -1));
            }
        }
        _tileEdges[tileId] = addedEdges;
    }

    void Ctl1RoadGraphManager::removeSegment(unsigned int tileId)
    {
        std::map<unsigned int, std::vector<unsigned int> >::iterator itr = _tileEdges.find(tileId);
        if (itr == _tileEdges.end()) return;
        const std::vector<unsigned int>& ids = itr->second;
        // Collect node keys referenced by the removed edges.
        std::vector<long long> keys;
        for (size_t i = 0; i < ids.size(); ++i)
        {
            if (ids[i] >= _edges.size()) continue;
            const Ctl1RoadEdge& e = _edges[ids[i]];
            keys.push_back(e.nodeA); keys.push_back(e.nodeB);
        }
        // Remove out-list entries whose edge id is in the removed set.
        for (size_t i = 0; i < keys.size(); ++i)
        {
            std::map<long long, unsigned int>::iterator ni = _nodeIndex.find(keys[i]);
            if (ni == _nodeIndex.end()) continue;
            Ctl1RoadNode& n = _nodes[ni->second];
            n.out.erase(std::remove_if(n.out.begin(), n.out.end(),
                [&ids](const std::pair<unsigned int, int>& p)
                { return std::find(ids.begin(), ids.end(), p.first) != ids.end(); }), n.out.end());
        }
        // Compact edges: rebuild array, remap ids, update out-lists.
        std::map<unsigned int, unsigned int> oldToNew;
        std::vector<Ctl1RoadEdge> compact;
        for (size_t i = 0; i < _edges.size(); ++i)
        {
            if (std::find(ids.begin(), ids.end(), (unsigned int)i) != ids.end()) continue;
            oldToNew[(unsigned int)i] = (unsigned int)compact.size();
            _edges[i].id = (unsigned int)compact.size();
            compact.push_back(_edges[i]);
        }
        _edges = compact;
        for (size_t i = 0; i < _nodes.size(); ++i)
            for (size_t j = 0; j < _nodes[i].out.size(); ++j)
            {
                std::map<unsigned int, unsigned int>::iterator mi = oldToNew.find(_nodes[i].out[j].first);
                if (mi != oldToNew.end()) _nodes[i].out[j].first = mi->second;
            }
        _tileEdges.erase(itr);
    }

    void Ctl1RoadGraphManager::clear()
    {
        _edges.clear(); _nodes.clear(); _nodeIndex.clear(); _tileEdges.clear();
    }

    const Ctl1RoadNode* Ctl1RoadGraphManager::findNode(long long key) const
    {
        std::map<long long, unsigned int>::const_iterator itr = _nodeIndex.find(key);
        return itr == _nodeIndex.end() ? NULL : &_nodes[itr->second];
    }

    bool Ctl1RoadGraphManager::sampleEdge(unsigned int edgeId, float d,
                                          osg::Vec3& pos, osg::Vec2& dir) const
    {
        if (edgeId >= _edges.size()) return false;
        const Ctl1RoadEdge& e = _edges[edgeId];
        if (e.cum.size() != e.pts.size() || e.pts.size() < 2) return false;
        d = osg::clampBetween(d, 0.0f, e.length);
        for (size_t i = 1; i < e.cum.size(); ++i)
        {
            if (d > e.cum[i] && i + 1 < e.cum.size()) continue;
            float segLen = e.cum[i] - e.cum[i-1];
            float t = segLen > 1e-5f ? (d - e.cum[i-1]) / segLen : 0.0f;
            pos = e.pts[i-1] + (e.pts[i] - e.pts[i-1]) * t;
            osg::Vec3 dd = e.pts[i] - e.pts[i-1];
            float dl = dd.length();
            dir.set(dl > 1e-5f ? dd.x()/dl : 1.0f, dl > 1e-5f ? dd.y()/dl : 0.0f);
            return true;
        }
        return false;
    }
}
