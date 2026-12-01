/*
 * Spark RAD / RADC (RADiance field) gaussian splat reader for osgVerse.
 *
 * Format reference: https://github.com/sparkjsdev/spark (rust/spark-lib/src/rad.rs)
 *  - .rad  : "RAD0" | u32 jsonLength | json meta | padding | [inline chunks]
 *  - .radc : "RADC" | u32 jsonLength | json chunk meta | padding | u64 payloadBytes | payload
 *
 * A chunk payload is a set of properties. Each property stores a column-major
 * (splat-major) array, optionally raw-deflate compressed ("gz"):
 *   center(3), alpha(1), rgb(3), scales(3), orientation(3/4),
 *   sh1(9), sh2(15), sh3(21), sh*_code(9/15/21), sh_label(1),
 *   child_count(1), child_start(1)
 *
 * Spark LoD files store an interior proxy node for every merged splat, so the
 * file is paged/streamed in Spark. Here chunks are decoded one by one and only
 * the requested nodes (leaf splats by default) are appended to the IR, which
 * keeps the peak memory proportional to the loaded splats instead of the tree.
 */

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#include <zlib.h>

#include "gf/core/gauss_ir.h"
#include "3rdparty/picojson.h"

namespace
{
    const uint32_t RAD_MAGIC = 0x30444152;       // 'RAD0'
    const uint32_t RAD_CHUNK_MAGIC = 0x43444152; // 'RADC'
    const float SH_C0 = 0.28209479177387814f;

    inline uint16_t readU16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
    inline uint32_t readU32(const uint8_t* p)
    { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
    inline uint64_t readU64(const uint8_t* p)
    { return (uint64_t)readU32(p) | ((uint64_t)readU32(p + 4) << 32); }
    inline size_t roundUp8(size_t s) { return (s + 7) & ~(size_t)7; }

    static float halfToFloat(uint16_t h)
    {
        uint32_t sign = (h >> 15) & 0x1, exp = (h >> 10) & 0x1F, mant = h & 0x3FF;
        if (exp == 0) { if (mant == 0) return sign ? -0.0f : 0.0f; return (sign ? -1.0f : 1.0f) * (mant / 1024.0f) * powf(2.0f, -14.0f); }
        if (exp == 31) { return mant == 0 ? (sign ? -INFINITY : INFINITY) : NAN; }
        return (sign ? -1.0f : 1.0f) * (1.0f + mant / 1024.0f) * powf(2.0f, (int)exp - 15);
    }

    static bool inflateWithWinBits(const uint8_t* data, size_t size, int winBits, std::vector<uint8_t>& out)
    {
        z_stream zs; memset(&zs, 0, sizeof(zs));
        if (inflateInit2(&zs, winBits) != Z_OK) return false;
        zs.next_in = (Bytef*)data; zs.avail_in = (uInt)size;
        out.clear(); out.resize(std::max<size_t>(size * 4, 1024));
        int ret = Z_OK; size_t written = 0;
        while (ret == Z_OK || ret == Z_BUF_ERROR)
        {
            if (written == out.size()) out.resize(out.size() * 2);
            zs.next_out = out.data() + written; zs.avail_out = (uInt)(out.size() - written);
            ret = inflate(&zs, Z_FINISH);
            written = out.size() - zs.avail_out;
            if (ret == Z_STREAM_END) break;
            if (ret != Z_OK && ret != Z_BUF_ERROR) break;
        }
        inflateEnd(&zs);
        if (ret != Z_STREAM_END) return false;
        out.resize(written); return true;
    }

    // Spark uses raw deflate (flate2 DeflateEncoder), but be tolerant to zlib/gzip wrappers
    static bool decompressData(const uint8_t* data, size_t size, std::vector<uint8_t>& out)
    {
        if (inflateWithWinBits(data, size, -15, out)) return true;
        if (inflateWithWinBits(data, size, 15, out)) return true;
        if (inflateWithWinBits(data, size, 47, out)) return true;
        return false;
    }

    struct RadProperty
    {
        std::string name, encoding, compression;
        uint64_t offset = 0, bytes = 0;
        bool hasMin = false, hasMax = false; float minv = 0.0f, maxv = 0.0f;
    };

    struct RadChunkMeta
    {
        int version = 0;
        uint64_t base = 0, count = 0, payloadBytes = 0;
        int maxSh = 0; bool lodTree = false;
        std::vector<RadProperty> props;
    };

    struct RadChunkRange
    {
        uint64_t offset = 0, bytes = 0;
        std::string filename;
    };

    struct RadMeta
    {
        int version = 0; std::string type;
        uint64_t count = 0, chunkSize = 0;
        int maxSh = 0; bool lodTree = false;
        std::vector<RadChunkRange> chunks;
    };

    // ---------------------------------------------------------------------
    // picojson helpers
    // ---------------------------------------------------------------------
    static std::string jsonString(const picojson::value& v, const char* key, const std::string& def = "")
    {
        if (!v.is<picojson::object>()) return def;
        const picojson::object& o = v.get<picojson::object>();
        picojson::object::const_iterator it = o.find(key);
        if (it == o.end() || !it->second.is<std::string>()) return def;
        return it->second.get<std::string>();
    }

    static bool jsonNumber(const picojson::value& v, const char* key, double& out)
    {
        if (!v.is<picojson::object>()) return false;
        const picojson::object& o = v.get<picojson::object>();
        picojson::object::const_iterator it = o.find(key);
        if (it == o.end() || !it->second.is<double>()) return false;
        out = it->second.get<double>(); return true;
    }

    static bool jsonBool(const picojson::value& v, const char* key, bool def)
    {
        if (!v.is<picojson::object>()) return def;
        const picojson::object& o = v.get<picojson::object>();
        picojson::object::const_iterator it = o.find(key);
        if (it == o.end() || !it->second.is<bool>()) return def;
        return it->second.get<bool>();
    }

    // ---------------------------------------------------------------------
    // Column-major decoders. All return values ordered as [splat * dims + d]
    // ---------------------------------------------------------------------
    static bool decodeF32(const uint8_t* data, size_t bytes, size_t dims, size_t count, std::vector<float>& out)
    {
        if (bytes < dims * count * 4) return false;
        out.resize(dims * count);
        for (size_t i = 0; i < count; ++i)
            for (size_t d = 0; d < dims; ++d)
            {
                float value = 0.0f;
                memcpy(&value, data + (d * count + i) * 4, 4); out[i * dims + d] = value;
            }
        return true;
    }

    static bool decodeF16(const uint8_t* data, size_t bytes, size_t dims, size_t count, std::vector<float>& out)
    {
        if (bytes < dims * count * 2) return false;
        out.resize(dims * count);
        for (size_t i = 0; i < count; ++i)
            for (size_t d = 0; d < dims; ++d)
                out[i * dims + d] = halfToFloat(readU16(data + (d * count + i) * 2));
        return true;
    }

    static bool decodeF32LeBytes(const uint8_t* data, size_t bytes, size_t dims, size_t count, std::vector<float>& out)
    {
        size_t stride = dims * count; if (bytes < stride * 4) return false;
        out.resize(dims * count);
        for (size_t i = 0; i < count; ++i)
            for (size_t d = 0; d < dims; ++d)
            {
                size_t index = d * count + i; uint8_t b[4];
                for (int k = 0; k < 4; ++k) b[k] = data[index + stride * k];
                float value = 0.0f; memcpy(&value, b, 4); out[i * dims + d] = value;
            }
        return true;
    }

    static bool decodeF16LeBytes(const uint8_t* data, size_t bytes, size_t dims, size_t count, std::vector<float>& out)
    {
        size_t stride = dims * count; if (bytes < stride * 2) return false;
        out.resize(dims * count);
        for (size_t i = 0; i < count; ++i)
            for (size_t d = 0; d < dims; ++d)
            {
                size_t index = d * count + i; uint8_t b[2];
                for (int k = 0; k < 2; ++k) b[k] = data[index + stride * k];
                out[i * dims + d] = halfToFloat(readU16(b));
            }
        return true;
    }

    static bool decodeR8(const uint8_t* data, size_t bytes, size_t dims, size_t count,
                         float minv, float maxv, std::vector<float>& out)
    {
        if (bytes < dims * count) return false;
        out.resize(dims * count);
        for (size_t i = 0; i < count; ++i)
            for (size_t d = 0; d < dims; ++d)
                out[i * dims + d] = (data[d * count + i] / 255.0f) * (maxv - minv) + minv;
        return true;
    }

    static bool decodeR8Delta(const uint8_t* data, size_t bytes, size_t dims, size_t count,
                              float minv, float maxv, std::vector<float>& out)
    {
        if (bytes < dims * count) return false;
        out.resize(dims * count);
        std::vector<uint8_t> last(dims, 0);
        for (size_t i = 0; i < count; ++i)
            for (size_t d = 0; d < dims; ++d)
            {
                uint8_t value = (uint8_t)(last[d] + data[d * count + i]); last[d] = value;
                out[i * dims + d] = (value / 255.0f) * (maxv - minv) + minv;
            }
        return true;
    }

    static bool decodeS8(const uint8_t* data, size_t bytes, size_t dims, size_t count,
                         float maxv, std::vector<float>& out)
    {
        if (bytes < dims * count) return false;
        out.resize(dims * count);
        for (size_t i = 0; i < count; ++i)
            for (size_t d = 0; d < dims; ++d)
                out[i * dims + d] = (((int8_t)data[d * count + i]) / 127.0f) * maxv;
        return true;
    }

    static bool decodeS8Delta(const uint8_t* data, size_t bytes, size_t dims, size_t count,
                              float maxv, std::vector<float>& out)
    {
        if (bytes < dims * count) return false;
        out.resize(dims * count);
        std::vector<uint8_t> last(dims, 0);
        for (size_t i = 0; i < count; ++i)
            for (size_t d = 0; d < dims; ++d)
            {
                uint8_t value = (uint8_t)(last[d] + data[d * count + i]); last[d] = value;
                out[i * dims + d] = (((int8_t)value) / 127.0f) * maxv;
            }
        return true;
    }

    static float decodeScale8(uint8_t value, float lnMin, float lnMax)
    {
        if (value == 0) return 0.0f;
        float step = (lnMax - lnMin) / 254.0f;
        return expf(lnMin + (value - 1) * step);
    }

    static bool decodeLn0R8(const uint8_t* data, size_t bytes, size_t dims, size_t count,
                            float minv, float maxv, std::vector<float>& out)
    {
        if (bytes < dims * count) return false;
        out.resize(dims * count);
        for (size_t i = 0; i < count; ++i)
            for (size_t d = 0; d < dims; ++d)
                out[i * dims + d] = decodeScale8(data[d * count + i], minv, maxv);
        return true;
    }

    static bool decodeLnF16(const uint8_t* data, size_t bytes, size_t dims, size_t count, std::vector<float>& out)
    {
        if (bytes < dims * count * 2) return false;
        out.resize(dims * count);
        for (size_t i = 0; i < count; ++i)
            for (size_t d = 0; d < dims; ++d)
                out[i * dims + d] = expf(halfToFloat(readU16(data + (d * count + i) * 2)));
        return true;
    }

    // 3 bytes per splat: octahedral axis (2x8bit) + rotation angle (8bit). Outputs xyzw.
    static bool decodeQuatOct88R8(const uint8_t* data, size_t bytes, size_t count, std::vector<float>& out)
    {
        if (bytes < count * 3) return false;
        out.resize(count * 4);
        for (size_t i = 0; i < count; ++i)
        {
            const uint8_t* p = data + i * 3;
            float x = p[0] / 255.0f * 2.0f - 1.0f, y = p[1] / 255.0f * 2.0f - 1.0f;
            float z = 1.0f - fabsf(x) - fabsf(y), t = std::max(-z, 0.0f);
            x = (x >= 0.0f) ? (x - t) : (x + t); y = (y >= 0.0f) ? (y - t) : (y + t);
            float len = sqrtf(x * x + y * y + z * z);
            if (len < 1e-8f) { x = 1.0f; y = 0.0f; z = 0.0f; len = 1.0f; }
            float halfTheta = p[2] / 255.0f * 0.5f * 3.14159265358979323846f;
            float s = sinf(halfTheta), w = cosf(halfTheta);
            out[i * 4 + 0] = x / len * s; out[i * 4 + 1] = y / len * s;
            out[i * 4 + 2] = z / len * s; out[i * 4 + 3] = w;
        }
        return true;
    }

    static size_t encodingCount(const std::string& enc, size_t bytes, size_t dims)
    {
        if (enc == "oct88r8") return bytes / 3;
        if (enc == "u16") return bytes / (2 * dims);
        if (enc == "u32") return bytes / (4 * dims);
        size_t elem = (enc == "f32" || enc == "f32_lebytes") ? 4
                    : (enc == "f16" || enc == "f16_lebytes" || enc == "ln_f16") ? 2 : 1;
        if (!elem || !dims) return 0;
        return bytes / (elem * dims);
    }

    // One decoded chunk (temporary; chunk size is small, e.g. 64K splats)
    struct DecodedChunk
    {
        size_t count = 0;
        bool lodTree = false;
        std::vector<float> center, alpha, rgb, scale, quat;
        std::vector<float> sh1, sh2, sh3;
        std::vector<float> sh1Code, sh2Code, sh3Code;
        std::vector<uint16_t> childCount;
        std::vector<uint32_t> shLabel;
    };

    static bool decodeShProperty(const RadProperty& prop, const std::vector<uint8_t>& data,
                                 size_t elements, size_t count, std::vector<float>& out)
    {
        const uint8_t* p = data.data(); size_t n = data.size();
        if (prop.encoding == "f32") return decodeF32(p, n, elements, count, out);
        if (prop.encoding == "f16") return decodeF16(p, n, elements, count, out);
        if (prop.encoding == "r8") return decodeR8(p, n, elements, count, prop.minv, prop.maxv, out);
        if (prop.encoding == "r8_delta") return decodeR8Delta(p, n, elements, count, prop.minv, prop.maxv, out);
        if (prop.encoding == "s8") return decodeS8(p, n, elements, count, prop.maxv, out);
        if (prop.encoding == "s8_delta") return decodeS8Delta(p, n, elements, count, prop.maxv, out);
        return false;
    }

    static bool decodeChunkProperty(const RadProperty& prop, const std::vector<uint8_t>& payload,
                                    size_t count, DecodedChunk& chunk, std::string& error)
    {
        std::vector<uint8_t> decompressed;
        const std::vector<uint8_t>* dataPtr = &payload;
        if (prop.compression == "gz")
        {
            if (!decompressData(payload.data(), payload.size(), decompressed))
                { error = "failed to decompress property '" + prop.name + "'"; return false; }
            dataPtr = &decompressed;
        }

        const std::vector<uint8_t>& data = *dataPtr;
        const uint8_t* p = data.data(); size_t n = data.size();
        size_t dims = 0, propCount = count;
        if (prop.name == "center" || prop.name == "rgb" || prop.name == "scales") dims = 3;
        else if (prop.name == "alpha" || prop.name == "sh_label" ||
                 prop.name == "child_count" || prop.name == "child_start") dims = 1;
        else if (prop.name == "orientation") dims = 3;
        else if (prop.name == "sh1" || prop.name == "sh1_code") dims = 9;
        else if (prop.name == "sh2" || prop.name == "sh2_code") dims = 15;
        else if (prop.name == "sh3" || prop.name == "sh3_code") dims = 21;
        else { return true; }  // unknown property: ignore for forward compatibility

        bool isCode = prop.name.find("_code") != std::string::npos;
        if (isCode) propCount = encodingCount(prop.encoding, n, dims);
        else if (prop.name == "orientation" && prop.encoding == "oct88r8") propCount = n / 3;

        if (propCount == 0) { error = "empty property '" + prop.name + "'"; return false; }
        bool needsMin = (prop.encoding == "r8" || prop.encoding == "r8_delta" || prop.encoding == "ln_0r8");
        bool needsMax = needsMin || prop.encoding == "s8" || prop.encoding == "s8_delta";
        if (needsMin && !prop.hasMin) { error = "property '" + prop.name + "' is missing 'min'"; return false; }
        if (needsMax && !prop.hasMax) { error = "property '" + prop.name + "' is missing 'max'"; return false; }

        bool ok = true;
        if (prop.name == "center")
        {
            if (prop.encoding == "f32") ok = decodeF32(p, n, 3, propCount, chunk.center);
            else if (prop.encoding == "f16") ok = decodeF16(p, n, 3, propCount, chunk.center);
            else if (prop.encoding == "f32_lebytes") ok = decodeF32LeBytes(p, n, 3, propCount, chunk.center);
            else if (prop.encoding == "f16_lebytes") ok = decodeF16LeBytes(p, n, 3, propCount, chunk.center);
            else ok = false;
        }
        else if (prop.name == "alpha")
        {
            if (prop.encoding == "f32") ok = decodeF32(p, n, 1, propCount, chunk.alpha);
            else if (prop.encoding == "f16") ok = decodeF16(p, n, 1, propCount, chunk.alpha);
            else if (prop.encoding == "r8") ok = decodeR8(p, n, 1, propCount, prop.minv, prop.maxv, chunk.alpha);
            else ok = false;
        }
        else if (prop.name == "rgb")
        {
            if (prop.encoding == "f32") ok = decodeF32(p, n, 3, propCount, chunk.rgb);
            else if (prop.encoding == "f16") ok = decodeF16(p, n, 3, propCount, chunk.rgb);
            else if (prop.encoding == "r8") ok = decodeR8(p, n, 3, propCount, prop.minv, prop.maxv, chunk.rgb);
            else if (prop.encoding == "r8_delta") ok = decodeR8Delta(p, n, 3, propCount, prop.minv, prop.maxv, chunk.rgb);
            else ok = false;
        }
        else if (prop.name == "scales")
        {
            if (prop.encoding == "f32") ok = decodeF32(p, n, 3, propCount, chunk.scale);
            else if (prop.encoding == "ln_f16") ok = decodeLnF16(p, n, 3, propCount, chunk.scale);
            else if (prop.encoding == "ln_0r8") ok = decodeLn0R8(p, n, 3, propCount, prop.minv, prop.maxv, chunk.scale);
            else ok = false;
        }
        else if (prop.name == "orientation")
        {
            if (prop.encoding == "oct88r8") ok = decodeQuatOct88R8(p, n, propCount, chunk.quat);
            else
            {
                std::vector<float> xyz;
                if (prop.encoding == "f32") ok = decodeF32(p, n, 3, propCount, xyz);
                else if (prop.encoding == "f16") ok = decodeF16(p, n, 3, propCount, xyz);
                else ok = false;
                if (ok)
                {
                    chunk.quat.resize(propCount * 4);
                    for (size_t i = 0; i < propCount; ++i)
                    {
                        float x = xyz[i * 3 + 0], y = xyz[i * 3 + 1], z = xyz[i * 3 + 2];
                        chunk.quat[i * 4 + 0] = x; chunk.quat[i * 4 + 1] = y; chunk.quat[i * 4 + 2] = z;
                        chunk.quat[i * 4 + 3] = sqrtf(std::max(0.0f, 1.0f - x * x - y * y - z * z));
                    }
                }
            }
        }
        else if (prop.name == "child_count")
        {
            if (prop.encoding != "u16" || n < propCount * 2) ok = false;
            else
            {
                chunk.childCount.resize(propCount);
                for (size_t i = 0; i < propCount; ++i) chunk.childCount[i] = readU16(p + i * 2);
            }
        }
        else if (prop.name == "child_start")
            ok = (prop.encoding == "u32" && n >= propCount * 4);  // not needed for flat rendering
        else if (prop.name == "sh_label")
        {
            if (prop.encoding == "u16")
            {
                if (n < propCount * 2) ok = false;
                else { chunk.shLabel.resize(propCount); for (size_t i = 0; i < propCount; ++i) chunk.shLabel[i] = readU16(p + i * 2); }
            }
            else if (prop.encoding == "u32")
            {
                if (n < propCount * 4) ok = false;
                else { chunk.shLabel.resize(propCount); for (size_t i = 0; i < propCount; ++i) chunk.shLabel[i] = readU32(p + i * 4); }
            }
            else ok = false;
        }
        else if (prop.name == "sh1") ok = decodeShProperty(prop, data, 9, propCount, chunk.sh1);
        else if (prop.name == "sh2") ok = decodeShProperty(prop, data, 15, propCount, chunk.sh2);
        else if (prop.name == "sh3") ok = decodeShProperty(prop, data, 21, propCount, chunk.sh3);
        else if (prop.name == "sh1_code") ok = decodeShProperty(prop, data, 9, propCount, chunk.sh1Code);
        else if (prop.name == "sh2_code") ok = decodeShProperty(prop, data, 15, propCount, chunk.sh2Code);
        else if (prop.name == "sh3_code") ok = decodeShProperty(prop, data, 21, propCount, chunk.sh3Code);

        if (!ok) { error = "failed to decode property '" + prop.name + "' (" + prop.encoding + ")"; return false; }
        return true;
    }

    static bool parseChunkMeta(const std::string& json, RadChunkMeta& meta, std::string& error)
    {
        picojson::value root; std::string err = picojson::parse(root, json);
        if (!err.empty() || !root.is<picojson::object>())
            { error = "invalid RADC json: " + err; return false; }

        double v = 0.0;
        if (jsonNumber(root, "version", v)) meta.version = (int)v;
        if (meta.version != 1) { error = "unsupported RADC chunk version"; return false; }
        if (jsonNumber(root, "base", v)) meta.base = (uint64_t)v;
        if (jsonNumber(root, "count", v)) meta.count = (uint64_t)v;
        if (jsonNumber(root, "payloadBytes", v)) meta.payloadBytes = (uint64_t)v;
        if (jsonNumber(root, "maxSh", v)) meta.maxSh = (int)v;
        meta.lodTree = jsonBool(root, "lodTree", false);

        const picojson::object& o = root.get<picojson::object>();
        picojson::object::const_iterator it = o.find("properties");
        if (it != o.end() && it->second.is<picojson::array>())
        {
            const picojson::array& arr = it->second.get<picojson::array>();
            for (size_t i = 0; i < arr.size(); ++i)
            {
                RadProperty prop;
                prop.name = jsonString(arr[i], "property");
                prop.encoding = jsonString(arr[i], "encoding");
                prop.compression = jsonString(arr[i], "compression");
                if (jsonNumber(arr[i], "offset", v)) prop.offset = (uint64_t)v;
                if (jsonNumber(arr[i], "bytes", v)) prop.bytes = (uint64_t)v;
                if (jsonNumber(arr[i], "min", v)) { prop.hasMin = true; prop.minv = (float)v; }
                if (jsonNumber(arr[i], "max", v)) { prop.hasMax = true; prop.maxv = (float)v; }
                if (prop.name.empty()) continue;
                meta.props.push_back(prop);
            }
        }
        if (meta.count == 0) { error = "RADC chunk has no splats"; return false; }
        return true;
    }

    static bool parseRadMeta(const std::string& json, RadMeta& meta, std::string& error)
    {
        picojson::value root; std::string err = picojson::parse(root, json);
        if (!err.empty() || !root.is<picojson::object>())
            { error = "invalid RAD json: " + err; return false; }

        double v = 0.0;
        if (jsonNumber(root, "version", v)) meta.version = (int)v;
        if (meta.version != 1) { error = "unsupported RAD version"; return false; }
        meta.type = jsonString(root, "type", "gsplat");
        if (meta.type != "gsplat") { error = "unsupported RAD type: " + meta.type; return false; }
        if (jsonNumber(root, "count", v)) meta.count = (uint64_t)v;
        if (jsonNumber(root, "maxSh", v)) meta.maxSh = (int)v;
        if (jsonNumber(root, "chunkSize", v)) meta.chunkSize = (uint64_t)v;
        meta.lodTree = jsonBool(root, "lodTree", false);

        const picojson::object& o = root.get<picojson::object>();
        picojson::object::const_iterator it = o.find("chunks");
        if (it != o.end() && it->second.is<picojson::array>())
        {
            const picojson::array& arr = it->second.get<picojson::array>();
            for (size_t i = 0; i < arr.size(); ++i)
            {
                RadChunkRange range;
                if (jsonNumber(arr[i], "offset", v)) range.offset = (uint64_t)v;
                if (jsonNumber(arr[i], "bytes", v)) range.bytes = (uint64_t)v;
                range.filename = jsonString(arr[i], "filename");
                meta.chunks.push_back(range);
            }
        }
        if (meta.count == 0 || meta.chunks.empty())
            { error = "RAD header has no splats or chunks"; return false; }
        return true;
    }

    static bool decodeChunk(const std::vector<uint8_t>& bytes, uint64_t baseOrigin,
                            DecodedChunk& chunk, std::string& error)
    {
        if (bytes.size() < 8) { error = "RADC chunk too small"; return false; }
        if (readU32(bytes.data()) != RAD_CHUNK_MAGIC) { error = "invalid RADC magic"; return false; }

        size_t jsonLen = readU32(bytes.data() + 4);
        size_t metaEnd = 8 + roundUp8(jsonLen);
        if (bytes.size() < metaEnd + 8) { error = "RADC chunk header truncated"; return false; }

        RadChunkMeta meta;
        if (!parseChunkMeta(std::string((const char*)bytes.data() + 8, jsonLen), meta, error)) return false;

        uint64_t payloadBytes = readU64(bytes.data() + metaEnd);
        size_t payloadStart = metaEnd + 8;
        if (bytes.size() < payloadStart + payloadBytes) { error = "RADC chunk payload truncated"; return false; }
        if (meta.base < baseOrigin) { error = "invalid RADC chunk base"; return false; }

        chunk.count = (size_t)meta.count; chunk.lodTree = meta.lodTree;
        for (size_t i = 0; i < meta.props.size(); ++i)
        {
            const RadProperty& prop = meta.props[i];
            if (prop.offset + prop.bytes > payloadBytes)
                { error = "RADC property '" + prop.name + "' out of range"; return false; }

            std::vector<uint8_t> raw(bytes.begin() + payloadStart + prop.offset,
                                     bytes.begin() + payloadStart + prop.offset + prop.bytes);
            if (!decodeChunkProperty(prop, raw, chunk.count, chunk, error)) return false;
        }
        return true;
    }

    static bool readWholeFile(const std::string& fileName, std::vector<uint8_t>& out)
    {
        std::ifstream in(fileName.c_str(), std::ios::in | std::ios::binary);
        if (!in) return false;
        in.seekg(0, std::ios::end); std::streamoff size = in.tellg();
        if (size <= 0) return false;
        in.seekg(0, std::ios::beg); out.resize((size_t)size);
        in.read((char*)out.data(), size); return in.good() || in.eof();
    }

    static std::string joinPath(const std::string& prefix, const std::string& name)
    { return prefix.empty() ? name : (prefix + "/" + name); }

    struct AppendState
    {
        size_t total = 0;
        size_t shDim = 0;         // 0, 9, 24 or 45
        bool done = false;
    };

    // Append the splats of one chunk to IR. Interior LoD proxies are skipped
    // unless `includeLOD` is set, so only real splats are uploaded to the GPU.
    static bool appendChunk(DecodedChunk& chunk, bool includeLOD, size_t maxSplats,
                            const std::vector<float>& code1, const std::vector<float>& code2,
                            const std::vector<float>& code3, AppendState& state,
                            gf::GaussianCloudIR& ir, std::string& error)
    {
        bool filterLod = chunk.lodTree && !includeLOD && !chunk.childCount.empty();
        bool hasSh1 = chunk.sh1.size() >= chunk.count * 9 || !code1.empty();
        bool hasSh2 = chunk.sh2.size() >= chunk.count * 15 || !code2.empty();
        bool hasSh3 = chunk.sh3.size() >= chunk.count * 21 || !code3.empty();
        size_t shDim = (hasSh1 ? 9 : 0) + (hasSh2 ? 15 : 0) + (hasSh3 ? 21 : 0);
        if (state.total > 0 && shDim != state.shDim)
            { error = "inconsistent SH layout between RAD chunks"; return false; }
        state.shDim = shDim;

        // Pass 1: build the keep mask (and apply the optional splat budget)
        std::vector<char> mask(chunk.count, 0); size_t kept = 0;
        for (size_t i = 0; i < chunk.count; ++i)
        {
            if (filterLod && (i >= chunk.childCount.size() || chunk.childCount[i] != 0)) continue;
            if (maxSplats > 0 && state.total + kept >= maxSplats) { state.done = true; break; }
            mask[i] = 1; ++kept;
        }
        if (!kept) return true;
        if (chunk.center.size() < chunk.count * 3 || chunk.rgb.size() < chunk.count * 3 ||
            chunk.scale.size() < chunk.count * 3 || chunk.quat.size() < chunk.count * 4)
            { error = "RADC chunk is missing required properties"; return false; }

        // Pass 2: resize and fill in one go to avoid per-splat push_back overhead
        size_t posOffset = ir.positions.size(), shOffset = ir.sh.size();
        ir.positions.resize(posOffset + kept * 3); ir.scales.resize(posOffset + kept * 3);
        ir.rotations.resize(posOffset + kept * 4); ir.alphas.resize(state.total + kept);
        ir.colors.resize(posOffset + kept * 3);
        if (shDim > 0) ir.sh.resize(shOffset + kept * shDim);

        size_t k = 0;
        for (size_t i = 0; i < chunk.count; ++i)
        {
            if (!mask[i]) continue;
            ir.positions[posOffset + k * 3 + 0] = chunk.center[i * 3 + 0];
            ir.positions[posOffset + k * 3 + 1] = chunk.center[i * 3 + 1];
            ir.positions[posOffset + k * 3 + 2] = chunk.center[i * 3 + 2];
            for (int d = 0; d < 3; ++d)
                ir.scales[posOffset + k * 3 + d] = logf(std::max(chunk.scale[i * 3 + d], 1e-12f));

            ir.rotations[posOffset + k * 4 + 0] = chunk.quat[i * 4 + 3];  // w
            ir.rotations[posOffset + k * 4 + 1] = chunk.quat[i * 4 + 0];  // x
            ir.rotations[posOffset + k * 4 + 2] = chunk.quat[i * 4 + 1];  // y
            ir.rotations[posOffset + k * 4 + 3] = chunk.quat[i * 4 + 2];  // z

            float alpha = chunk.alpha.empty() ? 1.0f : chunk.alpha[i];
            alpha = std::min(std::max(alpha, 1e-6f), 1.0f - 1e-6f);
            ir.alphas[state.total + k] = logf(alpha / (1.0f - alpha));

            for (int d = 0; d < 3; ++d)
                ir.colors[posOffset + k * 3 + d] = (chunk.rgb[i * 3 + d] - 0.5f) / SH_C0;

            if (shDim > 0)
            {
                uint32_t label = (i < chunk.shLabel.size()) ? chunk.shLabel[i] : 0;
                float* dst = &ir.sh[shOffset + k * shDim];
                if (hasSh1)
                {
                    const float* src = chunk.sh1.empty() ? nullptr : &chunk.sh1[i * 9];
                    if (!src && (label + 1) * 9 <= code1.size()) src = &code1[label * 9];
                    for (int t = 0; t < 9; ++t) dst[t] = src ? src[t] : 0.0f;
                    dst += 9;
                }
                if (hasSh2)
                {
                    const float* src = chunk.sh2.empty() ? nullptr : &chunk.sh2[i * 15];
                    if (!src && (label + 1) * 15 <= code2.size()) src = &code2[label * 15];
                    for (int t = 0; t < 15; ++t) dst[t] = src ? src[t] : 0.0f;
                    dst += 15;
                }
                if (hasSh3)
                {
                    const float* src = chunk.sh3.empty() ? nullptr : &chunk.sh3[i * 21];
                    if (!src && (label + 1) * 21 <= code3.size()) src = &code3[label * 21];
                    for (int t = 0; t < 21; ++t) dst[t] = src ? src[t] : 0.0f;
                }
            }
            ++k;
        }
        state.total += kept;
        return true;
    }

    static bool readExactly(std::istream& in, uint64_t offset, uint64_t size, std::vector<uint8_t>& out)
    {
        out.resize((size_t)size);
        in.clear(); in.seekg((std::streamoff)offset, std::ios::beg);
        if (!in) return false;
        in.read((char*)out.data(), (std::streamsize)size);
        return (size_t)in.gcount() == (size_t)size;
    }
}

bool readRadGaussians(std::istream& in, const std::string& prefix, bool includeLOD, size_t maxSplats,
                      gf::GaussianCloudIR& ir, std::string& error)
{
    uint8_t head[8] = { 0 };
    in.read((char*)head, 8);
    if (in.gcount() < 4) { error = "RAD file is empty"; return false; }

    // Git LFS pointer files must be replaced by the real payload
    if (memcmp(head, "version https://git-lfs", 8) == 0)
    { error = "file is a Git LFS pointer, please download the real data first (git lfs pull)"; return false; }

    uint32_t magic = readU32(head);
    if (magic != RAD_MAGIC && magic != RAD_CHUNK_MAGIC)
    { error = "not a Spark RAD file (invalid magic)"; return false; }

    AppendState state;
    std::vector<float> code1, code2, code3;

    if (magic == RAD_MAGIC)
    {
        if (in.gcount() < 8) { error = "RAD header truncated"; return false; }
        size_t jsonLen = readU32(head + 4);
        std::vector<char> json(jsonLen);
        in.read(json.data(), (std::streamsize)jsonLen);
        if ((size_t)in.gcount() != jsonLen) { error = "RAD header truncated"; return false; }
        size_t metaEnd = 8 + roundUp8(jsonLen);

        RadMeta meta;
        if (!parseRadMeta(std::string(json.data(), jsonLen), meta, error)) return false;
        if (meta.maxSh > 0) ir.meta.shDegree = meta.maxSh;
        if (maxSplats > 0)
        {
            ir.positions.reserve(maxSplats * 3); ir.scales.reserve(maxSplats * 3);
            ir.rotations.reserve(maxSplats * 4); ir.alphas.reserve(maxSplats);
            ir.colors.reserve(maxSplats * 3);
        }

        for (size_t c = 0; c < meta.chunks.size() && !state.done; ++c)
        {
            const RadChunkRange& range = meta.chunks[c];
            std::vector<uint8_t> chunkBytes;
            if (!range.filename.empty())
            {
                std::string fileName = joinPath(prefix, range.filename);
                if (!readWholeFile(fileName, chunkBytes))
                {
                    error = "cannot open chunk file: " + fileName +
                            " (RAD streaming files must stay next to the .rad file)";
                    return false;
                }
            }
            else if (!readExactly(in, (uint64_t)metaEnd + range.offset, range.bytes, chunkBytes))
                { error = "cannot read inline RAD chunk"; return false; }

            DecodedChunk chunk;
            if (!decodeChunk(chunkBytes, 0, chunk, error)) return false;
            if (!chunk.sh1Code.empty()) code1.swap(chunk.sh1Code);
            if (!chunk.sh2Code.empty()) code2.swap(chunk.sh2Code);
            if (!chunk.sh3Code.empty()) code3.swap(chunk.sh3Code);
            if (!appendChunk(chunk, includeLOD, maxSplats, code1, code2, code3, state, ir, error))
                return false;
        }
    }
    else
    {
        // A standalone .radc chunk: decode it and rebase its splats to 0
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        bytes.insert(bytes.begin(), head, head + 8);
        if (bytes.size() < 16) { error = "RADC file truncated"; return false; }

        size_t jsonLen = readU32(bytes.data() + 4);
        size_t metaEnd = 8 + roundUp8(jsonLen);
        if (bytes.size() < metaEnd + 8) { error = "RADC file truncated"; return false; }
        RadChunkMeta chunkMeta;
        if (!parseChunkMeta(std::string((const char*)bytes.data() + 8, jsonLen), chunkMeta, error)) return false;
        if (chunkMeta.maxSh > 0) ir.meta.shDegree = chunkMeta.maxSh;

        DecodedChunk chunk;
        if (!decodeChunk(bytes, chunkMeta.base, chunk, error)) return false;
        code1.swap(chunk.sh1Code); code2.swap(chunk.sh2Code); code3.swap(chunk.sh3Code);
        if (!appendChunk(chunk, includeLOD, maxSplats, code1, code2, code3, state, ir, error))
            return false;
    }

    if (!state.total) { error = "no splats decoded from RAD file"; return false; }
    ir.numPoints = (int32_t)state.total;
    if (state.shDim > 0) ir.meta.shDegree = (state.shDim == 45) ? 3 : ((state.shDim == 24) ? 2 : 1);
    ir.meta.sourceFormat = "rad";
    return true;
}
