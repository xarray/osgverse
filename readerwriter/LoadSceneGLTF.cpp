#include <osg/io_utils>
#include <osg/Version>
#include <osg/ValueObject>
#include <osg/AnimationPath>
#include <osg/Texture2D>
#include <osg/Geometry>
#include <osg/Material>
#include <osgDB/ConvertUTF>
#include <osgDB/FileNameUtils>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>

#include "modeling/Utilities.h"
#include "modeling/GaussianGeometry.h"
#include "animation/TweenAnimation.h"
#include "animation/BlendShapeAnimation.h"
#include "pipeline/Utilities.h"
#include "pipeline/Pipeline.h"
#include "MaterialGraph.h"
#include "LoadTextureKTX.h"

#define TINYGLTF_IMPLEMENTATION
#ifdef VERSE_USE_DRACO
#   define TINYGLTF_ENABLE_DRACO
#endif
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "LoadSceneGLTF.h"
#include "Utilities.h"
#include "SafeGltfInput.h"
#include "DracoProcessor.h"
#if OSG_VERSION_GREATER_THAN(3, 3, 2)
#include <osg/VertexAttribDivisor>
#endif
#include <osg/GLExtensions>
#include <osg/RenderInfo>
#include <regex>
#include <limits>
#include <algorithm>

#include <picojson.h>
#include <libhv/all/client/requests.h>
#define USE_VRMC_VRM_0_0
#define USE_VRMC_VRM_1_0
#include <VRM.h>

#define DISABLE_SKINNING_DATA 0

namespace osgVerse
{
    static std::set<std::string> g_extensions =
    {
        // "KHR_audio",
        // "KHR_lights_punctual",
        // "MSFT_lod",
#ifdef VERSE_USE_DRACO
        "KHR_draco_mesh_compression",
#endif
        "EXT_meshopt_compression",
        "KHR_mesh_quantization",
        "EXT_mesh_gpu_instancing",
        "EXT_texture_webp",
        "KHR_texture_basisu",
        "MSFT_texture_dds",
        "KHR_materials_specular",
        "KHR_materials_unlit",
        "KHR_techniques_webgl",
        "KHR_gaussian_splatting",
        "KHR_gaussian_splatting_compression_spz_2",
        "VRM"
    };

static const std::vector<unsigned char> g_emptyMeshoptData;

// KHR_mesh_quantization stores attributes as normalized signed/unsigned bytes or
// shorts (and, for some exporters, integers). OSG can keep normalized integer
// arrays, but the rest of the loader (bounds, skinning, Gaussian paths) assumes
// float Vec3 arrays, so decode to float here. The signed minimum must clamp to
// -1 just as the GL normalized conversion does.
static float readGltfComponent(const unsigned char* p, int type, bool normalized)
{
    switch (type)
    {
    case TINYGLTF_COMPONENT_TYPE_BYTE:
        {
            int8_t v = 0; memcpy(&v, p, sizeof(v));
            return normalized ? std::max((float)v / 127.0f, -1.0f) : (float)v;
        }
    case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE:
        {
            uint8_t v = 0; memcpy(&v, p, sizeof(v));
            return normalized ? (float)v / 255.0f : (float)v;
        }
    case TINYGLTF_COMPONENT_TYPE_SHORT:
        {
            int16_t v = 0; memcpy(&v, p, sizeof(v));
            return normalized ? std::max((float)v / 32767.0f, -1.0f) : (float)v;
        }
    case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT:
        {
            uint16_t v = 0; memcpy(&v, p, sizeof(v));
            return normalized ? (float)v / 65535.0f : (float)v;
        }
    case TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT:
        {
            uint32_t v = 0; memcpy(&v, p, sizeof(v));
            return normalized ? (float)((double)v / 4294967295.0) : (float)v;
        }
    case TINYGLTF_COMPONENT_TYPE_FLOAT:
        {
            float v = 0.0f; memcpy(&v, p, sizeof(v)); return v;
        }
    default:
        return 0.0f;
    }
}

static osg::Vec3Array* readGltfVec3Array(const unsigned char* data, size_t offset,
                                         size_t stride, int count, int compSize,
                                         int componentType, bool normalized)
{
    osg::Vec3Array* out = new osg::Vec3Array(count);
    const size_t elementSize = (size_t)compSize * 3;
    for (int i = 0; i < count; ++i)
    {
        const unsigned char* p = data + offset + (stride ? stride : elementSize) * (size_t)i;
        (*out)[i].set(readGltfComponent(p, componentType, normalized),
                      readGltfComponent(p + compSize, componentType, normalized),
                      readGltfComponent(p + compSize * 2, componentType, normalized));
    }
    return out;
}

static osg::Vec2Array* readGltfVec2Array(const unsigned char* data, size_t offset,
                                         size_t stride, int count, int compSize,
                                         int componentType, bool normalized)
{
    osg::Vec2Array* out = new osg::Vec2Array(count);
    const size_t elementSize = (size_t)compSize * 2;
    for (int i = 0; i < count; ++i)
    {
        const unsigned char* p = data + offset + (stride ? stride : elementSize) * (size_t)i;
        (*out)[i].set(readGltfComponent(p, componentType, normalized),
                      readGltfComponent(p + compSize, componentType, normalized));
    }
    return out;
}

static osg::Vec4Array* readGltfVec4Array(const unsigned char* data, size_t offset,
                                         size_t stride, int count, int compSize,
                                         int componentType, bool normalized)
{
    osg::Vec4Array* out = new osg::Vec4Array(count);
    const size_t elementSize = (size_t)compSize * 4;
    for (int i = 0; i < count; ++i)
    {
        const unsigned char* p = data + offset + (stride ? stride : elementSize) * (size_t)i;
        (*out)[i].set(readGltfComponent(p, componentType, normalized),
                      readGltfComponent(p + compSize, componentType, normalized),
                      readGltfComponent(p + compSize * 2, componentType, normalized),
                      readGltfComponent(p + compSize * 3, componentType, normalized));
    }
    return out;
}

const std::vector<unsigned char>& LoaderGLTF::decodeMeshoptBufferView(int bufferViewID)
{
    std::map<int, std::vector<unsigned char>>::iterator cached = _meshoptDecodedViews.find(bufferViewID);
    if (cached != _meshoptDecodedViews.end()) return cached->second;
    if (bufferViewID < 0 || bufferViewID >= (int)_modelDef.bufferViews.size()) return g_emptyMeshoptData;

    const tinygltf::BufferView& view = _modelDef.bufferViews[bufferViewID];
    std::map<std::string, tinygltf::Value>::const_iterator eit = view.extensions.find("EXT_meshopt_compression");
    if (eit == view.extensions.end()) return g_emptyMeshoptData;
    const tinygltf::Value& ext = eit->second;

    int bufferID = ext.Has("buffer") ? ext.Get("buffer").GetNumberAsInt() : view.buffer;
    size_t byteOffset = ext.Has("byteOffset") ? (size_t)ext.Get("byteOffset").GetNumberAsInt() : 0;
    size_t byteLength = ext.Has("byteLength") ? (size_t)ext.Get("byteLength").GetNumberAsInt() : 0;
    size_t count = ext.Has("count") ? (size_t)ext.Get("count").GetNumberAsInt() : 0;
    size_t stride = ext.Has("byteStride") ? (size_t)ext.Get("byteStride").GetNumberAsInt() : 0;
    std::string mode = ext.Has("mode") ? ext.Get("mode").Get<std::string>() : std::string("ATTRIBUTES");
    std::string filterName = ext.Has("filter") ? ext.Get("filter").Get<std::string>() : std::string("NONE");
    if (bufferID < 0 || bufferID >= (int)_modelDef.buffers.size() || count == 0)
    { OSG_WARN << "[LoaderGLTF] Invalid EXT_meshopt_compression bufferView " << bufferViewID << std::endl; return g_emptyMeshoptData; }

    const tinygltf::Buffer& buffer = _modelDef.buffers[bufferID];
    if (byteOffset + byteLength > buffer.data.size())
    { OSG_WARN << "[LoaderGLTF] EXT_meshopt_compression data out of range\n"; return g_emptyMeshoptData; }
    const unsigned char* src = (const unsigned char*)buffer.data.data() + byteOffset;

    MeshOptimizer::Filter filter = MeshOptimizer::FILTER_NONE;
    if (filterName == "OCTAHEDRAL") filter = MeshOptimizer::FILTER_OCTAHEDRAL;
    else if (filterName == "QUATERNION") filter = MeshOptimizer::FILTER_QUATERNION;
    else if (filterName == "EXPONENTIAL") filter = MeshOptimizer::FILTER_EXPONENTIAL;
    else if (filterName == "COLOR") filter = MeshOptimizer::FILTER_COLOR;

    std::vector<unsigned char> decoded;
    if (mode == "ATTRIBUTES")
    {
        if (stride == 0) stride = (size_t)tinygltf::GetComponentSizeInBytes(TINYGLTF_COMPONENT_TYPE_FLOAT) * 3;
        decoded.resize(count * stride);
        if (!MeshOptimizer::decodeVertexBuffer(src, byteLength, &decoded[0], count, stride, filter))
        { OSG_WARN << "[LoaderGLTF] Failed decoding meshopt attributes\n"; return g_emptyMeshoptData; }
    }
    else if (mode == "TRIANGLES" || mode == "INDICES")
    {
        // TRIANGLES uses meshopt_decodeIndexBuffer; INDICES uses meshopt_decodeIndexSequence
        decoded.resize(count * 4);  // decoded to 32-bit indices, narrowed at accessor use
        if (!MeshOptimizer::decodeIndexBuffer(src, byteLength, (unsigned int*)&decoded[0],
                                              count, mode == "INDICES"))
        { OSG_WARN << "[LoaderGLTF] Failed decoding meshopt indices\n"; return g_emptyMeshoptData; }
    }
    else
    { OSG_WARN << "[LoaderGLTF] Unknown EXT_meshopt_compression mode " << mode << std::endl; return g_emptyMeshoptData; }

    return _meshoptDecodedViews[bufferViewID] = decoded;
}

picojson::value convertJson(const tinygltf::Value& v)
    {
        switch (v.Type())
        {
            case tinygltf::NULL_TYPE:   return picojson::value();
            case tinygltf::BOOL_TYPE:   return picojson::value(v.Get<bool>());
            case tinygltf::INT_TYPE:    return picojson::value(static_cast<double>(v.Get<int>()));
            case tinygltf::REAL_TYPE:   return picojson::value(v.Get<double>());
            case tinygltf::STRING_TYPE: return picojson::value(v.Get<std::string>());
            case tinygltf::ARRAY_TYPE:
                {
                    picojson::array arr;
                    for (size_t i = 0; i < v.Size(); ++i)
                        arr.push_back(convertJson(v.Get(int(i))));
                    return picojson::value(arr);
                }
            case tinygltf::OBJECT_TYPE:
                {
                    picojson::object obj;
                    for (const auto& key : v.Keys())
                        obj[key] = convertJson(v.Get(key));
                    return picojson::value(obj);
                }
            default:
                return picojson::value();
        }
    }

    extern bool LoadBinaryV1(std::vector<char>& data, const std::string& baseDir);
}

#ifndef GL_ARB_texture_rg
#define GL_RG                             0x8227
#define GL_R8                             0x8229
#define GL_R16                            0x822A
#define GL_RG8                            0x822B
#define GL_RG16                           0x822C
#define GL_R16F                           0x822D
#define GL_R32F                           0x822E
#define GL_RG16F                          0x822F
#define GL_RG32F                          0x8230
#endif

namespace
{
    static float linearToSRGB(float x)
    {
        if (x <= 0.0031308f) return 12.92f * x;
        else return 1.055f * pow(x, 1.0f / 2.4f) - 0.055f;
    }

    static std::string trimString(const std::string& str)
    {
        if (!str.size()) return str;
        std::string::size_type first = str.find_first_not_of(" \t");
        std::string::size_type last = str.find_last_not_of("  \t\r\n");
        if ((first == str.npos) || (last == str.npos)) return std::string("");
        return str.substr(first, last - first + 1);
    }

    class HttpRequester : public osg::Referenced
    {
    public:
        static HttpRequester* instance()
        {
            static osg::ref_ptr<HttpRequester> s_ins = new HttpRequester;
            return s_ins.get();
        }

        bool read(const std::string& fileName, std::vector<unsigned char>& data)
        {
            data.clear();
    #ifdef __EMSCRIPTEN__
            osg::ref_ptr<osgVerse::WebFetcher> wf = new osgVerse::WebFetcher;
            bool succeed = wf->httpGet(fileName);
            if (!succeed) return false;
            else if (!osgVerse::appendRemoteChunk(data, wf->buffer.data(), wf->buffer.size(),
                                                  osgVerse::MAX_REMOTE_GLTF_RESOURCE_BYTES))
            { data.clear(); return false; }
    #else
            HttpRequest req;
            req.method = HTTP_GET; req.url = fileName;
            req.scheme = osgDB::getServerProtocol(fileName);

            HttpResponse response;
            bool tooLarge = false;
            req.http_cb = [&](HttpMessage* message, http_parser_state state,
                              const char* bytes, size_t size)
            {
                if (state == HP_HEADERS_COMPLETE)
                {
                    http_headers::const_iterator itr = message->headers.find("Content-Length");
                    size_t declared = 0;
                    if (itr != message->headers.end() && osgVerse::parseContentLength(itr->second, declared) &&
                        declared > osgVerse::MAX_REMOTE_GLTF_RESOURCE_BYTES)
                        tooLarge = true;
                }
                else if (state == HP_BODY && !tooLarge &&
                         !osgVerse::appendRemoteChunk(data, bytes, size,
                                                      osgVerse::MAX_REMOTE_GLTF_RESOURCE_BYTES))
                    tooLarge = true;
            };
            int result = _client->send(&req, &response);
            if (result != 0 || tooLarge || response.status_code < 200 || response.status_code >= 300)
            { data.clear(); return false; }
    #endif
            return true;
        }

        bool size(const std::string& fileName, size_t& size)
        {
            size = 0;
#ifdef __EMSCRIPTEN__
            return false;
#else
            HttpRequest req;
            req.method = HTTP_HEAD; req.url = fileName;
            req.scheme = osgDB::getServerProtocol(fileName);
            HttpResponse response;
            if (_client->send(&req, &response) != 0 || response.status_code < 200 || response.status_code >= 300)
                return false;
            http_headers::const_iterator itr = response.headers.find("Content-Length");
            return itr != response.headers.end() && osgVerse::parseContentLength(itr->second, size);
#endif
        }

    protected:
        HttpRequester() { _client = new hv::HttpClient; }
        virtual ~HttpRequester() { delete _client; }
        hv::HttpClient* _client;
    };

    struct GaussianPreparedData
    {
        osg::ref_ptr<osg::Vec4Array> quat, red[4], green[4], blue[4];
        osg::ref_ptr<osg::Vec3Array> scale;
        osg::ref_ptr<osg::FloatArray> alpha;
        int shDegrees; bool enabled;
        GaussianPreparedData() : shDegrees(0), enabled(false) {}
    };

    template<typename T>
    static void applySH(GaussianPreparedData& gs, int mainIdx, int compIdx, T* dataArray, int size, int compSize)
    {
        if (!gs.red[mainIdx]) gs.red[mainIdx] = new osg::Vec4Array(size);
        if (!gs.green[mainIdx]) gs.green[mainIdx] = new osg::Vec4Array(size);
        if (!gs.blue[mainIdx]) gs.blue[mainIdx] = new osg::Vec4Array(size);

        if (compSize == 1)
        {
            for (size_t c = 0; c < size; ++c)
            {
                const typename T::ElementDataType& v = (*dataArray)[c];
                (*(gs.red[mainIdx]))[c][compIdx] = v[0] / 255.0f;
                (*(gs.green[mainIdx]))[c][compIdx] = v[1] / 255.0f;
                (*(gs.blue[mainIdx]))[c][compIdx] = v[2] / 255.0f;
            }
        }
        else if (compSize == 4)
        {
            for (size_t c = 0; c < size; ++c)
            {
                const typename T::ElementDataType& v = (*dataArray)[c];
                (*(gs.red[mainIdx]))[c][compIdx] = v[0];
                (*(gs.green[mainIdx]))[c][compIdx] = v[1];
                (*(gs.blue[mainIdx]))[c][compIdx] = v[2];
            }
        }
    }

    struct SkeletonPreparedData
    {
        std::vector<unsigned char> jointList0;
        std::vector<unsigned short> jointList1;
        std::vector<float> weightList;
    };
}

namespace osgVerse
{
    static bool FileExists(const std::string& absFilename, void* userData)
    {
        osgDB::ReaderWriter* rw = (osgDB::ReaderWriter*)userData;
        if (rw) return true;  // FIXME: always believe remote file exists?
        return tinygltf::FileExists(absFilename, userData);
    }

    static bool ReadWholeFile(std::vector<unsigned char>* out, std::string* err,
                              const std::string& filepath, void* userData)
    {
        osgDB::ReaderWriter* rw = (osgDB::ReaderWriter*)userData;
        if (rw && HttpRequester::instance()->read(filepath, *out)) return true;
        return tinygltf::ReadWholeFile(out, err, filepath, userData);
    }

    static bool GetFileSizeInBytes(size_t* filesize_out, std::string* err,
                                   const std::string& filepath, void* userData)
    {
        if (!filesize_out) return false;
        *filesize_out = 0;
        osgDB::ReaderWriter* rw = (osgDB::ReaderWriter*)userData;
        if (rw)
        {
            size_t remoteSize = 0;
            if (HttpRequester::instance()->size(filepath, remoteSize))
            {
                if (remoteSize > osgVerse::MAX_REMOTE_GLTF_RESOURCE_BYTES)
                {
                    if (err) (*err) += "Remote glTF resource exceeds 64 MiB: " + filepath + "\n";
                    return false;
                }
                *filesize_out = remoteSize;
            }
            return true;
        }
        return tinygltf::GetFileSizeInBytes(filesize_out, err, filepath, userData);
    }

    static int hexCharToInt(char c)
    {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    static bool URIDecodeEx(const std::string& in_uri, std::string* out_uri, void* userData)
    {
        // The default tinygltf::URIDecode converts '+' to space as per form-urlencoding,
        // which corrupts filenames containing literal '+', such as "Tile_+004_+005.bin"
        // commonly found in oblique photogrammetry data. Only decode %XX sequences here.
        out_uri->clear();
        for (size_t i = 0; i < in_uri.size(); ++i)
        {
            char c = in_uri[i];
            if (c == '%' && i + 2 < in_uri.size())
            {
                int h1 = hexCharToInt(in_uri[i + 1]), h2 = hexCharToInt(in_uri[i + 2]);
                if (h1 >= 0 && h2 >= 0) { out_uri->push_back((char)((h1 << 4) | h2)); i += 2; continue; }
            }
            out_uri->push_back(c);
        }
        return true;
    }

    static osg::Vec3d ReadRtcCenterFeatureTable(const std::vector<char>& data, size_t offset, size_t size)
    {
        std::string json; json.assign(data.begin() + offset, data.begin() + size + offset);
        picojson::value root; std::string err = picojson::parse(root, json);
        if (err.empty() && root.contains("RTC_CENTER"))
        {
            picojson::value center = root.get<picojson::object>().at("RTC_CENTER");
            if (center.is<picojson::array>())
            {
                picojson::array cValues = center.get<picojson::array>();
                if (cValues.size() > 2) return osg::Vec3d(
                    cValues[0].get<double>(), cValues[1].get<double>(), cValues[2].get<double>());
            }
        }
        return osg::Vec3d();
    }

    static bool isKtx2Payload(const unsigned char* data, int size)
    {
        static const unsigned char ktx2Id[12] =
            { 0xAB, 'K', 'T', 'X', ' ', '2', '0', 0xBB, '\r', '\n', 0x1A, '\n' };
        return data != NULL && size >= 12 && memcmp(data, ktx2Id, 12) == 0;
    }

    static bool isKtx1Payload(const unsigned char* data, int size)
    {
        static const unsigned char ktx1Id[12] =
            { 0xAB, 'K', 'T', 'X', ' ', '1', '1', 0xBB, '\r', '\n', 0x1A, '\n' };
        return data != NULL && size >= 12 && memcmp(data, ktx1Id, 12) == 0;
    }

    /* tinygltf does not parse Image::mimeType for images referenced by an external URI,
       so derive the real format from the URI/name. osgVerse's tiler and optimizer append
       a ".verse_ktx" (or other ".verse_*") pseudo suffix so that OSG's database selects
       the proper plugin; strip it before taking the extension. */
    static std::string getImageFormatFromPath(const std::string& path)
    {
        std::string name = path;
        size_t pos = name.find_first_of("?#");
        if (pos != std::string::npos) name.resize(pos);
        std::replace(name.begin(), name.end(), '\\', '/');

        std::string ext = osgDB::getLowerCaseFileExtension(name);
        if (ext.size() > 6 && ext.compare(0, 6, "verse_") == 0)
        {
            name = osgDB::getNameLessExtension(name);
            ext = osgDB::getLowerCaseFileExtension(name);
        }
        return ext;
    }

    static std::string getImageFormatHint(const tinygltf::Image& image)
    {
        std::string format = getImageFormatFromPath(image.uri);
        if (format.empty()) format = getImageFormatFromPath(image.name);
        return format;
    }

    bool LoadImageDataEx(tinygltf::Image* image, const int image_idx, std::string* err,
                         std::string* warn, int req_width, int req_height,
                         const unsigned char* bytes, int size, void* user_data)
    {
        // Most copied from tinygltf::LoadImageData()
        int w = 0, h = 0, comp = 0, req_comp = 0;
        unsigned char* data = nullptr;
        tinygltf::LoadImageDataOption option;
        if (user_data)
            option = *reinterpret_cast<tinygltf::LoadImageDataOption*>(user_data);

        // decode image header
        if (!stbi_info_from_memory(bytes, size, &w, &h, &comp))
        {
            /*if (option.as_is)
            {
                image->width = image->height = image->component = -1;
                image->bits = image->pixel_type = -1;
                image->image.resize(static_cast<size_t>(size));
                std::copy(bytes, bytes + size, image->image.begin()); return true;
            }*/
        }

        // preserve_channels true: Use channels stored in the image file.
        req_comp = (option.preserve_channels || option.as_is) ? 0 : 4;
        int bits = 8, pixel_type = TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE;

        // It is possible that the image we want to load is a 16bit per channel image
        if (stbi_is_16_bit_from_memory(bytes, size))
        {
            data = reinterpret_cast<unsigned char*>(
                stbi_load_16_from_memory(bytes, size, &w, &h, &comp, req_comp));
            if (data) { bits = 16; pixel_type = TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT; }
        }

        // Load it as a normal 8bit per channel if not 16bit
        if (!data) data = stbi_load_from_memory(bytes, size, &w, &h, &comp, req_comp);
        if (!data)
        {
            std::string format = getImageFormatHint(*image);
            bool isKtx2 = isKtx2Payload(bytes, size), isKtx1 = isKtx1Payload(bytes, size);
            bool isKtx = isKtx2 || isKtx1 || image->mimeType.find("ktx") != std::string::npos ||
                         format == "ktx" || format == "ktx2";
            if (isKtx)
            {
                if (image->mimeType.empty())
                    image->mimeType = isKtx1 ? "image/ktx" : "image/ktx2";
                image->width = image->height = image->component = -1;
                image->bits = image->pixel_type = -1;
                image->image.assign(bytes, bytes + size);
                return true;  // parsing KTX later
            }

            // External URI images have no mimeType filled by tinygltf; use the format
            // derived from the URI/name (after removing any ".verse_*" pseudo suffix).
            std::string mimeType = image->mimeType;
            if (mimeType.find("image/") == std::string::npos && !format.empty())
            {
                mimeType = "image/" + format;
                if (image->mimeType.empty()) image->mimeType = mimeType;
            }
            if (mimeType.find("image/") != std::string::npos)
            {
                std::string ext = mimeType.substr(6);  // image/ext
                osgDB::ReaderWriter* rw = osgDB::Registry::instance()->getReaderWriterForExtension(ext);
                if (rw == NULL) rw = osgDB::Registry::instance()->getReaderWriterForExtension("verse_" + ext);
                if (rw != NULL)
                {
                    std::stringstream dataIn(std::ios::in | std::ios::out | std::ios::binary);
                    dataIn.write((char*)bytes, size);
                    dataIn.seekg(0, std::ios::beg);

                    osg::ref_ptr<osg::Image> img = rw->readImage(dataIn).getImage();
                    if (img.valid())
                    {
                        size_t s = img->getTotalSizeInBytes(); w = img->s(); h = img->t();
                        comp = osg::Image::computeNumComponents(img->getPixelFormat());
                        data = (unsigned char*)stbi__malloc(s);
                        std::copy(img->data(), img->data() + s, data);
                    }
                }
            }

            if (!data)
            {
                if (err) (*err) += "Unknown image format. Failed to decode image: " + image->name +
                                   ", ID = " + std::to_string(image_idx) + ", Mimetype = " + image->mimeType +
                                   ", URI = " + image->uri +
                                   ", Size = " + std::to_string(size) + "\n";
                return false;
            }
        }

        if ((w < 1) || (h < 1))
        {
            stbi_image_free(data);
            if (err) (*err) += "Invalid image data for image[" + std::to_string(image_idx) +
                               "] name = \"" + image->name + "\"\n";
            return false;
        }

        if (req_width > 0)
        {
            if (req_width != w)
            {
                stbi_image_free(data);
                if (err) (*err) += "Image width mismatch for image[" +
                                   std::to_string(image_idx) + "] name = \"" + image->name + "\"\n";
                return false;
            }
        }

        if (req_height > 0)
        {
            if (req_height != h)
            {
                stbi_image_free(data);
                if (err) (*err) += "Image height mismatch. for image[" +
                                   std::to_string(image_idx) + "] name = \"" + image->name + "\"\n";
                return false;
            }
        }

        // loaded data has `req_comp` channels(components)
        if (req_comp != 0) comp = req_comp;
        image->width = w; image->height = h;
        image->component = comp; image->bits = bits;
        image->pixel_type = pixel_type;
        image->image.resize(static_cast<size_t>(w * h * comp) * size_t(bits / 8));
        std::copy(data, data + w * h * comp * (bits / 8), image->image.begin());
        stbi_image_free(data); return true;
    }

    LoaderGLTF::LoaderGLTF(std::istream& in, const std::string& d, bool isBinary,
                           int pbr, bool yUp, bool skinning)
        : _usingMaterialPBR(pbr), _3dtilesFormat(false), _enableSkinning(skinning)
    {
        std::string protocol = osgDB::getServerProtocol(d);
        osgDB::ReaderWriter* rwWeb = (protocol.empty()) ? NULL
                                   : osgDB::Registry::instance()->getReaderWriterForExtension("verse_web");
        tinygltf::FsCallbacks fs = {
            &osgVerse::FileExists, &tinygltf::ExpandFilePath,
            &osgVerse::ReadWholeFile, &tinygltf::WriteWholeFile,
            &osgVerse::GetFileSizeInBytes, rwWeb };
        _materialsMap.clear();

        std::string err, warn; bool loaded = false;
        std::istreambuf_iterator<char> eos; osg::Vec3d rtcCenter;
        std::vector<char> data(std::istreambuf_iterator<char>(in), eos);
        if (data.empty()) { OSG_WARN << "[LoaderGLTF] Unable to read from stream\n"; return; }

        tinygltf::TinyGLTF loader;
        loader.SetParseStrictness(tinygltf::Permissive);
        loader.SetStoreOriginalJSONForExtrasAndExtensions(true);
        loader.SetImageLoader(&LoadImageDataEx, this);
        loader.SetFsCallbacks(fs, &err);
        loader.SetMaxExternalFileSize(MAX_REMOTE_GLTF_RESOURCE_BYTES);
        tinygltf::URICallbacks uriCb = { nullptr, &osgVerse::URIDecodeEx, nullptr };
        loader.SetURICallbacks(uriCb);
        if (!err.empty()) OSG_WARN << "[LoaderGLTF] SetFsCallbacks: " << err << std::endl;

        if (isBinary)
        {
            unsigned int version = 2, offset = 0;  // 0: url, 1: raw GLTF
            size_t binarySize = data.size();
            std::string externalFileURI;
            if (data.size() >= 4)
            {
                const bool isB3dm = data[0] == 'b' && data[1] == '3' && data[2] == 'd' && data[3] == 'm';
                const bool isI3dm = data[0] == 'i' && data[1] == '3' && data[2] == 'd' && data[3] == 'm';
                if (isB3dm || isI3dm)
                {
                    ThreeDTileHeader tileHeader;
                    if (!parseThreeDTileHeader(data, tileHeader, &err))
                    { OSG_WARN << "[LoaderGLTF] Invalid 3D Tiles payload: " << err << std::endl; return; }
                    offset = static_cast<unsigned int>(tileHeader.payloadOffset);
                    binarySize = tileHeader.payloadSize; _3dtilesFormat = true;
                    if (tileHeader.featureJsonLength > 0)
                        rtcCenter = ReadRtcCenterFeatureTable(data, tileHeader.featureJsonOffset,
                                                              tileHeader.featureJsonLength);
                    if (tileHeader.gltfFormat == 0)
                    {
                        externalFileURI.assign(data.begin() + tileHeader.payloadOffset,
                                               data.begin() + tileHeader.payloadOffset + tileHeader.payloadSize);
                        const size_t nul = externalFileURI.find('\0');
                        if (nul != std::string::npos) externalFileURI.resize(nul);
                        externalFileURI = trimString(externalFileURI);
                        if (externalFileURI.empty())
                        { OSG_WARN << "[LoaderGLTF] Empty i3dm external glTF URI" << std::endl; return; }
                    }
                    else
                    {
                        if (data[offset] != 'g' || data[offset + 1] != 'l' ||
                            data[offset + 2] != 'T' || data[offset + 3] != 'F')
                        { OSG_WARN << "[LoaderGLTF] Invalid embedded GLB magic" << std::endl; return; }
                        version = static_cast<unsigned int>(static_cast<unsigned char>(data[offset + 4])) |
                                  (static_cast<unsigned int>(static_cast<unsigned char>(data[offset + 5])) << 8) |
                                  (static_cast<unsigned int>(static_cast<unsigned char>(data[offset + 6])) << 16) |
                                  (static_cast<unsigned int>(static_cast<unsigned char>(data[offset + 7])) << 24);
                    }
                }
                else if (data[0] == 'g' && data[1] == 'l' && data[2] == 'T' && data[3] == 'F')
                {
                    if (data.size() < 12)
                    { OSG_WARN << "[LoaderGLTF] Truncated GLB header" << std::endl; return; }
                    version = static_cast<unsigned int>(static_cast<unsigned char>(data[4])) |
                              (static_cast<unsigned int>(static_cast<unsigned char>(data[5])) << 8) |
                              (static_cast<unsigned int>(static_cast<unsigned char>(data[6])) << 16) |
                              (static_cast<unsigned int>(static_cast<unsigned char>(data[7])) << 24);
                }
            }

            if (!externalFileURI.empty())
            {
                std::string fileName = d + "/" + trimString(externalFileURI);
                std::string ext = osgDB::getFileExtension(fileName);
                if (ext == "glb") loaded = loader.LoadBinaryFromFile(&_modelDef, &err, &warn, fileName);
                else loaded = loader.LoadASCIIFromFile(&_modelDef, &err, &warn, fileName);
            }
            else if (version >= 2)
            {
                loaded = loader.LoadBinaryFromMemory(
                    &_modelDef, &err, &warn, (unsigned char*)&data[0] + offset, binarySize, d);
            }
            else if (offset == 0) loaded = LoadBinaryV1(data, d);
            else
            {
                std::vector<char> payload(data.begin() + offset, data.begin() + offset + binarySize);
                loaded = LoadBinaryV1(payload, d);
            }
        }
        else
            loaded = loader.LoadASCIIFromString(&_modelDef, &err, &warn, &data[0], data.size(), d);

        _root = new osg::MatrixTransform; _root->setName("GltfRoot");
        if (!_modelDef.extensionsRequired.empty() || !_modelDef.extensionsUsed.empty())
        {
            OSG_INFO << "[LoaderGLTF] Found GLTF extensions: \n";
            for (size_t i = 0; i < _modelDef.extensionsUsed.size(); ++i)
            {
                std::string ex = _modelDef.extensionsUsed[i]; bool ok = (g_extensions.find(ex) != g_extensions.end());
                OSG_INFO << "  - " << ex << ": " << ok << "\n"; if (!ok) warn += " " + ex + " not supported.";

                if (ex == "KHR_materials_unlit")
                {
#if defined(OSG_GLES2_AVAILABLE) || defined(OSG_GLES3_AVAILABLE) || defined(OSG_GL3_AVAILABLE)
                    // FIXME: add an 'unlit' flag for shader?
#else
                    _root->getOrCreateStateSet()->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
#endif
                }
                else if (ex == "VRM")
                {
                    try
                    {
                        std::string jsonString = convertJson(_modelDef.extensions["VRM"]).serialize();
                        nlohmann::json json = nlohmann::json::parse(jsonString);
                        try
                        {
                            VRMC_VRM_1_0::Vrm vrm; VRMC_VRM_1_0::from_json(json, vrm);  // TODO
                            OSG_WARN << "[LoaderGLTF] VRM 1.0: to be implemented" << std::endl;
                        }
                        catch (...)
                        {
                            VRMC_VRM_0_0::Vrm vrm; VRMC_VRM_0_0::from_json(json, vrm);
                            for (size_t i = 0; i < vrm.humanoid.humanBones.size(); ++i)
                            {
                                VRMC_VRM_0_0::HumanoidBone& hb = vrm.humanoid.humanBones[i];
                                nlohmann::json name; VRMC_VRM_0_0::to_json(name, hb.bone);
                                std::string boneName = name.get<std::string>();

                                VrmCharacterData::HumanoidSubdata d { osg::Vec3(hb.min.x, hb.min.y, hb.min.z),
                                                                      osg::Vec3(hb.max.x, hb.max.y, hb.max.z),
                                                                      (unsigned int)hb.bone, hb.node };
                                _vrmCharacterData.humanoidMap[boneName] = d;
                                _vrmCharacterData.humanoidIndices[hb.node] = boneName;
                            }

                            for (size_t i = 0; i < vrm.blendShapeMaster.blendShapeGroups.size(); ++i)
                            {
                                VRMC_VRM_0_0::BlendshapeGroup& bsg = vrm.blendShapeMaster.blendShapeGroups[i];
                                VrmCharacterData::BlendshapeSubdata d { (unsigned int)bsg.presetName };
                                nlohmann::json name; VRMC_VRM_0_0::to_json(name, bsg.presetName);
                                std::string bsName = name.get<std::string>();

                                for (size_t j = 0; j < bsg.materialValues.size(); ++j)
                                {
                                    VRMC_VRM_0_0::BlendshapeMaterialbind& mb = bsg.materialValues[j];
                                    VrmCharacterData::MaterialIndex idx(mb.materialName, mb.propertyName);
                                    d.mats.push_back({ mb.targetValue, idx });
                                    _vrmCharacterData.blendshapeMatIndices[idx] = bsName;
                                }
                                for (size_t j = 0; j < bsg.binds.size(); ++j)
                                {
                                    VRMC_VRM_0_0::BlendshapeBind& bb = bsg.binds[j];
                                    VrmCharacterData::BlendshapeIndex idx(bb.mesh, bb.index);
                                    d.binds.push_back({ idx, bb.weight * 0.01f /* 100 -> 1 */ });
                                    _vrmCharacterData.blendshapeIndices[idx] = bsName;
                                }
                                _vrmCharacterData.blendshapeMap[bsName] = d;
                            }
                        }
                    }
                    catch(const std::exception& e)
                        { OSG_WARN << "[LoaderGLTF] VRM loading failed: " << e.what() << '\n'; }
                }
            }
        }
        if (!err.empty()) OSG_WARN << "[LoaderGLTF] Errors found: " << err << std::endl;
        if (!warn.empty()) OSG_WARN << "[LoaderGLTF] Warnings found: " << warn << std::endl;
        if (!loaded) { OSG_WARN << "[LoaderGLTF] Unable to load GLTF scene" << std::endl; return; }

        // Preload skin data
        for (size_t i = 0; _enableSkinning && i < _modelDef.skins.size(); ++i)
        {
            const tinygltf::Skin& skin = _modelDef.skins[i];
            SkinningData sd; sd.skeletonBaseIndex = skin.skeleton;
            sd.invBindPoseAccessor = skin.inverseBindMatrices;
            sd.player = new PlayerAnimation; sd.player->setName(skin.name);
            sd.player->setModelRoot(_root.get());
            sd.joints.assign(skin.joints.begin(), skin.joints.end());
            _skinningDataList.push_back(sd);
        }

        // Read and construct scene graph
        if (_modelDef.defaultScene < 0) _modelDef.defaultScene = 0;
        if (_modelDef.scenes.size() <= _modelDef.defaultScene) return;

        const tinygltf::Scene& defScene = _modelDef.scenes[_modelDef.defaultScene];
        for (size_t i = 0; i < defScene.nodes.size(); ++i)
        {
            osg::ref_ptr<osg::Node> child = createNode(
                defScene.nodes[i], _modelDef.nodes[defScene.nodes[i]]);
            if (child.valid()) _root->addChild(child.get());
        }
        // Scene extras belong to the root: adding them per child would flood the root
        // node with one (usually empty) description for every object in the tile
        if (!defScene.extras_json_string.empty())
            _root->addDescription(defScene.extras_json_string);

        // Load geometries to geodes (after all nodes have registered with an ID)
        for (size_t i = 0; i < _deferredMeshList.size(); ++i)
        {
            DeferredMeshData& mData = _deferredMeshList[i];
            createMesh(mData.meshRoot.get(), mData.mesh, mData.meshIndex, mData.skinIndex);
        }

        // Configure skinning data and player objects
        std::map<size_t, std::vector<osg::Transform*>> boneListMap;
        for (size_t i = 0; i < _skinningDataList.size(); ++i)
        {
            SkinningData& sd = _skinningDataList[i];
            std::vector<osg::Transform*>& boneList = boneListMap[i];
            for (size_t b = 0; b < sd.joints.size(); ++b)
            {
                osg::Node* n = _nodeCreationMap[sd.joints[b]];
                if (n && n->asGroup() && n->asGroup()->asTransform())
                    boneList.push_back(n->asGroup()->asTransform());
                else if (n != NULL)
                    { OSG_WARN << "[LoaderGLTF] Invalid bone: " << n->getName() << std::endl; }
                else
                    { OSG_WARN << "[LoaderGLTF] Invalid empty bone: " << sd.joints[b] << std::endl; }
            }

            osg::Node* skeletonRoot = (sd.skeletonBaseIndex >= 0)
                                    ? _nodeCreationMap[sd.skeletonBaseIndex] : NULL;

            // The character space is the parent space of the root joint. OZZ composes the
            // skeleton starting from the root joint's local transform, so transforms above it
            // (armature / Y-up / RTC nodes) must be folded into the mesh vertices instead of
            // being applied to a scene node again
            osg::Transform* rootBone = NULL;
            for (size_t b = 0; b < boneList.size(); ++b)
            {
                osg::Node* parent = boneList[b]->getNumParents() > 0 ? boneList[b]->getParent(0) : NULL;
                bool parentIsBone = false;
                for (size_t k = 0; k < boneList.size(); ++k)
                { if (boneList[k] == parent) { parentIsBone = true; break; } }
                if (!parentIsBone) { rootBone = boneList[b]; break; }
            }
            if (!rootBone && !boneList.empty()) rootBone = boneList[0];

            osg::Matrix characterWorld;
            if (rootBone && rootBone->getNumParents() > 0)
            {
                osg::MatrixList matrices = rootBone->getParent(0)->getWorldMatrices();
                if (!matrices.empty()) characterWorld = matrices.front();
            }
            osg::Matrix toCharacter = osg::Matrix::inverse(characterWorld);

            for (std::map<osg::Geometry*, PlayerAnimation::GeometryJointData>::iterator
                 jdItr = sd.jointData.begin(); jdItr != sd.jointData.end(); ++jdItr)
                jdItr->second._toCharacter = toCharacter;

            createInvBindMatrices(sd, boneList, toCharacter);
            if (!sd.meshList.empty()) sd.player->initialize(boneList, sd.meshList, sd.jointData);

            sd.skeletonRoot = skeletonRoot ? skeletonRoot->asGroup() : NULL;
#if !DISABLE_SKINNING_DATA
            sd.meshRoot = new osg::Geode; sd.meshRoot->setName("CharacterGeode");
            sd.meshRoot->addUpdateCallback(sd.player.get());

            // The regenerated mesh must be placed in the character space, never under a bone:
            // a bone may carry its own static transform which would then be applied twice.
            // Vertices were baked into the character space (R^-1 * G_mesh * v), so the mesh node
            // itself is placed with R = characterWorld.
            osg::ref_ptr<osg::MatrixTransform> meshMT = new osg::MatrixTransform;
            meshMT->setName("CharacterMesh"); meshMT->setMatrix(characterWorld);
            meshMT->addChild(sd.meshRoot.get()); _root->addChild(meshMT.get());
#endif
        }

        // Update Y-to-Z and RTC center transformations
        osg::ref_ptr<osg::MatrixTransform> rtcRoot;
        if (rtcCenter.length2() > 0.0)
        {
            rtcRoot = new osg::MatrixTransform;
            rtcRoot->setMatrix(osg::Matrix::translate(rtcCenter));
        }
        else if (!_modelDef.extensions.empty() &&
                 _modelDef.extensions.find("CESIUM_RTC") != _modelDef.extensions.end())
        {
            if (_modelDef.extensions["CESIUM_RTC"].Has("center"))
            {
                const tinygltf::Value& center = _modelDef.extensions["CESIUM_RTC"].Get("center");
                if (center.IsArray())
                {
                    const tinygltf::Value::Array& cData = center.Get<tinygltf::Value::Array>();
                    if (cData.size() > 2) rtcCenter.set(
                        cData[0].GetNumberAsDouble(), cData[1].GetNumberAsDouble(), cData[2].GetNumberAsDouble());
                    rtcRoot = new osg::MatrixTransform;
                    rtcRoot->setMatrix(osg::Matrix::translate(rtcCenter));
                }
            }
        }

        if (!_modelDef.extras_json_string.empty()) _root->addDescription(_modelDef.extras_json_string);
        if (yUp) _root->setMatrix(osg::Matrix::rotate(osg::Y_AXIS, osg::Z_AXIS));
        if (rtcRoot.valid()) { rtcRoot->setName("RtcRoot"); rtcRoot->addChild(_root.get()); _root = rtcRoot; }

        // Configure animations
        for (size_t i = 0; i < _modelDef.animations.size(); ++i)
        {
            tinygltf::Animation& anim = _modelDef.animations[i];
            std::string animName = anim.name; if (animName.empty()) animName = "Take001";
            int belongsToSkeleton = -1;

            typedef std::pair<std::string, int> PathAndSampler;
            std::map<osg::Node*, std::vector<PathAndSampler>> samplers;
            for (size_t j = 0; j < anim.channels.size(); ++j)
            {
                tinygltf::AnimationChannel& ch = anim.channels[j];
                if (ch.sampler < 0 || ch.target_node < 0) continue;

                osg::Node* node = _nodeCreationMap[ch.target_node];
                samplers[node].push_back(PathAndSampler(ch.target_path, ch.sampler));
                for (size_t k = 0; k < _skinningDataList.size(); ++k)
                {
                    std::vector<int>& joints = _skinningDataList[k].joints;
                    if (std::find(joints.begin(), joints.end(), ch.target_node) != joints.end())
                    { belongsToSkeleton = k; break; }
                    else if (node == _skinningDataList[k].skeletonRoot)
                    { belongsToSkeleton = k; break; }
                }
            }

            std::map<osg::Transform*, PlayerAnimation::AnimationData> skeletonAnimMap;
            for (std::map<osg::Node*, std::vector<PathAndSampler>>::iterator
                 itr = samplers.begin(); itr != samplers.end(); ++itr)
            {
                PlayerAnimation::AnimationData playerAnim;
                std::vector<PathAndSampler>& pathList = itr->second;
                for (size_t j = 0; j < pathList.size(); ++j)
                {
                    tinygltf::AnimationSampler& sp = anim.samplers[pathList[j].second];
                    if (sp.input < 0 || sp.output < 0) continue;
                    playerAnim._interpolations[pathList[j].first] = sp.interpolation;
                    createAnimationSampler(playerAnim, pathList[j].first,
                            _modelDef.accessors[sp.input], _modelDef.accessors[sp.output]);
                }
                
                osg::Group* g = (itr->first) ? itr->first->asGroup() : NULL;
                osg::Transform* t = g ? g->asTransform() : NULL; if (!t) continue;
                if (belongsToSkeleton >= 0)
                    skeletonAnimMap[t] = playerAnim;
                else
                {   // non-skeleton animations
                    TweenAnimation* tween = dynamic_cast<TweenAnimation*>(t->getUpdateCallback());
                    if (!tween) { tween = new TweenAnimation; t->addUpdateCallback(tween); }
                    tween->addAnimation(animName, playerAnim.toAnimationPath());
                }
            }

            if (belongsToSkeleton >= 0 && !skeletonAnimMap.empty())
            {
                std::vector<osg::Transform*>& boneList = boneListMap[belongsToSkeleton];
                _skinningDataList[belongsToSkeleton].player->loadAnimation(
                    animName, boneList, skeletonAnimMap);
            }
        }  // end of for (animations)
    }

    osg::Node* LoaderGLTF::createNode(int id, tinygltf::Node& node)
    {
        osg::ref_ptr<osg::Geode> geode = (node.mesh >= 0) ? new osg::Geode : NULL;
        bool emptyTRS = (node.translation.empty() && node.rotation.empty()
                     && node.scale.empty()), emptyM = node.matrix.empty();
        if (geode.valid())
        {
            geode->setName(node.name + "_Geode");
            if (!node.extras_json_string.empty()) geode->addDescription(node.extras_json_string);
            _deferredMeshList.push_back(DeferredMeshData(geode.get(), _modelDef.meshes[node.mesh],
                                                         node.mesh, _enableSkinning ? node.skin : -1));
        }
        /*if (emptyTRS && emptyM && node.children.empty())
        {
            geode->setName(node.name); _nodeCreationMap[id] = geode.get();
            return geode.release();
        }*/

        osg::ref_ptr<osg::MatrixTransform> group = new osg::MatrixTransform;
        for (size_t i = 0; i < node.children.size(); ++i)
        {
            osg::ref_ptr<osg::Node> child = createNode(
                node.children[i], _modelDef.nodes[node.children[i]]);
            if (child.valid()) group->addChild(child.get());
        }

        if (geode.valid()) group->addChild(geode.get());
        //else group->addChild(osgDB::readNodeFile("axes.osgt.(0.1,0.1,0.1).scale"));
        group->setName(node.name); _nodeCreationMap[id] = group.get();

        osg::Matrix matrix; std::vector<double> &t = node.translation, &r = node.rotation;
        if (!emptyTRS)
        {
            if (node.scale.size() == 3)
                matrix *= osg::Matrix::scale(node.scale[0], node.scale[1], node.scale[2]);
            if (r.size() == 4) matrix *= osg::Matrix::rotate(osg::Quat(r[0], r[1], r[2], r[3]));
            if (t.size() == 3) matrix *= osg::Matrix::translate(t[0], t[1], t[2]);
        }
        else if (!emptyM)
            matrix = osg::Matrix(&node.matrix[0]);
        group->setMatrix(matrix); return group.release();
    }

    // GLCore stores glVertexAttribDivisor() in the currently bound VAO. OSG applies
    // VertexAttribDivisor as a StateAttribute *before* Drawable::draw() binds the
    // geometry's VAO, so on core profiles it hits VAO 0 (GL_INVALID_OPERATION:
    // "Invalid VAO bound") and leaves the divisor at 0 in the real VAO, i.e. every
    // instance reads instance 0. A draw callback runs after the VAO is bound, so set
    // the divisors there and reset them afterwards to avoid polluting the state stack.
    class InstanceDivisorCallback : public osg::Drawable::DrawCallback
    {
    public:
        InstanceDivisorCallback() {}
        InstanceDivisorCallback(const InstanceDivisorCallback& rhs,
                                const osg::CopyOp& op = osg::CopyOp::SHALLOW_COPY)
            : osg::Drawable::DrawCallback(rhs, op), _slots(rhs._slots) {}
        META_Object(osgVerse, InstanceDivisorCallback)

        void addSlot(unsigned int slot) { _slots.push_back(slot); }

        virtual void drawImplementation(osg::RenderInfo& renderInfo,
                                        const osg::Drawable* drawable) const
        {
#if OSG_VERSION_GREATER_THAN(3, 3, 2)
            osg::State* state = renderInfo.getState();
            const osg::GLExtensions* ext = state ? state->get<osg::GLExtensions>() : NULL;
            if (ext && ext->glVertexAttribDivisor)
                for (size_t i = 0; i < _slots.size(); ++i)
                    ext->glVertexAttribDivisor(_slots[i], 1);
            drawable->drawImplementation(renderInfo);
            if (ext && ext->glVertexAttribDivisor)
                for (size_t i = 0; i < _slots.size(); ++i)
                    ext->glVertexAttribDivisor(_slots[i], 0);
#else
            typedef void (GL_APIENTRY *PFNGLVERTEXATTRIBDIVISORPROC)(GLuint index, GLuint divisor);
            PFNGLVERTEXATTRIBDIVISORPROC divisorFunc = NULL;
            osg::setGLExtensionFuncPtr(divisorFunc, "glVertexAttribDivisor", "glVertexAttribDivisorARB");
            if (divisorFunc)
                for (size_t i = 0; i < _slots.size(); ++i) divisorFunc(_slots[i], 1);
            drawable->drawImplementation(renderInfo);
            if (divisorFunc)
                for (size_t i = 0; i < _slots.size(); ++i) divisorFunc(_slots[i], 0);
#endif
        }
    protected:
        std::vector<unsigned int> _slots;
    };

    int LoaderGLTF::applyMeshInstancing(osg::Geometry* geom, osg::PrimitiveSet* p,
                                        const tinygltf::Primitive& primitive)
    {
        std::map<std::string, tinygltf::Value>::const_iterator eit =
            primitive.extensions.find("EXT_mesh_gpu_instancing");
        if (eit == primitive.extensions.end() || !geom || !p) return 0;

        const tinygltf::Value& ext = eit->second;
        if (!ext.Has("attributes")) return 0;
        const tinygltf::Value& attrs = ext.Get("attributes");
        std::vector<std::string> keys = attrs.Keys();
        if (keys.empty()) return 0;

        // Instancing is optional and off by default. The attribute channels are reported by the
        // pipeline and follow the aliased arrays of the compact layout; -1 means it is disabled,
        // in which case only the prototype is kept
        int slots[3] = { Pipeline::getInstancingAttributeSlot(0),
                         Pipeline::getInstancingAttributeSlot(1),
                         Pipeline::getInstancingAttributeSlot(2) };
        if (slots[0] < 0) return 0;

        const char* names[3] = { "TRANSLATION", "ROTATION", "SCALE" };
        int instanceCount = -1;
        osg::ref_ptr<osg::Vec3Array> transArr, scaleArr;  // for bounding box below
        for (int k = 0; k < 3; ++k)
        {
            if (!attrs.Has(names[k])) continue;
            int aID = attrs.Get(names[k]).GetNumberAsInt();
            if (aID < 0 || aID >= (int)_modelDef.accessors.size()) continue;

            tinygltf::Accessor& a = _modelDef.accessors[aID];
            int compNum = (a.type != TINYGLTF_TYPE_SCALAR) ? a.type : 1;
            int compSize = tinygltf::GetComponentSizeInBytes(a.componentType);
            if (instanceCount < 0) instanceCount = a.count;
            else if (instanceCount != a.count)
            { OSG_WARN << "[LoaderGLTF] Instancing attribute count mismatch\n"; return 0; }
            if (k == 1 ? (compNum != 4 || compSize != 4) : (compNum != 3 || compSize != 4))
            { OSG_WARN << "[LoaderGLTF] Unsupported instancing attribute " << names[k] << std::endl; continue; }

            const unsigned char* dataPtr = NULL; size_t offset = 0, stride = 0;
            if (a.bufferView >= 0)
            {
                const std::vector<unsigned char>& decoded = decodeMeshoptBufferView(a.bufferView);
                if (!decoded.empty()) dataPtr = decoded.data();
                else
                {
                    const tinygltf::BufferView& v = _modelDef.bufferViews[a.bufferView];
                    if (v.buffer >= 0 && v.buffer < (int)_modelDef.buffers.size())
                        dataPtr = (const unsigned char*)_modelDef.buffers[v.buffer].data.data();
                    offset = v.byteOffset + a.byteOffset;
                    stride = (v.byteStride > 0 && v.byteStride != (size_t)(compNum * compSize))
                           ? v.byteStride : 0;
                }
            }
            if (!dataPtr) continue;

            size_t count = a.count, bytes = count * compNum * compSize;
            if (k == 1)
            {
                osg::ref_ptr<osg::Vec4Array> arr = new osg::Vec4Array(count);
                copyBufferData(&(*arr)[0], &dataPtr[offset], bytes, stride, count);
                geom->setVertexAttribArray(slots[k], arr.get(), osg::Array::BIND_PER_VERTEX);
            }
            else
            {
                osg::ref_ptr<osg::Vec3Array> arr = new osg::Vec3Array(count);
                copyBufferData(&(*arr)[0], &dataPtr[offset], bytes, stride, count);
                geom->setVertexAttribArray(slots[k], arr.get(), osg::Array::BIND_PER_VERTEX);
                if (k == 0) transArr = arr; else scaleArr = arr;
            }
        }
        if (instanceCount <= 0) return 0;

        // The vertex array covers only the prototype quad; expand the initial bounding
        // box with all instance transforms, otherwise culled visitors will clip away
        // instances placed outside the prototype bounds.
        {
            osg::BoundingBox protoBB;
            osg::Array* va = geom->getVertexArray();
            if (va) { const osg::Vec3Array* vs = dynamic_cast<const osg::Vec3Array*>(va);
                      if (vs) for (size_t i = 0; i < vs->size(); ++i) protoBB.expandBy((*vs)[i]); }
            osg::Vec3 halfExt(0.5f, 0.5f, 0.5f);
            if (protoBB.valid())
                halfExt = osg::Vec3((protoBB.xMax() - protoBB.xMin()) * 0.5f,
                                    (protoBB.yMax() - protoBB.yMin()) * 0.5f,
                                    (protoBB.zMax() - protoBB.zMin()) * 0.5f);

            osg::BoundingBox fullBB;
            if (transArr.valid())
            {
                for (size_t i = 0; i < transArr->size(); ++i)
                {
                    osg::Vec3 sc = scaleArr.valid() ? (*scaleArr)[i] : osg::Vec3(1, 1, 1);
                    // Rotation may orient the prototype in any direction, so use the
                    // worst-case extent (diagonal) for a safe AABB
                    float r = halfExt.length();
                    const osg::Vec3& t = (*transArr)[i];
                    fullBB.expandBy(t - osg::Vec3(r * fabsf(sc.x()), r * fabsf(sc.y()), r * fabsf(sc.z())));
                    fullBB.expandBy(t + osg::Vec3(r * fabsf(sc.x()), r * fabsf(sc.y()), r * fabsf(sc.z())));
                }
                if (fullBB.valid()) geom->setInitialBound(fullBB);
            }
        }

        // Divisors: instance data advances once per instance, not per vertex.
        // Must be set after the VAO is bound (see InstanceDivisorCallback above);
        // a VertexAttribDivisor StateAttribute is applied too early on GLCore.
        // The callback is read-only during draw, so share one instance per attribute
        // combination (at most 8) instead of allocating one per geometry.
        unsigned int divisorMask = 0;
        for (int k = 0; k < 3; ++k) if (attrs.Has(names[k])) divisorMask |= (1 << k);

        static osg::ref_ptr<InstanceDivisorCallback> s_sharedDivisorCB[8];
        if (!s_sharedDivisorCB[divisorMask].valid())
        {
            s_sharedDivisorCB[divisorMask] = new InstanceDivisorCallback;
            for (int k = 0; k < 3; ++k)
                if (divisorMask & (1 << k)) s_sharedDivisorCB[divisorMask]->addSlot(slots[k]);
        }
        geom->setDrawCallback(s_sharedDivisorCB[divisorMask].get());

        osg::StateSet* ss = geom->getOrCreateStateSet();
        p->setNumInstances(instanceCount); p->dirty();
#if OSG_VERSION_GREATER_THAN(3, 3, 6)
        ss->setDefine("VERSE_INSTANCING");
#endif
        OSG_INFO << "[LoaderGLTF] EXT_mesh_gpu_instancing: " << instanceCount << " instances\n";
        return instanceCount;
    }

    bool LoaderGLTF::createMesh(osg::Geode* geode, tinygltf::Mesh& mesh, int meshIndex, int skinIndex)
    {
        SkinningData* sd = (skinIndex < 0) ? NULL : &_skinningDataList[skinIndex];
#if !DISABLE_SKINNING_DATA
        if (sd != NULL)
        {
            geode->setNodeMask(0);  // FIXME: ugly to hide original meshes
            geode->setUserValue("OriginalPlayerMesh", true);
        }
#endif

        for (size_t i = 0; i < mesh.primitives.size(); ++i)
        {
            GaussianPreparedData gsData;
            SkeletonPreparedData skData;
            const unsigned char* bufferData = NULL;
            std::map<std::string, int> extBufferViews;

            tinygltf::Primitive primitive = mesh.primitives[i];
            for (std::map<std::string, tinygltf::Value>::iterator it = primitive.extensions.begin();
                 it != primitive.extensions.end(); ++it)
            {
                const std::string& ext = it->first;
                std::vector<std::string> keys = it->second.Keys();
                if (ext == "KHR_gaussian_splatting") gsData.enabled = true;
                else if (g_extensions.find(ext) != g_extensions.end()) continue;
                else OSG_NOTICE << "[LoaderGLTF] Not-implemented extension: " << ext << std::endl;

                for (size_t i = 0; i < keys.size(); ++i)
                {
                    if (keys[i] == "extensions")
                    {
                        const tinygltf::Value& val = it->second.Get("extensions");
                        std::string subExt = "KHR_gaussian_splatting_compression_spz_2";
                        if (val.Has(subExt))
                        {
                            const tinygltf::Value& spz = val.Get(subExt);
                            if (spz.Has("bufferView")) extBufferViews[subExt] = spz.Get("bufferView").GetNumberAsInt();
                        }
                    }
                    else {}
                }
            }

            osg::ref_ptr<osg::Geometry> geom = gsData.enabled ? new GaussianGeometry : new osg::Geometry;
            if (gsData.enabled) static_cast<GaussianGeometry*>(geom.get())->setShDegrees(gsData.shDegrees);
            geom->setUseDisplayList(false); geom->setUseVertexBufferObjects(true);
            geom->setName(mesh.name + "_" + std::to_string(i));
            if (primitive.material >= 0)
            {
                auto findIter = _materialsMap.find(primitive.material);
                if (findIter != _materialsMap.end())
                    geom->setStateSet(findIter->second);
                else
                {
                    tinygltf::Material& material = _modelDef.materials[primitive.material];
                    createMaterial(geom->getOrCreateStateSet(), material);  // add material
                    _materialsMap[primitive.material] = geom->getStateSet();
                }
            }

            if (gsData.enabled && extBufferViews.find("KHR_gaussian_splatting_compression_spz_2") != extBufferViews.end())
            {
                osg::ref_ptr<osg::Geometry> geom2 =
                    createFromExtGaussianSplattingSPZ2(mesh.name, extBufferViews["KHR_gaussian_splatting_compression_spz_2"]);
                if (geom2.valid()) { geom2->setName(geom->getName()); geom = geom2; }
                geode->addDrawable(geom.get()); continue;
            }

            for (std::map<std::string, int>::iterator attrib = primitive.attributes.begin();
                 attrib != primitive.attributes.end(); ++attrib)
            {
                tinygltf::Accessor& attrAccessor = _modelDef.accessors[attrib->second];
                int size = attrAccessor.count; if (!size) continue;
                int compNum = (attrAccessor.type != TINYGLTF_TYPE_SCALAR) ? attrAccessor.type : 1;
                int compSize = tinygltf::GetComponentSizeInBytes(attrAccessor.componentType);
                int copySize = size * (compSize * compNum);

                size_t offset = 0, stride = 0;
                if (attrAccessor.bufferView >= 0)
                {
                    const std::vector<unsigned char>& decoded = decodeMeshoptBufferView(attrAccessor.bufferView);
                    if (!decoded.empty())
                    {
                        // A meshopt-compressed bufferView decodes to one shared pool that
                        // several accessors address through their own byteOffset (and a
                        // byteStride when the attributes are interleaved). Reading from
                        // offset 0 for every accessor handed the second primitive the
                        // first one's vertices, and the size check compared against a
                        // packed layout that does not exist in the decoded pool.
                        bufferData = decoded.data();
                        const tinygltf::Value& ext = _modelDef.bufferViews[attrAccessor.bufferView]
                                                    .extensions.at("EXT_meshopt_compression");
                        size_t extStride = ext.Has("byteStride")
                                           ? (size_t)ext.Get("byteStride").GetNumberAsInt() : 0;
                        stride = (extStride > 0 && extStride != (size_t)(compSize * compNum)) ? extStride : 0;
                        offset = (size_t)attrAccessor.byteOffset;
                        size_t elementSize = (size_t)(compSize * compNum);
                        size_t need = offset + (size - 1) * (stride ? stride : elementSize) + elementSize;
                        if (size <= 0 || decoded.size() < need)
                        {
                            OSG_WARN << "[LoaderGLTF] meshopt attribute data too small for "
                                     << attrib->first << " (need " << need << ", have "
                                     << decoded.size() << ")\n";
                            continue;
                        }
                    }
                    else
                    {
                        const tinygltf::BufferView& attrView = _modelDef.bufferViews[attrAccessor.bufferView];
                        if (attrView.buffer >= 0)
                        {
                            const tinygltf::Buffer& buffer = _modelDef.buffers[attrView.buffer];
                            bufferData = (const unsigned char*)buffer.data.data();
                        }
                        offset = attrView.byteOffset + attrAccessor.byteOffset;
                        stride = (attrView.byteStride > 0 && attrView.byteStride != (compSize * compNum))
                               ? attrView.byteStride : 0;
                    }
                }
                else
                    {}  // TODO: process certain extension buffer?

                if (bufferData == NULL)
                    { OSG_WARN << "[LoaderGLTF] No data buffer for " << attrib->first << std::endl; continue; }
                //std::cout << attrib->first << ": Size = " << size << ", Components = " << compNum
                //          << ", ComponentBytes = " << compSize << std::endl;

                if (attrib->first.compare("POSITION") == 0 && compNum == 3)
                {
                    osg::ref_ptr<osg::Vec3Array> va;
                    if (attrAccessor.componentType == TINYGLTF_COMPONENT_TYPE_FLOAT && compSize == 4)
                    {
                        va = new osg::Vec3Array(size);
                        copyBufferData(&(*va)[0], &bufferData[offset], copySize, stride, size);
#if OSG_VERSION_GREATER_THAN(3, 1, 8)
                        va->setNormalize(attrAccessor.normalized);
#endif
                    }
                    else if (compSize == 1 || compSize == 2)
                    {
                        // KHR_mesh_quantization (normalized byte/short positions)
                        va = readGltfVec3Array(&bufferData[offset], 0, stride, size, compSize,
                                               attrAccessor.componentType, attrAccessor.normalized);
                    }
                    else
                        OSG_WARN << "[LoaderGLTF] Unsupported POSITION component size " << compSize << std::endl;

                    if (va.valid())
                    {
                        if (!gsData.enabled) geom->setVertexArray(va.get());
                        else static_cast<GaussianGeometry*>(geom.get())->setPosition(va.get());
                    }
                }
                else if (attrib->first.compare("NORMAL") == 0 && compNum == 3)
                {
                    osg::ref_ptr<osg::Vec3Array> na;
                    if (attrAccessor.componentType == TINYGLTF_COMPONENT_TYPE_FLOAT && compSize == 4)
                    {
                        na = new osg::Vec3Array(size);
                        copyBufferData(&(*na)[0], &bufferData[offset], copySize, stride, size);
#if OSG_VERSION_GREATER_THAN(3, 1, 8)
                        na->setNormalize(attrAccessor.normalized);
#endif
                    }
                    else if (compSize == 1 || compSize == 2)
                    {
                        // KHR_mesh_quantization (normalized byte/short normals)
                        na = readGltfVec3Array(&bufferData[offset], 0, stride, size, compSize,
                                               attrAccessor.componentType, attrAccessor.normalized);
                    }
                    else
                        OSG_WARN << "[LoaderGLTF] Unsupported NORMAL component size " << compSize << std::endl;

                    if (na.valid())
                    {
                        if (!gsData.enabled) geom->setNormalArray(na.get());
                        geom->setNormalBinding(osg::Geometry::BIND_PER_VERTEX);
                    }
                }
                else if (attrib->first.compare("TANGENT") == 0 && compNum == 4)
                {
                    osg::ref_ptr<osg::Vec4Array> ta;
                    if (attrAccessor.componentType == TINYGLTF_COMPONENT_TYPE_FLOAT && compSize == 4)
                    {
                        ta = new osg::Vec4Array(size);
                        copyBufferData(&(*ta)[0], &bufferData[offset], copySize, stride, size);
#if OSG_VERSION_GREATER_THAN(3, 1, 8)
                        ta->setNormalize(attrAccessor.normalized);
#endif
                    }
                    else if (compSize == 1 || compSize == 2)
                    {
                        // KHR_mesh_quantization (normalized byte/short tangents)
                        ta = readGltfVec4Array(&bufferData[offset], 0, stride, size, compSize,
                                               attrAccessor.componentType, attrAccessor.normalized);
                    }
                    else
                        OSG_WARN << "[LoaderGLTF] Unsupported TANGENT component size " << compSize << std::endl;

                    if (ta.valid())
                    {
                        if (!gsData.enabled) geom->setVertexAttribArray(6, ta.get());
                        geom->setVertexAttribBinding(6, osg::Geometry::BIND_PER_VERTEX);
                    }
                }
                else if (attrib->first.find("COLOR") == 0 && compNum == 4)
                {
                    osg::ref_ptr<osg::Array> ca;
                    if (compSize == 1)
                    {
                        osg::Vec4ubArray* ca4ub = new osg::Vec4ubArray(size); ca = ca4ub;
                        copyBufferData(&(*ca4ub)[0], &bufferData[offset], copySize, stride, size);
                    }
                    else if (compSize == 2)
                    {
                        static const float invUS = 1.0f / (float)std::numeric_limits<unsigned short>::max();
                        osg::ref_ptr<osg::Vec4usArray> ca4us = new osg::Vec4usArray(size);
                        copyBufferData(&(*ca4us)[0], &bufferData[offset], copySize, stride, size);

                        osg::Vec4Array* ca4f = new osg::Vec4Array(size); ca = ca4f;
                        for (size_t cc = 0; cc < size; ++cc)
                        {
                            const osg::Vec4us& v = (*ca4us)[cc];
                            (*ca4f)[cc] = osg::Vec4(v[0], v[1], v[2], v[3]) * invUS;
                        }
                    }
                    else if (compSize == 4)
                    {
                        osg::Vec4Array* ca4f = new osg::Vec4Array(size); ca = ca4f;
                        copyBufferData(&(*ca4f)[0], &bufferData[offset], copySize, stride, size);
                    }
                    else
                    {
                        OSG_WARN << "[LoaderGLTF] Unsupported component size " << compSize
                                 << " of " << attrib->first << std::endl;
                    }

                    if (ca.valid())
                    {
                        if (gsData.enabled)
                        {
                            if (compSize == 1)
                                applySH(gsData, 0, 0, static_cast<osg::Vec4ubArray*>(ca.get()), size, compSize);
                            else if (compSize == 4)
                                applySH(gsData, 0, 0, static_cast<osg::Vec4Array*>(ca.get()), size, compSize);
                        }
                        else
                        {
#if OSG_VERSION_GREATER_THAN(3, 1, 8)
                            ca->setNormalize(attrAccessor.normalized);
#endif
                            if (!gsData.enabled) geom->setColorArray(ca.get());
                            geom->setColorBinding(osg::Geometry::BIND_PER_VERTEX);
                        }
                    }
                }
                else if (attrib->first.find("TEXCOORD_") != std::string::npos && compNum == 2)
                {
                    int texUnit = atoi(attrib->first.substr(9).c_str());
                    if (texUnit > 7)
                    {
                        OSG_WARN << "[LoaderGLTF] Tex-coord index too large and will be ignored: "
                                 << attrib->first << std::endl;
                    }
                    else
                    {
                        osg::ref_ptr<osg::Vec2Array> ta;
                        if (attrAccessor.componentType == TINYGLTF_COMPONENT_TYPE_FLOAT && compSize == 4)
                        {
                            ta = new osg::Vec2Array(size);
                            copyBufferData(&(*ta)[0], &bufferData[offset], copySize, stride, size);
#if OSG_VERSION_GREATER_THAN(3, 1, 8)
                            ta->setNormalize(attrAccessor.normalized);
#endif
                        }
                        else if (compSize == 1 || compSize == 2)
                        {
                            // KHR_mesh_quantization (normalized byte/short UVs)
                            ta = readGltfVec2Array(&bufferData[offset], 0, stride, size, compSize,
                                                   attrAccessor.componentType, attrAccessor.normalized);
                        }
                        else
                            OSG_WARN << "[LoaderGLTF] Unsupported TEXCOORD component size "
                                     << compSize << std::endl;

                        if (ta.valid() && !gsData.enabled) geom->setTexCoordArray(texUnit, ta.get());
                    }
                }
                else if (attrib->first.find("JOINTS_") != std::string::npos && compNum == 4)
                {
                    int jID = atoi(attrib->first.substr(7).c_str());
                    if (jID == 0)  // FIXME: joints group > 0?
                    {
                        if (compSize == 1)
                        {
                            skData.jointList0.resize(size * compNum);
                            copyBufferData(&skData.jointList0[0], &bufferData[offset], copySize, stride, size);
                        }
                        else
                        {
                            skData.jointList1.resize(size * compNum);
                            copyBufferData(&skData.jointList1[0], &bufferData[offset], copySize, stride, size);
                        }
                        // Also expose the decoded joint ids for application-side
                        // (CPU) skinning of custom rigs (e.g. peds24 crowd bodies).
                        osg::ref_ptr<osg::FloatArray> jIds = new osg::FloatArray(size * compNum);
                        const size_t elemSize = (size_t)compSize * compNum;
                        for (int vi = 0; vi < size; ++vi)
                        {
                            const unsigned char* src = bufferData + offset +
                                (stride ? stride : elemSize) * (size_t)vi;
                            for (int c = 0; c < compNum; ++c)
                                (*jIds)[vi * compNum + c] = readGltfComponent(
                                    src + (size_t)c * (size_t)compSize,
                                    attrAccessor.componentType, attrAccessor.normalized);
                        }
                        jIds->setName("JointIds");
                        geom->getOrCreateUserDataContainer()->addUserObject(jIds.get());
                    }
                }
                else if (attrib->first.find("WEIGHTS_") != std::string::npos && compSize == 4 && compNum == 4)
                {
                    int wID = atoi(attrib->first.substr(8).c_str());
                    if (wID == 0)  // FIXME: weights group > 0?
                    {
                        skData.weightList.resize(size * compNum);
                        copyBufferData(&skData.weightList[0], &bufferData[offset], copySize, stride, size);
                    }
                }
                else if (attrib->first.find("WEIGHTS_") != std::string::npos && compNum == 4 && compSize <= 4)
                {
                    // UBYTE/USHORT normalized weights (peds24 crowd bodies) for CPU skinning.
                    if (atoi(attrib->first.substr(8).c_str()) == 0)
                    {
                        osg::ref_ptr<osg::FloatArray> wIds = new osg::FloatArray(size * compNum);
                        const size_t elemSize = (size_t)compSize * compNum;
                        for (int vi = 0; vi < size; ++vi)
                        {
                            const unsigned char* src = bufferData + offset +
                                (stride ? stride : elemSize) * (size_t)vi;
                            for (int c = 0; c < compNum; ++c)
                                (*wIds)[vi * compNum + c] = readGltfComponent(
                                    src + (size_t)c * (size_t)compSize,
                                    attrAccessor.componentType, attrAccessor.normalized);
                        }
                        wIds->setName("JointWeights");
                        geom->getOrCreateUserDataContainer()->addUserObject(wIds.get());
                    }
                }
                else if (attrib->first.find("KHR_gaussian_splatting:SH_DEGREE") != std::string::npos && compSize == 4 && compNum == 3)
                {
                    int degreeID = 0, coefID = 0, total = 0;
                    std::sscanf(attrib->first.c_str(), "KHR_gaussian_splatting:SH_DEGREE_%d_COEF_%d", &degreeID, &coefID);
                    for (int i = 0; i < degreeID; ++i) total += (i * 2 + 1); total += coefID;

                    osg::ref_ptr<osg::Vec3Array> coef = new osg::Vec3Array(size);
                    copyBufferData(&(*coef)[0], &bufferData[offset], copySize, stride, size);
                    applySH(gsData, total / 4, total % 4, coef.get(), size, compSize);
                }
                else if ((attrib->first.compare("KHR_gaussian_splatting:ROTATION") == 0 ||
                          attrib->first.compare("_ROTATION") == 0) && compSize == 4 && compNum == 4)
                {
                    gsData.quat = new osg::Vec4Array(size);
                    copyBufferData(&(*gsData.quat)[0], &bufferData[offset], copySize, stride, size);
                }
                else if ((attrib->first.compare("KHR_gaussian_splatting:SCALE") == 0 ||
                          attrib->first.compare("_SCALE") == 0) && compSize == 4 && compNum == 3)
                {
                    gsData.scale = new osg::Vec3Array(size);
                    copyBufferData(&(*gsData.scale)[0], &bufferData[offset], copySize, stride, size);
                }
                else if (attrib->first.compare("KHR_gaussian_splatting:OPACITY") == 0 && compSize == 4 && compNum == 1)
                {
                    gsData.alpha = new osg::FloatArray(size);
                    copyBufferData(&(*gsData.alpha)[0], &bufferData[offset], copySize, stride, size);
                }
                else if (attrib->first.compare("_BATCHID") == 0 && compNum == 1)
                {
                    // 3D Tiles per-feature id. SaveScene3dtiles also stores it in node
                    // extras, but tiles written by other tools only carry the attribute,
                    // so keep the (constant) first value for the verse_tiles reader.
                    if (bufferData && (compSize == 1 || compSize == 2 || compSize == 4))
                    {
                        const unsigned char* src = bufferData + offset;
                        int batchId = 0;
                        if (attrAccessor.componentType == TINYGLTF_COMPONENT_TYPE_FLOAT)
                        {   // SaveScene3dtiles writes _BATCHID as float
                            float v = 0.0f; memcpy(&v, src, 4); batchId = (int)(v + 0.5f);
                        }
                        else if (compSize == 1) batchId = (int)(*src);
                        else if (compSize == 2) { unsigned short v = 0; memcpy(&v, src, 2); batchId = (int)v; }
                        else { unsigned int v = 0; memcpy(&v, src, 4); batchId = (int)v; }
                        geom->setUserValue("BatchId", batchId);
                        if (attrAccessor.componentType == TINYGLTF_COMPONENT_TYPE_FLOAT && size > 0)
                        {   // Merged tiles carry one id per vertex; keep them all so the
                            // inspector can resolve the batch from the picked triangle
                            osg::ref_ptr<osg::FloatArray> ids = new osg::FloatArray(size);
                            copyBufferData(&(*ids)[0], src, copySize, stride, size);
                            ids->setName("BatchIds");
                            geom->getOrCreateUserDataContainer()->addUserObject(ids.get());
                        }
                    }
                    else
                        OSG_WARN << "[LoaderGLTF] Invalid _BATCHID component size "
                                 << compSize << std::endl;
                }
                else if (((attrib->first.compare("_WHEEL") == 0 || attrib->first.compare("_LAMP") == 0 ||
                           attrib->first.compare("_SLOT") == 0 || attrib->first.compare("_CLS") == 0 ||
                           attrib->first.compare("_PART") == 0) && compNum == 1))
                {
                    // Per-vertex asset tags: vehicle wheel/lamp roles and crowd body
                    // slot/class/part ids. KHR_mesh_quantization can store them as
                    // byte/short/float, so decode every component size.
                    const char* tagName = "WheelIds";
                    if (attrib->first == "_LAMP") tagName = "LampRoles";
                    else if (attrib->first == "_SLOT") tagName = "SlotIds";
                    else if (attrib->first == "_CLS") tagName = "ClsIds";
                    else if (attrib->first == "_PART") tagName = "PartIds";
                    if (attrAccessor.componentType == TINYGLTF_COMPONENT_TYPE_FLOAT && compSize == 4)
                    {
                        osg::ref_ptr<osg::FloatArray> tags = new osg::FloatArray(size);
                        copyBufferData(&(*tags)[0], &bufferData[offset], copySize, stride, size);
                        tags->setName(tagName);
                        geom->getOrCreateUserDataContainer()->addUserObject(tags.get());
                    }
                    else if (compSize == 1 || compSize == 2 || compSize == 4)
                    {
                        osg::ref_ptr<osg::FloatArray> tags = new osg::FloatArray(size);
                        const size_t elemSize = (size_t)compSize;
                        for (int ti = 0; ti < size; ++ti)
                        {
                            const unsigned char* src = bufferData + offset +
                                (stride ? stride : elemSize) * (size_t)ti;
                            (*tags)[ti] = readGltfComponent(src, attrAccessor.componentType,
                                                            attrAccessor.normalized);
                        }
                        tags->setName(tagName);
                        geom->getOrCreateUserDataContainer()->addUserObject(tags.get());
                    }
                    else
                        OSG_WARN << "[LoaderGLTF] Unsupported " << attrib->first << " component size "
                                 << compSize << std::endl;
                }
                else
                {
                    OSG_WARN << "[LoaderGLTF] Unsupported attribute " << attrib->first << " with "
                             << compNum << "-components and dataSize=" << compSize << std::endl;
                }
            }  // for (std::map<std::string, int>::iterator attrib ...)

            osg::Vec3Array* va = NULL;
            if (gsData.enabled)
            {
                GaussianGeometry* gaussian = static_cast<GaussianGeometry*>(geom.get());
                if (gsData.scale.valid() && gsData.quat.valid() && gsData.alpha.valid())
                    gaussian->setScaleAndRotation(gsData.scale.get(), gsData.quat.get(), gsData.alpha.get());
                for (int k = 0; k < 4; ++k)
                {
                    if (gsData.red[k].valid()) gaussian->setShRed(k, gsData.red[k].get());
                    if (gsData.green[k].valid()) gaussian->setShGreen(k, gsData.green[k].get());
                    if (gsData.blue[k].valid()) gaussian->setShBlue(k, gsData.blue[k].get());
                }
            }
            else
            {
                va = static_cast<osg::Vec3Array*>(geom->getVertexArray());
                if (!va || (va && va->empty())) continue;
            }

            // Configure primitive index array
            osg::ref_ptr<osg::PrimitiveSet> p;
            if (primitive.indices < 0)
                p = new osg::DrawArrays(GL_POINTS, 0, va ? va->size() : 0);
            else
            {
                tinygltf::Accessor indexAccessor = _modelDef.accessors[primitive.indices];
                const tinygltf::BufferView& indexView = _modelDef.bufferViews[indexAccessor.bufferView];
                if (indexView.target == 0)
                    p = new osg::DrawArrays(GL_POINTS, 0, va ? va->size() : 0);
                else  // ELEMENT_ARRAY_BUFFER = 34963
                {
                    int compSize = tinygltf::GetComponentSizeInBytes(indexAccessor.componentType);
                    int size = indexAccessor.count; if (!size) continue;
                    const std::vector<unsigned char>& decoded = decodeMeshoptBufferView(indexAccessor.bufferView);
                    if (!decoded.empty())
                    {
                        // The meshopt decoder in decodeMeshoptBufferView() always produces
                        // 32-bit indices (mode TRIANGLES/INDICES), while the accessor's
                        // byteOffset still counts in the component size of the original
                        // view (u16 for most models, and several accessors share one
                        // compressed index pool). Convert the offset into the 32-bit pool
                        // before narrowing: reading from offset 0 handed every primitive
                        // after the first one another primitive's indices, which then
                        // indexed past the vertex array.
                        size_t firstIndex = compSize > 0 ? ((size_t)indexAccessor.byteOffset / (size_t)compSize) : 0;
                        if (decoded.size() < (firstIndex + (size_t)size) * 4)
                        {
                            OSG_WARN << "[LoaderGLTF] meshopt index data too small (need "
                                     << ((firstIndex + (size_t)size) * 4) << ", have "
                                     << decoded.size() << ")\n";
                            continue;
                        }
                        const unsigned int* src = (const unsigned int*)decoded.data() + firstIndex;
                        if (compSize == 1)
                        {
                            osg::DrawElementsUByte* de = new osg::DrawElementsUByte(GL_POINTS, size); p = de;
                            for (int i = 0; i < size; ++i) (*de)[i] = (unsigned char)src[i];
                        }
                        else if (compSize == 2)
                        {
                            osg::DrawElementsUShort* de = new osg::DrawElementsUShort(GL_POINTS, size); p = de;
                            for (int i = 0; i < size; ++i) (*de)[i] = (unsigned short)src[i];
                        }
                        else if (compSize == 4)
                        {
                            osg::DrawElementsUInt* de = new osg::DrawElementsUInt(GL_POINTS, size); p = de;
                            memcpy(&(*de)[0], src, (size_t)size * 4);
                        }
                        else OSG_WARN << "[LoaderGLTF] Unknown size " << compSize << std::endl;

                        // Meshopt-compressed index buffers are triangles by construction
                        p->setMode(GL_TRIANGLES);
                    }
                    else
                    {
                        const tinygltf::Buffer& indexBuffer = _modelDef.buffers[indexView.buffer];
                        size_t stride = (indexView.byteStride > 0 && indexView.byteStride != compSize)
                                      ? indexView.byteStride : 0;
                        size_t offset = indexView.byteOffset + indexAccessor.byteOffset;
                        switch (compSize)
                        {
                        case 1:
                            {
                                osg::DrawElementsUByte* de = new osg::DrawElementsUByte(GL_POINTS, size); p = de;
                                copyBufferData(&(*de)[0], &indexBuffer.data[offset], size * compSize, stride, size);
                            }
                            break;
                        case 2:
                            {
                                osg::DrawElementsUShort* de = new osg::DrawElementsUShort(GL_POINTS, size); p = de;
                                copyBufferData(&(*de)[0], &indexBuffer.data[offset], size * compSize, stride, size);
                            }
                            break;
                        case 4:
                            {
                                osg::DrawElementsUInt* de = new osg::DrawElementsUInt(GL_POINTS, size); p = de;
                                copyBufferData(&(*de)[0], &indexBuffer.data[offset], size * compSize, stride, size);
                            }
                            break;
                        default:
                            OSG_WARN << "[LoaderGLTF] Unknown size " << compSize << std::endl; break;
                        }
                    }
                }
            }

            switch (primitive.mode)
            {
            case TINYGLTF_MODE_POINTS: p->setMode(GL_POINTS); break;
            case TINYGLTF_MODE_LINE: p->setMode(GL_LINES); break;
            case TINYGLTF_MODE_LINE_LOOP: p->setMode(GL_LINE_LOOP); break;
            case TINYGLTF_MODE_LINE_STRIP: p->setMode(GL_LINE_STRIP); break;
            case TINYGLTF_MODE_TRIANGLES: p->setMode(GL_TRIANGLES); break;
            case TINYGLTF_MODE_TRIANGLE_STRIP: p->setMode(GL_TRIANGLE_STRIP); break;
            case TINYGLTF_MODE_TRIANGLE_FAN: p->setMode(GL_TRIANGLE_FAN); break;
            default: OSG_WARN << "[LoaderGLTF] Unknown primitive " << primitive.mode << std::endl; continue;
            }

            // Apply to geode and create material
            if (!gsData.enabled)
            {
                applyMeshInstancing(geom.get(), p.get(), primitive);
                geom->addPrimitiveSet(p.get());
            }
            else static_cast<GaussianGeometry*>(geom.get())->finalize();
            geode->addDrawable(geom.get());

            // Handle skinning data
            if (sd != NULL && !skData.weightList.empty())
            {
                typedef std::pair<osg::Transform*, float> JointWeightPair;
                PlayerAnimation::GeometryJointData gjData;
                for (size_t w = 0; w < skData.weightList.size(); w += 4)
                {
                    PlayerAnimation::GeometryJointData::JointWeights jwMap;
                    osg::Transform* tList[4] = { NULL };
                    for (int k = 0; k < 4; ++k)
                    {
                        int jID = skData.jointList0.empty() ? (int)skData.jointList1[w + k]
                                                            : (int)skData.jointList0[w + k];
                        if (jID < 0 || jID >= sd->joints.size())
                        {
                            OSG_WARN << "[LoaderGLTF] Invalid joint index " << jID
                                     << " for weight index " << (w + k) << std::endl;
                            continue;
                        }

                        osg::Node* n = _nodeCreationMap[sd->joints[jID]];
                        if (n && n->asGroup()) tList[k] = n->asGroup()->asTransform();
                        if (tList[k]) jwMap.push_back(JointWeightPair(tList[k], skData.weightList[w + k]));
                        else OSG_WARN << "[LoaderGLTF] No joint with ID = " << sd->joints[jID]
                                      << " for weight index " << (w + k) << std::endl;
                    }
                    gjData._weightList.push_back(jwMap);
                }

                gjData._stateset = geom->getStateSet();
                sd->jointData[geom.get()] = gjData;
                sd->meshList.push_back(geom.get());
            }

            // Handle blendshapes
            for (size_t j = 0; j < primitive.targets.size(); ++j)
                createBlendshapeData(geom.get(), primitive.targets[j]);
        }  // for (size_t i = 0; i < mesh.primitives.size(); ++i)

        std::vector<double> weights = mesh.weights; tinygltf::Value nameValue;
        if (mesh.extras.Has("targetNames")) nameValue = mesh.extras.Get("targetNames");
        if (weights.empty())
        {
            tinygltf::Value::Array names;
            for (std::map<VrmCharacterData::BlendshapeIndex, std::string>::iterator
                 it = _vrmCharacterData.blendshapeIndices.begin(); it != _vrmCharacterData.blendshapeIndices.end(); ++it)
            {
                unsigned int id = it->first.second; if (it->first.first != meshIndex) continue;
                if (weights.size() <= id) { weights.resize(id + 1, 0.0); names.resize(id + 1, tinygltf::Value("")); }

                VrmCharacterData::BlendshapeSubdata& sd = _vrmCharacterData.blendshapeMap[it->second];
                for (size_t i = 0; i < sd.binds.size(); ++i)
                { if (sd.binds[i].index.second == id) weights[id] = 0.0f; }
                names[id] = tinygltf::Value(it->second);
            }
            nameValue = tinygltf::Value(names);
        }
        applyBlendshapeWeights(geode, weights, nameValue);
        return true;
    }

    static osg::Texture2D* createDefaultTextureForColor(const osg::Vec4& color)
    {
        osg::ref_ptr<osg::Image> image = new osg::Image;
        image->allocateImage(1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE);
        image->setInternalTextureFormat(GL_RGBA8);

        osg::Vec4ub* ptr = (osg::Vec4ub*)image->data();
        *ptr = osg::Vec4ub(color[0] * 255, color[1] * 255, color[2] * 255, color[3] * 255);

        osg::ref_ptr<osg::Texture2D> tex2D = new osg::Texture2D;
        tex2D->setFilter(osg::Texture2D::MIN_FILTER, osg::Texture2D::NEAREST);
        tex2D->setFilter(osg::Texture2D::MAG_FILTER, osg::Texture2D::NEAREST);
        tex2D->setWrap(osg::Texture2D::WRAP_S, osg::Texture2D::REPEAT);
        tex2D->setWrap(osg::Texture2D::WRAP_T, osg::Texture2D::REPEAT);
        tex2D->setImage(image.get()); return tex2D.release();
    }

    void LoaderGLTF::createMaterial(osg::StateSet* ss, tinygltf::Material material)
    {
        // Shininess(RGB) = Occlusion/Roughness/Metallic, Ambient = Occlusion
        int baseID = material.pbrMetallicRoughness.baseColorTexture.index;
        int roughnessID = material.pbrMetallicRoughness.metallicRoughnessTexture.index;
        int normalID = material.normalTexture.index;
        int emissiveID = material.emissiveTexture.index;
        int occlusionID = material.occlusionTexture.index;

        // The archived KHR_techniques_webgl extension (still widely used by old 3D-tiles
        // generators) binds textures through technique uniforms instead of PBR fields
        int techTexID = -1;
        tinygltf::ExtensionMap::const_iterator mExtIt = material.extensions.find("KHR_techniques_webgl");
        tinygltf::ExtensionMap::const_iterator gExtIt = _modelDef.extensions.find("KHR_techniques_webgl");
        if (mExtIt != material.extensions.end() && gExtIt != _modelDef.extensions.end())
        {
            const tinygltf::Value& mExt = mExtIt->second, gExt = gExtIt->second;
            if (mExt.IsObject() && mExt.Has("technique") && mExt.Has("values")
                && gExt.IsObject() && gExt.Has("techniques"))
            {
                const tinygltf::Value& techniques = gExt.Get("techniques");
                int techIndex = mExt.Get("technique").GetNumberAsInt();
                if (techIndex >= 0 && techIndex < (int)techniques.ArrayLen())
                {
                    const tinygltf::Value& uniforms = techniques.Get((size_t)techIndex).Get("uniforms");
                    const tinygltf::Value& values = mExt.Get("values");
                    std::vector<std::string> keys = uniforms.Keys();
                    for (size_t i = 0; i < keys.size(); ++i)
                    {
                        const tinygltf::Value& uni = uniforms.Get(keys[i]);
                        if (!uni.IsObject() || !uni.Has("type") || !values.Has(keys[i])) continue;
                        int uniType = uni.Get("type").GetNumberAsInt();
                        // 35678/35679/35680 = GL_SAMPLER_2D/3D/CUBE
                        if (uniType < 35678 || uniType > 35680) continue;

                        const tinygltf::Value& v = values.Get(keys[i]);
                        int texIndex = -1;
                        if (v.IsObject())
                        {
                            // glTF-style texture info: {"index": 0, "texCoord": 0}
                            if (v.Has("index")) texIndex = v.Get("index").GetNumberAsInt();
                        }
                        else if (v.IsInt() || v.IsReal()) texIndex = v.GetNumberAsInt();
                        if (texIndex >= 0 && texIndex < (int)_modelDef.textures.size() && techTexID < 0)
                            techTexID = texIndex;  // use the first sampler as diffuse map
                    }
                }
            }
        }

        osg::Vec4 baseColor(linearToSRGB(material.pbrMetallicRoughness.baseColorFactor[0]),
                            linearToSRGB(material.pbrMetallicRoughness.baseColorFactor[1]),
                            linearToSRGB(material.pbrMetallicRoughness.baseColorFactor[2]),
                            material.pbrMetallicRoughness.baseColorFactor[3]);
        if (baseID >= 0 && baseID < _modelDef.textures.size())
            ss->setTextureAttributeAndModes(0, createTexture(uniformNames[0], _modelDef.textures[baseID]));
        else if (techTexID >= 0)
            ss->setTextureAttributeAndModes(0, createTexture(uniformNames[0], _modelDef.textures[techTexID]));
        else
        {
            osg::Texture2D* tex2D = createDefaultTextureForColor(baseColor);
            if (tex2D) ss->setTextureAttributeAndModes(0, tex2D);
        }

        // Also provide the classic osg::Material carrying the base color. Besides being used by the
        // compatibility (fixed-function) rendering, osgVerse's fixed-function removal turns it into
        // a per-vertex color array in GL3/GLES builds. The pipeline shaders multiply the diffuse
        // texture by osg_Color, and a geometry without a color array reads that attribute back as
        // (0, 0, 0, 0) in a core/GLES context, which turns the whole model black
        osg::ref_ptr<osg::Material> mtl = new osg::Material;
        mtl->setDiffuse(osg::Material::FRONT_AND_BACK, baseColor);
        mtl->setAmbient(osg::Material::FRONT_AND_BACK, baseColor);
        mtl->setSpecular(osg::Material::FRONT_AND_BACK, osg::Vec4(0.0f, 0.0f, 0.0f, 1.0f));
        ss->setAttribute(mtl.get());

        if (normalID >= 0)
            ss->setTextureAttributeAndModes(1, createTexture(uniformNames[1], _modelDef.textures[normalID]));
        if (_usingMaterialPBR > 1 || (normalID >= 0 && _usingMaterialPBR > 0))
        {
            // Load or create Occlusion-Roughnes-Metallic texture
            std::pair<int, int> ormKey(occlusionID, roughnessID);
            if (_ormImageMap.find(ormKey) != _ormImageMap.end() && (occlusionID >= 0 || roughnessID >= 0))
            {
                osg::ref_ptr<osg::Texture2D> tex2D = new osg::Texture2D;
                tex2D->setResizeNonPowerOfTwoHint(false);
                tex2D->setWrap(osg::Texture2D::WRAP_S, osg::Texture2D::REPEAT);
                tex2D->setWrap(osg::Texture2D::WRAP_T, osg::Texture2D::REPEAT);

                osg::Image* sharedORM = _ormImageMap[ormKey].get();
                tex2D->setImage(sharedORM); tex2D->setName(sharedORM->getName());
                tex2D->setFilter(osg::Texture2D::MIN_FILTER,
                    sharedORM->isCompressed() ? osg::Texture2D::LINEAR: osg::Texture2D::LINEAR_MIPMAP_LINEAR);
                tex2D->setFilter(osg::Texture2D::MAG_FILTER, osg::Texture2D::LINEAR);
                ss->setTextureAttributeAndModes(3, tex2D.get());
            }
            else
            {
                // Load occlusion texture and combine ORM
                osg::ref_ptr<osg::Texture> ormNewInput; bool compressed = false;
                if (occlusionID >= 0)
                    ormNewInput = createTexture(uniformNames[4], _modelDef.textures[occlusionID]);
                if (ormNewInput.valid())
                {
                    // https://github.com/KhronosGroup/glTF/blob/main/specification/2.0/schema/material.occlusionTextureInfo.schema.json
                    // According to the document:
                    //   - "A value of `0.0` means no occlusion. A value of `1.0` means full occlusion..."
                    //   - The input AO value should be reset to '1.0 - value' to avoid mis-understanding in shaders
                    osg::Texture* t = static_cast<osg::Texture*>(ss->getTextureAttribute(3, osg::StateAttribute::TEXTURE));
                    ss->setTextureAttributeAndModes(3, constructOcclusionRoughnessMetallic(t, ormNewInput.get(), 0, -1, -1, true));
                    if (!compressed && ormNewInput->getNumImages() > 0) compressed = ormNewInput->getImage(0)->isCompressed();
                }

                // Load metallic-roughness texture and combine ORM
                if (roughnessID >= 0 && roughnessID < _modelDef.textures.size())
                    ormNewInput = createTexture(uniformNames[3], _modelDef.textures[roughnessID]);
                else
                    ormNewInput = createDefaultTextureForColor(osg::Vec4(
                        1.0f, material.pbrMetallicRoughness.roughnessFactor, material.pbrMetallicRoughness.metallicFactor, 1.0f));
                if (ormNewInput.valid())
                {
                    /*if (occlusionID < 0)
                        ss->setTextureAttributeAndModes(3, ormNewInput.get());  // directly use GLTF's XRM texture?
                    else*/
                    {
                        // https://github.com/KhronosGroup/glTF/blob/main/specification/2.0/schema/material.pbrMetallicRoughness.schema.json
                        osg::Texture* t = static_cast<osg::Texture*>(ss->getTextureAttribute(3, osg::StateAttribute::TEXTURE));
                        ss->setTextureAttributeAndModes(3, constructOcclusionRoughnessMetallic(t, ormNewInput.get(), -1, 1, 2));
                        if (!compressed && ormNewInput->getNumImages() > 0) compressed = ormNewInput->getImage(0)->isCompressed();
                    }
                }

                // Compress ORM output if necessary
                osg::Texture* ormOutput = static_cast<osg::Texture*>(ss->getTextureAttribute(3, osg::StateAttribute::TEXTURE));
                if (ormOutput && compressed)
                {
#if true
                    if (ormOutput->getNumImages() > 0) ormOutput->setImage(0, compressImage(*ormOutput->getImage(0)));
#else
                    ormOutput->setInternalFormatMode(osg::Texture::USE_S3TC_DXT1_COMPRESSION);
#endif
                    ormOutput->setFilter(osg::Texture2D::MIN_FILTER, osg::Texture2D::LINEAR);
                }
                if (ormOutput && ormOutput->getNumImages() > 0) _ormImageMap[ormKey] = ormOutput->getImage(0);
            }

            // Load emission texture
            if (emissiveID >= 0)
                ss->setTextureAttributeAndModes(5, createTexture(uniformNames[5], _modelDef.textures[emissiveID]));
            else
            {
                osg::Vec3 emission(material.emissiveFactor[0], material.emissiveFactor[1], material.emissiveFactor[2]);
                if (emission.length2() > 0.0f)
                {
                    osg::Texture2D* tex2D = createDefaultTextureForColor(
                        osg::Vec4(emission[0], emission[1], emission[2], emission.length()));
                    if (tex2D) ss->setTextureAttributeAndModes(5, tex2D);
                }
            }
        }

        // Setup other material attributes
        if (_usingMaterialPBR <= 0)
        {
            if (material.alphaMode.compare("BLEND") == 0) ss->setRenderingHint(osg::StateSet::TRANSPARENT_BIN);
            else ss->setRenderingHint(osg::StateSet::OPAQUE_BIN);
        }
        if (material.doubleSided) ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
        else ss->setMode(GL_CULL_FACE, osg::StateAttribute::ON);

#if defined(OSG_GLES1_AVAILABLE) || defined(OSG_GLES2_AVAILABLE) || defined(OSG_GLES3_AVAILABLE)
        // Do nothing?
#else
        if (!material.extras_json_string.empty())
            MaterialGraph::instance()->readFromBlender(material.extras_json_string, *ss);
#endif
    }

    osg::Texture* LoaderGLTF::createTexture(const std::string& name, tinygltf::Texture& tex)
    {
        if (tex.source < 0 || tex.source >= _modelDef.images.size())
        {
            const std::string& ext = tex.extensions_json_string;
            if (!ext.empty())
            {
                size_t pos0 = ext.find("\"source\":");
                if (pos0 != std::string::npos)
                {
                    size_t pos1 = ext.find_first_of("},", pos0 + 9);
                    tex.source = atoi(ext.substr(pos0 + 9, pos1 - pos0 - 9).c_str());
                }
            }
            if (tex.source < 0 || tex.source >= _modelDef.images.size())
            {
                OSG_WARN << "[LoaderGLTF] Invalid texture source index: " << tex.source
                         << " for " << name << ", ext = " << ext << std::endl; return NULL;
            }
        }

        tinygltf::Image& imageSrc = _modelDef.images[tex.source];
        if (imageSrc.image.empty()) return NULL;

        osg::ref_ptr<osg::Image> image2D = _imageMap[tex.source].get();
        if (!image2D)
        {
            osg::ref_ptr<osg::Image> image;
            if (imageSrc.width < 1 || imageSrc.height < 1)
            {
                const unsigned char* rawBytes = imageSrc.image.empty() ? NULL : &imageSrc.image[0];
                int rawSize = (int)imageSrc.image.size();
                bool isKtx = imageSrc.mimeType.find("ktx") != std::string::npos ||
                             isKtx2Payload(rawBytes, rawSize) || isKtx1Payload(rawBytes, rawSize);
                if (isKtx)
                {
                    std::stringstream dataIn(std::ios::in | std::ios::out | std::ios::binary);
                    dataIn.write((const char*)rawBytes, rawSize);
                    std::vector<osg::ref_ptr<osg::Image>> imageList = loadKtx2(dataIn, NULL);
                    if (!imageList.empty()) image = imageList[0];
                }
                if (!image) return NULL;
            }
            else
            {
                GLenum format = GL_RGBA, type = GL_UNSIGNED_BYTE;
                if (imageSrc.bits == 16) type = GL_UNSIGNED_SHORT;
                if (imageSrc.component == 1) format = GL_RED;
                else if (imageSrc.component == 2) format = GL_RG;
                else if (imageSrc.component == 3) format = GL_RGB;

                image = new osg::Image; image->setFileName(imageSrc.uri);
                image->allocateImage(imageSrc.width, imageSrc.height, 1, format, type);
                switch (imageSrc.component)
                {
                case 1: image->setInternalTextureFormat(GL_R8); break;
                case 2: image->setInternalTextureFormat(GL_RG8); break;
                case 3: image->setInternalTextureFormat(GL_RGB8); break;
                default: image->setInternalTextureFormat(GL_RGBA8); break;
                }
                memcpy(image->data(), &imageSrc.image[0], image->getTotalSizeInBytes());
            }

            image2D = image.get(); _imageMap[tex.source] = image2D;
            image2D->setFileName(imageSrc.uri); image2D->setName(imageSrc.name);
            image2D->setUserValue("Loader", std::string("LoaderGLTF:" + imageSrc.mimeType));
            if (!imageSrc.name.empty())
                OSG_INFO << "[LoaderGLTF] " << imageSrc.name << " loaded for " << name << std::endl;
        }

        osg::ref_ptr<osg::Texture2D> tex2D = new osg::Texture2D;
        tex2D->setResizeNonPowerOfTwoHint(false);
        tex2D->setWrap(osg::Texture2D::WRAP_S, osg::Texture2D::REPEAT);
        tex2D->setWrap(osg::Texture2D::WRAP_T, osg::Texture2D::REPEAT);
        tex2D->setFilter(osg::Texture2D::MIN_FILTER, osg::Texture2D::LINEAR_MIPMAP_LINEAR);
        tex2D->setFilter(osg::Texture2D::MAG_FILTER, osg::Texture2D::LINEAR);
        tex2D->setImage(image2D.get()); tex2D->setName(imageSrc.name); return tex2D.release();
    }

    void LoaderGLTF::createInvBindMatrices(SkinningData& sd, const std::vector<osg::Transform*>& bones,
                                           const osg::Matrix& toCharacter)
    {
        // The bind pose of a joint is its current world matrix expressed in the character space.
        // Deriving it from the node hierarchy (instead of the inverse bind accessor) keeps the
        // mesh, the bind poses and the OZZ skeleton in exactly the same space, and also works
        // when several mesh nodes have different transforms for one skin.
        for (size_t i = 0; i < bones.size(); ++i)
        {
            osg::MatrixList worldMatrices = bones[i]->getWorldMatrices();
            if (worldMatrices.empty()) continue;

            // OSG multiplies row vectors (v * M), so the world -> character composition is
            // worldMatrix * toCharacter
            osg::Matrix invBind = osg::Matrix::inverse(worldMatrices.front() * toCharacter);
            for (size_t j = 0; j < sd.meshList.size(); ++j)
                sd.jointData[sd.meshList[j]]._invBindPoseMap[bones[i]] = osg::Matrixf(invBind);
        }
    }

    void LoaderGLTF::createAnimationSampler(
            PlayerAnimation::AnimationData& anim, const std::string& path,
            tinygltf::Accessor& in, tinygltf::Accessor& out)
    {
        const tinygltf::BufferView& inView = _modelDef.bufferViews[in.bufferView];
        const tinygltf::BufferView& outView = _modelDef.bufferViews[out.bufferView];
        if (inView.buffer < 0 || outView.buffer < 0) return;

        const tinygltf::Buffer& inBuffer = _modelDef.buffers[inView.buffer];
        const tinygltf::Buffer& outBuffer = _modelDef.buffers[outView.buffer];
        int inCompSize = tinygltf::GetComponentSizeInBytes(in.componentType);
        int outCompSize = tinygltf::GetComponentSizeInBytes(out.componentType);
        size_t inSize = in.count, outSize = out.count;

        size_t inStride = (inView.byteStride > 0 && inView.byteStride != sizeof(float))
                        ? inView.byteStride : 0, inOffset = in.byteOffset + inView.byteOffset;
        std::vector<float> timeList(inSize), weightList;
        copyBufferData(&timeList[0], &inBuffer.data[inOffset],
                       inSize * sizeof(float), inStride, inSize);

        int outCompNum = (out.type != TINYGLTF_TYPE_SCALAR) ? out.type : 1;
        size_t outStride = (outView.byteStride > 0 && outView.byteStride != (outCompNum * outCompSize))
                         ? outView.byteStride : 0, outOffset = out.byteOffset + outView.byteOffset;
        std::vector<osg::Vec3> vec3List; std::vector<osg::Vec4> vec4List;
        switch (outCompNum)
        {
        case 1:
            if (outCompSize != 4)
            {
                OSG_WARN << "[LoaderGLTF] Unsupported component size " << outCompSize
                         << " for weight animation sampler" << std::endl;
                // TODO
            }
            else
            {
                weightList.resize(outSize);
                copyBufferData(&weightList[0], &outBuffer.data[outOffset],
                               outSize * sizeof(float), outStride, outSize);
            }
            break;
        case 3:
            vec3List.resize(outSize);
            copyBufferData(&vec3List[0], &outBuffer.data[outOffset],
                outSize * sizeof(osg::Vec3f), outStride, outSize); break;
        case 4:
            if (outCompSize != 4)
            {
                OSG_WARN << "[LoaderGLTF] Unsupported component size " << outCompSize
                         << " for rotation animation sampler" << std::endl;
                // TODO
            }
            else
            {
                vec4List.resize(outSize);
                copyBufferData(&vec4List[0], &outBuffer.data[outOffset],
                    outSize * sizeof(osg::Vec4f), outStride, outSize);
            }
            break;
        default:
            OSG_WARN << "[LoaderGLTF] Unsupported animation sampler " << out.name << " with "
                     << outCompNum << "-components and dataSize=" << outCompSize << std::endl;
            break;
        }

        if (!weightList.empty())
        {
            for (size_t i = 0; i < timeList.size(); ++i)
            {
                float w = (i < weightList.size()) ? weightList[i] : weightList.back();
                anim._morphFrames.push_back(std::pair<float, float>(timeList[i], w));
            }
            std::sort(anim._morphFrames.begin(), anim._morphFrames.end(),
                      [](std::pair<float, float>& l, std::pair<float, float>& r) { return l.first < r.first; });
        }
        else if (!vec3List.empty())
        {
            std::vector<std::pair<float, osg::Vec3>>& frames =
                (path.find("scale") != path.npos) ? anim._scaleFrames : anim._positionFrames;
            for (size_t i = 0; i < timeList.size(); ++i)
            {
                const osg::Vec3& w = (i < vec3List.size()) ? vec3List[i] : vec3List.back();
                frames.push_back(std::pair<float, osg::Vec3>(timeList[i], w));
            }
            std::sort(frames.begin(), frames.end(),
                      [](std::pair<float, osg::Vec3>& l, std::pair<float, osg::Vec3>& r) { return l.first < r.first; });
        }
        else if (!vec4List.empty())
        {
            for (size_t i = 0; i < timeList.size(); ++i)
            {
                const osg::Vec4& w = (i < vec4List.size()) ? vec4List[i] : vec4List.back();
                anim._rotationFrames.push_back(std::pair<float, osg::Vec4>(timeList[i], w));
            }
            std::sort(anim._rotationFrames.begin(), anim._rotationFrames.end(),
                      [](std::pair<float, osg::Vec4>& l, std::pair<float, osg::Vec4>& r) { return l.first < r.first; });
        }
    }

    void LoaderGLTF::createBlendshapeData(osg::Geometry* geom, std::map<std::string, int>& target)
    {
        osg::Vec3Array *va = NULL, *na = NULL; osg::Vec4Array *ta = NULL;
        for (std::map<std::string, int>::iterator attrib = target.begin();
             attrib != target.end(); ++attrib)
        {
            // Morph targets may be SPARSE accessors: in that case bufferView is -1 and the
            // non-zero values are stored in the sparse indices/values buffer views. Using
            // _modelDef.bufferViews[-1] (as the previous code did) crashed on such files.
            int accIndex = attrib->second;
            if (accIndex < 0 || accIndex >= (int)_modelDef.accessors.size())
            {
                OSG_WARN << "[LoaderGLTF] Invalid morph target accessor index: " << accIndex
                         << " for " << attrib->first << std::endl; continue;
            }

            tinygltf::Accessor& attrAccessor = _modelDef.accessors[accIndex];
            int size = (int)attrAccessor.count;
            int compNum = (attrAccessor.type != TINYGLTF_TYPE_SCALAR) ? attrAccessor.type : 1;
            int compSize = tinygltf::GetComponentSizeInBytes(attrAccessor.componentType);
            if (size < 1 || compSize < 1) continue;

            // Morph target attributes we support: displacement/normal offsets (float vec3)
            bool isPosition = (attrib->first.compare("POSITION") == 0);
            bool isNormal = (attrib->first.compare("NORMAL") == 0);
            if (!((isPosition || isNormal) && compSize == 4 && compNum == 3))
            {
                OSG_WARN << "[LoaderGLTF] Unsupported target " << attrib->first << " with "
                         << compNum << "-components and dataSize=" << compSize << std::endl;
                continue;
            }

            struct ViewPointer
            {
                const char* data; size_t offset, length;
                ViewPointer() : data(NULL), offset(0), length(0) {}
            };
            struct ViewReader
            {
                const tinygltf::Model& def;
                explicit ViewReader(const tinygltf::Model& m) : def(m) {}
                ViewPointer get(int viewIndex) const
                {
                    ViewPointer ptr;
                    if (viewIndex < 0 || viewIndex >= (int)def.bufferViews.size()) return ptr;
                    const tinygltf::BufferView& view = def.bufferViews[viewIndex];
                    if (view.buffer < 0 || view.buffer >= (int)def.buffers.size()) return ptr;
                    const tinygltf::Buffer& buffer = def.buffers[view.buffer];
                    size_t end = view.byteOffset + view.byteLength;
                    if (end > buffer.data.size()) return ptr;

                    ptr.data = (const char*)buffer.data.data() + view.byteOffset;
                    ptr.offset = 0; ptr.length = view.byteLength; return ptr;
                }
            } reader(_modelDef);

            // Compose the result array: zero-initialized (base value = no displacement), then
            // filled from the base buffer view and/or the sparse substitution
            osg::Vec3Array* result = new osg::Vec3Array(size);
            float* dst = (float*)&(*result)[0];
            const size_t elemSize = (size_t)compSize * compNum;

            ViewPointer base = reader.get(attrAccessor.bufferView);
            if (base.data != NULL)
            {
                const tinygltf::BufferView& view = _modelDef.bufferViews[attrAccessor.bufferView];
                size_t stride = (view.byteStride > 0) ? view.byteStride : elemSize;
                for (int i = 0; i < size; ++i)
                {
                    size_t o = attrAccessor.byteOffset + stride * (size_t)i;
                    if (o + elemSize > base.length) break;
                    memcpy(dst + (size_t)i * 3, base.data + o, elemSize);
                }
            }

            const tinygltf::Accessor::Sparse& sparse = attrAccessor.sparse;
            if (sparse.isSparse && sparse.count > 0)
            {
                ViewPointer indices = reader.get(sparse.indices.bufferView);
                ViewPointer values = reader.get(sparse.values.bufferView);
                int idxSize = tinygltf::GetComponentSizeInBytes(sparse.indices.componentType);
                if (indices.data == NULL || values.data == NULL || idxSize < 1)
                    OSG_WARN << "[LoaderGLTF] Invalid sparse morph target data: "
                             << attrib->first << std::endl;
                else
                {
                    for (int k = 0; k < sparse.count; ++k)
                    {
                        size_t io = sparse.indices.byteOffset + (size_t)k * idxSize;
                        size_t vo = sparse.values.byteOffset + (size_t)k * elemSize;
                        if (io + idxSize > indices.length || vo + elemSize > values.length) break;

                        unsigned int index = 0;
                        if (idxSize == 1) index = *(const unsigned char*)(indices.data + io);
                        else if (idxSize == 2) index = *(const unsigned short*)(indices.data + io);
                        else index = *(const unsigned int*)(indices.data + io);
                        if ((int)index >= size) continue;
                        memcpy(dst + (size_t)index * 3, values.data + vo, elemSize);
                    }
                }
            }

            if (isPosition) { va = result;
#if OSG_VERSION_GREATER_THAN(3, 1, 8)
                va->setNormalize(attrAccessor.normalized);
#endif
            }
            else { na = result;
#if OSG_VERSION_GREATER_THAN(3, 1, 8)
                na->setNormalize(attrAccessor.normalized);
#endif
            }
        }

        // Save targets to specified geometry callback
        BlendShapeAnimation* bsa = dynamic_cast<BlendShapeAnimation*>(geom->getUpdateCallback());
        if (!bsa)
        {
            bsa = new BlendShapeAnimation; bsa->setName(geom->getName() + "_BsCallback");
            geom->setUpdateCallback(bsa);
        }

        BlendShapeAnimation::BlendShapeData* bsd = new BlendShapeAnimation::BlendShapeData;
        bsd->vertices = va; bsd->normals = na; bsd->tangents = ta;
        bsa->addBlendShapeData(bsd);
    }

    void LoaderGLTF::applyBlendshapeWeights(osg::Geode* geode, const std::vector<double>& weights,
                                            const tinygltf::Value& targetNames)
    {
        std::vector<std::string> names;
        if (targetNames.IsArray())
        {
            for (size_t i = 0; i < targetNames.ArrayLen(); ++i)
                names.push_back(targetNames.Get(i).Get<std::string>());
        }

        // Save names and weights to specified geometry callback
        for (unsigned int i = 0; i < geode->getNumDrawables(); ++i)
        {
            BlendShapeAnimation* bsa = dynamic_cast<BlendShapeAnimation*>(
                geode->getDrawable(i)->getUpdateCallback());
            if (bsa) bsa->apply(names, weights);
        }
    }

    osg::ref_ptr<osg::Geometry> LoaderGLTF::createFromExtGaussianSplattingSPZ2(const std::string& name, int bufferViewID)
    {
        std::vector<unsigned char> bufferData;
        const tinygltf::BufferView& extView = _modelDef.bufferViews[bufferViewID];
        if (extView.buffer >= 0) { bufferData = _modelDef.buffers[extView.buffer].data; }

        osgDB::ReaderWriter* rw = osgDB::Registry::instance()->getReaderWriterForExtension("verse_3dgs");
        if (!rw)
            { OSG_WARN << "[LoaderGLTF] 3DGS plugin not found. Cannot parse SPZ in " << name << std::endl; }
        else
        {
            std::stringstream ss(std::ios::in | std::ios::out | std::ios::binary);
            ss.write((char*)bufferData.data(), bufferData.size());

            osg::ref_ptr<osgDB::Options> opt = new osgDB::Options("extension=spz");
            osg::ref_ptr<osg::Node> spzNode = rw->readNode(ss, opt.get()).getNode();
            FindGeometryVisitor fgv(true); if (spzNode.valid()) spzNode->accept(fgv);

            std::vector<std::pair<osg::Geometry*, osg::Matrix>>& geomList = fgv.getGeometries();
            if (geomList.empty())
                { OSG_WARN << "[LoaderGLTF] Failed to load SPZ gaussian geometry in " << name << std::endl; }
            else
                return geomList.front().first;  // SPZ always creates only 1 geometry
        }
        return NULL;
    }

    osg::ref_ptr<osg::Group> loadGltf(const std::string& file, bool isBinary, int usingPBR,
                                      bool yUp, bool skinning)
    {
        std::string workDir = osgDB::getFilePath(file), http = osgDB::getServerProtocol(file);
        if (!http.empty() && http.find("file") == std::string::npos) return NULL;

        std::ifstream in(file.c_str(), std::ios::in | std::ios::binary);
        if (!in)
        {
            OSG_WARN << "[LoaderGLTF] file " << file << " not readable" << std::endl;
            return NULL;
        }

        osg::ref_ptr<LoaderGLTF> loader = new LoaderGLTF(in, workDir, isBinary, usingPBR, yUp, skinning);
        if (loader->getRoot()) loader->getRoot()->setName(file);
        return loader->getRoot();
    }

    osg::ref_ptr<osg::Group> loadGltf2(std::istream& in, const std::string& dir,
                                       bool isBinary, int usingPBR, bool yUp, bool skinning)
    {
        osg::ref_ptr<LoaderGLTF> loader = new LoaderGLTF(in, dir, isBinary, usingPBR, yUp, skinning);
        return loader->getRoot();
    }
}
