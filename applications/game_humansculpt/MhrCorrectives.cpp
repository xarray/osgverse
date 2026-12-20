#include "MhrCorrectives.h"
#include <osg/Timer>
#include <osgDB/Options>
#include <readerwriter/Utilities.h>
#include <3rdparty/picojson.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

namespace humansculpt
{
    namespace
    {
        inline uint16_t readU16(const unsigned char* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
        inline int16_t readI16(const unsigned char* p) { return (int16_t)readU16(p); }
        inline uint32_t readU32(const unsigned char* p)
        { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
        inline float readF32(const unsigned char* p) { float v; std::memcpy(&v, p, 4); return v; }

        const picojson::object* objectOf(const picojson::object& parent, const char* key)
        {
            picojson::object::const_iterator it = parent.find(key);
            if (it == parent.end() || !it->second.is<picojson::object>()) return NULL;
            return &it->second.get<picojson::object>();
        }

        const picojson::array* arrayOf(const picojson::object& parent, const char* key)
        {
            picojson::object::const_iterator it = parent.find(key);
            if (it == parent.end() || !it->second.is<picojson::array>()) return NULL;
            return &it->second.get<picojson::array>();
        }

        bool numberOf(const picojson::object& parent, const char* key, double& value)
        {
            picojson::object::const_iterator it = parent.find(key);
            if (it == parent.end() || !it->second.is<double>()) return false;
            value = it->second.get<double>(); return true;
        }

        bool readEntry(const picojson::object& arrays, const char* name,
                       const unsigned char* payload, size_t payloadSize,
                       const unsigned char*& ptr, size_t& bytes)
        {
            const picojson::object* entry = objectOf(arrays, name);
            double offset = 0, size = 0;
            if (!entry || !numberOf(*entry, "offset", offset) || !numberOf(*entry, "bytes", size))
                return false;
            if (offset < 0 || size < 0 || offset > (double)payloadSize ||
                size > (double)payloadSize || offset + size > (double)payloadSize)
                return false;
            ptr = payload + (size_t)offset; bytes = (size_t)size; return true;
        }
    }

    MhrPoseCorrectives::MhrPoseCorrectives()
        : _loaded(false), _hiddenCount(0), _featureCount(0), _jointCount(0), _vertexCount(0),
          _quantBits(0), _quantMax(0), _supportCount(0), _nonzeroComponents(0),
          _sparseEntryCount(0), _quantMaxErrorMm(0.0), _loadMs(0.0), _lastEvalMs(0.0),
          _totalEvalMs(0.0), _evals(0)
    {}

    bool MhrPoseCorrectives::load(const std::string& file, std::string* error)
    {
        _loaded = false;
        osg::Timer_t t0 = osg::Timer::instance()->tick();
        std::ifstream in(file.c_str(), std::ios::in | std::ios::binary);
        if (!in) { if (error) *error = "Cannot open " + file; return false; }
        std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)),
                                         std::istreambuf_iterator<char>());
        if (bytes.size() < 16 || std::memcmp(bytes.data(), "MHRP", 4) != 0)
        { if (error) *error = "Not a compact MHRP archive: " + file; return false; }
        uint32_t version = readU32(bytes.data() + 4);
        uint32_t headerSize = readU32(bytes.data() + 8);
        uint32_t payloadSize = readU32(bytes.data() + 12);
        if (version != 1 || 16 + (size_t)headerSize > bytes.size())
        { if (error) *error = "Unsupported or truncated MHRP header."; return false; }

        picojson::value parsed;
        std::string headerText((const char*)bytes.data() + 16, headerSize);
        std::string parseError = picojson::parse(parsed, headerText);
        if (!parseError.empty() || !parsed.is<picojson::object>())
        { if (error) *error = "Invalid MHRP JSON header: " + parseError; return false; }
        const picojson::object& header = parsed.get<picojson::object>();
        const picojson::object* arrays = objectOf(header, "arrays");
        double hiddenCount = 0, featureCount = 0, jointCount = 0, vertexCount = 0;
        double quantBits = 0, quantMax = 0, supportCount = 0, nonzero = 0, sparseCount = 0;
        double quantError = 0;
        if (!arrays ||
            !numberOf(header, "hiddenCount", hiddenCount) ||
            !numberOf(header, "featureCount", featureCount) ||
            !numberOf(header, "jointCount", jointCount) ||
            !numberOf(header, "vertexCount", vertexCount) ||
            !numberOf(header, "quantBits", quantBits) ||
            !numberOf(header, "quantMax", quantMax) ||
            !numberOf(header, "supportCount", supportCount) ||
            !numberOf(header, "nonzeroComponents", nonzero) ||
            !numberOf(header, "sparseEntryCount", sparseCount) ||
            !numberOf(header, "quantMaxErrorMm", quantError) ||
            quantBits <= 0 || quantBits > 8 || quantMax <= 0 ||
            featureCount != 750 || jointCount != 125 || hiddenCount <= 0)
        { if (error) *error = "Incomplete MHRP header metadata."; return false; }

        std::vector<unsigned char> payload;
        const size_t compressedOffset = 16 + (size_t)headerSize;
        if (!osgVerse::decompressData(bytes.data() + compressedOffset,
                                      bytes.size() - compressedOffset, payload) ||
            payload.size() != payloadSize)
        { if (error) *error = "Failed to decompress MHRP payload."; return false; }

        _hiddenCount = (int)hiddenCount; _featureCount = (int)featureCount;
        _jointCount = (int)jointCount; _vertexCount = (int)vertexCount;
        _quantBits = (int)quantBits; _quantMax = (int)quantMax;
        _supportCount = (int)supportCount; _nonzeroComponents = (int)nonzero;
        _sparseEntryCount = (int)sparseCount; _quantMaxErrorMm = quantError;

        const unsigned char *pHS = NULL, *pSc = NULL, *pVO = NULL, *pSO = NULL;
        const unsigned char *pSV = NULL, *pVX = NULL, *pVY = NULL, *pVZ = NULL;
        const unsigned char *pSPO = NULL, *pSPI = NULL, *pSPW = NULL;
        size_t bHS = 0, bSc = 0, bVO = 0, bSO = 0, bSV = 0, bVX = 0, bVY = 0, bVZ = 0;
        size_t bSPO = 0, bSPI = 0, bSPW = 0;
        bool ok = readEntry(*arrays, "hiddenSupport", payload.data(), payload.size(), pHS, bHS) &&
            readEntry(*arrays, "hiddenScales", payload.data(), payload.size(), pSc, bSc) &&
            readEntry(*arrays, "hiddenValueOffsets", payload.data(), payload.size(), pVO, bVO) &&
            readEntry(*arrays, "supportOffsets", payload.data(), payload.size(), pSO, bSO) &&
            readEntry(*arrays, "supportVertices", payload.data(), payload.size(), pSV, bSV) &&
            readEntry(*arrays, "valuesX", payload.data(), payload.size(), pVX, bVX) &&
            readEntry(*arrays, "valuesY", payload.data(), payload.size(), pVY, bVY) &&
            readEntry(*arrays, "valuesZ", payload.data(), payload.size(), pVZ, bVZ) &&
            readEntry(*arrays, "sparseOffsets", payload.data(), payload.size(), pSPO, bSPO) &&
            readEntry(*arrays, "sparseInputs", payload.data(), payload.size(), pSPI, bSPI) &&
            readEntry(*arrays, "sparseWeights", payload.data(), payload.size(), pSPW, bSPW);
        if (!ok ||
            bHS != (size_t)_hiddenCount * 2 || bSc != (size_t)_hiddenCount * 4 ||
            bVO != (size_t)_hiddenCount * 4 || bSO != (size_t)(_supportCount + 1) * 4 ||
            bVX != bVY || bVX != bVZ ||
            bSPO != (size_t)(_hiddenCount + 1) * 4 ||
            bSPI != (size_t)_sparseEntryCount * 2 || bSPW != (size_t)_sparseEntryCount * 4)
        { if (error) *error = "Malformed MHRP payload arrays."; return false; }

        _hiddenSupport.resize((size_t)_hiddenCount);
        _hiddenScale.resize((size_t)_hiddenCount);
        _valueOffset.resize((size_t)_hiddenCount);
        _supportOffset.resize((size_t)_supportCount + 1);
        _valuesX.resize((size_t)bVX); _valuesY.resize((size_t)bVX); _valuesZ.resize((size_t)bVX);
        _sparseOffset.resize((size_t)_hiddenCount + 1);
        _sparseInputs.resize((size_t)_sparseEntryCount);
        _sparseWeights.resize((size_t)_sparseEntryCount);
        for (int i = 0; i < _hiddenCount; ++i)
        {
            _hiddenSupport[(size_t)i] = readI16(pHS + (size_t)i * 2);
            _hiddenScale[(size_t)i] = readF32(pSc + (size_t)i * 4);
            _valueOffset[(size_t)i] = readU32(pVO + (size_t)i * 4);
            if (_hiddenSupport[(size_t)i] < -1 || _hiddenSupport[(size_t)i] >= _supportCount)
            { if (error) *error = "MHRP hidden support out of range."; return false; }
        }
        for (int i = 0; i <= _supportCount; ++i) _supportOffset[(size_t)i] = readU32(pSO + (size_t)i * 4);
        if (_supportOffset.empty() || _supportOffset.back() * 4 != (uint32_t)bSV)
        { if (error) *error = "MHRP support vertex count mismatch."; return false; }
        const uint32_t totalSupportVerts = _supportOffset.back();
        _supportVertices.resize((size_t)totalSupportVerts);
        for (size_t i = 0; i < (size_t)totalSupportVerts; ++i)
        {
            uint32_t v = readU32(pSV + i * 4);
            if ((int)v >= _vertexCount)
            { if (error) *error = "MHRP support vertex index out of range."; return false; }
            _supportVertices[i] = v;
        }
        for (int comp = 0; comp < _hiddenCount; ++comp)
        {
            int sid = (int)_hiddenSupport[(size_t)comp];
            if (sid < 0) continue;
            size_t supportLen = (size_t)(_supportOffset[(size_t)sid + 1] - _supportOffset[(size_t)sid]);
            if ((size_t)_valueOffset[(size_t)comp] + supportLen > (size_t)bVX)
            { if (error) *error = "MHRP value offset out of range."; return false; }
        }
        for (size_t i = 0; i < (size_t)bVX; ++i)
        {
            _valuesX[i] = (int8_t)pVX[i];
            _valuesY[i] = (int8_t)pVY[i];
            _valuesZ[i] = (int8_t)pVZ[i];
        }
        for (int i = 0; i <= _hiddenCount; ++i) _sparseOffset[(size_t)i] = readU32(pSPO + (size_t)i * 4);
        if (_sparseOffset.back() != (uint32_t)_sparseEntryCount)
        { if (error) *error = "MHRP sparse offsets mismatch."; return false; }
        for (int i = 0; i < _sparseEntryCount; ++i)
        {
            _sparseInputs[(size_t)i] = readU16(pSPI + (size_t)i * 2);
            _sparseWeights[(size_t)i] = readF32(pSPW + (size_t)i * 4);
            if (_sparseInputs[(size_t)i] >= _featureCount)
            { if (error) *error = "MHRP sparse feature index out of range."; return false; }
        }
        _verifyVertices.clear(); _verifyOffsets.clear();
        if (const picojson::array* vo = arrayOf(header, "verifyOffsets"))
        {
            for (size_t i = 0; i < vo->size(); ++i)
            {
                if (!vo->at(i).is<picojson::array>() || vo->at(i).get<picojson::array>().size() != 4)
                    continue;
                const picojson::array& a = vo->at(i).get<picojson::array>();
                _verifyVertices.push_back((int)a[0].get<double>());
                _verifyOffsets.push_back(osg::Vec3((float)a[1].get<double>(), (float)a[2].get<double>(),
                                                   (float)a[3].get<double>()));
            }
        }
        _file = file; _loaded = true;
        osg::Timer_t t1 = osg::Timer::instance()->tick();
        _loadMs = osg::Timer::instance()->delta_m(t0, t1);
        return true;
    }

    void MhrPoseCorrectives::evaluateFeatures(const float* features, std::vector<osg::Vec3>& offsetsCm)
    {
        offsetsCm.assign((size_t)_vertexCount, osg::Vec3(0.0f, 0.0f, 0.0f));
        if (!_loaded || features == NULL) return;
        osg::Timer_t t0 = osg::Timer::instance()->tick();
        std::vector<float> hidden((size_t)_hiddenCount, 0.0f);
        for (int row = 0; row < _hiddenCount; ++row)
        {
            uint32_t begin = _sparseOffset[(size_t)row], end = _sparseOffset[(size_t)row + 1];
            float acc = 0.0f;
            for (uint32_t k = begin; k < end; ++k)
                acc += _sparseWeights[k] * features[_sparseInputs[k]];
            hidden[(size_t)row] = acc;
        }
        const float invQ = 1.0f / (float)_quantMax;
        osg::Vec3* out = offsetsCm.data();
        const uint32_t* supportVerts = _supportVertices.data();
        const uint32_t* supportOffsets = _supportOffset.data();
        const int8_t* vx = _valuesX.data();
        const int8_t* vy = _valuesY.data();
        const int8_t* vz = _valuesZ.data();
        for (int comp = 0; comp < _hiddenCount; ++comp)
        {
            float h = hidden[(size_t)comp];
            int sid = (int)_hiddenSupport[(size_t)comp];
            if (h <= 0.0f || sid < 0) continue;
            float scale = h * _hiddenScale[(size_t)comp] * invQ;
            uint32_t off = _valueOffset[(size_t)comp];
            uint32_t begin = supportOffsets[sid], end = supportOffsets[sid + 1];
            const uint32_t* verts = supportVerts + begin;
            const int8_t* x = vx + off; const int8_t* y = vy + off; const int8_t* z = vz + off;
            for (uint32_t k = 0, n = end - begin; k < n; ++k)
            {
                osg::Vec3& p = out[verts[k]];
                p.x() += x[k] * scale; p.y() += y[k] * scale; p.z() += z[k] * scale;
            }
        }
        osg::Timer_t t1 = osg::Timer::instance()->tick();
        _lastEvalMs = osg::Timer::instance()->delta_m(t0, t1);
        _totalEvalMs += _lastEvalMs; ++_evals;
    }

    osg::Quat MhrPoseCorrectives::eulerXYZToQuat(float rx, float ry, float rz)
    {
        float sr = std::sin(rx * 0.5f), cr = std::cos(rx * 0.5f);
        float sp = std::sin(ry * 0.5f), cp = std::cos(ry * 0.5f);
        float sy = std::sin(rz * 0.5f), cy = std::cos(rz * 0.5f);
        return osg::Quat(sr * cp * cy - cr * sp * sy,
                         cr * sp * cy + sr * cp * sy,
                         cr * cp * sy - sr * sp * cy,
                         cr * cp * cy + sr * sp * sy);
    }

    void MhrPoseCorrectives::makeTestEulerAngles(int jointCount, std::vector<float>& eulerXYZ)
    {
        eulerXYZ.assign((size_t)jointCount * 3, 0.0f);
        for (int i = 0; i < jointCount; ++i)
        {
            eulerXYZ[(size_t)i * 3 + 0] = 0.25f * std::sin((float)i * 1.1f);
            eulerXYZ[(size_t)i * 3 + 1] = 0.20f * std::cos((float)i * 0.7f);
            eulerXYZ[(size_t)i * 3 + 2] = 0.15f * std::sin((float)i * 0.3f);
        }
    }

    void MhrPoseCorrectives::buildFeaturesFromEuler(const float* eulerXYZ, int jointCount,
                                                    std::vector<float>& features)
    {
        features.assign(750, 0.0f);
        for (int i = 0; i < 125 && i < jointCount; ++i)
        {
            float rx = eulerXYZ[(size_t)i * 3 + 0], ry = eulerXYZ[(size_t)i * 3 + 1],
                  rz = eulerXYZ[(size_t)i * 3 + 2];
            float cx = std::cos(rx), cy = std::cos(ry), cz = std::cos(rz);
            float sx = std::sin(rx), sy = std::sin(ry), sz = std::sin(rz);
            float* f = &features[(size_t)i * 6];
            f[0] = cy * cz - 1.0f;
            f[1] = cy * sz;
            f[2] = -sy;
            f[3] = -cx * sz + sx * sy * cz;
            f[4] = cx * cz + sx * sy * sz - 1.0f;
            f[5] = sx * cy;
        }
    }

    void MhrPoseCorrectives::computeFeatures(const std::vector<osg::Quat>& localRotations,
                                             const std::vector<osg::Quat>& jointPrerotations,
                                             std::vector<float>& features) const
    {
        features.assign(750, 0.0f);
        for (int i = 0; i < 125; ++i)
        {
            int j = i + 2;
            if (j >= (int)localRotations.size() || j >= (int)jointPrerotations.size()) continue;
            osg::Quat local = localRotations[(size_t)j];
            float len = local.length();
            if (!(len > 1e-8f)) continue;
            local = osg::Quat(local.x() / len, local.y() / len, local.z() / len, local.w() / len);
            osg::Quat pre = jointPrerotations[(size_t)j];
            float pl = pre.length();
            if (!(pl > 1e-8f)) continue;
            pre = osg::Quat(pre.x() / pl, pre.y() / pl, pre.z() / pl, pre.w() / pl);
            osg::Quat delta = pre.conj() * local;
            float dl = delta.length(); if (!(dl > 1e-8f)) continue;
            float x = delta.x() / dl, y = delta.y() / dl, z = delta.z() / dl, w = delta.w() / dl;
            float r00 = 1.0f - 2.0f * (y * y + z * z);
            float r10 = 2.0f * (x * y + z * w);
            float r20 = 2.0f * (x * z - y * w);
            float r21 = 2.0f * (y * z + x * w);
            float r22 = 1.0f - 2.0f * (x * x + y * y);
            float sinPitch = std::max(-1.0f, std::min(1.0f, -r20));
            float pitch = std::asin(sinPitch), roll, yaw;
            if (std::fabs(sinPitch) < 0.99999f)
            {
                roll = std::atan2(r21, r22);
                yaw = std::atan2(r10, r00);
            }
            else
            {
                roll = std::atan2(-2.0f * (y * z - x * w),
                                  1.0f - 2.0f * (x * x + y * y));
                yaw = 0.0f;
            }
            float cx = std::cos(roll), cy = std::cos(pitch), cz = std::cos(yaw);
            float sx = std::sin(roll), sy = std::sin(pitch), sz = std::sin(yaw);
            float* f = &features[(size_t)i * 6];
            f[0] = cy * cz - 1.0f;
            f[1] = cy * sz;
            f[2] = -sy;
            f[3] = -cx * sz + sx * sy * cz;
            f[4] = cx * cz + sx * sy * sz - 1.0f;
            f[5] = sx * cy;
        }
    }

    void MhrPoseCorrectives::extractLocalRotations(const std::vector<osg::Matrix>& modelMatrices,
                                                   const std::vector<int16_t>& parents,
                                                   std::vector<osg::Quat>& localRotations)
    {
        const int n = (int)modelMatrices.size();
        localRotations.assign((size_t)n, osg::Quat());
        for (int j = 0; j < n; ++j)
        {
            osg::Vec3 t, s; osg::Quat q, so;
            if (parents[(size_t)j] >= 0 && parents[(size_t)j] < n)
            {
                osg::Matrix local = modelMatrices[(size_t)j]
                                  * osg::Matrix::inverse(modelMatrices[(size_t)parents[(size_t)j]]);
                local.decompose(t, q, s, so);
            }
            else
                modelMatrices[(size_t)j].decompose(t, q, s, so);
            float len = q.length();
            if (len > 1e-8f) q = osg::Quat(q.x() / len, q.y() / len, q.z() / len, q.w() / len);
            localRotations[(size_t)j] = q;
        }
    }

    bool MhrPoseCorrectives::getVerifyOffsets(std::vector<int>& vertices, std::vector<osg::Vec3>& offsetsCm) const
    {
        vertices = _verifyVertices; offsetsCm = _verifyOffsets;
        return !vertices.empty();
    }
}
