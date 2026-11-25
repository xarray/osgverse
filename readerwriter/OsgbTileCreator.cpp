#include <osg/Geode>
#include <osg/Group>
#include <osg/MatrixTransform>
#include <osg/PositionAttitudeTransform>
#include <osg/PagedLOD>
#include <osg/ValueObject>
#include <osgDB/WriteFile>
#include <osgDB/FileUtils>
#include <osgDB/FileNameUtils>
#include <meshoptimizer/meshoptimizer.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <sstream>
#include "DracoProcessor.h"
#include "OsgbTileCreator.h"

using namespace osgVerse;

namespace
{

/* One source geometry = one independent object. Vertex data is baked to world
   space so tiles can be cut freely; StateSet / UserDataContainer are shared. */
struct SourceObject
{
    osg::ref_ptr<osg::StateSet> stateSet;
    osg::ref_ptr<osg::UserDataContainer> userData;  // shallow copy of the source one
    std::string name;
    std::vector<osg::Vec3> vertices, normals;
    std::vector<osg::Vec2> texcoords;
    std::vector<osg::Vec4> colors;
    std::vector<unsigned int> triangles;
    std::vector<unsigned char> border;  // 1 = vertex created by an exact tile cutting
    bool hasNormals, hasTexcoords, hasColors;
    SourceObject() : hasNormals(false), hasTexcoords(false), hasColors(false) {}
};

struct TileTri { int obj; unsigned int i0, i1, i2; };

struct PartMesh
{
    int objectId;
    std::vector<osg::Vec3> vertices, normals;
    std::vector<osg::Vec2> texcoords;
    std::vector<osg::Vec4> colors;
    std::vector<unsigned int> triangles;
    std::vector<unsigned char> border;
    explicit PartMesh(int id = -1) : objectId(id) {}
};

struct TileNode
{
    std::string tilePath;
    int depth;
    std::vector<TileTri> tris;
    osg::BoundingBox bbox;
    std::vector<std::shared_ptr<TileNode>> children;
    TileNode() : depth(0) {}
};

/* ------------------------------- collecting ------------------------------- */

class TileGeometryCollector : public osg::NodeVisitor
{
public:
    TileGeometryCollector(std::vector<std::shared_ptr<SourceObject>>& objects, bool weld)
        : _objects(objects), _weld(weld), _warned(false)
    { setTraversalMode(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN); }

    void apply(osg::Transform& t)
    {
        osg::Matrix m = currentMatrix();
        osg::MatrixTransform* mt = t.asMatrixTransform();
        if (mt) { _matrices.push_back(mt->getMatrix() * m); traverse(t); }
        else
        {
            osg::PositionAttitudeTransform* pat = t.asPositionAttitudeTransform();
            if (pat) _matrices.push_back(
                osg::Matrix::translate(pat->getPosition()) *
                osg::Matrix::rotate(pat->getAttitude()) *
                osg::Matrix::scale(pat->getScale()) * m);
            else
                _matrices.push_back(m);
            traverse(t);
        }
        _matrices.pop_back();
    }

    void apply(osg::Group& g)
    {
        _stateSets.push_back(g.getStateSet()); traverse(g); _stateSets.pop_back();
    }

    void apply(osg::Geode& geode)
    {
        _stateSets.push_back(geode.getStateSet()); traverse(geode); _stateSets.pop_back();
    }

    void apply(osg::Geometry& geom)
    {
        osg::StateSet* ss = geom.getStateSet();
        if (!ss) { for (int i = (int)_stateSets.size() - 1; i >= 0; --i)
            if (_stateSets[i]) { ss = _stateSets[i]; break; } }
        collectGeometry(geom, ss);
    }

protected:
    osg::Matrix currentMatrix() const { return _matrices.empty() ? osg::Matrix() : _matrices.back(); }
    void collectGeometry(osg::Geometry& geom, osg::StateSet* ss);

    std::vector<std::shared_ptr<SourceObject>>& _objects;
    std::vector<osg::Matrix> _matrices;
    std::vector<osg::StateSet*> _stateSets;
    bool _weld, _warned;
};

static unsigned int bitOf(float v)
{
    unsigned int u; memcpy(&u, &v, 4); return u;
}

static void expandPrimitiveSet(const osg::PrimitiveSet* ps, std::vector<unsigned int>& indices)
{
    switch (ps->getMode())
    {
    case osg::PrimitiveSet::TRIANGLES:
        for (unsigned int i = 0; i < ps->getNumIndices(); ++i) indices.push_back(ps->index(i));
        break;
    case osg::PrimitiveSet::TRIANGLE_STRIP:
    {
        if (ps->getNumIndices() < 3) break;
        unsigned int v0 = ps->index(0), v1 = ps->index(1);
        for (unsigned int i = 2; i < ps->getNumIndices(); ++i)
        {
            unsigned int v = ps->index(i);
            if (i % 2) { indices.push_back(v1); indices.push_back(v0); indices.push_back(v); }
            else { indices.push_back(v0); indices.push_back(v1); indices.push_back(v); }
            v0 = v1; v1 = v;
        }
        break;
    }
    case osg::PrimitiveSet::TRIANGLE_FAN:
    case osg::PrimitiveSet::POLYGON:
    {
        if (ps->getNumIndices() < 3) break;
        unsigned int v0 = ps->index(0), v1 = ps->index(1);
        for (unsigned int i = 2; i < ps->getNumIndices(); ++i)
        {
            unsigned int v = ps->index(i);
            indices.push_back(v0); indices.push_back(v1); indices.push_back(v); v1 = v;
        }
        break;
    }
    case osg::PrimitiveSet::QUADS:
    {
        unsigned int quads = ps->getNumIndices() / 4;
        for (unsigned int i = 0; i < quads; ++i)
        {
            unsigned int i0 = ps->index(4 * i + 0), i1 = ps->index(4 * i + 1);
            unsigned int i2 = ps->index(4 * i + 2), i3 = ps->index(4 * i + 3);
            indices.push_back(i0); indices.push_back(i1); indices.push_back(i2);
            indices.push_back(i0); indices.push_back(i2); indices.push_back(i3);
        }
        break;
    }
    case osg::PrimitiveSet::QUAD_STRIP:
    {
        unsigned int quads = (ps->getNumIndices() - 2) / 2;
        for (unsigned int i = 0; i < quads; ++i)
        {
            unsigned int i0 = ps->index(2 * i + 0), i1 = ps->index(2 * i + 1);
            unsigned int i2 = ps->index(2 * i + 2), i3 = ps->index(2 * i + 3);
            indices.push_back(i0); indices.push_back(i1); indices.push_back(i2);
            indices.push_back(i2); indices.push_back(i1); indices.push_back(i3);
        }
        break;
    }
    default: break;  // points / lines are not tiled
    }
}

static void weldSourceObject(SourceObject& obj)
{
    size_t n = obj.vertices.size();
    std::map<std::vector<unsigned int>, unsigned int> lookup;
    std::vector<unsigned int> remap(n, 0xFFFFFFFFu);
    for (size_t i = 0; i < n; ++i)
    {
        std::vector<unsigned int> key;
        key.reserve(12);
        const osg::Vec3& v = obj.vertices[i];
        key.push_back(bitOf(v.x())); key.push_back(bitOf(v.y())); key.push_back(bitOf(v.z()));
        if (obj.hasNormals && i < obj.normals.size())
        { const osg::Vec3& t = obj.normals[i];
          key.push_back(bitOf(t.x())); key.push_back(bitOf(t.y())); key.push_back(bitOf(t.z())); }
        else { key.push_back(0); key.push_back(0); key.push_back(0); }
        if (obj.hasTexcoords && i < obj.texcoords.size())
        { const osg::Vec2& t = obj.texcoords[i];
          key.push_back(bitOf(t.x())); key.push_back(bitOf(t.y())); }
        else { key.push_back(0); key.push_back(0); }
        if (obj.hasColors && i < obj.colors.size())
        { const osg::Vec4& t = obj.colors[i];
          key.push_back(bitOf(t.x())); key.push_back(bitOf(t.y()));
          key.push_back(bitOf(t.z())); key.push_back(bitOf(t.w())); }
        else { key.push_back(0); key.push_back(0); key.push_back(0); key.push_back(0); }

        std::map<std::vector<unsigned int>, unsigned int>::iterator itr = lookup.find(key);
        if (itr == lookup.end())
        {
            unsigned int id = (unsigned int)lookup.size();
            lookup[key] = id; remap[i] = id;
        }
        else remap[i] = itr->second;
    }

    std::vector<osg::Vec3> newV(lookup.size());
    std::vector<osg::Vec3> newN(obj.hasNormals ? lookup.size() : 0);
    std::vector<osg::Vec2> newT(obj.hasTexcoords ? lookup.size() : 0);
    std::vector<osg::Vec4> newC(obj.hasColors ? lookup.size() : 0);
    std::vector<unsigned char> newB(lookup.size(), 0);
    for (size_t i = 0; i < n; ++i)
    {
        unsigned int r = remap[i];
        if (r == 0xFFFFFFFFu) continue;
        newV[r] = obj.vertices[i];
        if (obj.hasNormals && i < obj.normals.size()) newN[r] = obj.normals[i];
        if (obj.hasTexcoords && i < obj.texcoords.size()) newT[r] = obj.texcoords[i];
        if (obj.hasColors && i < obj.colors.size()) newC[r] = obj.colors[i];
        if (i < obj.border.size()) newB[r] |= obj.border[i];
    }
    for (size_t i = 0; i < obj.triangles.size(); ++i)
        obj.triangles[i] = remap[obj.triangles[i]];
    obj.vertices.swap(newV);
    if (obj.hasNormals) obj.normals.swap(newN);
    if (obj.hasTexcoords) obj.texcoords.swap(newT);
    if (obj.hasColors) obj.colors.swap(newC);
    obj.border.swap(newB);
}

void TileGeometryCollector::collectGeometry(osg::Geometry& geom, osg::StateSet* ss)
{
    osg::Array* va = geom.getVertexArray();
    osg::Vec3Array* v3 = dynamic_cast<osg::Vec3Array*>(va);
    osg::Vec3dArray* v3d = dynamic_cast<osg::Vec3dArray*>(va);
    if (!v3 && !v3d) return;
    if (geom.getNumPrimitiveSets() == 0) return;

    std::vector<unsigned int> indices;
    for (unsigned int i = 0; i < geom.getNumPrimitiveSets(); ++i)
    {
        const osg::PrimitiveSet* ps = geom.getPrimitiveSet(i);
        size_t before = indices.size();
        expandPrimitiveSet(ps, indices);
        if (indices.size() == before && !_warned)
        {
            OSG_WARN << "[OsgbTileCreator] Unsupported primitive mode " << ps->getMode()
                     << " in " << geom.getName() << ", ignored" << std::endl;
            _warned = true;
        }
    }
    if (indices.size() < 3) return;

    std::shared_ptr<SourceObject> obj(new SourceObject);
    obj->stateSet = ss;
    obj->name = geom.getName();

    osg::UserDataContainer* udc = geom.getUserDataContainer();
    if (udc && (udc->getNumUserObjects() > 0 || udc->getNumDescriptions() > 0 ||
                udc->getUserData()))
    {
        // Share all non-rendering attributes (UserValues / descriptions / user objects)
        osg::DefaultUserDataContainer* dudc =
            dynamic_cast<osg::DefaultUserDataContainer*>(udc);
        if (dudc)
            obj->userData = new osg::DefaultUserDataContainer(*dudc, osg::CopyOp::SHALLOW_COPY);
    }

    size_t n = v3 ? v3->size() : v3d->size();
    obj->vertices.resize(n);
    const osg::Matrix& m = currentMatrix();
    bool withMatrix = !m.isIdentity();
    osg::Matrix invM = withMatrix ? osg::Matrix::inverse(m) : osg::Matrix();
    for (size_t i = 0; i < n; ++i)
    {
        osg::Vec3 p = v3 ? (*v3)[i] : osg::Vec3((*v3d)[i]);
        obj->vertices[i] = withMatrix ? (p * m) : p;
    }

    osg::Vec3Array* na = dynamic_cast<osg::Vec3Array*>(geom.getNormalArray());
    if (na && !na->empty())
    {
        obj->hasNormals = true;
        obj->normals.resize(n);
        if (geom.getNormalBinding() == osg::Geometry::BIND_OVERALL || na->size() == 1)
        {
            for (size_t i = 0; i < n; ++i) obj->normals[i] = (*na)[0];
        }
        else
        {
            size_t k = osg::minimum(n, na->size());
            for (size_t i = 0; i < k; ++i)
            {
                osg::Vec3 nm = withMatrix ? osg::Matrix::transform3x3((*na)[i], invM) : (*na)[i];
                if (withMatrix) nm.normalize();
                obj->normals[i] = nm;
            }
        }
    }

    osg::Vec2Array* ta = dynamic_cast<osg::Vec2Array*>(geom.getTexCoordArray(0));
    if (ta && !ta->empty())
    {
        obj->hasTexcoords = true;
        obj->texcoords.resize(n);
        if (ta->size() == 1)
        {
            for (size_t i = 0; i < n; ++i) obj->texcoords[i] = (*ta)[0];
        }
        else
        {
            size_t k = osg::minimum(n, ta->size());
            for (size_t i = 0; i < k; ++i) obj->texcoords[i] = (*ta)[i];
        }
    }

    osg::Vec4Array* ca = dynamic_cast<osg::Vec4Array*>(geom.getColorArray());
    if (ca && !ca->empty())
    {
        obj->hasColors = true;
        obj->colors.resize(n);
        if (geom.getColorBinding() == osg::Geometry::BIND_OVERALL || ca->size() == 1)
        {
            for (size_t i = 0; i < n; ++i) obj->colors[i] = (*ca)[0];
        }
        else
        {
            size_t k = osg::minimum(n, ca->size());
            for (size_t i = 0; i < k; ++i) obj->colors[i] = (*ca)[i];
        }
    }

    obj->border.assign(n, 0);
    int nanSkipped = 0;
    for (size_t i = 0; i + 2 < indices.size(); i += 3)
    {
        unsigned int i0 = indices[i], i1 = indices[i + 1], i2 = indices[i + 2];
        if (i0 >= n || i1 >= n || i2 >= n) continue;
        if (i0 == i1 || i1 == i2 || i0 == i2) continue;
        // Skip triangles containing NaN/Inf vertices: they poison sorting and bbox
        auto finiteVec3 = [](const osg::Vec3& v)
        { return std::isfinite(v.x()) && std::isfinite(v.y()) && std::isfinite(v.z()); };
        if (!(finiteVec3(obj->vertices[i0]) && finiteVec3(obj->vertices[i1]) &&
              finiteVec3(obj->vertices[i2])))
        { nanSkipped++; continue; }
        obj->triangles.push_back(i0); obj->triangles.push_back(i1); obj->triangles.push_back(i2);
    }
    if (nanSkipped > 0)
    { std::cerr << "[OsgbTileCreator] Skipped " << nanSkipped << " invalid (NaN/Inf) triangles\n"; }
    if (obj->triangles.empty()) return;

    if (_weld) weldSourceObject(*obj);
    _objects.push_back(obj);
}

/* ------------------------------- splitting -------------------------------- */

struct EdgeCutCache
{
    // per source object: edge(min,max vertex id) -> cut vertex id appended to arrays
    std::map<int, std::map<std::pair<unsigned int, unsigned int>, unsigned int>> maps;
};

/* Cut triangle set with an axis-aligned plane; exact shared cut vertices. */
static void splitTriangleList(const std::vector<std::shared_ptr<SourceObject>>& objects,
                              const std::vector<TileTri>& tris, int axis, float q,
                              std::vector<TileTri>& left, std::vector<TileTri>& right,
                              EdgeCutCache& cuts)
{
    left.clear(); right.clear();
    for (size_t i = 0; i < tris.size(); ++i)
    {
        const TileTri& tri = tris[i];
        SourceObject& obj = *objects[tri.obj];
        // NOTE: copies, NOT references — push_back() below may reallocate the vectors
        const osg::Vec3 va = obj.vertices[tri.i0];
        const osg::Vec3 vb = obj.vertices[tri.i1];
        const osg::Vec3 vc = obj.vertices[tri.i2];
        float c0 = va[axis], c1 = vb[axis], c2 = vc[axis];
        float minC = osg::minimum(osg::minimum(c0, c1), c2);
        float maxC = osg::maximum(osg::maximum(c0, c1), c2);
        if (maxC <= q) { left.push_back(tri); continue; }
        if (minC >= q) { right.push_back(tri); continue; }

        const unsigned int refs[3] = { tri.i0, tri.i1, tri.i2 };
        const float coords[3] = { c0, c1, c2 };
        std::map<std::pair<unsigned int, unsigned int>, unsigned int>& cutMap = cuts.maps[tri.obj];
        for (int side = 0; side < 2; ++side)
        {
            bool keepLeft = (side == 0);
            std::vector<unsigned int> poly;
            for (int k = 0; k < 3; ++k)
            {
                unsigned int cur = refs[k], nxt = refs[(k + 1) % 3];
                float dc = coords[k] - q, dn = coords[(k + 1) % 3] - q;
                bool inCur = keepLeft ? (dc <= 0.f) : (dc >= 0.f);
                bool inNxt = keepLeft ? (dn <= 0.f) : (dn >= 0.f);
                if (inCur) poly.push_back(cur);
                if (inCur == inNxt) continue;

                // Real crossing (both strictly on opposite sides, none on plane)
                unsigned int cutId;
                unsigned int ka = osg::minimum(cur, nxt), kb = osg::maximum(cur, nxt);
                std::pair<unsigned int, unsigned int> key(ka, kb);
                std::map<std::pair<unsigned int, unsigned int>, unsigned int>::iterator
                    itr = cutMap.find(key);
                if (itr != cutMap.end()) { cutId = itr->second; }
                else
                {
                    // Endpoint data of this triangle, then canonical direction
                    osg::Vec3 pCur = (cur == tri.i0) ? va : ((cur == tri.i1) ? vb : vc);
                    osg::Vec3 pNxt = (nxt == tri.i0) ? va : ((nxt == tri.i1) ? vb : vc);
                    osg::Vec3 pA, pB;
                    if (cur < nxt) { pA = pCur; pB = pNxt; } else { pA = pNxt; pB = pCur; }
                    float t = (pB[axis] != pA[axis])
                            ? (q - pA[axis]) / (pB[axis] - pA[axis]) : 0.f;
                    t = osg::clampTo(t, 0.f, 1.f);

                    SourceObject& so = obj;
                    unsigned int newId = (unsigned int)so.vertices.size();
                    osg::Vec3 p = pA + (pB - pA) * t; p[axis] = q;
                    so.vertices.push_back(p);
                    if (so.hasNormals)
                    {
                        if (so.normals.size() > tri.i0 && so.normals.size() > tri.i1 &&
                            so.normals.size() > tri.i2)
                        {
                            const osg::Vec3 n0 = so.normals[tri.i0];
                            const osg::Vec3 n1 = so.normals[tri.i1];
                            const osg::Vec3 n2 = so.normals[tri.i2];
                            const osg::Vec3& nCur = (cur == tri.i0) ? n0 : ((cur == tri.i1) ? n1 : n2);
                            const osg::Vec3& nNxt = (nxt == tri.i0) ? n0 : ((nxt == tri.i1) ? n1 : n2);
                            osg::Vec3 nA = (cur < nxt) ? nCur : nNxt;
                            osg::Vec3 nB = (cur < nxt) ? nNxt : nCur;
                            osg::Vec3 nn = nA + (nB - nA) * t;
                            if (nn.length2() > 1e-12f) nn.normalize(); else nn = nA;
                            so.normals.push_back(nn);
                        }
                        else so.normals.push_back(osg::Vec3(0.f, 0.f, 1.f));
                    }
                    if (so.hasTexcoords)
                    {
                        if (so.texcoords.size() > tri.i0 && so.texcoords.size() > tri.i1 &&
                            so.texcoords.size() > tri.i2)
                        {
                            const osg::Vec2 u0 = so.texcoords[tri.i0];
                            const osg::Vec2 u1 = so.texcoords[tri.i1];
                            const osg::Vec2 u2 = so.texcoords[tri.i2];
                            osg::Vec2 tCur = (cur == tri.i0) ? u0 : ((cur == tri.i1) ? u1 : u2);
                            osg::Vec2 tNxt = (nxt == tri.i0) ? u0 : ((nxt == tri.i1) ? u1 : u2);
                            osg::Vec2 tA = (cur < nxt) ? tCur : tNxt;
                            osg::Vec2 tB = (cur < nxt) ? tNxt : tCur;
                            so.texcoords.push_back(tA + (tB - tA) * t);
                        }
                        else so.texcoords.push_back(osg::Vec2(0.f, 0.f));
                    }
                    if (so.hasColors)
                    {
                        if (so.colors.size() > tri.i0 && so.colors.size() > tri.i1 &&
                            so.colors.size() > tri.i2)
                        {
                            const osg::Vec4 c0v = so.colors[tri.i0];
                            const osg::Vec4 c1v = so.colors[tri.i1];
                            const osg::Vec4 c2v = so.colors[tri.i2];
                            osg::Vec4 cCur = (cur == tri.i0) ? c0v : ((cur == tri.i1) ? c1v : c2v);
                            osg::Vec4 cNxt = (nxt == tri.i0) ? c0v : ((nxt == tri.i1) ? c1v : c2v);
                            osg::Vec4 cA = (cur < nxt) ? cCur : cNxt;
                            osg::Vec4 cB = (cur < nxt) ? cNxt : cCur;
                            so.colors.push_back(cA + (cB - cA) * t);
                        }
                        else so.colors.push_back(osg::Vec4(1.f, 1.f, 1.f, 1.f));
                    }
                    so.border.push_back(1);
                    cutMap[key] = newId; cutId = newId;
                }
                poly.push_back(cutId);
            }
            for (size_t k = 1; k + 1 < poly.size(); ++k)
            {
                TileTri out; out.obj = tri.obj;
                out.i0 = poly[0]; out.i1 = poly[k]; out.i2 = poly[k + 1];
                if (keepLeft) left.push_back(out); else right.push_back(out);
            }
        }
    }
}

static void computeTileBBox(TileNode& node, const std::vector<std::shared_ptr<SourceObject>>& objects)
{
    node.bbox.init();
    for (size_t i = 0; i < node.tris.size(); ++i)
    {
        const TileTri& tri = node.tris[i];
        const std::vector<osg::Vec3>& vs = objects[tri.obj]->vertices;
        node.bbox.expandBy(vs[tri.i0]); node.bbox.expandBy(vs[tri.i1]); node.bbox.expandBy(vs[tri.i2]);
    }
}

struct SplitBucket
{
    std::vector<TileTri> tris;
    int cx, cy, cz;
    SplitBucket() : cx(0), cy(0), cz(0) {}
};

static void splitTileRecursively(TileNode& node,
                                 const std::vector<std::shared_ptr<SourceObject>>& objects,
                                 const OsgbTileCreator::Parameters& p)
{
    computeTileBBox(node, objects);
    if ((int)node.tris.size() <= p.maxTrianglesPerTile ||
        node.depth >= p.maxSplitLevels || (int)node.tris.size() < p.minTrianglesToSplit)
        return;

    int axes = p.useOctree ? 3 : 2;
    std::vector<SplitBucket> buckets(1);
    buckets[0].tris = node.tris;
    for (int i = 0; i < axes; ++i)
    {
        int axis = p.useOctree ? ((node.depth + i) % 3) : ((node.depth + i) % 2);
        std::vector<SplitBucket> next;
        for (size_t b = 0; b < buckets.size(); ++b)
        {
            // Each bucket has its own median plane, so cut vertices must NOT be
            // shared between buckets (only between the two sides of one plane).
            EdgeCutCache cuts;
            SplitBucket& bucket = buckets[b];
            if ((int)bucket.tris.size() < 2 * p.minTrianglesToSplit)
            { next.push_back(bucket); continue; }

            std::vector<float> centroids;
            centroids.reserve(bucket.tris.size());
            for (size_t t = 0; t < bucket.tris.size(); ++t)
            {
                const TileTri& tri = bucket.tris[t];
                const std::vector<osg::Vec3>& vs = objects[tri.obj]->vertices;
                float c = (vs[tri.i0][axis] + vs[tri.i1][axis] + vs[tri.i2][axis]) / 3.f;
                if (std::isfinite(c)) centroids.push_back(c);  // NaN would corrupt nth_element
            }
            if (centroids.size() < bucket.tris.size() / 2) { next.push_back(bucket); continue; }
            size_t mid = centroids.size() / 2;
            std::nth_element(centroids.begin(), centroids.begin() + mid, centroids.end());
            float q = centroids[mid];

            std::vector<TileTri> leftTris, rightTris;
            splitTriangleList(objects, bucket.tris, axis, q, leftTris, rightTris, cuts);
            if (leftTris.empty() || rightTris.empty())
            { next.push_back(bucket); continue; }  // plane ineffective on this bucket

            SplitBucket bl, br; bl.tris = leftTris; br.tris = rightTris;
            bl.cx = bucket.cx; bl.cy = bucket.cy; bl.cz = bucket.cz;
            br.cx = bucket.cx; br.cy = bucket.cy; br.cz = bucket.cz;
            if (axis == 0) { bl.cx = bucket.cx * 2; br.cx = bucket.cx * 2 + 1; }
            else if (axis == 1) { bl.cy = bucket.cy * 2; br.cy = bucket.cy * 2 + 1; }
            else { bl.cz = bucket.cz * 2; br.cz = bucket.cz * 2 + 1; }
            next.push_back(bl); next.push_back(br);
        }
        if (next.empty()) { return; }  // nothing left at all (should not happen)
        buckets.swap(next);
    }

    // Build child tiles from final buckets
    int childIndex = 0;
    std::vector<std::shared_ptr<TileNode>> children;
    for (size_t b = 0; b < buckets.size(); ++b)
    {
        const SplitBucket& bucket = buckets[b];
        if (bucket.tris.empty() || bucket.tris.size() == node.tris.size()) continue;

        std::shared_ptr<TileNode> child(new TileNode);
        child->depth = node.depth + 1;
        child->tris = bucket.tris;
        std::ostringstream nameBuf;
        nameBuf << "_L" << child->depth << "_" << childIndex << "_"
                << bucket.cx << "_" << bucket.cy << "_" << bucket.cz;
        child->tilePath = node.tilePath + nameBuf.str();
        splitTileRecursively(*child, objects, p);
        children.push_back(child);
        childIndex++;
    }
    if (children.size() <= 1) return;  // ineffective split: keep as leaf
    node.children = children;
}

/* ----------------------------- part & geometry ---------------------------- */

static void buildTileParts(const TileNode& node,
                           const std::vector<std::shared_ptr<SourceObject>>& objects,
                           std::vector<PartMesh>& parts)
{
    std::map<int, std::map<unsigned int, unsigned int>> remaps;
    for (size_t i = 0; i < node.tris.size(); ++i)
    {
        const TileTri& tri = node.tris[i];
        std::map<unsigned int, unsigned int>& remap = remaps[tri.obj];
        remap[tri.i0]; remap[tri.i1]; remap[tri.i2];  // ordered, ids assigned below
    }
    for (std::map<int, std::map<unsigned int, unsigned int>>::iterator itr = remaps.begin();
        itr != remaps.end(); ++itr)
    {
        unsigned int id = 0;
        for (std::map<unsigned int, unsigned int>::iterator it2 = itr->second.begin();
            it2 != itr->second.end(); ++it2) it2->second = id++;
    }

    parts.clear();
    for (std::map<int, std::map<unsigned int, unsigned int>>::iterator itr = remaps.begin();
        itr != remaps.end(); ++itr)
    {
        const SourceObject& src = *objects[itr->first];
        const std::map<unsigned int, unsigned int>& remap = itr->second;
        PartMesh pm(itr->first);
        pm.vertices.resize(remap.size());
        pm.border.resize(remap.size(), 0);
        if (src.hasNormals) pm.normals.resize(remap.size());
        if (src.hasTexcoords) pm.texcoords.resize(remap.size());
        if (src.hasColors) pm.colors.resize(remap.size());
        for (std::map<unsigned int, unsigned int>::const_iterator it2 = remap.begin();
            it2 != remap.end(); ++it2)
        {
            unsigned int srcIdx = it2->first, dstIdx = it2->second;
            pm.vertices[dstIdx] = src.vertices[srcIdx];
            if (srcIdx < src.border.size()) pm.border[dstIdx] = src.border[srcIdx];
            if (src.hasNormals && srcIdx < src.normals.size())
                pm.normals[dstIdx] = src.normals[srcIdx];
            if (src.hasTexcoords && srcIdx < src.texcoords.size())
                pm.texcoords[dstIdx] = src.texcoords[srcIdx];
            if (src.hasColors && srcIdx < src.colors.size())
                pm.colors[dstIdx] = src.colors[srcIdx];
        }
        for (size_t i = 0; i < node.tris.size(); ++i)
        {
            const TileTri& tri = node.tris[i];
            if (tri.obj != itr->first) continue;
            pm.triangles.push_back(remap.find(tri.i0)->second);
            pm.triangles.push_back(remap.find(tri.i1)->second);
            pm.triangles.push_back(remap.find(tri.i2)->second);
        }
        if (!pm.triangles.empty()) parts.push_back(pm);
    }
}

static void compactSimplified(PartMesh& pm, const std::vector<unsigned int>& newTris)
{
    std::vector<unsigned int> remap(pm.vertices.size(), 0xFFFFFFFFu);
    unsigned int count = 0;
    for (size_t i = 0; i < newTris.size(); ++i)
    {
        unsigned int& r = remap[newTris[i]];
        if (r == 0xFFFFFFFFu) r = count++;
    }
    std::vector<osg::Vec3> nv(count);
    std::vector<osg::Vec3> nn(pm.normals.size() == pm.vertices.size() ? count : 0);
    std::vector<osg::Vec2> nt(pm.texcoords.size() == pm.vertices.size() ? count : 0);
    std::vector<osg::Vec4> nc(pm.colors.size() == pm.vertices.size() ? count : 0);
    std::vector<unsigned char> nb(count, 0);
    for (size_t i = 0; i < pm.vertices.size(); ++i)
    {
        if (remap[i] == 0xFFFFFFFFu) continue;
        nv[remap[i]] = pm.vertices[i];
        if (!nn.empty()) nn[remap[i]] = pm.normals[i];
        if (!nt.empty()) nt[remap[i]] = pm.texcoords[i];
        if (!nc.empty()) nc[remap[i]] = pm.colors[i];
        if (i < pm.border.size()) nb[remap[i]] |= pm.border[i];
    }
    pm.vertices.swap(nv);
    if (!nn.empty()) pm.normals.swap(nn);
    if (!nt.empty()) pm.texcoords.swap(nt);
    if (!nc.empty()) pm.colors.swap(nc);
    pm.border.swap(nb);
    pm.triangles = newTris;
    for (size_t i = 0; i < pm.triangles.size(); ++i)
        pm.triangles[i] = remap[pm.triangles[i]];
}

static bool simplifyPart(PartMesh& pm, const SourceObject& src,
                         const OsgbTileCreator::Parameters& p, float ratio)
{
    size_t idxCount = pm.triangles.size();
    if (idxCount < 12) return false;  // too small to simplify further
    size_t target = (size_t)((double)idxCount * ratio) / 3 * 3;
    if (target < 3) target = 3;
    if (ratio <= 0.f || ratio >= 1.f || target >= idxCount) return false;

    // Pack attributes: normal(3) + uv(2) + color(4)
    bool useNormals = (!pm.normals.empty() && pm.normals.size() == pm.vertices.size());
    bool useTexcoords = (!pm.texcoords.empty() && pm.texcoords.size() == pm.vertices.size());
    bool useColors = (!pm.colors.empty() && pm.colors.size() == pm.vertices.size());
    unsigned int attrFloats = (useNormals ? 3 : 0) + (useTexcoords ? 2 : 0) + (useColors ? 4 : 0);

    if (attrFloats == 0)
    {
        // simplifyWithAttributes is the only simplifier exposing vertex_lock,
        // which we need for exact border preservation; use a zero dummy attribute.
        attrFloats = 2;
    }
    std::vector<float> attrs(pm.vertices.size() * attrFloats, 0.f);
    std::vector<float> weights;
    if (useNormals || useTexcoords || useColors)
    {
        for (size_t i = 0; i < pm.vertices.size(); ++i)
        {
            float* dst = &attrs[i * attrFloats];
            if (useNormals) { dst[0] = pm.normals[i].x(); dst[1] = pm.normals[i].y(); dst[2] = pm.normals[i].z(); dst += 3; }
            if (useTexcoords) { dst[0] = pm.texcoords[i].x(); dst[1] = pm.texcoords[i].y(); dst += 2; }
            if (useColors) { dst[0] = pm.colors[i].x(); dst[1] = pm.colors[i].y(); dst[2] = pm.colors[i].z(); dst[3] = pm.colors[i].w(); }
        }
        if (useNormals) { weights.push_back(1.f); weights.push_back(1.f); weights.push_back(1.f); }
        if (useTexcoords) { weights.push_back(1.f); weights.push_back(1.f); }
        if (useColors) { weights.push_back(1.f); weights.push_back(1.f); weights.push_back(1.f); weights.push_back(1.f); }
    }
    else
    {
        weights.push_back(0.f); weights.push_back(0.f);  // dummy attributes carry no weight
    }

    // Explicitly lock every cut vertex: meshopt_SimplifyLockBorder alone only
    // protects simple border loops, while cut-plane corners may be 'Complex'.
    std::vector<unsigned char> locks(pm.vertices.size(), 0);
    for (size_t i = 0; i < pm.vertices.size(); ++i)
        if (i < pm.border.size() && pm.border[i])
            locks[i] |= meshopt_SimplifyVertex_Lock;

    std::vector<unsigned int> newTris(idxCount);
    float resultError = 0.f;
    unsigned int options = meshopt_SimplifyLockBorder;
    size_t res = meshopt_simplifyWithAttributes(
        newTris.data(), pm.triangles.data(), idxCount,
        (const float*)pm.vertices.data(), pm.vertices.size(), sizeof(osg::Vec3),
        attrs.data(), attrFloats * sizeof(float), weights.data(), weights.size(),
        locks.data(), target, p.lodSimplifyMaxError, options, &resultError);
    if (res < 3) return false;
    newTris.resize(res);
    compactSimplified(pm, newTris);
    return true;
}

static osg::Geometry* buildPartGeometry(const PartMesh& pm, const SourceObject& src)
{
    osg::Geometry* geom = new osg::Geometry;
    geom->setName(src.name.empty() ? "TilePart" : src.name);
    if (src.userData.valid())
    {
        osg::DefaultUserDataContainer* dudc =
            dynamic_cast<osg::DefaultUserDataContainer*>(src.userData.get());
        if (dudc)
            geom->setUserDataContainer(
                new osg::DefaultUserDataContainer(*dudc, osg::CopyOp::SHALLOW_COPY));
    }

    osg::Vec3Array* va = new osg::Vec3Array(pm.vertices.begin(), pm.vertices.end());
    geom->setVertexArray(va);

    bool useNormals = (!pm.normals.empty() && pm.normals.size() == pm.vertices.size());
    if (useNormals)
    {
        osg::Vec3Array* na = new osg::Vec3Array(pm.normals.begin(), pm.normals.end());
        na->setBinding(osg::Array::BIND_PER_VERTEX);
        geom->setNormalArray(na);
    }
    else
    {
        // Flat normals per face as a fallback
        osg::Vec3Array* na = new osg::Vec3Array;
        na->reserve(pm.triangles.size());
        for (size_t i = 0; i + 2 < pm.triangles.size(); i += 3)
        {
            osg::Vec3 n = (pm.vertices[pm.triangles[i + 1]] - pm.vertices[pm.triangles[i]]) ^
                          (pm.vertices[pm.triangles[i + 2]] - pm.vertices[pm.triangles[i]]);
            if (n.length2() > 1e-20f) n.normalize();
            na->push_back(n); na->push_back(n); na->push_back(n);
        }
        na->setBinding(osg::Array::BIND_PER_VERTEX);
        geom->setNormalArray(na);
    }

    if (!pm.texcoords.empty() && pm.texcoords.size() == pm.vertices.size())
    {
        osg::Vec2Array* ta = new osg::Vec2Array(pm.texcoords.begin(), pm.texcoords.end());
        geom->setTexCoordArray(0, ta);
    }
    if (!pm.colors.empty() && pm.colors.size() == pm.vertices.size())
    {
        osg::Vec4Array* ca = new osg::Vec4Array(pm.colors.begin(), pm.colors.end());
        geom->setColorArray(ca);
    }

    osg::DrawElementsUInt* de =
        new osg::DrawElementsUInt(GL_TRIANGLES, pm.triangles.begin(), pm.triangles.end());
    geom->addPrimitiveSet(de);
    geom->setUseVertexBufferObjects(true);
    geom->setUseDisplayList(false);
    if (src.stateSet.valid()) geom->setStateSet(src.stateSet.get());
    return geom;
}

static osg::Geode* buildTileGeode(const std::vector<PartMesh>& parts,
                                  const std::vector<std::shared_ptr<SourceObject>>& objects,
                                  bool withDraco)
{
    osg::Geode* geode = new osg::Geode;
    geode->setName("TileGeode");
    for (size_t i = 0; i < parts.size(); ++i)
    {
        if (parts[i].triangles.empty()) continue;
        osg::Geometry* geom = buildPartGeometry(parts[i], *objects[parts[i].objectId]);
        if (withDraco)
        {
            osg::ref_ptr<osgVerse::DracoGeometry> dg = new osgVerse::DracoGeometry(*geom);
            geode->addDrawable(dg.get());
        }
        else
            geode->addDrawable(geom);
    }
    return geode;
}

/* ------------------------- LOD chain & file writing ----------------------- */

struct TileGeodes  // index 0 = finest ... back() = coarsest
{
    std::vector<osg::ref_ptr<osg::Geode>> levels;
};

static TileGeodes buildTileLods(const TileNode& node,
                                const std::vector<std::shared_ptr<SourceObject>>& objects,
                                const OsgbTileCreator::Parameters& p)
{
    std::vector<PartMesh> parts;
    buildTileParts(node, objects, parts);

    TileGeodes result;
    result.levels.push_back(buildTileGeode(parts, objects, p.withDraco));
    for (int k = 1; k < p.maxLodLevels; ++k)
    {
        bool any = false;
        size_t total = 0;
        for (size_t i = 0; i < parts.size(); ++i)
        {
            if (simplifyPart(parts[i], *objects[parts[i].objectId], p, p.lodSimplifyRatio))
                any = true;
            total += parts[i].triangles.size();
        }
        if (!any) break;
        result.levels.push_back(buildTileGeode(parts, objects, p.withDraco));
        if ((int)total < p.minTrianglesPerLod) break;
    }
    return result;
}

static void setPlodCenter(osg::PagedLOD* plod, const osg::BoundingBox& bbox)
{
    plod->setCenterMode(osg::LOD::USER_DEFINED_CENTER);
    plod->setCenter(bbox.center());
    plod->setRadius(bbox.radius());
}

static osg::Node* wrapForTile(OsgbTileCreator& creator, const std::string& tileName,
                              const TileGeodes& geodes, const std::vector<std::string>& childFiles,
                              const OsgbTileCreator::Parameters& p, const osg::BoundingBox& bbox)
{
    size_t n = geodes.levels.size();
    if (childFiles.empty() && n == 1) return geodes.levels[0].get();
    if (childFiles.empty())
    {
        // Pure LOD chain: tile file holds the coarsest, references finer ones
        osg::ref_ptr<osg::PagedLOD> plod = new osg::PagedLOD;
        plod->setName(tileName);
        plod->setDatabasePath("");
        plod->setRangeMode(osg::LOD::PIXEL_SIZE_ON_SCREEN);
        setPlodCenter(plod, bbox);
        plod->addChild(geodes.levels[n - 1].get());
        plod->setRange(0, 0.f, p.pixelSizeThreshold);
        plod->setFileName(1, tileName + "_LOD" + std::to_string(n - 2) + ".osgb");
        plod->setRange(1, p.pixelSizeThreshold, FLT_MAX);
        return plod.release();
    }

    // Split node: coarse inline content + finer child tile files
    osg::ref_ptr<osg::PagedLOD> plod = new osg::PagedLOD;
    plod->setName(tileName);
    plod->setDatabasePath("");
    plod->setRangeMode(osg::LOD::PIXEL_SIZE_ON_SCREEN);
    setPlodCenter(plod, bbox);
    plod->addChild(geodes.levels[n - 1].get());
    plod->setRange(0, 0.f, p.pixelSizeThreshold);
    for (size_t i = 0; i < childFiles.size(); ++i)
    {
        plod->setFileName(1 + (int)i, childFiles[i]);
        plod->setRange(1 + (int)i, p.pixelSizeThreshold, FLT_MAX);
    }
    return plod.release();
}

static bool writeTileRecursively(OsgbTileCreator& creator, TileNode& node,
                                 const std::vector<std::shared_ptr<SourceObject>>& objects,
                                 const std::string& outputDir, const OsgbTileCreator::Parameters& p)
{
    TileGeodes geodes = buildTileLods(node, objects, p);
    if (geodes.levels.empty() || !geodes.levels[0].valid()) return false;

    // Child tile files for split nodes
    std::vector<std::string> childFiles;
    for (size_t i = 0; i < node.children.size(); ++i)
        childFiles.push_back(node.children[i]->tilePath + ".osgb");

    osg::ref_ptr<osg::Node> content =
        wrapForTile(creator, node.tilePath, geodes, childFiles, p, node.bbox);
    osg::ref_ptr<osgDB::Options> options = new osgDB::Options(
        p.writeImagesEmbedded ? "WriteImageHint=IncludeFile" : "WriteImageHint=WriteOut");
    std::string mainFile = outputDir + "/" + node.tilePath + ".osgb";
    if (!osgDB::writeNodeFile(*content, mainFile, options.get()))
    {
        OSG_WARN << "[OsgbTileCreator] Failed writing " << mainFile << std::endl;
        return false;
    }
    creator.notifyTileWritten();

    // Write the LOD chain files (leaf tiles only)
    size_t n = geodes.levels.size();
    if (childFiles.empty() && n > 1)
    {
        for (int m = (int)n - 2; m >= 0; --m)
        {
            std::string lodName = node.tilePath + "_LOD" + std::to_string(m);
            osg::ref_ptr<osg::Node> lodContent;
            if (m == 0)
            {
                lodContent = geodes.levels[0];
            }
            else
            {
                float threshold = p.pixelSizeThreshold * (float)(1 << (n - 1 - m));
                osg::ref_ptr<osg::PagedLOD> plod = new osg::PagedLOD;
                plod->setName(lodName);
                plod->setDatabasePath("");
                plod->setRangeMode(osg::LOD::PIXEL_SIZE_ON_SCREEN);
                setPlodCenter(plod, node.bbox);
                plod->addChild(geodes.levels[m].get());
                plod->setRange(0, 0.f, threshold);
                plod->setFileName(1, node.tilePath + "_LOD" + std::to_string(m - 1) + ".osgb");
                plod->setRange(1, threshold, FLT_MAX);
                lodContent = plod;
            }
            std::string lodFile = outputDir + "/" + lodName + ".osgb";
            if (!osgDB::writeNodeFile(*lodContent, lodFile, options.get()))
            {
                OSG_WARN << "[OsgbTileCreator] Failed writing " << lodFile << std::endl;
                return false;
            }
            creator.notifyTileWritten();
        }
    }

    // Recurse into children
    for (size_t i = 0; i < node.children.size(); ++i)
    {
        if (!writeTileRecursively(creator, *node.children[i], objects, outputDir, p))
            return false;
    }
    return true;
}

}  // namespace

namespace osgVerse
{

OsgbTileCreator::OsgbTileCreator() : _numTiles(0), _numTriangles(0)
{}

OsgbTileCreator::~OsgbTileCreator()
{}

bool OsgbTileCreator::run(osg::Node* scene, const std::string& outputDir,
                          const std::string& rootTileName)
{
    _numTiles = 0; _numTriangles = 0; _rootFileName.clear();
    if (scene == NULL)
    {
        OSG_WARN << "[OsgbTileCreator] Invalid input scene" << std::endl;
        return false;
    }

    // 1. Collect independent objects
    std::vector<std::shared_ptr<SourceObject>> objects;
    TileGeometryCollector collector(objects, _params.weldVertices);
    scene->accept(collector);
    if (objects.empty())
    {
        OSG_WARN << "[OsgbTileCreator] The input scene has no renderable triangle data"
                 << std::endl;
        return false;
    }
    {
        std::ostringstream os; os << "[OsgbTileCreator] Collected " << objects.size()
            << " objects, " << std::flush;
        size_t nv = 0, nt = 0;
        for (size_t i = 0; i < objects.size(); ++i)
        { nv += objects[i]->vertices.size(); nt += objects[i]->triangles.size() / 3; }
        os << nv << " vertices, " << nt << " triangles" << std::endl;
        std::cerr << os.str();
    }

    // 2. Compute the top-level grid (NxM root pyramids, oblique-photography style)
    std::vector<TileTri> allTris;
    for (size_t i = 0; i < objects.size(); ++i)
    {
        const std::vector<unsigned int>& tris = objects[i]->triangles;
        for (size_t t = 0; t + 2 < tris.size(); t += 3)
        {
            TileTri tri; tri.obj = (int)i;
            tri.i0 = tris[t]; tri.i1 = tris[t + 1]; tri.i2 = tris[t + 2];
            allTris.push_back(tri);
        }
    }
    _numTriangles = allTris.size();

    osg::BoundingBox sceneBound; sceneBound.init();
    for (size_t i = 0; i < allTris.size(); ++i)
    {
        const std::vector<osg::Vec3>& vs = objects[allTris[i].obj]->vertices;
        sceneBound.expandBy(vs[allTris[i].i0]); sceneBound.expandBy(vs[allTris[i].i1]);
        sceneBound.expandBy(vs[allTris[i].i2]);
    }
    TileTopGrid grid;
    if (!grid.compute(sceneBound, allTris.size(), _params.topGrid,
                      TileTopGrid::looksGeographic(sceneBound)))
    {
        if (_params.topGrid.mode != TileTopGridOptions::SINGLE)
        {
            OSG_WARN << "[OsgbTileCreator] Invalid top-grid options, falling back to a "
                     << "single root tile" << std::endl;
            TileTopGridOptions fallback;
            fallback.mode = TileTopGridOptions::SINGLE;
            grid.compute(sceneBound, allTris.size(), fallback, false);
        }
    }

    // Assign triangles to top cells by centroid: no cutting at the top level, every
    // triangle belongs to exactly one pyramid, so neighbouring top tiles never crack
    std::vector<std::vector<TileTri>> topTris(grid.cells.size());
    for (size_t i = 0; i < allTris.size(); ++i)
    {
        const std::vector<osg::Vec3>& vs = objects[allTris[i].obj]->vertices;
        const osg::Vec3& a = vs[allTris[i].i0];
        const osg::Vec3& b = vs[allTris[i].i1];
        const osg::Vec3& c = vs[allTris[i].i2];
        int idx = grid.cellIndexAt((a.x() + b.x() + c.x()) / 3.f, (a.y() + b.y() + c.y()) / 3.f);
        if (idx < 0) idx = 0;
        topTris[idx].push_back(allTris[i]);
    }

    // 3. Split + write one pyramid per top cell
    if (!osgDB::fileExists(outputDir) && !osgDB::makeDirectory(outputDir))
    {
        OSG_WARN << "[OsgbTileCreator] Cannot create output dir: " << outputDir << std::endl;
        return false;
    }
    _rootFileNames.clear();
    for (size_t c = 0; c < grid.cells.size(); ++c)
    {
        if (topTris[c].empty()) continue;
        std::shared_ptr<TileNode> root(new TileNode);
        root->tilePath = TileTopGrid::tileNameFor(rootTileName, grid.cells[c].ix, grid.cells[c].iy);
        root->tris.swap(topTris[c]);
        OSG_NOTICE << "[OsgbTileCreator] Root tile " << root->tilePath << ": "
                   << root->tris.size() << " triangles" << std::endl;
        splitTileRecursively(*root, objects, _params);
        if (!writeTileRecursively(*this, *root, objects, outputDir, _params)) return false;
        _rootFileNames.push_back(osgDB::concatPaths(outputDir, root->tilePath + ".osgb"));
    }
    _rootFileName = _rootFileNames.empty() ? std::string() : _rootFileNames.front();
    OSG_NOTICE << "[OsgbTileCreator] Finished: " << _numTiles << " tile files, "
               << _numTriangles << " source triangles, " << _rootFileNames.size()
               << " root tiles => " << _rootFileName << std::endl;
    return true;
}

}
