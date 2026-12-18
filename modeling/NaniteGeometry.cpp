#include "NaniteGeometry.h"
#include <osg/io_utils>
#include <osg/Notify>
#include <osg/Timer>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <map>
#include <utility>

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

    bool NaniteGeometry::build(const std::vector<NaniteVertex>& vertices,
                               const std::vector<unsigned int>& indices,
                               const NaniteBuildOptions& options)
    {
        return build(vertices, indices, options.maxTriangles, options.verbose);
    }

    static void buildChunkFromTriangleList(
        const std::vector<NaniteVertex>& vertices, const std::vector<unsigned int>& indices,
        const std::vector<unsigned int>& triangleIds, size_t maxTriangles,
        std::vector<unsigned int>& remap, std::vector<unsigned int>& touched,
        std::vector<osg::ref_ptr<NaniteGeometry>>& result)
    {
        if (triangleIds.empty()) return;
        const unsigned int INVALID = 0xffffffffu;
        std::vector<NaniteVertex> subVertices;
        std::vector<unsigned int> subIndices;
        subVertices.reserve(std::min<size_t>(triangleIds.size() * 2 + 16, vertices.size()));
        subIndices.reserve(triangleIds.size() * 3);
        touched.clear();
        for (size_t t = 0; t < triangleIds.size(); ++t)
        {
            size_t base = size_t(triangleIds[t]) * 3;
            for (int c = 0; c < 3; ++c)
            {
                unsigned int gv = indices[base + c];
                unsigned int lv = remap[gv];
                if (lv == INVALID)
                {
                    lv = unsigned(subVertices.size());
                    remap[gv] = lv;
                    touched.push_back(gv);
                    subVertices.push_back(vertices[gv]);
                }
                subIndices.push_back(lv);
            }
        }
        for (size_t i = 0; i < touched.size(); ++i) remap[touched[i]] = INVALID;

        osg::ref_ptr<NaniteGeometry> chunk = new NaniteGeometry;
        if (chunk->build(subVertices, subIndices, maxTriangles, false)) result.push_back(chunk);
    }

    std::vector<osg::ref_ptr<NaniteGeometry>> NaniteGeometry::buildChunks(
        const std::vector<NaniteVertex>& vertices, const std::vector<unsigned int>& indices,
        const NaniteBuildOptions& options)
    {
        std::vector<osg::ref_ptr<NaniteGeometry>> result;
        size_t triangleCount = indices.size() / 3;
        if (vertices.empty() || triangleCount == 0) return result;

        if (options.chunkStrategy == NANITE_CHUNK_NONE || triangleCount < 2)
        {
            osg::ref_ptr<NaniteGeometry> chunk = new NaniteGeometry;
            if (chunk->build(vertices, indices, options.maxTriangles, options.verbose)) result.push_back(chunk);
            return result;
        }

        osg::Timer_t t0 = osg::Timer::instance()->tick();
        VERSE_BOUNDINGBOX_TYPE bb;
        for (size_t i = 0; i < vertices.size(); ++i)
            bb.expandBy(osg::Vec3(vertices[i].px, vertices[i].py, vertices[i].pz));

        // Compute one centroid per triangle, used for both grid cells and octree splits
        std::vector<osg::Vec3> centroids(triangleCount);
        for (size_t t = 0; t < triangleCount; ++t)
        {
            const NaniteVertex& v0 = vertices[indices[t * 3 + 0]];
            const NaniteVertex& v1 = vertices[indices[t * 3 + 1]];
            const NaniteVertex& v2 = vertices[indices[t * 3 + 2]];
            centroids[t].set((v0.px + v1.px + v2.px) / 3.0f,
                             (v0.py + v1.py + v2.py) / 3.0f,
                             (v0.pz + v1.pz + v2.pz) / 3.0f);
        }

        std::vector<std::vector<unsigned int>> cellTriangles;
        if (options.chunkStrategy == NANITE_CHUNK_GRID)
        {
            double bbMin[3] = { bb.xMin(), bb.yMin(), bb.zMin() };
            double bbLen[3] = { bb.xMax() - bb.xMin(), bb.yMax() - bb.yMin(), bb.zMax() - bb.zMin() };
            double maxLen = std::max(bbLen[0], std::max(bbLen[1], bbLen[2]));
            if (maxLen <= 1e-9) maxLen = 1.0;

            int baseResolution = options.gridResolution;
            if (baseResolution <= 0)
            {
                if (options.targetChunkTriangles > 0)
                {
                    size_t target = std::max<size_t>(options.targetChunkTriangles, 1);
                    size_t neededCells = (triangleCount + target - 1) / target;
                    int base = 1;
                    for (; base < 64; ++base)
                    {
                        size_t cells = 1;
                        for (int a = 0; a < 3; ++a)
                            cells *= size_t(std::max(1, int(std::ceil(double(base) * bbLen[a] / maxLen))));
                        if (cells >= neededCells) break;
                    }
                    baseResolution = base;
                }
                else baseResolution = 4;
            }
            int res[3];
            for (int a = 0; a < 3; ++a)
                res[a] = (bbLen[a] <= 1e-9 * maxLen) ? 1 : std::max(1, int(std::ceil(double(baseResolution) * bbLen[a] / maxLen)));

            size_t cellCount = size_t(res[0]) * size_t(res[1]) * size_t(res[2]);
            std::vector<unsigned int> cellIds(triangleCount);
            std::vector<size_t> counts(cellCount, 0);
            for (size_t t = 0; t < triangleCount; ++t)
            {
                int ix = 0, iy = 0, iz = 0;
                if (bbLen[0] > 1e-9 * maxLen)
                    ix = std::min(res[0] - 1, std::max(0, int(std::floor((centroids[t].x() - bbMin[0]) / bbLen[0] * res[0]))));
                if (bbLen[1] > 1e-9 * maxLen)
                    iy = std::min(res[1] - 1, std::max(0, int(std::floor((centroids[t].y() - bbMin[1]) / bbLen[1] * res[1]))));
                if (bbLen[2] > 1e-9 * maxLen)
                    iz = std::min(res[2] - 1, std::max(0, int(std::floor((centroids[t].z() - bbMin[2]) / bbLen[2] * res[2]))));
                unsigned int cell = unsigned((iz * res[1] + iy) * res[0] + ix);
                cellIds[t] = cell; counts[cell]++;
            }

            cellTriangles.resize(cellCount);
            for (size_t c = 0; c < cellCount; ++c) cellTriangles[c].reserve(counts[c]);
            for (size_t t = 0; t < triangleCount; ++t)
                cellTriangles[cellIds[t]].push_back(unsigned(t));
            // Drop empty cells to keep chunk ordering deterministic and compact
            cellTriangles.erase(std::remove_if(cellTriangles.begin(), cellTriangles.end(),
                [](const std::vector<unsigned int>& v) { return v.empty(); }), cellTriangles.end());
        }
        else  // NANITE_CHUNK_OCTREE
        {
            size_t target = options.targetChunkTriangles > 0 ? options.targetChunkTriangles : 131072;
            target = std::max<size_t>(target, options.maxTriangles * 2);
            int maxDepth = std::max(1, options.octreeMaxDepth);
            std::vector<unsigned int> order(triangleCount);
            for (size_t t = 0; t < triangleCount; ++t) order[t] = unsigned(t);
            std::vector<std::pair<size_t, size_t>> leaves;

            struct OctreeSplitter
            {
                const std::vector<osg::Vec3>& centroids;
                std::vector<unsigned int>& order;
                std::vector<std::pair<size_t, size_t>>& leaves;
                size_t target; int maxDepth;
                void split(size_t begin, size_t end, int depth)
                {
                    size_t count = end - begin;
                    if (count <= target || depth >= maxDepth || count < 2)
                    {
                        leaves.push_back(std::make_pair(begin, end));
                        return;
                    }
                    osg::Vec3 lo(FLT_MAX, FLT_MAX, FLT_MAX), hi(-FLT_MAX, -FLT_MAX, -FLT_MAX);
                    for (size_t i = begin; i < end; ++i)
                    {
                        const osg::Vec3& c = centroids[order[i]];
                        lo = osg::Vec3(std::min(lo.x(), c.x()), std::min(lo.y(), c.y()), std::min(lo.z(), c.z()));
                        hi = osg::Vec3(std::max(hi.x(), c.x()), std::max(hi.y(), c.y()), std::max(hi.z(), c.z()));
                    }
                    osg::Vec3 ext = hi - lo;
                    int axis = 0;
                    if (ext.y() > ext.x() && ext.y() >= ext.z()) axis = 1;
                    else if (ext.z() > ext.x() && ext.z() > ext.y()) axis = 2;
                    if (ext[axis] <= 1e-9f)
                    {
                        leaves.push_back(std::make_pair(begin, end));
                        return;
                    }
                    size_t mid = begin + count / 2;
                    std::nth_element(order.begin() + begin, order.begin() + mid, order.begin() + end,
                        [&](unsigned int a, unsigned int b) { return centroids[a][axis] < centroids[b][axis]; });
                    split(begin, mid, depth + 1);
                    split(mid, end, depth + 1);
                }
            };
            OctreeSplitter splitter{ centroids, order, leaves, target, maxDepth };
            splitter.split(0, triangleCount, 0);

            cellTriangles.resize(leaves.size());
            for (size_t i = 0; i < leaves.size(); ++i)
            {
                cellTriangles[i].reserve(leaves[i].second - leaves[i].first);
                for (size_t j = leaves[i].first; j < leaves[i].second; ++j)
                    cellTriangles[i].push_back(order[j]);
            }
        }

        // Materialize sub-meshes and build an independent DAG per non-empty chunk
        std::vector<unsigned int> remap(vertices.size(), 0xffffffffu);
        std::vector<unsigned int> touched;
        for (size_t i = 0; i < cellTriangles.size(); ++i)
            buildChunkFromTriangleList(vertices, indices, cellTriangles[i], options.maxTriangles,
                                       remap, touched, result);

        if (options.verbose)
        {
            double time = osg::Timer::instance()->delta_s(t0, osg::Timer::instance()->tick());
            std::printf("[Nanite] Chunked mesh into %d chunks (%s) in %.3fs\n",
                        int(result.size()),
                        options.chunkStrategy == NANITE_CHUNK_GRID ? "grid" : "octree", time);
            std::fflush(stdout);
        }
        return result;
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

    std::vector<float> NaniteGeometry::makeFixedCutErrors(
        const std::vector<const NaniteGeometry*>& geoms, int numLevels)
    {
        std::vector<float> errors;
        if (numLevels < 1) numLevels = 1;
        errors.push_back(0.0f);
        if (numLevels == 1 || geoms.empty()) return errors;

        // Collect candidate error thresholds from all finite groups of all chunks
        std::vector<float> candidates;
        size_t totalGroupCount = 0, totalClusterCount = 0;
        for (size_t g = 0; g < geoms.size(); ++g)
        {
            if (!geoms[g]) continue;
            totalGroupCount += geoms[g]->_groups.size();
            totalClusterCount += geoms[g]->_clusters.size();
        }
        candidates.reserve(totalGroupCount);
        for (size_t g = 0; g < geoms.size(); ++g)
        {
            if (!geoms[g]) continue;
            for (size_t i = 0; i < geoms[g]->_groups.size(); ++i)
            {
                float e = geoms[g]->_groups[i].error;
                if (e > 0.0f && e < FLT_MAX * 0.5f) candidates.push_back(e);
            }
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
        events.reserve(totalClusterCount * 2);
        long long totalTriangles = 0;
        for (size_t g = 0; g < geoms.size(); ++g)
        {
            const NaniteGeometry* geom = geoms[g];
            if (!geom) continue;
            for (size_t i = 0; i < geom->_clusters.size(); ++i)
            {
                const NaniteCluster& c = geom->_clusters[i];
                float own = geom->getClusterOwnError(unsigned(i));
                float parent = geom->_groups[c.group].error;
                long long tris = c.triangleCount;
                totalTriangles += tris;
                if (parent <= own) continue;
                events.push_back(SweepEvent(own, tris));
                if (parent < FLT_MAX * 0.5f) events.push_back(SweepEvent(parent, -tris));
            }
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
