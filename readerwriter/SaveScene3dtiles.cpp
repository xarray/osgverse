#include "SaveScene3dtiles.h"
#include "SaveSceneGLTF.h"
#include "Utilities.h"
#include <modeling/GaussianGeometry.h>
#include <osg/Version>
#include <osg/Geometry>
#include <osg/TriangleIndexFunctor>
#include <osg/ValueObject>
#include <osg/MatrixTransform>
#include <osg/PagedLOD>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>
#include <osgDB/FileUtils>
#include <osgDB/FileNameUtils>
#include <osgUtil/Simplifier>
#include <set>
#include <sstream>
#include <fstream>
#include <functional>
#include <memory>
#include <cstring>
#include <cmath>
#include <ghc/filesystem.hpp>
#include "3rdparty/picojson.h"

namespace osgVerse
{
    namespace TileUtils
    {
        static std::string jsonEscape(const std::string& value)
        {
            std::string out;
            for (size_t i = 0; i < value.size(); ++i)
            {
                const unsigned char c = (unsigned char)value[i];
                switch (c)
                {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if (c < 0x20)
                    {
                        static const char* hex = "0123456789abcdef";
                        out += "\\u00"; out += hex[c >> 4]; out += hex[c & 0x0f];
                    }
                    else out += (char)c;
                    break;
                }
            }
            return out;
        }

        struct ValueToJsonVisitor : public osg::ValueObject::GetValueVisitor
        {
            std::string value;
            virtual void apply(bool v) { value = v ? "true" : "false"; }
            virtual void apply(char v) { value = std::to_string((int)v); }
            virtual void apply(unsigned char v) { value = std::to_string((unsigned int)v); }
            virtual void apply(short v) { value = std::to_string((int)v); }
            virtual void apply(unsigned short v) { value = std::to_string((unsigned int)v); }
            virtual void apply(int v) { value = std::to_string(v); }
            virtual void apply(unsigned int v) { value = std::to_string(v); }
            virtual void apply(float v) { std::ostringstream oss; oss << v; value = oss.str(); }
            virtual void apply(double v) { std::ostringstream oss; oss << v; value = oss.str(); }
            virtual void apply(const std::string& v) { value = "\"" + jsonEscape(v) + "\""; }
            virtual void apply(const osg::Vec2f& v)
            { std::ostringstream oss; oss << "[" << v.x() << "," << v.y() << "]"; value = oss.str(); }
            virtual void apply(const osg::Vec3f& v)
            { std::ostringstream oss; oss << "[" << v.x() << "," << v.y() << "," << v.z() << "]"; value = oss.str(); }
            virtual void apply(const osg::Vec4f& v)
            { std::ostringstream oss; oss << "[" << v.x() << "," << v.y() << "," << v.z() << ","
                                         << v.w() << "]"; value = oss.str(); }
            virtual void apply(const osg::Vec2d& v)
            { std::ostringstream oss; oss << "[" << v.x() << "," << v.y() << "]"; value = oss.str(); }
            virtual void apply(const osg::Vec3d& v)
            { std::ostringstream oss; oss << "[" << v.x() << "," << v.y() << "," << v.z() << "]"; value = oss.str(); }
            virtual void apply(const osg::Vec4d& v)
            { std::ostringstream oss; oss << "[" << v.x() << "," << v.y() << "," << v.z() << ","
                                         << v.w() << "]"; value = oss.str(); }
        };

        static bool isJsonObjectText(const std::string& text)
        {
            if (text.empty() || text[0] != '{') return false;
            picojson::value parsed; std::string error = picojson::parse(parsed, text);
            return error.empty() && parsed.is<picojson::object>();
        }

        /* {"key": value, ...} from ValueObject user values of the geometry and its
           nearest ancestors; used when no pre-serialized metadata is available. */
        static std::string userValuesJson(osg::Object* owner, const std::vector<osg::Node*>& nodes)
        {
            std::string out; std::set<std::string> keys;
            for (int pass = 0; pass < (int)nodes.size() + 1; ++pass)
            {
                osg::Object* object = (pass == 0) ? owner : nodes[nodes.size() - pass];
                osg::UserDataContainer* udc = object ? object->getUserDataContainer() : NULL;
                if (!udc) continue;
                for (unsigned int i = 0; i < udc->getNumUserObjects(); ++i)
                {
                    osg::Object* item = udc->getUserObject(i);
#if OSG_VERSION_GREATER_THAN(3, 5, 9)
                    osg::ValueObject* valueObject = item ? item->asValueObject() : NULL;
#else
                    osg::ValueObject* valueObject = dynamic_cast<osg::ValueObject*>(item);
#endif
                    const std::string& key = item ? item->getName() : std::string();
                    if (!valueObject || key.empty()) continue;
                    if (key == "PipelineMask" || key == "PipelineFlags" ||
                        key == "SharingMask" || key == "SharingFlags" || keys.count(key)) continue;

                    ValueToJsonVisitor visitor; valueObject->get(visitor);
                    if (visitor.value.empty()) continue;
                    if (!out.empty()) out += ",";
                    out += "\"" + jsonEscape(key) + "\":" + visitor.value;
                    keys.insert(key);
                }
            }
            return out.empty() ? std::string("{}") : ("{" + out + "}");
        }

        /* Collect all geometries under a subtree, baking transforms. Each tile
           Drawable stays independent (one geometry per source object) and keeps
           its user data / metadata JSON so b3dm batch tables can be written. */
        struct TileGeometryCollector : public osg::NodeVisitor
        {
            TileGeometryCollector(const std::string& metadataKey)
                : osg::NodeVisitor(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN),
                  _metadataKey(metadataKey)
            {}

            void apply(osg::Group& node) override
            { _nodes.push_back(&node); traverse(node); _nodes.pop_back(); }

            void apply(osg::Geode& node) override
            {
                _nodes.push_back(&node);
#if OSG_VERSION_GREATER_THAN(3, 3, 0)
                traverse(node);
#else
                for (unsigned int i = 0; i < node.getNumDrawables(); ++i)
                {
                    osg::Geometry* geom = dynamic_cast<osg::Geometry*>(node.getDrawable(i));
                    if (geom) processGeometry(*geom);
                }
#endif
                _nodes.pop_back();
            }

            void apply(osg::MatrixTransform& mt) override
            {
                _nodes.push_back(&mt);
                _matrixStack.push_back(mt.getMatrix() * getCurrentMatrix());
                traverse(mt);
                _matrixStack.pop_back();
                _nodes.pop_back();
            }

#if OSG_VERSION_GREATER_THAN(3, 3, 0)
            void apply(osg::Geometry& geom) override { processGeometry(geom); }
#endif

            void processGeometry(osg::Geometry& geom)
            {
                if (dynamic_cast<osgVerse::GaussianGeometry*>(&geom)) return;  // not a glTF mesh
                osg::Vec3Array* srcV = dynamic_cast<osg::Vec3Array*>(geom.getVertexArray());
                if (!srcV || srcV->empty()) return;  // keep batch ids aligned with the GLB nodes

                osg::ref_ptr<osg::Geometry> cloned =
                    osg::clone(&geom, osg::CopyOp::DEEP_COPY_ARRAYS | osg::CopyOp::DEEP_COPY_PRIMITIVES);
                if (_matrixStack.size() > 0)
                {
                    const osg::Matrix& m = _matrixStack.back();
                    osg::Vec3Array* va = dynamic_cast<osg::Vec3Array*>(cloned->getVertexArray());
                    if (va)
                    {
                        osg::Vec3Array* nv = new osg::Vec3Array(va->size());
                        for (size_t i = 0; i < va->size(); ++i) (*nv)[i] = (*va)[i] * m;
                        cloned->setVertexArray(nv);
                    }
                    osg::Vec3Array* na = dynamic_cast<osg::Vec3Array*>(cloned->getNormalArray());
                    if (na)
                    {
                        osg::Vec3Array* nn = new osg::Vec3Array(na->size());
                        for (size_t i = 0; i < na->size(); ++i)
                            (*nn)[i] = osg::Matrix::transform3x3((*na)[i], m);
                        cloned->setNormalArray(nn, osg::Array::BIND_PER_VERTEX);
                    }
                }

                // Keep the source user data (shallow copy) so BatchId and the
                // MetadataJSON user value reach the GLB writer
                osg::DefaultUserDataContainer* dudc =
                    dynamic_cast<osg::DefaultUserDataContainer*>(geom.getUserDataContainer());
                if (dudc)
                    cloned->setUserDataContainer(
                        new osg::DefaultUserDataContainer(*dudc, osg::CopyOp::SHALLOW_COPY));

                if (!_metadataKey.empty()) metadata.push_back(metadataOf(geom));
                geometries.push_back(cloned);  // keep ownership (ref_ptr)
            }

            std::string metadataOf(osg::Geometry& geom)
            {
                std::string text;
                if (geom.getUserValue(_metadataKey, text) && isJsonObjectText(text)) return text;
                for (int i = (int)_nodes.size() - 1; i >= 0; --i)
                {
                    if (_nodes[i]->getUserValue(_metadataKey, text) && isJsonObjectText(text))
                        return text;
                }
                for (int i = (int)_nodes.size() - 1; i >= 0; --i)
                {   // glTF extras arrive as descriptions on the node
                    osg::Node* node = _nodes[i];
                    for (unsigned int d = 0; d < node->getNumDescriptions(); ++d)
                        if (isJsonObjectText(node->getDescription(d))) return node->getDescription(d);
                }
                return userValuesJson(&geom, _nodes);
            }

            osg::Matrix getCurrentMatrix() const
            { return _matrixStack.empty() ? osg::Matrix::identity() : _matrixStack.back(); }

            std::vector<osg::ref_ptr<osg::Geometry>> geometries;
            std::vector<std::string> metadata;  // one JSON object per geometry, same order
            std::vector<osg::Matrix> _matrixStack;

        protected:
            std::vector<osg::Node*> _nodes;
            std::string _metadataKey;
        };

        /* Build an ENU -> ECEF 4x4 transform (column-major array as required by 3D Tiles). */
        static std::vector<double> enuToEcefColumnMajor(double lonDeg, double latDeg, double heightM)
        {
            const double deg2rad = 3.14159265358979323846 / 180.0;
            const double a = 6378137.0, e2 = 6.6943799901413165e-3;
            double lon = lonDeg * deg2rad, lat = latDeg * deg2rad;
            double sl = sin(lon), cl = cos(lon), sf = sin(lat), cf = cos(lat);
            double n = a / sqrt(1.0 - e2 * sf * sf);
            std::vector<double> m(16);
            // column 0: east;  column 1: north;  column 2: up;  column 3: translation (ECEF)
            m[0] = -sl;      m[1] = cl;      m[2] = 0.0;    m[3] = 0.0;
            m[4] = -sf * cl; m[5] = -sf * sl; m[6] = cf;    m[7] = 0.0;
            m[8] = cf * cl;  m[9] = cf * sl;  m[10] = sf;   m[11] = 0.0;
            m[12] = (n + heightM) * cf * cl;
            m[13] = (n + heightM) * cf * sl;
            m[14] = (n * (1.0 - e2) + heightM) * sf;
            m[15] = 1.0;
            return m;
        }

        /* Wrap a GLB stream into a b3dm binary. An empty feature table falls back to
           BATCH_LENGTH 0 (no per-feature data), an empty batch table is omitted. */
        static void wrapGlbAsB3dm(const std::string& glb, const std::string& featureJson,
                                  const std::string& batchJson, std::string& b3dm)
        {
            std::string featJson = featureJson.empty() ? std::string("{\"BATCH_LENGTH\":0}")
                                                       : featureJson;
            std::string batchTable = batchJson;
            while (featJson.size() % 8 != 0) featJson += " ";
            if (!batchTable.empty()) while (batchTable.size() % 8 != 0) batchTable += " ";
            size_t total = 28 + featJson.size() + batchTable.size() + glb.size();

            b3dm.resize(total, 0);
            unsigned char* h = (unsigned char*)&b3dm[0];
            memcpy(h, "b3dm", 4);
            unsigned int version = 1, len = (unsigned int)total;
            unsigned int fJsonLen = (unsigned int)featJson.size(), fBinLen = 0;
            unsigned int bJsonLen = (unsigned int)batchTable.size(), bBinLen = 0;
            memcpy(h + 4, &version, 4); memcpy(h + 8, &len, 4);
            memcpy(h + 12, &fJsonLen, 4); memcpy(h + 16, &fBinLen, 4);
            memcpy(h + 20, &bJsonLen, 4); memcpy(h + 24, &bBinLen, 4);
            memcpy(h + 28, featJson.data(), featJson.size());
            if (!batchTable.empty())
                memcpy(h + 28 + featJson.size(), batchTable.data(), batchTable.size());
            memcpy(h + 28 + featJson.size() + batchTable.size(), glb.data(), glb.size());
        }

        /* {"<name>": [{}, {}, ...]} - one entry per tile Drawable (batch id order). */
        static std::string buildBatchTable(const std::vector<std::string>& entries,
                                           const std::string& name)
        {
            if (entries.empty()) return std::string();
            std::string out = "{\"" + jsonEscape(name) + "\":[";
            for (size_t i = 0; i < entries.size(); ++i)
            {
                if (i > 0) out += ",";
                out += entries[i].empty() ? std::string("{}") : entries[i];
            }
            out += "]}";
            return out;
        }

        static std::string makeFeatureTable(int batchLength)
        { return "{\"BATCH_LENGTH\":" + std::to_string(batchLength) + "}"; }

        static float getExtentOfBox(const osg::BoundingBox& b)
        {
            return std::max(std::max(b.xMax() - b.xMin(), b.yMax() - b.yMin()),
                            b.zMax() - b.zMin());
        }

        /* Bounding-sphere radius of an axis-aligned box (matches the 3D Tiles
           reader's box -> sphere conversion). GE must be proportional to this
           radius, otherwise the refinement threshold varies per level. */
        static float getRadiusOfBox(const osg::BoundingBox& b)
        {
            osg::Vec3 h((b.xMax() - b.xMin()) * 0.5f, (b.yMax() - b.yMin()) * 0.5f,
                        (b.zMax() - b.zMin()) * 0.5f);
            return h.length();
        }

        struct TriangleCollector
        {
            std::vector<unsigned int> triangles;
            void operator()(unsigned int i0, unsigned int i1, unsigned int i2)
            { triangles.push_back(i0); triangles.push_back(i1); triangles.push_back(i2); }
        };

        /* Compute area-weighted smooth per-vertex normals from the triangles of a
           geometry; vertices touched only by degenerate faces fall back to the
           normal of their first non-degenerate face. BIM sources often carry no
           normals at all, which renders as flat white/gray under any lighting. */
        static void ensureNormals(osg::Geometry* geom)
        {
            osg::Vec3Array* va = dynamic_cast<osg::Vec3Array*>(geom->getVertexArray());
            if (!va || va->empty()) return;
            osg::Vec3Array* na = dynamic_cast<osg::Vec3Array*>(geom->getNormalArray());
            if (na && na->size() == va->size())
            {   // Some BIM sources emit a constant placeholder normal for every vertex;
                // that is as useless as having none, so recompute in that case.
                bool constant = true;
                for (size_t i = 1; i < na->size(); ++i)
                    if ((*na)[i] != (*na)[0]) { constant = false; break; }
                if (!constant) return;  // valid normals already exist
            }

            osg::TriangleIndexFunctor<TriangleCollector> functor;
            for (unsigned int p = 0; p < geom->getNumPrimitiveSets(); ++p)
                geom->getPrimitiveSet(p)->accept(functor);
            const std::vector<unsigned int>& tris = functor.triangles;

            osg::ref_ptr<osg::Vec3Array> normals = new osg::Vec3Array(va->size());
            std::vector<char> pending(va->size(), 1);
            for (size_t t = 0; t + 2 < tris.size(); t += 3)
            {
                unsigned int i0 = tris[t], i1 = tris[t + 1], i2 = tris[t + 2];
                if (i0 >= va->size() || i1 >= va->size() || i2 >= va->size()) continue;
                osg::Vec3 weighted = ((*va)[i1] - (*va)[i0]) ^ ((*va)[i2] - (*va)[i0]);
                if (weighted.length2() < 1e-24f) continue;   // degenerate triangle
                (*normals)[i0] += weighted; (*normals)[i1] += weighted;
                (*normals)[i2] += weighted;
                pending[i0] = pending[i1] = pending[i2] = 0;
            }
            for (size_t t = 0; t + 2 < tris.size(); t += 3)  // fallback for pending vertices
            {
                unsigned int i[3] = { tris[t], tris[t + 1], tris[t + 2] };
                if (i[0] >= va->size() || i[1] >= va->size() || i[2] >= va->size()) continue;
                osg::Vec3 face = ((*va)[i[1]] - (*va)[i[0]]) ^ ((*va)[i[2]] - (*va)[i[0]]);
                if (face.length2() < 1e-24f) continue;
                face.normalize();
                for (int k = 0; k < 3; ++k)
                    if (pending[i[k]]) { (*normals)[i[k]] += face; }
            }
            for (size_t v = 0; v < normals->size(); ++v)
            {
                if ((*normals)[v].length2() > 1e-24f) (*normals)[v].normalize();
                else (*normals)[v].set(0.f, 0.f, 1.f);
            }
            geom->setNormalArray(normals.get(), osg::Array::BIND_PER_VERTEX);
        }

        /* BIM tiles consist of hundreds of tiny independent objects. One drawable per
           object costs one draw call each, which collapses the frame rate of a full
           building view. Merge them into a single Geometry, keeping a per-vertex float
           batch id (written as _BATCHID) so the batch table stays addressable.
           The subset parameter selects geometries of one StateSet, so each material
           keeps its own merged drawable (textures can not be combined into one). */
        static osg::Geometry* mergeTileGeometries(
            const std::vector<osg::ref_ptr<osg::Geometry>>& geoms,
            const std::vector<size_t>& subset, osg::StateSet* ss)
        {
            std::vector<float> batchIds;
            osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array;
            osg::ref_ptr<osg::Vec3Array> normals = new osg::Vec3Array;
            osg::ref_ptr<osg::Vec4Array> colors = new osg::Vec4Array;
            osg::ref_ptr<osg::Vec2Array> texcoords = new osg::Vec2Array;
            osg::ref_ptr<osg::DrawElementsUInt> indices = new osg::DrawElementsUInt(GL_TRIANGLES);
            bool anyNormal = false, anyColor = false, anyTexcoord = false;

            for (size_t k = 0; k < subset.size(); ++k)
            {
                osg::Geometry* geom = geoms[subset[k]].get();
                osg::Vec3Array* va = dynamic_cast<osg::Vec3Array*>(geom->getVertexArray());
                if (!va || va->empty()) continue;
                osg::Vec3Array* na = dynamic_cast<osg::Vec3Array*>(geom->getNormalArray());
                osg::Vec4Array* ca = dynamic_cast<osg::Vec4Array*>(geom->getColorArray());
                osg::Vec2Array* ta = dynamic_cast<osg::Vec2Array*>(geom->getTexCoordArray(0));
                bool hasN = (na && na->size() == va->size());
                bool hasC = (ca && ca->size() == va->size());
                bool hasT = (ta && ta->size() == va->size());
                anyNormal = anyNormal || hasN; anyColor = anyColor || hasC;
                anyTexcoord = anyTexcoord || hasT;

                unsigned int base = (unsigned int)vertices->size();
                for (size_t v = 0; v < va->size(); ++v)
                {
                    vertices->push_back((*va)[v]);
                    normals->push_back(hasN ? (*na)[v] : osg::Vec3(0.f, 0.f, 1.f));
                    colors->push_back(hasC ? (*ca)[v] : osg::Vec4(1.f, 1.f, 1.f, 1.f));
                    texcoords->push_back(hasT ? (*ta)[v] : osg::Vec2(0.f, 0.f));
                    batchIds.push_back((float)subset[k]);  // keep the global batch id
                }
                for (unsigned int p = 0; p < geom->getNumPrimitiveSets(); ++p)
                {
                    osg::TriangleIndexFunctor<TriangleCollector> f;
                    geom->getPrimitiveSet(p)->accept(f);
                    for (size_t i = 0; i < f.triangles.size(); ++i)
                        indices->push_back(base + f.triangles[i]);
                }
            }
            if (vertices->empty() || indices->empty()) return NULL;

            osg::ref_ptr<osg::Geometry> merged = new osg::Geometry;
            merged->setName("MergedTileBatches");
            if (ss) merged->setStateSet(ss);  // keep the material/textures of this group
            merged->setVertexArray(vertices.get());
            if (anyNormal) merged->setNormalArray(normals.get(), osg::Array::BIND_PER_VERTEX);
            if (anyColor) merged->setColorArray(colors.get(), osg::Array::BIND_PER_VERTEX);
            if (anyTexcoord) merged->setTexCoordArray(0, texcoords.get());
            merged->addPrimitiveSet(indices.get());
            merged->setUseVertexBufferObjects(true);
            merged->setUseDisplayList(false);
            osg::FloatArray* ids = new osg::FloatArray(batchIds.begin(), batchIds.end());
            ids->setName("BatchIds");
            merged->getOrCreateUserDataContainer()->addUserObject(ids);
            return merged.release();
        }

        /* Compute a URI for fullPath relative to outputDir (forward slashes; "../" when
           the tile file lies outside the tileset dir). Returns fullPath if impossible. */
        static std::string makeRelativeUri(const std::string& fullPath, const std::string& outputDir)
        {
            std::string fp = fullPath, od = outputDir;
            for (size_t i = 0; i < fp.size(); ++i) if (fp[i] == '\\') fp[i] = '/';
            for (size_t i = 0; i < od.size(); ++i) if (od[i] == '\\') od[i] = '/';
            while (od.size() > 1 && od[od.size() - 1] == '/') od.erase(od.size() - 1);
            if (fp.size() > od.size() && fp.compare(0, od.size(), od) == 0 &&
                (od == "/" || fp[od.size()] == '/'))
                return fp.substr(od.size() + 1);

            // Split and drop the common prefix, emitting "../" for remaining output dirs
            std::vector<std::string> pv, dv;
            std::string tok;
            std::istringstream ips(fp), ido(od);
            while (std::getline(ips, tok, '/')) pv.push_back(tok);
            while (std::getline(ido, tok, '/')) dv.push_back(tok);
            if (pv.empty() || dv.empty() || pv[0] != dv[0]) return fp;  // different roots
            size_t common = 0;
            while (common < pv.size() && common < dv.size() && pv[common] == dv[common]) common++;
            std::string result;
            for (size_t i = common; i < dv.size(); ++i) result += "../";
            for (size_t i = common; i < pv.size(); ++i)
            { result += pv[i]; if (i + 1 < pv.size()) result += "/"; }
            return result.empty() ? fullPath : result;
        }

        /* Top-grid root of a tile name: "Tile_+001_+000_L1_0" and
           "Tile_+001_+000_LOD0" both map to "Tile_+001_+000". */
        static std::string topGridRootName(const std::string& tileName)
        {
            for (size_t i = 0; i + 2 < tileName.size(); ++i)
            {
                if (tileName[i] != '_' || tileName[i + 1] != 'L') continue;
                if (isdigit((unsigned char)tileName[i + 2])) return tileName.substr(0, i);
                if (i + 4 < tileName.size() && tileName[i + 2] == 'O' &&
                    tileName[i + 3] == 'D' && isdigit((unsigned char)tileName[i + 4]))
                    return tileName.substr(0, i);
            }
            return tileName;
        }

        /* Write one tile's inline content as a b3dm file; returns the content URI or "". */
        static std::string writeB3dmContent(osg::Node* content, const std::string& tilePath,
                                            const std::string& outputDir,
                                            const SaveScene3dtiles::Parameters& params,
                                            const std::string& batchJson, int batchLength)
        {
            std::string tileName = osgDB::getNameLessExtension(osgDB::getSimpleFileName(tilePath));
            std::string uriName = tileName + ".b3dm";
            std::string b3dmDir = outputDir;
            if (params.tileSubdirectories)
            {
                // Top grid cell is the only directory level: every LOD tile of that
                // cell is written directly inside it.
                std::string rootName = topGridRootName(tileName);
                b3dmDir = osgDB::concatPaths(outputDir, rootName);
                if (!osgVerse::makeDirectoryUtf8(b3dmDir))
                    OSG_WARN << "[Save3dtiles] Cannot create " << b3dmDir << std::endl;
                uriName = rootName + "/" + uriName;
            }
            std::string b3dmPath = osgDB::concatPaths(b3dmDir, tileName + ".b3dm");

            if (params.maxTrianglesPerContent > 0 && params.simplifyContentRatio > 0.f &&
                params.simplifyContentRatio < 1.f)
            {
                osgUtil::Simplifier simplifier(params.simplifyContentRatio);
                content->accept(simplifier);
            }

            std::ostringstream glbStream(std::ios::out | std::ios::binary);
            bool ok = osgVerse::saveGltf2(*content, glbStream, outputDir,
                                          "IncludeFile", true, false /* keep Z-up coords */);
            if (!ok)
            { OSG_WARN << "[Save3dtiles] GLB export failed for " << tilePath << std::endl; return ""; }

            std::string glb = glbStream.str();
            std::string b3dm;
            wrapGlbAsB3dm(glb, (batchLength >= 0) ? makeFeatureTable(batchLength) : std::string(),
                          batchJson, b3dm);
            ghc::filesystem::ofstream out(ghc::filesystem::path(b3dmPath), std::ios::out | std::ios::binary);
            if (!out) { OSG_WARN << "[Save3dtiles] Cannot write " << b3dmPath << std::endl; return ""; }
            out.write(&b3dm[0], b3dm.size()); out.close();
            return uriName;
        }
    }
}

namespace osgVerse
{
    struct TileInfo
    {
        std::string contentUri;              // content URI relative to the tileset dir ("" if none)
        osg::BoundingBox box;                // local bounding box of this tile's own content
        std::vector<TileInfo*> children;
        float geometricError;
        TileInfo() : geometricError(0.f) {}
        ~TileInfo() { for (size_t i = 0; i < children.size(); ++i) delete children[i]; }
    };

    /* Recursively process a PagedLOD pyramid: stream every tile file, write b3dm
       contents immediately and keep only boxes / URIs in the tileset tree. */
    static TileInfo* processTileFile(const std::string& relPath, const std::string& baseDir,
                                     const std::string& outputDir,
                                     const SaveScene3dtiles::Parameters& params)
    {
        std::string fullPath = osgDB::concatPaths(baseDir, relPath);
        if (!osgDB::fileExists(fullPath))
        { OSG_WARN << "[Save3dtiles] Missing tile file: " << fullPath << std::endl; return NULL; }
        osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(fullPath);
        if (!node.valid()) return NULL;

        TileInfo* info = new TileInfo;
        osg::ref_ptr<osg::Geode> content = new osg::Geode;
        std::string batchJson; int batchLength = -1;
        if (params.format == SaveScene3dtiles::B3DM_CONTENT)
        {
            TileUtils::TileGeometryCollector collector(
                params.writeBatchTable ? params.metadataUserValue : std::string());
            node->accept(collector);
            for (size_t i = 0; i < collector.geometries.size(); ++i)
            {
                if (params.generateNormals)
                    TileUtils::ensureNormals(collector.geometries[i].get());
                if (params.writeBatchTable)
                    collector.geometries[i]->setUserValue("BatchId", (int)i);
                if (!params.mergeBatches) content->addDrawable(collector.geometries[i]);
            }
            if (params.mergeBatches)
            {
                // One merged drawable per StateSet, so textures survive the merge
                std::map<osg::StateSet*, std::vector<size_t>> materialGroups;
                for (size_t i = 0; i < collector.geometries.size(); ++i)
                    materialGroups[collector.geometries[i]->getStateSet()].push_back(i);
                for (std::map<osg::StateSet*, std::vector<size_t>>::iterator it = materialGroups.begin();
                     it != materialGroups.end(); ++it)
                {
                    osg::Geometry* merged = TileUtils::mergeTileGeometries(
                        collector.geometries, it->second, it->first);
                    if (merged) content->addDrawable(merged);
                    else for (size_t k = 0; k < it->second.size(); ++k)
                        content->addDrawable(collector.geometries[it->second[k]]);
                }
            }
            if (params.writeBatchTable)
            {
                batchLength = (int)collector.geometries.size();
                batchJson = TileUtils::buildBatchTable(collector.metadata, params.batchTableName);
                OSG_INFO << "[Save3dtiles] " << relPath << ": " << batchLength
                         << " batch entries written" << std::endl;
            }
        }
        else
        {   // OSGB content: reference the original file, no geometry conversion
            info->contentUri = TileUtils::makeRelativeUri(fullPath, outputDir);
            const osg::BoundingSphere& bs = node->getBound();
            if (bs.valid())
                info->box.expandBy(osg::BoundingBox(
                    bs.center() - osg::Vec3(bs.radius(), bs.radius(), bs.radius()),
                    bs.center() + osg::Vec3(bs.radius(), bs.radius(), bs.radius())));
        }

        if (params.format == SaveScene3dtiles::B3DM_CONTENT &&
            content->getNumDrawables() > 0)
        {
            info->contentUri = TileUtils::writeB3dmContent(content.get(), relPath, outputDir, params,
                                                           batchJson, batchLength);
            // Compute the bound defensively, drawable by drawable
            osg::BoundingSphere bs;
            for (unsigned int d = 0; d < content->getNumDrawables(); ++d)
            {
                osg::Geometry* geom = dynamic_cast<osg::Geometry*>(content->getDrawable(d));
                if (!geom) continue;
                osg::Vec3Array* va = dynamic_cast<osg::Vec3Array*>(geom->getVertexArray());
                if (!va || va->empty()) continue;
                osg::BoundingBox bb;
                for (size_t v = 0; v < va->size(); ++v) bb.expandBy((*va)[v]);
                if (bb.valid()) bs.expandBy(bb);
            }
            if (bs.valid())
                info->box.expandBy(osg::BoundingBox(
                    bs.center() - osg::Vec3(bs.radius(), bs.radius(), bs.radius()),
                    bs.center() + osg::Vec3(bs.radius(), bs.radius(), bs.radius())));
        }
        else if (params.format == SaveScene3dtiles::B3DM_CONTENT)
        {
            // Gaussian-only or empty tile: fall back to the node bound (inline content)
            const osg::BoundingSphere& bs = node->getBound();
            if (bs.valid())
                info->box.expandBy(osg::BoundingBox(
                    bs.center() - osg::Vec3(bs.radius(), bs.radius(), bs.radius()),
                    bs.center() + osg::Vec3(bs.radius(), bs.radius(), bs.radius())));
        }

        osg::PagedLOD* plod = dynamic_cast<osg::PagedLOD*>(node.get());
        if (plod)
        {
            for (unsigned int i = 0; i < plod->getNumFileNames(); ++i)
            {
                std::string fileName = plod->getFileName(i);
                if (fileName.empty() || i == 0) continue;
                TileInfo* child = processTileFile(fileName, baseDir, outputDir, params);
                if (child) info->children.push_back(child);
            }
        }

        // Free the tile content before moving on (streaming)
        content = NULL;
        node = NULL;
        return info;
    }

    static void computeError(TileInfo* info, float geScale)
    {
        float maxChildGe = 0.f;
        for (size_t i = 0; i < info->children.size(); ++i)
        {
            computeError(info->children[i], geScale);
            info->box.expandBy(info->children[i]->box);  // parent covers its subtree
            maxChildGe = std::max(maxChildGe, info->children[i]->geometricError);
        }
        // GE must stay proportional to the tile's own size. Doubling maxChildGe at each
        // level made the root GE ~50x its radius, so the reader computed switchPixels <= 1
        // and refined the whole tree at any distance (endless paging / collapsing FPS).
        // With GE = geScale * extent and extent ~ 2*radius, switchPixels ~= SSE / geScale.
        float ownGe = geScale * TileUtils::getRadiusOfBox(info->box);
        info->geometricError = std::max(ownGe, maxChildGe);
    }

    static picojson::value encodeTileJson(const TileInfo* info,
                                          const SaveScene3dtiles::Parameters& params)
    {
        picojson::object obj;
        // Guard against NaN/Inf (picojson throws std::overflow_error for them)
        auto finiteOr = [](float v, float fallback)
        { return std::isfinite(v) ? v : fallback; };
        osg::BoundingBox box = info->box;
        if (!box.valid())
        { box.set(osg::Vec3(-1.f, -1.f, -1.f), osg::Vec3(1.f, 1.f, 1.f)); }
        osg::Vec3 c(finiteOr(box.center().x(), 0.f), finiteOr(box.center().y(), 0.f),
                    finiteOr(box.center().z(), 0.f));
        osg::Vec3 h(finiteOr((box.xMax() - box.xMin()) * 0.5f, 1.f),
                    finiteOr((box.yMax() - box.yMin()) * 0.5f, 1.f),
                    finiteOr((box.zMax() - box.zMin()) * 0.5f, 1.f));
        picojson::array bv(12);
        bv[0] = picojson::value((double)c.x()); bv[1] = picojson::value((double)c.y());
        bv[2] = picojson::value((double)c.z());
        bv[3] = picojson::value((double)h.x()); bv[4] = picojson::value(0.0); bv[5] = picojson::value(0.0);
        bv[6] = picojson::value(0.0); bv[7] = picojson::value((double)h.y()); bv[8] = picojson::value(0.0);
        bv[9] = picojson::value(0.0); bv[10] = picojson::value(0.0); bv[11] = picojson::value((double)h.z());
        picojson::object bvObj; bvObj["box"] = picojson::value(bv);
        obj["boundingVolume"] = picojson::value(bvObj);
        obj["geometricError"] = picojson::value((double)info->geometricError);
        if (!info->contentUri.empty())
        {
            picojson::object contentObj;
            contentObj["uri"] = picojson::value(info->contentUri);
            obj["content"] = picojson::value(contentObj);
        }

        picojson::array children;
        for (size_t i = 0; i < info->children.size(); ++i)
            children.push_back(encodeTileJson(info->children[i], params));
        if (!children.empty()) obj["children"] = picojson::value(children);
        return picojson::value(obj);
    }
}

namespace osgVerse
{
    SaveScene3dtiles::SaveScene3dtiles() : _numTiles(0) {}
    SaveScene3dtiles::~SaveScene3dtiles() {}

    bool SaveScene3dtiles::run(const std::string& rootTileFile, const std::string& outputDir)
    {
        std::vector<std::string> roots(1, rootTileFile);
        return run(roots, outputDir);
    }

    bool SaveScene3dtiles::run(const std::vector<std::string>& rootTileFiles,
                               const std::string& outputDir)
    {
        try
        {
        if (rootTileFiles.empty())
        { OSG_WARN << "[Save3dtiles] No root tile given" << std::endl; return false; }
        for (size_t i = 0; i < rootTileFiles.size(); ++i)
        {
            if (!osgDB::fileExists(rootTileFiles[i]))
            {
                OSG_WARN << "[Save3dtiles] Root tile not found: " << rootTileFiles[i]
                         << std::endl;
                return false;
            }
        }
        if (!outputDir.empty() && !osgVerse::makeDirectoryUtf8(outputDir))
        { OSG_WARN << "[Save3dtiles] Cannot create output dir " << outputDir << std::endl; return false; }
        _tilesetFileName = osgDB::concatPaths(outputDir, "tileset.json");

        // Process every root pyramid (streaming, one at a time)
        std::vector<std::unique_ptr<TileInfo>> rootInfos;
        for (size_t i = 0; i < rootTileFiles.size(); ++i)
        {
            std::string baseDir = osgDB::getFilePath(rootTileFiles[i]);
            rootInfos.push_back(std::unique_ptr<TileInfo>(processTileFile(
                osgDB::getSimpleFileName(rootTileFiles[i]), baseDir, outputDir, _params)));
            if (!rootInfos.back()) return false;
            computeError(rootInfos.back().get(), _params.geometricErrorScale);
        }

        _numTiles = 0;
        std::function<void(TileInfo*)> countTiles = [&](TileInfo* t)
        { _numTiles++; for (size_t i = 0; i < t->children.size(); ++i) countTiles(t->children[i]); };
        for (size_t i = 0; i < rootInfos.size(); ++i) countTiles(rootInfos[i].get());

        picojson::object asset;
        asset["version"] = picojson::value("1.0");
        asset["gltfUpAxis"] = picojson::value("Z");
        asset["generator"] = picojson::value("osgVerse::SaveScene3dtiles");
        picojson::object tilesetObj;
        tilesetObj["asset"] = picojson::value(asset);
        tilesetObj["refine"] = picojson::value("REPLACE");

        if (rootInfos.size() == 1)
        {
            tilesetObj["geometricError"] =
                picojson::value((double)(rootInfos[0]->geometricError));
            tilesetObj["root"] = encodeTileJson(rootInfos[0].get(), _params);
        }
        else
        {   // Virtual tileset root: covers all root pyramids, references them as children
            osg::BoundingBox rootBox;
            float maxRootGe = 0.f;
            for (size_t i = 0; i < rootInfos.size(); ++i)
            {
                rootBox.expandBy(rootInfos[i]->box);
                maxRootGe = std::max(maxRootGe, rootInfos[i]->geometricError);
            }
            TileInfo virtualRoot;
            virtualRoot.box = rootBox;
            virtualRoot.geometricError = maxRootGe;
            virtualRoot.children.resize(rootInfos.size());
            for (size_t i = 0; i < rootInfos.size(); ++i)
                virtualRoot.children[i] = rootInfos[i].get();
            tilesetObj["geometricError"] =
                picojson::value((double)(virtualRoot.geometricError));
            tilesetObj["root"] = encodeTileJson(&virtualRoot, _params);
            virtualRoot.children.clear();  // ownership stays with rootInfos
        }

        if (_params.hasOrigin)
        {
            std::vector<double> t = TileUtils::enuToEcefColumnMajor(
                _params.lonDeg, _params.latDeg, _params.heightM);
            picojson::array m(16);
            for (int i = 0; i < 16; ++i) m[i] = picojson::value(t[i]);
            tilesetObj["root"].get<picojson::object>()["transform"] = picojson::value(m);
        }

        ghc::filesystem::ofstream out(ghc::filesystem::path(_tilesetFileName), std::ios::out);
        if (!out) { OSG_WARN << "[Save3dtiles] Cannot write " << _tilesetFileName << std::endl; return false; }
        out << picojson::value(tilesetObj).serialize(); out.close();
        return true;
        }
        catch (const std::exception& e)
        {
            OSG_WARN << "[Save3dtiles] Exception [" << typeid(e).name() << "]: " << e.what()
                     << std::endl;
            return false;
        }
        catch (...)
        { OSG_WARN << "[Save3dtiles] Unknown exception" << std::endl; return false; }
    }
}
