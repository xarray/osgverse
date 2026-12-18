#include "NaniteGeometry.h"
#include <osg/io_utils>
#include <osg/Notify>
#include <osg/Timer>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <map>

#include <meshoptimizer/meshoptimizer.h>
#define CLUSTERLOD_IMPLEMENTATION
#include <meshoptimizer/clusterlod.h>

namespace osgVerse
{
    NaniteGeometry::NaniteGeometry()
    {
        _boundingBox.init();
    }

    bool NaniteGeometry::build(const std::vector<NaniteVertex>& vertices,
                               const std::vector<unsigned int>& indices,
                               size_t maxTriangles, bool verbose)
    {
        static const float attributeWeights[3] = { 0.5f, 0.5f, 0.5f };
        if (vertices.empty() || indices.empty())
        {
            OSG_WARN << "[Nanite] Empty mesh, nothing to build" << std::endl;
            return false;
        }

        _sourceVertices = vertices;
        _sourceIndices = indices;
        _clusterIndices.clear();
        _clusters.clear();
        _groups.clear();
        _boundingBox.init();
        for (size_t i = 0; i < vertices.size(); ++i)
            _boundingBox.expandBy(osg::Vec3(vertices[i].px, vertices[i].py, vertices[i].pz));

        clodMesh mesh = {};
        mesh.indices = indices.data();
        mesh.index_count = indices.size();
        mesh.vertex_count = vertices.size();
        mesh.vertex_positions = &vertices[0].px;
        mesh.vertex_positions_stride = sizeof(NaniteVertex);
        mesh.vertex_attributes = &vertices[0].nx;
        mesh.vertex_attributes_stride = sizeof(NaniteVertex);
        mesh.attribute_weights = attributeWeights;
        mesh.attribute_count = 3;
        mesh.attribute_protect_mask = (1 << 3) | (1 << 4);  // protect UV seams (tx/ty)

        clodConfig config = clodDefaultConfig(maxTriangles);
        osg::Timer_t t0 = osg::Timer::instance()->tick();
        clodBuild(config, mesh, [&](clodGroup group, const clodCluster* clusterList, size_t clusterCount) -> int
        {
            int groupIndex = int(_groups.size());
            NaniteGroup gi;
            gi.depth = group.depth;
            gi.center[0] = group.simplified.center[0];
            gi.center[1] = group.simplified.center[1];
            gi.center[2] = group.simplified.center[2];
            gi.radius = group.simplified.radius;
            gi.error = group.simplified.error;
            _groups.push_back(gi);

            for (size_t i = 0; i < clusterCount; ++i)
            {
                const clodCluster& c = clusterList[i];
                NaniteCluster ci;
                ci.refined = c.refined;
                ci.group = groupIndex;
                ci.level = group.depth;
                ci.kind = 0;
                ci.triangleCount = unsigned(c.index_count / 3);
                ci.center[0] = c.bounds.center[0];
                ci.center[1] = c.bounds.center[1];
                ci.center[2] = c.bounds.center[2];
                ci.radius = c.bounds.radius;

                // c.indices points into clusterlod's internal storage and is only valid during
                // this callback, so copy it out into our flat cluster index store right now
                ci.indexOffset = unsigned(_clusterIndices.size());
                _clusterIndices.insert(_clusterIndices.end(), c.indices, c.indices + c.index_count);
                _clusters.push_back(ci);
            }
            return groupIndex;
        });

        double time = osg::Timer::instance()->delta_s(t0, osg::Timer::instance()->tick());
        if (verbose) printStats(time);
        return !_groups.empty();
    }

    float NaniteGeometry::screenError(const NaniteGroup& g, const osg::Vec3& eye, float proj, float znear)
    {
        osg::Vec3 d = osg::Vec3(g.center[0], g.center[1], g.center[2]) - eye;
        float dist = d.length() - g.radius;
        return g.error / std::max(dist, znear) * (proj * 0.5f);
    }

    void NaniteGeometry::collectCutByView(const osg::Vec3& eye, float proj, float znear,
                                          float threshold, std::vector<unsigned int>& out) const
    {
        out.clear();
        for (size_t i = 0; i < _clusters.size(); ++i)
        {
            const NaniteCluster& c = _clusters[i];
            const NaniteGroup& g = _groups[c.group];
            bool refinedReady = (c.refined < 0) ||
                (screenError(_groups[c.refined], eye, proj, znear) <= threshold);
            if (refinedReady && screenError(g, eye, proj, znear) > threshold)
                out.push_back(unsigned(i));
        }
    }

    void NaniteGeometry::collectCutByLevel(int level, std::vector<unsigned int>& out) const
    {
        out.clear();
        for (size_t i = 0; i < _clusters.size(); ++i)
        {
            const NaniteGroup& g = _groups[_clusters[i].group];
            if (g.depth == level || (g.depth < level && g.error == FLT_MAX))
                out.push_back(unsigned(i));
        }
    }

    void NaniteGeometry::collectCutByError(float maxError, std::vector<unsigned int>& out) const
    {
        out.clear();
        for (size_t i = 0; i < _clusters.size(); ++i)
        {
            const NaniteCluster& c = _clusters[i];
            const NaniteGroup& g = _groups[c.group];
            bool refinedReady = (c.refined < 0) || (_groups[c.refined].error <= maxError);
            if (refinedReady && g.error > maxError)
                out.push_back(unsigned(i));
        }
    }

    std::vector<float> NaniteGeometry::makeFixedCutErrors(int numLevels) const
    {
        std::vector<float> errors;
        if (numLevels < 1) numLevels = 1;
        errors.push_back(0.0f);
        if (numLevels == 1) return errors;

        // Collect candidate error thresholds from all finite groups
        std::vector<float> candidates;
        candidates.reserve(_groups.size());
        for (size_t i = 0; i < _groups.size(); ++i)
        {
            float e = _groups[i].error;
            if (e > 0.0f && e < FLT_MAX * 0.5f) candidates.push_back(e);
        }
        if (candidates.empty()) return errors;
        std::sort(candidates.begin(), candidates.end());
        candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());

        // Each cluster contributes triangles while its own error <= threshold < parent error.
        // Sweep the threshold events once to get the triangle count of every candidate cut.
        struct SweepEvent
        {
            SweepEvent(float e, long long d) : error(e), delta(d) {}
            float error; long long delta;
        };
        std::vector<SweepEvent> events;
        events.reserve(_clusters.size() * 2);
        long long totalTriangles = 0;
        for (size_t i = 0; i < _clusters.size(); ++i)
        {
            const NaniteCluster& c = _clusters[i];
            float own = getClusterOwnError(unsigned(i));
            float parent = _groups[c.group].error;
            long long tris = c.triangleCount;
            totalTriangles += tris;
            if (parent <= own) continue;
            events.push_back(SweepEvent(own, tris));
            if (parent < FLT_MAX * 0.5f) events.push_back(SweepEvent(parent, -tris));
        }
        std::stable_sort(events.begin(), events.end(),
            [](const SweepEvent& a, const SweepEvent& b) { return a.error < b.error; });

        std::vector<long long> cutTriangles(candidates.size(), 0);
        long long activeTriangles = 0;
        size_t eventIndex = 0;
        for (size_t i = 0; i < candidates.size(); ++i)
        {
            while (eventIndex < events.size() && events[eventIndex].error <= candidates[i])
            {
                activeTriangles += events[eventIndex].delta;
                eventIndex++;
            }
            cutTriangles[i] = activeTriangles;
        }

        // Pick up to numLevels-1 cuts that roughly follow a geometric triangle-count
        // schedule and drop near-duplicate levels (less than 25% triangle reduction).
        double lastTriangles = double(totalTriangles);
        float lastError = 0.0f;
        for (int k = 1; k < numLevels; ++k)
        {
            double target = double(totalTriangles) * std::pow(0.25, double(k));
            double bestScore = 1e30; size_t best = candidates.size();
            for (size_t i = 0; i < candidates.size(); ++i)
            {
                if (candidates[i] <= lastError) continue;
                long long tris = cutTriangles[i];
                if (tris <= 0 || double(tris) > lastTriangles * 0.75) continue;
                double score = std::fabs(std::log(double(tris) / target));
                if (score < bestScore) { bestScore = score; best = i; }
            }
            if (best == candidates.size()) break;
            errors.push_back(candidates[best]);
            lastError = candidates[best];
            lastTriangles = double(cutTriangles[best]);
        }
        return errors;
    }

    NaniteCutMesh NaniteGeometry::buildCutMesh(const std::vector<unsigned int>& cut) const
    {
        NaniteCutMesh result;
        result.clusterList = cut;
        size_t totalTriangles = 0;
        for (size_t i = 0; i < cut.size(); ++i)
            totalTriangles += _clusters[cut[i]].triangleCount;
        result.triangles = unsigned(totalTriangles);
        result.indices.reserve(totalTriangles * 3);
        result.vertices.reserve(std::min<size_t>(totalTriangles * 2 + 64, totalTriangles * 3));
        result.clusterIds.reserve(result.vertices.capacity());
        result.levels.reserve(result.vertices.capacity());

        const unsigned int INVALID = 0xffffffffu;
        std::vector<unsigned int> localMap(_sourceVertices.size(), INVALID);
        std::vector<unsigned int> touched;
        touched.reserve(256);

        for (size_t ci = 0; ci < cut.size(); ++ci)
        {
            unsigned int cid = cut[ci];
            const NaniteCluster& c = _clusters[cid];
            touched.clear();
            const unsigned int* indices = &_clusterIndices[c.indexOffset];
            size_t indexCount = size_t(c.triangleCount) * 3;
            for (size_t k = 0; k < indexCount; ++k)
            {
                unsigned int gv = indices[k];
                unsigned int lv = localMap[gv];
                if (lv == INVALID)
                {
                    lv = unsigned(result.vertices.size());
                    localMap[gv] = lv;
                    touched.push_back(gv);
                    result.vertices.push_back(_sourceVertices[gv]);
                    result.clusterIds.push_back(cid);
                    result.levels.push_back(c.level);
                }
                result.indices.push_back(lv);
            }
            for (size_t i = 0; i < touched.size(); ++i)
                localMap[touched[i]] = INVALID;
        }
        return result;
    }

    float NaniteGeometry::getClusterOwnError(unsigned int clusterId) const
    {
        const NaniteCluster& c = _clusters[clusterId];
        return (c.refined < 0) ? 0.0f : _groups[c.refined].error;
    }

    float NaniteGeometry::getClusterParentError(unsigned int clusterId) const
    {
        const NaniteCluster& c = _clusters[clusterId];
        return _groups[c.group].error;
    }

    void NaniteGeometry::printStats(double seconds) const
    {
        struct LevelStats
        {
            LevelStats() : groups(0), clusters(0), triangles(0), terminal(0), radiusSum(0.0) {}
            size_t groups, clusters, triangles, terminal;
            double radiusSum;
        };
        std::map<int, LevelStats> stats;
        for (size_t i = 0; i < _groups.size(); ++i)
        {
            LevelStats& s = stats[_groups[i].depth];
            s.groups++;
            if (_groups[i].error == FLT_MAX) s.terminal++;
        }
        for (size_t i = 0; i < _clusters.size(); ++i)
        {
            LevelStats& s = stats[_clusters[i].level];
            s.clusters++;
            s.triangles += _clusters[i].triangleCount;
            s.radiusSum += _clusters[i].radius;
        }

        std::printf("[Nanite] Cluster DAG baked in %.3fs: %d groups, %d clusters, %d vertices, %d triangles\n",
                    seconds, int(_groups.size()), int(_clusters.size()),
                    int(_sourceVertices.size()), int(_sourceIndices.size() / 3));
        std::printf("  %-4s %9s %11s %8s %9s %8s %11s\n",
                    "lod", "clusters", "triangles", "tri/cl", "groups", "stuck", "radius/cl");
        for (std::map<int, LevelStats>::const_iterator it = stats.begin(); it != stats.end(); ++it)
        {
            const LevelStats& s = it->second;
            double inv = 1.0 / double(s.clusters);
            std::printf("  %-4d %9d %11d %8.1f %9d %8d %11.3f (%.1f%% stuck)\n",
                        it->first, int(s.clusters), int(s.triangles), double(s.triangles) * inv,
                        int(s.groups), int(s.terminal), s.radiusSum * inv,
                        double(s.terminal) / double(s.groups) * 100.0);
        }
        std::fflush(stdout);
    }
}
