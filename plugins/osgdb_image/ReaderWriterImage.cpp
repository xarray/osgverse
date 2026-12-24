#include <osg/io_utils>
#include <osg/Version>
#include <osg/Image>
#include <osg/ImageSequence>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/Registry>

#define STB_IMAGE_STATIC
#define STB_IMAGE_WRITE_STATIC
#define STBI_WINDOWS_UTF8
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "3rdparty/stb/stb_image.h"
#include "3rdparty/stb/stb_image_write.h"

// Use the single miniz implementation compiled into osgVerseDependency (rlottie zip.cpp)
#define MINIZ_HEADER_FILE_ONLY
#include <miniz.h>
#undef compress
#undef uncompress

static const int s_rawHeader1 = 0xF1259E55;
static const int s_rawHeader2 = 0x42F2E926;  // v1: raw image data only (legacy, still readable)
static const int s_rawHeader2V2 = 0x42F2E927;  // v2: per-image codec, optional plane transform + zlib

enum RseqCodec
{
    RSEQ_CODEC_RAW = 0,
    RSEQ_CODEC_ZLIB = 1,
    RSEQ_CODEC_PLANAR_ZLIB = 2  // component/byte planes first (better zlib ratio), then zlib
};

static bool rseqZlibCompress(const unsigned char* data, size_t size, std::vector<unsigned char>& output)
{
    output.clear(); if (!data || size == 0) return false;
    mz_ulong bound = mz_compressBound((mz_ulong)size);
    output.resize((size_t)bound);
    mz_ulong outSize = bound;
    int result = mz_compress2(output.data(), &outSize, data, (mz_ulong)size, 9);
    if (result != MZ_OK) { output.clear(); return false; }
    output.resize((size_t)outSize); return true;
}

static bool rseqZlibDecompress(const std::vector<unsigned char>& input,
                               size_t rawSize, std::vector<unsigned char>& output)
{
    output.clear(); if (input.empty() || rawSize == 0) return false;
    output.resize(rawSize);
    mz_ulong outSize = (mz_ulong)rawSize;
    int result = mz_uncompress(output.data(), &outSize, input.data(), (mz_ulong)input.size());
    if (result != MZ_OK || outSize != (mz_ulong)rawSize) { output.clear(); return false; }
    return true;
}

// Reorder interleaved pixels into byte planes, component-major:
// [C0 byte0][C0 byte1]...[C0 byteN-1][C1 byte0]... This groups equal-significance
// bytes of the same channel together, which compresses far better with DEFLATE.
static void rseqToPlanes(const unsigned char* src, unsigned char* dst, size_t pixelCount,
                         int numComp, int bytesPerComp)
{
    size_t stride = (size_t)numComp * (size_t)bytesPerComp;
    for (int c = 0; c < numComp; ++c)
    {
        for (int b = 0; b < bytesPerComp; ++b)
        {
            size_t offset = (size_t)c * (size_t)bytesPerComp + (size_t)b;
            unsigned char* plane = dst + ((size_t)c * (size_t)bytesPerComp + (size_t)b) * pixelCount;
            for (size_t i = 0; i < pixelCount; ++i)
                plane[i] = src[i * stride + offset];
        }
    }
}

static void rseqFromPlanes(const unsigned char* src, unsigned char* dst, size_t pixelCount,
                           int numComp, int bytesPerComp)
{
    size_t stride = (size_t)numComp * (size_t)bytesPerComp;
    for (int c = 0; c < numComp; ++c)
    {
        for (int b = 0; b < bytesPerComp; ++b)
        {
            size_t offset = (size_t)c * (size_t)bytesPerComp + (size_t)b;
            const unsigned char* plane = src + ((size_t)c * (size_t)bytesPerComp + (size_t)b) * pixelCount;
            for (size_t i = 0; i < pixelCount; ++i)
                dst[i * stride + offset] = plane[i];
        }
    }
}

static bool rseqGetPixelLayout(GLenum pixelFmt, GLenum dataType, int& numComp, int& bytesPerComp,
                               size_t width, size_t height, size_t totalBytes)
{
    numComp = (int)osg::Image::computeNumComponents(pixelFmt);
    unsigned int bits = osg::Image::computePixelSizeInBits(pixelFmt, dataType);
    if (numComp <= 0 || bits == 0 || (bits % (8u * (unsigned int)numComp)) != 0) return false;
    bytesPerComp = (int)(bits / (8u * (unsigned int)numComp));
    if (bytesPerComp <= 0 || bytesPerComp > 4) return false;
    size_t stride = (size_t)numComp * (size_t)bytesPerComp;
    if (width == 0 || height == 0 || totalBytes % stride != 0) return false;
    return width * height * stride == totalBytes;
}

class ReaderWriterImage : public osgDB::ReaderWriter
{
public:
    ReaderWriterImage()
    {
        supportsExtension("verse_image", "osgVerse pseudo-loader");
        supportsExtension("jpg", "JPEG image file");
        supportsExtension("jpeg", "JPEG image file");
        supportsExtension("png", "PNG image file");
        supportsExtension("psd", "PSD image file");
        supportsExtension("hdr", "HDR image file");
        supportsExtension("rseq", "Customized raw image file");
    }

    virtual const char* className() const
    {
        return "[osgVerse] Common image format reader";
    }

    virtual ReadResult readImage(const std::string& path, const Options* options) const
    {
        std::string ext; std::string fileName = getRealFileName(path, ext);
        std::ifstream in(fileName, std::ios::in | std::ios::binary);
        if (!in) return ReadResult::FILE_NOT_HANDLED;
        if (ext == "rseq") return readRaw(in, options);

        osg::ref_ptr<Options> lOptions = options ?
            static_cast<Options*>(options->clone(osg::CopyOp::SHALLOW_COPY)) : new Options;
        lOptions->getDatabasePathList().push_front(osgDB::getFilePath(fileName));
        lOptions->setPluginStringData("STREAM_FILENAME", osgDB::getSimpleFileName(fileName));
        
        ReadResult rr = readImage(in, lOptions.get());
        lOptions->getDatabasePathList().pop_front(); return rr;
    }

    virtual WriteResult writeImage(const osg::Image& image, const std::string& path,
                                   const Options* options) const
    {
        std::string ext; std::string fileName = getRealFileName(path, ext);
        if (fileName.empty()) return WriteResult::FILE_NOT_HANDLED;
        if (ext == "rseq")
        {
            std::ofstream out(fileName, std::ios::out | std::ios::binary);
            return writeRaw(out, image, options);
        }

        // Write with stbi_write_* functions
        int r = 0, w = image.s(), h = image.t(), comp = osg::Image::computeNumComponents(image.getPixelFormat());
        if (image.getDataType() == GL_UNSIGNED_BYTE)
        {
            if (ext != "png" && ext != "jpg") return WriteResult::NOT_IMPLEMENTED;
            const unsigned char* pixels = image.data(); int rowStep = image.getRowStepInBytes();

            osg::ref_ptr<osg::Image> flipped;  // stb: start from top-left
            if (image.getOrigin() == osg::Image::BOTTOM_LEFT)
            {
                flipped = new osg::Image(image, osg::CopyOp::DEEP_COPY_IMAGES); flipped->flipVertical();
                pixels = flipped->data(); rowStep = flipped->getRowStepInBytes();
            }

            if (ext == "png") r = stbi_write_png(fileName.c_str(), w, h, comp, pixels, rowStep);
            else if (ext == "jpg") r = stbi_write_jpg(fileName.c_str(), w, h, comp, pixels, 90);
            return (r != 0) ? WriteResult::FILE_SAVED : WriteResult::NOT_IMPLEMENTED;
        }
        else
            return WriteResult::NOT_IMPLEMENTED;
    }

    virtual ReadResult readImage(std::istream& fin, const Options* options) const
    {
        if (options)
        {
            std::string filename = options->getPluginStringData("STREAM_FILENAME");
            std::string ext = osgDB::getLowerCaseFileExtension(filename);
            if (ext == "rseq") return readRaw(fin, options);
        }

        std::string buffer((std::istreambuf_iterator<char>(fin)),
                           std::istreambuf_iterator<char>());
        if (buffer.empty()) return ReadResult::ERROR_IN_READING_FILE;

        int x = 0, y = 0, channels = 0;
        stbi_uc* data = stbi_load_from_memory(
            (const unsigned char*)&buffer[0], buffer.size(), &x, &y, &channels, 0);
        if (!data || x == 0 || y == 0) return ReadResult::ERROR_IN_READING_FILE;

        GLenum format = GL_RGBA;
        switch (channels)
        {
        case 1: format = GL_LUMINANCE; break;
        case 2: format = GL_LUMINANCE_ALPHA; break;
        case 3: format = GL_RGB; break;
        default: break;
        }

        osg::ref_ptr<osg::Image> image = new osg::Image;
        image->setImage(x, y, 1, format, format, GL_UNSIGNED_BYTE,
                        data, osg::Image::USE_MALLOC_FREE);
        image->flipVertical();
        return image.get();
    }

protected:
    std::string getRealFileName(const std::string& path, std::string& ext) const
    {
        std::string fileName(path); ext = osgDB::getLowerCaseFileExtension(path);
        if (!acceptsExtension(ext)) return "";

        bool usePseudo = (ext == "verse_image");
        if (usePseudo)
        {
            fileName = osgDB::getNameLessExtension(path);
            ext = osgDB::getFileExtension(fileName);
        }
        return fileName;
    }

    ReadResult readRaw(std::istream& fin, const Options* options) const
    {
        int header1 = 0, header2 = 0; long long imgCount = 0;
        fin.read((char*)&header1, sizeof(int));
        fin.read((char*)&header2, sizeof(int));
        fin.read((char*)&imgCount, sizeof(long long));
        bool isV2 = (header2 == s_rawHeader2V2);
        if (header1 != s_rawHeader1 || (header2 != s_rawHeader2 && !isV2))
        {
            OSG_WARN << "[ReaderWriterImage] header mismatched." << std::endl;
            return ReadResult::ERROR_IN_READING_FILE;
        }

        std::vector<osg::ref_ptr<osg::Image>> images;
        for (long long i = 0; i < imgCount; ++i)
        {
            long long imgW = 0, imgH = 0, imgSize = 0;
            fin.read((char*)&imgSize, sizeof(long long));
            if (!fin || imgSize == 0) { if (!fin) break; continue; }

            GLenum internalFmt = 0, pixelFmt = 0, dataType = 0;
            fin.read((char*)&imgW, sizeof(long long));
            fin.read((char*)&imgH, sizeof(long long));
            fin.read((char*)&internalFmt, sizeof(GLenum));
            fin.read((char*)&pixelFmt, sizeof(GLenum));
            fin.read((char*)&dataType, sizeof(GLenum));
            if (!fin) break;

            osg::ref_ptr<osg::Image> image = new osg::Image;
            image->allocateImage(imgW, imgH, 1, pixelFmt, dataType);
            image->setInternalTextureFormat(internalFmt);
            bool sizeMatched = (image->getTotalSizeInBytes() == (unsigned long long)imgSize);
            if (!sizeMatched)
            {
                OSG_WARN << "[ReaderWriterImage] Raw image size mismatched: "
                         << "(" << imgW << " x " << imgH << ") Current size "
                         << image->getTotalSizeInBytes() << " != " << imgSize << std::endl;
            }

            if (!isV2)
            {
                if (!sizeMatched) { fin.seekg(imgSize, std::ios::cur); continue; }
                fin.read((char*)image->data(), imgSize);
                if (!fin) { OSG_WARN << "[ReaderWriterImage] Truncated raw image data." << std::endl; break; }
                images.push_back(image); continue;
            }

            unsigned int codec = 0, flags = 0; long long payloadSize = 0;
            fin.read((char*)&codec, sizeof(unsigned int));
            fin.read((char*)&flags, sizeof(unsigned int));
            fin.read((char*)&payloadSize, sizeof(long long));
            if (!fin || payloadSize <= 0 || payloadSize > (1LL << 31))
            {
                OSG_WARN << "[ReaderWriterImage] Invalid compressed image payload." << std::endl;
                break;
            }

            std::vector<unsigned char> payload((size_t)payloadSize);
            fin.read((char*)payload.data(), payloadSize);
            if (!fin) { OSG_WARN << "[ReaderWriterImage] Truncated compressed image data." << std::endl; break; }
            if (!sizeMatched) continue;

            bool decoded = false;
            if (codec == RSEQ_CODEC_RAW)
            {
                if ((long long)payload.size() == imgSize)
                {
                    memcpy(image->data(), payload.data(), (size_t)imgSize);
                    decoded = true;
                }
            }
            else if (codec == RSEQ_CODEC_ZLIB || codec == RSEQ_CODEC_PLANAR_ZLIB)
            {
                std::vector<unsigned char> raw;
                if (rseqZlibDecompress(payload, (size_t)imgSize, raw))
                {
                    if (codec == RSEQ_CODEC_ZLIB)
                    {
                        memcpy(image->data(), raw.data(), (size_t)imgSize);
                        decoded = true;
                    }
                    else
                    {
                        int numComp = 0, bytesPerComp = 0;
                        if (rseqGetPixelLayout(pixelFmt, dataType, numComp, bytesPerComp,
                                               (size_t)imgW, (size_t)imgH, raw.size()))
                        {
                            rseqFromPlanes(raw.data(), (unsigned char*)image->data(),
                                           (size_t)imgW * (size_t)imgH, numComp, bytesPerComp);
                            decoded = true;
                        }
                        else
                            OSG_WARN << "[ReaderWriterImage] Invalid planar layout for rseq image." << std::endl;
                    }
                }
            }
            else
                OSG_WARN << "[ReaderWriterImage] Unknown rseq codec: " << codec << std::endl;

            if (!decoded)
            {
                OSG_WARN << "[ReaderWriterImage] Failed decoding rseq image " << i << std::endl;
                continue;
            }
            images.push_back(image);
        }

        if (images.empty()) return ReadResult::FILE_LOADED;
        else if (images.size() == 1) return images.front().get();

        osg::ref_ptr<osg::ImageSequence> seq = new osg::ImageSequence;
        for (size_t i = 0; i < images.size(); ++i) seq->addImage(images[i]);
        return seq.get();
    }

    WriteResult writeRaw(std::ostream& fout, const osg::Image& image,
                         const Options* options) const
    {
        const osg::ImageSequence* seq = dynamic_cast<const osg::ImageSequence*>(&image);
#if OSG_MIN_VERSION_REQUIRED(3, 2, 0)
        osg::ImageSequence::ImageDataList images;
        if (!seq)
        {
            osg::ImageSequence::ImageData imgData;
            imgData._image = const_cast<osg::Image*>(&image);
            images.push_back(imgData);
        }
        else
            images = seq->getImageDataList();
#else
        std::vector<osg::ref_ptr<osg::Image>> images;
        if (!seq) images.push_back(const_cast<osg::Image*>(&image));
        else images = seq->getImages();
#endif

        long long imgCount = (long long)images.size();
        fout.write((char*)&s_rawHeader1, sizeof(int));
        fout.write((char*)&s_rawHeader2V2, sizeof(int));
        fout.write((char*)&imgCount, sizeof(long long));

        long long imgW = 0, imgH = 0, imgSize = 0;
        for (long long i = 0; i < imgCount; ++i)
        {
#if OSG_MIN_VERSION_REQUIRED(3, 2, 0)
            osg::ImageSequence::ImageData& imgData = images[i];
            osg::Image* img = imgData._image.get();
#else
            osg::Image* img = images[i].get();
#endif
            if (!img || !img->data())
            {
                imgSize = 0;
                fout.write((char*)&imgSize, sizeof(long long));
                continue;
            }

            GLenum internalFmt = img->getInternalTextureFormat();
            GLenum pixelFmt = img->getPixelFormat();
            GLenum dataType = img->getDataType();
            imgW = img->s(); imgH = img->t();
            imgSize = (long long)img->getTotalSizeInBytes();
            if (imgSize <= 0)
            {
                imgSize = 0;
                fout.write((char*)&imgSize, sizeof(long long));
                continue;
            }

            const unsigned char* rawData = (const unsigned char*)img->data();
            unsigned int codec = RSEQ_CODEC_RAW;
            std::vector<unsigned char> payload;

            int numComp = 0, bytesPerComp = 0;
            bool planarOK = rseqGetPixelLayout(pixelFmt, dataType, numComp, bytesPerComp,
                                               (size_t)imgW, (size_t)imgH, (size_t)imgSize);
            if (planarOK)
            {
                std::vector<unsigned char> planar((size_t)imgSize);
                rseqToPlanes(rawData, planar.data(), (size_t)imgW * (size_t)imgH,
                             numComp, bytesPerComp);
                if (rseqZlibCompress(planar.data(), planar.size(), payload) &&
                    payload.size() < (size_t)imgSize)
                    codec = RSEQ_CODEC_PLANAR_ZLIB;
                else
                    payload.clear();
            }
            if (payload.empty())
            {
                if (rseqZlibCompress(rawData, (size_t)imgSize, payload) &&
                    payload.size() < (size_t)imgSize)
                    codec = RSEQ_CODEC_ZLIB;
                else
                {
                    payload.assign(rawData, rawData + (size_t)imgSize);
                    codec = RSEQ_CODEC_RAW;
                }
            }

            long long payloadSize = (long long)payload.size();
            unsigned int flags = 0;
            fout.write((char*)&imgSize, sizeof(long long));
            fout.write((char*)&imgW, sizeof(long long));
            fout.write((char*)&imgH, sizeof(long long));
            fout.write((char*)&internalFmt, sizeof(GLenum));
            fout.write((char*)&pixelFmt, sizeof(GLenum));
            fout.write((char*)&dataType, sizeof(GLenum));
            fout.write((char*)&codec, sizeof(unsigned int));
            fout.write((char*)&flags, sizeof(unsigned int));
            fout.write((char*)&payloadSize, sizeof(long long));
            fout.write((char*)payload.data(), payloadSize);
        }
        return WriteResult::FILE_SAVED;
    }
};

// Now register with Registry to instantiate the above reader/writer.
REGISTER_OSGPLUGIN(verse_image, ReaderWriterImage)
