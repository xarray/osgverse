#include "MhrAsset.h"
#include <animation/BlendShapeAnimation.h>
#include <osg/Geometry>
#include <osg/Material>
#include <osg/StateSet>
#include <osg/Timer>
#include <osg/Vec4ub>
#include <osgDB/FileNameUtils>
#include <osgDB/Options>
#include <osg/Version>
#include <readerwriter/Utilities.h>
#include <3rdparty/picojson.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>
#if defined(_M_AVX2) || defined(__AVX2__)
#include <immintrin.h>
#endif

namespace humansculpt
{
    namespace
    {
        struct View
        {
            const unsigned char* data;
            size_t size;
            bool get(size_t offset, size_t bytes, const unsigned char*& ptr) const
            {
                if (offset > size || bytes > size - offset) return false;
                ptr = data + offset; return true;
            }
        };

        const picojson::object* objectOf(const picojson::object& parent, const char* key)
        {
            picojson::object::const_iterator it = parent.find(key);
            if (it == parent.end() || !it->second.is<picojson::object>()) return NULL;
            return &it->second.get<picojson::object>();
        }

        bool numberOf(const picojson::object& parent, const char* key, double& value)
        {
            picojson::object::const_iterator it = parent.find(key);
            if (it == parent.end() || !it->second.is<double>()) return false;
            value = it->second.get<double>(); return true;
        }

        const picojson::array* arrayOf(const picojson::object& parent, const char* key)
        {
            picojson::object::const_iterator it = parent.find(key);
            if (it == parent.end() || !it->second.is<picojson::array>()) return NULL;
            return &it->second.get<picojson::array>();
        }

        bool readArray(const picojson::object& arrays, const char* name,
                       const unsigned char* payload, size_t payloadSize,
                       const unsigned char*& ptr, size_t& bytes)
        {
            const picojson::object* entry = objectOf(arrays, name);
            double offset = 0, size = 0;
            if (!entry || !numberOf(*entry, "offset", offset) || !numberOf(*entry, "bytes", size))
                return false;
            if (offset < 0 || size < 0 || offset + size > payloadSize) return false;
            ptr = payload + (size_t)offset; bytes = (size_t)size; return true;
        }

        inline uint16_t readU16(const unsigned char* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
        inline int16_t readI16(const unsigned char* p) { return (int16_t)readU16(p); }
        inline uint32_t readU32(const unsigned char* p)
        { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
        inline float readF32(const unsigned char* p)
        { float v; std::memcpy(&v, p, 4); return v; }

        osg::Matrix localRestMatrix(const osg::Quat& q, const osg::Vec3& t)
        {
            // Match PlayerAnimation::JointBinding::toMatrix(): scale * rotate * translate
            return osg::Matrix::rotate(q) * osg::Matrix::translate(t);
        }

        void accumulateShape(float* dst, const int16_t* src, size_t count, float scale)
        {
#if defined(_M_AVX2) || defined(__AVX2__)
            const __m256 vscale = _mm256_set1_ps(scale);
            size_t k = 0;
            for (; k + 16 <= count; k += 16)
            {
                __m128i s0 = _mm_loadu_si128((const __m128i*)(src + k));
                __m256 f0 = _mm256_cvtepi32_ps(_mm256_cvtepi16_epi32(s0));
                __m256 d0 = _mm256_loadu_ps(dst + k);
                _mm256_storeu_ps(dst + k, _mm256_fmadd_ps(f0, vscale, d0));
                __m128i s1 = _mm_loadu_si128((const __m128i*)(src + k + 8));
                __m256 f1 = _mm256_cvtepi32_ps(_mm256_cvtepi16_epi32(s1));
                __m256 d1 = _mm256_loadu_ps(dst + k + 8);
                _mm256_storeu_ps(dst + k + 8, _mm256_fmadd_ps(f1, vscale, d1));
            }
            for (; k < count; ++k) dst[k] += (float)src[k] * scale;
#else
            for (size_t k = 0; k < count; ++k) dst[k] += (float)src[k] * scale;
#endif
        }

        struct Submesh
        {
            std::vector<uint32_t> triangles; // local triangle indices
            std::vector<uint32_t> localToRender;
        };

        Submesh buildSubmesh(const MhrAsset& asset, const std::vector<float>& centroids,
                             float split, bool upper)
        {
            Submesh sm;
            std::vector<int32_t> map(asset.renderVertexCount, -1);
            const size_t triCount = asset.indices.size() / 3;
            for (size_t t = 0; t < triCount; ++t)
            {
                bool take = upper ? (centroids[t] >= split) : (centroids[t] < split);
                if (!take) continue;
                for (int k = 0; k < 3; ++k)
                {
                    uint32_t rv = asset.indices[t * 3 + k];
                    if (map[rv] < 0)
                    {
                        map[rv] = (int32_t)sm.localToRender.size();
                        sm.localToRender.push_back(rv);
                    }
                    sm.triangles.push_back((uint32_t)map[rv]);
                }
            }
            return sm;
        }
    }

    osg::Vec3 MhrAsset::getShapeDelta(int shape, int vertex) const
    {
        if (shape < 0 || shape >= shapeCount || vertex < 0 || vertex >= vertexCount ||
            shape >= (int)shapeScales.size()) return osg::Vec3();
        size_t base = ((size_t)shape * vertexCount + vertex) * 3;
        if (base + 2 >= shapeValues.size()) return osg::Vec3();
        // 12-bit values are normalized to [-2047, 2047] against shapeScales (cm -> m)
        float scale = shapeScales[shape] * 0.01f / 2047.0f;
        return osg::Vec3(shapeValues[base] * scale, shapeValues[base + 1] * scale,
                         shapeValues[base + 2] * scale);
    }

    bool loadMhrAsset(const std::string& file, MhrAsset& asset, std::string* error)
    {
        asset = MhrAsset();
        std::ifstream in(file.c_str(), std::ios::in | std::ios::binary);
        if (!in)
        {
            if (error) *error = "Cannot open " + file;
            return false;
        }
        std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)),
                                         std::istreambuf_iterator<char>());
        if (bytes.size() < 16 || std::memcmp(bytes.data(), "MHRC", 4) != 0)
        {
            if (error) *error = "Not a compact MHRC archive: " + file;
            return false;
        }
        uint32_t version = readU32(bytes.data() + 4);
        uint32_t headerSize = readU32(bytes.data() + 8);
        uint32_t payloadSize = readU32(bytes.data() + 12);
        if (version != 1 || 16 + (size_t)headerSize > bytes.size())
        {
            if (error) *error = "Unsupported or truncated MHRC archive header.";
            return false;
        }
        picojson::value parsed;
        std::string headerText((const char*)bytes.data() + 16, headerSize);
        std::string parseError = picojson::parse(parsed, headerText);
        if (!parseError.empty() || !parsed.is<picojson::object>())
        {
            if (error) *error = "Invalid MHRC JSON header: " + parseError;
            return false;
        }
        const picojson::object& header = parsed.get<picojson::object>();
        const picojson::object* arrays = objectOf(header, "arrays");
        const picojson::array* posMinArr = arrayOf(header, "posMin");
        const picojson::array* posMaxArr = arrayOf(header, "posMax");
        double jointCount = 0, vertexCount = 0, renderVertexCount = 0, indexCount = 0;
        double shapeCount = 0, shapeBits = 0, shapeBias = 0, shapeMax = 0;
        if (!arrays || !posMinArr || !posMaxArr || posMinArr->size() != 3 || posMaxArr->size() != 3 ||
            !numberOf(header, "jointCount", jointCount) ||
            !numberOf(header, "vertexCount", vertexCount) ||
            !numberOf(header, "renderVertexCount", renderVertexCount) ||
            !numberOf(header, "indexCount", indexCount) ||
            !numberOf(header, "shapeCount", shapeCount) ||
            !numberOf(header, "shapeQuantBits", shapeBits) ||
            !numberOf(header, "shapeBias", shapeBias) ||
            !numberOf(header, "shapeMax", shapeMax) || shapeBits != 12 || shapeBias != 2048)
        {
            if (error) *error = "Incomplete MHRC header metadata.";
            return false;
        }

        std::vector<unsigned char> payload;
        const size_t compressedOffset = 16 + (size_t)headerSize;
        if (!osgVerse::decompressData(bytes.data() + compressedOffset,
                                      bytes.size() - compressedOffset, payload) ||
            payload.size() != payloadSize)
        {
            if (error) *error = "Failed to decompress MHRC payload.";
            return false;
        }

        asset.jointCount = (int)jointCount;
        asset.vertexCount = (int)vertexCount;
        asset.renderVertexCount = (int)renderVertexCount;
        asset.indexCount = (int)indexCount;
        asset.shapeCount = (int)shapeCount;

        const unsigned char *p = NULL, *pJointNames = NULL, *pParents = NULL;
        const unsigned char *pOffsets = NULL, *pPrerot = NULL, *pBasePos = NULL;
        const unsigned char *pUV = NULL, *pBaseIdx = NULL, *pIndices = NULL;
        const unsigned char *pSkinIdx = NULL, *pSkinW = NULL, *pShapeScales = NULL, *pShapeData = NULL;
        size_t nJointNames = 0, nParents = 0, nOffsets = 0, nPrerot = 0, nBasePos = 0;
        size_t nUV = 0, nBaseIdx = 0, nIndices = 0, nSkinIdx = 0, nSkinW = 0;
        size_t nShapeScales = 0, nShapeData = 0;
        bool ok = readArray(*arrays, "jointNames", payload.data(), payload.size(), pJointNames, nJointNames) &&
            readArray(*arrays, "jointParents", payload.data(), payload.size(), pParents, nParents) &&
            readArray(*arrays, "jointOffsets", payload.data(), payload.size(), pOffsets, nOffsets) &&
            readArray(*arrays, "jointPrerotations", payload.data(), payload.size(), pPrerot, nPrerot) &&
            readArray(*arrays, "basePositions", payload.data(), payload.size(), pBasePos, nBasePos) &&
            readArray(*arrays, "uvs", payload.data(), payload.size(), pUV, nUV) &&
            readArray(*arrays, "baseIndices", payload.data(), payload.size(), pBaseIdx, nBaseIdx) &&
            readArray(*arrays, "indices", payload.data(), payload.size(), pIndices, nIndices) &&
            readArray(*arrays, "skinIndices", payload.data(), payload.size(), pSkinIdx, nSkinIdx) &&
            readArray(*arrays, "skinWeights", payload.data(), payload.size(), pSkinW, nSkinW) &&
            readArray(*arrays, "shapeScales", payload.data(), payload.size(), pShapeScales, nShapeScales) &&
            readArray(*arrays, "shapeData", payload.data(), payload.size(), pShapeData, nShapeData);
        const size_t totalShapeValues = (size_t)asset.shapeCount * asset.vertexCount * 3;
        const size_t expectedShapeBytes = (totalShapeValues / 2) * 3 + ((totalShapeValues & 1) ? 2 : 0);
        if (!ok ||
            nJointNames != (size_t)asset.jointCount * 32 ||
            nParents != (size_t)asset.jointCount * 2 ||
            nOffsets != (size_t)asset.jointCount * 12 ||
            nPrerot != (size_t)asset.jointCount * 16 ||
            nBasePos != (size_t)asset.vertexCount * 6 ||
            nUV != (size_t)asset.renderVertexCount * 4 ||
            nBaseIdx != (size_t)asset.renderVertexCount * 4 ||
            nIndices != (size_t)asset.indexCount * 4 ||
            nSkinIdx != (size_t)asset.vertexCount * 4 ||
            nSkinW != (size_t)asset.vertexCount * 8 ||
            nShapeScales != (size_t)asset.shapeCount * 4 ||
            nShapeData != expectedShapeBytes)
        {
            if (error) *error = "MHRC section size mismatch.";
            return false;
        }

        asset.jointNames.resize(asset.jointCount);
        for (int i = 0; i < asset.jointCount; ++i)
        {
            const char* s = (const char*)pJointNames + i * 32;
            size_t len = 0; while (len < 32 && s[len]) ++len;
            asset.jointNames[i].assign(s, len);
        }
        asset.parents.resize(asset.jointCount);
        asset.jointOffsets.resize(asset.jointCount);
        asset.jointPrerotations.resize(asset.jointCount);
        for (int i = 0; i < asset.jointCount; ++i)
        {
            asset.parents[i] = readI16(pParents + i * 2);
            asset.jointOffsets[i] = osg::Vec3(readF32(pOffsets + i * 12) * 0.01f,
                                              readF32(pOffsets + i * 12 + 4) * 0.01f,
                                              readF32(pOffsets + i * 12 + 8) * 0.01f);
            osg::Quat q(readF32(pPrerot + i * 16 + 0), readF32(pPrerot + i * 16 + 4),
                        readF32(pPrerot + i * 16 + 8), readF32(pPrerot + i * 16 + 12));
            q /= q.length(); asset.jointPrerotations[i] = q;
        }

        osg::Vec3 posMinV((float)posMinArr->at(0).get<double>(), (float)posMinArr->at(1).get<double>(),
                          (float)posMinArr->at(2).get<double>());
        osg::Vec3 posMaxV((float)posMaxArr->at(0).get<double>(), (float)posMaxArr->at(1).get<double>(),
                          (float)posMaxArr->at(2).get<double>());
        osg::Vec3 span = posMaxV - posMinV;
        asset.basePositions.resize(asset.vertexCount);
        for (int i = 0; i < asset.vertexCount; ++i)
        {
            const unsigned char* q = pBasePos + (size_t)i * 6;
            float x = readU16(q) / 65535.0f, y = readU16(q + 2) / 65535.0f, z = readU16(q + 4) / 65535.0f;
            asset.basePositions[i] = osg::Vec3((posMinV.x() + span.x() * x) * 0.01f,
                                               (posMinV.y() + span.y() * y) * 0.01f,
                                               (posMinV.z() + span.z() * z) * 0.01f);
        }
        asset.uvs.resize(asset.renderVertexCount);
        for (int i = 0; i < asset.renderVertexCount; ++i)
        {
            const unsigned char* q = pUV + (size_t)i * 4;
            asset.uvs[i] = osg::Vec2(readU16(q) / 65535.0f, readU16(q + 2) / 65535.0f);
        }
        asset.baseIndices.resize(asset.renderVertexCount);
        for (int i = 0; i < asset.renderVertexCount; ++i)
        {
            uint32_t id = readU32(pBaseIdx + (size_t)i * 4);
            if (id >= (uint32_t)asset.vertexCount)
            {
                if (error) *error = "MHRC baseIndices out of range.";
                return false;
            }
            asset.baseIndices[i] = id;
        }
        asset.indices.resize(asset.indexCount);
        for (int i = 0; i < asset.indexCount; ++i)
        {
            uint32_t id = readU32(pIndices + (size_t)i * 4);
            if (id >= (uint32_t)asset.renderVertexCount)
            {
                if (error) *error = "MHRC triangle index out of range.";
                return false;
            }
            asset.indices[i] = id;
        }
        asset.skinIndices.resize((size_t)asset.vertexCount * 4);
        asset.skinWeights.resize((size_t)asset.vertexCount * 4);
        for (size_t i = 0; i < asset.skinIndices.size(); ++i)
        {
            uint8_t jid = pSkinIdx[i];
            if (jid >= asset.jointCount)
            {
                if (error) *error = "MHRC skin joint index out of range.";
                return false;
            }
            asset.skinIndices[i] = jid;
            asset.skinWeights[i] = readU16(pSkinW + i * 2);
        }
        asset.shapeScales.resize(asset.shapeCount);
        for (int i = 0; i < asset.shapeCount; ++i)
            asset.shapeScales[i] = readF32(pShapeScales + i * 4);

        // Decode the packed 12-bit shape vectors once, so per-frame morph
        // evaluation can stream contiguous int16 values without bit unpacking.
        asset.shapeValues.resize(totalShapeValues);
        const size_t pairCount = totalShapeValues / 2;
        for (size_t pair = 0; pair < pairCount; ++pair)
        {
            const unsigned char* q = pShapeData + pair * 3;
            int a = (int)(q[0] | ((q[1] & 0x0F) << 8)) - 2048;
            int b = (int)(((q[1] >> 4) & 0x0F) | ((q[2] << 4) & 0x0FF0)) - 2048;
            asset.shapeValues[pair * 2] = (int16_t)a;
            asset.shapeValues[pair * 2 + 1] = (int16_t)b;
        }
        if (totalShapeValues & 1)
        {
            const unsigned char* q = pShapeData + pairCount * 3;
            int a = (int)(q[0] | ((q[1] & 0x0F) << 8)) - 2048;
            asset.shapeValues[totalShapeValues - 1] = (int16_t)a;
        }
        return true;
    }

    bool createMhrPlayer(const MhrAsset& asset, osg::Node* modelRoot,
                         osg::ref_ptr<osgVerse::PlayerAnimation>& player,
                         osg::ref_ptr<osg::Geode>& meshGeode,
                         std::vector<std::vector<uint32_t>>* meshRenderVertices,
                         std::string* error)
    {
        if (meshRenderVertices) meshRenderVertices->clear();
        const int nJoint = asset.jointCount;
        std::vector<osgVerse::PlayerAnimation::JointBinding> joints(nJoint);
        std::vector<osg::Matrix> worlds(nJoint);
        for (int i = 0; i < nJoint; ++i)
        {
            osgVerse::PlayerAnimation::JointBinding& j = joints[i];
            j.name = asset.jointNames[i]; j.parent = asset.parents[i];
            j.translation = asset.jointOffsets[i]; j.rotation = asset.jointPrerotations[i];
            osg::Matrix local = localRestMatrix(j.rotation, j.translation);
            int p = j.parent;
            worlds[i] = (p >= 0 && p < i) ? (local * worlds[p]) : local;
        }
        std::vector<osg::Matrix> invBind(nJoint);
        for (int i = 0; i < nJoint; ++i) invBind[i] = osg::Matrix::inverse(worlds[i]);

        // Average normals on the welded base vertices so UV seams stay smooth.
        std::vector<osg::Vec3> baseNormals(asset.vertexCount, osg::Vec3(0.0f, 0.0f, 0.0f));
        const size_t triCount = asset.indices.size() / 3;
        for (size_t t = 0; t < triCount; ++t)
        {
            uint32_t a = asset.baseIndices[asset.indices[t * 3 + 0]];
            uint32_t b = asset.baseIndices[asset.indices[t * 3 + 1]];
            uint32_t c = asset.baseIndices[asset.indices[t * 3 + 2]];
            osg::Vec3 n = (asset.basePositions[b] - asset.basePositions[a]) ^
                          (asset.basePositions[c] - asset.basePositions[a]);
            baseNormals[a] += n; baseNormals[b] += n; baseNormals[c] += n;
        }
        for (int i = 0; i < asset.vertexCount; ++i)
        {
            float len = baseNormals[i].length();
            baseNormals[i] = (len > 1e-8f) ? (baseNormals[i] / len) : osg::Vec3(0.0f, 1.0f, 0.0f);
        }

        // Split triangles by centroid X (median) so both OZZ submeshes stay
        // below the 65,535 16-bit index limit.
        std::vector<float> centroids(triCount);
        for (size_t t = 0; t < triCount; ++t)
        {
            osg::Vec3 c;
            for (int k = 0; k < 3; ++k)
            {
                uint32_t vi = asset.baseIndices[asset.indices[t * 3 + k]];
                c += asset.basePositions[vi];
            }
            centroids[t] = c.x();
        }
        std::vector<float> sorted = centroids;
        size_t mid = sorted.size() / 2;
        std::nth_element(sorted.begin(), sorted.begin() + mid, sorted.end());
        float split = sorted[mid];
        Submesh sub[2] = { buildSubmesh(asset, centroids, split, false),
                           buildSubmesh(asset, centroids, split, true) };

        osg::ref_ptr<osg::Material> material = new osg::Material;
        material->setColorMode(osg::Material::OFF);
        material->setAmbient(osg::Material::FRONT_AND_BACK, osg::Vec4(0.16f, 0.15f, 0.14f, 1.0f));
        material->setDiffuse(osg::Material::FRONT_AND_BACK, osg::Vec4(0.76f, 0.70f, 0.63f, 1.0f));
        material->setSpecular(osg::Material::FRONT_AND_BACK, osg::Vec4(0.18f, 0.18f, 0.18f, 1.0f));
        material->setEmission(osg::Material::FRONT_AND_BACK, osg::Vec4(0.0f, 0.0f, 0.0f, 1.0f));
        material->setShininess(osg::Material::FRONT_AND_BACK, 24.0f);
        osg::ref_ptr<osg::StateSet> stateSet = new osg::StateSet;
        stateSet->setAttributeAndModes(material.get(), osg::StateAttribute::ON);

        std::vector<osgVerse::PlayerAnimation::MeshBinding> meshes;
        for (int s = 0; s < 2; ++s)
        {
            const Submesh& sm = sub[s];
            if (sm.triangles.empty()) continue;
            if (sm.localToRender.size() > 65535)
            {
                if (error) *error = "MHRC submesh exceeds the OZZ 16-bit index limit.";
                return false;
            }
            osgVerse::PlayerAnimation::MeshBinding mb;
            mb.name = (s == 0) ? "MHR_Body_L" : "MHR_Body_R";
            mb.positions = new osg::Vec3Array;
            mb.normals = new osg::Vec3Array;
            mb.uvs = new osg::Vec2Array;
            mb.indices = new osg::DrawElementsUInt(GL_TRIANGLES);
            const size_t n = sm.localToRender.size();
            mb.positions->resize(n); mb.normals->resize(n); mb.uvs->resize(n);
            mb.jointIndices.resize(n * 4); mb.jointWeights.resize(n * 4);
            for (size_t i = 0; i < n; ++i)
            {
                uint32_t rv = sm.localToRender[i];
                uint32_t bv = asset.baseIndices[rv];
                (*mb.positions)[i] = asset.basePositions[bv];
                (*mb.normals)[i] = baseNormals[bv];
                (*mb.uvs)[i] = asset.uvs[rv];
                float w[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                float sum = 0.0f;
                for (int k = 0; k < 4; ++k)
                {
                    w[k] = asset.skinWeights[bv * 4 + k] / 65535.0f;
                    sum += w[k];
                    mb.jointIndices[i * 4 + k] = asset.skinIndices[bv * 4 + k];
                }
                if (sum <= 1e-6f) { w[0] = 1.0f; mb.jointIndices[i * 4] = 0; sum = 1.0f; }
                for (int k = 0; k < 4; ++k) mb.jointWeights[i * 4 + k] = w[k] / sum;
            }
            mb.indices->resize(sm.triangles.size());
            for (size_t i = 0; i < sm.triangles.size(); ++i)
                (*mb.indices)[i] = sm.triangles[i];
            mb.inverseBindPoses = invBind;
            mb.stateSet = stateSet;
            meshes.push_back(mb);
            if (meshRenderVertices) meshRenderVertices->push_back(sm.localToRender);
        }

        player = new osgVerse::PlayerAnimation;
        player->setName("MHR_PlayerAnimation");
        if (modelRoot) player->setModelRoot(modelRoot);
        if (!player->initialize(joints, meshes))
        {
            if (error) *error = "PlayerAnimation initialize() failed for MHR meshes.";
            return false;
        }
        player->setPlaying(false, true); // rest pose until animation retargeting is added
        player->setDrawingSkeleton(false); // optional debug skeleton is handled by the app
        meshGeode = new osg::Geode;
        meshGeode->setName("MHR_Mesh");
        meshGeode->addUpdateCallback(player.get());
        return true;
    }

    MhrMorphDeformer::MhrMorphDeformer(const MhrAsset& asset)
        : _asset(&asset), _lastUpdateMs(0.0), _totalMs(0.0), _updates(0), _generation(1),
          _dirty(false)
    {
        _identity.assign(MhrAsset::IdentityShapes, 0.0f);
        _expression.assign(MhrAsset::ExpressionShapes, 0.0f);
        _triUniqueIndices.resize(asset.indices.size());
        for (size_t i = 0; i < asset.indices.size(); ++i)
            _triUniqueIndices[i] = asset.baseIndices[asset.indices[i]];
        _uniquePositions = asset.basePositions;
        _uniqueNormals.resize(asset.vertexCount);
        computeNormals();
        _renderPositions.resize(asset.renderVertexCount);
        _renderNormals.resize(asset.renderVertexCount);
        for (int i = 0; i < asset.renderVertexCount; ++i)
        {
            uint32_t bv = asset.baseIndices[i];
            _renderPositions[i] = _uniquePositions[bv];
            _renderNormals[i] = _uniqueNormals[bv];
        }
    }

    void MhrMorphDeformer::setMeshRenderVertices(int meshIndex,
                                                 const std::vector<uint32_t>& renderVertices)
    {
        if (meshIndex < 0) return;
        if ((int)_meshRenderVertices.size() <= meshIndex)
        {
            _meshRenderVertices.resize(meshIndex + 1);
            _meshAppliedGeneration.resize(meshIndex + 1, 0u);
        }
        _meshRenderVertices[meshIndex] = renderVertices;
        _meshAppliedGeneration[meshIndex] = 0u;
    }

    void MhrMorphDeformer::setIdentity(const std::vector<float>& coeffs)
    {
        std::vector<float> values(MhrAsset::IdentityShapes, 0.0f);
        for (size_t i = 0; i < values.size() && i < coeffs.size(); ++i) values[i] = coeffs[i];
        bool changed = (values != _identity);
        _identity.swap(values); if (changed) _dirty = true;
    }

    void MhrMorphDeformer::setExpression(const std::vector<float>& coeffs)
    {
        std::vector<float> values(MhrAsset::ExpressionShapes, 0.0f);
        for (size_t i = 0; i < values.size() && i < coeffs.size(); ++i) values[i] = coeffs[i];
        bool changed = (values != _expression);
        _expression.swap(values); if (changed) _dirty = true;
    }

    void MhrMorphDeformer::setIdentityExpression(const std::vector<float>& identity,
                                                 const std::vector<float>& expression)
    {
        setIdentity(identity); setExpression(expression);
    }

    void MhrMorphDeformer::reset()
    {
        setIdentityExpression(std::vector<float>(MhrAsset::IdentityShapes, 0.0f),
                              std::vector<float>(MhrAsset::ExpressionShapes, 0.0f));
    }

    void MhrMorphDeformer::computeNormals()
    {
        struct RawNormal { float x, y, z; };
        const MhrAsset& a = *_asset;
        std::vector<RawNormal> acc((size_t)a.vertexCount, RawNormal{ 0.0f, 0.0f, 0.0f });
        const osg::Vec3* pos = _uniquePositions.data();
        const uint32_t* tri = _triUniqueIndices.data();
        const size_t triCount = _triUniqueIndices.size() / 3;
        for (size_t t = 0; t < triCount; ++t)
        {
            uint32_t ia = tri[t * 3 + 0], ib = tri[t * 3 + 1], ic = tri[t * 3 + 2];
            const osg::Vec3& pa = pos[ia];
            const osg::Vec3& pb = pos[ib];
            const osg::Vec3& pc = pos[ic];
            float e1x = pb.x() - pa.x(), e1y = pb.y() - pa.y(), e1z = pb.z() - pa.z();
            float e2x = pc.x() - pa.x(), e2y = pc.y() - pa.y(), e2z = pc.z() - pa.z();
            float nx = e1y * e2z - e1z * e2y;
            float ny = e1z * e2x - e1x * e2z;
            float nz = e1x * e2y - e1y * e2x;
            acc[ia].x += nx; acc[ia].y += ny; acc[ia].z += nz;
            acc[ib].x += nx; acc[ib].y += ny; acc[ib].z += nz;
            acc[ic].x += nx; acc[ic].y += ny; acc[ic].z += nz;
        }
        _uniqueNormals.resize((size_t)a.vertexCount);
        osg::Vec3* nrm = _uniqueNormals.data();
        for (int i = 0; i < a.vertexCount; ++i)
        {
            float x = acc[i].x, y = acc[i].y, z = acc[i].z;
            float len2 = x * x + y * y + z * z;
            if (len2 > 1e-20f)
            {
                float inv = 1.0f / std::sqrt(len2);
                nrm[i].set(x * inv, y * inv, z * inv);
            }
            else nrm[i].set(0.0f, 1.0f, 0.0f);
        }
    }

    void MhrMorphDeformer::recompute()
    {
        osg::Timer_t t0 = osg::Timer::instance()->tick();
        const MhrAsset& a = *_asset;
        const size_t vCount = (size_t)a.vertexCount;
        const size_t nComp = vCount * 3;
        _scratch.assign(nComp, 0.0f);
        const int shapeCount = a.shapeCount;
        const bool haveValues = (a.shapeValues.size() >= (size_t)shapeCount * nComp);
        if (haveValues)
        {
            for (int s = 0; s < shapeCount; ++s)
            {
                float coeff = 0.0f;
                if (s < MhrAsset::IdentityShapes) coeff = _identity[s];
                else if (s - MhrAsset::IdentityShapes < MhrAsset::ExpressionShapes)
                    coeff = _expression[s - MhrAsset::IdentityShapes];
                if (coeff == 0.0f || s >= (int)a.shapeScales.size()) continue;
                // shapeValues are 12-bit normalized [-2047, 2047] to shapeScales (cm -> m)
                float scale = coeff * a.shapeScales[s] * 0.01f / 2047.0f;
                const int16_t* src = a.shapeValues.data() + (size_t)s * nComp;
                accumulateShape(_scratch.data(), src, nComp, scale);
            }
        }
        _uniquePositions.resize(vCount);
        for (size_t i = 0; i < vCount; ++i)
        {
            osg::Vec3 base = a.basePositions[i];
            _uniquePositions[i] = osg::Vec3(base.x() + _scratch[i * 3],
                                            base.y() + _scratch[i * 3 + 1],
                                            base.z() + _scratch[i * 3 + 2]);
        }
        computeNormals();
        const size_t rCount = (size_t)a.renderVertexCount;
        _renderPositions.resize(rCount); _renderNormals.resize(rCount);
        for (size_t i = 0; i < rCount; ++i)
        {
            uint32_t bv = a.baseIndices[i];
            _renderPositions[i] = _uniquePositions[bv];
            _renderNormals[i] = _uniqueNormals[bv];
        }
        osg::Timer_t t1 = osg::Timer::instance()->tick();
        _lastUpdateMs = osg::Timer::instance()->delta_m(t0, t1);
        _totalMs += _lastUpdateMs; ++_updates;
        ++_generation;
        _dirty = false;
    }

    void MhrMorphDeformer::modify(int meshIndex, float* positions, float* normals, int vertexCount)
    {
        if (!positions || meshIndex < 0 || meshIndex >= (int)_meshRenderVertices.size()) return;
        if (_dirty) recompute();
        const std::vector<uint32_t>& map = _meshRenderVertices[meshIndex];
        if ((int)map.size() != vertexCount) return;
        if (meshIndex < (int)_meshAppliedGeneration.size() &&
            _meshAppliedGeneration[meshIndex] == _generation) return;
        for (int i = 0; i < vertexCount; ++i)
        {
            uint32_t rv = map[i];
            positions[i * 3 + 0] = _renderPositions[rv].x();
            positions[i * 3 + 1] = _renderPositions[rv].y();
            positions[i * 3 + 2] = _renderPositions[rv].z();
            if (normals)
            {
                normals[i * 3 + 0] = _renderNormals[rv].x();
                normals[i * 3 + 1] = _renderNormals[rv].y();
                normals[i * 3 + 2] = _renderNormals[rv].z();
            }
        }
        if (meshIndex >= (int)_meshAppliedGeneration.size())
            _meshAppliedGeneration.resize(meshIndex + 1, 0u);
        _meshAppliedGeneration[meshIndex] = _generation;
    }

    osg::BoundingBox MhrMorphDeformer::computeBounds() const
    {
        osg::BoundingBox bb;
        for (size_t i = 0; i < _uniquePositions.size(); ++i) bb.expandBy(_uniquePositions[i]);
        return bb;
    }

    osg::Node* createGroundGrid()
    {
        osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array;
        osg::ref_ptr<osg::Vec4Array> ca = new osg::Vec4Array;
        const float extent = 1.25f, step = 0.25f;
        for (float x = -extent; x <= extent + 1e-4f; x += step)
        {
            va->push_back(osg::Vec3(x, 0.0f, -extent)); va->push_back(osg::Vec3(x, 0.0f, extent));
            ca->push_back(osg::Vec4(0.32f, 0.33f, 0.36f, 1.0f)); ca->push_back(osg::Vec4(0.32f, 0.33f, 0.36f, 1.0f));
            va->push_back(osg::Vec3(-extent, 0.0f, x)); va->push_back(osg::Vec3(extent, 0.0f, x));
            ca->push_back(osg::Vec4(0.32f, 0.33f, 0.36f, 1.0f)); ca->push_back(osg::Vec4(0.32f, 0.33f, 0.36f, 1.0f));
        }
        osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
        geom->setVertexArray(va.get());
        geom->setColorArray(ca.get()); geom->setColorBinding(osg::Geometry::BIND_PER_VERTEX);
        geom->addPrimitiveSet(new osg::DrawArrays(GL_LINES, 0, va->size()));
        geom->getOrCreateStateSet()->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->setName("GroundGrid");
        geode->addDrawable(geom.get());
        return geode.release();
    }
}
