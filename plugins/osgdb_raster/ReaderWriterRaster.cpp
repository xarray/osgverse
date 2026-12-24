#include <osg/io_utils>
#include <osg/Image>
#include <osg/ValueObject>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/Options>
#include <osgDB/Registry>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "RasterData.h"

// Windows SDK <GL/gl.h> only declares OpenGL 1.1; define missing GL 3.x formats.
#ifndef GL_RGB32F
#   define GL_RGB32F 0x8815
#endif
#ifndef GL_RGBA32F
#   define GL_RGBA32F 0x8814
#endif

// Raster reader for elevation and imagery formats that are not covered by the other plugins:
//
//   .hgt          SRTM / NASADEM elevation tiles (name N47E016.hgt, big-endian, EPSG:4326)
//   .bil/.bip/.bsq/.flt  ESRI .hdr companions (BIL / BIP / BSQ, palette .clr, world file + .prj)
//   .asc          Esri ASCII grid (also usable with a pseudo extension: dem.asc.verse_raster)
//   .xyz          Regular grid XYZ text (also: grid.xyz.verse_raster)
//
// Usage:
//   osgviewer terrain.bil                        (alias registered by osgVerse::globalInitialize)
//   osgviewer N47E016.hgt
//   osgviewer dem.asc.verse_raster -O "Normalize=1"
//   osgviewer ortho.bip -O "Bands=3,2,1"
//
// The three formats marked with a pseudo extension use extensions already claimed by
// osgdb_points (.xyz) or by OSG's OpenFlight alias (.flt), so inside osgVerse they are
// reached through the pseudo extension; .asc / .xyz keep the osgdb_points alias intact.
//
// Output: a single osg::Image stored bottom-up (OSG origin) with georeferencing user values
// (see readerwriter/GeoRaster.h: GeoTransform, GeoExtent, CRS, NoData, GeoPixelIsPoint).
//   * single band float / integer -> GL_RED GL_FLOAT (GL_R32F), elevation values stay raw;
//     an 8-bit single band stays GL_RED GL_UNSIGNED_BYTE, a .clr palette becomes RGBA;
//   * 3/4 bands -> GL_RGB / GL_RGBA (GL_UNSIGNED_BYTE, GL_UNSIGNED_SHORT for 16-bit unsigned
//     data, otherwise GL_FLOAT); 2 bands -> GL_RG / GL_RG.
//
// Format semantics (SRTM tile layouts, ESRI .hdr keywords and type guessing, ASCII grid and
// XYZ grid rules) follow GDAL as implemented by RasterNet.Core (Apache-2.0).
namespace vs = verse_raster;

namespace
{
    struct RasterReadOptions
    {
        std::vector<int> bands;  // 0-based
        bool normalize;
        RasterReadOptions() : normalize(false) {}
    };

    std::string trimCopy(const std::string& s)
    {
        size_t b = s.find_first_not_of(" \t\r\n");
        if (b == std::string::npos) return std::string();
        size_t e = s.find_last_not_of(" \t\r\n");
        return s.substr(b, e - b + 1);
    }

    std::string lowerCopy(const std::string& s)
    {
        std::string r(s);
        std::transform(r.begin(), r.end(), r.begin(),
                       [](unsigned char c) { return (char)std::tolower(c); });
        return r;
    }

    bool parseBool(const std::string& text)
    {
        std::string t = lowerCopy(trimCopy(text));
        return t == "1" || t == "true" || t == "yes" || t == "on";
    }

    bool parseRasterOptions(const osgDB::Options* options, RasterReadOptions& opt, std::string& error)
    {
        opt = RasterReadOptions();
        if (!options) return true;
        opt.normalize = parseBool(options->getPluginStringData("Normalize"));

        std::string text = options->getPluginStringData("Bands");
        if (text.empty()) text = options->getPluginStringData("Band");
        if (text.empty()) return true;

        std::stringstream ss(text); std::string item;
        while (std::getline(ss, item, ','))
        {
            item = trimCopy(item);
            if (item.empty()) continue;
            int band = atoi(item.c_str());
            if (band < 1)
            { error = "Bands values are 1-based band indexes"; return false; }
            opt.bands.push_back(band - 1);
        }
        if (opt.bands.empty())
        { error = "Bands is empty"; return false; }
        if (opt.bands.size() > 4)
        { error = "at most 4 bands can be selected"; return false; }
        return true;
    }

    double clampValue(double v, double lo, double hi)
    { return (v < lo) ? lo : ((v > hi) ? hi : v); }

    osg::Image* finishImage(osg::Image* image, const vs::RasterData& data, const std::string& path)
    {
        image->setName(osgDB::getSimpleFileName(path));
        osgVerse::applyGeoRasterInfo(data.geo, *image, data.width, data.height);
        return image;
    }

    osg::Image* createPaletteImage(const vs::RasterData& data, int band, const std::string& path)
    {
        const int w = data.width, h = data.height;
        const int entries = (int)(data.palette.size() / 4);
        osg::ref_ptr<osg::Image> image = new osg::Image;
        image->allocateImage(w, h, 1, GL_RGBA, GL_UNSIGNED_BYTE);
        image->setInternalTextureFormat(GL_RGBA8);

        for (int row = 0; row < h; ++row)
        {
            unsigned char* dst = image->data(0, h - 1 - row);
            for (int col = 0; col < w; ++col)
            {
                double value = data.readSample(col, row, band);
                bool noData = data.geo.hasNoData && value == data.geo.noData;
                int index = (int)std::floor(value + 0.5);
                unsigned char* pixel = dst + col * 4;
                if (noData || index < 0 || index >= entries)
                { pixel[0] = pixel[1] = pixel[2] = pixel[3] = 0; }
                else
                    memcpy(pixel, &data.palette[(size_t)index * 4], 4);
            }
        }
        return finishImage(image.release(), data, path);
    }

    osg::Image* createNormalizedImage(const vs::RasterData& data, int band, const std::string& path)
    {
        const int w = data.width, h = data.height;
        double minValue = 0.0, maxValue = 0.0; bool hasValue = false;
        for (int row = 0; row < h; ++row)
        {
            for (int col = 0; col < w; ++col)
            {
                double v = data.readSample(col, row, band);
                if (!std::isfinite(v)) continue;
                if (data.geo.hasNoData && v == data.geo.noData) continue;
                if (!hasValue) { minValue = maxValue = v; hasValue = true; }
                else { minValue = std::min(minValue, v); maxValue = std::max(maxValue, v); }
            }
        }
        if (!hasValue) { minValue = 0.0; maxValue = 1.0; }
        if (maxValue <= minValue) maxValue = minValue + 1.0;

        osg::ref_ptr<osg::Image> image = new osg::Image;
        image->allocateImage(w, h, 1, GL_RED, GL_UNSIGNED_BYTE);
        image->setInternalTextureFormat(GL_R8);
        for (int row = 0; row < h; ++row)
        {
            unsigned char* dst = image->data(0, h - 1 - row);
            for (int col = 0; col < w; ++col)
            {
                double v = data.readSample(col, row, band);
                if (!std::isfinite(v) || (data.geo.hasNoData && v == data.geo.noData))
                { dst[col] = 0; continue; }
                double t = (v - minValue) / (maxValue - minValue);
                dst[col] = (unsigned char)clampValue(t * 255.0 + 0.5, 0.0, 255.0);
            }
        }
        return finishImage(image.release(), data, path);
    }

    osg::Image* createImageFromRaster(const vs::RasterData& data, const RasterReadOptions& opt,
                                      const std::string& path, std::string& error)
    {
        const int w = data.width, h = data.height;
        if (w <= 0 || h <= 0 || data.bands <= 0)
        { error = "empty raster"; return NULL; }

        std::vector<int> bands;
        if (!opt.bands.empty())
        {
            for (size_t i = 0; i < opt.bands.size(); ++i)
            {
                if (opt.bands[i] < 0 || opt.bands[i] >= data.bands)
                { error = "requested band is out of range"; return NULL; }
                bands.push_back(opt.bands[i]);
            }
        }
        else
        {
            int count = (data.bands > 4) ? 3 : data.bands;
            for (int i = 0; i < count; ++i) bands.push_back(i);
        }
        const int channels = (int)bands.size();

        const bool usePalette = !data.palette.empty() && channels == 1 && data.bands == 1 &&
                                vs::sampleSizeOf(data.type) <= 2;
        if (usePalette) return createPaletteImage(data, bands[0], path);
        if (opt.normalize && channels == 1)
            return createNormalizedImage(data, bands[0], path);

        osg::ref_ptr<osg::Image> image = new osg::Image;
        if (channels == 1)
        {
            // Single band: 8-bit stays byte, everything else becomes raw float (elevation)
            if (data.type == vs::SAMPLE_UINT8)
            {
                image->allocateImage(w, h, 1, GL_RED, GL_UNSIGNED_BYTE);
                image->setInternalTextureFormat(GL_R8);
                for (int row = 0; row < h; ++row)
                {
                    unsigned char* dst = image->data(0, h - 1 - row);
                    for (int col = 0; col < w; ++col)
                        dst[col] = (unsigned char)data.readSample(col, row, bands[0]);
                }
            }
            else
            {
                image->allocateImage(w, h, 1, GL_RED, GL_FLOAT);
                image->setInternalTextureFormat(GL_R32F);
                for (int row = 0; row < h; ++row)
                {
                    float* dst = (float*)image->data(0, h - 1 - row);
                    for (int col = 0; col < w; ++col)
                        dst[col] = (float)data.readSample(col, row, bands[0]);
                }
            }
            return finishImage(image.release(), data, path);
        }

        GLenum pixelFormat = (channels == 2) ? GL_RG : ((channels == 3) ? GL_RGB : GL_RGBA);
        bool allUint8 = (data.type == vs::SAMPLE_UINT8);
        bool allUint16 = (data.type == vs::SAMPLE_UINT16);
        GLenum dataType; GLint internalFormat;
        if (allUint8)
        {
            dataType = GL_UNSIGNED_BYTE;
            internalFormat = (channels == 2) ? GL_RG8 : ((channels == 3) ? GL_RGB8 : GL_RGBA8);
        }
        else if (allUint16)
        {
            dataType = GL_UNSIGNED_SHORT;
            internalFormat = (channels == 2) ? GL_RG16 : ((channels == 3) ? GL_RGB16 : GL_RGBA16);
        }
        else
        {
            dataType = GL_FLOAT;
            internalFormat = (channels == 2) ? GL_RG32F : ((channels == 3) ? GL_RGB32F : GL_RGBA32F);
        }

        image->allocateImage(w, h, 1, pixelFormat, dataType);
        image->setInternalTextureFormat(internalFormat);
        for (int row = 0; row < h; ++row)
        {
            unsigned char* dst = image->data(0, h - 1 - row);
            for (int col = 0; col < w; ++col)
            {
                for (int c = 0; c < channels; ++c)
                {
                    double value = data.readSample(col, row, bands[c]);
                    size_t offset = ((size_t)col * channels + c);
                    if (dataType == GL_UNSIGNED_BYTE)
                        dst[offset] = (unsigned char)clampValue(value + 0.5, 0.0, 255.0);
                    else if (dataType == GL_UNSIGNED_SHORT)
                    {
                        unsigned short v = (unsigned short)clampValue(value + 0.5, 0.0, 65535.0);
                        memcpy(dst + offset * 2, &v, 2);
                    }
                    else
                    {
                        float v = (float)value;
                        memcpy(dst + offset * 4, &v, 4);
                    }
                }
            }
        }
        return finishImage(image.release(), data, path);
    }
}

class ReaderWriterRaster : public osgDB::ReaderWriter
{
public:
    ReaderWriterRaster()
    {
        supportsExtension("verse_raster", "osgVerse pseudo-loader for raster data");
        supportsExtension("hgt", "SRTM / NASADEM elevation tile");
        supportsExtension("bil", "ESRI BIL raster with .hdr");
        supportsExtension("bip", "ESRI BIP raster with .hdr");
        supportsExtension("bsq", "ESRI BSQ raster with .hdr");
        supportsExtension("flt", "ESRI .flt float grid with .hdr");
        supportsExtension("asc", "Esri ASCII grid");
        supportsExtension("xyz", "Regular grid XYZ text");

        supportsOption("Bands", "Comma separated 1-based band list to output, e.g. 3,2,1 (default: all bands, or the first 3 when more than 4)");
        supportsOption("Band", "Single band alias of Bands");
        supportsOption("Normalize", "Single band only: scale min..max values to 8-bit 0..255 ignoring NoData: default 0");
    }

    virtual const char* className() const
    {
        return "[osgVerse] raster reader for SRTM .hgt, ESRI .hdr (BIL/BIP/BSQ/FLT), ASCII grid and XYZ";
    }

    virtual ReadResult readImage(const std::string& path, const Options* options) const
    {
        std::string ext; std::string fileName = getRealFileName(path, ext);
        if (fileName.empty()) return ReadResult::FILE_NOT_HANDLED;
        std::ifstream in(fileName.c_str(), std::ios::in | std::ios::binary);
        if (!in) return ReadResult::FILE_NOT_FOUND;

        // Sidecar files (.hdr, .prj, .clr, world file) are resolved from the real path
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
        (void)fin;  // all supported formats are reopened by path (sidecar files are needed)
        std::string sourcePath = osgVerse::getRasterSourcePath(options);
        if (sourcePath.empty())
        {
            OSG_WARN << "[ReaderWriterRaster] Raster formats require a file path" << std::endl;
            return ReadResult::FILE_NOT_HANDLED;
        }

        std::string extension = osgDB::getLowerCaseFileExtension(sourcePath);
        vs::RasterData data; std::string error;
        if (!vs::loadRasterFile(sourcePath, extension, data, error))
        {
            OSG_WARN << "[ReaderWriterRaster] Failed to load " << sourcePath << ": " << error << std::endl;
            return ReadResult::ERROR_IN_READING_FILE;
        }

        RasterReadOptions readOptions;
        if (!parseRasterOptions(options, readOptions, error))
        {
            OSG_WARN << "[ReaderWriterRaster] " << error << std::endl;
            return ReadResult::ERROR_IN_READING_FILE;
        }

        osg::ref_ptr<osg::Image> image = createImageFromRaster(data, readOptions, sourcePath, error);
        if (!image.valid())
        {
            OSG_WARN << "[ReaderWriterRaster] " << error << std::endl;
            return ReadResult::ERROR_IN_READING_FILE;
        }
        return ReadResult(image.get());
    }

protected:
    std::string getRealFileName(const std::string& path, std::string& ext) const
    {
        std::string fileName(path); ext = osgDB::getLowerCaseFileExtension(path);
        if (!acceptsExtension(ext)) return "";

        bool usePseudo = (ext == "verse_raster");
        if (usePseudo)
        {
            fileName = osgDB::getNameLessExtension(path);
            ext = osgDB::getLowerCaseFileExtension(fileName);
        }
        return fileName;
    }
};

REGISTER_OSGPLUGIN(verse_raster, ReaderWriterRaster)
