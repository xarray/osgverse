#include <osg/io_utils>
#include <osg/Version>
#include <osg/ValueObject>
#include <osg/TriangleIndexFunctor>
#include <osg/AnimationPath>
#include <osg/Texture2D>
#include <osg/Geometry>
#include <osgDB/ConvertUTF>
#include <osgDB/FileUtils>
#include <osgDB/FileNameUtils>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>

#include "modeling/Utilities.h"
#include "pipeline/Utilities.h"
#include "LoadTextureKTX.h"
#include "DracoProcessor.h"
#include <meshoptimizer/meshoptimizer.h>
#include <picojson.h>
#include <algorithm>
#include <iostream>

#ifdef VERSE_USE_DRACO
#   define TINYGLTF_ENABLE_DRACO
#endif
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"
#include "SaveSceneGLTF.h"
#include "Utilities.h"
#include "pipeline/ImageCheck.h"

static inline unsigned char expandToByte5(int v) { return (unsigned char)((v << 3) | (v >> 2)); }
static inline unsigned char expandToByte6(int v) { return (unsigned char)((v << 2) | (v >> 4)); }

static void decodeS3TCColorBlock(const unsigned char* src, bool force4Color,
                                 unsigned char out[16][4], bool allowAlpha1)
{
    unsigned short c0 = (unsigned short)(src[0] | (src[1] << 8));
    unsigned short c1 = (unsigned short)(src[2] | (src[3] << 8));
    unsigned char r[4], g[4], b[4], a[4];
    r[0] = expandToByte5((c0 >> 11) & 0x1F); g[0] = expandToByte6((c0 >> 5) & 0x3F);
    b[0] = expandToByte5(c0 & 0x1F); a[0] = 255;
    r[1] = expandToByte5((c1 >> 11) & 0x1F); g[1] = expandToByte6((c1 >> 5) & 0x3F);
    b[1] = expandToByte5(c1 & 0x1F); a[1] = 255;
    if (force4Color || c0 > c1)
    {
        r[2] = (unsigned char)((2 * r[0] + r[1]) / 3); g[2] = (unsigned char)((2 * g[0] + g[1]) / 3);
        b[2] = (unsigned char)((2 * b[0] + b[1]) / 3); a[2] = 255;
        r[3] = (unsigned char)((r[0] + 2 * r[1]) / 3); g[3] = (unsigned char)((g[0] + 2 * g[1]) / 3);
        b[3] = (unsigned char)((b[0] + 2 * b[1]) / 3); a[3] = 255;
    }
    else
    {
        r[2] = (unsigned char)((r[0] + r[1]) / 2); g[2] = (unsigned char)((g[0] + g[1]) / 2);
        b[2] = (unsigned char)((b[0] + b[1]) / 2); a[2] = 255;
        r[3] = g[3] = b[3] = 0; a[3] = allowAlpha1 ? 0 : 255;
    }

    unsigned int bits = src[4] | (src[5] << 8) | (src[6] << 16) | (src[7] << 24);
    for (int i = 0; i < 16; ++i)
    {
        int idx = (bits >> (i * 2)) & 3;
        out[i][0] = r[idx]; out[i][1] = g[idx]; out[i][2] = b[idx]; out[i][3] = a[idx];
    }
}

static void decodeS3TCAlphaBlock5(const unsigned char* src, unsigned char out[16])
{
    unsigned char a0 = src[0], a1 = src[1], table[8];
    table[0] = a0; table[1] = a1;
    if (a0 > a1)
    {
        for (int i = 0; i < 6; ++i)
            table[i + 2] = (unsigned char)(((6 - i) * a0 + (i + 1) * a1) / 7);
    }
    else
    {
        for (int i = 0; i < 4; ++i)
            table[i + 2] = (unsigned char)(((4 - i) * a0 + (i + 1) * a1) / 5);
        table[6] = 0; table[7] = 255;
    }

    unsigned long long bits = 0;
    for (int i = 0; i < 6; ++i) bits |= ((unsigned long long)src[2 + i]) << (i * 8);
    for (int i = 0; i < 16; ++i) out[i] = table[(bits >> (i * 3)) & 7];
}

static void decodeS3TCAlphaBlock3(const unsigned char* src, unsigned char out[16])
{
    for (int i = 0; i < 16; ++i)
    {
        unsigned char v = (i & 1) ? (src[i / 2] >> 4) : (src[i / 2] & 0x0F);
        out[i] = (unsigned char)(v * 17);
    }
}

static void decodeS3TCLevel(int kind, bool alpha1, const unsigned char* in,
                            int w, int h, unsigned char* out)
{
    int bw = (w + 3) / 4, bh = (h + 3) / 4;
    size_t blockSize = (kind == 1) ? 8 : 16;
    for (int by = 0; by < bh; ++by)
    {
        for (int bx = 0; bx < bw; ++bx)
        {
            const unsigned char* block = in + ((size_t)by * bw + bx) * blockSize;
            unsigned char color[16][4], alpha[16];
            if (kind == 1)
                decodeS3TCColorBlock(block, false, color, alpha1);
            else
            {
                if (kind == 3) decodeS3TCAlphaBlock3(block, alpha);
                else decodeS3TCAlphaBlock5(block, alpha);
                decodeS3TCColorBlock(block + 8, true, color, true);
                for (int i = 0; i < 16; ++i) color[i][3] = alpha[i];
            }

            for (int py = 0; py < 4 && by * 4 + py < h; ++py)
            {
                for (int px = 0; px < 4 && bx * 4 + px < w; ++px)
                {
                    unsigned char* p = out + ((size_t)(by * 4 + py) * w + bx * 4 + px) * 4;
                    const unsigned char* c = color[py * 4 + px];
                    p[0] = c[0]; p[1] = c[1]; p[2] = c[2]; p[3] = c[3];
                }
            }
        }
    }
}

/* Decode all mip levels of a block-compressed S3TC image (DXT1/3/5) into an RGBA8 image
   so it can be re-encoded as KTX2 + Basis Universal for standard glTF viewers. Keeping
   the mip chain matters: glTF samplers use mipmap filtering, and glGenerateMipmap cannot
   generate mips for block-compressed textures. */
static osg::Image* decodeS3TCImage(const osg::Image& src)
{
    GLenum fmt = (GLenum)src.getInternalTextureFormat();
    int kind = 0; bool srgb = false, alpha1 = false;
    switch (fmt)
    {
    case GL_COMPRESSED_RGB_S3TC_DXT1_EXT: kind = 1; break;
    case GL_COMPRESSED_SRGB_S3TC_DXT1_EXT: kind = 1; srgb = true; break;
    case GL_COMPRESSED_RGBA_S3TC_DXT1_EXT: kind = 1; alpha1 = true; break;
    case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT: kind = 1; alpha1 = true; srgb = true; break;
    case GL_COMPRESSED_RGBA_S3TC_DXT3_EXT: kind = 3; break;
    case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT: kind = 3; srgb = true; break;
    case GL_COMPRESSED_RGBA_S3TC_DXT5_EXT: kind = 5; break;
    case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT: kind = 5; srgb = true; break;
    default: return NULL;
    }

    int w = src.s(), h = src.t();
    if (w < 1 || h < 1 || !src.data()) return NULL;
    size_t blockSize = (kind == 1) ? 8 : 16, srcTotal = (size_t)src.getTotalDataSize();
    unsigned int numLevels = src.getNumMipmapLevels();
    osg::Image::MipmapDataType offsets;
    std::vector<int> levelW, levelH; std::vector<size_t> levelOffsets;
    size_t total = 0;
    for (unsigned int i = 0; i < numLevels; ++i)
    {
        int lw = std::max(1, w >> i), lh = std::max(1, h >> i);
        size_t need = (size_t)((lw + 3) / 4) * ((lh + 3) / 4) * blockSize;
        size_t off = (i == 0) ? 0 : (size_t)src.getMipmapOffset(i);
        if (off + need > srcTotal) break;
        if (i > 0) offsets.push_back((unsigned int)total);
        levelW.push_back(lw); levelH.push_back(lh); levelOffsets.push_back(off);
        total += (size_t)lw * lh * 4;
    }
    if (levelW.empty()) return NULL;

    osg::ref_ptr<osg::Image> dst = new osg::Image;
    unsigned char* buffer = new unsigned char[total];
    dst->setImage(w, h, 1, GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE, buffer,
                  osg::Image::USE_NEW_DELETE, 1);
    dst->setInternalTextureFormat(srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8);
    if (levelW.size() > 1) dst->setMipmapLevels(offsets);
    for (size_t i = 0; i < levelW.size(); ++i)
        decodeS3TCLevel(kind, alpha1, src.data() + levelOffsets[i],
                        levelW[i], levelH[i], dst->getMipmapData((unsigned int)i));
    return dst.release();
}

static osg::Image* convertToRGBAImage(const osg::Image& image)
{
    if (image.isCompressed()) return decodeS3TCImage(image);

    unsigned int comps = osg::Image::computeNumComponents(image.getPixelFormat());
    int w = image.s(), h = image.t();
    if (!image.data() || image.getDataType() != GL_UNSIGNED_BYTE ||
        w < 1 || h < 1 || comps < 3 || comps > 4) return NULL;

    size_t srcTotal = (size_t)image.getTotalDataSize();
    unsigned int numLevels = image.getNumMipmapLevels();
    osg::Image::MipmapDataType offsets;
    std::vector<int> levelW, levelH; std::vector<size_t> levelOffsets;
    size_t total = 0;
    for (unsigned int i = 0; i < numLevels; ++i)
    {
        int lw = std::max(1, w >> i), lh = std::max(1, h >> i);
        size_t need = (size_t)lw * lh * comps;
        size_t off = (i == 0) ? 0 : (size_t)image.getMipmapOffset(i);
        if (off + need > srcTotal) break;
        if (i > 0) offsets.push_back((unsigned int)total);
        levelW.push_back(lw); levelH.push_back(lh); levelOffsets.push_back(off);
        total += (size_t)lw * lh * 4;
    }
    if (levelW.empty()) return NULL;

    osg::ref_ptr<osg::Image> dst = new osg::Image;
    unsigned char* buffer = new unsigned char[total];
    dst->setImage(w, h, 1, GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE, buffer,
                  osg::Image::USE_NEW_DELETE, 1);
    GLint internalFmt = image.getInternalTextureFormat();
    bool srgb = (internalFmt == GL_SRGB8 || internalFmt == GL_SRGB8_ALPHA8);
    dst->setInternalTextureFormat(srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8);
    if (levelW.size() > 1) dst->setMipmapLevels(offsets);
    for (size_t i = 0; i < levelW.size(); ++i)
    {
        const unsigned char* in = image.data() + levelOffsets[i];
        unsigned char* out = dst->getMipmapData((unsigned int)i);
        size_t count = (size_t)levelW[i] * levelH[i];
        for (size_t p = 0; p < count; ++p)
        {
            out[p * 4 + 0] = in[p * comps + 0]; out[p * 4 + 1] = in[p * comps + 1];
            out[p * 4 + 2] = in[p * comps + 2]; out[p * 4 + 3] = (comps == 4) ? in[p * comps + 3] : 255;
        }
    }
    return dst.release();
}

/* Encode an image as KTX2 with UASTC Basis Universal data, which is what the glTF
   KHR_texture_basisu extension requires (KTX1 payloads are not valid there). */
static bool encodeImageAsKtx2Basis(const osg::Image& image, std::string& ktxData)
{
    osg::ref_ptr<osg::Image> source = convertToRGBAImage(image);
    if (!source.valid()) return false;

    osg::ref_ptr<osgDB::Options> options = new osgDB::Options;
    options->setPluginStringData("UseBASISU", "1");
    options->setPluginStringData("UseUASTC", "1");
    options->setPluginStringData("ThreadCount", "4");
    std::vector<osg::Image*> imageList(1, source.get());
    std::stringstream ktxOut(std::ios::in | std::ios::out | std::ios::binary);
    if (!osgVerse::saveKtx2(ktxOut, false, options.get(), imageList)) return false;
    ktxData = ktxOut.str();
    return !ktxData.empty();
}

static bool isKtx2Payload(const unsigned char* data, size_t size)
{
    static const unsigned char ktx2Id[12] =
        { 0xAB, 'K', 'T', 'X', ' ', '2', '0', 0xBB, '\r', '\n', 0x1A, '\n' };
    return data != NULL && size >= 48 && memcmp(data, ktx2Id, 12) == 0;
}

static bool isBasisKtx2Payload(const unsigned char* data, size_t size)
{
    if (!isKtx2Payload(data, size)) return false;
    unsigned int vkFormat = data[12] | (data[13] << 8) | (data[14] << 16) | ((unsigned int)data[15] << 24);
    return vkFormat == 0;  // ETC1S / UASTC both leave vkFormat undefined
}

class GltfSceneWriter : public osgVerse::NodeVisitorEx
{
#define NEW_BUFFER(id, src, srcType, gltfTarget) \
    id = (int)_model->bufferViews.size(); \
    _model->buffers.push_back(tinygltf::Buffer()); tinygltf::Buffer& buf = _model->buffers.back(); \
    _model->bufferViews.push_back(tinygltf::BufferView()); tinygltf::BufferView& view = _model->bufferViews.back(); \
    size_t dSize = src.size() * sizeof(srcType); buf.data.resize(dSize); memcpy(buf.data.data(), &src[0], dSize); \
    view.buffer = _model->buffers.size() - 1; view.byteOffset = 0; view.byteLength = dSize; view.target = gltfTarget; view.byteStride = 0;
#define NEW_ACCESSOR(id, src, gltfType, gltfComp) \
    id = (int)_model->accessors.size(); \
    _model->accessors.push_back(tinygltf::Accessor()); tinygltf::Accessor& acc = _model->accessors.back(); \
    acc.bufferView = _model->bufferViews.size() - 1; acc.byteOffset = 0; acc.count = (int)src.size(); acc.type = gltfType; \
    acc.componentType = gltfComp; acc.minValues.clear(); acc.maxValues.clear(); acc.sparse.count = 0; acc.sparse.isSparse = false;

#define NEW_V_BUFFER(id, src, srcType, gltfType, gltfComp) \
    NEW_BUFFER(id, src, srcType, TINYGLTF_TARGET_ARRAY_BUFFER) \
    NEW_ACCESSOR(id, src, gltfType, gltfComp)
#define NEW_E_BUFFER(id, src, srcType, gltfType, gltfComp) \
    NEW_BUFFER(id, src, srcType, TINYGLTF_TARGET_ELEMENT_ARRAY_BUFFER) \
    NEW_ACCESSOR(id, src, gltfType, gltfComp)

public:
    GltfSceneWriter(tinygltf::Model* m, const std::string& dir, const std::string& imgHint, bool yUp,
                    bool useMeshOpt = false, bool includeTangents = false)
    :   osgVerse::NodeVisitorEx(), _model(m), _folder(dir), _imageHint(imgHint),
        _withKTX(false), _withDDS(false), _withWEBP(false), _useMeshOpt(useMeshOpt),
        _includeTangents(includeTangents), _currentStateSet(NULL)
    { if (yUp) pushMatrix(osg::Matrix::rotate(osg::Z_AXIS, osg::Y_AXIS)); }

    /** Replace one bufferView's payload with meshopt-compressed bytes and attach the EXT object */
    bool compressMeshoptView(int viewID, const char* mode, size_t stride)
    {
        if (!_useMeshOpt || viewID < 0 || viewID >= (int)_model->bufferViews.size()) return false;
        tinygltf::BufferView& view = _model->bufferViews[viewID];
        if (view.buffer < 0 || view.buffer >= (int)_model->buffers.size()) return false;
        tinygltf::Buffer& buffer = _model->buffers[view.buffer];
        if (buffer.data.empty()) return false;

        int count = (int)_model->accessors[viewID].count;  // NEW_* macros share the view/accessor id
        bool attributes = (std::string(mode) == "ATTRIBUTES");
        size_t bound = attributes ? meshopt_encodeVertexBufferBound(count, stride)
                                  : meshopt_encodeIndexBufferBound(count, count);
        std::vector<unsigned char> encoded(bound + 16);
        size_t len = attributes
            ? meshopt_encodeVertexBuffer(&encoded[0], encoded.size(), &buffer.data[0], count, stride)
            : meshopt_encodeIndexBuffer(&encoded[0], encoded.size(),
                                        (const unsigned int*)&buffer.data[0], count);
        if (len == 0) return false;

        buffer.data.assign(encoded.begin(), encoded.begin() + len);
        view.byteLength = len;

        std::map<std::string, tinygltf::Value> ext;
        ext["buffer"] = tinygltf::Value((int)view.buffer);
        ext["byteOffset"] = tinygltf::Value((int)0);
        ext["byteLength"] = tinygltf::Value((int)len);
        ext["count"] = tinygltf::Value(count);
        ext["mode"] = tinygltf::Value(std::string(mode));
        ext["filter"] = tinygltf::Value(std::string("NONE"));
        if (std::string(mode) == "ATTRIBUTES") ext["byteStride"] = tinygltf::Value((int)stride);
        view.extensions["EXT_meshopt_compression"] = tinygltf::Value(ext);
        _withMeshOpt = true;
        return true;
    }

    struct TriangleCollector
    {
        std::vector<unsigned int> triangles;
        void operator()(unsigned int i1, unsigned int i2, unsigned int i3)
        {
            if (i1 == i2 || i2 == i3 || i1 == i3) return;
            triangles.push_back(i1); triangles.push_back(i2); triangles.push_back(i3);
        }
    };

    tinygltf::Scene& scene() { return _scene; }
    static void addExtensionOnce(tinygltf::Model* model, const char* name)
    {
        std::vector<std::string>& exts = model->extensionsUsed;
        if (std::find(exts.begin(), exts.end(), name) == exts.end())
            exts.push_back(name);
    }
    bool withKTX() const { return _withKTX; }
    bool withDDS() const { return _withDDS; }
    bool withWebP() const { return _withWEBP; }
    bool withMeshOpt() const { return _withMeshOpt; }

    void pushDescriptions(osg::Node& node)
    {
        const std::vector<std::string>& d = node.getDescriptions();
        _extraStringList.insert(_extraStringList.end(), d.begin(), d.end());
    }

    void popDescriptions(osg::Node& node)
    {
        const std::vector<std::string>& d = node.getDescriptions();
        for (size_t i = 0; i < d.size(); ++i) { if (!_extraStringList.empty()) _extraStringList.pop_back(); }
    }

    virtual void apply(osg::Node& node)
    { pushDescriptions(node); osgVerse::NodeVisitorEx::apply(node); popDescriptions(node); }

    virtual void apply(osg::Transform& node)
    { pushDescriptions(node); osgVerse::NodeVisitorEx::apply(node); popDescriptions(node); }

    virtual void apply(osg::Geode& node)
    { pushDescriptions(node); osgVerse::NodeVisitorEx::apply(node); popDescriptions(node); }

    virtual void apply(osg::Geometry& geometry)
    {
        // Traverse first to generate materials
        osgVerse::NodeVisitorEx::apply(geometry);

        // Optional 3D Tiles per-feature id (one batch per geometry node)
        int batchId = -1;
        const bool hasBatchId = geometry.getUserValue("BatchId", batchId);

        // Get vertex attribute buffers/accessors
        int posID = -1, normID = -1, colID = -1, uv0ID = -1, uv1ID = -1, tangentID = -1;
        size_t vSize = 0;
        osg::Vec3Array* va = dynamic_cast<osg::Vec3Array*>(geometry.getVertexArray());
        osg::Vec3Array* na = dynamic_cast<osg::Vec3Array*>(geometry.getNormalArray());
        osg::Vec4Array* ca = dynamic_cast<osg::Vec4Array*>(geometry.getColorArray());
        osg::Vec2Array* ta0 = dynamic_cast<osg::Vec2Array*>(geometry.getTexCoordArray(0));
        osg::Vec2Array* ta1 = dynamic_cast<osg::Vec2Array*>(geometry.getTexCoordArray(1));
        osg::Vec4Array* tga = _includeTangents
            ? dynamic_cast<osg::Vec4Array*>(geometry.getVertexAttribArray(6)) : NULL;
        if (va && !va->empty())
        {
#if OSG_MIN_VERSION_REQUIRED(3, 3, 2)
            const osg::BoundingBox& bb = geometry.getBoundingBox();
#else
            const osg::BoundingBox& bb = geometry.getBound();
#endif
            NEW_V_BUFFER(posID, (*va), osg::Vec3, TINYGLTF_TYPE_VEC3, TINYGLTF_COMPONENT_TYPE_FLOAT);
            acc.maxValues = std::vector<double>(bb._max.ptr(), bb._max.ptr() + 3);
            acc.minValues = std::vector<double>(bb._min.ptr(), bb._min.ptr() + 3); vSize = va->size();
            compressMeshoptView(posID, "ATTRIBUTES", sizeof(osg::Vec3));
        }
        if (na && na->size() == vSize)
        { NEW_V_BUFFER(normID, (*na), osg::Vec3, TINYGLTF_TYPE_VEC3, TINYGLTF_COMPONENT_TYPE_FLOAT);
          compressMeshoptView(normID, "ATTRIBUTES", sizeof(osg::Vec3)); }
        if (ca && ca->size() == vSize)
        { NEW_V_BUFFER(colID, (*ca), osg::Vec4, TINYGLTF_TYPE_VEC4, TINYGLTF_COMPONENT_TYPE_FLOAT);
          compressMeshoptView(colID, "ATTRIBUTES", sizeof(osg::Vec4)); }
        if (ta0 && ta0->size() == vSize)
        { NEW_V_BUFFER(uv0ID, (*ta0), osg::Vec2, TINYGLTF_TYPE_VEC2, TINYGLTF_COMPONENT_TYPE_FLOAT);
          compressMeshoptView(uv0ID, "ATTRIBUTES", sizeof(osg::Vec2)); }
        if (ta1 && ta1->size() == vSize)
        { NEW_V_BUFFER(uv1ID, (*ta1), osg::Vec2, TINYGLTF_TYPE_VEC2, TINYGLTF_COMPONENT_TYPE_FLOAT);
          compressMeshoptView(uv1ID, "ATTRIBUTES", sizeof(osg::Vec2)); }
        if (tga && vSize > 0 && tga->size() == vSize &&
            geometry.getVertexAttribBinding(6) == osg::Geometry::BIND_PER_VERTEX)
        { NEW_V_BUFFER(tangentID, (*tga), osg::Vec4, TINYGLTF_TYPE_VEC4, TINYGLTF_COMPONENT_TYPE_FLOAT);
          compressMeshoptView(tangentID, "ATTRIBUTES", sizeof(osg::Vec4)); }

        // Create new node and mesh
        _scene.nodes.push_back(_model->nodes.size()); _model->nodes.push_back(tinygltf::Node());
        tinygltf::Node& gltfNode = _model->nodes.back(); gltfNode.name = geometry.getName();
        if (geometry.getName().empty()) gltfNode.name = geometry.className();

        std::vector<tinygltf::Value> extraStrings; std::map<std::string, tinygltf::Value> extraObj;
        for (size_t i = 0; i < _extraStringList.size(); ++i) extraStrings.push_back(tinygltf::Value(_extraStringList[i]));
        if (!extraStrings.empty()) extraObj["descriptions"] = tinygltf::Value(extraStrings);
        if (hasBatchId) extraObj["batchId"] = tinygltf::Value(batchId);
        if (!extraObj.empty()) gltfNode.extras = tinygltf::Value(extraObj);

        osg::Matrix matrix; if (_matrixStack.size() > 0) matrix = _matrixStack.back();
        gltfNode.matrix.assign(matrix.ptr(), matrix.ptr() + 16);
        if (_geometries.find(&geometry) != _geometries.end())
            gltfNode.mesh = _geometries[&geometry];  // shared geometry
        else
        {
            gltfNode.mesh = _model->meshes.size(); _geometries[&geometry] = gltfNode.mesh;
            _model->meshes.push_back(tinygltf::Mesh());
        }

        tinygltf::Mesh& gltfMesh = _model->meshes.back(); gltfMesh.name = geometry.getName();
        if (geometry.getName().empty()) gltfMesh.name = geometry.className();
        gltfMesh.primitives.clear(); gltfMesh.weights.clear();

        // Create primitives
#if false
        for (unsigned int i = 0; i < geometry.getNumPrimitiveSets(); ++i)
        {
            osg::PrimitiveSet* p = geometry.getPrimitiveSet(i);
            int indexID = -1; gltfMesh.primitives.push_back(tinygltf::Primitive());

            tinygltf::Primitive& primitive = gltfMesh.primitives.back();
            switch (p->getMode())
            {
            case GL_POINTS: primitive.mode = TINYGLTF_MODE_POINTS; break;
            case GL_LINES: primitive.mode = TINYGLTF_MODE_LINE; break;
            case GL_LINE_LOOP: primitive.mode = TINYGLTF_MODE_LINE_LOOP; break;
            case GL_LINE_STRIP: primitive.mode = TINYGLTF_MODE_LINE_STRIP; break;
            case GL_TRIANGLES: primitive.mode = TINYGLTF_MODE_TRIANGLES; break;
            case GL_TRIANGLE_STRIP: primitive.mode = TINYGLTF_MODE_TRIANGLE_STRIP; break;
            case GL_TRIANGLE_FAN: primitive.mode = TINYGLTF_MODE_TRIANGLE_FAN; break;
            }

            osg::DrawElementsUInt* de0 = dynamic_cast<osg::DrawElementsUInt*>(p);
            if (de0) { NEW_E_BUFFER(indexID, (*de0), unsigned int,
                                    TINYGLTF_TYPE_SCALAR, TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT); }
            osg::DrawElementsUShort* de1 = dynamic_cast<osg::DrawElementsUShort*>(p);
            if (de1) { NEW_E_BUFFER(indexID, (*de1), unsigned short,
                                    TINYGLTF_TYPE_SCALAR, TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT); }
            osg::DrawElementsUByte* de2 = dynamic_cast<osg::DrawElementsUByte*>(p);
            if (de2) { NEW_E_BUFFER(indexID, (*de2), unsigned char,
                                    TINYGLTF_TYPE_SCALAR, TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE); }
            if (indexID < 0)
            {
                osg::TriangleIndexFunctor<TriangleCollector> f; p->accept(f);
                { NEW_E_BUFFER(indexID, (f.triangles), unsigned int,
                               TINYGLTF_TYPE_SCALAR, TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT); }
                primitive.mode = TINYGLTF_MODE_TRIANGLES;
            }
#else
        osg::TriangleIndexFunctor<TriangleCollector> f; geometry.accept(f);
        int indexID = -1; gltfMesh.primitives.push_back(tinygltf::Primitive());
        { NEW_E_BUFFER(indexID, (f.triangles), unsigned int, TINYGLTF_TYPE_SCALAR, TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT); }
        compressMeshoptView(indexID, "TRIANGLES", 4);

        tinygltf::Primitive& primitive = gltfMesh.primitives.back();
        primitive.mode = TINYGLTF_MODE_TRIANGLES;
        int batchID = -1;
        osg::FloatArray* perVertexIds = NULL;
        osg::UserDataContainer* udc = geometry.getUserDataContainer();
        if (udc)
        {
            for (unsigned int i = 0; i < udc->getNumUserObjects(); ++i)
            {
                osg::Object* obj = udc->getUserObject(i);
                if (obj && obj->getName() == "BatchIds")
                { perVertexIds = dynamic_cast<osg::FloatArray*>(obj); break; }
            }
        }
        if (perVertexIds && perVertexIds->size() == vSize)
        {   // Merged tile: one drawable, but each vertex keeps its b3dm batch id
            NEW_V_BUFFER(batchID, (*perVertexIds), float, TINYGLTF_TYPE_SCALAR,
                         TINYGLTF_COMPONENT_TYPE_FLOAT);
        }
        else if (hasBatchId && vSize > 0)
        {   // Constant _BATCHID for this node, as expected by b3dm batch tables
            std::vector<float> batchIds(vSize, (float)batchId);
            NEW_V_BUFFER(batchID, batchIds, float, TINYGLTF_TYPE_SCALAR,
                         TINYGLTF_COMPONENT_TYPE_FLOAT);
        }
        {
#endif
            primitive.attributes.clear(); primitive.targets.clear();
            if (posID >= 0) primitive.attributes["POSITION"] = posID;
            if (batchID >= 0) primitive.attributes["_BATCHID"] = batchID;
            if (normID >= 0) primitive.attributes["NORMAL"] = normID;
            if (colID >= 0) primitive.attributes["COLOR"] = colID;
            if (uv0ID >= 0) primitive.attributes["TEXCOORD_0"] = uv0ID;
            if (uv1ID >= 0) primitive.attributes["TEXCOORD_1"] = uv1ID;
            if (tangentID >= 0) primitive.attributes["TANGENT"] = tangentID;
            if (indexID >= 0) primitive.indices = indexID;
            // Bind this primitive to the material of its own StateSet. Using the last
            // created material breaks as soon as several geometries share a material
            // (all following geometries would reference whichever material was created last).
            int materialID = -1; osg::StateSet* materialSS = geometry.getStateSet();
            if (materialSS && _statesets.find(materialSS) != _statesets.end())
                materialID = _statesets[materialSS];
            if (materialID < 0)
            {
                for (int i = (int)_stateSetStack.size() - 1; i >= 0; --i)
                {
                    osg::StateSet* ss2 = _stateSetStack[i];
                    if (ss2 && _statesets.find(ss2) != _statesets.end())
                    { materialID = _statesets[ss2]; break; }
                }
            }
            if (materialID >= 0) primitive.material = materialID;
            else if (!_model->materials.empty()) primitive.material = (int)_model->materials.size() - 1;
        }
    }

    virtual void apply(osg::Node* node, osg::Drawable* drawable, osg::StateSet& ss)
    {
        osg::StateSet* prev = _currentStateSet; _currentStateSet = &ss;
        osgVerse::NodeVisitorEx::apply(node, drawable, ss);
        _currentStateSet = prev;
    }

    virtual void apply(osg::Node* node, osg::Drawable* drawable, osg::Texture* tex, int unit)
    {
        osg::StateSet* ss = _currentStateSet ? _currentStateSet
                           : ((tex->getNumParents() > 0) ? tex->getParent(0) : NULL);
        unsigned int mtlIndex = 0; if (!ss || dynamic_cast<osg::Texture2D*>(tex) == NULL) return;
        if (_statesets.find(ss) == _statesets.end())
        {
            mtlIndex = _model->materials.size(); _statesets[ss] = (int)mtlIndex;
            _model->materials.push_back(tinygltf::Material());
        }
        else
            mtlIndex = (unsigned int)_statesets[ss];

        tinygltf::Material& material = _model->materials[mtlIndex]; material.name = ss->getName();
        bool transparent = false; material.doubleSided = true;

        // /*0*/"DiffuseMap", /*1*/"NormalMap", /*2*/"SpecularMap", /*3*/"ShininessMap",
        // /*4*/"AmbientMap", /*5*/"EmissiveMap", /*6*/"ReflectionMap", /*7*/"CustomMap"
        osg::Referenced* tc = drawable->asGeometry() ? drawable->asGeometry()->getTexCoordArray(unit) : NULL;
        switch (unit)
        {
        case 0:
            if (tc) material.pbrMetallicRoughness.baseColorTexture.texCoord = unit;
            material.pbrMetallicRoughness.baseColorTexture.index = createGltfTexture(tex, &transparent); break;
        case 1:
            if (tc) material.normalTexture.texCoord = unit;
            material.normalTexture.index = createGltfTexture(tex, NULL); break;
        case 3:  // FIXME: ORM texture to GLTF?
            if (tc) material.pbrMetallicRoughness.metallicRoughnessTexture.texCoord = unit;
            material.pbrMetallicRoughness.metallicRoughnessTexture.index = createGltfTexture(tex, NULL); break;
        case 5:
            if (tc) material.emissiveTexture.texCoord = unit;
            material.emissiveTexture.index = createGltfTexture(tex, NULL); break;
        default: break;
        }

        if (ss->getRenderingHint() == osg::StateSet::TRANSPARENT_BIN) material.alphaMode = "BLEND";
        else if (transparent) material.alphaMode = "BLEND";
    }

    static bool writeImageImplementation(const std::string* basepath, const std::string* filename,
                                         const tinygltf::Image* image, bool embedImages,
                                         const tinygltf::FsCallbacks* fs_cb, const tinygltf::URICallbacks* uri_cb,
                                         std::string* out_uri, void* user_pointer)
    {
        GltfSceneWriter* writer = (GltfSceneWriter*)user_pointer;
        if (image->image.empty()) { *out_uri = *filename; return true; }

        // If the image data is already encoded, take it as is
        std::vector<unsigned char> data; if (image->as_is) data = image->image;

        std::string ext = osgDB::getFileExtension(*filename), mimeType = image->mimeType;
        if (mimeType == "image/png")
        {
            if (!image->as_is)
            {
                if ((image->bits != 8) || (image->pixel_type != TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE))
                {
                    OSG_WARN << "[SaverGLTF] Unsupported pixel format while encoding PNG of "
                             << *filename << std::endl; return false;
                }
                if (!stbi_write_png_to_func(GltfSceneWriter::WriteToMemory_stbi, &data, image->width,
                                            image->height, image->component, &image->image[0], 0))
                { OSG_WARN << "[SaverGLTF] Failed writing PNG of " << *filename << std::endl; return false; }
            }
        }
        else if (mimeType == "image/jpeg")
        {
            if (!image->as_is)
            {
                if (!stbi_write_jpg_to_func(GltfSceneWriter::WriteToMemory_stbi, &data, image->width,
                                            image->height, image->component, &image->image[0], 100))
                { OSG_WARN << "[SaverGLTF] Failed writing JPG of " << *filename << std::endl; return false; }
            }
        }
        else if (!embedImages)
        {
            // Error: can't output requested format to file
            OSG_WARN << "[SaverGLTF] Unsupported file format: " << *filename << std::endl; return false;
        }

        std::string writeError, header = "data:" + mimeType + ";base64,";
        if (embedImages)
        {
            if (!tinygltf::IsDataURI(header)) header = "data:application/octet-stream;base64,";
            if (data.size())   // Embed base64-encoded image into URI
                *out_uri = header + osgVerse::WebAuxiliary::encodeBase64(data);
            else
                { OSG_WARN << "[SaverGLTF] Empty data while writing file: " << *filename << std::endl; }
        }
        else
        {
            if ((fs_cb != nullptr) && (fs_cb->WriteWholeFile != nullptr))
            {   // Write image to disc
                std::string imageFilepath = *basepath;
                if (imageFilepath.empty()) imageFilepath = *filename;
                else
                {
                    if (*imageFilepath.rbegin() == '/') imageFilepath += *filename;
                    else imageFilepath += "/" + *filename;
                }
                
                if (!fs_cb->WriteWholeFile(&writeError, imageFilepath, data, fs_cb->user_data))
                {
                    // Could not write image file to disc; Throw error ?
                    OSG_WARN << "[SaverGLTF] Failed writing file to disk: " << *filename << std::endl;
                    return false;
                }
            }
            else
                { OSG_WARN << "[SaverGLTF] No method to write file: " << *filename << std::endl; }

            if (!uri_cb->encode) *out_uri = *filename;
            else
            {
                if (!uri_cb->encode(*filename, "image", out_uri, uri_cb->user_data))
                { OSG_WARN << "[SaverGLTF] Failed encode uri of: " << *filename << std::endl; return false; }
            }
        }
        return true;
    }

    static void WriteToMemory_stbi(void* context, void* data, int size)
    {
        std::vector<unsigned char>* buffer = reinterpret_cast<std::vector<unsigned char> *>(context);
        unsigned char* pData = reinterpret_cast<unsigned char*>(data);
        buffer->insert(buffer->end(), pData, pData + size);
    }

protected:
    int createGltfTexture(osg::Texture* tex, bool* tPtr)
    {
        osg::Image* image = tex->getImage(0);  // FIXME: consider only 2D tex?
        if (!image) return -1; if (tPtr) *tPtr = image->isImageTranslucent();
        // An image whose pixel format could not be resolved (pixelFormat 0, e.g. a
        // texture file that failed to load) has no component count; dividing by it
        // crashes the exporter. Skip the texture instead of killing the whole tile.
        const unsigned int numComponents =
            osg::Image::computeNumComponents(image->getPixelFormat());
        if (numComponents == 0 || image->getDataType() == 0)
        {
            OSG_WARN << "[SaverGLTF] Skipping image without a usable format: "
                     << image->getFileName() << std::endl;
            return -1;
        }

        int resultID = (int)_model->textures.size(), bufferID = 0;
        _model->textures.push_back(tinygltf::Texture());
        _model->samplers.push_back(tinygltf::Sampler());
        if (_images.find(image) == _images.end())
        {
            _images[image] = (int)_model->images.size();
            _model->images.push_back(tinygltf::Image());

            tinygltf::Image& gltfImage = _model->images.back(); gltfImage.name = image->getName();
            gltfImage.width = image->s(); gltfImage.height = image->t();
            gltfImage.component = osg::Image::computeNumComponents(image->getPixelFormat());
            gltfImage.bits = osg::Image::computePixelSizeInBits(image->getPixelFormat(), image->getDataType())
                           / gltfImage.component;  // bits per channel
            switch (gltfImage.bits)
            {
            case 16: gltfImage.pixel_type = TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT; break;
            case 32: gltfImage.pixel_type = TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT; break;
            default: gltfImage.pixel_type = TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE; break;
            }

            std::string ext = osgDB::getFileExtension(image->getFileName()), newExt;
            std::transform(ext.begin(), ext.end(), ext.begin(), tolower);
            if (image->valid())
            {
                unsigned fileSize = 0, hint = 0;  // WRITE_INLINE_DATA
                if (_imageHint == "IncludeFile") hint = 1;       // WRITE_INLINE_FILE;
                else if (_imageHint == "UseExternal") hint = 2;  // WRITE_USE_EXTERNAL;

                if (hint == 1)
                {
                    std::string payload;
                    std::string fullPath = osgDB::findDataFile(image->getFileName());
                    if (fullPath.empty() == false)
                    {   // Find external file and write its content into GLTF image
                        osgDB::ifstream infile(fullPath.c_str(), std::ios::in | std::ios::binary);
                        if (infile)
                        {
                            infile.seekg(0, std::ios::end); fileSize = infile.tellg(); infile.seekg(0, std::ios::beg);
                            if (fileSize > 0)
                            { payload.resize(fileSize); infile.read(&payload[0], fileSize); }
                            infile.close();
                        }
                    }
                    else
                    {   // No file on disk, try creating it with a plugin
                        osgDB::ReaderWriter* writer = osgDB::Registry::instance()->getReaderWriterForExtension(ext);
                        if (writer)
                        {
                            std::stringstream outputStream; writer->writeImage(*image, outputStream);
                            payload = outputStream.str(); fileSize = payload.size();
                        }
                    }

                    gltfImage.mimeType = "image/" + ext; gltfImage.as_is = true;
                    if (ext.find("ktx") != std::string::npos)
                    {
                        gltfImage.mimeType = "image/ktx2"; _withKTX = true;
                        if (!isBasisKtx2Payload((const unsigned char*)payload.data(), payload.size()))
                        {   // KTX1 / non-Basis KTX2 is not valid for KHR_texture_basisu
                            std::string converted;
                            if (!payload.empty())
                            {
                                std::stringstream ktxIn(std::ios::in | std::ios::out | std::ios::binary);
                                ktxIn.write(payload.data(), payload.size());
                                std::vector<osg::ref_ptr<osg::Image>> imageList = osgVerse::loadKtx2(ktxIn, NULL);
                                if (!imageList.empty() && imageList[0].valid())
                                    encodeImageAsKtx2Basis(*imageList[0], converted);
                            }
                            if (converted.empty()) encodeImageAsKtx2Basis(*image, converted);
                            if (!converted.empty()) payload.swap(converted);
                        }
                    }
                    else if (ext.find("webp") != std::string::npos) { gltfImage.mimeType = "image/webp"; _withWEBP = true; }
                    else if (ext.find("verse_") == 0) gltfImage.mimeType = "image/" + ext.substr(6);  // remove "verse_"
                    if (!payload.empty())
                    { NEW_BUFFER(bufferID, payload, char, 0); gltfImage.bufferView = bufferID; }
                }
                else if (hint == 0)
                {   // Default to write image data directly
                    int rawKtxSize = 0; bool isRawKtx = image->getUserValue("RawKtx2Size", rawKtxSize)
                                                  && rawKtxSize > 0 && image->data();
                    if (isRawKtx)
                    {   // Image loaded with osgVerse::ReadKtx_PassThrough: data() is the original KTX payload
                        const unsigned char* raw = image->data(); std::string data;
                        if (isBasisKtx2Payload(raw, (size_t)rawKtxSize))
                            data.assign((const char*)raw, (size_t)rawKtxSize);  // already standard KTX2
                        else
                        {
                            // KTX1 (or non-Basis KTX2) is not valid for KHR_texture_basisu:
                            // decode it and repack as KTX2 + Basis Universal.
                            std::stringstream ktxIn(std::ios::in | std::ios::out | std::ios::binary);
                            ktxIn.write((const char*)raw, rawKtxSize);
                            std::vector<osg::ref_ptr<osg::Image>> imageList = osgVerse::loadKtx2(ktxIn, NULL);
                            if (imageList.empty() || !imageList[0].valid() ||
                                !encodeImageAsKtx2Basis(*imageList[0], data))
                                data.assign((const char*)raw, (size_t)rawKtxSize);
                        }
                        NEW_BUFFER(bufferID, data, char, 0); gltfImage.bufferView = bufferID;
                        gltfImage.mimeType = "image/ktx2"; gltfImage.as_is = true;
                        newExt = ".ktx2"; _withKTX = true;
                    }
                    else if (image->isCompressed())
                    {   // KHR_texture_basisu requires a KTX2 container with Basis Universal data;
                        // a block-compressed image has no header at all, so decode it and encode
                        // as UASTC KTX2 for standard glTF viewers.
                        std::string data; bool converted = encodeImageAsKtx2Basis(*image, data);
                        if (!converted)
                        {   // Fallback for formats without a CPU decoder: wrap as KTX1 for osgVerse
                            std::stringstream ktxOut(std::ios::in | std::ios::out | std::ios::binary);
                            std::vector<osg::Image*> imageList(1, image);
                            if (osgVerse::saveKtx2(ktxOut, false, NULL, imageList))
                            { data = ktxOut.str(); converted = !data.empty(); }
                        }
                        if (converted)
                        {
                            NEW_BUFFER(bufferID, data, char, 0); gltfImage.bufferView = bufferID;
                            gltfImage.mimeType = "image/ktx2"; gltfImage.as_is = true;
                            newExt = ".ktx2"; _withKTX = true;
                        }
                        else
                            OSG_WARN << "[SaverGLTF] Failed to encode compressed image as KTX: "
                                     << image->getFileName() << std::endl;
                    }
                    else
                    {   // use an internal encoder to write out the image
                        gltfImage.image.resize(image->getTotalSizeInBytes());
                        memcpy(gltfImage.image.data(), image->data(), image->getTotalSizeInBytes());
                        if (image->isImageTranslucent()) { gltfImage.mimeType = "image/png"; if (ext != "png") newExt = ".png"; }
                        else { gltfImage.mimeType = "image/jpeg"; if (ext != "jpg" && ext != "jpeg") newExt = ".jpg"; }
                    }
                }
            }
            if (gltfImage.bufferView < 0) gltfImage.uri = image->getFileName() + newExt;
            if (gltfImage.name.empty()) gltfImage.name = image->getFileName();
        }

        tinygltf::Texture& gltfTex = _model->textures.back();
        gltfTex.source = _images[image];
        gltfTex.sampler = _model->samplers.size() - 1;
        gltfTex.name = tex->getName();

        tinygltf::Sampler& sampler = _model->samplers.back();
        sampler.minFilter = setFilter(tex->getFilter(osg::Texture::MIN_FILTER));
        sampler.magFilter = setFilter(tex->getFilter(osg::Texture::MAG_FILTER));
        sampler.wrapS = setWrap(tex->getWrap(osg::Texture::WRAP_S));
        sampler.wrapT = setWrap(tex->getWrap(osg::Texture::WRAP_T));
        return resultID;
    }

    int setFilter(osg::Texture::FilterMode mode)
    {
        switch (mode)
        {
        case osg::Texture::LINEAR: return TINYGLTF_TEXTURE_FILTER_LINEAR;
        case osg::Texture::LINEAR_MIPMAP_LINEAR: return TINYGLTF_TEXTURE_FILTER_LINEAR_MIPMAP_LINEAR;
        case osg::Texture::LINEAR_MIPMAP_NEAREST: return TINYGLTF_TEXTURE_FILTER_LINEAR_MIPMAP_NEAREST;
        case osg::Texture::NEAREST_MIPMAP_LINEAR: return TINYGLTF_TEXTURE_FILTER_NEAREST_MIPMAP_LINEAR;
        case osg::Texture::NEAREST_MIPMAP_NEAREST: return TINYGLTF_TEXTURE_FILTER_NEAREST_MIPMAP_NEAREST;
        default: return TINYGLTF_TEXTURE_FILTER_NEAREST;
        }
    }

    int setWrap(osg::Texture::WrapMode mode)
    {
        switch (mode)
        {
        case osg::Texture::REPEAT: return TINYGLTF_TEXTURE_WRAP_REPEAT;
        case osg::Texture::MIRROR: return TINYGLTF_TEXTURE_WRAP_MIRRORED_REPEAT;
        default: return TINYGLTF_TEXTURE_WRAP_CLAMP_TO_EDGE;
        }
    }

    std::map<osg::Geometry*, int> _geometries;
    std::map<osg::StateSet*, int> _statesets;
    std::map<osg::Image*, int> _images;
    std::vector<std::string> _extraStringList;
    tinygltf::Model* _model;
    tinygltf::Scene _scene;
    osg::StateSet* _currentStateSet;
    std::string _folder, _imageHint;
    bool _withKTX, _withDDS, _withWEBP, _useMeshOpt, _includeTangents, _withMeshOpt;
};

namespace osgVerse
{
    SaverGLTF::SaverGLTF(const osg::Node& node, std::ostream& out, const std::string& dir,
                         const std::string& imgHint, bool isBinary, bool yAxisUp,
                         bool useMeshOpt, bool includeTangents)
    {
        _modelDef = new tinygltf::Model;
        GltfSceneWriter sceneWriter(_modelDef, dir, imgHint, yAxisUp, useMeshOpt, includeTangents);
        const_cast<osg::Node&>(node).accept(sceneWriter); _done = true;

        sceneWriter.scene().name = "Scene: " + node.getName();
        _modelDef->scenes.push_back(sceneWriter.scene());
        _modelDef->defaultScene = 0;
        _modelDef->asset.version = "2.0";
        _modelDef->asset.generator = "osgVerse::SaverGLTF";

        /* GltfSceneWriter creates one buffer per attribute (NEW_BUFFER macro), but
           a GLB has a single BIN chunk: tinygltf writes only buffers[0] into it and
           leaves the other buffers dangling, so normals / indices / _BATCHID all
           overlap with the positions when read back. Merge every buffer into
           buffers[0] and rewrite the bufferViews accordingly. */
        if (_modelDef->buffers.size() > 1)
        {
            tinygltf::Buffer& merged = _modelDef->buffers[0];
            merged.data.reserve(merged.data.size() * 2);
            for (size_t i = 1; i < _modelDef->buffers.size(); ++i)
            {
                size_t begin = (merged.data.size() + 3u) & ~size_t(3);  // 4-byte aligned
                merged.data.resize(begin);
                merged.data.insert(merged.data.end(),
                                   _modelDef->buffers[i].data.begin(),
                                   _modelDef->buffers[i].data.end());
                for (std::vector<tinygltf::BufferView>::iterator it = _modelDef->bufferViews.begin();
                     it != _modelDef->bufferViews.end(); ++it)
                {
                    if (it->buffer == (int)i)
                    {
                        it->buffer = 0; it->byteOffset = begin;
                        // EXT_meshopt_compression points at the buffer directly, so its
                        // buffer index/offset must follow the merge as well.
                        std::map<std::string, tinygltf::Value>::iterator eit =
                            it->extensions.find("EXT_meshopt_compression");
                        if (eit != it->extensions.end() && eit->second.IsObject())
                        {
                            tinygltf::Value::Object ext = eit->second.Get<tinygltf::Value::Object>();
                            ext["buffer"] = tinygltf::Value(0);
                            ext["byteOffset"] = tinygltf::Value((int)begin);
                            eit->second = tinygltf::Value(ext);
                        }
                    }
                }
            }
            _modelDef->buffers.resize(1);
        }

        /* Textures pointing at image/ktx2 must be referenced through the
           KHR_texture_basisu extension. A plain "source" field makes
           consumers such as CesiumJS try to decode the KTX2 bytes as an
           ordinary embedded image (which fails), and it is against the
           glTF 2.0 KHR_texture_basisu spec. Move the reference and drop
           the plain source; tinygltf serializes texture.extensions. */
        bool usesBasisu = false;
        for (std::vector<tinygltf::Texture>::iterator it = _modelDef->textures.begin();
             it != _modelDef->textures.end(); ++it)
        {
            if (it->source < 0 || it->source >= (int)_modelDef->images.size()) continue;
            if (_modelDef->images[it->source].mimeType != "image/ktx2") continue;
            std::map<std::string, tinygltf::Value> basisu;
            basisu["source"] = tinygltf::Value(it->source);
            it->extensions["KHR_texture_basisu"] = tinygltf::Value(basisu);
            it->source = -1;
            usesBasisu = true;
        }

        tinygltf::TinyGLTF writer;
        writer.SetImageWriter(GltfSceneWriter::writeImageImplementation, &sceneWriter);
        if (usesBasisu || sceneWriter.withKTX())
            GltfSceneWriter::addExtensionOnce(_modelDef, "KHR_texture_basisu");
        if (sceneWriter.withWebP()) GltfSceneWriter::addExtensionOnce(_modelDef, "EXT_texture_webp");
        if (sceneWriter.withDDS()) GltfSceneWriter::addExtensionOnce(_modelDef, "MSFT_texture_dds");
        if (sceneWriter.withMeshOpt()) GltfSceneWriter::addExtensionOnce(_modelDef, "EXT_meshopt_compression");

        bool success = writer.WriteGltfSceneToStream(_modelDef, out, true, isBinary);
        if (!success) { OSG_WARN << "[SaverGLTF] Unable to write GLTF scene\n"; _done = false; }
    }

    SaverGLTF::~SaverGLTF()
    {
        delete _modelDef;
    }

    bool saveGltf(const osg::Node& node, const std::string& file,
                  const std::string& imgHint, bool isBinary, bool yAxisUp,
                  bool useMeshOpt, bool includeTangents)
    {
        std::string workDir = osgDB::getFilePath(file);
        std::ofstream out(file.c_str(), std::ios::out | std::ios::binary);
        if (!out)
        {
            OSG_WARN << "[SaverGLTF] file " << file << " not writable" << std::endl;
            return false;
        }

        osg::ref_ptr<SaverGLTF> saver =
            new SaverGLTF(node, out, workDir, imgHint, isBinary, yAxisUp, useMeshOpt, includeTangents);
        return saver->getResult();
    }

    bool saveGltf2(const osg::Node& node, std::ostream& out, const std::string& dir,
                   const std::string& imgHint, bool isBinary, bool yAxisUp,
                   bool useMeshOpt, bool includeTangents)
    {
        osg::ref_ptr<SaverGLTF> saver =
            new SaverGLTF(node, out, dir, imgHint, isBinary, yAxisUp, useMeshOpt, includeTangents);
        return saver->getResult();
    }
}
