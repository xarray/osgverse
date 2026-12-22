#include "Ctl1RoadGraph.h"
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
        std::lock_guard<std::recursive_mutex> lock(_mutex);
        removeSegment(tileId);
        std::vector<unsigned int> addedEdges;
        // Merge nodes: existing canonical key wins; new nodes are appended.
        // Local out-lists are deliberately ignored - only the global manager
        // knows the final edge ids after all tiles have been remapped.
        for (size_t i = 0; i < nodes.size(); ++i)
        {
            const Ctl1RoadNode& n = nodes[i];
            std::map<long long, unsigned int>::iterator itr = _nodeIndex.find(n.key);
            if (itr == _nodeIndex.end())
            {
                unsigned int idx = (unsigned int)_nodes.size();
                _nodes.push_back(n);
                _nodes.back().out.clear();
                _nodeIndex[n.key] = idx;
            }
            else if (n.signal) _nodes[itr->second].signal = true;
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
        std::vector<Ctl1RoadNode> stored = nodes;
        for (size_t i = 0; i < stored.size(); ++i) stored[i].out.clear();
        _tileNodes[tileId] = stored;
    }

    void Ctl1RoadGraphManager::removeSegment(unsigned int tileId)
    {
        std::lock_guard<std::recursive_mutex> lock(_mutex);
        std::map<unsigned int, std::vector<unsigned int> >::iterator itr = _tileEdges.find(tileId);
        _tileNodes.erase(tileId);
        if (itr == _tileEdges.end()) return;
        const std::vector<unsigned int> ids = itr->second;

        // Compact surviving edges and remap their ids (and every other tile's
        // edge list) before rebuilding the node table.
        std::map<unsigned int, unsigned int> oldToNew;
        std::vector<Ctl1RoadEdge> compact;
        for (size_t i = 0; i < _edges.size(); ++i)
        {
            if (std::find(ids.begin(), ids.end(), (unsigned int)i) != ids.end()) continue;
            oldToNew[(unsigned int)i] = (unsigned int)compact.size();
            _edges[i].id = (unsigned int)compact.size();
            compact.push_back(_edges[i]);
        }
        std::map<unsigned int, std::vector<unsigned int> > remainingTileEdges;
        for (std::map<unsigned int, std::vector<unsigned int> >::const_iterator t = _tileEdges.begin();
             t != _tileEdges.end(); ++t)
        {
            if (t->first == tileId) continue;
            std::vector<unsigned int> remapped;
            for (size_t i = 0; i < t->second.size(); ++i)
            {
                std::map<unsigned int, unsigned int>::const_iterator mi = oldToNew.find(t->second[i]);
                if (mi != oldToNew.end()) remapped.push_back(mi->second);
            }
            remainingTileEdges[t->first] = remapped;
        }

        // Rebuild nodes from the node snapshots still owned by loaded tiles.
        // This drops orphaned nodes and stale signal flags together with edges.
        std::map<long long, Ctl1RoadNode> rebuilt;
        for (std::map<unsigned int, std::vector<Ctl1RoadNode> >::const_iterator t = _tileNodes.begin();
             t != _tileNodes.end(); ++t)
            for (size_t i = 0; i < t->second.size(); ++i)
            {
                const Ctl1RoadNode& src = t->second[i];
                std::map<long long, Ctl1RoadNode>::iterator ni = rebuilt.find(src.key);
                if (ni == rebuilt.end())
                {
                    Ctl1RoadNode n; n.key = src.key; n.pos = src.pos; n.signal = src.signal;
                    rebuilt[src.key] = n;
                }
                else if (src.signal) ni->second.signal = true;
            }
        for (size_t i = 0; i < compact.size(); ++i)
        {
            Ctl1RoadEdge& e = compact[i];
            if (!rebuilt.count(e.nodeA))
            {
                Ctl1RoadNode n; n.key = e.nodeA;
                n.pos = e.pts.empty() ? osg::Vec3(0.0f, 0.0f, 0.0f) : e.pts.front();
                rebuilt[e.nodeA] = n;
            }
            if (!rebuilt.count(e.nodeB))
            {
                Ctl1RoadNode n; n.key = e.nodeB;
                n.pos = e.pts.empty() ? osg::Vec3(0.0f, 0.0f, 0.0f) : e.pts.back();
                rebuilt[e.nodeB] = n;
            }
            rebuilt[e.nodeA].out.push_back(std::make_pair(e.id, 1));
            rebuilt[e.nodeB].out.push_back(std::make_pair(e.id, -1));
        }
        _nodes.clear(); _nodeIndex.clear();
        for (std::map<long long, Ctl1RoadNode>::const_iterator ni = rebuilt.begin();
             ni != rebuilt.end(); ++ni)
        {
            _nodeIndex[ni->first] = (unsigned int)_nodes.size();
            _nodes.push_back(ni->second);
        }
        _edges = compact;
        _tileEdges = remainingTileEdges;
    }

    void Ctl1RoadGraphManager::clear()
    {
        std::lock_guard<std::recursive_mutex> lock(_mutex);
        _edges.clear(); _nodes.clear(); _nodeIndex.clear(); _tileEdges.clear(); _tileNodes.clear();
    }

    const Ctl1RoadNode* Ctl1RoadGraphManager::findNode(long long key) const
    {
        std::lock_guard<std::recursive_mutex> lock(_mutex);
        std::map<long long, unsigned int>::const_iterator itr = _nodeIndex.find(key);
        return itr == _nodeIndex.end() ? NULL : &_nodes[itr->second];
    }

    bool Ctl1RoadGraphManager::sampleEdge(unsigned int edgeId, float d,
                                          osg::Vec3& pos, osg::Vec2& dir) const
    {
        std::lock_guard<std::recursive_mutex> lock(_mutex);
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
