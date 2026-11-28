#include <osg/Geode>
#include <osg/Math>
#include <osg/PagedLOD>
#include <osg/ValueObject>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>
#include <osgDB/FileUtils>
#include <osgDB/FileNameUtils>
#include <Eigen/Dense>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <ghc/filesystem.hpp>
#include <map>
#include <memory>
#include <sstream>
#include "GaussianTileCreator.h"
#include "Utilities.h"
#include <modeling/GaussianGeometry.h>
#include <modeling/GaussianSimplifier.h>
#include <modeling/Utilities.h>

using namespace osgVerse;

namespace
{

/* ------------------------------- collecting ------------------------------- */

struct CollectSource
{
    GaussianSplatCloud cloud;
    osg::Matrixd matrix;
};

struct WorldTransform
{
    osg::Matrixd matrix;
    Eigen::Matrix3d linear;
    bool similarity;
    double uniformScale;
    osg::Quat rotation;

    WorldTransform(const osg::Matrixd& m) : matrix(m), similarity(false), uniformScale(1.0)
    {
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) linear(r, c) = m(r, c);

        osg::Vec3d c0(linear(0, 0), linear(1, 0), linear(2, 0));
        osg::Vec3d c1(linear(0, 1), linear(1, 1), linear(2, 1));
        osg::Vec3d c2(linear(0, 2), linear(1, 2), linear(2, 2));
        double l0 = c0.length(), l1 = c1.length(), l2 = c2.length();
        double det = c0 * (c1 ^ c2);
        if (l0 > 1e-12 && det > 0.0)
        {
            double eps = 1e-4 * osg::maximum(osg::maximum(l0, l1), l2);
            bool equal = std::abs(l0 - l1) <= eps && std::abs(l0 - l2) <= eps;
            bool orthogonal = std::abs(c0 * c1) <= eps * l0 && std::abs(c0 * c2) <= eps * l0 &&
                              std::abs(c1 * c2) <= eps * l1;
            if (equal && orthogonal)
            {
                osg::Vec3d x = c0 / l0, y = c1 / l1, z = c2 / l2;
                osg::Matrixd rot(x[0], y[0], z[0], 0.0, x[1], y[1], z[1], 0.0,
                                 x[2], y[2], z[2], 0.0, 0.0, 0.0, 0.0, 1.0);
                rotation = rot.getRotate();
                uniformScale = (l0 + l1 + l2) / 3.0;
                similarity = true;
            }
        }
    }

    Eigen::Matrix3d rotationMatrix(const osg::Vec4& q) const  // q is (w, x, y, z)
    {
        double w = q[0], x = q[1], y = q[2], z = q[3];
        double n = std::sqrt(w * w + x * x + y * y + z * z);
        if (n > 1e-20) { w /= n; x /= n; y /= n; z /= n; } else { w = 1.0; x = y = z = 0.0; }
        Eigen::Matrix3d r;
        r << 1.0 - 2.0 * (y * y + z * z), 2.0 * (x * y - w * z), 2.0 * (x * z + w * y),
             2.0 * (x * y + w * z), 1.0 - 2.0 * (x * x + z * z), 2.0 * (y * z - w * x),
             2.0 * (x * z - w * y), 2.0 * (y * z + w * x), 1.0 - 2.0 * (x * x + y * y);
        return r;
    }
};

/* Transform a splat to world space. The similarity fast path is exact for the common
   rotation/uniform-scale case; otherwise the covariance is transformed and re-decomposed. */
static void transformSplat(const WorldTransform& wt, const osg::Vec3& pos, const osg::Vec3& scale,
                           const osg::Vec4& rot, osg::Vec3& outPos, osg::Vec3& outScale,
                           osg::Vec4& outRot)
{
    outPos = pos * wt.matrix;
    if (wt.similarity)
    {
        osg::Quat q(rot[1], rot[2], rot[3], rot[0]);
        q = wt.rotation * q;
        double ql = q.length(); if (ql > 1e-20) q /= ql; else q.set(1.0, 0.0, 0.0, 0.0);
        outScale = scale * (float)wt.uniformScale;
        outRot.set(q.w(), q.x(), q.y(), q.z());
        return;
    }

    double s0 = osg::maximum((double)scale[0], 1e-12), s1 = osg::maximum((double)scale[1], 1e-12);
    double s2 = osg::maximum((double)scale[2], 1e-12);
    Eigen::Matrix3d R = wt.rotationMatrix(rot);
    Eigen::Matrix3d C = R * Eigen::Vector3d(s0 * s0, s1 * s1, s2 * s2).asDiagonal() * R.transpose();
    Eigen::Matrix3d Ct = wt.linear * C * wt.linear.transpose();
    Ct = 0.5 * (Ct + Ct.transpose());

    Eigen::SelfAdjointEigenSolver<Eigen::Matrix3d> solver(Ct);
    if (solver.info() != Eigen::Success)
    {
        outScale = scale * (float)wt.uniformScale; outRot = rot; return;
    }

    Eigen::Vector3d value = solver.eigenvalues();    // ascending
    Eigen::Matrix3d vector = solver.eigenvectors();  // columns
    outScale.set((float)std::sqrt(osg::maximum(value(2), 1e-20)),
                 (float)std::sqrt(osg::maximum(value(1), 1e-20)),
                 (float)std::sqrt(osg::maximum(value(0), 1e-20)));

    Eigen::Vector3d u = vector.col(2), v = vector.col(1), w = vector.col(0);
    if (u.cross(v).dot(w) < 0.0) w = -w;
    osg::Matrixd r(u[0], v[0], w[0], 0.0, u[1], v[1], w[1], 0.0,
                   u[2], v[2], w[2], 0.0, 0.0, 0.0, 0.0, 1.0);
    osg::Quat q = r.getRotate();
    double ql = q.length(); if (ql > 1e-20) q /= ql; else q.set(1.0, 0.0, 0.0, 0.0);
    outRot.set(q.w(), q.x(), q.y(), q.z());
}

static void allocateCloud(GaussianSplatCloud& cloud, size_t count, int shDim)
{
    cloud.count = count; cloud.shDim = shDim;
    cloud.positions.resize(count); cloud.scales.resize(count);
    cloud.rotations.resize(count); cloud.opacities.resize(count);
    cloud.sh.assign(count * (size_t)shDim, 0.0f);
}

static void appendSourceCloud(GaussianSplatCloud& target, size_t offset,
                              const CollectSource& src)
{
    const WorldTransform wt(src.matrix);
    const GaussianSplatCloud& c = src.cloud;
    for (size_t i = 0; i < c.count; ++i)
    {
        transformSplat(wt, c.positions[i], c.scales[i], c.rotations[i],
                       target.positions[offset + i], target.scales[offset + i],
                       target.rotations[offset + i]);
        target.opacities[offset + i] = c.opacities[i];
        const float* sourceSh = &c.sh[i * (size_t)c.shDim];
        float* targetSh = &target.sh[(offset + i) * (size_t)target.shDim];
        int copyDim = osg::minimum(c.shDim, target.shDim);
        for (int s = 0; s < copyDim; ++s) targetSh[s] = sourceSh[s];
    }
}

static void buildSubCloud(const GaussianSplatCloud& source, const std::vector<unsigned int>& indices,
                          GaussianSplatCloud& target)
{
    allocateCloud(target, indices.size(), source.shDim);
    size_t shDim = (size_t)source.shDim;
    for (size_t i = 0; i < indices.size(); ++i)
    {
        unsigned int s = indices[i];
        target.positions[i] = source.positions[s];
        target.scales[i] = source.scales[s];
        target.rotations[i] = source.rotations[s];
        target.opacities[i] = source.opacities[s];
        memcpy(&target.sh[i * shDim], &source.sh[(size_t)s * shDim], sizeof(float) * shDim);
    }
}

/* -------------------------- streaming PLY input --------------------------- */

struct PlySceneInfo
{
    int epsg;
    osg::Vec3d offset;
    bool hasOffset;
    PlySceneInfo() : epsg(0), offset(0.0, 0.0, 0.0), hasOffset(false) {}
};

static void trimLine(std::string& line)
{
    while (!line.empty())
    {
        char c = line[line.size() - 1];
        if (c == '\r' || c == '\n' || c == ' ' || c == '\t') line.erase(line.size() - 1);
        else break;
    }
}

/* Read a GraphDECO (binary little-endian, float properties) PLY row by row. The
   GaussForge path would buffer the whole file plus a 500+ bytes/splat IR plus the osg
   geometry, which is several times the final cloud size; this keeps the peak at the
   final full precision cloud and thus works for multi-gigabyte inputs. */
static bool loadPlyStreamed(const std::string& path, GaussianSplatCloud& cloud,
                            PlySceneInfo& info)
{
    std::ifstream in(path.c_str(), std::ios::binary);
    if (!in)
    {
        OSG_WARN << "[GaussianTileCreator] Cannot open PLY: " << path << std::endl;
        return false;
    }

    // 1) Header: format, vertex count, float properties and CRS comments
    std::string format, line; size_t numPoints = 0;
    std::vector<std::string> properties;
    while (std::getline(in, line))
    {
        trimLine(line);
        if (line == "end_header") break;
        if (line.rfind("format ", 0) == 0) format = line.substr(7);
        else if (line.rfind("element vertex ", 0) == 0)
            numPoints = (size_t)strtoull(line.c_str() + 15, NULL, 10);
        else if (line.rfind("property float ", 0) == 0)
            properties.push_back(line.substr(15));
        else if (line.rfind("comment offsetx ", 0) == 0)
        { info.offset[0] = atof(line.c_str() + 16); info.hasOffset = true; }
        else if (line.rfind("comment offsety ", 0) == 0)
            info.offset[1] = atof(line.c_str() + 16);
        else if (line.rfind("comment offsetz ", 0) == 0)
            info.offset[2] = atof(line.c_str() + 16);
        else if (line.rfind("comment epsg ", 0) == 0)
            info.epsg = atoi(line.c_str() + 13);
    }
    if (format != "binary_little_endian 1.0" || numPoints == 0 || properties.empty())
    {
        OSG_WARN << "[GaussianTileCreator] Unsupported PLY header in " << path
                 << " (format '" << format << "', " << numPoints << " points, "
                 << properties.size() << " float properties)" << std::endl;
        return false;
    }

    std::map<std::string, int> propertyIndex;
    for (size_t i = 0; i < properties.size(); ++i)
        propertyIndex[properties[i]] = (int)i;
    std::map<std::string, int>::const_iterator itr;
    int posIndex[3], scaleIndex[3], rotIndex[4], dcIndex[3], alphaIndex;
    const char* posNames[3] = { "x", "y", "z" };
    const char* scaleNames[3] = { "scale_0", "scale_1", "scale_2" };
    const char* rotNames[4] = { "rot_0", "rot_1", "rot_2", "rot_3" };
    const char* dcNames[3] = { "f_dc_0", "f_dc_1", "f_dc_2" };
    for (int i = 0; i < 3; ++i)
    {
        itr = propertyIndex.find(posNames[i]);
        posIndex[i] = (itr == propertyIndex.end()) ? -1 : itr->second;
        itr = propertyIndex.find(scaleNames[i]);
        scaleIndex[i] = (itr == propertyIndex.end()) ? -1 : itr->second;
        itr = propertyIndex.find(dcNames[i]);
        dcIndex[i] = (itr == propertyIndex.end()) ? -1 : itr->second;
        if (posIndex[i] < 0 || scaleIndex[i] < 0 || dcIndex[i] < 0)
        {
            OSG_WARN << "[GaussianTileCreator] PLY misses field " << posNames[i] << " / "
                     << scaleNames[i] << " / " << dcNames[i] << std::endl;
            return false;
        }
    }
    for (int i = 0; i < 4; ++i)
    {
        itr = propertyIndex.find(rotNames[i]);
        rotIndex[i] = (itr == propertyIndex.end()) ? -1 : itr->second;
        if (rotIndex[i] < 0)
        {
            OSG_WARN << "[GaussianTileCreator] PLY misses field " << rotNames[i] << std::endl;
            return false;
        }
    }
    itr = propertyIndex.find("opacity");
    alphaIndex = (itr == propertyIndex.end()) ? -1 : itr->second;
    if (alphaIndex < 0)
    {
        OSG_WARN << "[GaussianTileCreator] PLY misses field opacity" << std::endl;
        return false;
    }

    int restCount = 0;
    std::vector<int> restIndex;
    for (;;)
    {
        std::string name = "f_rest_" + std::to_string(restCount);
        itr = propertyIndex.find(name);
        if (itr == propertyIndex.end()) break;
        restIndex.push_back(itr->second); ++restCount;
    }
    if (restCount % 3 != 0)
    {
        OSG_WARN << "[GaussianTileCreator] Invalid f_rest count " << restCount << std::endl;
        return false;
    }
    int restPerChannel = restCount / 3;
    if (restPerChannel != 0 && restPerChannel != 3 && restPerChannel != 8 &&
        restPerChannel != 15)
    {
        OSG_WARN << "[GaussianTileCreator] Unsupported SH degree (f_rest=" << restCount
                 << ")" << std::endl;
        return false;
    }
    int shDim = 3 + restCount;

    // 2) Allocate the final cloud once, then stream rows in chunks
    try { allocateCloud(cloud, numPoints, shDim); }
    catch (const std::bad_alloc&)
    {
        OSG_WARN << "[GaussianTileCreator] Not enough memory for " << numPoints
                 << " splats x " << shDim << " floats" << std::endl;
        return false;
    }

    const size_t stride = properties.size();
    const size_t chunkBytes = (size_t)64 * 1024 * 1024;
    const size_t rowsPerChunk = osg::maximum<size_t>(1, chunkBytes / (stride * sizeof(float)));
    std::vector<float> buffer(rowsPerChunk * stride);
    const float SH_C0 = 0.28209479177387814f;
    size_t row = 0;
    while (row < numPoints)
    {
        size_t rows = osg::minimum(rowsPerChunk, numPoints - row);
        in.read((char*)buffer.data(), (std::streamsize)(rows * stride * sizeof(float)));
        if (!in)
        {
            OSG_WARN << "[GaussianTileCreator] Unexpected end of PLY data at row " << row
                     << std::endl;
            return false;
        }

        for (size_t k = 0; k < rows; ++k)
        {
            const float* src = &buffer[k * stride];
            size_t i = row + k;
            cloud.positions[i].set(src[posIndex[0]], src[posIndex[1]], src[posIndex[2]]);

            float sx = std::exp(osg::clampTo(src[scaleIndex[0]], -30.0f, 30.0f));
            float sy = std::exp(osg::clampTo(src[scaleIndex[1]], -30.0f, 30.0f));
            float sz = std::exp(osg::clampTo(src[scaleIndex[2]], -30.0f, 30.0f));
            cloud.scales[i].set(osg::maximum(sx, 1e-12f), osg::maximum(sy, 1e-12f),
                                osg::maximum(sz, 1e-12f));

            float qw = src[rotIndex[0]], qx = src[rotIndex[1]];
            float qy = src[rotIndex[2]], qz = src[rotIndex[3]];
            float qn = std::sqrt(qw * qw + qx * qx + qy * qy + qz * qz);
            if (qn > 1e-20f) { float inv = 1.0f / qn; qw *= inv; qx *= inv; qy *= inv; qz *= inv; }
            else { qw = 1.0f; qx = qy = qz = 0.0f; }
            cloud.rotations[i].set(qw, qx, qy, qz);  // (w, x, y, z)

            float op = 1.0f / (1.0f + std::exp(-osg::clampTo(src[alphaIndex], -30.0f, 30.0f)));
            cloud.opacities[i] = osg::clampTo(op, 1e-6f, 1.0f - 1e-6f);

            float* sh = &cloud.sh[i * (size_t)shDim];
            sh[0] = 0.5f + SH_C0 * src[dcIndex[0]];
            sh[1] = 0.5f + SH_C0 * src[dcIndex[1]];
            sh[2] = 0.5f + SH_C0 * src[dcIndex[2]];
            for (int c = 0; c < restPerChannel; ++c)
            {
                sh[3 + c * 3 + 0] = src[restIndex[c]];
                sh[3 + c * 3 + 1] = src[restIndex[restPerChannel + c]];
                sh[3 + c * 3 + 2] = src[restIndex[2 * restPerChannel + c]];
            }
        }
        row += rows;
    }

    OSG_NOTICE << "[GaussianTileCreator] Streamed " << numPoints << " splats (SH degree "
               << ((restPerChannel >= 15) ? 3 : ((restPerChannel >= 8) ? 2 :
                  ((restPerChannel >= 3) ? 1 : 0))) << ") from " << path << std::endl;
    if (info.hasOffset)
        OSG_NOTICE << "[GaussianTileCreator] PLY offset metadata (" << info.offset[0] << ", "
                   << info.offset[1] << ", " << info.offset[2] << "), epsg " << info.epsg
                   << "; positions are kept in their local frame" << std::endl;
    return true;
}

/* ------------------------------- splitting -------------------------------- */

struct TileNode
{
    std::string tilePath;
    std::string lcc2Id;             // LCC2 node id: "0", "0_1", "0_1_3" (depth == '_' count)
    int depth;
    std::vector<unsigned int> splats;
    osg::BoundingBox bbox;
    std::string lcc2ChunkFile;      // relative payload file used by the LCC2 index
    size_t lcc2ChunkCount;          // splat count of that payload file
    std::vector<std::shared_ptr<TileNode>> children;
    TileNode() : depth(0), lcc2ChunkCount(0) {}
};

static void computeTileBBox(TileNode& node, const GaussianSplatCloud& source)
{
    node.bbox.init();
    for (size_t i = 0; i < node.splats.size(); ++i) node.bbox.expandBy(source.positions[node.splats[i]]);
}

static bool splitBucket(const std::vector<unsigned int>& input, const GaussianSplatCloud& source,
                        int axis, std::vector<unsigned int>& left, std::vector<unsigned int>& right)
{
    const size_t n = input.size();
    if (n < 2) return false;

    std::vector<unsigned int> order(input);
    std::sort(order.begin(), order.end(),
              [&source, axis](unsigned int a, unsigned int b)
              {
                  float va = source.positions[a][axis], vb = source.positions[b][axis];
                  if (va != vb) return va < vb;
                  return a < b;
              });

    // Split at the gap closest to the median, not at the median value itself: many
    // splat clouds have large groups of equal coordinates (walls, ground, axes) which
    // would otherwise produce an empty side and make the plane ineffective.
    const size_t mid = n / 2;
    size_t best = 0, bestDist = (size_t)-1;
    for (size_t s = 1; s < n; ++s)
    {
        float previous = source.positions[order[s - 1]][axis];
        float current = source.positions[order[s]][axis];
        if (previous < current)
        {
            size_t dist = (s >= mid) ? (s - mid) : (mid - s);
            if (dist < bestDist) { bestDist = dist; best = s; }
        }
    }
    if (best == 0) return false;

    left.assign(order.begin(), order.begin() + best);
    right.assign(order.begin() + best, order.end());
    return !left.empty() && !right.empty();
}

static void splitTileRecursively(TileNode& node, const GaussianSplatCloud& source,
                                 const GaussianTileCreator::Parameters& p)
{
    computeTileBBox(node, source);
    if ((int)node.splats.size() <= p.maxSplatsPerTile || node.depth >= p.maxSplitLevels ||
        (int)node.splats.size() < p.minSplatsToSplit) return;

    osg::Vec3 ext = node.bbox.valid() ? node.bbox._max - node.bbox._min : osg::Vec3(0.0f, 0.0f, 0.0f);
    int axes[3] = { 0, 1, 2 };
    std::sort(axes, axes + 3, [&ext](int a, int b) { return ext[a] > ext[b]; });

    int numPasses = p.useOctree ? 3 : 2;
    std::vector<std::vector<unsigned int>> buckets(1, node.splats);
    for (int pass = 0; pass < numPasses; ++pass)
    {
        int axis = axes[pass];
        std::vector<std::vector<unsigned int>> next;
        for (size_t b = 0; b < buckets.size(); ++b)
        {
            std::vector<unsigned int>& bucket = buckets[b];
            if ((int)bucket.size() < 2 * p.minSplatsToSplit)
            { next.push_back(std::move(bucket)); continue; }

            std::vector<unsigned int> l, r;
            if (!splitBucket(bucket, source, axis, l, r) ||
                (int)l.size() < p.minSplatsToSplit || (int)r.size() < p.minSplatsToSplit)
            { next.push_back(std::move(bucket)); continue; }

            next.push_back(std::move(l)); next.push_back(std::move(r));
        }
        buckets.swap(next);
    }
    if (buckets.size() <= 1) return;

    int childIndex = 0;
    std::vector<std::shared_ptr<TileNode>> children;
    for (size_t b = 0; b < buckets.size(); ++b)
    {
        if (buckets[b].empty() || buckets[b].size() == node.splats.size()) continue;
        std::shared_ptr<TileNode> child(new TileNode);
        child->depth = node.depth + 1; child->splats.swap(buckets[b]);
        std::ostringstream nameBuf;
        nameBuf << "_L" << child->depth << "_" << childIndex++;
        child->tilePath = node.tilePath + nameBuf.str();
        child->lcc2Id = node.lcc2Id + "_" + std::to_string(childIndex - 1);
        splitTileRecursively(*child, source, p);
        children.push_back(child);
    }
    if (children.size() <= 1) return;
    node.children = children;
}

/* ----------------------------- LOD generation ----------------------------- */

static osg::Geode* makeSplatGeode(const GaussianSplatCloud& cloud,
                                  GaussianGeometry::RenderMethod method, const std::string& name)
{
    osg::ref_ptr<GaussianGeometry> geom = GaussianSimplifier::toGeometry(cloud, method);
    if (!geom.valid()) return NULL;
    geom->setName(name);
    osg::Geode* geode = new osg::Geode;
    geode->setName(name + "_Geode");
    geode->addDrawable(geom.get());
    return geode;
}

static GaussianSimplifyOptions makeSimplifyOptions(const GaussianTileCreator::Parameters& p)
{
    GaussianSimplifyOptions opt;
    opt.ratio = p.lodSimplifyRatio;
    opt.mergeCapRatio = p.mergeCapRatio;
    opt.opacityThreshold = p.opacityThreshold;
    opt.kNeighbors = p.kNeighbors;
    opt.numThreads = p.numThreads;
    opt.verbose = p.verbose;
    return opt;
}

/* Simplify the cloud in place until its count no longer shrinks (one pass = one level) */
static bool simplifyCloudOnce(GaussianSplatCloud& cloud, const GaussianTileCreator::Parameters& p)
{
    if ((int)cloud.count < p.minSplatsPerLod) return false;
    GaussianSplatCloud next = cloud;
    if (!GaussianSimplifier::simplify(next, makeSimplifyOptions(p))) return false;
    if (next.count >= cloud.count) return false;
    cloud = std::move(next);
    return true;
}

static void buildLeafLodChain(const GaussianSplatCloud& base,
                              const GaussianTileCreator::Parameters& p,
                              GaussianGeometry::RenderMethod method,
                              std::vector<osg::ref_ptr<osg::Geode>>& levels,
                              GaussianSplatCloud& coarsestOut)
{
    levels.clear();
    GaussianSplatCloud current = base;
    osg::ref_ptr<osg::Geode> first = makeSplatGeode(current, method, "LOD0");
    if (!first.valid()) return;
    levels.push_back(first);

    for (int k = 1; k < p.maxLodLevels; ++k)
    {
        if ((int)current.count < p.minSplatsPerLod) break;
        size_t target = (size_t)std::floor((double)current.count * (double)p.lodSimplifyRatio);
        if (target < (size_t)p.minSplatsPerLod || target >= current.count) break;

        GaussianSplatCloud next = current;
        if (!GaussianSimplifier::simplify(next, makeSimplifyOptions(p))) break;
        if (next.count >= current.count) break;
        osg::ref_ptr<osg::Geode> geode = makeSplatGeode(next, method, "LOD" + std::to_string(k));
        if (!geode.valid()) break;
        levels.push_back(geode);
        current = std::move(next);
    }
    coarsestOut = std::move(current);
}

/* ----------------------------- file writing ------------------------------- */

struct WriteStats { int tiles; WriteStats() : tiles(0) {} };

static void setPlodCenter(osg::PagedLOD* plod, const osg::BoundingBox& bbox)
{
    plod->setCenterMode(osg::LOD::USER_DEFINED_CENTER);
    plod->setCenter(bbox.center());
    plod->setRadius(osg::maximum(bbox.radius(), 1e-6f));
}

static bool writeTileFile(osg::Node* content, const std::string& fileName)
{
    osg::ref_ptr<osgDB::Options> options = new osgDB::Options("WriteImageHint=IncludeFile");
    if (osgVerse::writeNodeFileUtf8(*content, fileName, options.get())) return true;
    OSG_WARN << "[GaussianTileCreator] Failed writing " << fileName << std::endl;
    return false;
}

static bool isOsgbTileFormat(const std::string& format)
{
    return format.empty() || format == "osgb" || format == "osg" ||
           format == "osgt" || format == "ive";
}

static bool isSupportedGaussianFormat(const std::string& format)
{
    return format == "spz" || format == "splat" || format == "ksplat" || format == "ply";
}

static bool validateParameters(GaussianTileCreator::Parameters& p)
{
    std::string format = p.tileFormat;
    std::transform(format.begin(), format.end(), format.begin(),
                   [](unsigned char c) { return (char)std::tolower(c); });
    if (!format.empty() && format[0] == '.') format = format.substr(1);
    if (format.empty()) format = "osgb";
    if (!isOsgbTileFormat(format) && !isSupportedGaussianFormat(format))
    {
        OSG_WARN << "[GaussianTileCreator] Unsupported tile format '" << format << "'. ";
        if (format == "sog")
            OSG_WARN << "The vendored GaussForge build only reads SOG (its writer is not "
                     << "compiled and needs libwebp + nlohmann/json). ";
        OSG_WARN << "Use osgb, spz, splat, ksplat or ply." << std::endl;
        return false;
    }
    if (p.writeLcc2Meta && isOsgbTileFormat(format))
    {
        OSG_WARN << "[GaussianTileCreator] The LCC2 index needs standalone splat payload "
                 << "files; use --format spz/splat/ksplat/ply together with it." << std::endl;
        return false;
    }
    p.tileFormat = format;
    return true;
}

static void addPlodEntry(osg::PagedLOD* plod, int index, const std::string& fileName,
                         float rangeMin, float rangeMax)
{
    plod->setFileName(index, fileName);
    plod->setRange(index, rangeMin, rangeMax);
}

static bool processTileRecursively(TileNode& node, const GaussianSplatCloud& source,
                                   const std::string& outputDir,
                                   const GaussianTileCreator::Parameters& p,
                                   GaussianGeometry::RenderMethod method,
                                   std::string& mainFileNameOut,
                                   GaussianSplatCloud& coarsestOut, WriteStats& stats)
{
    const bool osgb = isOsgbTileFormat(p.tileFormat);
    const std::string suffix = "." + p.tileFormat;
    std::string mainFile = outputDir + "/" + node.tilePath + ".osgb";
    if (node.children.empty())
    {
        GaussianSplatCloud base;
        buildSubCloud(source, node.splats, base);

        std::vector<osg::ref_ptr<osg::Geode>> levels;
        buildLeafLodChain(base, p, method, levels, coarsestOut);
        if (levels.empty())
        {
            OSG_WARN << "[GaussianTileCreator] Empty leaf tile " << node.tilePath << std::endl;
            return false;
        }

        size_t n = levels.size();
        if (osgb)
        {
            osg::ref_ptr<osg::Node> content;
            if (n == 1) content = levels[0].get();
            else
            {
                osg::ref_ptr<osg::PagedLOD> plod = new osg::PagedLOD;
                plod->setName(node.tilePath);
                plod->setDatabasePath("");
                plod->setRangeMode(osg::LOD::PIXEL_SIZE_ON_SCREEN);
                setPlodCenter(plod, node.bbox);
                plod->addChild(levels[n - 1].get());
                plod->setRange(0, 0.0f, p.pixelSizeThreshold);
                addPlodEntry(plod.get(), 1, node.tilePath + "_LOD" + std::to_string(n - 2) +
                                            ".osgb", p.pixelSizeThreshold, FLT_MAX);
                content = plod.get();
            }
            if (!writeTileFile(content.get(), mainFile)) return false;
            stats.tiles++;

            // Write the coarser LOD files (base file holds the coarsest inline)
            if (n > 1)
            {
                for (int m = (int)n - 2; m >= 0; --m)
                {
                    osg::ref_ptr<osg::Node> lodContent;
                    std::string lodName = node.tilePath + "_LOD" + std::to_string(m);
                    if (m == 0) lodContent = levels[0].get();
                    else
                    {
                        float threshold = p.pixelSizeThreshold * (float)(1 << (n - 1 - m));
                        osg::ref_ptr<osg::PagedLOD> plod = new osg::PagedLOD;
                        plod->setName(lodName);
                        plod->setDatabasePath("");
                        plod->setRangeMode(osg::LOD::PIXEL_SIZE_ON_SCREEN);
                        setPlodCenter(plod, node.bbox);
                        plod->addChild(levels[m].get());
                        plod->setRange(0, 0.0f, threshold);
                        addPlodEntry(plod.get(), 1, node.tilePath + "_LOD" +
                                     std::to_string(m - 1) + ".osgb", threshold, FLT_MAX);
                        lodContent = plod.get();
                    }
                    if (!writeTileFile(lodContent.get(), outputDir + "/" + lodName + ".osgb"))
                        return false;
                    stats.tiles++;
                }
            }
            mainFileNameOut = node.tilePath + ".osgb";
            return true;
        }

        // Non-osgb payload mode: every splat level is written with the requested extension
        if (n == 1)
        {
            std::string payload = node.tilePath + suffix;
            if (!writeTileFile(levels[0].get(), outputDir + "/" + payload)) return false;
            stats.tiles++;
            mainFileNameOut = payload; node.lcc2ChunkFile = payload;
            node.lcc2ChunkCount = base.count;
            return true;
        }

        for (size_t level = 0; level < n; ++level)
        {
            std::string payload = node.tilePath + "_LOD" + std::to_string(level) + suffix;
            if (!writeTileFile(levels[level].get(), outputDir + "/" + payload)) return false;
            stats.tiles++;
        }
        node.lcc2ChunkFile = node.tilePath + "_LOD0" + suffix;
        node.lcc2ChunkCount = base.count;

        // Flatten the LOD chain into one PagedLOD: entry 0 is the coarsest level and
        // every following entry doubles its screen-pixel range
        osg::ref_ptr<osg::PagedLOD> plod = new osg::PagedLOD;
        plod->setName(node.tilePath);
        plod->setDatabasePath("");
        plod->setRangeMode(osg::LOD::PIXEL_SIZE_ON_SCREEN);
        setPlodCenter(plod, node.bbox);
        for (size_t i = 0; i < n; ++i)
        {
            int level = (int)n - 1 - (int)i;
            float low = (i == 0) ? 0.0f
                       : p.pixelSizeThreshold * (float)(1 << (int)(i - 1));
            float high = (i == n - 1) ? FLT_MAX
                        : p.pixelSizeThreshold * (float)(1 << (int)i);
            addPlodEntry(plod.get(), (int)i, node.tilePath + "_LOD" +
                         std::to_string(level) + suffix, low, high);
        }
        if (!writeTileFile(plod.get(), mainFile)) return false;
        stats.tiles++;
        mainFileNameOut = node.tilePath + ".osgb";
        return true;
    }

    // Split tile: build its content bottom-up from the coarsest clouds of the children
    GaussianSplatCloud merged;
    std::vector<std::string> childFiles;
    for (size_t i = 0; i < node.children.size(); ++i)
    {
        GaussianSplatCloud childCoarsest; std::string childMain;
        if (!processTileRecursively(*node.children[i], source, outputDir, p, method,
                                    childMain, childCoarsest, stats))
            return false;
        childFiles.push_back(childMain);

        if (merged.count == 0) merged = std::move(childCoarsest);
        else
        {
            size_t offset = merged.count;
            GaussianSplatCloud appended;
            allocateCloud(appended, offset + childCoarsest.count, merged.shDim);
            for (size_t k = 0; k < offset; ++k)
            {
                appended.positions[k] = merged.positions[k];
                appended.scales[k] = merged.scales[k];
                appended.rotations[k] = merged.rotations[k];
                appended.opacities[k] = merged.opacities[k];
                memcpy(&appended.sh[k * (size_t)merged.shDim],
                       &merged.sh[k * (size_t)merged.shDim], sizeof(float) * merged.shDim);
            }
            for (size_t k = 0; k < childCoarsest.count; ++k)
            {
                appended.positions[offset + k] = childCoarsest.positions[k];
                appended.scales[offset + k] = childCoarsest.scales[k];
                appended.rotations[offset + k] = childCoarsest.rotations[k];
                appended.opacities[offset + k] = childCoarsest.opacities[k];
                memcpy(&appended.sh[(offset + k) * (size_t)merged.shDim],
                       &childCoarsest.sh[k * (size_t)childCoarsest.shDim],
                       sizeof(float) * childCoarsest.shDim);
            }
            merged = std::move(appended);
        }
    }
    if (merged.count == 0) return false;

    // One extra level per split, so the root stays small while staying consistent
    simplifyCloudOnce(merged, p);

    osg::ref_ptr<osg::Geode> coarseGeode = makeSplatGeode(merged, method, node.tilePath + "_Coarse");
    if (!coarseGeode.valid()) return false;

    osg::ref_ptr<osg::PagedLOD> plod = new osg::PagedLOD;
    plod->setName(node.tilePath);
    plod->setDatabasePath("");
    plod->setRangeMode(osg::LOD::PIXEL_SIZE_ON_SCREEN);
    setPlodCenter(plod, node.bbox);
    if (osgb)
    {
        plod->addChild(coarseGeode.get());
        plod->setRange(0, 0.0f, p.pixelSizeThreshold);
    }
    else
    {
        std::string coarseName = node.tilePath + "_Coarse" + suffix;
        if (!writeTileFile(coarseGeode.get(), outputDir + "/" + coarseName)) return false;
        stats.tiles++;
        addPlodEntry(plod.get(), 0, coarseName, 0.0f, p.pixelSizeThreshold);
        node.lcc2ChunkFile = coarseName; node.lcc2ChunkCount = merged.count;
    }
    for (size_t i = 0; i < childFiles.size(); ++i)
    {
        addPlodEntry(plod.get(), (int)i + 1, childFiles[i],
                     p.pixelSizeThreshold, FLT_MAX);
    }
    if (!writeTileFile(plod.get(), mainFile)) return false;
    stats.tiles++;

    mainFileNameOut = node.tilePath + ".osgb";
    coarsestOut = std::move(merged);
    return true;
}

static int computeMaxDepth(const TileNode& node)
{
    int depth = node.depth;
    for (size_t i = 0; i < node.children.size(); ++i)
        depth = osg::maximum(depth, computeMaxDepth(*node.children[i]));
    return depth;
}

/* ---------------------------- LCC2 meta index ----------------------------- */

static void collectLcc2Files(const TileNode& node, std::map<std::string, int>& fileIndex,
                             std::vector<std::string>& fileList)
{
    if (!node.lcc2ChunkFile.empty() &&
        fileIndex.find(node.lcc2ChunkFile) == fileIndex.end())
    {
        fileIndex[node.lcc2ChunkFile] = (int)fileList.size();
        fileList.push_back(node.lcc2ChunkFile);
    }
    for (size_t i = 0; i < node.children.size(); ++i)
        collectLcc2Files(*node.children[i], fileIndex, fileList);
}

static void writeLcc2Node(std::ostream& out, const TileNode& node,
                          const std::map<std::string, int>& fileIndex,
                          const std::vector<std::string>& fileList,
                          bool isRoot, int indent)
{
    std::string pad((size_t)indent, ' ');
    const osg::BoundingBox& bb = node.bbox;
    std::string nodeId = node.lcc2Id.empty() ? node.tilePath : node.lcc2Id;
    out << pad << "{\n";
    out << pad << "  \"id\": \"" << nodeId << "\",\n";
    out << pad << "  \"childNum\": " << node.children.size() << ",\n";
    if (isRoot)
    {
        out << pad << "  \"splatFiles\": [";
        for (size_t i = 0; i < fileList.size(); ++i)
        {
            if (i > 0) out << ", ";
            out << "\"" << fileList[i] << "\"";
        }
        out << "],\n";
    }
    out << pad << "  \"boundingBox\": {\"min\": [" << bb.xMin() << ", " << bb.yMin()
        << ", " << bb.zMin() << "], \"max\": [" << bb.xMax() << ", " << bb.yMax()
        << ", " << bb.zMax() << "]},\n";
    std::map<std::string, int>::const_iterator itr = fileIndex.find(node.lcc2ChunkFile);
    int fileId = (itr == fileIndex.end()) ? -1 : itr->second;
    out << pad << "  \"data\": {\"3dgs\": {\"name\": " << fileId << ", \"start\": 0"
        << ", \"count\": " << node.lcc2ChunkCount << "}}";
    if (node.children.empty()) out << "\n";
    else
    {
        out << ",\n" << pad << "  \"child\": [\n";
        for (size_t i = 0; i < node.children.size(); ++i)
        {
            writeLcc2Node(out, *node.children[i], fileIndex, fileList, false, indent + 4);
            if (i + 1 < node.children.size()) out << ",";
            out << "\n";
        }
        out << pad << "  ]\n";
    }
    out << pad << "}";
}

/* Write an XGrids LCC2-style JSON index over the generated payload files. The 3DGS
   reader builds a PagedLOD graph from it, so "<outputDir>/meta.lcc2" can be opened
   directly with osgDB::readNodeFile() and paged like any other scene. */
static bool writeLcc2Meta(const TileNode& root, const std::string& outputDir,
                          const std::string& metaName, const std::string& splatType,
                          const osg::Vec3d& offset, int epsg, size_t totalSplats)
{
    std::map<std::string, int> fileIndex;
    std::vector<std::string> fileList;
    collectLcc2Files(root, fileIndex, fileList);
    if (fileList.empty())
    {
        OSG_WARN << "[GaussianTileCreator] Cannot write LCC2 meta: no payload files"
                 << std::endl;
        return false;
    }

    std::string fileName = osgDB::concatPaths(outputDir, metaName);
    ghc::filesystem::ofstream out(ghc::filesystem::path(fileName), std::ios::out | std::ios::binary);
    if (!out)
    {
        OSG_WARN << "[GaussianTileCreator] Cannot write " << fileName << std::endl;
        return false;
    }

    out << std::setprecision(9);
    out << "{\n";
    out << "  \"name\": \"" << root.tilePath << "\",\n";
    out << "  \"description\": \"osgVerse GaussianTileCreator LCC2 index\",\n";
    out << "  \"totalLevels\": " << (computeMaxDepth(root) + 1) << ",\n";
    out << "  \"totalSplats\": " << totalSplats << ",\n";
    out << "  \"splatType\": \"" << splatType << "\",\n";
    out << "  \"epsg\": " << epsg << ",\n";
    out << "  \"offset\": [" << offset[0] << ", " << offset[1] << ", " << offset[2]
        << "],\n  \"shift\": [0, 0, 0], \"scale\": [1, 1, 1],\n";
    out << "  \"boundingBox\": {\"min\": [" << root.bbox.xMin() << ", " << root.bbox.yMin()
        << ", " << root.bbox.zMin() << "], \"max\": [" << root.bbox.xMax() << ", "
        << root.bbox.yMax() << ", " << root.bbox.zMax() << "]},\n";
    out << "  \"root\": ";
    writeLcc2Node(out, root, fileIndex, fileList, true, 2);
    out << "\n}\n";
    out.close();

    OSG_NOTICE << "[GaussianTileCreator] LCC2 index written: " << fileName << " ("
               << fileList.size() << " payload files)" << std::endl;
    return true;
}

}  // namespace

namespace osgVerse
{

GaussianTileCreator::GaussianTileCreator()
    : _numTiles(0), _numSplitLevels(0), _numSplats(0)
{}

GaussianTileCreator::~GaussianTileCreator()
{}

bool GaussianTileCreator::run(osg::Node* scene, const std::string& outputDir,
                              const std::string& rootTileName)
{
    _numTiles = 0; _numSplitLevels = 0; _numSplats = 0;
    _rootFileName.clear(); _lcc2MetaFileName.clear();
    if (scene == NULL)
    {
        OSG_WARN << "[GaussianTileCreator] Invalid input scene" << std::endl;
        return false;
    }
    if (!validateParameters(_params)) return false;

    // 1. Collect all gaussian geometries as full precision splat data in world space.
    //    A cheap pre-pass sizes the shared cloud, then each source geometry is read,
    //    transformed and released immediately, so peak memory stays at ~2x one cloud.
    FindGeometryVisitor fgv(true);
    scene->accept(fgv);
    const std::vector<std::pair<osg::Geometry*, osg::Matrix>>& geomList = fgv.getGeometries();
    int shDim = 3; size_t total = 0;
    GaussianGeometry::RenderMethod method = GaussianGeometry::INSTANCING;
    for (size_t i = 0; i < geomList.size(); ++i)
    {
        GaussianGeometry* geom = dynamic_cast<GaussianGeometry*>(geomList[i].first);
        if (!geom || geom->getNumSplats() <= 0) continue;
        int degree = osg::minimum(osg::maximum(geom->getShDegrees(), 0), 3);
        int rest = (degree >= 3) ? 15 : ((degree >= 2) ? 8 : ((degree >= 1) ? 3 : 0));
        shDim = osg::maximum(shDim, 3 + rest * 3);
        total += (size_t)geom->getNumSplats();
        method = geom->getRenderMethod();
    }
    if (total == 0)
    {
        OSG_WARN << "[GaussianTileCreator] The input scene has no gaussian splat data"
                 << std::endl;
        return false;
    }

    GaussianSplatCloud cloud;
    allocateCloud(cloud, total, shDim);
    size_t offset = 0;
    for (size_t i = 0; i < geomList.size(); ++i)
    {
        GaussianGeometry* geom = dynamic_cast<GaussianGeometry*>(geomList[i].first);
        if (!geom || geom->getNumSplats() <= 0) continue;

        CollectSource source;
        source.matrix = geomList[i].second;
        if (!GaussianSimplifier::fromGeometry(*geom, source.cloud)) continue;
        appendSourceCloud(cloud, offset, source);
        offset += source.cloud.count;
    }
    if (offset < total)  // some geometries could not be read back
    {
        cloud.count = offset;
        cloud.positions.resize(offset); cloud.scales.resize(offset);
        cloud.rotations.resize(offset); cloud.opacities.resize(offset);
        cloud.sh.resize(offset * (size_t)shDim);
    }
    if (cloud.count == 0)
    {
        OSG_WARN << "[GaussianTileCreator] Failed reading back the gaussian splat data"
                 << std::endl;
        return false;
    }
    return buildTiles(cloud, (int)method, outputDir, rootTileName, osg::Vec3d(0.0, 0.0, 0.0), 0);
}

bool GaussianTileCreator::run(const std::string& inputFile, const std::string& outputDir,
                              const std::string& rootTileName)
{
    _numTiles = 0; _numSplitLevels = 0; _numSplats = 0;
    _rootFileName.clear(); _lcc2MetaFileName.clear();
    if (!validateParameters(_params)) return false;

    std::string ext = osgDB::getLowerCaseFileExtension(inputFile);
    if (ext == "ply" && _params.streamPly)
    {
        GaussianSplatCloud cloud; PlySceneInfo info;
        if (!loadPlyStreamed(inputFile, cloud, info)) return false;
        return buildTiles(cloud, (int)GaussianGeometry::INSTANCING, outputDir, rootTileName,
                          info.offset, info.epsg);
    }

    osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(inputFile);
    if (!node.valid())
    {
        OSG_WARN << "[GaussianTileCreator] Cannot read " << inputFile << std::endl;
        return false;
    }
    return run(node.get(), outputDir, rootTileName);
}

bool GaussianTileCreator::buildTiles(const GaussianSplatCloud& cloud, int renderMethod,
                                     const std::string& outputDir,
                                     const std::string& rootTileName,
                                     const osg::Vec3d& sceneOffset, int epsg)
{
    GaussianGeometry::RenderMethod method = (GaussianGeometry::RenderMethod)renderMethod;
    _numSplats = cloud.count;

    // 2. Compute the top-level grid (NxM root pyramids, oblique-photography style)
    osg::BoundingBox sceneBound; sceneBound.init();
    for (size_t i = 0; i < cloud.count; ++i) sceneBound.expandBy(cloud.positions[i]);
    TileTopGrid grid;
    if (!grid.compute(sceneBound, cloud.count, _params.topGrid,
                      TileTopGrid::looksGeographic(sceneBound)))
    {
        if (_params.topGrid.mode != TileTopGridOptions::SINGLE)
        {
            OSG_WARN << "[GaussianTileCreator] Invalid top-grid options, falling back to "
                     << "a single root tile" << std::endl;
            TileTopGridOptions fallback;
            fallback.mode = TileTopGridOptions::SINGLE;
            grid.compute(sceneBound, cloud.count, fallback, false);
        }
    }

    // Assign splats to top cells by position: a splat belongs to exactly one pyramid
    std::vector<std::vector<unsigned int>> topSplats(grid.cells.size());
    for (size_t i = 0; i < cloud.count; ++i)
    {
        int idx = grid.cellIndexAt(cloud.positions[i].x(), cloud.positions[i].y());
        if (idx < 0) idx = 0;
        topSplats[idx].push_back((unsigned int)i);
    }

    // 3. Write tiles bottom-up as schedulable files, one pyramid per top cell
    if (!osgVerse::makeDirectoryUtf8(outputDir))
    {
        OSG_WARN << "[GaussianTileCreator] Cannot create output dir: " << outputDir << std::endl;
        return false;
    }

    WriteStats stats; std::string rootMain;
    std::shared_ptr<TileNode> singleRoot;
    _rootFileNames.clear();
    int maxDepth = 0;
    for (size_t c = 0; c < grid.cells.size(); ++c)
    {
        if (topSplats[c].empty()) continue;
        std::shared_ptr<TileNode> root(new TileNode);
        root->tilePath = TileTopGrid::tileNameFor(rootTileName, grid.cells[c].ix, grid.cells[c].iy);
        root->lcc2Id = "0";
        root->splats.swap(topSplats[c]);
        OSG_NOTICE << "[GaussianTileCreator] Root tile " << root->tilePath << ": "
                   << root->splats.size() << " splats" << std::endl;
        splitTileRecursively(*root, cloud, _params);
        maxDepth = osg::maximum(maxDepth, computeMaxDepth(*root));

        std::string mainFile; GaussianSplatCloud coarsest;
        if (!processTileRecursively(*root, cloud, outputDir, _params, method,
                                    mainFile, coarsest, stats))
            return false;
        _rootFileNames.push_back(osgDB::concatPaths(outputDir, mainFile));
        if (_rootFileNames.size() == 1) rootMain = mainFile;
        if (grid.cells.size() == 1) singleRoot = root;
    }

    _numSplitLevels = maxDepth;
    _numTiles = stats.tiles;
    _rootFileName = osgDB::concatPaths(outputDir, rootMain);
    if (_params.writeLcc2Meta)
    {
        if (!singleRoot)
        {
            OSG_WARN << "[GaussianTileCreator] The LCC2 index needs a single root tile; "
                     << "it is skipped when a top-level NxM grid is used" << std::endl;
        }
        else
        {
            std::string metaName = "meta.lcc2";
            if (!writeLcc2Meta(*singleRoot, outputDir, metaName, "." + _params.tileFormat,
                               sceneOffset, epsg, _numSplats))
                return false;
            _lcc2MetaFileName = osgDB::concatPaths(outputDir, metaName);
        }
    }

    OSG_NOTICE << "[GaussianTileCreator] Finished: " << _numTiles << " tile files ("
               << _params.tileFormat << " payload), depth " << _numSplitLevels << ", "
               << _numSplats << " source splats, " << _rootFileNames.size()
               << " root tiles => " << _rootFileName << std::endl;
    if (sceneBound.valid())
        OSG_NOTICE << "[GaussianTileCreator] Bounds: min (" << sceneBound.xMin() << ", "
                   << sceneBound.yMin() << ", " << sceneBound.zMin() << ") max ("
                   << sceneBound.xMax() << ", " << sceneBound.yMax() << ", "
                   << sceneBound.zMax() << ")" << std::endl;
    return true;
}

}
