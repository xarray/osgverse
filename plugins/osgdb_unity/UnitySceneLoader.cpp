#include "UnitySceneLoader.h"
#include "UnityArchive.h"
#include <osg/Version>
#include <osg/Array>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Image>
#include <osg/Material>
#include <osg/MatrixTransform>
#include <osg/NodeVisitor>
#include <osg/StateSet>
#include <osg/Texture2D>
#include <osg/ValueObject>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/ReadFile>
#include <osgDB/Registry>

#include <pipeline/LightDrawable.h>
#include <pipeline/Utilities.h>
#include <readerwriter/LoadSceneFBX.h>
#include <readerwriter/LoadSceneGLTF.h>

#define XXH_INLINE_ALL
#include <xxhash.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <sstream>

namespace osgVerse
{
namespace Unity
{
namespace
{
    bool startsWith(const std::string& s, const std::string& p)
    { return s.size() >= p.size() && s.compare(0, p.size(), p) == 0; }

    std::string lowerString(std::string s)
    {
        std::transform(s.begin(), s.end(), s.begin(),
                       [](unsigned char c) { return (char)std::tolower(c); });
        return s;
    }

    std::string getExt(const std::string& path)
    {
        size_t dot = path.find_last_of('.');
        return dot == std::string::npos ? std::string() : lowerString(path.substr(dot + 1));
    }

    std::string getBaseName(const std::string& path)
    {
        size_t slash = path.find_last_of('/');
        std::string name = (slash == std::string::npos) ? path : path.substr(slash + 1);
        size_t dot = name.find_last_of('.');
        return dot == std::string::npos ? name : name.substr(0, dot);
    }

    std::string refGuid(const Value& ref, const std::string& defaultGuid)
    {
        if (!ref.isMap()) return defaultGuid;
        const Value* g = ref.find("guid");
        return (g && !g->asString().empty()) ? g->asString() : defaultGuid;
    }

    std::string refFileID(const Value& ref)
    {
        if (!ref.isMap()) return std::string();
        return ref.get("fileID").asString();
    }

    osg::Vec4 getColorValue(const Value& v, const osg::Vec4& def = osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f))
    {
        if (!v.isMap()) return def;
        return osg::Vec4(v.get("r").asFloat(def[0]), v.get("g").asFloat(def[1]),
                         v.get("b").asFloat(def[2]), v.get("a").asFloat(def[3]));
    }

    osg::Vec3 getVec3Value(const Value& v, const osg::Vec3& def = osg::Vec3(0.0f, 0.0f, 0.0f))
    {
        if (!v.isMap()) return def;
        return osg::Vec3(v.get("x").asFloat(def[0]), v.get("y").asFloat(def[1]),
                         v.get("z").asFloat(def[2]));
    }

    // Unity left-handed Y-up -> osgVerse right-handed Z-up
    const osg::Matrixd& unityToOsgMatrix()
    {
        static const osg::Matrixd s_matrix =
            osg::Matrixd::scale(-1.0, 1.0, 1.0) * osg::Matrixd::rotate(osg::Y_AXIS, osg::Z_AXIS);
        return s_matrix;
    }

    osg::Matrixd convertUnityLocalMatrix(const osg::Vec3d& pos, const osg::Vec4& rot,
                                         const osg::Vec3d& scale)
    {
        osg::Quat q(rot.x(), rot.y(), rot.z(), rot.w());
        osg::Matrixd unity = osg::Matrixd::scale(scale) * osg::Matrixd::rotate(q) *
                             osg::Matrixd::translate(pos);
        const osg::Matrixd& B = unityToOsgMatrix();
        osg::Matrixd Binv = osg::Matrixd::inverse(B);
        return Binv * unity * B;
    }

    std::string convertToString(const std::vector<unsigned char>& bytes)
    {
        if (bytes.empty()) return std::string();
        return std::string((const char*)&bytes[0], bytes.size());
    }

    std::string restoreOriginalName(std::string text)
    {
        static const struct { const char* a; const char* b; } maps[] = {
            {"#DOT#", "."}, {"#CLN#", ":"}, {"#AT#", "@"}, {"#PCT#", "%"}
        };
        for (size_t i = 0; i < sizeof(maps) / sizeof(maps[0]); ++i)
        {
            const std::string from(maps[i].a), to(maps[i].b);
            size_t pos = 0;
            while ((pos = text.find(from, pos)) != std::string::npos)
            { text.replace(pos, from.size(), to); pos += to.size(); }
        }
        return text;
    }

    bool hashMatchesMeshName(const std::string& name, const std::string& fileID)
    {
        if (name.empty() || fileID.empty()) return false;
        std::string input = "Type:Mesh->" + name + "0";
        uint64_t h = XXH64(input.data(), input.size(), 0);
        if (std::to_string((long long)(int64_t)h) == fileID) return true;
        if (std::to_string((unsigned long long)h) == fileID) return true;
        char hex[32]; std::snprintf(hex, sizeof(hex), "%llx", (unsigned long long)h);
        if (lowerString(fileID) == hex) return true;
        return false;
    }

    osg::ref_ptr<osg::Geometry> createGeometry(const std::vector<osg::Vec3>& v,
                                               const std::vector<osg::Vec3>& n,
                                               const std::vector<osg::Vec2>& uv,
                                               const std::vector<unsigned int>& idx)
    {
        osg::ref_ptr<osg::Geometry> g = new osg::Geometry;
        g->setUseDisplayList(false); g->setUseVertexBufferObjects(true);
        osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array(v.begin(), v.end());
        g->setVertexArray(va.get());
        if (!n.empty())
        {
            osg::ref_ptr<osg::Vec3Array> na = new osg::Vec3Array(n.begin(), n.end());
            g->setNormalArray(na.get(), osg::Array::BIND_PER_VERTEX);
        }
        if (!uv.empty())
        {
            osg::ref_ptr<osg::Vec2Array> ua = new osg::Vec2Array(uv.begin(), uv.end());
            g->setTexCoordArray(0, ua.get());
        }
        osg::ref_ptr<osg::DrawElementsUInt> ds = new osg::DrawElementsUInt(GL_TRIANGLES);
        for (size_t i = 0; i < idx.size(); ++i) ds->push_back(idx[i]);
        g->addPrimitiveSet(ds.get());
        return g;
    }

    osg::ref_ptr<osg::Geometry> makeCubeMesh()
    {
        std::vector<osg::Vec3> v, n; std::vector<osg::Vec2> uv; std::vector<unsigned int> idx;
        const float s = 0.5f;
        auto addFace = [&](const osg::Vec3& normal, const osg::Vec3& ux, const osg::Vec3& uy)
        {
            unsigned int base = (unsigned int)v.size();
            osg::Vec3 c = normal * s;
            v.push_back(c - ux * s - uy * s); uv.push_back(osg::Vec2(0, 0));
            v.push_back(c + ux * s - uy * s); uv.push_back(osg::Vec2(1, 0));
            v.push_back(c + ux * s + uy * s); uv.push_back(osg::Vec2(1, 1));
            v.push_back(c - ux * s + uy * s); uv.push_back(osg::Vec2(0, 1));
            for (int i = 0; i < 4; ++i) n.push_back(normal);
            idx.push_back(base + 0); idx.push_back(base + 1); idx.push_back(base + 2);
            idx.push_back(base + 0); idx.push_back(base + 2); idx.push_back(base + 3);
        };
        addFace(osg::Vec3(1, 0, 0), osg::Vec3(0, 1, 0), osg::Vec3(0, 0, 1));
        addFace(osg::Vec3(-1, 0, 0), osg::Vec3(0, -1, 0), osg::Vec3(0, 0, 1));
        addFace(osg::Vec3(0, 1, 0), osg::Vec3(-1, 0, 0), osg::Vec3(0, 0, 1));
        addFace(osg::Vec3(0, -1, 0), osg::Vec3(1, 0, 0), osg::Vec3(0, 0, 1));
        addFace(osg::Vec3(0, 0, 1), osg::Vec3(1, 0, 0), osg::Vec3(0, 1, 0));
        addFace(osg::Vec3(0, 0, -1), osg::Vec3(1, 0, 0), osg::Vec3(0, -1, 0));
        return createGeometry(v, n, uv, idx);
    }

    osg::ref_ptr<osg::Geometry> makeQuadMesh(float size)
    {
        float h = size * 0.5f;
        std::vector<osg::Vec3> v = {
            osg::Vec3(-h, -h, 0), osg::Vec3(h, -h, 0), osg::Vec3(h, h, 0), osg::Vec3(-h, h, 0)
        };
        std::vector<osg::Vec3> n(4, osg::Vec3(0, 0, 1));
        std::vector<osg::Vec2> uv = {
            osg::Vec2(0, 0), osg::Vec2(1, 0), osg::Vec2(1, 1), osg::Vec2(0, 1)
        };
        std::vector<unsigned int> idx = {0, 1, 2, 0, 2, 3};
        return createGeometry(v, n, uv, idx);
    }

    osg::ref_ptr<osg::Geometry> makeSphereMesh()
    {
        const int segs = 16, rings = 12; const float r = 0.5f;
        std::vector<osg::Vec3> v, n; std::vector<osg::Vec2> uv; std::vector<unsigned int> idx;
        for (int y = 0; y <= rings; ++y)
        {
            float fy = (float)y / rings, lat = (fy - 0.5f) * osg::PI;
            float cz = std::cos(lat), sz = std::sin(lat);
            for (int x = 0; x <= segs; ++x)
            {
                float fx = (float)x / segs, lon = fx * 2.0f * osg::PI;
                osg::Vec3 p(cz * std::cos(lon), cz * std::sin(lon), sz);
                v.push_back(p * r); n.push_back(p); uv.push_back(osg::Vec2(fx, fy));
            }
        }
        for (int y = 0; y < rings; ++y)
        {
            for (int x = 0; x < segs; ++x)
            {
                unsigned int a = y * (segs + 1) + x, b = a + 1;
                unsigned int c = (y + 1) * (segs + 1) + x, d = c + 1;
                idx.push_back(a); idx.push_back(b); idx.push_back(d);
                idx.push_back(a); idx.push_back(d); idx.push_back(c);
            }
        }
        return createGeometry(v, n, uv, idx);
    }

    osg::ref_ptr<osg::Geometry> makeCylinderMesh()
    {
        const int segs = 16; const float r = 0.5f, h = 1.0f;
        std::vector<osg::Vec3> v, n; std::vector<osg::Vec2> uv; std::vector<unsigned int> idx;
        for (int i = 0; i <= segs; ++i)
        {
            float a = (float)i / segs * 2.0f * osg::PI;
            osg::Vec3 d(std::cos(a), std::sin(a), 0);
            v.push_back(osg::Vec3(d.x() * r, d.y() * r, -h)); n.push_back(d); uv.push_back(osg::Vec2((float)i / segs, 0));
            v.push_back(osg::Vec3(d.x() * r, d.y() * r, h)); n.push_back(d); uv.push_back(osg::Vec2((float)i / segs, 1));
        }
        for (int i = 0; i < segs; ++i)
        {
            unsigned int a = (unsigned int)i * 2, b = a + 1, c = a + 2, d = a + 3;
            idx.push_back(a); idx.push_back(c); idx.push_back(d);
            idx.push_back(a); idx.push_back(d); idx.push_back(b);
        }
        // Caps
        for (int side = 0; side < 2; ++side)
        {
            float z = side ? h : -h; osg::Vec3 normal(0, 0, side ? 1.0f : -1.0f);
            unsigned int base = (unsigned int)v.size();
            v.push_back(osg::Vec3(0, 0, z)); n.push_back(normal); uv.push_back(osg::Vec2(0.5f, 0.5f));
            for (int i = 0; i <= segs; ++i)
            {
                float a = (float)i / segs * 2.0f * osg::PI;
                osg::Vec3 p(std::cos(a) * r, std::sin(a) * r, z);
                v.push_back(p); n.push_back(normal);
                uv.push_back(osg::Vec2(0.5f + 0.5f * std::cos(a), 0.5f + 0.5f * std::sin(a)));
            }
            for (int i = 0; i < segs; ++i)
            {
                unsigned int a = base + 1 + (unsigned int)i, b = a + 1;
                if (side) { idx.push_back(base); idx.push_back(a); idx.push_back(b); }
                else { idx.push_back(base); idx.push_back(b); idx.push_back(a); }
            }
        }
        return createGeometry(v, n, uv, idx);
    }

    osg::ref_ptr<osg::Geometry> makePrimitiveMesh(const std::string& fileID)
    {
        // Unity built-in primitive mesh fileIDs
        if (fileID == "10202") return makeCubeMesh();
        if (fileID == "10206") return makeCylinderMesh();
        if (fileID == "10207") return makeSphereMesh();
        if (fileID == "10208") return makeSphereMesh();  // capsule approximation
        if (fileID == "10209" || fileID == "10210") return makeQuadMesh(fileID == "10209" ? 10.0f : 1.0f);
        return NULL;
    }

    bool isBuiltinMeshRef(const Value& ref)
    {
        if (!ref.isMap()) return false;
        std::string id = refFileID(ref);
        if (id != "10202" && id != "10206" && id != "10207" && id != "10208" &&
            id != "10209" && id != "10210")
            return false;
        std::string guid = refGuid(ref, "");
        return guid.empty() || guid == "0" || guid == "0000000000000000e000000000000000";
    }

    struct NodeGeomCollector : public osg::NodeVisitor
    {
        NodeGeomCollector() : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN) {}
        virtual void apply(osg::Geode& geode)
        {
            for (unsigned int i = 0; i < geode.getNumDrawables(); ++i)
            {
                osg::Geometry* g = geode.getDrawable(i)->asGeometry();
                if (g != NULL) geometries.push_back(g);
            }
            traverse(geode);
        }
        std::vector<osg::Geometry*> geometries;
    };

    struct ModelCollector : public osg::NodeVisitor
    {
        ModelCollector() : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN) {}
        struct MeshPart { std::string name; std::vector<osg::ref_ptr<osg::Geometry>> geoms; };
        std::vector<MeshPart> parts;

        virtual void apply(osg::Geode& geode)
        {
            MeshPart part; part.name = geode.getName();
            for (unsigned int i = 0; i < geode.getNumDrawables(); ++i)
            {
                osg::Geometry* g = geode.getDrawable(i)->asGeometry();
                if (g == NULL) continue;
                if (part.name.empty()) part.name = g->getName();
                part.geoms.push_back(g);
            }
            if (!part.geoms.empty()) parts.push_back(part);
            traverse(geode);
        }
    };

    struct MaterialProps
    {
        std::map<std::string, Value> textures;
        std::map<std::string, osg::Vec4> colors;
        std::map<std::string, float> floats;
        std::string keywords;

        const Value* tex(const std::string& name) const
        {
            std::map<std::string, Value>::const_iterator it = textures.find(name);
            return (it == textures.end()) ? NULL : &it->second;
        }
        float getFloat(const std::string& name, float def) const
        {
            std::map<std::string, float>::const_iterator it = floats.find(name);
            return (it == floats.end()) ? def : it->second;
        }
        osg::Vec4 getColor(const std::string& name, const osg::Vec4& def) const
        {
            std::map<std::string, osg::Vec4>::const_iterator it = colors.find(name);
            return (it == colors.end()) ? def : it->second;
        }
    };

    void collectMaterialProps(const Value& content, MaterialProps& props)
    {
        props.keywords = content.get("m_ShaderKeywords").asString();
        if (const Value* valid = content.find("m_ValidKeywords"))
        {
            if (valid->isSeq())
            {
                for (size_t i = 0; i < valid->items.size(); ++i)
                {
                    if (!props.keywords.empty()) props.keywords += " ";
                    props.keywords += valid->items[i].asString();
                }
            }
        }
        const Value* saved = content.find("m_SavedProperties");
        if (!saved || !saved->isMap()) return;

        const Value* texEnvs = saved->find("m_TexEnvs");
        if (texEnvs && texEnvs->isSeq())
        {
            for (size_t i = 0; i < texEnvs->items.size(); ++i)
            {
                const Value& item = texEnvs->items[i];
                if (!item.isMap() || item.fields.empty()) continue;
                const std::string& name = item.fields.begin()->first;
                props.textures[name] = item.fields.begin()->second;
            }
        }
        else if (texEnvs && texEnvs->isMap())
        {
            for (std::map<std::string, Value>::const_iterator it = texEnvs->fields.begin();
                 it != texEnvs->fields.end(); ++it)
                props.textures[it->first] = it->second;
        }

        const Value* floats = saved->find("m_Floats");
        if (floats && floats->isSeq())
        {
            for (size_t i = 0; i < floats->items.size(); ++i)
            {
                const Value& item = floats->items[i];
                if (!item.isMap() || item.fields.empty()) continue;
                const std::string& name = item.fields.begin()->first;
                props.floats[name] = item.fields.begin()->second.asFloat(0.0f);
            }
        }
        else if (floats && floats->isMap())
        {
            for (std::map<std::string, Value>::const_iterator it = floats->fields.begin();
                 it != floats->fields.end(); ++it)
                props.floats[it->first] = it->second.asFloat(0.0f);
        }

        const Value* colors = saved->find("m_Colors");
        if (colors && colors->isSeq())
        {
            for (size_t i = 0; i < colors->items.size(); ++i)
            {
                const Value& item = colors->items[i];
                if (!item.isMap() || item.fields.empty()) continue;
                const std::string& name = item.fields.begin()->first;
                props.colors[name] = getColorValue(item.fields.begin()->second);
            }
        }
        else if (colors && colors->isMap())
        {
            for (std::map<std::string, Value>::const_iterator it = colors->fields.begin();
                 it != colors->fields.end(); ++it)
                props.colors[it->first] = getColorValue(it->second);
        }
    }

    osg::Texture::WrapMode toOsgWrap(int mode)
    {
        switch (mode)
        {
        case 1: return osg::Texture::CLAMP_TO_EDGE;
        case 2: return osg::Texture::MIRROR;
        case 3: return osg::Texture::CLAMP_TO_EDGE;
        default: return osg::Texture::REPEAT;
        }
    }

    class SceneBuilder
    {
    public:
        SceneBuilder(const AssetStore& store, const LoadOptions& options)
            : _store(store), _options(options) {}

        osg::ref_ptr<osg::Node> build(const AssetEntry& target, std::string& error);

    protected:
        struct TransformInfo
        {
            osg::Vec3d position;
            osg::Vec4 rotation;
            osg::Vec3d scale;
            TransformInfo() : position(0, 0, 0), rotation(0, 0, 0, 1), scale(1, 1, 1) {}
        };
        struct ModelInfo
        {
            osg::ref_ptr<osg::Group> root;
            osg::Matrixd rootMatrix;
            std::vector<ModelCollector::MeshPart> parts;
        };
        struct DocSet
        {
            std::vector<Document> docs;
            std::map<std::string, size_t> byFileID;
        };

        void log(const std::string& msg) const
        { if (_options.debug) OSG_NOTICE << "[UnityReader] " << msg << std::endl; }
        void warn(const std::string& msg) const
        { OSG_WARN << "[UnityReader] " << msg << std::endl; }

        const DocSet& docsFor(const std::string& guid, const AssetEntry& entry);
        const DocSet& docsForGuid(const std::string& guid);
        const Document* findDoc(const DocSet& set, const std::string& fileID) const;
        osg::ref_ptr<osg::Node> buildScene(const AssetEntry& entry);
        osg::ref_ptr<osg::Node> buildPrefab(const AssetEntry& entry);
        osg::ref_ptr<osg::Node> buildRootDocument(const std::string& assetGuid,
                                                  const Document& doc, osg::Group* parent);
        osg::MatrixTransform* buildTransform(const std::string& assetGuid,
                                            const Document& doc, osg::Group* parent);
        osg::ref_ptr<osg::Node> buildPrefabInstance(const std::string& assetGuid,
                                                    const Document& doc, osg::Group* parent);
        osg::ref_ptr<osg::Node> buildStrippedTransform(const std::string& assetGuid,
                                                       const Document& doc, osg::Group* parent);
        void applyModifications(const std::string& prefabGuid, const Document& instanceDoc,
                                osg::Node* rootNode);
        int rootOrder(const Document& doc) const;
        bool isRootDoc(const Document& doc) const;

        void tagNode(osg::Node* node, const std::string& guid, const std::string& fileID);
        bool nodeHasTag(const osg::Node* node, const std::string& guid, const std::string& fileID) const;
        osg::Node* findNodeByTag(osg::Node* root, const std::string& key) const;
        void updateTransform(osg::Node* node);
        void attachLight(osg::MatrixTransform* parent, const Document& lightDoc);
        void attachCameraInfo(osg::MatrixTransform* parent, const Document& cameraDoc);

        osg::ref_ptr<osg::Texture> loadTexture(const std::string& guid);
        osg::ref_ptr<osg::Texture> loadTextureRef(const Value& texRef);
        osg::ref_ptr<osg::StateSet> materialForGuid(const std::string& guid);
        osg::ref_ptr<osg::StateSet> materialForRef(const Value& matRef);
        osg::ref_ptr<osg::StateSet> defaultMaterial();
        osg::ref_ptr<osg::Texture> buildOrmTexture(const std::string& metalGuid, const std::string& occGuid,
                                                   float metallic, float smoothness);
        osg::ref_ptr<osg::Texture> defaultTexture(const osg::Vec4& color);

        bool loadModelInfo(const std::string& guid);
        osg::ref_ptr<osg::Geometry> buildPrimitiveGeom(const std::string& fileID);
        osg::ref_ptr<osg::Node> buildMeshNode(const Value& meshRef,
                                              const std::vector<osg::ref_ptr<osg::StateSet> >& matList,
                                              std::vector<osg::ref_ptr<osg::Geometry> >& outGeoms,
                                              const std::string& defaultGuid);

        const AssetStore& _store;
        LoadOptions _options;
        std::map<std::string, DocSet> _docCache;
        DocSet _emptyDocSet;
        std::map<std::string, osg::ref_ptr<osg::Texture> > _textureCache;
        std::map<std::string, osg::ref_ptr<osg::StateSet> > _materialCache;
        std::map<std::string, osg::ref_ptr<osg::Texture> > _defaultTextureCache;
        std::map<std::string, ModelInfo> _modelCache;
        std::map<osg::Node*, std::vector<std::string> > _nodeTags;
        std::map<osg::Node*, TransformInfo> _transforms;
        std::map<osg::Node*, std::vector<osg::ref_ptr<osg::Geometry> > > _nodeGeoms;
        osg::ref_ptr<osg::StateSet> _defaultMaterial;
    };

    bool isRootDocImpl(const Document& doc)
    {
        if (doc.type == "Transform")
        {
            if (doc.stripped) return false;
            const Value* father = doc.content.find("m_Father");
            if (!father) return true;
            std::string fid = refFileID(*father);
            return fid.empty() || fid == "0";
        }
        if (doc.type == "PrefabInstance")
        {
            const Value* mod = doc.content.find("m_Modification");
            if (!mod) return false;
            const Value* parent = mod->find("m_TransformParent");
            if (!parent) return false;
            std::string fid = refFileID(*parent);
            return fid.empty() || fid == "0";
        }
        return false;
    }

    const SceneBuilder::DocSet& SceneBuilder::docsFor(const std::string& guid, const AssetEntry& entry)
    {
        std::map<std::string, DocSet>::iterator it = _docCache.find(guid);
        if (it != _docCache.end()) return it->second;
        DocSet& set = _docCache[guid];
        std::string text;
        if (_store.readAssetText(entry, text))
        {
            set.docs = parseDocuments(text);
            for (size_t i = 0; i < set.docs.size(); ++i)
                if (!set.docs[i].fileID.empty()) set.byFileID[set.docs[i].fileID] = i;
        }
        return set;
    }

    const SceneBuilder::DocSet& SceneBuilder::docsForGuid(const std::string& guid)
    {
        const AssetEntry* entry = _store.findByGuid(guid);
        if (!entry) return _emptyDocSet;
        return docsFor(guid, *entry);
    }

    const Document* SceneBuilder::findDoc(const DocSet& set, const std::string& fileID) const
    {
        std::map<std::string, size_t>::const_iterator it = set.byFileID.find(fileID);
        return (it == set.byFileID.end()) ? NULL : &set.docs[it->second];
    }

    int SceneBuilder::rootOrder(const Document& doc) const
    {
        if (doc.type == "Transform") return doc.content.get("m_RootOrder").asInt(0);
        if (doc.type == "PrefabInstance")
        {
            const Value* mod = doc.content.find("m_Modification");
            if (mod)
            {
                const Value* mods = mod->find("m_Modifications");
                if (mods && mods->isSeq())
                {
                    for (size_t i = 0; i < mods->items.size(); ++i)
                    {
                        const Value& m = mods->items[i];
                        if (m.get("propertyPath").asString() == "m_RootOrder")
                            return m.get("value").asInt(0);
                    }
                }
            }
        }
        return 0;
    }

    bool SceneBuilder::isRootDoc(const Document& doc) const
    { return isRootDocImpl(doc); }

    void SceneBuilder::tagNode(osg::Node* node, const std::string& guid, const std::string& fileID)
    {
        if (!node || fileID.empty()) return;
        _nodeTags[node].push_back(guid + ":" + fileID);
    }

    bool SceneBuilder::nodeHasTag(const osg::Node* node, const std::string& guid, const std::string& fileID) const
    {
        std::map<osg::Node*, std::vector<std::string> >::const_iterator it = _nodeTags.find(const_cast<osg::Node*>(node));
        if (it == _nodeTags.end()) return false;
        std::string key = guid + ":" + fileID;
        return std::find(it->second.begin(), it->second.end(), key) != it->second.end();
    }

    osg::Node* SceneBuilder::findNodeByTag(osg::Node* root, const std::string& key) const
    {
        if (!root) return NULL;
        std::map<osg::Node*, std::vector<std::string> >::const_iterator it = _nodeTags.find(root);
        if (it != _nodeTags.end() &&
            std::find(it->second.begin(), it->second.end(), key) != it->second.end())
            return root;
        if (root->asGroup())
        {
            osg::Group* g = root->asGroup();
            for (unsigned int i = 0; i < g->getNumChildren(); ++i)
            {
                osg::Node* r = findNodeByTag(g->getChild(i), key);
                if (r) return r;
            }
        }
        return NULL;
    }

    void SceneBuilder::updateTransform(osg::Node* node)
    {
        std::map<osg::Node*, TransformInfo>::iterator it = _transforms.find(node);
        if (it == _transforms.end()) return;
        osg::MatrixTransform* mt = dynamic_cast<osg::MatrixTransform*>(node);
        if (!mt) return;
        mt->setMatrix(convertUnityLocalMatrix(it->second.position, it->second.rotation, it->second.scale));
    }

    void SceneBuilder::attachLight(osg::MatrixTransform* parent, const Document& lightDoc)
    {
        const Value& c = lightDoc.content;
        int type = c.get("m_Type").asInt(1);
        osg::Vec4 color = getColorValue(c.get("m_Color"), osg::Vec4(1, 1, 1, 1));
        float intensity = c.get("m_Intensity").asFloat(1.0f);
        float range = c.get("m_Range").asFloat(10.0f);
        float spot = c.get("m_SpotAngle").asFloat(30.0f);
        bool enabled = c.get("m_Enabled").isValid() ? c.get("m_Enabled").asBool(true) : true;

        osg::ref_ptr<LightDrawable> light = new LightDrawable;
        light->setColor(osg::Vec3(color[0] * intensity, color[1] * intensity, color[2] * intensity));
        if (type == 1)  // Directional
        {
            light->setDirectional(true);
            light->setDirection(osg::Vec3(0, -1, 0));  // Unity forward +Z maps to osg -Y
            light->setRange(0.0f);
        }
        else
        {
            light->setDirectional(false);
            light->setPosition(osg::Vec3(0, 0, 0));
            light->setRange(range);
            if (type == 0)  // Spot
            {
                light->setSpotCutoff(spot * 0.5f * (float)osg::PI / 180.0f);
                light->setDirection(osg::Vec3(0, -1, 0));
            }
        }
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->setName("_Light");
        geode->addDrawable(light.get());
        geode->setNodeMask(enabled ? 0xffffffffu : 0u);
        if (parent) parent->addChild(geode.get());
    }

    void SceneBuilder::attachCameraInfo(osg::MatrixTransform* parent, const Document& cameraDoc)
    {
        if (!parent) return;
        const Value& c = cameraDoc.content;
        parent->setUserValue("unity_camera_fov", c.get("field of view").asFloat(60.0f));
        parent->setUserValue("unity_camera_near", c.get("near clip plane").asFloat(0.3f));
        parent->setUserValue("unity_camera_far", c.get("far clip plane").asFloat(1000.0f));
        parent->setUserValue("unity_camera_enabled", c.get("m_Enabled").asBool(true));
    }

    osg::ref_ptr<osg::Texture> SceneBuilder::defaultTexture(const osg::Vec4& color)
    {
        char key[96];
        std::snprintf(key, sizeof(key), "%.4f_%.4f_%.4f_%.4f", color[0], color[1], color[2], color[3]);
        std::map<std::string, osg::ref_ptr<osg::Texture> >::iterator it = _defaultTextureCache.find(key);
        if (it != _defaultTextureCache.end()) return it->second;
        osg::ref_ptr<osg::Texture> tex = osgVerse::createDefaultTexture(color);
        _defaultTextureCache[key] = tex;
        return tex;
    }

    osg::ref_ptr<osg::Texture> SceneBuilder::loadTexture(const std::string& guid)
    {
        if (guid.empty()) return NULL;
        std::map<std::string, osg::ref_ptr<osg::Texture> >::iterator it = _textureCache.find(guid);
        if (it != _textureCache.end()) return it->second;

        const AssetEntry* entry = _store.findByGuid(guid);
        if (!entry)
        {
            warn("texture asset not found: " + guid);
            return NULL;
        }
        std::vector<unsigned char> bytes;
        if (!_store.readAssetBytes(*entry, bytes))
        {
            warn("texture asset empty: " + entry->pathname);
            return NULL;
        }
        std::string ext = getExt(entry->pathname);
        if (ext == "psd" || ext == "exr" || ext == "hdr")
        {
            warn("texture format not supported by stock image readers: " + entry->pathname);
            return NULL;
        }
        osgDB::ReaderWriter* rw = osgDB::Registry::instance()->getReaderWriterForExtension(ext);
        if (!rw) rw = osgDB::Registry::instance()->getReaderWriterForExtension("verse_image");
        if (!rw)
        {
            warn("no image reader for texture: " + entry->pathname);
            return NULL;
        }
        std::stringstream ss(std::ios::in | std::ios::out | std::ios::binary);
        if (!bytes.empty()) ss.write((const char*)&bytes[0], bytes.size());
        osgDB::ReaderWriter::ReadResult rr = rw->readImage(ss);
        osg::ref_ptr<osg::Image> image = rr.takeImage();
        if (!image || !image->valid())
        {
            warn("failed to decode texture: " + entry->pathname);
            return NULL;
        }

        image->setFileName(entry->pathname);
        osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
        tex->setName(entry->pathname);
        tex->setImage(image.get());
        tex->setResizeNonPowerOfTwoHint(false);
        tex->setWrap(osg::Texture::WRAP_S, osg::Texture::REPEAT);
        tex->setWrap(osg::Texture::WRAP_T, osg::Texture::REPEAT);
        tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR_MIPMAP_LINEAR);
        tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);

        const Meta* meta = _store.metaOf(*entry);
        if (meta && meta->type == "TextureImporter")
        {
            tex->setWrap(osg::Texture::WRAP_S, toOsgWrap(meta->content.get("wrapU").asInt(0)));
            tex->setWrap(osg::Texture::WRAP_T, toOsgWrap(meta->content.get("wrapV").asInt(0)));
            int filter = meta->content.get("filterMode").asInt(1);
            if (filter == 0)
            {
                tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
                tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);
            }
            else if (filter == 1)
            {
                tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
                tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
            }
        }
        _textureCache[guid] = tex;
        return tex;
    }

    osg::ref_ptr<osg::Texture> SceneBuilder::loadTextureRef(const Value& texRef)
    {
        if (!texRef.isMap()) return NULL;
        std::string fid = refFileID(texRef);
        std::string guid = refGuid(texRef, "");
        if (fid == "0" || guid.empty()) return NULL;
        return loadTexture(guid);
    }

    osg::ref_ptr<osg::Texture> SceneBuilder::buildOrmTexture(const std::string& metalGuid,
                                                             const std::string& occGuid,
                                                             float metallic, float smoothness)
    {
        std::string key = "ORM:" + metalGuid + ":" + occGuid + ":" +
            std::to_string((double)metallic) + ":" + std::to_string((double)smoothness);
        std::map<std::string, osg::ref_ptr<osg::Texture> >::iterator it = _defaultTextureCache.find(key);
        if (it != _defaultTextureCache.end()) return it->second;

        osg::ref_ptr<osg::Image> metalImg, occImg;
        if (!metalGuid.empty())
        {
            osg::ref_ptr<osg::Texture> t = loadTexture(metalGuid);
            if (t.valid() && t->getNumImages() > 0) metalImg = t->getImage(0);
        }
        if (!occGuid.empty())
        {
            osg::ref_ptr<osg::Texture> t = loadTexture(occGuid);
            if (t.valid() && t->getNumImages() > 0) occImg = t->getImage(0);
        }
        if (!metalImg && !occImg)
        {
            osg::ref_ptr<osg::Texture> def = defaultTexture(osg::Vec4(1.0f, 1.0f - smoothness, metallic, 1.0f));
            _defaultTextureCache[key] = def;
            return def;
        }

        int w = metalImg ? metalImg->s() : occImg->s();
        int h = metalImg ? metalImg->t() : occImg->t();
        if (w < 1 || h < 1) { w = 1; h = 1; }
        osg::ref_ptr<osg::Image> out = new osg::Image;
        out->allocateImage(w, h, 1, GL_RGBA, GL_UNSIGNED_BYTE);
        out->setInternalTextureFormat(GL_RGBA8);
        out->setFileName(std::string());
        for (int y = 0; y < h; ++y)
        {
            for (int x = 0; x < w; ++x)
            {
                float ao = 1.0f, m = metallic, s = smoothness;
                if (metalImg)
                {
                    osg::Vec4 c = metalImg->getColor(
                        (int)((double)x * metalImg->s() / w),
                        (int)((double)y * metalImg->t() / h));
                    m = c[0] * metallic;
                    s = c[3] * smoothness;
                }
                if (occImg)
                {
                    osg::Vec4 c = occImg->getColor(
                        (int)((double)x * occImg->s() / w),
                        (int)((double)y * occImg->t() / h));
                    ao = c[1];
                }
                float rough = 1.0f - osg::clampBetween(s, 0.0f, 1.0f);
                osg::Vec4 color(ao, rough, osg::clampBetween(m, 0.0f, 1.0f), 1.0f);
#if OSG_VERSION_GREATER_THAN(3, 3, 0)
                out->setColor(color, x, y);
#else
                unsigned char* ptr = out->data(x, y);
                for (int c = 0; c < 4; ++c)
                    ptr[c] = (unsigned char)(osg::clampBetween(color[c], 0.0f, 1.0f) * 255.0f);
#endif
            }
        }
        osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D(out.get());
        tex->setName("UnityORM");
        tex->setWrap(osg::Texture::WRAP_S, osg::Texture::REPEAT);
        tex->setWrap(osg::Texture::WRAP_T, osg::Texture::REPEAT);
        tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR_MIPMAP_LINEAR);
        tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
        _defaultTextureCache[key] = tex;
        return tex;
    }

    osg::ref_ptr<osg::StateSet> SceneBuilder::defaultMaterial()
    {
        if (_defaultMaterial.valid()) return _defaultMaterial;
        osg::ref_ptr<osg::StateSet> ss = new osg::StateSet;
        ss->setName("UnityDefaultMaterial");
        osg::ref_ptr<osg::Material> mtl = new osg::Material;
        mtl->setDiffuse(osg::Material::FRONT_AND_BACK, osg::Vec4(1, 1, 1, 1));
        mtl->setAmbient(osg::Material::FRONT_AND_BACK, osg::Vec4(1, 1, 1, 1));
        mtl->setSpecular(osg::Material::FRONT_AND_BACK, osg::Vec4(0, 0, 0, 1));
        ss->setAttribute(mtl.get(), osg::StateAttribute::ON);
        osgVerse::applyTextureAttributeAndModes(ss.get(), 0, defaultTexture(osg::Vec4(1, 1, 1, 1)).get());
        osgVerse::applyTextureAttributeAndModes(ss.get(), 1, defaultTexture(osg::Vec4(0, 0, 0, 0)).get());
        osgVerse::applyTextureAttributeAndModes(ss.get(), 2, defaultTexture(osg::Vec4(1, 1, 1, 1)).get());
        osgVerse::applyTextureAttributeAndModes(ss.get(), 3, defaultTexture(osg::Vec4(1, 1, 0, 1)).get());
        osgVerse::applyTextureAttributeAndModes(ss.get(), 4, defaultTexture(osg::Vec4(0, 0, 0, 0)).get());
        osgVerse::applyTextureAttributeAndModes(ss.get(), 5, defaultTexture(osg::Vec4(0, 0, 0, 0)).get());
        osgVerse::applyTextureAttributeAndModes(ss.get(), 6, defaultTexture(osg::Vec4(0, 0, 0, 0)).get());
        _defaultMaterial = ss;
        return _defaultMaterial;
    }

    osg::ref_ptr<osg::StateSet> SceneBuilder::materialForRef(const Value& matRef)
    {
        if (!matRef.isMap()) return NULL;
        std::string guid = refGuid(matRef, "");
        if (guid.empty() || guid == "0000000000000000f000000000000000") return NULL;
        return materialForGuid(guid);
    }

    osg::ref_ptr<osg::StateSet> SceneBuilder::materialForGuid(const std::string& guid)
    {
        if (guid.empty()) return NULL;
        std::map<std::string, osg::ref_ptr<osg::StateSet> >::iterator cit = _materialCache.find(guid);
        if (cit != _materialCache.end()) return cit->second;

        const AssetEntry* entry = _store.findByGuid(guid);
        if (!entry) { warn("material asset not found: " + guid); return NULL; }
        std::string text;
        if (!_store.readAssetText(*entry, text))
        {
            warn("material asset unreadable: " + entry->pathname);
            return NULL;
        }
        std::vector<Document> docs = parseDocuments(text);
        const Document* matDoc = NULL;
        const Meta* meta = _store.metaOf(*entry);
        std::string wantedID = meta ? meta->mainObjectFileID : std::string();
        for (size_t i = 0; i < docs.size(); ++i)
        {
            if (docs[i].type == "Material")
            {
                if (!wantedID.empty() && docs[i].fileID != wantedID) continue;
                matDoc = &docs[i]; break;
            }
        }
        if (!matDoc)
        {
            for (size_t i = 0; i < docs.size(); ++i)
                if (docs[i].type == "Material") { matDoc = &docs[i]; break; }
        }
        if (!matDoc)
        {
            warn("no Material document in: " + entry->pathname);
            return NULL;
        }

        MaterialProps props;
        collectMaterialProps(matDoc->content, props);
        osg::ref_ptr<osg::StateSet> ss = new osg::StateSet;
        std::string matName = matDoc->content.get("m_Name").asString();
        if (matName.empty()) matName = getBaseName(entry->pathname);
        ss->setName(matName);

        auto findTexVal = [&](const char* a, const char* b = NULL, const char* c = NULL) -> const Value*
        {
            const Value* v = props.tex(a); if (v) return v;
            if (b) { v = props.tex(b); if (v) return v; }
            if (c) { v = props.tex(c); if (v) return v; }
            return NULL;
        };
        auto loadPropsTex = [&](const char* a, const char* b = NULL, const char* c = NULL) -> osg::ref_ptr<osg::Texture>
        {
            const Value* tv = findTexVal(a, b, c);
            if (!tv) return NULL;
            return loadTextureRef(tv->get("m_Texture"));
        };

        osg::Vec4 baseColor = props.getColor("_Color", props.getColor("_BaseColor", osg::Vec4(1, 1, 1, 1)));
        float metallicFactor = props.getFloat("_Metallic", 0.0f);
        float smoothness = props.getFloat("_Glossiness", props.getFloat("_Smoothness", 0.5f));
        float cutoff = props.getFloat("_Cutoff", 0.5f);
        int mode = (int)props.getFloat("_Mode", 0.0f);
        osg::Vec4 emissionColor = props.getColor("_EmissionColor",
                                                 props.getColor("_EmissiveColor", osg::Vec4(0, 0, 0, 1)));
        bool emissionEnabled = props.keywords.find("_EMISSION") != std::string::npos ||
                               emissionColor.length2() > 1e-6f;

        osg::ref_ptr<osg::Texture> mainTex = loadPropsTex("_MainTex", "_BaseMap");
        osg::ref_ptr<osg::Texture> normalTex = loadPropsTex("_BumpMap", "_NormalMap");
        osg::ref_ptr<osg::Texture> specTex = loadPropsTex("_SpecGlossMap", "_SpecularMap");
        const Value* metalRef = findTexVal("_MetallicGlossMap");
        const Value* occRef = findTexVal("_OcclusionMap");
        std::string metalGuid = (metalRef && metalRef->isMap()) ?
            refGuid(metalRef->get("m_Texture"), "") : std::string();
        std::string occGuid = (occRef && occRef->isMap()) ?
            refGuid(occRef->get("m_Texture"), "") : std::string();
        if (metalRef && metalRef->isMap() && refFileID(metalRef->get("m_Texture")) == "0") metalGuid.clear();
        if (occRef && occRef->isMap() && refFileID(occRef->get("m_Texture")) == "0") occGuid.clear();
        osg::ref_ptr<osg::Texture> ormTex = buildOrmTexture(metalGuid, occGuid, metallicFactor, smoothness);
        osg::ref_ptr<osg::Texture> emissionTex;
        if (const Value* em = findTexVal("_EmissionMap"))
            emissionTex = loadTextureRef(em->get("m_Texture"));

        osgVerse::applyTextureAttributeAndModes(ss.get(), 0,
            mainTex.valid() ? mainTex.get() : defaultTexture(osg::Vec4(1, 1, 1, 1)).get());
        osgVerse::applyTextureAttributeAndModes(ss.get(), 1,
            normalTex.valid() ? normalTex.get() : defaultTexture(osg::Vec4(0, 0, 0, 0)).get());
        osgVerse::applyTextureAttributeAndModes(ss.get(), 2,
            specTex.valid() ? specTex.get() : defaultTexture(osg::Vec4(1, 1, 1, 1)).get());
        osgVerse::applyTextureAttributeAndModes(ss.get(), 3, ormTex.get());
        osgVerse::applyTextureAttributeAndModes(ss.get(), 4, defaultTexture(osg::Vec4(0, 0, 0, 0)).get());
        if (emissionTex.valid() && emissionEnabled)
            osgVerse::applyTextureAttributeAndModes(ss.get(), 5, emissionTex.get());
        else if (emissionEnabled && emissionColor.length2() > 1e-6f)
            osgVerse::applyTextureAttributeAndModes(ss.get(), 5,
                defaultTexture(osg::Vec4(emissionColor[0], emissionColor[1], emissionColor[2], 1.0f)).get());
        else osgVerse::applyTextureAttributeAndModes(ss.get(), 5, defaultTexture(osg::Vec4(0, 0, 0, 0)).get());
        osgVerse::applyTextureAttributeAndModes(ss.get(), 6, defaultTexture(osg::Vec4(0, 0, 0, 0)).get());

        osg::ref_ptr<osg::Material> mtl = new osg::Material;
        mtl->setName(matName);
        mtl->setDiffuse(osg::Material::FRONT_AND_BACK, baseColor);
        mtl->setAmbient(osg::Material::FRONT_AND_BACK, baseColor);
        osg::Vec4 specColor = props.getColor("_SpecColor", osg::Vec4(0, 0, 0, 1));
        mtl->setSpecular(osg::Material::FRONT_AND_BACK, specColor);
        mtl->setEmission(osg::Material::FRONT_AND_BACK, emissionColor);
        ss->setAttribute(mtl.get(), osg::StateAttribute::ON);
        if (mode == 2 || mode == 3)
        {
            ss->setMode(GL_BLEND, osg::StateAttribute::ON);
            ss->setRenderingHint(osg::StateSet::TRANSPARENT_BIN);
        }
        ss->setMode(GL_CULL_FACE, osg::StateAttribute::ON);
        if (const Value* cull = matDoc->content.find("m_CullMode"))
        {
            if (cull->asInt(2) == 0) ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
        }
        ss->setUserValue("unity_shader_guid", refGuid(matDoc->content.get("m_Shader"), ""));
        if (meta && meta->type != "NativeFormatImporter")
            log("material " + matName + " uses non-native importer " + meta->type);

        _materialCache[guid] = ss;
        return ss;
    }

    bool SceneBuilder::loadModelInfo(const std::string& guid)
    {
        if (_modelCache.find(guid) != _modelCache.end()) return true;
        const AssetEntry* entry = _store.findByGuid(guid);
        if (!entry) { warn("model asset not found: " + guid); return false; }
        std::vector<unsigned char> bytes;
        if (!_store.readAssetBytes(*entry, bytes))
        {
            warn("model asset empty: " + entry->pathname);
            return false;
        }
        std::string ext = getExt(entry->pathname);
        std::stringstream ss(std::ios::in | std::ios::out | std::ios::binary);
        if (!bytes.empty()) ss.write((const char*)&bytes[0], bytes.size());
        osg::ref_ptr<osg::Group> root;
        if (ext == "fbx")
            root = osgVerse::loadFbx2(ss, "", 0, false);
        else if (ext == "glb" || ext == "gltf")
            root = osgVerse::loadGltf2(ss, "", ext == "glb", 0, true, false);
        else
        {
            warn("unsupported model format in Unity package: " + entry->pathname);
            return false;
        }
        if (!root.valid())
        {
            warn("failed to parse model: " + entry->pathname);
            return false;
        }
        ModelInfo info;
        info.root = root;
        info.rootMatrix = osg::Matrixd::identity();
        if (osg::MatrixTransform* mt = dynamic_cast<osg::MatrixTransform*>(root.get()))
            info.rootMatrix = mt->getMatrix();
        ModelCollector collector;
        root->accept(collector);
        info.parts.swap(collector.parts);
        _modelCache[guid] = info;
        return true;
    }

    osg::ref_ptr<osg::Geometry> SceneBuilder::buildPrimitiveGeom(const std::string& fileID)
    { return makePrimitiveMesh(fileID); }

    osg::ref_ptr<osg::Node> SceneBuilder::buildMeshNode(
            const Value& meshRef, const std::vector<osg::ref_ptr<osg::StateSet> >& matList,
            std::vector<osg::ref_ptr<osg::Geometry> >& outGeoms, const std::string& defaultGuid)
    {
        if (!meshRef.isMap()) return NULL;
        std::string fileID = refFileID(meshRef);
        std::string guid = refGuid(meshRef, defaultGuid);
        osg::ref_ptr<osg::Group> holder = new osg::Group;
        holder->setName("_Mesh");
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->setName("_MeshGeode");

        if (isBuiltinMeshRef(meshRef))
        {
            osg::ref_ptr<osg::Geometry> g = buildPrimitiveGeom(fileID);
            if (!g.valid()) { warn("unsupported Unity builtin mesh fileID: " + fileID); return NULL; }
            outGeoms.push_back(g);
            geode->addDrawable(g.get());
            holder->addChild(geode.get());
        }
        else
        {
            if (!loadModelInfo(guid)) return NULL;
            const ModelInfo& info = _modelCache[guid];
            std::vector<osg::ref_ptr<osg::Geometry> > selected;
            const Meta* meta = NULL;
            if (const AssetEntry* me = _store.findByGuid(guid)) meta = _store.metaOf(*me);
            std::string meshName = meta ? meta->findNameByFileID(fileID) : std::string();

            if (!meshName.empty())
            {
                for (size_t i = 0; i < info.parts.size(); ++i)
                {
                    if (info.parts[i].name == meshName)
                    { selected = info.parts[i].geoms; break; }
                }
                if (selected.empty())
                {
                    for (size_t i = 0; i < info.parts.size() && selected.empty(); ++i)
                    {
                        for (size_t j = 0; j < info.parts[i].geoms.size(); ++j)
                        {
                            std::string gn = info.parts[i].geoms[j]->getName();
                            if (gn == meshName || gn.compare(0, meshName.size() + 1, meshName + "_") == 0)
                                selected.push_back(info.parts[i].geoms[j]);
                        }
                    }
                }
            }
            if (selected.empty() && !fileID.empty())
            {
                for (size_t i = 0; i < info.parts.size() && selected.empty(); ++i)
                {
                    std::string n = restoreOriginalName(info.parts[i].name);
                    if (hashMatchesMeshName(n, fileID)) selected = info.parts[i].geoms;
                    if (selected.empty())
                    {
                        for (size_t j = 0; j < info.parts[i].geoms.size(); ++j)
                        {
                            std::string gn = restoreOriginalName(info.parts[i].geoms[j]->getName());
                            if (hashMatchesMeshName(gn, fileID))
                            { selected.push_back(info.parts[i].geoms[j]); break; }
                        }
                        if (selected.size() > 1) { /* should be one submesh */ }
                    }
                }
            }
            if (selected.empty() && info.parts.size() == 1)
                selected = info.parts[0].geoms;
            if (selected.empty())
            {
                warn("mesh not found in model " + guid + " (fileID " + fileID + ", name " + meshName + ")");
                return NULL;
            }
            for (size_t i = 0; i < selected.size(); ++i)
            {
                osg::ref_ptr<osg::Geometry> cloned =
                    static_cast<osg::Geometry*>(selected[i]->clone(osg::CopyOp::SHALLOW_COPY));
                outGeoms.push_back(cloned);
                geode->addDrawable(cloned.get());
            }
            if (info.rootMatrix != osg::Matrixd::identity())
            {
                osg::ref_ptr<osg::MatrixTransform> mt = new osg::MatrixTransform;
                mt->setName("_ModelAxis");
                mt->setMatrix(info.rootMatrix);
                mt->addChild(geode.get());
                holder->addChild(mt.get());
            }
            else holder->addChild(geode.get());
        }

        osg::ref_ptr<osg::StateSet> fallback = defaultMaterial();
        for (size_t i = 0; i < outGeoms.size(); ++i)
        {
            if (i < matList.size() && matList[i].valid())
                outGeoms[i]->setStateSet(matList[i].get());
            else if (matList.size() > 0 && matList.back().valid())
                outGeoms[i]->setStateSet(matList.back().get());
            else
                outGeoms[i]->setStateSet(fallback.get());
        }
        return holder;
    }

    osg::MatrixTransform* SceneBuilder::buildTransform(const std::string& assetGuid,
                                                       const Document& doc, osg::Group* parent)
    {
        osg::ref_ptr<osg::MatrixTransform> mt = new osg::MatrixTransform;
        mt->setName(doc.type + "_" + doc.fileID);
        tagNode(mt.get(), assetGuid, doc.fileID);

        TransformInfo info;
        info.position = getVec3Value(doc.content.get("m_LocalPosition"), osg::Vec3(0, 0, 0));
        osg::Vec4 rot;
        const Value& q = doc.content.get("m_LocalRotation");
        rot.set(q.get("x").asFloat(0.0f), q.get("y").asFloat(0.0f),
                q.get("z").asFloat(0.0f), q.get("w").asFloat(1.0f));
        info.rotation = rot;
        info.scale = getVec3Value(doc.content.get("m_LocalScale"), osg::Vec3(1, 1, 1));
        _transforms[mt.get()] = info;
        updateTransform(mt.get());

        // GameObject + components
        const Value* goRef = doc.content.find("m_GameObject");
        const Document* goDoc = NULL;
        if (goRef)
        {
            std::string goGuid = refGuid(*goRef, assetGuid);
            goDoc = findDoc(docsForGuid(goGuid), refFileID(*goRef));
        }

        const Value* meshRef = NULL;
        std::vector<Value> matRefs;
        if (goDoc)
        {
            tagNode(mt.get(), assetGuid, goDoc->fileID);
            std::string goName = goDoc->content.get("m_Name").asString();
            if (!goName.empty()) mt->setName(goName);
            const Value& active = goDoc->content.get("m_IsActive");
            if (active.isValid() && !active.asBool(true)) mt->setNodeMask(0);

            const Value* comps = goDoc->content.find("m_Component");
            if (comps && comps->isSeq())
            {
                for (size_t i = 0; i < comps->items.size(); ++i)
                {
                    const Value& item = comps->items[i];
                    const Value* cref = item.find("component");
                    if (!cref) cref = &item;
                    if (!cref->isMap()) continue;
                    std::string cguid = refGuid(*cref, assetGuid);
                    const Document* cdoc = findDoc(docsForGuid(cguid), refFileID(*cref));
                    if (!cdoc) continue;
                    tagNode(mt.get(), cguid, cdoc->fileID);
                    if (cdoc->type == "MeshFilter")
                        meshRef = cdoc->content.find("m_Mesh");
                    else if (cdoc->type == "MeshRenderer" || cdoc->type == "SkinnedMeshRenderer")
                    {
                        if (cdoc->type == "SkinnedMeshRenderer")
                            meshRef = cdoc->content.find("m_Mesh");
                        const Value* mats = cdoc->content.find("m_Materials");
                        if (mats && mats->isSeq())
                        {
                            for (size_t k = 0; k < mats->items.size(); ++k)
                                matRefs.push_back(mats->items[k]);
                        }
                    }
                    else if (cdoc->type == "Light")
                        attachLight(mt.get(), *cdoc);
                    else if (cdoc->type == "Camera")
                        attachCameraInfo(mt.get(), *cdoc);
                }
            }
        }

        if (meshRef)
        {
            std::vector<osg::ref_ptr<osg::StateSet> > mats;
            for (size_t i = 0; i < matRefs.size(); ++i)
            {
                osg::ref_ptr<osg::StateSet> ss = materialForRef(matRefs[i]);
                mats.push_back(ss.valid() ? ss : defaultMaterial());
            }
            std::vector<osg::ref_ptr<osg::Geometry> > geoms;
            osg::ref_ptr<osg::Node> meshNode = buildMeshNode(*meshRef, mats, geoms, assetGuid);
            if (meshNode.valid())
            {
                mt->addChild(meshNode.get());
                _nodeGeoms[mt.get()] = geoms;
            }
        }

        // Children
        const Value* children = doc.content.find("m_Children");
        if (children && children->isSeq())
        {
            for (size_t i = 0; i < children->items.size(); ++i)
            {
                const Value& cref = children->items[i];
                if (!cref.isMap()) continue;
                std::string cguid = refGuid(cref, assetGuid);
                const Document* cdoc = findDoc(docsForGuid(cguid), refFileID(cref));
                if (!cdoc) continue;
                osg::ref_ptr<osg::Node> child = buildRootDocument(cguid, *cdoc, mt.get());
                if (child.valid() && child->getNumParents() == 0) mt->addChild(child.get());
            }
        }
        if (parent) parent->addChild(mt.get());
        return mt.release();
    }

    osg::ref_ptr<osg::Node> SceneBuilder::buildRootDocument(const std::string& assetGuid,
                                                            const Document& doc, osg::Group* parent)
    {
        if (doc.type == "Transform")
        {
            if (doc.stripped) return buildStrippedTransform(assetGuid, doc, parent);
            return buildTransform(assetGuid, doc, parent);
        }
        if (doc.type == "PrefabInstance")
            return buildPrefabInstance(assetGuid, doc, parent);
        return NULL;
    }

    osg::ref_ptr<osg::Node> SceneBuilder::buildStrippedTransform(const std::string& assetGuid,
                                                                 const Document& doc, osg::Group* parent)
    {
        const Value* prefabRef = doc.content.find("m_PrefabInstance");
        if (!prefabRef) prefabRef = doc.content.find("m_PrefabInternal");
        if (!prefabRef) return NULL;
        std::string pguid = refGuid(*prefabRef, assetGuid);
        const Document* pdoc = findDoc(docsForGuid(pguid), refFileID(*prefabRef));
        if (!pdoc) return NULL;
        return buildPrefabInstance(assetGuid, *pdoc, parent);
    }

    osg::ref_ptr<osg::Node> SceneBuilder::buildPrefabInstance(const std::string& assetGuid,
                                                              const Document& doc, osg::Group* parent)
    {
        const Value* srcRef = doc.content.find("m_SourcePrefab");
        if (!srcRef) srcRef = doc.content.find("m_ParentPrefab");
        if (!srcRef) { warn("PrefabInstance without source prefab ref"); return NULL; }
        std::string srcGuid = refGuid(*srcRef, assetGuid);
        const AssetEntry* srcAsset = _store.findByGuid(srcGuid);
        if (!srcAsset) { warn("prefab asset not found: " + srcGuid); return NULL; }
        osg::ref_ptr<osg::Node> root = buildPrefab(*srcAsset);
        if (!root.valid()) return NULL;
        tagNode(root.get(), assetGuid, doc.fileID);
        applyModifications(srcGuid, doc, root.get());
        if (parent) parent->addChild(root.get());
        return root;
    }

    void SceneBuilder::applyModifications(const std::string& prefabGuid, const Document& instanceDoc,
                                          osg::Node* rootNode)
    {
        const Value* mod = instanceDoc.content.find("m_Modification");
        if (!mod) return;
        const Value* mods = mod->find("m_Modifications");
        if (!mods || !mods->isSeq()) return;

        std::map<osg::Node*, osg::Vec4> quatOverrides;
        std::set<osg::Node*> dirtyNodes;
        for (size_t i = 0; i < mods->items.size(); ++i)
        {
            const Value& m = mods->items[i];
            if (!m.isMap()) continue;
            const Value* target = m.find("target");
            std::string prop = m.get("propertyPath").asString();
            std::string value = m.get("value").asString();
            if (!target || prop.empty()) continue;
            if (prop == "m_Controller" || prop == "m_RootOrder" || prop == "m_CastShadows" ||
                prop == "m_ReceiveShadows" || prop == "m_Layer" || prop == "m_Mesh" ||
                prop == "m_Convex" || prop == "m_StaticEditorFlags" ||
                prop == "randomSeed" || prop == "simulationSpeed" || prop == "prewarm")
                continue;
            std::string tguid = refGuid(*target, prefabGuid);
            std::string tfid = refFileID(*target);
            if (tfid.empty()) continue;
            osg::Node* targetNode = findNodeByTag(rootNode, tguid + ":" + tfid);
            if (!targetNode) continue;

            std::map<osg::Node*, TransformInfo>::iterator tit = _transforms.find(targetNode);
            if (prop == "m_Name") targetNode->setName(value);
            else if (prop == "m_IsActive" || prop == "m_Enabled")
                targetNode->setNodeMask(value == "1" || value == "true" ? 0xffffffffu : 0u);
            else if (tit != _transforms.end())
            {
                if (prop == "m_LocalPosition.x") { tit->second.position.x() = std::atof(value.c_str()); dirtyNodes.insert(targetNode); }
                else if (prop == "m_LocalPosition.y") { tit->second.position.y() = std::atof(value.c_str()); dirtyNodes.insert(targetNode); }
                else if (prop == "m_LocalPosition.z") { tit->second.position.z() = std::atof(value.c_str()); dirtyNodes.insert(targetNode); }
                else if (prop == "m_LocalScale.x") { tit->second.scale.x() = std::atof(value.c_str()); dirtyNodes.insert(targetNode); }
                else if (prop == "m_LocalScale.y") { tit->second.scale.y() = std::atof(value.c_str()); dirtyNodes.insert(targetNode); }
                else if (prop == "m_LocalScale.z") { tit->second.scale.z() = std::atof(value.c_str()); dirtyNodes.insert(targetNode); }
                else if (startsWith(prop, "m_LocalRotation."))
                {
                    std::map<osg::Node*, osg::Vec4>::iterator qit = quatOverrides.find(targetNode);
                    if (qit == quatOverrides.end())
                        qit = quatOverrides.insert(std::make_pair(targetNode, tit->second.rotation)).first;
                    if (prop == "m_LocalRotation.x") qit->second.x() = std::atof(value.c_str());
                    else if (prop == "m_LocalRotation.y") qit->second.y() = std::atof(value.c_str());
                    else if (prop == "m_LocalRotation.z") qit->second.z() = std::atof(value.c_str());
                    else if (prop == "m_LocalRotation.w") qit->second.w() = std::atof(value.c_str());
                    dirtyNodes.insert(targetNode);
                }
                else if (startsWith(prop, "m_LocalEulerAnglesHint."))
                {
                    // Set the corresponding Euler angle on the stored quaternion
                    float ex = 0, ey = 0, ez = 0;
                    osg::Quat q(tit->second.rotation.x(), tit->second.rotation.y(),
                                tit->second.rotation.z(), tit->second.rotation.w());
                    // No easy reverse from quaternion; only apply when no quaternion override is present
                    // and the prefab uses Euler hints in place of a quaternion.
                    if (prop == "m_LocalEulerAnglesHint.x") ex = std::atof(value.c_str()) * (float)osg::PI / 180.0f;
                    else if (prop == "m_LocalEulerAnglesHint.y") ey = std::atof(value.c_str()) * (float)osg::PI / 180.0f;
                    else if (prop == "m_LocalEulerAnglesHint.z") ez = std::atof(value.c_str()) * (float)osg::PI / 180.0f;
                    osg::Quat qx(ex, osg::X_AXIS), qy(ey, osg::Y_AXIS), qz(ez, osg::Z_AXIS);
                    osg::Quat qe = qz * qx * qy;  // Unity ZXY order approximation
                    tit->second.rotation = osg::Vec4(qe.x(), qe.y(), qe.z(), qe.w());
                    dirtyNodes.insert(targetNode);
                }
                else if (startsWith(prop, "m_Materials"))
                {
                    const Value* objRef = m.find("objectReference");
                    if (!objRef) continue;
                    osg::ref_ptr<osg::StateSet> mat = materialForRef(*objRef);
                    if (!mat.valid()) continue;
                    size_t lb = prop.find('['), rb = prop.find(']');
                    int index = (lb != std::string::npos && rb != std::string::npos && rb > lb) ?
                        std::atoi(prop.substr(lb + 1, rb - lb - 1).c_str()) : 0;
                    std::map<osg::Node*, std::vector<osg::ref_ptr<osg::Geometry> > >::iterator git =
                        _nodeGeoms.find(targetNode);
                    if (git != _nodeGeoms.end())
                    {
                        if (index >= 0 && index < (int)git->second.size())
                            git->second[index]->setStateSet(mat.get());
                    }
                    else
                    {
                        NodeGeomCollector collector; targetNode->accept(collector);
                        if (index >= 0 && index < (int)collector.geometries.size())
                            collector.geometries[index]->setStateSet(mat.get());
                    }
                }
            }
        }
        for (std::map<osg::Node*, osg::Vec4>::iterator it = quatOverrides.begin();
             it != quatOverrides.end(); ++it)
        {
            std::map<osg::Node*, TransformInfo>::iterator tit = _transforms.find(it->first);
            if (tit != _transforms.end()) tit->second.rotation = it->second;
        }
        for (std::set<osg::Node*>::iterator it = dirtyNodes.begin(); it != dirtyNodes.end(); ++it)
            updateTransform(*it);
    }

    osg::ref_ptr<osg::Node> SceneBuilder::buildPrefab(const AssetEntry& entry)
    {
        const DocSet& docs = docsFor(entry.guid, entry);
        std::vector<const Document*> roots;
        for (size_t i = 0; i < docs.docs.size(); ++i)
            if (isRootDoc(docs.docs[i])) roots.push_back(&docs.docs[i]);
        if (roots.empty()) return NULL;
        std::sort(roots.begin(), roots.end(), [&](const Document* a, const Document* b)
        { return rootOrder(*a) < rootOrder(*b); });
        return buildRootDocument(entry.guid, *roots[0], NULL);
    }

    osg::ref_ptr<osg::Node> SceneBuilder::buildScene(const AssetEntry& entry)
    {
        const DocSet& docs = docsFor(entry.guid, entry);
        osg::ref_ptr<osg::Group> root = new osg::Group;
        root->setName(getBaseName(entry.pathname));
        std::vector<const Document*> roots;
        for (size_t i = 0; i < docs.docs.size(); ++i)
            if (isRootDoc(docs.docs[i])) roots.push_back(&docs.docs[i]);
        std::sort(roots.begin(), roots.end(), [&](const Document* a, const Document* b)
        { return rootOrder(*a) < rootOrder(*b); });
        if (roots.empty()) warn("no root Transform/PrefabInstance in scene: " + entry.pathname);
        for (size_t i = 0; i < roots.size(); ++i)
        {
            osg::ref_ptr<osg::Node> child = buildRootDocument(entry.guid, *roots[i], NULL);
            if (child.valid()) root->addChild(child.get());
        }
        return root;
    }

    osg::ref_ptr<osg::Node> SceneBuilder::build(const AssetEntry& target, std::string& error)
    {
        std::string ext = getExt(target.pathname);
        if (ext == "unity") return buildScene(target);
        if (ext == "prefab") return buildPrefab(target);
        if (ext == "mat")
        {
            osg::ref_ptr<osg::StateSet> ss = materialForGuid(target.guid);
            if (!ss.valid()) { error = "failed to build material: " + target.pathname; return NULL; }
            osg::ref_ptr<osg::Geometry> geom = makeSphereMesh();
            if (geom.valid()) geom->setStateSet(ss.get());
            osg::ref_ptr<osg::Geode> geode = new osg::Geode;
            geode->setName(getBaseName(target.pathname));
            if (geom.valid()) geode->addDrawable(geom.get());
            return geode;
        }
        error = "unsupported Unity asset type: " + target.pathname;
        return NULL;
    }
}

    osg::ref_ptr<osg::Node> loadUnityFile(const std::string& file, const LoadOptions& options,
                                          std::string& error)
    {
        error.clear();
        std::string ext = getExt(file);
        AssetStore store;
        const AssetEntry* target = NULL;
        if (ext == "unitypackage")
        {
            if (!store.loadPackage(file, error)) return NULL;
            if (!options.asset.empty())
                target = store.findBestMatch(options.asset);
            else
            {
                std::vector<const AssetEntry*> scenes = store.findByExtension("unity");
                std::vector<const AssetEntry*> prefabs = store.findByExtension("prefab");
                if (!scenes.empty()) target = scenes.front();
                else if (!prefabs.empty()) target = prefabs.front();
                else if (!store.entries().empty()) target = &store.entries().begin()->second;
            }
            if (!target)
            {
                error = "no matching scene/prefab in unitypackage" +
                        (options.asset.empty() ? std::string() : ": " + options.asset);
                return NULL;
            }
        }
        else
        {
            AssetEntry* selected = NULL;
            if (!store.loadProject(file, options.projectRoot, selected, error)) return NULL;
            target = selected;
            if (!options.asset.empty())
            {
                const AssetEntry* matched = store.findBestMatch(options.asset);
                if (matched) target = matched;
            }
            if (!target)
            {
                error = "failed to resolve Unity asset: " + file;
                return NULL;
            }
        }

        if (options.debug)
            OSG_NOTICE << "[UnityReader] loading " << target->pathname
                       << " (guid=" << target->guid << ", assets="
                       << store.entries().size() << ")" << std::endl;
        SceneBuilder builder(store, options);
        osg::ref_ptr<osg::Node> result = builder.build(*target, error);
        if (result.valid())
        {
            result->setName(getBaseName(target->pathname));
            result->setUserValue("unity_asset_guid", target->guid);
        }
        return result;
    }
}
}
