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
#include <limits>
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

        osg::Matrix localRestMatrix(const osg::Quat& q, const osg::Vec3& t,
                                    const osg::Vec3& s = osg::Vec3(1.0f, 1.0f, 1.0f))
        {
            // Match PlayerAnimation::JointBinding::toMatrix(): scale * rotate * translate
            return osg::Matrix::scale(s) * osg::Matrix::rotate(q) * osg::Matrix::translate(t);
        }

        inline float smoothStep(float a, float b, float x)
        {
            float denom = b - a;
            float t = (std::fabs(denom) > 1e-12f) ? ((x - a) / denom) : 0.0f;
            t = std::max(0.0f, std::min(1.0f, t));
            return t * t * (3.0f - 2.0f * t);
        }

        inline float bell(float x, float center, float radius)
        {
            return smoothStep(radius, 0.0f, std::fabs(x - center));
        }

        float cubicRing(const float* ring, int count, float y)
        {
            float s = std::max(1.0f, std::min((y - 2.0f) / 3.0f, (float)count - 2.001f));
            int k = (int)std::floor(s);
            float t = s - (float)k;
            float a = ring[k - 1], b = ring[k], c = ring[k + 1], d = ring[k + 2];
            return b + 0.5f * t * (c - a + t * (2.0f * a - 5.0f * b + 4.0f * c - d
                                                + t * (3.0f * (b - c) + d - a)));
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
          _dirty(false), _poseOffsetsEnabled(false), _poseScale(1.0f),
          _bodyEnabled(false), _bodyDataReady(false),
          _faceEnabled(false), _faceEngine(asset), _headDeformDelta(osg::Matrix::identity())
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
        if (_bodyEnabled) { _bodyEnabled = false; _dirty = true; }
        setIdentity(identity); setExpression(expression);
    }

    void MhrMorphDeformer::setBodyParameters(const BodyParameters& params)
    {
        bool changed = !_bodyEnabled || !_body.sameValues(params);
        _bodyEnabled = true;
        _body = params;
        if (!changed) return;
        std::vector<float> identity;
        computeBodyIdentity(_body, identity);
        setIdentity(identity);
        _dirty = true;
    }

    void MhrMorphDeformer::setFaceParameters(const FaceParameters& params)
    {
        _face = params; _faceEnabled = true; _dirty = true;
    }

    void MhrMorphDeformer::setFaceSculpt(const FaceSculptState& sculpt)
    {
        _faceSculpt = sculpt; _faceSculpt.ensureSize();
        _faceEnabled = true; _dirty = true;
    }

    void MhrMorphDeformer::setFaceState(const FaceParameters& params, const FaceSculptState& sculpt)
    {
        _face = params; _faceSculpt = sculpt; _faceSculpt.ensureSize();
        _faceEnabled = true; _dirty = true;
    }

    void MhrMorphDeformer::reset()
    {
        setIdentityExpression(std::vector<float>(MhrAsset::IdentityShapes, 0.0f),
                              std::vector<float>(MhrAsset::ExpressionShapes, 0.0f));
    }

    int MhrMorphDeformer::findJoint(const char* name) const
    {
        std::map<std::string, int>::const_iterator it = _jointByName.find(name);
        return (it == _jointByName.end()) ? -1 : it->second;
    }

    void MhrMorphDeformer::ensureBodyData()
    {
        if (_bodyDataReady) return;
        const MhrAsset& a = *_asset;
        _bodyDataReady = true;
        const int nJoint = a.jointCount, vCount = a.vertexCount;
        _baseJointBindings.resize((size_t)nJoint);
        for (int i = 0; i < nJoint; ++i)
        {
            osgVerse::PlayerAnimation::JointBinding& j = _baseJointBindings[(size_t)i];
            j.name = a.jointNames[(size_t)i]; j.parent = a.parents[(size_t)i];
            j.translation = a.jointOffsets[(size_t)i]; j.rotation = a.jointPrerotations[(size_t)i];
            j.scale = osg::Vec3(1.0f, 1.0f, 1.0f);
            _jointByName[j.name] = i;
        }
        _baseWorlds.resize((size_t)nJoint);
        _invBaseWorlds.resize((size_t)nJoint);
        for (int i = 0; i < nJoint; ++i)
        {
            const osgVerse::PlayerAnimation::JointBinding& j = _baseJointBindings[(size_t)i];
            osg::Matrix local = localRestMatrix(j.rotation, j.translation, j.scale);
            int p = j.parent;
            _baseWorlds[(size_t)i] = (p >= 0 && p < i) ? (local * _baseWorlds[(size_t)p]) : local;
            _invBaseWorlds[(size_t)i] = osg::Matrix::inverse(_baseWorlds[(size_t)i]);
        }
        _restJointBindings = _baseJointBindings;
        _restInverseBindPoses = _invBaseWorlds;

        // Build the Humanoit-compatible region masks from our top-4 skinning data.
        _baseCm.resize((size_t)vCount);
        _regionArms.assign((size_t)vCount, 0.0f);
        _regionLegs.assign((size_t)vCount, 0.0f);
        _regionNeck.assign((size_t)vCount, 0.0f);
        for (int i = 0; i < vCount; ++i)
        {
            const osg::Vec3 base = a.basePositions[(size_t)i] * 100.0f;
            _baseCm[(size_t)i] = base;
            float arm = 0.0f, leg = 0.0f;
            for (int q = 0; q < 4; ++q)
            {
                int k = (int)a.skinIndices[(size_t)i * 4 + q];
                float w = a.skinWeights[(size_t)i * 4 + q] / 65535.0f;
                if (w == 0.0f) continue;
                if (k >= 2 && k <= 33) leg += w;
                if ((k >= 39 && k <= 73) || (k >= 75 && k <= 109)) arm += w;
            }
            _regionArms[(size_t)i] = arm;
            _regionLegs[(size_t)i] = leg;
            float x = std::fabs(base.x()), y = base.y();
            _regionNeck[(size_t)i] = smoothStep(139.0f, 146.0f, y) *
                                     smoothStep(155.0f, 150.0f, y) *
                                     smoothStep(9.0f, 6.0f, x);
        }
    }

    void MhrMorphDeformer::applyBodySculpt()
    {
        // Adapted from Humanoit src/body/shape.js (MIT license, see HUMANOIT_NOTICE.md).
        static const float axisX[] = {
            18, 18, 18, 17.9, 17.7, 17.5, 17.3, 17.1, 16.7, 16.4, 16.2, 16, 15.8, 15.5, 14.9, 14.1,
            13.2, 12.6, 12.2, 11.9, 11.7, 11.5, 11.2, 11, 10.8, 10.6, 10.3, 10.4, 10.5, 10.5, 10.4, 10.1
        };
        static const float axisZ[] = {
            -5.2f, -5.2f, -5.2f, -6.1f, -6.5f, -6.8f, -6.8f, -6.8f, -6.9f, -6.9f, -6.9f, -6.9f,
            -6.7f, -6.5f, -6.1f, -5.1f, -4.0f, -3.2f, -2.4f, -1.7f, -1.1f, -0.8f, -0.1f, 0.3f,
            0.8f, 1.3f, 1.6f, 1.3f, 0.7f, 0.4f, 0.4f, 0.6f
        };
        static const float longCalf[] = {
            0, 0, 4.8f, 8.4f, 9.2f, 0.1f, -6.2f, -7.6f, -6.2f, -4.1f, -1.4f, 1.0f, 2.5f, 4.5f,
            6.5f, 5.1f, -1.1f, -7.2f, -6.1f, -2.6f, 0.9f, 3.1f, 4.4f, 2.5f, 0.1f, 0, 0, 0, 0, 0, 0, 0, 0
        };
        const BodyParameters& b = _body;
        const float F = b.get("frame") * 0.01f, M = b.get("muscle") * 0.01f;
        const float shoulders = b.get("shoulders") * 0.01f, chest = b.get("chest") * 0.01f;
        const float bust = b.get("bust") * 0.01f, waist = b.get("waist") * 0.01f;
        const float hips = b.get("hips") * 0.01f, seat = b.get("seat") * 0.01f;
        const float depth = b.get("depth") * 0.01f, thighs = b.get("thighs") * 0.01f;
        const float knees = b.get("knees") * 0.01f, calves = b.get("calves") * 0.01f;
        const float ankles = b.get("ankles") * 0.01f, footWidth = b.get("footWidth") * 0.01f;
        const float arch = b.get("arch") * 0.01f, upperArms = b.get("upperArms") * 0.01f;
        const float forearms = b.get("forearms") * 0.01f, wrists = b.get("wrists") * 0.01f;
        const float neckWidth = b.get("neckWidth") * 0.01f;
        const float thighLength = b.get("thighLength") * 0.01f, legLength = b.get("legLength") * 0.01f;
        const float calfFit = smoothStep(0.05f, 0.68f, -thighLength) *
                              smoothStep(0.05f, 0.79f, legLength);
        const float chestValue = 0.166f * chest + 0.067f * M;
        const float insetStrength = 0.48f * smoothStep(-0.17f, -0.73f, shoulders);
        const float waistX = 0.235f * waist, hipShift = 2.89f * hips;
        const float waistZ = 0.18f * waist, chestZ = 0.102f * chest, depthZ = 0.187f * depth;
        const float bustZ = 4.28f * (bust - 0.22f * F), backZ = -3.65f * seat;
        const float bustY = 0.48f * bust + 0.44f * M;
        const float thighW = 0.24f * thighs + 0.111f * M;
        const float kneeW = 0.158f * knees, calfW = 0.264f * calves + 0.119f * M;
        const float ankleW = 0.161f * ankles, footW = 0.166f * footWidth - 0.031f * arch;
        const float archY = 1.18f * arch;
        const float bicepsM = 0.261f * upperArms + 0.17f * M;
        const float shoulderMuscle = 0.077f * M + 0.039f * shoulders;
        const float forearmW = 0.209f * forearms + 0.119f * M;
        const float wristW = 0.156f * wrists;
        const float neckW = 0.186f * neckWidth + 0.051f * M;

        const size_t vCount = (size_t)_asset->vertexCount;
        for (size_t i = 0; i < vCount; ++i)
        {
            const osg::Vec3& base = _baseCm[i];
            const float x = std::fabs(base.x()), y = base.y(), z = base.z();
            const float sign = base.x() < 0.0f ? -1.0f : 1.0f;
            const osg::Vec3 cm = _uniquePositions[i] * 100.0f;
            float X = cm.x() * sign, Y = cm.y(), Z = cm.z();
            const float arm = _regionArms[i], leg = _regionLegs[i], torso = 1.0f - arm;
            float dx = 0.0f, dy = 0.0f, dz = 0.0f;
            if (y > 68.0f && y < 149.0f && torso > 0.001f)
            {
                const float waistMask = bell(y, 112.0f, 18.5f);
                const float rib = bell(y, 129.0f, 17.0f);
                const float pelvis = bell(y, 90.0f, 20.0f);
                const float bustMask = bell(y, 128.7f, 10.4f) * bell(x, 8.2f, 9.4f) * smoothStep(6.4f, 12.2f, z);
                const float hipMask = pelvis * smoothStep(5.0f, 16.5f, x);
                const float backMask = bell(y, 91.0f, 16.0f) * smoothStep(-2.0f, -10.0f, z);
                const float crossMask = smoothStep(74.0f, 94.0f, y) * smoothStep(149.0f, 135.0f, y);
                const float underarm = bell(x, 19.6f, 7.8f) * bell(y, 130.4f, 9.2f) * bell(z, -2.2f, 13.4f);
                const float inset = insetStrength * underarm * std::max(0.0f, chestValue);
                dx += torso * (X * (waistX * waistMask + (chestValue - inset) * rib) + hipMask * hipShift);
                dz += torso * ((Z - 1.5f) * (waistZ * waistMask + chestZ * rib + depthZ * crossMask)
                               + bustZ * bustMask + backZ * backMask + 0.84f * M * rib * smoothStep(6.0f, 12.0f, z));
                dy += torso * bustMask * bustY;
            }
            if (y < 94.0f && leg > 0.001f)
            {
                const float thighMask = bell(y, 69.0f, 23.0f);
                const float kneeMask = bell(y, 49.0f, 12.0f);
                const float calfMask = bell(y, 32.8f, 17.7f);
                const float ankleMask = bell(y, 11.0f, 13.0f);
                const float cx = cubicRing(axisX, 32, y), cz = cubicRing(axisZ, 32, y);
                const float w = thighW * thighMask + kneeW * kneeMask + calfW * calfMask
                              + ankleW * ankleMask * smoothStep(3.0f, 8.0f, y);
                dx += leg * (X - cx) * (w + 0.01f * calfFit * cubicRing(longCalf, 33, y));
                dz += leg * (Z - cz) * w;
                if (y < 14.0f)
                {
                    const float fx = 18.8f + 0.069f * (z + 5.0f);
                    dx += leg * (X - fx) * footW * smoothStep(12.0f, 4.0f, y);
                    dy += leg * archY * bell(z, 1.0f, 7.75f) * smoothStep(22.0f, 15.0f, x)
                        * smoothStep(8.0f, 1.0f, y);
                }
            }
            if (arm > 0.001f && x > 10.0f)
            {
                const float upper = (X - 17.6f) * 0.67f - (Y - 141.94f) * 0.741f + (Z + 3.22f) * 0.054f;
                const float lower = (X - 34.8f) * 0.712f - (Y - 122.92f) * 0.43f + (Z + 1.85f) * 0.558f;
                const float biceps = arm * (bell(upper, 13.9f, 15.2f) * bicepsM
                                            + shoulderMuscle * bell(x, 20.0f, 9.0f));
                const float forearm = arm * (bell(lower, 10.0f, 14.0f) * forearmW
                                             + wristW * bell(x, 53.0f, 6.0f));
                dx += biceps * (X - 17.6f - 0.67f * upper) + forearm * (X - 34.8f - 0.712f * lower);
                dy += biceps * (Y - 141.94f + 0.741f * upper) + forearm * (Y - 122.92f + 0.43f * lower);
                dz += biceps * (Z + 3.22f - 0.054f * upper) + forearm * (Z + 1.85f - 0.558f * lower);
            }
            if (y > 138.0f && x < 12.0f)
            {
                const float neck = _regionNeck[i] * neckW;
                dx += X * neck;
                dz += (Z - 0.68f) * neck;
            }
            _uniquePositions[i] = osg::Vec3(sign * (X + dx), Y + dy, Z + dz) * 0.01f;
        }
    }

    void MhrMorphDeformer::applyBodySkeletonAndHeight()
    {
        ensureBodyData();
        const MhrAsset& a = *_asset;
        const BodyParameters& b = _body;
        const int nJoint = a.jointCount;
        const size_t vCount = (size_t)a.vertexCount;
        const float F = b.get("frame") * 0.01f, M = b.get("muscle") * 0.01f;
        const float torsoLen = b.get("torsoLength") * 0.01f, neckLen = b.get("neckLength") * 0.01f;
        const float shoulders = b.get("shoulders") * 0.01f, armLen = b.get("armLength") * 0.01f;
        const float legLen = b.get("legLength") * 0.01f, thighLen = b.get("thighLength") * 0.01f;
        const float footLen = b.get("footLength") * 0.01f, handSize = b.get("handSize") * 0.01f;
        const float headSize = b.get("headSize") * 0.01f;

        const float torsoFactor = 1.0f + 0.16f * torsoLen - 0.025f * legLen + 0.02f * F;
        const float neckFactor = 1.0f + 0.20f * neckLen - 0.03f * M;
        const float shoulderFactor = 1.0f + 0.16f * shoulders + 0.06f * F + 0.02f * M;
        const float armUpperFactor = 1.0f + 0.18f * armLen + 0.02f * F;
        const float armLowerFactor = 1.0f + 0.18f * armLen + 0.01f * F;
        const float thighFactor = 1.0f + 0.20f * legLen + 0.12f * thighLen;
        const float shinFactor = 1.0f + 0.20f * legLen - 0.12f * thighLen;
        const float footFactor = 1.0f + 0.22f * footLen + 0.03f * F;
        const float headScale = 1.0f + 0.123f * headSize;
        const float handScale = 1.0f + 0.18f * handSize + 0.022f * F;

        std::vector<osgVerse::PlayerAnimation::JointBinding> shaped = _baseJointBindings;
        for (int i = 0; i < nJoint; ++i)
        {
            osgVerse::PlayerAnimation::JointBinding& j = shaped[(size_t)i];
            const char* parentName = (j.parent >= 0 && j.parent < nJoint)
                                   ? shaped[(size_t)j.parent].name.c_str() : "";
            std::string pn(parentName);
            if (j.name == "c_spine1" || j.name == "c_spine2" || j.name == "c_spine3")
                j.translation *= torsoFactor;
            else if (j.name == "c_neck")
                j.translation *= neckFactor;
            else if (pn == "c_neck" && j.name != "c_head")
                j.translation *= neckFactor;
            else if (j.name == "l_uparm" || j.name == "r_uparm")
                j.translation *= shoulderFactor;
            else if (pn == "l_uparm" || pn == "r_uparm")
                j.translation *= armUpperFactor;
            else if (pn == "l_lowarm" || pn == "r_lowarm")
                j.translation *= armLowerFactor;
            else if (pn == "l_upleg" || pn == "r_upleg")
                j.translation *= thighFactor;
            else if (pn == "l_lowleg" || pn == "r_lowleg")
                j.translation *= shinFactor;
            else if (j.name == "l_subtalar" || j.name == "r_subtalar" ||
                     j.name == "l_transversetarsal" || j.name == "r_transversetarsal" ||
                     j.name == "l_ball" || j.name == "r_ball")
                j.translation *= footFactor;
        }
        int headJoint = findJoint("c_head");
        if (headJoint >= 0) shaped[(size_t)headJoint].scale *= headScale;
        int lWrist = findJoint("l_wrist"), rWrist = findJoint("r_wrist");
        if (lWrist >= 0) shaped[(size_t)lWrist].scale *= handScale;
        if (rWrist >= 0) shaped[(size_t)rWrist].scale *= handScale;

        // New rest world matrices for the shaped skeleton (before height scaling).
        std::vector<osg::Matrix> newWorlds((size_t)nJoint);
        for (int i = 0; i < nJoint; ++i)
        {
            const osgVerse::PlayerAnimation::JointBinding& j = shaped[(size_t)i];
            osg::Matrix local = localRestMatrix(j.rotation, j.translation, j.scale);
            int p = j.parent;
            newWorlds[(size_t)i] = (p >= 0 && p < i) ? (local * newWorlds[(size_t)p]) : local;
        }
        std::vector<osg::Matrix> deltas((size_t)nJoint);
        for (int i = 0; i < nJoint; ++i)
            deltas[(size_t)i] = _invBaseWorlds[(size_t)i] * newWorlds[(size_t)i];

        // Deform the bind mesh with the rest-skeleton delta (top-4 LBS).
        for (size_t i = 0; i < vCount; ++i)
        {
            osg::Vec3 p = _uniquePositions[i], out(0.0f, 0.0f, 0.0f);
            float wsum = 0.0f;
            for (int k = 0; k < 4; ++k)
            {
                int jid = (int)a.skinIndices[i * 4 + k];
                float w = a.skinWeights[i * 4 + k] / 65535.0f;
                if (w <= 0.0f || jid < 0 || jid >= nJoint) continue;
                out += (p * deltas[(size_t)jid]) * w;
                wsum += w;
            }
            _uniquePositions[i] = (wsum > 1e-6f) ? (out / wsum) : p;
        }

        // Fit the requested height and keep the lowest point on the floor.
        float minY = std::numeric_limits<float>::max(), maxY = -std::numeric_limits<float>::max();
        for (size_t i = 0; i < vCount; ++i)
        {
            minY = std::min(minY, _uniquePositions[i].y());
            if (a.basePositions[i].y() > 1.55f)
                maxY = std::max(maxY, _uniquePositions[i].y());
        }
        if (maxY <= minY)
        {
            for (size_t i = 0; i < vCount; ++i) maxY = std::max(maxY, _uniquePositions[i].y());
        }
        float targetHeight = b.get("height") * 0.01f;
        float scale = (maxY > minY + 1e-5f) ? (targetHeight / (maxY - minY)) : 1.0f;
        _poseScale = scale;
        float floorDy = -minY * scale;
        for (size_t i = 0; i < vCount; ++i)
        {
            osg::Vec3& p = _uniquePositions[i];
            p = osg::Vec3(p.x() * scale, p.y() * scale + floorDy, p.z() * scale);
        }

        // Bake the same uniform scale/floor offset into the rest skeleton and
        // produce matching inverse bind poses for OZZ skinning.
        _restJointBindings = shaped;
        for (int i = 0; i < nJoint; ++i)
        {
            osgVerse::PlayerAnimation::JointBinding& j = _restJointBindings[(size_t)i];
            j.translation *= scale;
            if (j.parent < 0) j.translation.y() += floorDy;
        }
        std::vector<osg::Matrix> finalWorlds((size_t)nJoint);
        _restInverseBindPoses.resize((size_t)nJoint);
        for (int i = 0; i < nJoint; ++i)
        {
            const osgVerse::PlayerAnimation::JointBinding& j = _restJointBindings[(size_t)i];
            osg::Matrix local = localRestMatrix(j.rotation, j.translation, j.scale);
            int p = j.parent;
            finalWorlds[(size_t)i] = (p >= 0 && p < i) ? (local * finalWorlds[(size_t)p]) : local;
            _restInverseBindPoses[(size_t)i] = osg::Matrix::inverse(finalWorlds[(size_t)i]);
        }
        headJoint = findJoint("c_head");
        _headDeformDelta = (headJoint >= 0)
                         ? (_invBaseWorlds[(size_t)headJoint] * finalWorlds[(size_t)headJoint])
                         : osg::Matrix::identity();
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
        if (_bodyEnabled)
        {
            ensureBodyData();
            applyBodySculpt();
        }
        if (_faceEnabled)
        {
            _faceEngine.applySemantic(_face, _uniquePositions);
            _faceEngine.applySculpt(_faceSculpt, _uniquePositions);
        }
        if (_bodyEnabled) applyBodySkeletonAndHeight();
        else { _headDeformDelta = osg::Matrix::identity(); _poseScale = 1.0f; }
        _baseUniquePositions = _uniquePositions;
        if (_poseOffsetsEnabled && _poseOffsetsCm.size() == vCount)
        {
            const float offsetScale = 0.01f * _poseScale;
            for (size_t i = 0; i < vCount; ++i)
                _uniquePositions[i] += _poseOffsetsCm[i] * offsetScale;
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

    void MhrMorphDeformer::refreshPoseCorrectives()
    {
        const MhrAsset& a = *_asset;
        const size_t vCount = (size_t)a.vertexCount;
        if (_baseUniquePositions.size() != vCount)
        { _dirty = true; return; }
        osg::Timer_t t0 = osg::Timer::instance()->tick();
        const bool apply = _poseOffsetsEnabled && _poseOffsetsCm.size() == vCount;
        const float offsetScale = 0.01f * _poseScale;
        for (size_t i = 0; i < vCount; ++i)
        {
            osg::Vec3 p = _baseUniquePositions[i];
            if (apply) p += _poseOffsetsCm[i] * offsetScale;
            _uniquePositions[i] = p;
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
        ++_generation; _dirty = false;
    }

    void MhrMorphDeformer::setPoseCorrectiveOffsets(const std::vector<osg::Vec3>& offsetsCm, bool enabled)
    {
        const bool wasEnabled = _poseOffsetsEnabled;
        _poseOffsetsCm = offsetsCm;
        _poseOffsetsEnabled = enabled && offsetsCm.size() == (size_t)_asset->vertexCount;
        if (_dirty || _baseUniquePositions.size() != (size_t)_asset->vertexCount)
        {
            if (_dirty) return;
            _dirty = true; return;
        }
        if (!wasEnabled && !_poseOffsetsEnabled) return;
        refreshPoseCorrectives();
    }

    void MhrMorphDeformer::clearPoseCorrectiveOffsets()
    {
        if (!_poseOffsetsEnabled && _poseOffsetsCm.empty()) return;
        _poseOffsetsCm.clear();
        _poseOffsetsEnabled = false;
        if (!_dirty && _baseUniquePositions.size() == (size_t)_asset->vertexCount)
            refreshPoseCorrectives();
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
