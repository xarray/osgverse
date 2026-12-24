#include <osg/Geode>
#include <osg/Group>
#include <osg/MatrixTransform>
#include <osg/PositionAttitudeTransform>
#include <osg/PagedLOD>
#include <osg/PolygonOffset>
#include <osg/Texture>
#include <osg/ValueObject>
#include <osgDB/WriteFile>
#include <osgDB/FileUtils>
#include <osgDB/FileNameUtils>
#include <algorithm>
#include <meshoptimizer/meshoptimizer.h>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include "DracoProcessor.h"
#include "OsgbTileCreator.h"
#include "Utilities.h"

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
    osg::BoundingBox bbox;              // world bbox of this source object
    size_t numTriangles;                // triangle count after collection
    float footprint;                    // largest bbox face area: visual size of this object
    std::string metadataJson;           // nearest ancestor "MetadataJSON" user value
    std::vector<osg::Vec3> vertices, normals;
    std::vector<osg::Vec2> texcoords;
    std::vector<osg::Vec4> colors, tangents;
    std::vector<unsigned int> triangles;
    std::vector<unsigned char> border;  // 1 = vertex created by an exact tile cutting
    bool hasNormals, hasTexcoords, hasColors, hasTangents;
    SourceObject() : numTriangles(0), footprint(0.0f), hasNormals(false),
                     hasTexcoords(false), hasColors(false), hasTangents(false) {}
};

struct TileTri { int obj; unsigned int i0, i1, i2; };

struct PartMesh
{
    int objectId;
    std::vector<osg::Vec3> vertices, normals;
    std::vector<osg::Vec2> texcoords;
    std::vector<osg::Vec4> colors, tangents;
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
    float footprintWeight;           // largest object footprint present in this tile
    osg::ref_ptr<osg::Geode> proxy;  // internal node: budgeted far-view content, tris freed
    std::vector<std::shared_ptr<TileNode>> children;
    TileNode() : depth(0), footprintWeight(0.0f) {}
};

/* ------------------------------- collecting ------------------------------- */

class TileGeometryCollector : public osg::NodeVisitor
{
public:
    TileGeometryCollector(std::vector<std::shared_ptr<SourceObject>>& objects, bool weld,
                          bool keepMetadata)
        : _objects(objects), _weld(weld), _keepMetadata(keepMetadata), _warned(false)
    { setTraversalMode(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN); }

    void apply(osg::Transform& t)
    {
        _nodes.push_back(&t);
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
        _nodes.pop_back();
    }

    void apply(osg::Group& g)
    {
        _nodes.push_back(&g);
        _stateSets.push_back(g.getStateSet()); traverse(g); _stateSets.pop_back();
        _nodes.pop_back();
    }

    void apply(osg::Geode& geode)
    {
        _nodes.push_back(&geode);
        _stateSets.push_back(geode.getStateSet()); traverse(geode); _stateSets.pop_back();
        _nodes.pop_back();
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
    void collectObjectMetadata(SourceObject& obj, osg::Geometry& geom);

    static bool isInternalUserObject(const osg::Object* obj)
    {   // Pipeline::setPipelineMask() / ResourceManager::setSharingMask() store masks as user values
        return obj != NULL && (obj->getName() == "PipelineMask"  || obj->getName() == "PipelineFlags"
                            || obj->getName() == "SharingMask"   || obj->getName() == "SharingFlags");
    }

    bool mergeUserObjects(osg::Object* owner, std::set<const osg::Object*>& seen,
                          std::set<std::string>& valueNames,
                          osg::DefaultUserDataContainer* merged)
    {
        osg::UserDataContainer* udc = owner ? owner->getUserDataContainer() : NULL;
        if (!udc) return false;
        bool any = false;
        for (unsigned int i = 0; i < udc->getNumUserObjects(); ++i)
        {
            osg::Object* object = udc->getUserObject(i);
            if (!object || isInternalUserObject(object) || seen.count(object)) continue;
            osg::ValueObject* value = object->asValueObject();
            const std::string& key = object->getName();
            if (value && !key.empty())
            {   // nearest node wins for duplicated user values
                if (valueNames.count(key)) continue;
                valueNames.insert(key);
            }
            seen.insert(object); merged->addUserObject(object); any = true;
        }
        return any;
    }

    std::vector<std::shared_ptr<SourceObject>>& _objects;
    std::vector<osg::Matrix> _matrices;
    std::vector<osg::StateSet*> _stateSets;
    std::vector<osg::Node*> _nodes;   // ancestor chain of the current geometry
    bool _weld, _keepMetadata, _warned;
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
        if (obj.hasTangents && i < obj.tangents.size())
        { const osg::Vec4& t = obj.tangents[i];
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
    std::vector<osg::Vec4> newTg(obj.hasTangents ? lookup.size() : 0);
    std::vector<unsigned char> newB(lookup.size(), 0);
    for (size_t i = 0; i < n; ++i)
    {
        unsigned int r = remap[i];
        if (r == 0xFFFFFFFFu) continue;
        newV[r] = obj.vertices[i];
        if (obj.hasNormals && i < obj.normals.size()) newN[r] = obj.normals[i];
        if (obj.hasTexcoords && i < obj.texcoords.size()) newT[r] = obj.texcoords[i];
        if (obj.hasColors && i < obj.colors.size()) newC[r] = obj.colors[i];
        if (obj.hasTangents && i < obj.tangents.size()) newTg[r] = obj.tangents[i];
        if (i < obj.border.size()) newB[r] |= obj.border[i];
    }
    for (size_t i = 0; i < obj.triangles.size(); ++i)
        obj.triangles[i] = remap[obj.triangles[i]];
    obj.vertices.swap(newV);
    if (obj.hasNormals) obj.normals.swap(newN);
    if (obj.hasTexcoords) obj.texcoords.swap(newT);
    if (obj.hasColors) obj.colors.swap(newC);
    if (obj.hasTangents) obj.tangents.swap(newTg);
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

    // Tangents (vertex attribute 6, osg_Tangent) keep normal mapping alive. They are
    // generated on load by the osgVerse read callback, so dropping them would make
    // tiled PBR surfaces lose their normal maps while the source scene keeps them.
    osg::Vec4Array* tga = dynamic_cast<osg::Vec4Array*>(geom.getVertexAttribArray(6));
    if (tga && !tga->empty() &&
        geom.getVertexAttribBinding(6) == osg::Geometry::BIND_PER_VERTEX)
    {
        obj->hasTangents = true;
        obj->tangents.resize(n);
        size_t k = osg::minimum(n, tga->size());
        for (size_t i = 0; i < k; ++i)
        {
            osg::Vec4 tg = (*tga)[i];
            if (withMatrix)
            {
                osg::Vec3 dir = osg::Matrix::transform3x3(osg::Vec3(tg.x(), tg.y(), tg.z()), m);
                if (dir.length2() > 1e-12f) dir.normalize();
                tg.set(dir.x(), dir.y(), dir.z(), tg.w());
            }
            obj->tangents[i] = tg;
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
    obj->numTriangles = obj->triangles.size() / 3;
    for (size_t i = 0; i + 2 < obj->triangles.size(); i += 3)
    {
        obj->bbox.expandBy(obj->vertices[obj->triangles[i]]);
        obj->bbox.expandBy(obj->vertices[obj->triangles[i + 1]]);
        obj->bbox.expandBy(obj->vertices[obj->triangles[i + 2]]);
    }
    // Largest bounding-box face area is the practical visual importance of an
    // object for far views: terrain and building shells cover a lot of screen with
    // comparatively few triangles, while interior clutter is triangle-dense but
    // tiny. Ranking by triangle count would keep the clutter and drop the shell
    // from coarse LODs.
    const float fx = obj->bbox.xMax() - obj->bbox.xMin();
    const float fy = obj->bbox.yMax() - obj->bbox.yMin();
    const float fz = obj->bbox.zMax() - obj->bbox.zMin();
    obj->footprint = std::max(fx * fy, std::max(fx * fz, fy * fz));
    if (!std::isfinite(obj->footprint) || obj->footprint < 0.0f) obj->footprint = 0.0f;
    if (_keepMetadata) collectObjectMetadata(*obj, geom);
    _objects.push_back(obj);
}

void TileGeometryCollector::collectObjectMetadata(SourceObject& obj, osg::Geometry& geom)
{
    // Nearest ancestor carrying a pre-serialized metadata JSON (BIM elements)
    for (int i = (int)_nodes.size() - 1; i >= 0 && obj.metadataJson.empty(); --i)
        _nodes[i]->getUserValue("MetadataJSON", obj.metadataJson);
    if (obj.metadataJson.empty()) geom.getUserValue("MetadataJSON", obj.metadataJson);

    // Nearest meaningful node name: BIM geometries are unnamed, the element Group
    // carries the element name while "part"/"geometry" are helper nodes.
    for (int i = (int)_nodes.size() - 1; i >= 0; --i)
    {
        const std::string& nodeName = _nodes[i]->getName();
        if (!nodeName.empty() && nodeName != "geometry" && nodeName != "part")
        { obj.name = nodeName; break; }
    }
    if (obj.name.empty()) obj.name = geom.getName();

    // Merge ancestor + own user objects (shared references, no deep copy), the
    // closest node winning for duplicated user-value keys
    osg::ref_ptr<osg::DefaultUserDataContainer> merged = new osg::DefaultUserDataContainer;
    std::set<const osg::Object*> seen; std::set<std::string> valueNames; bool any = false;
    any |= mergeUserObjects(&geom, seen, valueNames, merged.get());
    for (int i = (int)_nodes.size() - 1; i >= 0; --i)
        any |= mergeUserObjects(_nodes[i], seen, valueNames, merged.get());
    if (any) obj.userData = merged;
}

/* ------------------------------- splitting -------------------------------- */

struct EdgeCutCache
{
    // per source object: edge(min,max vertex id) -> cut vertex id appended to arrays
    std::map<int, std::map<std::pair<unsigned int, unsigned int>, unsigned int>> maps;
};

/* Objects that are small enough to be kept whole: they are assigned to one side
   of a split plane (by their bbox center) instead of being cut. */
static bool isSnappableObject(const SourceObject& src, const OsgbTileCreator::Parameters& p)
{
    if (p.maxObjectTrianglesToCut > 0 && src.numTriangles <= (size_t)p.maxObjectTrianglesToCut)
        return true;
    if (p.maxObjectExtentToCut > 0.0f && src.bbox.valid())
    {
        const osg::Vec3 ext = src.bbox._max - src.bbox._min;
        if (std::max(std::max(ext.x(), ext.y()), ext.z()) < p.maxObjectExtentToCut)
            return true;
    }
    return false;
}

/* Cut triangle set with an axis-aligned plane; exact shared cut vertices.
   Snappable objects crossing the plane are moved whole to the side of their
   bbox center instead of being cut (no cracks are introduced, only overlap). */
static void splitTriangleList(const std::vector<std::shared_ptr<SourceObject>>& objects,
                              const std::vector<TileTri>& tris, int axis, float q,
                              std::vector<TileTri>& left, std::vector<TileTri>& right,
                              EdgeCutCache& cuts, const std::vector<char>& snappable,
                              std::set<int>* snapped)
{
    left.clear(); right.clear();

    // Objects crossing this plane that must stay whole
    std::map<int, bool> snapSide;  // object id -> true = left side
    for (size_t i = 0; i < tris.size(); ++i)
    {
        const TileTri& tri = tris[i];
        if (snapSide.count(tri.obj) || !snappable[tri.obj]) continue;
        const std::vector<osg::Vec3>& vs = objects[tri.obj]->vertices;
        const float c0 = vs[tri.i0][axis], c1 = vs[tri.i1][axis], c2 = vs[tri.i2][axis];
        const float minC = osg::minimum(osg::minimum(c0, c1), c2);
        const float maxC = osg::maximum(osg::maximum(c0, c1), c2);
        if (minC < q && maxC > q)
        {
            const osg::BoundingBox& bb = objects[tri.obj]->bbox;
            snapSide[tri.obj] = bb.valid() ? (bb.center()[axis] <= q) : true;
            if (snapped) snapped->insert(tri.obj);
        }
    }

    for (size_t i = 0; i < tris.size(); ++i)
    {
        const TileTri& tri = tris[i];
        SourceObject& obj = *objects[tri.obj];
        // NOTE: copies, NOT references — push_back() below may reallocate the vectors
        const osg::Vec3 va = obj.vertices[tri.i0];
        const osg::Vec3 vb = obj.vertices[tri.i1];
        const osg::Vec3 vc = obj.vertices[tri.i2];
        float c0 = va[axis], c1 = vb[axis], c2 = vc[axis];

        std::map<int, bool>::const_iterator snap = snapSide.find(tri.obj);
        if (snap != snapSide.end())
        {   // Whole object goes to one side: never cut, never duplicated
            if (snap->second) left.push_back(tri); else right.push_back(tri);
            continue;
        }

        // Pre-existing vertices lying on the split plane are shared by both children, so
        // they must be locked in coarse LODs just like the vertices created by cutting;
        // otherwise they can be simplified away and the shared border develops cracks.
        const float eps = std::max(1e-6f, (std::abs(q) + 1.0f) * 1e-5f);
        const unsigned int triIds[3] = { tri.i0, tri.i1, tri.i2 };
        for (int k = 0; k < 3; ++k)
        {
            const unsigned int id = triIds[k];
            if (id < obj.vertices.size() && id < obj.border.size() &&
                std::abs(obj.vertices[id][axis] - q) <= eps)
                obj.border[id] = 1;
        }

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
                    if (so.hasTangents)
                    {
                        if (so.tangents.size() > tri.i0 && so.tangents.size() > tri.i1 &&
                            so.tangents.size() > tri.i2)
                        {
                            const osg::Vec4 g0 = so.tangents[tri.i0];
                            const osg::Vec4 g1 = so.tangents[tri.i1];
                            const osg::Vec4 g2 = so.tangents[tri.i2];
                            osg::Vec4 gCur = (cur == tri.i0) ? g0 : ((cur == tri.i1) ? g1 : g2);
                            osg::Vec4 gNxt = (nxt == tri.i0) ? g0 : ((nxt == tri.i1) ? g1 : g2);
                            osg::Vec4 gA = (cur < nxt) ? gCur : gNxt;
                            osg::Vec4 gB = (cur < nxt) ? gNxt : gCur;
                            osg::Vec3 dir(gA.x() + (gB.x() - gA.x()) * t,
                                          gA.y() + (gB.y() - gA.y()) * t,
                                          gA.z() + (gB.z() - gA.z()) * t);
                            if (dir.length2() > 1e-12f) dir.normalize(); else dir = osg::Vec3(gA.x(), gA.y(), gA.z());
                            float w = (gA.w() + (gB.w() - gA.w()) * t) < 0.f ? -1.f : 1.f;
                            so.tangents.push_back(osg::Vec4(dir.x(), dir.y(), dir.z(), w));
                        }
                        else so.tangents.push_back(osg::Vec4(1.f, 0.f, 0.f, 1.f));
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
    node.footprintWeight = 0.0f;
    std::vector<char> seen(objects.size(), 0);
    for (size_t i = 0; i < node.tris.size(); ++i)
    {
        const TileTri& tri = node.tris[i];
        const std::vector<osg::Vec3>& vs = objects[tri.obj]->vertices;
        node.bbox.expandBy(vs[tri.i0]); node.bbox.expandBy(vs[tri.i1]); node.bbox.expandBy(vs[tri.i2]);
        if (!seen[tri.obj])
        {
            seen[tri.obj] = 1;
            node.footprintWeight = std::max(node.footprintWeight, objects[tri.obj]->footprint);
        }
    }
}

struct SplitBucket
{
    std::vector<TileTri> tris;
    int cx, cy, cz;
    SplitBucket() : cx(0), cy(0), cz(0) {}
};

static osg::Geode* buildTileGeode(const std::vector<PartMesh>& parts,
                                  const std::vector<std::shared_ptr<SourceObject>>& objects,
                                  bool withDraco);
static void buildParentParts(const TileNode& node,
                             const std::vector<std::shared_ptr<SourceObject>>& objects,
                             const OsgbTileCreator::Parameters& p,
                             std::vector<PartMesh>& outParts,
                             std::vector<std::shared_ptr<SourceObject>>& outSources);

static void splitTileRecursively(TileNode& node,
                                 const std::vector<std::shared_ptr<SourceObject>>& objects,
                                 const OsgbTileCreator::Parameters& p,
                                 const std::vector<char>& snappable, std::set<int>& snapped)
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
            splitTriangleList(objects, bucket.tris, axis, q, leftTris, rightTris, cuts,
                              snappable, &snapped);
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

    // Safety net: when planes duplicate much more geometry than they partition,
    // continuing deeper would exhaust memory without reducing tile size.
    size_t childTris = 0;
    for (size_t b = 0; b < buckets.size(); ++b) childTris += buckets[b].tris.size();
    if (childTris > node.tris.size() * 3 / 2)
    {
        static bool warned = false;
        if (!warned)
        {
            OSG_WARN << "[OsgbTileCreator] Split plane duplicates too much geometry ("
                     << node.tris.size() << " -> " << childTris
                     << "); stopping subdivision at depth " << node.depth
                     << " to avoid memory exhaustion" << std::endl;
            warned = true;
        }
        return;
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
        splitTileRecursively(*child, objects, p, snappable, snapped);
        children.push_back(child);
        childIndex++;
    }
    if (children.size() <= 1) return;  // ineffective split: keep as leaf
    node.children = children;

    // Build the bounded far-view proxy now and release the full triangle list:
    // retaining it at every level makes memory grow as depth x scene size.
    std::vector<PartMesh> parts;
    std::vector<std::shared_ptr<SourceObject>> sources;
    buildParentParts(node, objects, p, parts, sources);
    if (!parts.empty()) node.proxy = buildTileGeode(parts, sources, p.withDraco);
    std::vector<TileTri>().swap(node.tris);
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
        if (src.hasTangents) pm.tangents.resize(remap.size());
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
            if (src.hasTangents && srcIdx < src.tangents.size())
                pm.tangents[dstIdx] = src.tangents[srcIdx];
        }
        // Robust border lock: a vertex lying on one of the tile's own bounding-box
        // faces is shared with a neighbouring tile even when the cut did not create
        // it (coincident original vertices, or vertices shared across top-grid cells).
        // Locking it here keeps coarse LODs crack-free.
        const osg::BoundingBox& tb = node.bbox;
        if (tb.valid())
        {
            const float ex = std::max(1e-4f, (tb.xMax() - tb.xMin()) * 1e-5f);
            const float ey = std::max(1e-4f, (tb.yMax() - tb.yMin()) * 1e-5f);
            const float ez = std::max(1e-4f, (tb.zMax() - tb.zMin()) * 1e-5f);
            for (size_t i = 0; i < pm.vertices.size(); ++i)
            {
                const osg::Vec3& v = pm.vertices[i];
                if (std::abs(v.x() - tb.xMin()) <= ex || std::abs(v.x() - tb.xMax()) <= ex ||
                    std::abs(v.y() - tb.yMin()) <= ey || std::abs(v.y() - tb.yMax()) <= ey ||
                    std::abs(v.z() - tb.zMin()) <= ez || std::abs(v.z() - tb.zMax()) <= ez)
                    pm.border[i] = 1;
            }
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
    std::vector<osg::Vec4> ntg(pm.tangents.size() == pm.vertices.size() ? count : 0);
    std::vector<unsigned char> nb(count, 0);
    for (size_t i = 0; i < pm.vertices.size(); ++i)
    {
        if (remap[i] == 0xFFFFFFFFu) continue;
        nv[remap[i]] = pm.vertices[i];
        if (!nn.empty()) nn[remap[i]] = pm.normals[i];
        if (!nt.empty()) nt[remap[i]] = pm.texcoords[i];
        if (!nc.empty()) nc[remap[i]] = pm.colors[i];
        if (!ntg.empty()) ntg[remap[i]] = pm.tangents[i];
        if (i < pm.border.size()) nb[remap[i]] |= pm.border[i];
    }
    pm.vertices.swap(nv);
    if (!nn.empty()) pm.normals.swap(nn);
    if (!nt.empty()) pm.texcoords.swap(nt);
    if (!nc.empty()) pm.colors.swap(nc);
    if (!ntg.empty()) pm.tangents.swap(ntg);
    pm.border.swap(nb);
    pm.triangles = newTris;
    for (size_t i = 0; i < pm.triangles.size(); ++i)
        pm.triangles[i] = remap[pm.triangles[i]];
}

/* Simplify one part down to targetIndices (absolute), optionally keeping the cut
   borders locked. Absolute targets let parent content hit a fixed budget in one pass
   instead of halving the whole subtree several times. */
static bool simplifyPartToTarget(PartMesh& pm,
                                 size_t targetIndices, float maxError, bool lockBorder)
{
    size_t idxCount = pm.triangles.size();
    if (idxCount < 12) return false;  // too small to simplify further
    size_t target = targetIndices / 3 * 3;
    if (target < 3) target = 3;
    if (target >= idxCount) return false;

    // Pack attributes: normal(3) + uv(2) + color(4) + tangent(4)
    bool useNormals = (!pm.normals.empty() && pm.normals.size() == pm.vertices.size());
    bool useTexcoords = (!pm.texcoords.empty() && pm.texcoords.size() == pm.vertices.size());
    bool useColors = (!pm.colors.empty() && pm.colors.size() == pm.vertices.size());
    bool useTangents = (!pm.tangents.empty() && pm.tangents.size() == pm.vertices.size());
    unsigned int attrFloats = (useNormals ? 3 : 0) + (useTexcoords ? 2 : 0) +
                              (useColors ? 4 : 0) + (useTangents ? 3 : 0);

    if (attrFloats == 0)
    {
        // simplifyWithAttributes is the only simplifier exposing vertex_lock,
        // which we need for exact border preservation; use a zero dummy attribute.
        attrFloats = 2;
    }
    std::vector<float> attrs(pm.vertices.size() * attrFloats, 0.f);
    std::vector<float> weights;
    if (useNormals || useTexcoords || useColors || useTangents)
    {
        for (size_t i = 0; i < pm.vertices.size(); ++i)
        {
            float* dst = &attrs[i * attrFloats];
            if (useNormals) { dst[0] = pm.normals[i].x(); dst[1] = pm.normals[i].y(); dst[2] = pm.normals[i].z(); dst += 3; }
            if (useTexcoords) { dst[0] = pm.texcoords[i].x(); dst[1] = pm.texcoords[i].y(); dst += 2; }
            if (useColors) { dst[0] = pm.colors[i].x(); dst[1] = pm.colors[i].y(); dst[2] = pm.colors[i].z(); dst[3] = pm.colors[i].w(); dst += 4; }
            // Tangent handedness (w) is a sign, not a spatial attribute: only xyz is weighted
            if (useTangents) { dst[0] = pm.tangents[i].x(); dst[1] = pm.tangents[i].y(); dst[2] = pm.tangents[i].z(); }
        }
        if (useNormals) { weights.push_back(1.f); weights.push_back(1.f); weights.push_back(1.f); }
        if (useTexcoords) { weights.push_back(1.f); weights.push_back(1.f); }
        if (useColors) { weights.push_back(1.f); weights.push_back(1.f); weights.push_back(1.f); weights.push_back(1.f); }
        if (useTangents) { weights.push_back(1.f); weights.push_back(1.f); weights.push_back(1.f); }
    }
    else
    {
        weights.push_back(0.f); weights.push_back(0.f);  // dummy attributes carry no weight
    }

    // Explicitly lock every cut vertex: meshopt_SimplifyLockBorder alone only
    // protects simple border loops, while cut-plane corners may be 'Complex'.
    // Parent proxies do not need exact borders and skip the locks to allow a
    // much stronger reduction.
    std::vector<unsigned char> locks(pm.vertices.size(), 0);
    if (lockBorder)
        for (size_t i = 0; i < pm.vertices.size(); ++i)
            if (i < pm.border.size() && pm.border[i])
                locks[i] |= meshopt_SimplifyVertex_Lock;

    std::vector<unsigned int> newTris(idxCount);
    float resultError = 0.f;
    unsigned int options = lockBorder ? meshopt_SimplifyLockBorder : 0;
    size_t res = meshopt_simplifyWithAttributes(
        newTris.data(), pm.triangles.data(), idxCount,
        (const float*)pm.vertices.data(), pm.vertices.size(), sizeof(osg::Vec3),
        attrs.data(), attrFloats * sizeof(float), weights.data(), weights.size(),
        locks.data(), target, maxError, options, &resultError);
    if (res < 3) return false;
    newTris.resize(res);

    // Vertex locks normally keep the cut vertices, but a locked vertex can still end up
    // without any surviving triangle. Dropping such a vertex would open a crack against
    // the neighbour tile, so in that (rare) case keep the part unsimplified.
    if (lockBorder)
    {
        std::vector<unsigned char> used(pm.vertices.size(), 0);
        for (size_t i = 0; i < res; ++i) used[newTris[i]] = 1;
        for (size_t i = 0; i < pm.vertices.size() && i < pm.border.size(); ++i)
            if (pm.border[i] && !used[i]) return false;
    }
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
    if (!src.metadataJson.empty()) geom->setUserValue("MetadataJSON", src.metadataJson);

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
    if (!pm.tangents.empty() && pm.tangents.size() == pm.vertices.size())
    {
        osg::Vec4Array* ga = new osg::Vec4Array(pm.tangents.begin(), pm.tangents.end());
        geom->setVertexAttribArray(6, ga);  // osg_Tangent, keeps PBR normal mapping
        geom->setVertexAttribBinding(6, osg::Geometry::BIND_PER_VERTEX);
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

static size_t countPartTriangles(const std::vector<PartMesh>& parts)
{
    size_t total = 0;
    for (size_t i = 0; i < parts.size(); ++i) total += parts[i].triangles.size() / 3;
    return total;
}

/* Large thin sheets (highway decks, ground plates, ring ramps) degenerate under
   locked-border simplification, so they are kept at full resolution instead. */
static bool skipSimplifyForPart(const SourceObject& src, float maxExtent)
{
    if (maxExtent <= 0.0f || !src.bbox.valid()) return false;
    const float ex = src.bbox.xMax() - src.bbox.xMin();
    const float ey = src.bbox.yMax() - src.bbox.yMin();
    return std::max(ex, ey) > maxExtent;
}

/* Internal-node proxy content: merge the subtree parts by StateSet (materials keep
   their state; single-object separation is only needed at the finest level) and
   simplify each merged group to a share of Parameters::parentTriangleBudget.
   Without this, an internal node keeps (almost) the whole subtree geometry in its
   inline content, which is what made Tile_+000_+000.osgb hundreds of MB. */
static void buildParentParts(const TileNode& node,
                             const std::vector<std::shared_ptr<SourceObject>>& objects,
                             const OsgbTileCreator::Parameters& p,
                             std::vector<PartMesh>& outParts,
                             std::vector<std::shared_ptr<SourceObject>>& outSources)
{
    const size_t budget = (p.parentTriangleBudget > 0) ? (size_t)p.parentTriangleBudget
                                                       : (size_t)-1;
    const size_t sourceTriangles = node.tris.size();

    std::map<int, size_t> triCounts;
    for (size_t i = 0; i < node.tris.size(); ++i) triCounts[node.tris[i].obj]++;
    // Architectural / site meshes partition facades and roofs into many small parts
    // (panels, mullions, louvres) whose XY footprint is tiny; dropping them by footprint
    // leaves holes when zooming out. For normal object counts keep every object, merge
    // by StateSet and simplify the whole subtree to the budget. Only guard extreme BIM
    // graphs (> 20000 objects) by footprint selection before materialising geometry.
    const bool keepAllObjects = (budget == (size_t)-1) || (triCounts.size() <= 20000);
    TileNode selected; selected.depth = node.depth;
    if (keepAllObjects)
    {
        selected.tris = node.tris;
    }
    else
    {
        struct ObjectRank { float footprint; size_t tris; int id; };
        std::vector<ObjectRank> bySize;
        for (std::map<int, size_t>::const_iterator itr = triCounts.begin();
             itr != triCounts.end(); ++itr)
        {
            ObjectRank r; r.id = itr->first; r.tris = itr->second;
            r.footprint = objects[itr->first]->footprint;
            bySize.push_back(r);
        }
        std::sort(bySize.begin(), bySize.end(), [](const ObjectRank& a, const ObjectRank& b)
            { return a.footprint != b.footprint ? a.footprint > b.footprint : a.tris > b.tris; });
        std::set<int> keptObjects;
        size_t selectedTris = 0;
        for (size_t i = 0; i < bySize.size(); ++i)
        {
            if (selectedTris != 0 && selectedTris + bySize[i].tris > budget) continue;
            keptObjects.insert(bySize[i].id); selectedTris += bySize[i].tris;
        }
        selected.tris.reserve(selectedTris);
        for (size_t i = 0; i < node.tris.size(); ++i)
            if (keptObjects.count(node.tris[i].obj)) selected.tris.push_back(node.tris[i]);
    }
    std::vector<PartMesh> parts;
    buildTileParts(selected, objects, parts);
    outParts.clear(); outSources.clear();
    if (parts.empty()) return;
    std::vector<char> keep(parts.size(), 1);
    size_t keptTriangles = 0;
    for (size_t i = 0; i < parts.size(); ++i)
        keptTriangles += parts[i].triangles.size() / 3;

    // Large flat sheets must never be meshopt-simplified: collapses along their flat
    // directions have near-zero planar deviation, so no error bound can stop meshopt
    // from creating giant triangles that read as broken fins. The budget is a soft
    // target: when large parts alone exceed it, they are kept whole (with a warning)
    // rather than simplified or dropped — dropping reopens the far-view holes and
    // simplifying reintroduces the fins.
    std::vector<char> partRaw(parts.size(), 0);
    size_t rawTriangles = 0;
    for (size_t i = 0; i < parts.size(); ++i)
    {
        partRaw[i] = keepAllObjects &&
                     skipSimplifyForPart(*objects[parts[i].objectId], p.simplifyMaxExtent) ? 1 : 0;
        if (partRaw[i]) rawTriangles += parts[i].triangles.size() / 3;
    }

    if (!keepAllObjects)
    {
        std::vector<size_t> order(parts.size());
        for (size_t i = 0; i < parts.size(); ++i) order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b)
            { return objects[parts[a].objectId]->footprint > objects[parts[b].objectId]->footprint; });

        std::fill(keep.begin(), keep.end(), 0);
        keptTriangles = 0;
        for (size_t k = 0; k < order.size(); ++k)
        {
            const size_t idx = order[k];
            const size_t triCount = parts[idx].triangles.size() / 3;
            if (triCount == 0) continue;
            if (keptTriangles == 0 || keptTriangles + triCount <= budget)
            {
                keep[idx] = 1; keptTriangles += triCount;
            }
            else
            {
                std::vector<osg::Vec3>().swap(parts[idx].vertices);
                std::vector<osg::Vec3>().swap(parts[idx].normals);
                std::vector<osg::Vec2>().swap(parts[idx].texcoords);
                std::vector<osg::Vec4>().swap(parts[idx].colors);
                std::vector<osg::Vec4>().swap(parts[idx].tangents);
                std::vector<unsigned int>().swap(parts[idx].triangles);
                std::vector<unsigned char>().swap(parts[idx].border);
            }
        }
    }
    OSG_INFO << "[OsgbTileCreator] Parent proxy " << node.tilePath << ": "
             << (keepAllObjects ? "simplifying all objects, " : "keeping ") << keptTriangles
             << " of " << sourceTriangles << " triangles (budget "
             << (p.parentTriangleBudget > 0 ? p.parentTriangleBudget : 0) << ")" << std::endl;

    bool anyNormals = false, anyTexcoords = false, anyColors = false, anyTangents = false;
    struct GroupKey
    {
        const osg::StateSet* ss; bool raw;
        bool operator<(const GroupKey& b) const
        { return ss != b.ss ? ss < b.ss : raw < b.raw; }
    };
    std::map<GroupKey, std::vector<size_t>> groups;
    for (size_t i = 0; i < parts.size(); ++i)
    {
        if (!keep[i]) continue;
        const SourceObject& src = *objects[parts[i].objectId];
        // Large sheets merge into their own group and skip simplification below
        GroupKey key; key.ss = src.stateSet.get();
        key.raw = partRaw[i] != 0;
        groups[key].push_back(i);
        anyNormals |= (!parts[i].normals.empty() &&
                       parts[i].normals.size() == parts[i].vertices.size());
        anyTexcoords |= (!parts[i].texcoords.empty() &&
                         parts[i].texcoords.size() == parts[i].vertices.size());
        anyColors |= (!parts[i].colors.empty() &&
                      parts[i].colors.size() == parts[i].vertices.size());
        anyTangents |= (!parts[i].tangents.empty() &&
                        parts[i].tangents.size() == parts[i].vertices.size());
    }

    std::vector<char> rawGroup;
    for (std::map<GroupKey, std::vector<size_t>>::iterator itr = groups.begin();
         itr != groups.end(); ++itr)
    {
        std::shared_ptr<SourceObject> src(new SourceObject);
        src->stateSet = const_cast<osg::StateSet*>(itr->first.ss);
        src->name = "TileLOD";
        PartMesh merged((int)outSources.size());
        for (size_t k = 0; k < itr->second.size(); ++k)
        {
            PartMesh& part = parts[itr->second[k]];
            const size_t vertexCount = part.vertices.size();
            const size_t base = merged.vertices.size();
            merged.vertices.insert(merged.vertices.end(),
                std::make_move_iterator(part.vertices.begin()),
                std::make_move_iterator(part.vertices.end()));

            if (anyNormals)
            {
                if (part.normals.size() == vertexCount)
                    merged.normals.insert(merged.normals.end(),
                        std::make_move_iterator(part.normals.begin()),
                        std::make_move_iterator(part.normals.end()));
                else
                    merged.normals.insert(merged.normals.end(), vertexCount,
                                          osg::Vec3(0.0f, 0.0f, 1.0f));
            }
            if (anyTexcoords)
            {
                if (part.texcoords.size() == vertexCount)
                    merged.texcoords.insert(merged.texcoords.end(),
                        std::make_move_iterator(part.texcoords.begin()),
                        std::make_move_iterator(part.texcoords.end()));
                else
                    merged.texcoords.insert(merged.texcoords.end(), vertexCount,
                                            osg::Vec2(0.0f, 0.0f));
            }
            if (anyColors)
            {
                if (part.colors.size() == vertexCount)
                    merged.colors.insert(merged.colors.end(),
                        std::make_move_iterator(part.colors.begin()),
                        std::make_move_iterator(part.colors.end()));
                else
                    merged.colors.insert(merged.colors.end(), vertexCount,
                                         osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f));
            }
            if (anyTangents)
            {
                if (part.tangents.size() == vertexCount)
                    merged.tangents.insert(merged.tangents.end(),
                        std::make_move_iterator(part.tangents.begin()),
                        std::make_move_iterator(part.tangents.end()));
                else
                    merged.tangents.insert(merged.tangents.end(), vertexCount,
                                           osg::Vec4(1.0f, 0.0f, 0.0f, 1.0f));
            }
            merged.border.insert(merged.border.end(), vertexCount, 0);
            for (size_t t = 0; t < part.triangles.size(); ++t)
                merged.triangles.push_back((unsigned int)base + part.triangles[t]);

            // Release the source buffers as we go (peak memory stays flat)
            std::vector<osg::Vec3>().swap(part.vertices);
            std::vector<osg::Vec3>().swap(part.normals);
            std::vector<osg::Vec2>().swap(part.texcoords);
            std::vector<osg::Vec4>().swap(part.colors);
            std::vector<osg::Vec4>().swap(part.tangents);
            std::vector<unsigned int>().swap(part.triangles);
            std::vector<unsigned char>().swap(part.border);
        }
        outSources.push_back(src);
        outParts.push_back(std::move(merged));
        rawGroup.push_back(itr->first.raw ? 1 : 0);
    }

    if (p.parentTriangleBudget <= 0) return;  // budget disabled: keep the merged proxy
    size_t total = countPartTriangles(outParts);
    if (total <= budget) return;  // the selection above already fits the budget
    // Large-sheet groups (raw) are kept whole: they count as fixed cost and only the
    // remaining groups are squeezed into the leftover budget.
    size_t rawTris = 0;
    for (size_t i = 0; i < outParts.size(); ++i)
        if (rawGroup[i]) rawTris += outParts[i].triangles.size() / 3;
    const size_t flexBudget = (rawTris < budget) ? budget - rawTris : 0;
    if (flexBudget == 0)
    {
        OSG_INFO << "[OsgbTileCreator] Parent proxy " << node.tilePath
                 << ": large parts alone reach " << rawTris << " triangles (budget "
                 << budget << "), keeping them whole" << std::endl;
        return;
    }
    // Locking topological borders keeps flat sheets and building outlines from collapsing
    // or inverting; the extreme-BIM branch still needs unrestricted collapse for shells.
    const float maxError = keepAllObjects ? 0.05f : std::max(p.lodSimplifyMaxError, 1.0f) * 100.0f;
    const bool lockBorder = keepAllObjects;
    for (int iter = 0; iter < 4 && total > budget; ++iter)
    {
        const size_t before = total;
        size_t flexTris = 0;
        for (size_t i = 0; i < outParts.size(); ++i)
            if (!rawGroup[i]) flexTris += outParts[i].triangles.size() / 3;
        if (flexTris == 0) break;
        for (size_t i = 0; i < outParts.size(); ++i)
        {
            if (rawGroup[i]) continue;
            const size_t partTris = outParts[i].triangles.size() / 3;
            if (partTris < 4) continue;
            size_t targetTris = (size_t)((double)flexBudget * (double)partTris / (double)flexTris);
            if (targetTris < 4) targetTris = 4;
            simplifyPartToTarget(outParts[i], targetTris * 3, maxError, lockBorder);
        }
        total = countPartTriangles(outParts);
        if (total >= before) break;
    }
    OSG_INFO << "[OsgbTileCreator] Parent proxy " << node.tilePath << " simplified to "
             << total << " triangles (budget " << budget << ")" << std::endl;
}

static TileGeodes buildTileLods(const TileNode& node,
                                const std::vector<std::shared_ptr<SourceObject>>& objects,
                                const OsgbTileCreator::Parameters& p)
{
    TileGeodes result;
    if (!node.children.empty())
    {   // Internal node: one far-view proxy instead of the whole subtree
        if (node.proxy.valid())
        {
            result.levels.push_back(node.proxy.get());
            return result;
        }
        std::vector<PartMesh> parts;
        std::vector<std::shared_ptr<SourceObject>> sources;
        buildParentParts(node, objects, p, parts, sources);
        if (!parts.empty())
            result.levels.push_back(buildTileGeode(parts, sources, p.withDraco));
        return result;
    }

    // Leaf tile: full-resolution level + coarser LOD levels for far views. Coarse
    // levels must also drop the smallest objects: BIM leaves consist of thousands of
    // disconnected shells that meshopt cannot merge, so simplification alone barely
    // changes their size.
    std::vector<PartMesh> parts;
    buildTileParts(node, objects, parts);
    result.levels.push_back(buildTileGeode(parts, objects, p.withDraco));
    size_t total = countPartTriangles(parts);
    for (int k = 1; k < p.maxLodLevels && p.lodSimplifyRatio > 0.f &&
                    p.lodSimplifyRatio < 1.f; ++k)
    {
        const size_t targetTris = (size_t)((double)total * p.lodSimplifyRatio);
        if (targetTris < 4) break;
        size_t keptTriangles = total;
        if (p.lodDropSmallObjects)
        {   // BIM-style coarse levels: drop the smallest disconnected shells first
            const size_t selectLimit = targetTris * 3 / 2;  // leave room for simplification
            std::vector<size_t> order(parts.size());
            for (size_t i = 0; i < parts.size(); ++i) order[i] = i;
            std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b)
                { return objects[parts[a].objectId]->footprint > objects[parts[b].objectId]->footprint; });

            std::vector<PartMesh> kept; keptTriangles = 0;
            for (size_t o = 0; o < order.size(); ++o)
            {
                const size_t idx = order[o];
                const size_t triCount = parts[idx].triangles.size() / 3;
                if (triCount == 0) continue;
                if (keptTriangles + triCount <= selectLimit || kept.empty())
                { kept.push_back(std::move(parts[idx])); keptTriangles += triCount; }
            }
            parts.swap(kept);
            if (parts.empty() || keptTriangles == 0) break;
        }

        for (size_t i = 0; i < parts.size(); ++i)
        {
            const size_t partTris = parts[i].triangles.size() / 3;
            if (skipSimplifyForPart(*objects[parts[i].objectId], p.simplifyMaxExtent))
                continue;  // large sheets (highway decks, ground) stay whole
            size_t share = (size_t)((double)targetTris * (double)partTris / (double)keptTriangles);
            if (share < 4) share = 4;
            simplifyPartToTarget(parts[i], share * 3, p.lodSimplifyMaxError, true);
        }
        total = countPartTriangles(parts);
        result.levels.push_back(buildTileGeode(parts, objects, p.withDraco));
        if ((int)total < p.minTrianglesPerLod) break;
    }
    return result;
}

/* Global persistent base layer: a coarse, always-visible version of the scene
   containing the largest-footprint objects (terrain, building shells). It is
   rendered behind the detailed grid roots with PolygonOffset, so the user never
   sees empty tiles or interiors-only while a fine tile is still loading. */
static osg::Geode* buildBaseLayer(const TileNode& sceneNode,
                                  const std::vector<std::shared_ptr<SourceObject>>& objects,
                                  const OsgbTileCreator::Parameters& p)
{
    if (!p.addBaseLayer || p.baseTriangleBudget <= 0 || sceneNode.tris.empty()) return NULL;
    OsgbTileCreator::Parameters bp = p;
    bp.parentTriangleBudget = p.baseTriangleBudget;
    std::vector<PartMesh> parts;
    std::vector<std::shared_ptr<SourceObject>> sources;
    buildParentParts(sceneNode, objects, bp, parts, sources);
    if (parts.empty()) return NULL;
    osg::Geode* geode = buildTileGeode(parts, sources, p.withDraco);
    geode->setName("BaseLayer");
    // Push the coarse base slightly away from the eye so detailed geometry wins
    // every depth test where both represent the same surface.
    geode->getOrCreateStateSet()->setAttributeAndModes(
        new osg::PolygonOffset(1.0f, 1.0f), osg::StateAttribute::ON);
    return geode;
}

/* Shared texture library: every unique image is written once under <output>/textures
   and all tiles reference it by relative path. osgDB resolves these paths against the
   directory of the .osgb being read (database path), so the tree stays relocatable. */
static void collectStateSetImages(osg::StateSet* ss, std::set<osg::Image*>& seen,
                                  std::vector<osg::Image*>& images)
{
    if (!ss) return;
    const osg::StateSet::TextureAttributeList& texAttrs = ss->getTextureAttributeList();
    for (size_t i = 0; i < texAttrs.size(); ++i)
    {
        const osg::StateSet::AttributeList& attrs = texAttrs[i];
        for (osg::StateSet::AttributeList::const_iterator itr = attrs.begin();
             itr != attrs.end(); ++itr)
        {
            if (itr->first.first != osg::StateAttribute::TEXTURE) continue;
            osg::Texture* tex = static_cast<osg::Texture*>(itr->second.first.get());
            if (!tex) continue;
            for (unsigned int k = 0; k < tex->getNumImages(); ++k)
            {
                osg::Image* image = tex->getImage(k);
                if (image && seen.insert(image).second) images.push_back(image);
            }
        }
    }
}

/* Content key of an image (dimensions, formats and a 64-bit hash of the mip chain).
   Source files exported per building/floor embed their own copy of every material
   texture under a random name, so the same image appears dozens of times in one
   dataset; keying by content lets the shared texture library store it once. */
static std::string imageContentKey(const osg::Image* image)
{
    std::ostringstream os;
    os << image->s() << 'x' << image->t() << 'x' << image->r() << ':'
       << std::hex << image->getInternalTextureFormat() << ':' << image->getPixelFormat()
       << ':' << image->getDataType() << ':' << std::dec;
    const unsigned char* data = image->data();
    size_t size = image->getTotalDataSize();
    if (data == NULL || size == 0)
    {
        os << "empty:" << (const void*)image;  // no data: never share with another image
        return os.str();
    }

    // 64-bit FNV-1a over the whole mip chain, word-wise for speed
    unsigned long long h = 1469598103934665603ULL;
    size_t i = 0;
    for (; i + 8 <= size; i += 8)
    {
        unsigned long long v = 0; memcpy(&v, data + i, 8);
        h = (h ^ v) * 1099511628211ULL;
    }
    for (; i < size; ++i) h = (h ^ (unsigned long long)data[i]) * 1099511628211ULL;
    os << size << ':' << h;
    return os.str();
}

static bool writeExternalTextures(const std::vector<std::shared_ptr<SourceObject>>& objects,
                                  const std::string& outputDir, size_t& numWritten,
                                  const std::string& imagePrefix)
{
    std::string texFolder = outputDir + "/textures";
    if (!osgDB::makeDirectory(texFolder))
    {
        OSG_WARN << "[OsgbTileCreator] Cannot create texture folder " << texFolder << std::endl;
        return false;
    }

    std::set<osg::Image*> seen; std::vector<osg::Image*> images;
    for (size_t i = 0; i < objects.size(); ++i)
        collectStateSetImages(objects[i]->stateSet.get(), seen, images);

    std::set<std::string> usedNames; size_t failed = 0, reused = 0;
    std::map<std::string, std::string> byContent;  // content key -> file name in textures/
    for (size_t i = 0; i < images.size(); ++i)
    {
        osg::Image* image = images[i];
        const std::string contentKey = imageContentKey(image);
        std::map<std::string, std::string>::const_iterator existing = byContent.find(contentKey);
        if (existing != byContent.end())
        {   // Same pixels already stored: point this image at the shared file
            std::string shared = existing->second;
            bool sharedKtx = (osgDB::getLowerCaseFileExtension(shared) == "ktx");
            image->setFileName(sharedKtx ? (imagePrefix + shared + ".verse_ktx")
                                         : (imagePrefix + shared));
            image->setWriteHint(osg::Image::EXTERNAL_FILE); reused++; continue;
        }
        std::string srcName = image->getFileName();
        std::replace(srcName.begin(), srcName.end(), '\\', '/');
        std::string base = osgDB::getSimpleFileName(srcName);
        static const std::string kPseudoSuffix = ".verse_ktx";
        if (base.size() > kPseudoSuffix.size() &&
            base.compare(base.size() - kPseudoSuffix.size(), kPseudoSuffix.size(),
                         kPseudoSuffix) == 0)
            base.resize(base.size() - kPseudoSuffix.size());
        if (base.empty()) base = "texture_" + std::to_string(i) + ".ktx";

        std::string name = base; int suffix = 1;
        while (!usedNames.insert(name).second)
        {
            std::ostringstream os;
            os << osgDB::getNameLessExtension(base) << "_" << suffix++ << "."
               << osgDB::getFileExtension(base);
            name = os.str();
        }

        std::string relName = "textures/" + name;
        std::string realFile = outputDir + "/" + relName;
        if (!osgDB::fileExists(realFile))
        {
            if (!osgDB::writeImageFile(*image, realFile)) failed++;
        }
        // Keep the pseudo extension on KTX images so every reader selects the KTX plugin;
        // the plugin strips it and resolves the real file through the database path.
        // imagePrefix is "../textures/" for tiles in per-root subdirectories and
        // "textures/" for files written at the output root (wrapper/base layer).
        bool isKtx = (osgDB::getLowerCaseFileExtension(name) == "ktx");
        std::string texName = imagePrefix + name;
        image->setFileName(isKtx ? (texName + ".verse_ktx") : texName);
        image->setWriteHint(osg::Image::EXTERNAL_FILE);
        byContent[contentKey] = name;
    }

    numWritten = images.size() - reused;
    OSG_INFO << "[OsgbTileCreator] External textures: " << numWritten
             << " files written for " << images.size() << " images (" << reused
             << " duplicates of identical content shared) in " << texFolder;
    if (failed > 0) OSG_INFO << " (" << failed << " failed)";
    OSG_INFO << std::endl;
    return true;
}

/* Re-point every shared image at a new relative texture prefix. Used before writing
   the root-level wrapper: its inline base layer must reference "textures/..." while
   tiles living in subdirectories reference "../textures/...". Tiles are already
   serialized at this point, so changing the shared images only affects the wrapper. */
static void setExternalTexturePrefix(const std::vector<std::shared_ptr<SourceObject>>& objects,
                                     const std::string& imagePrefix)
{
    std::set<osg::Image*> seen; std::vector<osg::Image*> images;
    for (size_t i = 0; i < objects.size(); ++i)
        collectStateSetImages(objects[i]->stateSet.get(), seen, images);
    for (size_t i = 0; i < images.size(); ++i)
    {
        std::string base = osgDB::getSimpleFileName(images[i]->getFileName());
        if (!base.empty()) images[i]->setFileName(imagePrefix + base);
    }
}

static void setPlodCenter(osg::PagedLOD* plod, const osg::BoundingBox& bbox)
{
    plod->setCenterMode(osg::LOD::USER_DEFINED_CENTER);
    plod->setCenter(bbox.center());
    plod->setRadius(bbox.radius());
}

/* DatabasePager sorts queued requests by priority (higher first). In
   PIXEL_SIZE_ON_SCREEN mode PagedLOD computes a base priority in [-1, 0], so an
   additive, positive offset is the correct way to favour a child. Tiles holding
   large objects (terrain, building shells) get a positive offset and are fetched
   before tiles that only contain small interior clutter. */
static float footprintPriorityOffset(float weight, float maxWeight, float boost)
{
    if (boost <= 0.0f || maxWeight <= 0.0f) return 0.0f;
    float ratio = weight / maxWeight;
    if (ratio < 0.0f) ratio = 0.0f; else if (ratio > 1.0f) ratio = 1.0f;
    return boost * ratio;
}

static osg::Node* wrapForTile(OsgbTileCreator& creator, const TileNode& node,
                              const TileGeodes& geodes, const std::vector<std::string>& childFiles,
                              const OsgbTileCreator::Parameters& p, float maxFootprint)
{
    size_t n = geodes.levels.size();
    const std::string& tileName = node.tilePath;
    const osg::BoundingBox& bbox = node.bbox;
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
        plod->setPriorityOffset(1, footprintPriorityOffset(node.footprintWeight, maxFootprint,
                                                           p.footprintPriorityBoost));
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
        const float weight = (i < node.children.size()) ? node.children[i]->footprintWeight : 0.0f;
        plod->setFileName(1 + (int)i, childFiles[i]);
        plod->setRange(1 + (int)i, p.pixelSizeThreshold, FLT_MAX);
        plod->setPriorityOffset(1 + (int)i,
            footprintPriorityOffset(weight, maxFootprint, p.footprintPriorityBoost));
    }
    return plod.release();
}

static bool writeTileRecursively(OsgbTileCreator& creator, TileNode& node,
                                 const std::vector<std::shared_ptr<SourceObject>>& objects,
                                 const std::string& outputDir, const OsgbTileCreator::Parameters& p,
                                 float maxFootprint)
{
    TileGeodes geodes = buildTileLods(node, objects, p);
    if (geodes.levels.empty() || !geodes.levels[0].valid()) return false;

    // Child tile files for split nodes
    std::vector<std::string> childFiles;
    for (size_t i = 0; i < node.children.size(); ++i)
        childFiles.push_back(node.children[i]->tilePath + ".osgb");

    osg::ref_ptr<osg::Node> content =
        wrapForTile(creator, node, geodes, childFiles, p, maxFootprint);
    const char* imageHint = p.writeImagesExternal ? "WriteImageHint=UseExternal"
        : (p.writeImagesEmbedded ? "WriteImageHint=IncludeFile" : "WriteImageHint=WriteOut");
    osg::ref_ptr<osgDB::Options> options = new osgDB::Options(imageHint);
    std::string mainFile = outputDir + "/" + node.tilePath + ".osgb";
    if (!osgVerse::writeNodeFileUtf8(*content, mainFile, options.get()))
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
                plod->setPriorityOffset(1, footprintPriorityOffset(node.footprintWeight, maxFootprint,
                                                                   p.footprintPriorityBoost));
                lodContent = plod;
            }
            std::string lodFile = outputDir + "/" + lodName + ".osgb";
            if (!osgVerse::writeNodeFileUtf8(*lodContent, lodFile, options.get()))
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
        if (!writeTileRecursively(creator, *node.children[i], objects, outputDir, p, maxFootprint))
            return false;
    }
    return true;
}

}  // namespace

namespace osgVerse
{

OsgbTileCreator::OsgbTileCreator() : _numTiles(0), _numTriangles(0), _numSnappedObjects(0)
{}

OsgbTileCreator::~OsgbTileCreator()
{}

bool OsgbTileCreator::run(osg::Node* scene, const std::string& outputDir,
                          const std::string& rootTileName)
{
    _numTiles = 0; _numTriangles = 0; _rootFileName.clear(); _numSnappedObjects = 0;
    if (scene == NULL)
    {
        OSG_WARN << "[OsgbTileCreator] Invalid input scene" << std::endl;
        return false;
    }

    // 1. Collect independent objects
    std::vector<std::shared_ptr<SourceObject>> objects;
    TileGeometryCollector collector(objects, _params.weldVertices, _params.keepObjectMetadata);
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
        size_t nv = 0, nt = 0, nMeta = 0;
        for (size_t i = 0; i < objects.size(); ++i)
        {
            nv += objects[i]->vertices.size(); nt += objects[i]->triangles.size() / 3;
            if (!objects[i]->metadataJson.empty()) nMeta++;
        }
        os << nv << " vertices, " << nt << " triangles";
        if (nMeta > 0) os << ", " << nMeta << " with MetadataJSON";
        os << std::endl; std::cerr << os.str();
    }

    // Normalisation reference for footprint-based load priority
    float maxFootprint = 0.0f; size_t numFootprintObjects = 0;
    for (size_t i = 0; i < objects.size(); ++i)
    {
        maxFootprint = std::max(maxFootprint, objects[i]->footprint);
        if (objects[i]->footprint > 0.0f) numFootprintObjects++;
    }
    if (maxFootprint > 0.0f && _params.footprintPriorityBoost > 0.0f)
        OSG_INFO << "[OsgbTileCreator] Footprint ranking: " << numFootprintObjects
                 << " objects, max footprint " << maxFootprint << " m2" << std::endl;

    // Objects small enough to stay whole across split planes
    std::vector<char> snappable(objects.size(), 0);
    size_t numSnappable = 0;
    for (size_t i = 0; i < objects.size(); ++i)
    {
        snappable[i] = isSnappableObject(*objects[i], _params) ? 1 : 0;
        numSnappable += snappable[i];
    }
    if (_params.autoSnapObjects && _params.maxObjectTrianglesToCut <= 0 &&
        _params.maxObjectExtentToCut <= 0.0f && objects.size() >= 10000)
    {
        size_t totalTris = 0;
        for (size_t i = 0; i < objects.size(); ++i) totalTris += objects[i]->numTriangles;
        double avg = (double)totalTris / (double)objects.size();
        if (avg <= 2000.0)
        {   // BIM-style cloud: cut planes would duplicate most triangles (4x per octree
            // level on NWD). Keep each independent object whole instead.
            for (size_t i = 0; i < objects.size(); ++i) snappable[i] = 1;
            numSnappable = objects.size();
            std::cerr << "[OsgbTileCreator] Auto-snapping " << numSnappable
                      << " objects (avg " << avg << " tris/object): planes will not cut geometry"
                      << std::endl;
        }
    }
    std::set<int> snappedObjects;
    if (_params.maxObjectTrianglesToCut > 0 || _params.maxObjectExtentToCut > 0.0f)
    {
        std::ostringstream os; os << "[OsgbTileCreator] Object snapping: " << numSnappable
            << " objects (" << _params.maxObjectTrianglesToCut << " triangles / "
            << _params.maxObjectExtentToCut << " m limits)" << std::endl;
        std::cerr << os.str();
    }

    // Shared texture library: write unique images once, re-used by every tile.
    // Tiles in per-root subdirectories reach it through "../textures/".
    const std::string texturePrefix = _params.tileSubdirectories ? "../textures/" : "textures/";
    if (_params.writeImagesExternal)
    {
        size_t numTextures = 0;
        if (!writeExternalTextures(objects, outputDir, numTextures, texturePrefix)) return false;
        std::cerr << "[OsgbTileCreator] " << numTextures
                  << " external texture files shared by all tiles" << std::endl;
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
    OSG_NOTICE << "[OsgbTileCreator] Scene bounds: x[" << sceneBound.xMin() << ", "
               << sceneBound.xMax() << "] y[" << sceneBound.yMin() << ", "
               << sceneBound.yMax() << "] z[" << sceneBound.zMin() << ", "
               << sceneBound.zMax() << "]" << std::endl;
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
    // triangle belongs to exactly one pyramid, so neighbouring top tiles never crack.
    // Snappable objects are assigned by their bbox center so they stay in one cell.
    // A source vertex referenced by triangles of two different cells is a shared
    // border between pyramids: lock it so coarse LODs on both sides keep it.
    std::vector<std::vector<int>> firstCell(objects.size());
    for (size_t i = 0; i < objects.size(); ++i)
        firstCell[i].assign(objects[i]->vertices.size(), -1);

    std::vector<std::vector<TileTri>> topTris(grid.cells.size());
    for (size_t i = 0; i < allTris.size(); ++i)
    {
        const SourceObject& src = *objects[allTris[i].obj];
        const std::vector<osg::Vec3>& vs = src.vertices;
        const osg::Vec3& a = vs[allTris[i].i0];
        const osg::Vec3& b = vs[allTris[i].i1];
        const osg::Vec3& c = vs[allTris[i].i2];
        int idx;
        if (snappable[allTris[i].obj] && src.bbox.valid())
            idx = grid.cellIndexAt(src.bbox.center().x(), src.bbox.center().y());
        else
            idx = grid.cellIndexAt((a.x() + b.x() + c.x()) / 3.f,
                                   (a.y() + b.y() + c.y()) / 3.f);
        if (idx < 0) idx = 0;
        topTris[idx].push_back(allTris[i]);

        const int objId = allTris[i].obj;
        std::vector<int>& fc = firstCell[objId];
        SourceObject& so = *objects[objId];
        const unsigned int vids[3] = { allTris[i].i0, allTris[i].i1, allTris[i].i2 };
        for (int k = 0; k < 3; ++k)
        {
            const unsigned int vid = vids[k];
            if (vid >= fc.size()) continue;
            if (fc[vid] < 0) fc[vid] = idx;
            else if (fc[vid] != idx && vid < so.border.size()) so.border[vid] = 1;
        }
    }
    std::vector<std::vector<int>>().swap(firstCell);

    // 3. Split + write one pyramid per top cell
    if (!osgVerse::makeDirectoryUtf8(outputDir))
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
        splitTileRecursively(*root, objects, _params, snappable, snappedObjects);
        std::string rootDir = outputDir;
        if (_params.tileSubdirectories)
        {
            rootDir = osgDB::concatPaths(outputDir, root->tilePath);
            if (!osgVerse::makeDirectoryUtf8(rootDir))
            {
                OSG_WARN << "[OsgbTileCreator] Cannot create root subdir: " << rootDir << std::endl;
                return false;
            }
        }
        if (!writeTileRecursively(*this, *root, objects, rootDir, _params, maxFootprint))
            return false;
        _rootFileNames.push_back(osgDB::concatPaths(rootDir, root->tilePath + ".osgb"));
        if (_params.maxRootTiles > 0 && (int)_rootFileNames.size() >= _params.maxRootTiles)
        {
            OSG_NOTICE << "[OsgbTileCreator] Stopped after " << _rootFileNames.size()
                       << " root tiles (maxRootTiles)" << std::endl;
            break;
        }
    }
    _rootFileName = _rootFileNames.empty() ? std::string() : _rootFileNames.front();

    // 4. Global persistent base layer + one wrapper entry for the NxM grid roots.
    //    The base is a coarse far-view proxy of the whole scene (largest-footprint
    //    objects first), always visible and drawn slightly behind the details.
    if (_params.addBaseLayer && !_rootFileNames.empty())
    {
        // Tiles (already written into their subdirectories) point at "../textures/".
        // The wrapper lives at the output root, so its inline base must use "textures/".
        if (_params.writeImagesExternal && _params.tileSubdirectories)
            setExternalTexturePrefix(objects, "textures/");

        TileNode sceneNode;
        sceneNode.tilePath = "Tile_root_base";
        sceneNode.tris.swap(allTris);  // O(1), restored below (buildParentParts only reads)
        osg::ref_ptr<osg::Geode> base = buildBaseLayer(sceneNode, objects, _params);
        sceneNode.tris.swap(allTris);

        if (base.valid())
        {
            // The base is a raw copy of the same large sheets the tiles carry, so
            // drawn coplanar it z-fights with every loaded tile (roofs shimmer).
            // Sink it below the details by a fraction of the scene radius: far
            // enough to beat depth-buffer precision at any sensible view distance
            // (a 24-bit depth LSB grows with distance but stays well under this),
            // close enough to still read as the gap-filling backdrop. Scales with
            // the model, unlike a fixed world-space offset.
            osg::ref_ptr<osg::MatrixTransform> baseSink = new osg::MatrixTransform;
            baseSink->setName("BaseLayerSink");
            baseSink->setMatrix(osg::Matrix::translate(
                0.0, 0.0, -sceneBound.radius() * 0.002f));
            baseSink->addChild(base.get());

            osg::ref_ptr<osg::PagedLOD> wrapper = new osg::PagedLOD;
            wrapper->setName("Tile_root");
            wrapper->setDatabasePath("");
            wrapper->setRangeMode(osg::LOD::PIXEL_SIZE_ON_SCREEN);
            setPlodCenter(wrapper, sceneBound);
            wrapper->addChild(baseSink.get());
            wrapper->setRange(0, 0.f, FLT_MAX);  // base: persistent at every distance
            std::string outPrefix = outputDir;
            std::replace(outPrefix.begin(), outPrefix.end(), '\\', '/');
            if (!outPrefix.empty() && outPrefix.back() != '/') outPrefix += '/';
            for (size_t i = 0; i < _rootFileNames.size(); ++i)
            {
                std::string rel = _rootFileNames[i];
                std::replace(rel.begin(), rel.end(), '\\', '/');
                // Only a separator-normalized prefix match produces a relative
                // reference; otherwise the wrapper would pin the dataset to an
                // absolute path and the tile tree could not be moved.
                if (rel.compare(0, outPrefix.size(), outPrefix) == 0)
                    rel = rel.substr(outPrefix.size());
                wrapper->setFileName(1 + (unsigned int)i, rel);
                wrapper->setRange(1 + (unsigned int)i, 0.f, FLT_MAX);
            }

            const char* imageHint = _params.writeImagesExternal ? "WriteImageHint=UseExternal"
                : (_params.writeImagesEmbedded ? "WriteImageHint=IncludeFile" : "WriteImageHint=WriteOut");
            osg::ref_ptr<osgDB::Options> options = new osgDB::Options(imageHint);
            std::string wrapperFile = outputDir + "/Tile_root.osgb";
            if (osgVerse::writeNodeFileUtf8(*wrapper, wrapperFile, options.get()))
            {
                _rootFileName = wrapperFile;
                std::cerr << "[OsgbTileCreator] Global base layer + " << _rootFileNames.size()
                          << " grid roots => " << wrapperFile << std::endl;
            }
            else
                OSG_WARN << "[OsgbTileCreator] Failed writing " << wrapperFile << std::endl;
        }
    }

    _numSnappedObjects = (int)snappedObjects.size();
    OSG_NOTICE << "[OsgbTileCreator] Finished: " << _numTiles << " tile files, "
               << _numTriangles << " source triangles, " << _rootFileNames.size()
               << " root tiles, " << _numSnappedObjects << " objects kept whole => "
               << _rootFileName << std::endl;
    return true;
}

}
