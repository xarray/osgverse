#include <osg/io_utils>
#include <osg/Version>
#include <osg/Image>
#include <osg/ImageSequence>
#include <osg/ValueObject>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/Options>
#include <osgDB/Registry>

#include <tiffio.h>
#include <string.h>
#include <stdarg.h>
#include <assert.h>
#include <stdlib.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>
#include <readerwriter/GeoRaster.h>

// GeoTIFF private tags, libtiff does not register them (treated as anonymous fields).
#ifndef TIFFTAG_GEOPIXELSCALE
#  define TIFFTAG_GEOPIXELSCALE 33550
#endif
#ifndef TIFFTAG_GEOTIEPOINTS
#  define TIFFTAG_GEOTIEPOINTS 33922
#endif
#ifndef TIFFTAG_GEOTRANSMATRIX
#  define TIFFTAG_GEOTRANSMATRIX 34264
#endif
#ifndef TIFFTAG_GEOKEYDIRECTORY
#  define TIFFTAG_GEOKEYDIRECTORY 34735
#endif
#ifndef TIFFTAG_GEODOUBLEPARAMS
#  define TIFFTAG_GEODOUBLEPARAMS 34736
#endif
#ifndef TIFFTAG_GEOASCIIPARAMS
#  define TIFFTAG_GEOASCIIPARAMS 34737
#endif
#ifndef TIFFTAG_GDAL_NODATA
#  define TIFFTAG_GDAL_NODATA 42113
#endif

static std::string formattedErrorMessage(const char* fmt, va_list ap)
{
    static const int MSG_BUFSIZE = 256;
    static const int MAX_BUFSIZE = 256 * 1024;
    for (int size = MSG_BUFSIZE; size < MAX_BUFSIZE;)
    {
        char * p = new char[size];
        int n = vsnprintf(p, size, fmt, ap);
        if (n >= 0 && n < size)
        { std::string res(p); delete[] p; return res; }

        if (n > 0) size = n+1; else size *= 2;
        delete[] p;
    }
    return std::string(fmt, fmt + MSG_BUFSIZE) + "...";
}

static void tiffError(const char*, const char* fmt, va_list ap)
{ OSG_WARN << "[ReaderWriterTiff] Error: " << formattedErrorMessage(fmt, ap) << std::endl; }

static void tiffWarn(const char*, const char* fmt, va_list ap)
{ OSG_INFO << "[ReaderWriterTiff] Warn: " << formattedErrorMessage(fmt, ap) << std::endl; }

static tsize_t tiffStreamReadProc(thandle_t fd, tdata_t buf, tsize_t size)
{
    std::istream *fin = (std::istream*)fd;
    fin->read((char*)buf, size);
    if (fin->bad()) return -1;
    if (fin->gcount() < size) return 0;
    return size;
}

static tsize_t tiffStreamWriteProc(thandle_t, tdata_t, tsize_t)
{
    return 0;
}

static toff_t tiffStreamSeekProc(thandle_t fd, toff_t off, int i)
{
    std::istream *fin = (std::istream*)fd; toff_t ret = 0;
    switch(i)
    {
    case SEEK_SET:
        fin->seekg(off, std::ios::beg); ret = fin->tellg();
        if (fin->bad()) ret = 0; break;
    case SEEK_CUR:
        fin->seekg(off, std::ios::cur); ret = fin->tellg();
        if (fin->bad()) ret = 0; break;
    case SEEK_END:
        fin->seekg(off, std::ios::end); ret = fin->tellg();
        if (fin->bad()) ret = 0; break;
    default: break;
    }
    return ret;
}

static int tiffStreamCloseProc(thandle_t)
{
    return 0;
}

static toff_t tiffStreamSizeProc(thandle_t fd)
{
    std::istream *fin = (std::istream*)fd;
    std::streampos curPos = fin->tellg();
    fin->seekg(0, std::ios::end);

    toff_t size = fin->tellg();
    fin->seekg(curPos, std::ios::beg);
    return size;
}

static int tiffStreamMapProc(thandle_t, tdata_t*, toff_t*)
{
    return 0;
}

static void tiffStreamUnmapProc(thandle_t, tdata_t, toff_t)
{
}

static void invertRow(unsigned char* ptr, unsigned char* data, int n, int invert, uint16_t bitspersample)
{
    if (bitspersample == 8)
    {
        while (n--)
        {
            if (invert) *ptr++ = 255 - *data++;
            else *ptr++ = *data++;
        }
    }
    else if (bitspersample == 16)
    {
        unsigned short *ptr1 = (unsigned short*)ptr;
        unsigned short *data1 = (unsigned short*)data;
        while (n--)
        {
            if (invert) *ptr1++ = 65535 - *data1++;
            else *ptr1++ = *data1++;
        }
    }
    else if (bitspersample == 32)
    {
        float *ptr1 = (float*)ptr, *data1 = (float*)data;
        while (n--)
        {
            if (invert) *ptr1++ = 1.0 - *data1++;
            else *ptr1++ = *data1++;
        }
    }
}

static void remapRow(unsigned char* ptr, unsigned char* data, int n,
                     unsigned short* rmap, unsigned short* gmap, unsigned short* bmap)
{
    unsigned int ix = 0;
    while (n--)
    {
        ix = *data++;
        *ptr++ = (unsigned char) rmap[ix];
        *ptr++ = (unsigned char) gmap[ix];
        *ptr++ = (unsigned char) bmap[ix];
    }
}

static void interleaveRow(unsigned char *ptr, unsigned char *red, unsigned char *green, unsigned char *blue,
                          int n, int numSamples, uint16_t bitspersample)
{
    if (bitspersample == 8)
    {
        while (n--)
        {
            *ptr++ = *red++; *ptr++ = *green++; *ptr++ = *blue++;
            if (numSamples==4) *ptr++ = 255;
        }
    }
    else if (bitspersample == 16)
    {
        unsigned short *ptr1 = (unsigned short *)ptr;
        unsigned short *red1 = (unsigned short *)red;
        unsigned short *green1 = (unsigned short *)green;
        unsigned short *blue1 = (unsigned short *)blue;
        while (n--)
        {
            *ptr1++ = *red1++; *ptr1++ = *green1++; *ptr1++ = *blue1++;
            if (numSamples==4) *ptr1++ = 65535;
        }
    }
    else if (bitspersample == 32)
    {
        float *ptr1 = (float *)ptr; float *red1 = (float *)red;
        float *green1 = (float *)green; float *blue1 = (float *)blue;
        while (n--)
        {
            *ptr1++ = *red1++; *ptr1++ = *green1++; *ptr1++ = *blue1++;
            if (numSamples==4) *ptr1++ = 1.0f;
        }
    }
}

static void interleaveRow(unsigned char* ptr, unsigned char* red, unsigned char* green, unsigned char* blue,
                          unsigned char* alpha, int n, int numSamples, uint16_t bitspersample)
{
    if (bitspersample == 8)
    {
        while (n--)
        {
            *ptr++ = *red++; *ptr++ = *green++; *ptr++ = *blue++;
            if (numSamples==4) *ptr++ = *alpha++;
        }
    }
    else if (bitspersample == 16)
    {
        unsigned short *ptr1 = (unsigned short *)ptr;
        unsigned short *red1 = (unsigned short *)red;
        unsigned short *green1 = (unsigned short *)green;
        unsigned short *blue1 = (unsigned short *)blue;
        unsigned short *alpha1 = (unsigned short *)alpha;
        while (n--)
        {
            *ptr1++ = *red1++; *ptr1++ = *green1++; *ptr1++ = *blue1++;
            if (numSamples==4) *ptr1++ = *alpha1++;
        }
    }
    else if (bitspersample == 32)
    {
        float *ptr1 = (float *)ptr; float *red1 = (float *)red;
        float *green1 = (float *)green; float *blue1 = (float *)blue;
        float *alpha1 = (float *)alpha;
        while (n--)
        {
            *ptr1++ = *red1++; *ptr1++ = *green1++; *ptr1++ = *blue1++;
            if (numSamples==4) *ptr1++ = *alpha1++;
        }
    }
}

static int checkColormap(int n, uint16_t* r, uint16_t* g, uint16_t* b)
{
    while (n-- > 0)
    { if (*r++ >= 256 || *g++ >= 256 || *b++ >= 256) return (16); }
    return (8);  /* Assuming 8-bit colormap */
}

static unsigned int computeInternalFormat(unsigned int pixelFormat, unsigned int dataType)
{
    switch (pixelFormat)
    {
    case GL_LUMINANCE:
        switch (dataType)
        {
        case GL_UNSIGNED_BYTE: return GL_LUMINANCE8;
        case GL_UNSIGNED_SHORT: return GL_LUMINANCE16;
        case GL_FLOAT: return GL_LUMINANCE32F_ARB;
        }
        break;
    case GL_LUMINANCE_ALPHA:
        switch (dataType)
        {
        case GL_UNSIGNED_BYTE: return GL_LUMINANCE_ALPHA8UI_EXT;
        case GL_UNSIGNED_SHORT: return GL_LUMINANCE_ALPHA16UI_EXT;
        case GL_FLOAT: return GL_LUMINANCE_ALPHA32F_ARB;
        }
        break;
    case GL_RGB:
        switch (dataType)
        {
        case GL_UNSIGNED_BYTE: return GL_RGB8;
        case GL_UNSIGNED_SHORT: return GL_RGB16;
        case GL_FLOAT: return GL_RGB32F_ARB;
        }
        break;
    case GL_RGBA:
        switch (dataType)
        {
        case GL_UNSIGNED_BYTE: return GL_RGBA8;
        case GL_UNSIGNED_SHORT: return GL_RGBA16;
        case GL_FLOAT: return GL_RGBA32F_ARB;
        }
        break;
    }
    return -1;
}

#define CVT(x)      (((x) * 255L) / ((1L << 16) - 1))
#define PACK(a, b)  ((a) << 8 | (b))

static bool updateTiledBuffer(TIFF* in, unsigned char* buffer, uint32_t w, uint32_t h, uint32_t d,
                              int format, uint16_t photometric, uint16_t config,
                              uint16_t bitspersample, uint16_t samplesperpixel)
{
    uint32_t tileWidth = 0, tileHeight = 0;
    TIFFGetField(in, TIFFTAG_TILEWIDTH, &tileWidth);
    TIFFGetField(in, TIFFTAG_TILELENGTH, &tileHeight);
    if (tileWidth == 0 || tileHeight == 0 || TIFFTileSize(in) <= 0) return false;

    uint16_t* red = NULL, *green = NULL, *blue = NULL;
    if (photometric == PHOTOMETRIC_PALETTE)
    {
        if (TIFFGetField(in, TIFFTAG_COLORMAP, &red, &green, &blue) != 1) return false;
        if (bitspersample != 32 && checkColormap(1 << bitspersample, red, green, blue) == 16)
        {
            for (int i = (1 << bitspersample) - 1; i >= 0; --i)
            { red[i] = CVT(red[i]); green[i] = CVT(green[i]); blue[i] = CVT(blue[i]); }
        }
    }

    unsigned char* tileBuffer = new unsigned char[TIFFTileSize(in)];
    uint32_t bytesPerPixel = (bitspersample * samplesperpixel + 7) / 8;
    uint32_t bytesPerRow = w * format;
    bool ok = true;
    for (uint32_t y = 0; y < h && ok; y += tileHeight)
    {
        for (uint32_t x = 0; x < w && ok; x += tileWidth)
        {
            uint32_t actualTileWidth = (x + tileWidth <= w) ? tileWidth : (w - x);
            uint32_t actualTileHeight = (y + tileHeight <= h) ? tileHeight : (h - y);
            if (TIFFReadTile(in, tileBuffer, x, y, 0, 0) < 0) { ok = false; break; }

            for (uint32_t ty = 0; ty < actualTileHeight; ++ty)
            {
                unsigned char* srcRow = tileBuffer + ty * tileWidth * bytesPerPixel;
                unsigned char* destRow = buffer + (y + ty) * bytesPerRow + x * format;
                if (photometric == PHOTOMETRIC_PALETTE)
                    remapRow(destRow, srcRow, actualTileWidth, red, green, blue);
                else if (photometric == PHOTOMETRIC_MINISWHITE)
                    invertRow(destRow, srcRow, actualTileWidth * samplesperpixel, true, bitspersample);
                else
                    memcpy(destRow, srcRow, actualTileWidth * bytesPerPixel);
            }
        }
    }

    delete[] tileBuffer;
    return ok;
}

static bool updateScanlineBuffer(TIFF* in, unsigned char* buffer, uint32_t w, uint32_t h, uint32_t d,
                                 int format, uint16_t photometric, uint16_t config,
                                 uint16_t bitspersample, uint16_t samplesperpixel)
{
    unsigned char* inBuffer = NULL; bool hasError = false;
    unsigned char* currPtr = buffer + (h - 1) * w * format;
    uint16_t* red = NULL, * green = NULL, * blue = NULL;
    size_t rowSize = TIFFScanlineSize(in);

    switch (PACK(photometric, config))
    {
    case PACK(PHOTOMETRIC_MINISWHITE, PLANARCONFIG_CONTIG):
    case PACK(PHOTOMETRIC_MINISBLACK, PLANARCONFIG_CONTIG):
    case PACK(PHOTOMETRIC_MINISWHITE, PLANARCONFIG_SEPARATE):
    case PACK(PHOTOMETRIC_MINISBLACK, PLANARCONFIG_SEPARATE):
        inBuffer = new unsigned char[rowSize];
        for (uint32_t row = 0; row < h; row++)
        {
            if (TIFFReadScanline(in, inBuffer, row, 0) < 0) { hasError = true; break; }
            invertRow(currPtr, inBuffer, samplesperpixel * w,
                      photometric == PHOTOMETRIC_MINISWHITE, bitspersample);
            currPtr -= format * w;
        }
        break;

    case PACK(PHOTOMETRIC_PALETTE, PLANARCONFIG_CONTIG):
    case PACK(PHOTOMETRIC_PALETTE, PLANARCONFIG_SEPARATE):
        if (TIFFGetField(in, TIFFTAG_COLORMAP, &red, &green, &blue) != 1)
            { hasError = true; break; }
        else if (!hasError && bitspersample != 32 && checkColormap(1 << bitspersample, red, green, blue) == 16)
        {
            for (int i = (1 << bitspersample) - 1; i >= 0; --i)
            { red[i] = CVT(red[i]); green[i] = CVT(green[i]); blue[i] = CVT(blue[i]); }
        }

        inBuffer = new unsigned char[rowSize];
        for (uint32_t row = 0; row < h; row++)
        {
            if (TIFFReadScanline(in, inBuffer, row, 0) < 0) { hasError = true; break; }
            remapRow(currPtr, inBuffer, w, red, green, blue); currPtr -= format * w;
        }
        break;

    case PACK(PHOTOMETRIC_RGB, PLANARCONFIG_CONTIG):
        inBuffer = new unsigned char[rowSize];
        for (uint32_t row = 0; row < h; row++)
        {
            if (TIFFReadScanline(in, inBuffer, row, 0) < 0) { hasError = true; break; }
            memcpy(currPtr, inBuffer, format * w); currPtr -= format * w;
        }
        break;

    case PACK(PHOTOMETRIC_RGB, PLANARCONFIG_SEPARATE):
        inBuffer = new unsigned char[format * rowSize];
        for (uint32_t row = 0; !hasError && row < h; row++)
        {
            for (int s = 0; s < format; s++)
            {
                if (TIFFReadScanline(in, (tdata_t)(inBuffer + s * rowSize), (uint32_t)row, (tsample_t)s) < 0)
                { hasError = true; break; }
            }

            if (!hasError)
            {
                unsigned char* inBuffer2 = inBuffer + rowSize, * inBuffer3 = inBuffer + 2 * rowSize,
                    * inBuffer4 = inBuffer + 3 * rowSize;
                if (format == 4) interleaveRow(currPtr, inBuffer, inBuffer2, inBuffer3, inBuffer4, w, format, bitspersample);
                else if (format == 3) interleaveRow(currPtr, inBuffer, inBuffer2, inBuffer3, w, format, bitspersample);
                currPtr -= format * w;
            }
        }
        break;
    default:
        OSG_WARN << "[ReaderWriterTiff] Unsupported Packing: " << photometric << ", " << config << std::endl;
        hasError = true; break;
    }

    if (inBuffer) delete[] inBuffer;
    if (hasError)
    {
        OSG_WARN << "[ReaderWriterTiff] Failed to read with packing: " << photometric << ", " << config << std::endl;
        if (buffer) delete[] buffer;
    }
    return !hasError;
}

// Fallback for layouts the scanline/tile paths cannot handle (YCbCr without JPEG colour
// conversion, CMYK, tiled separate planes...). libtiff converts the pixels to 8-bit RGBA;
// the raster is requested bottom-up to match the other paths / OSG image origin.
static osg::Image* loadRGBAImage(TIFF* in, uint32_t w, uint32_t h)
{
    std::vector<uint32_t> raster((size_t)w * h);
    if (!TIFFReadRGBAImageOriented(in, w, h, &raster[0], ORIENTATION_BOTLEFT, 1)) return NULL;

    osg::Image* image = new osg::Image;
    image->allocateImage(w, h, 1, GL_RGBA, GL_UNSIGNED_BYTE);
    image->setInternalTextureFormat(GL_RGBA8);
    unsigned char* ptr = image->data();
    for (size_t i = 0; i < raster.size(); ++i)
    {
        uint32_t v = raster[i];
        ptr[i * 4 + 0] = TIFFGetR(v); ptr[i * 4 + 1] = TIFFGetG(v);
        ptr[i * 4 + 2] = TIFFGetB(v); ptr[i * 4 + 3] = TIFFGetA(v);
    }
    return image;
}

// ----------------------------------------------------------------------------- GeoTIFF metadata
namespace geo
{
    // Read a variable-count custom tag (libtiff treats unregistered tags as anonymous fields
    // with passcount=true; a libtiff that knows the tag may use a 16-bit count instead).
    static bool readTagRaw(TIFF* in, uint32_t tag, const void** data, uint32_t& count,
                           TIFFDataType& type)
    {
        const TIFFField* fip = TIFFFindField(in, tag, TIFF_ANY);
        if (!fip) return false;
        if (!TIFFFieldPassCount(fip)) return false;
        int readCount = TIFFFieldReadCount(fip);
        const void* ptr = NULL; uint32_t count32 = 0; uint16_t count16 = 0;
        if (readCount == TIFF_VARIABLE2)
        {
            if (!TIFFGetField(in, tag, &count32, &ptr)) return false;
            count = count32;
        }
        else if (readCount == TIFF_VARIABLE)
        {
            if (!TIFFGetField(in, tag, &count16, &ptr)) return false;
            count = count16;
        }
        else
            return false;
        if (!ptr) return false;
        type = TIFFFieldDataType(fip); *data = ptr;
        return true;
    }

    static bool readTagDoubles(TIFF* in, uint32_t tag, std::vector<double>& out)
    {
        const void* data = NULL; uint32_t count = 0; TIFFDataType type = TIFF_NOTYPE;
        if (!readTagRaw(in, tag, &data, count, type)) return false;
        if (type != TIFF_DOUBLE || count == 0) return false;
        const double* values = (const double*)data;
        out.assign(values, values + count);
        return true;
    }

    static bool readTagShorts(TIFF* in, uint32_t tag, std::vector<uint16_t>& out)
    {
        const void* data = NULL; uint32_t count = 0; TIFFDataType type = TIFF_NOTYPE;
        if (!readTagRaw(in, tag, &data, count, type)) return false;
        if ((type != TIFF_SHORT && type != TIFF_LONG) || count == 0) return false;
        out.resize(count);
        if (type == TIFF_SHORT)
        {
            const uint16_t* values = (const uint16_t*)data;
            for (uint32_t i = 0; i < count; ++i) out[i] = values[i];
        }
        else
        {
            const uint32_t* values = (const uint32_t*)data;
            for (uint32_t i = 0; i < count; ++i) out[i] = (uint16_t)values[i];
        }
        return true;
    }

    static bool readTagAscii(TIFF* in, uint32_t tag, std::string& out)
    {
        const void* data = NULL; uint32_t count = 0; TIFFDataType type = TIFF_NOTYPE;
        if (!readTagRaw(in, tag, &data, count, type)) return false;
        if (type != TIFF_ASCII && type != TIFF_BYTE && type != TIFF_UNDEFINED) return false;
        const char* text = (const char*)data;
        size_t length = 0;
        while (length < count && text[length] != '\0') ++length;
        out.assign(text, text + length);
        return true;
    }

    struct GeoKeyValue
    {
        std::vector<uint16_t> shorts; std::vector<double> doubles; std::string ascii;
    };
    typedef std::map<uint16_t, GeoKeyValue> GeoKeyMap;

    static void parseGeoKeys(TIFF* in, GeoKeyMap& keys)
    {
        std::vector<uint16_t> directory;
        if (!readTagShorts(in, TIFFTAG_GEOKEYDIRECTORY, directory) || directory.size() < 4) return;
        std::vector<double> doubles; readTagDoubles(in, TIFFTAG_GEODOUBLEPARAMS, doubles);
        std::string ascii; readTagAscii(in, TIFFTAG_GEOASCIIPARAMS, ascii);

        int count = (int)directory[3];
        int available = (int)((directory.size() - 4) / 4);
        if (count > available) count = available;
        for (int i = 0; i < count; ++i)
        {
            const uint16_t* entry = &directory[4 + i * 4];
            uint16_t id = entry[0], location = entry[1], valueCount = entry[2], offset = entry[3];
            GeoKeyValue value;
            if (location == 0 && valueCount == 1)
                value.shorts.push_back(offset);
            else if (location == TIFFTAG_GEOKEYDIRECTORY && (size_t)offset + valueCount <= directory.size())
                value.shorts.assign(directory.begin() + offset, directory.begin() + offset + valueCount);
            else if (location == TIFFTAG_GEODOUBLEPARAMS && (size_t)offset + valueCount <= doubles.size())
                value.doubles.assign(doubles.begin() + offset, doubles.begin() + offset + valueCount);
            else if (location == TIFFTAG_GEOASCIIPARAMS && (size_t)offset + valueCount <= ascii.size())
            {
                value.ascii = ascii.substr(offset, valueCount);
                while (!value.ascii.empty() &&
                       (value.ascii[value.ascii.size() - 1] == '|' || value.ascii[value.ascii.size() - 1] == '\0'))
                    value.ascii.erase(value.ascii.size() - 1);
            }
            else
                continue;
            if (keys.find(id) == keys.end()) keys[id] = value;
        }
    }

    static bool getKeyShort(const GeoKeyMap& keys, uint16_t id, uint16_t& value)
    {
        GeoKeyMap::const_iterator it = keys.find(id);
        if (it == keys.end() || it->second.shorts.empty()) return false;
        value = it->second.shorts[0]; return true;
    }

    static std::string getKeyAscii(const GeoKeyMap& keys, uint16_t id)
    {
        GeoKeyMap::const_iterator it = keys.find(id);
        return (it == keys.end()) ? std::string() : it->second.ascii;
    }

    // Geometry keys: GTModelType(1024), GTRasterType(1025), GTCitation(1026),
    // GeographicType(2048), GeogCitation(2049), ProjectedCSType(3072), PCSCitation(3073)
    static osgVerse::GeoRasterInfo geoTiffInfo(TIFF* in)
    {
        osgVerse::GeoRasterInfo info;
        GeoKeyMap keys; parseGeoKeys(in, keys);

        std::vector<double> matrix, tiepoint, scale;
        bool hasMatrix = readTagDoubles(in, TIFFTAG_GEOTRANSMATRIX, matrix) && matrix.size() >= 16;
        bool hasTie = readTagDoubles(in, TIFFTAG_GEOTIEPOINTS, tiepoint) && tiepoint.size() >= 6;
        bool hasScale = readTagDoubles(in, TIFFTAG_GEOPIXELSCALE, scale) && scale.size() >= 2;
        if (hasMatrix)
        {   // ModelTransformation is a 4x4 matrix; GDAL takes these six coefficients
            info.transform[0] = matrix[3]; info.transform[1] = matrix[0]; info.transform[2] = matrix[1];
            info.transform[3] = matrix[7]; info.transform[4] = matrix[4]; info.transform[5] = matrix[5];
            info.valid = true;
        }
        else if (hasTie && hasScale)
        {
            double x0 = tiepoint[3] - tiepoint[0] * scale[0];
            double y0 = tiepoint[4] + tiepoint[1] * scale[1];
            info.transform[0] = x0; info.transform[1] = scale[0]; info.transform[2] = 0.0;
            info.transform[3] = y0; info.transform[4] = 0.0; info.transform[5] = -scale[1];
            info.valid = true;
        }

        if (info.valid)
        {
            uint16_t rasterType = 0;
            if (getKeyShort(keys, 1025, rasterType) && rasterType == 2)
            {   // PixelIsPoint refers to the cell center: move the origin to the cell corner
                info.transform[0] -= 0.5 * info.transform[1] + 0.5 * info.transform[2];
                info.transform[3] -= 0.5 * info.transform[4] + 0.5 * info.transform[5];
                info.pixelIsPoint = true;
            }
            if (!info.transform.isInvertible()) info.valid = false;
        }

        std::string nodataText;
        if (readTagAscii(in, TIFFTAG_GDAL_NODATA, nodataText) && !nodataText.empty())
        {
            char* end = NULL;
            double value = strtod(nodataText.c_str(), &end);
            if (end != nodataText.c_str()) { info.hasNoData = true; info.noData = value; }
        }

        uint16_t model = 0, projected = 0, geographic = 0;
        bool hasModel = getKeyShort(keys, 1024, model);
        bool hasProjected = getKeyShort(keys, 3072, projected);
        bool hasGeographic = getKeyShort(keys, 2048, geographic);
        if (hasProjected && projected > 0 && projected < 32767)
            info.crs = "EPSG:" + std::to_string((int)projected);
        else if (hasModel && model == 2 && hasGeographic && geographic > 0 && geographic < 32767)
            info.crs = "EPSG:" + std::to_string((int)geographic);
        else
        {
            info.crs = getKeyAscii(keys, 3073);
            if (info.crs.empty()) info.crs = getKeyAscii(keys, 1026);
            if (info.crs.empty()) info.crs = getKeyAscii(keys, 2049);
        }
        return info;
    }
}

static osg::ImageSequence* tiffLoad(std::istream& fin, const osgDB::Options* options)
{
    TIFFSetErrorHandler(tiffError);
    TIFFSetWarningHandler(tiffWarn);
    TIFF* in = TIFFClientOpen("inputstream", "r", (thandle_t)&fin,
                              tiffStreamReadProc, tiffStreamWriteProc,
                              tiffStreamSeekProc, tiffStreamCloseProc,
                              tiffStreamSizeProc, tiffStreamMapProc, tiffStreamUnmapProc);
    if (in == NULL) { OSG_WARN << "[ReaderWriterTiff] Unable to open stream" << std::endl; return NULL; }

    uint16_t photometric = 0;
    if (TIFFGetField(in, TIFFTAG_PHOTOMETRIC, &photometric) == 1)
    {
        if (photometric == PHOTOMETRIC_YCBCR)
        {   // JPEG-compressed YCbCr (common in old GIS data): let the codec convert to RGB
            if (TIFFSetField(in, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB) == 1)
                photometric = PHOTOMETRIC_RGB;
        }
        if (photometric != PHOTOMETRIC_RGB && photometric != PHOTOMETRIC_PALETTE &&
            photometric != PHOTOMETRIC_MINISWHITE && photometric != PHOTOMETRIC_MINISBLACK)
        {
            OSG_WARN << "[ReaderWriterTiff] Photometric type " << photometric
                     << " not handled directly, trying the RGBA fallback" << std::endl;
        }
    }
    else
    {
        OSG_WARN << "[ReaderWriterTiff] Unable to get photometric type" << std::endl;
        TIFFClose(in); return NULL;
    }

    uint16_t samplesperpixel = 0;
    if (TIFFGetField(in, TIFFTAG_SAMPLESPERPIXEL, &samplesperpixel) == 1)
    {
        if (samplesperpixel != 1 && samplesperpixel != 2 &&
            samplesperpixel != 3 && samplesperpixel != 4)
        {
            OSG_WARN << "[ReaderWriterTiff] Bad samples per pixel: " << samplesperpixel << std::endl;
            TIFFClose(in); return NULL;
        }
    }
    else
    {
        OSG_WARN << "[ReaderWriterTiff] Unable to get samples per pixel" << std::endl;
        TIFFClose(in); return NULL;
    }

    uint16_t bitspersample = 0;
    if (TIFFGetField(in, TIFFTAG_BITSPERSAMPLE, &bitspersample) == 1)
    {
        if (bitspersample != 8 && bitspersample != 16 && bitspersample != 32)
        {
            OSG_WARN << "[ReaderWriterTiff] Can only handle 8, 16 and 32 bit samples" << std::endl;
            TIFFClose(in); return NULL;
        }
    }
    else
    {
        OSG_WARN << "[ReaderWriterTiff] Unable to get bits per sample" << std::endl;
        TIFFClose(in); return NULL;
    }

    uint32_t w = 0, h = 0, d = 1; uint16_t config = 0;
    if (TIFFGetField(in, TIFFTAG_IMAGEWIDTH, &w) != 1 || TIFFGetField(in, TIFFTAG_IMAGELENGTH, &h) != 1 ||
        TIFFGetField(in, TIFFTAG_PLANARCONFIG, &config) != 1)
    {
        OSG_WARN << "[ReaderWriterTiff] Unable to get width / height / depth parameters" << std::endl;
        TIFFClose(in); return NULL;
    }

    // if it has a palette, data returned is 3 byte rgb
    bool isPalette = (photometric == PHOTOMETRIC_PALETTE);
    int format = isPalette ? 3 : (samplesperpixel * bitspersample / 8);
    TIFFGetField(in, TIFFTAG_IMAGEDEPTH, &d);

    bool isTiling = TIFFIsTiled(in);
    bool supportedPhotometric =
        (photometric == PHOTOMETRIC_RGB || photometric == PHOTOMETRIC_PALETTE ||
         photometric == PHOTOMETRIC_MINISWHITE || photometric == PHOTOMETRIC_MINISBLACK);
    bool rgbaFallback = !supportedPhotometric || (isPalette && bitspersample != 8) ||
                        (isTiling && config == PLANARCONFIG_SEPARATE);
    if (rgbaFallback)
    {
        // libtiff's RGBA interface decodes any 8-bit photometric / planar layout
        if (bitspersample != 8)
        {
            OSG_WARN << "[ReaderWriterTiff] Unsupported photometric/planar layout for "
                     << bitspersample << "-bit samples" << std::endl;
            TIFFClose(in); return NULL;
        }
        if (isPalette && bitspersample != 8) isPalette = false;
    }

    std::string sourcePath = osgVerse::getRasterSourcePath(options);
    osg::ref_ptr<osg::ImageSequence> seq = new osg::ImageSequence;
    if (d > 1)
    {
        // TODO...
        OSG_WARN << "[ReaderWriterTiff] Unsupported dimension" << std::endl;
    }
    else
    {
        int dirCount = 0;
        do
        {
            osg::ref_ptr<osg::Image> image;
            if (rgbaFallback)
            {
                image = loadRGBAImage(in, w, h);
                if (!image.valid()) continue;
            }
            else
            {
                int imgSize = w * h * format;
                unsigned char* buffer = new unsigned char[imgSize];
                memset(buffer, 0, imgSize); dirCount++;
                if (isTiling)
                {
                    if (!updateTiledBuffer(in, buffer, w, h, d, format, photometric,
                                           config, bitspersample, samplesperpixel))
                    {
                        delete[] buffer; continue;
                    }
                }
                else if (!updateScanlineBuffer(in, buffer, w, h, d, format, photometric,
                                               config, bitspersample, samplesperpixel))
                { continue; }

                int numComponents = isPalette ? format : samplesperpixel;
                unsigned int pixelFormat =
                    (numComponents) == 1 ? GL_LUMINANCE :
                    (numComponents) == 2 ? GL_LUMINANCE_ALPHA :
                    (numComponents) == 3 ? GL_RGB :
                    (numComponents) == 4 ? GL_RGBA : (GLenum)-1;
                unsigned int dataType =
                    (bitspersample == 8) ? GL_UNSIGNED_BYTE :
                    (bitspersample == 16) ? GL_UNSIGNED_SHORT :
                    (bitspersample == 32) ? GL_FLOAT : (GLenum)-1;
                unsigned int internalFormat = computeInternalFormat(pixelFormat, dataType);

                if (internalFormat <= 0)
                {
                    OSG_WARN << "[ReaderWriterTiff] Unsupported image format" << std::endl;
                    delete[] buffer; continue;
                }

                image = new osg::Image;
                image->setImage(w, h, d, internalFormat, pixelFormat, dataType,
                                buffer, osg::Image::USE_NEW_DELETE);
                if (isTiling) image->flipVertical();  // FIXME: oriention?
            }

            // GeoTIFF tags first, then the world file fallback, then the sibling .prj
            osgVerse::GeoRasterInfo info = geo::geoTiffInfo(in);
            if (!info.valid && !sourcePath.empty())
            {
                std::string worldFile = osgVerse::findWorldFile(sourcePath);
                if (!worldFile.empty() && osgVerse::readWorldFile(worldFile, info.transform))
                {
                    info.valid = true; info.pixelIsPoint = false;
                }
            }
            if (info.crs.empty() && !sourcePath.empty())
                info.crs = osgVerse::readPrjFile(sourcePath);
            osgVerse::applyGeoRasterInfo(info, *image, w, h);
            seq->addImage(image.get());
        } while (TIFFReadDirectory(in));
    }
    TIFFClose(in);
    return seq.release();
}

#undef CVT
#undef PACK

class ReaderWriterTiff : public osgDB::ReaderWriter
{
public:
    ReaderWriterTiff()
    {
        supportsExtension("verse_tiff", "osgVerse pseudo-loader");
        supportsExtension("tiff", "Tiff image format");
        supportsExtension("tif", "Tiff image format");
    }

    virtual const char* className() const
    {
        return "[osgVerse] Tiff format reader with 2D/3D image and GeoTIFF georeferencing support";
    }

    virtual ReadResult readImage(const std::string& path, const Options* options) const
    {
        std::string ext; std::string fileName = getRealFileName(path, ext);
        if (fileName.empty()) return ReadResult::FILE_NOT_HANDLED;
        std::ifstream in(fileName.c_str(), std::ios::in | std::ios::binary);
        if (!in) return ReadResult::FILE_NOT_FOUND;

        // GeoTIFF fallbacks (world file, .prj) are siblings of the real file: pass the
        // directory and file name to the stream reader like osgdb_image does
        osg::ref_ptr<Options> lOptions = options ?
            static_cast<Options*>(options->clone(osg::CopyOp::SHALLOW_COPY)) : new Options;
        lOptions->getDatabasePathList().push_front(osgDB::getFilePath(fileName));
        lOptions->setPluginStringData("STREAM_FILENAME", osgDB::getSimpleFileName(fileName));
        ReadResult rr = readImage(in, lOptions.get());
        lOptions->getDatabasePathList().pop_front();
        return rr;
    }

    virtual ReadResult readImage(std::istream& fin, const Options* options) const
    {
        osg::ref_ptr<osg::ImageSequence> seq = tiffLoad(fin, options);
        if (!seq) return ReadResult::FILE_NOT_FOUND;

#if OSG_MIN_VERSION_REQUIRED(3, 2, 0)
        osg::ImageSequence::ImageDataList images = seq->getImageDataList();
        return images.empty() ? NULL : ((images.size() == 1) ?
                                        images[0]._image.get() : static_cast<osg::Image*>(seq.get()));
#else
        std::vector<osg::ref_ptr<osg::Image>> images = seq->getImages();
        return images.empty() ? NULL : ((images.size() == 1) ?
                                        images[0].get() : static_cast<osg::Image*>(seq.get()));
#endif
    }

    virtual WriteResult writeImage(const osg::Image& image, const std::string& path,
                                   const Options* options) const
    {
        std::string ext; std::string fileName = getRealFileName(path, ext);
        std::ofstream out(fileName, std::ios::out | std::ios::binary);
        // TODO
        return WriteResult::NOT_IMPLEMENTED;
    }

protected:
    std::string getRealFileName(const std::string& path, std::string& ext) const
    {
        std::string fileName(path); ext = osgDB::getLowerCaseFileExtension(path);
        if (!acceptsExtension(ext)) return "";

        bool usePseudo = (ext == "verse_tiff");
        if (usePseudo)
        {
            fileName = osgDB::getNameLessExtension(path);
            ext = osgDB::getLowerCaseFileExtension(fileName);
        }
        return fileName;
    }
};

// Now register with Registry to instantiate the above reader/writer.
REGISTER_OSGPLUGIN(verse_tiff, ReaderWriterTiff)
