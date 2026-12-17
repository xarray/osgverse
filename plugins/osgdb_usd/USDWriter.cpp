#include "USDWriter.h"
#include <osg/Array>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Material>
#include <osg/Math>
#include <osg/Matrixd>
#include <osg/MatrixTransform>
#include <osg/PrimitiveSet>
#include <osg/StateSet>
#include <osg/StateAttribute>
#include <osgDB/FileNameUtils>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <nanousd/nanousdapi.h>

namespace osgVerse
{
    namespace
    {
        static std::string sanitizeName(const std::string& in, const std::string& fallback)
        {
            std::string out;
            out.reserve(in.size());
            for (size_t i = 0; i < in.size(); ++i)
            {
                unsigned char c = (unsigned char)in[i];
                if (std::isalnum(c) || c == '_') out.push_back((char)c);
                else out.push_back('_');
            }
            if (out.empty()) out = fallback;
            if (std::isdigit((unsigned char)out[0])) out = "_" + out;
            return out;
        }

        static std::string uniqueName(const std::string& base, const std::string& fallback,
                                      std::set<std::string>& used)
        {
            std::string name = sanitizeName(base, fallback);
            if (used.find(name) == used.end()) { used.insert(name); return name; }
            for (int i = 2; ; ++i)
            {
                std::string cand = name + "_" + std::to_string(i);
                if (used.find(cand) == used.end()) { used.insert(cand); return cand; }
            }
        }

        static bool isIdentityMatrix(const osg::Matrixd& m)
        {
            const double* p = m.ptr();
            static const double identity[16] = {
                1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1
            };
            for (int i = 0; i < 16; ++i)
                if (std::fabs(p[i] - identity[i]) > 1e-12) return false;
            return true;
        }

        static void createAttr(NanousdPrim prim, const char* name, const char* typeName)
        { nanousd_create_attrib(prim, name, typeName); }

        static void writeVec3Attr(NanousdPrim prim, const char* name, const char* typeName,
                                  const osg::Vec3& v)
        {
            float data[3] = { v[0], v[1], v[2] };
            createAttr(prim, name, typeName);
            nanousd_set_attribv3f(prim, name, data);
        }

        static void writeFloatAttr(NanousdPrim prim, const char* name, float value)
        {
            createAttr(prim, name, "float");
            nanousd_set_attribf(prim, name, value);
        }

        static void writeTransformOps(NanousdPrim prim, const osg::Matrixd& matrix)
        {
            if (isIdentityMatrix(matrix)) return;
            createAttr(prim, "xformOp:transform", "matrix4d");
            nanousd_set_attribm4d(prim, "xformOp:transform", matrix.ptr());
            createAttr(prim, "xformOpOrder", "token[]");
            const char* order[1] = { "xformOp:transform" };
            nanousd_set_attribarraytokens(prim, "xformOpOrder", order, 1);
        }

        static bool getVec3ArrayData(const osg::Array* array, std::vector<float>& out)
        {
            out.clear();
            if (!array) return false;
            if (const osg::Vec3Array* a = dynamic_cast<const osg::Vec3Array*>(array))
            {
                out.reserve(a->size() * 3);
                for (size_t i = 0; i < a->size(); ++i)
                {
                    out.push_back((*a)[i][0]);
                    out.push_back((*a)[i][1]);
                    out.push_back((*a)[i][2]);
                }
                return !out.empty();
            }
            if (const osg::Vec3dArray* a = dynamic_cast<const osg::Vec3dArray*>(array))
            {
                out.reserve(a->size() * 3);
                for (size_t i = 0; i < a->size(); ++i)
                {
                    out.push_back((float)(*a)[i][0]);
                    out.push_back((float)(*a)[i][1]);
                    out.push_back((float)(*a)[i][2]);
                }
                return !out.empty();
            }
            return false;
        }

        static bool getVec4ArrayData(const osg::Array* array, std::vector<float>& out)
        {
            out.clear();
            if (!array) return false;
            if (const osg::Vec4Array* a = dynamic_cast<const osg::Vec4Array*>(array))
            {
                out.reserve(a->size() * 4);
                for (size_t i = 0; i < a->size(); ++i)
                {
                    out.push_back((*a)[i][0]);
                    out.push_back((*a)[i][1]);
                    out.push_back((*a)[i][2]);
                    out.push_back((*a)[i][3]);
                }
                return !out.empty();
            }
            return false;
        }

        static void addFace(std::vector<int>& counts, std::vector<int>& indices,
                            const std::vector<int>& values, size_t offset, size_t n)
        {
            if (n < 3 || offset + n > values.size()) return;
            counts.push_back((int)n);
            for (size_t i = 0; i < n; ++i) indices.push_back(values[offset + i]);
        }

        static void appendPrimitive(const osg::PrimitiveSet& ps, int nverts,
                                    std::vector<int>& counts, std::vector<int>& indices)
        {
            unsigned int n = ps.getNumIndices();
            if (n == 0) return;
            std::vector<int> vals(n);
            for (unsigned int i = 0; i < n; ++i)
            {
                unsigned int v = ps.index(i);
                vals[i] = (v < (unsigned int)nverts) ? (int)v : 0;
            }
            GLenum mode = ps.getMode();
            if (mode == GL_TRIANGLES)
            {
                for (size_t i = 0; i + 2 < vals.size(); i += 3)
                    addFace(counts, indices, vals, i, 3);
            }
            else if (mode == GL_TRIANGLE_STRIP)
            {
                for (size_t i = 0; i + 2 < vals.size(); ++i)
                {
                    std::vector<int> tri;
                    if ((i & 1) == 0)
                    { tri.push_back(vals[i]); tri.push_back(vals[i + 1]); tri.push_back(vals[i + 2]); }
                    else
                    { tri.push_back(vals[i + 1]); tri.push_back(vals[i]); tri.push_back(vals[i + 2]); }
                    addFace(counts, indices, tri, 0, 3);
                }
            }
            else if (mode == GL_TRIANGLE_FAN)
            {
                for (size_t i = 1; i + 1 < vals.size(); ++i)
                {
                    std::vector<int> tri;
                    tri.push_back(vals[0]); tri.push_back(vals[i]); tri.push_back(vals[i + 1]);
                    addFace(counts, indices, tri, 0, 3);
                }
            }
            else if (mode == GL_QUADS)
            {
                for (size_t i = 0; i + 3 < vals.size(); i += 4)
                    addFace(counts, indices, vals, i, 4);
            }
            else if (mode == GL_QUAD_STRIP)
            {
                for (size_t i = 0; i + 3 < vals.size(); i += 2)
                {
                    std::vector<int> quad;
                    quad.push_back(vals[i]); quad.push_back(vals[i + 1]);
                    quad.push_back(vals[i + 3]); quad.push_back(vals[i + 2]);
                    addFace(counts, indices, quad, 0, 4);
                }
            }
            else if (mode == GL_POLYGON)
                addFace(counts, indices, vals, 0, vals.size());
        }

        static std::string lowerString(std::string s)
        {
            std::transform(s.begin(), s.end(), s.begin(), (int(*)(int))std::tolower);
            return s;
        }

        class StageWriter
        {
        public:
            StageWriter() : _stage(nanousd_create()), _materialCount(0)
            {
                if (!_stage) return;
                nanousd_set_stage_metadatad(_stage, "metersPerUnit", 1.0);
                nanousd_set_stage_metadata_token(_stage, "upAxis", "Z");
                nanousd_set_stage_metadata_token(_stage, "defaultPrim", "World");
                NanousdPrim world = nanousd_define_prim(_stage, "/World", "Xform");
                if (world) nanousd_freeprim(world);
                NanousdPrim looks = nanousd_define_prim(_stage, "/World/Looks", "Scope");
                if (looks) nanousd_freeprim(looks);
            }

            ~StageWriter()
            {
                if (_stage) nanousd_close(_stage);
            }

            bool isValid() const { return _stage != NULL && nanousd_isvalid(_stage) != 0; }
            NanousdStage stage() const { return _stage; }

            void writeScene(const osg::Node& node)
            {
                std::set<std::string> used;
                std::string rootName = node.getName();
                if (rootName.empty()) rootName = "Root";
                writeNode(node, "/World", rootName, used, NULL);
            }

        protected:
            void writeNode(const osg::Node& node, const std::string& parentPath,
                           const std::string& suggestedName, std::set<std::string>& used,
                           const osg::StateSet* inheritedState)
            {
                if (!_stage) return;
                std::string path = parentPath + "/" +
                    uniqueName(suggestedName, "Node", used);
                NanousdPrim prim = nanousd_define_prim(_stage, path.c_str(), "Xform");
                if (!prim) return;

                const osg::MatrixTransform* mt =
                    dynamic_cast<const osg::MatrixTransform*>(&node);
                if (mt) writeTransformOps(prim, osg::Matrixd(mt->getMatrix()));

                const osg::StateSet* nodeState = node.getStateSet();
                if (!nodeState) nodeState = inheritedState;

                const osg::Geode* geode = node.asGeode();
                if (geode)
                {
                    std::set<std::string> meshNames;
                    for (unsigned int i = 0; i < geode->getNumDrawables(); ++i)
                    {
                        const osg::Geometry* geom = geode->getDrawable(i) ?
                            geode->getDrawable(i)->asGeometry() : NULL;
                        if (!geom) continue;
                        std::string base = geode->getDrawable(i)->getName();
                        if (base.empty()) base = "Mesh_" + std::to_string(i);
                        std::string meshName = uniqueName(base, "Mesh", meshNames);
                        const osg::StateSet* ss = geom->getStateSet();
                        if (!ss) ss = nodeState;
                        writeGeometry(*geom, path, meshName, ss);
                    }
                }

                const osg::Group* group = node.asGroup();
                if (group)
                {
                    for (unsigned int i = 0; i < group->getNumChildren(); ++i)
                    {
                        const osg::Node* child = group->getChild(i);
                        if (!child) continue;
                        std::string childName = child->getName();
                        if (childName.empty()) childName = "Node_" + std::to_string(i);
                        writeNode(*child, path, childName, used, nodeState);
                    }
                }
                nanousd_freeprim(prim);
            }

            void writeGeometry(const osg::Geometry& geom, const std::string& parentPath,
                               const std::string& meshName, const osg::StateSet* ss)
            {
                std::vector<float> positions;
                if (!getVec3ArrayData(geom.getVertexArray(), positions)) return;
                int nverts = (int)(positions.size() / 3);
                if (nverts <= 0) return;

                std::vector<int> counts, indices;
                for (unsigned int i = 0; i < geom.getNumPrimitiveSets(); ++i)
                    appendPrimitive(*geom.getPrimitiveSet(i), nverts, counts, indices);
                if (counts.empty() || indices.empty()) return;

                std::string path = parentPath + "/" + meshName;
                NanousdPrim mesh = nanousd_define_prim(_stage, path.c_str(), "Mesh");
                if (!mesh) return;

                createAttr(mesh, "points", "point3f[]");
                nanousd_set_attribarrayv3f(mesh, "points", &positions[0], nverts);
                createAttr(mesh, "faceVertexCounts", "int[]");
                nanousd_set_attribarrayi(mesh, "faceVertexCounts", &counts[0],
                                         (int)counts.size());
                createAttr(mesh, "faceVertexIndices", "int[]");
                nanousd_set_attribarrayi(mesh, "faceVertexIndices", &indices[0],
                                         (int)indices.size());

                std::vector<float> normals;
                osg::Geometry::AttributeBinding nrmBinding = geom.getNormalBinding();
                if ((nrmBinding == osg::Geometry::BIND_PER_VERTEX ||
                     nrmBinding == osg::Geometry::BIND_OVERALL) &&
                    getVec3ArrayData(geom.getNormalArray(), normals))
                {
                    int nrmCount = (int)(normals.size() / 3);
                    if (nrmCount == nverts)
                    {
                        createAttr(mesh, "normals", "normal3f[]");
                        nanousd_set_attribarrayv3f(mesh, "normals", &normals[0], nverts);
                    }
                    else if (nrmCount == 1)
                    {
                        std::vector<float> expanded((size_t)nverts * 3);
                        for (int i = 0; i < nverts; ++i)
                        {
                            expanded[i * 3] = normals[0];
                            expanded[i * 3 + 1] = normals[1];
                            expanded[i * 3 + 2] = normals[2];
                        }
                        createAttr(mesh, "normals", "normal3f[]");
                        nanousd_set_attribarrayv3f(mesh, "normals", &expanded[0], nverts);
                    }
                }

                // Vertex colors -> primvars:displayColor when present.
                std::vector<float> colors;
                if (geom.getColorBinding() == osg::Geometry::BIND_PER_VERTEX &&
                    getVec4ArrayData(geom.getColorArray(), colors) &&
                    (int)(colors.size() / 4) == nverts)
                {
                    std::vector<float> rgb((size_t)nverts * 3);
                    for (int i = 0; i < nverts; ++i)
                    {
                        rgb[i * 3] = colors[i * 4];
                        rgb[i * 3 + 1] = colors[i * 4 + 1];
                        rgb[i * 3 + 2] = colors[i * 4 + 2];
                    }
                    createAttr(mesh, "primvars:displayColor", "color3f[]");
                    nanousd_set_attribarrayv3f(mesh, "primvars:displayColor", &rgb[0], nverts);
                }

                if (ss)
                {
                    const osg::Material* mtl =
                        dynamic_cast<const osg::Material*>(ss->getAttribute(osg::StateAttribute::MATERIAL));
                    bool hasTexture = ss->getTextureAttribute(0, osg::StateAttribute::TEXTURE) != NULL;
                    if (mtl || hasTexture)
                    {
                        std::string matPath = getMaterialPath(ss, mtl, hasTexture);
                        if (!matPath.empty())
                        {
                            nanousd_apply_api(mesh, "MaterialBindingAPI");
                            if (nanousd_create_rel(mesh, "material:binding"))
                            {
                                const char* target = matPath.c_str();
                                nanousd_set_reltargets(mesh, "material:binding", &target, 1);
                            }
                        }
                    }
                }
                nanousd_freeprim(mesh);
            }

            std::string getMaterialPath(const osg::StateSet* ss, const osg::Material* mtl,
                                        bool hasTexture)
            {
                if (!ss) return std::string();
                std::map<const osg::StateSet*, std::string>::iterator it =
                    _materialPaths.find(ss);
                if (it != _materialPaths.end()) return it->second;

                std::string matPath = "/World/Looks/Material_" +
                    std::to_string(_materialCount++);
                NanousdPrim mat = nanousd_define_prim(_stage, matPath.c_str(), "Material");
                if (!mat) return std::string();
                std::string shaderPath = matPath + "/Surface";
                NanousdPrim shader = nanousd_define_prim(_stage, shaderPath.c_str(), "Shader");
                if (!shader) { nanousd_freeprim(mat); return std::string(); }

                createAttr(shader, "info:id", "token");
                nanousd_set_attrib_token(shader, "info:id", "UsdPreviewSurface");

                osg::Vec4 diffuse(0.8f, 0.8f, 0.8f, 1.0f);
                osg::Vec4 emission(0.0f, 0.0f, 0.0f, 1.0f);
                float shininess = 32.0f;
                if (mtl)
                {
                    diffuse = mtl->getDiffuse(osg::Material::FRONT);
                    emission = mtl->getEmission(osg::Material::FRONT);
                    shininess = mtl->getShininess(osg::Material::FRONT);
                }
                float roughness = 1.0f - std::sqrt(
                    osg::clampBetween(shininess, 0.0f, 128.0f) / 128.0f);
                roughness = osg::clampBetween(roughness, 0.0f, 1.0f);

                writeVec3Attr(shader, "inputs:diffuseColor", "color3f",
                              osg::Vec3(diffuse[0], diffuse[1], diffuse[2]));
                writeVec3Attr(shader, "inputs:emissiveColor", "color3f",
                              osg::Vec3(emission[0], emission[1], emission[2]));
                writeFloatAttr(shader, "inputs:metallic", 0.0f);
                writeFloatAttr(shader, "inputs:roughness", roughness);
                writeFloatAttr(shader, "inputs:opacity",
                               osg::clampBetween(diffuse[3], 0.0f, 1.0f));
                writeFloatAttr(shader, "inputs:ior", 1.5f);

                (void)hasTexture;  // texture connections are reserved for a later extension
                nanousd_freeprim(shader);
                nanousd_freeprim(mat);
                _materialPaths[ss] = matPath;
                return matPath;
            }

            NanousdStage _stage;
            int _materialCount;
            std::map<const osg::StateSet*, std::string> _materialPaths;
        };
    }

    bool saveUSD(const osg::Node& node, const std::string& file, const osgDB::Options* options)
    {
        StageWriter writer;
        if (!writer.isValid()) return false;
        writer.writeScene(node);

        std::string ext = lowerString(osgDB::getFileExtension(file));
        int ok = 0;
        if (ext == "usdc") ok = nanousd_write_usdc(writer.stage(), file.c_str());
        else if (ext == "usdz") ok = nanousd_write_usdz(writer.stage(), file.c_str());
        else if (ext == "usda") ok = nanousd_write_usda(writer.stage(), file.c_str());
        else
        {
            std::string mode = lowerString(options ? options->getPluginStringData("Mode") : "");
            bool binary = (mode == "binary" || mode == "usdc" || mode == "crate");
            ok = binary ? nanousd_write_usdc(writer.stage(), file.c_str())
                        : nanousd_write_usda(writer.stage(), file.c_str());
        }
        return ok != 0;
    }

    bool saveUSD(std::ostream& out, const osg::Node& node, const std::string& file,
                 const osgDB::Options* options)
    {
        std::string ext = lowerString(osgDB::getFileExtension(file));
        std::string mode = lowerString(options ? options->getPluginStringData("Mode") : "");
        if (ext == "usdc" || ext == "usdz" || mode == "binary" || mode == "usdc" ||
            mode == "crate")
            return false;

        StageWriter writer;
        if (!writer.isValid()) return false;
        writer.writeScene(node);
        const char* usda = nanousd_write_usda_string(writer.stage());
        if (!usda) return false;
        out << usda;
        nanousd_free_string(usda);
        return out.good();
    }
}
