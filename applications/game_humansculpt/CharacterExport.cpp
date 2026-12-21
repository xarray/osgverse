#include "CharacterExport.h"
#include "MhrAsset.h"
#include "ProjectState.h"
#include <osg/Geometry>
#include <osg/Geode>
#include <osg/Group>
#include <osg/Material>
#include <osg/Notify>
#include <osg/StateSet>
#include <osgDB/WriteFile>
#include <3rdparty/picojson.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <ghc/filesystem.hpp>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace humansculpt
{
    namespace
    {
        bool ensureParentDir(const std::string& file)
        {
            std::error_code ec;
            ghc::filesystem::path p(file);
            if (p.has_parent_path()) ghc::filesystem::create_directories(p.parent_path(), ec);
            return true;
        }

        picojson::array array3(float x, float y, float z)
        {
            picojson::array a;
            a.push_back(picojson::value((double)x));
            a.push_back(picojson::value((double)y));
            a.push_back(picojson::value((double)z));
            return a;
        }

        picojson::array array4(float x, float y, float z, float w)
        {
            picojson::array a = array3(x, y, z);
            a.push_back(picojson::value((double)w));
            return a;
        }

        void buildRenderBuffers(const MhrAsset& asset, const MhrMorphDeformer& deformer,
                                std::vector<float>& positions, std::vector<float>& normals,
                                std::vector<float>& uvs, std::vector<uint16_t>& joints,
                                std::vector<float>& weights)
        {
            const int rCount = asset.renderVertexCount;
            positions.resize((size_t)rCount * 3);
            normals.resize((size_t)rCount * 3);
            uvs.resize((size_t)rCount * 2);
            joints.resize((size_t)rCount * 4);
            weights.resize((size_t)rCount * 4);
            const std::vector<osg::Vec3>& posU = deformer.getDeformedUniquePositions();
            const std::vector<osg::Vec3>& nrmU = deformer.getDeformedUniqueNormals();
            for (int i = 0; i < rCount; ++i)
            {
                uint32_t bv = asset.baseIndices[(size_t)i];
                const osg::Vec3& p = posU[(size_t)bv];
                const osg::Vec3& n = nrmU[(size_t)bv];
                const osg::Vec2& uv = asset.uvs[(size_t)i];
                positions[(size_t)i * 3 + 0] = p.x();
                positions[(size_t)i * 3 + 1] = p.y();
                positions[(size_t)i * 3 + 2] = p.z();
                normals[(size_t)i * 3 + 0] = n.x();
                normals[(size_t)i * 3 + 1] = n.y();
                normals[(size_t)i * 3 + 2] = n.z();
                uvs[(size_t)i * 2 + 0] = uv.x();
                uvs[(size_t)i * 2 + 1] = uv.y();
                float w[4] = { 0.0f, 0.0f, 0.0f, 0.0f }, sum = 0.0f;
                for (int k = 0; k < 4; ++k)
                {
                    uint8_t id = asset.skinIndices[(size_t)bv * 4 + k];
                    joints[(size_t)i * 4 + k] = (uint16_t)id;
                    w[k] = asset.skinWeights[(size_t)bv * 4 + k] / 65535.0f;
                    sum += w[k];
                }
                if (sum <= 1e-8f) { w[0] = 1.0f; joints[(size_t)i * 4] = 0; sum = 1.0f; }
                for (int k = 0; k < 4; ++k) weights[(size_t)i * 4 + k] = w[k] / sum;
            }
        }

        bool writeObj(const std::string& objFile, const std::string& mtlName,
                      const MhrAsset& asset, const std::vector<float>& positions,
                      const std::vector<float>& normals, const std::vector<float>& uvs,
                      std::string* error)
        {
            ensureParentDir(objFile);
            std::ofstream out(objFile.c_str(), std::ios::out | std::ios::binary | std::ios::trunc);
            if (!out) { if (error) *error = "Cannot write " + objFile; return false; }
            out << "# Game_HumanSculpt MHR export (current deformed pose, Y-up metres)\n"
                << "mtllib " << mtlName << "\n"
                << "o MHR_Body\nusemtl MHR_Body_Material\n";
            out << std::fixed << std::setprecision(7);
            const int rCount = asset.renderVertexCount;
            for (int i = 0; i < rCount; ++i)
                out << "v " << positions[(size_t)i * 3] << " " << positions[(size_t)i * 3 + 1]
                    << " " << positions[(size_t)i * 3 + 2] << "\n";
            for (int i = 0; i < rCount; ++i)
                out << "vt " << uvs[(size_t)i * 2] << " " << uvs[(size_t)i * 2 + 1] << "\n";
            for (int i = 0; i < rCount; ++i)
                out << "vn " << normals[(size_t)i * 3] << " " << normals[(size_t)i * 3 + 1]
                    << " " << normals[(size_t)i * 3 + 2] << "\n";
            out << "s off\n";
            const size_t triCount = asset.indices.size() / 3;
            for (size_t t = 0; t < triCount; ++t)
            {
                unsigned int a = asset.indices[t * 3 + 0] + 1;
                unsigned int b = asset.indices[t * 3 + 1] + 1;
                unsigned int c = asset.indices[t * 3 + 2] + 1;
                out << "f " << a << "/" << a << "/" << a << " " << b << "/" << b << "/" << b
                    << " " << c << "/" << c << "/" << c << "\n";
            }
            if (!out.good()) { if (error) *error = "Failed writing " + objFile; return false; }
            return true;
        }

        bool writeMtl(const std::string& mtlFile, std::string* error)
        {
            ensureParentDir(mtlFile);
            std::ofstream out(mtlFile.c_str(), std::ios::out | std::ios::binary | std::ios::trunc);
            if (!out) { if (error) *error = "Cannot write " + mtlFile; return false; }
            out << "# Game_HumanSculpt MHR material\n"
                << "newmtl MHR_Body_Material\n"
                << "Ka 0.16 0.15 0.14\n"
                << "Kd 0.76 0.70 0.63\n"
                << "Ks 0.18 0.18 0.18\n"
                << "Ns 24.0\n"
                << "d 1.0\nillum 2\n";
            return out.good();
        }

        bool writeOsg(const std::string& file, const MhrAsset& asset,
                      const std::vector<float>& positions, const std::vector<float>& normals,
                      const std::vector<float>& uvs, std::string* error)
        {
            ensureParentDir(file);
            const int rCount = asset.renderVertexCount;
            osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array((unsigned int)rCount);
            osg::ref_ptr<osg::Vec3Array> na = new osg::Vec3Array((unsigned int)rCount);
            osg::ref_ptr<osg::Vec2Array> ta = new osg::Vec2Array((unsigned int)rCount);
            for (int i = 0; i < rCount; ++i)
            {
                (*va)[(size_t)i].set(positions[(size_t)i * 3], positions[(size_t)i * 3 + 1],
                                     positions[(size_t)i * 3 + 2]);
                (*na)[(size_t)i].set(normals[(size_t)i * 3], normals[(size_t)i * 3 + 1],
                                     normals[(size_t)i * 3 + 2]);
                (*ta)[(size_t)i].set(uvs[(size_t)i * 2], uvs[(size_t)i * 2 + 1]);
            }
            osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
            geom->setVertexArray(va.get());
            geom->setNormalArray(na.get(), osg::Array::BIND_PER_VERTEX);
            geom->setTexCoordArray(0, ta.get());
            osg::ref_ptr<osg::DrawElementsUInt> de =
                new osg::DrawElementsUInt(GL_TRIANGLES, (unsigned int)asset.indices.size());
            for (size_t i = 0; i < asset.indices.size(); ++i) (*de)[i] = asset.indices[i];
            geom->addPrimitiveSet(de.get());
            osg::ref_ptr<osg::Material> material = new osg::Material;
            material->setColorMode(osg::Material::OFF);
            material->setAmbient(osg::Material::FRONT_AND_BACK, osg::Vec4(0.16f, 0.16f, 0.16f, 1.0f));
            material->setDiffuse(osg::Material::FRONT_AND_BACK, osg::Vec4(0.76f, 0.70f, 0.63f, 1.0f));
            material->setSpecular(osg::Material::FRONT_AND_BACK, osg::Vec4(0.18f, 0.18f, 0.18f, 1.0f));
            material->setShininess(osg::Material::FRONT_AND_BACK, 24.0f);
            geom->getOrCreateStateSet()->setAttributeAndModes(material.get(), osg::StateAttribute::ON);
            osg::ref_ptr<osg::Geode> geode = new osg::Geode;
            geode->setName("MHR_Exported_Mesh");
            geode->addDrawable(geom.get());
            osg::ref_ptr<osg::Group> root = new osg::Group;
            root->setName("MHR_Exported_Character");
            root->addChild(geode.get());
            if (!osgDB::writeNodeFile(*root, file))
            {
                if (error) *error = "Failed writing " + file;
                return false;
            }
            return true;
        }

        int addBufferView(std::vector<unsigned char>& bin, picojson::array& views,
                          const void* data, size_t bytes, int target)
        {
            while (bin.size() & 3u) bin.push_back(0);
            size_t offset = bin.size();
            const unsigned char* src = (const unsigned char*)data;
            bin.insert(bin.end(), src, src + bytes);
            while (bin.size() & 3u) bin.push_back(0);
            picojson::object view;
            view["buffer"] = picojson::value(0.0);
            view["byteOffset"] = picojson::value((double)offset);
            view["byteLength"] = picojson::value((double)bytes);
            if (target > 0) view["target"] = picojson::value((double)target);
            views.push_back(picojson::value(view));
            return (int)views.size() - 1;
        }

        int addAccessor(picojson::array& accessors, int view, int componentType, int count,
                        const char* type, const picojson::array* minv = NULL,
                        const picojson::array* maxv = NULL)
        {
            picojson::object a;
            a["bufferView"] = picojson::value((double)view);
            a["componentType"] = picojson::value((double)componentType);
            a["count"] = picojson::value((double)count);
            a["type"] = picojson::value(type);
            if (minv) a["min"] = picojson::value(*minv);
            if (maxv) a["max"] = picojson::value(*maxv);
            accessors.push_back(picojson::value(a));
            return (int)accessors.size() - 1;
        }

        bool writeGlb(const std::string& file, const MhrAsset& asset,
                      const MhrMorphDeformer& deformer,
                      const std::vector<float>& positions, const std::vector<float>& normals,
                      const std::vector<float>& uvs, const std::vector<uint16_t>& joints,
                      const std::vector<float>& weights, std::string* error)
        {
            ensureParentDir(file);
            std::vector<unsigned char> bin;
            picojson::array bufferViews, accessors;
            const int rCount = asset.renderVertexCount;
            const int triCount = asset.indexCount / 3;

            picojson::array minPos, maxPos;
            float mn[3] = { 1e30f, 1e30f, 1e30f }, mx[3] = { -1e30f, -1e30f, -1e30f };
            for (int i = 0; i < rCount; ++i)
                for (int k = 0; k < 3; ++k)
                {
                    float v = positions[(size_t)i * 3 + k];
                    mn[k] = std::min(mn[k], v); mx[k] = std::max(mx[k], v);
                }
            minPos = array3(mn[0], mn[1], mn[2]); maxPos = array3(mx[0], mx[1], mx[2]);
            const int bvPos = addBufferView(bin, bufferViews, positions.data(),
                                            positions.size() * sizeof(float), 34962);
            const int bvNrm = addBufferView(bin, bufferViews, normals.data(),
                                            normals.size() * sizeof(float), 34962);
            const int bvUv = addBufferView(bin, bufferViews, uvs.data(),
                                           uvs.size() * sizeof(float), 34962);
            const int bvJoints = addBufferView(bin, bufferViews, joints.data(),
                                               joints.size() * sizeof(uint16_t), 34962);
            const int bvWeights = addBufferView(bin, bufferViews, weights.data(),
                                                weights.size() * sizeof(float), 34962);
            const int bvIndices = addBufferView(bin, bufferViews, asset.indices.data(),
                                                asset.indices.size() * sizeof(uint32_t), 34963);

            const int accPos = addAccessor(accessors, bvPos, 5126, rCount, "VEC3", &minPos, &maxPos);
            const int accNrm = addAccessor(accessors, bvNrm, 5126, rCount, "VEC3");
            const int accUv = addAccessor(accessors, bvUv, 5126, rCount, "VEC2");
            const int accJoints = addAccessor(accessors, bvJoints, 5123, rCount, "VEC4");
            const int accWeights = addAccessor(accessors, bvWeights, 5126, rCount, "VEC4");
            const int accIndices = addAccessor(accessors, bvIndices, 5125, triCount * 3, "SCALAR");

            const std::vector<osgVerse::PlayerAnimation::JointBinding>& restJoints =
                deformer.getRestJointBindings();
            const std::vector<osg::Matrix>& invBind = deformer.getInverseBindPoses();
            const int jointCount = (int)restJoints.size();
            std::vector<float> ibm((size_t)jointCount * 16, 0.0f);
            for (int j = 0; j < jointCount; ++j)
            {
                // glTF column-major MAT4 = rows of the OSG row-vector matrix.
                for (int r = 0; r < 4; ++r)
                    for (int c = 0; c < 4; ++c)
                        ibm[(size_t)j * 16 + (size_t)r * 4 + (size_t)c] =
                            (float)((j < (int)invBind.size()) ? invBind[(size_t)j](r, c)
                                                              : ((r == c) ? 1.0 : 0.0));
            }
            const int bvIbm = addBufferView(bin, bufferViews, ibm.data(),
                                            ibm.size() * sizeof(float), 0);
            const int accIbm = addAccessor(accessors, bvIbm, 5126, jointCount, "MAT4");

            picojson::array nodes;
            for (int j = 0; j < jointCount; ++j)
            {
                picojson::object n;
                n["name"] = picojson::value(restJoints[(size_t)j].name);
                const osg::Vec3& t = restJoints[(size_t)j].translation;
                const osg::Quat& q = restJoints[(size_t)j].rotation;
                const osg::Vec3& s = restJoints[(size_t)j].scale;
                n["translation"] = picojson::value(array3(t.x(), t.y(), t.z()));
                picojson::array rot;
                rot.push_back(picojson::value((double)q.x()));
                rot.push_back(picojson::value((double)q.y()));
                rot.push_back(picojson::value((double)q.z()));
                rot.push_back(picojson::value((double)q.w()));
                n["rotation"] = picojson::value(rot);
                n["scale"] = picojson::value(array3(s.x(), s.y(), s.z()));
                picojson::array children;
                for (int k = 0; k < jointCount; ++k)
                    if (restJoints[(size_t)k].parent == j)
                        children.push_back(picojson::value((double)k));
                if (!children.empty()) n["children"] = picojson::value(children);
                nodes.push_back(picojson::value(n));
            }
            picojson::object meshNode;
            meshNode["name"] = picojson::value("MHR_Mesh");
            meshNode["mesh"] = picojson::value(0.0);
            meshNode["skin"] = picojson::value(0.0);
            const int meshNodeIndex = (int)nodes.size();
            nodes.push_back(picojson::value(meshNode));

            picojson::array sceneNodes;
            for (int j = 0; j < jointCount; ++j)
                if (restJoints[(size_t)j].parent < 0)
                    sceneNodes.push_back(picojson::value((double)j));
            sceneNodes.push_back(picojson::value((double)meshNodeIndex));

            picojson::object primitive, attrs;
            attrs["POSITION"] = picojson::value((double)accPos);
            attrs["NORMAL"] = picojson::value((double)accNrm);
            attrs["TEXCOORD_0"] = picojson::value((double)accUv);
            attrs["JOINTS_0"] = picojson::value((double)accJoints);
            attrs["WEIGHTS_0"] = picojson::value((double)accWeights);
            primitive["attributes"] = picojson::value(attrs);
            primitive["indices"] = picojson::value((double)accIndices);
            primitive["material"] = picojson::value(0.0);
            primitive["mode"] = picojson::value(4.0);
            picojson::array primitives; primitives.push_back(picojson::value(primitive));
            picojson::object meshDef;
            meshDef["name"] = picojson::value("MHR_Body");
            meshDef["primitives"] = picojson::value(primitives);
            picojson::array meshes; meshes.push_back(picojson::value(meshDef));

            picojson::object mat, pbr;
            pbr["baseColorFactor"] = picojson::value(array4(0.76f, 0.70f, 0.63f, 1.0f));
            pbr["metallicFactor"] = picojson::value(0.0);
            pbr["roughnessFactor"] = picojson::value(0.6);
            mat["name"] = picojson::value("MHR_Body_Material");
            mat["pbrMetallicRoughness"] = picojson::value(pbr);
            mat["doubleSided"] = picojson::value(true);
            picojson::array materials; materials.push_back(picojson::value(mat));

            picojson::object skin;
            picojson::array skinJoints;
            for (int j = 0; j < jointCount; ++j) skinJoints.push_back(picojson::value((double)j));
            skin["name"] = picojson::value("MHR_Skeleton");
            skin["joints"] = picojson::value(skinJoints);
            skin["inverseBindMatrices"] = picojson::value((double)accIbm);
            if (jointCount > 0) skin["skeleton"] = picojson::value(0.0);
            picojson::array skins; skins.push_back(picojson::value(skin));

            picojson::object scene;
            scene["nodes"] = picojson::value(sceneNodes);
            picojson::array scenes; scenes.push_back(picojson::value(scene));

            picojson::object assetObj;
            assetObj["version"] = picojson::value("2.0");
            assetObj["generator"] = picojson::value("Game_HumanSculpt");

            picojson::object buffer;
            buffer["byteLength"] = picojson::value((double)bin.size());
            picojson::array buffers; buffers.push_back(picojson::value(buffer));

            picojson::object root;
            root["asset"] = picojson::value(assetObj);
            root["scene"] = picojson::value(0.0);
            root["scenes"] = picojson::value(scenes);
            root["nodes"] = picojson::value(nodes);
            root["meshes"] = picojson::value(meshes);
            root["materials"] = picojson::value(materials);
            root["skins"] = picojson::value(skins);
            root["accessors"] = picojson::value(accessors);
            root["bufferViews"] = picojson::value(bufferViews);
            root["buffers"] = picojson::value(buffers);

            std::string jsonText = picojson::value(root).serialize();
            size_t jsonLen = jsonText.size();
            while (jsonLen & 3u) { jsonText.push_back(' '); ++jsonLen; }
            size_t binLen = bin.size();
            while (binLen & 3u) { bin.push_back(0); ++binLen; }
            uint32_t totalLength = (uint32_t)(12 + 8 + jsonLen + 8 + binLen);

            std::ofstream out(file.c_str(), std::ios::out | std::ios::binary | std::ios::trunc);
            if (!out) { if (error) *error = "Cannot write " + file; return false; }
            auto writeU32 = [&](uint32_t v)
            {
                unsigned char b[4] = { (unsigned char)(v & 0xFF), (unsigned char)((v >> 8) & 0xFF),
                                       (unsigned char)((v >> 16) & 0xFF), (unsigned char)((v >> 24) & 0xFF) };
                out.write((const char*)b, 4);
            };
            writeU32(0x46546C67u); // glTF
            writeU32(2u);
            writeU32(totalLength);
            writeU32((uint32_t)jsonLen); writeU32(0x4E4F534Au);
            out.write(jsonText.data(), (std::streamsize)jsonLen);
            writeU32((uint32_t)binLen); writeU32(0x004E4942u);
            out.write((const char*)bin.data(), (std::streamsize)binLen);
            if (!out.good()) { if (error) *error = "Failed writing " + file; return false; }
            return true;
        }
    }

    bool exportCharacter(const std::string& prefix, const std::vector<std::string>& formats,
                         const MhrAsset& asset, const MhrMorphDeformer& deformer,
                         const ProjectState& state, std::string* error)
    {
        std::vector<float> positions, normals, uvs, weights;
        std::vector<uint16_t> joints;
        buildRenderBuffers(asset, deformer, positions, normals, uvs, joints, weights);
        bool ok = true;
        for (size_t i = 0; i < formats.size(); ++i)
        {
            std::string fmt = formats[i];
            for (size_t c = 0; c < fmt.size(); ++c)
                fmt[c] = (char)std::tolower((unsigned char)fmt[c]);
            if (fmt == "glb")
                ok = writeGlb(prefix + ".glb", asset, deformer, positions, normals, uvs,
                              joints, weights, error) && ok;
            else if (fmt == "obj")
            {
                bool a = writeObj(prefix + ".obj", "MHR_Body.mtl", asset, positions, normals, uvs, error);
                bool b = writeMtl(prefix + ".mtl", error);
                ok = ok && a && b;
            }
            else if (fmt == "osgb" || fmt == "osgt")
                ok = writeOsg(prefix + "." + fmt, asset, positions, normals, uvs, error) && ok;
            else if (fmt == "project")
                ok = saveProjectState(prefix + ".project.json", state, error) && ok;
            else OSG_WARN << "[HumanSculpt] Unknown export format '" << formats[i] << "'" << std::endl;
        }
        return ok;
    }
}
