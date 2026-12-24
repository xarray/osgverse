/* raster_test.cpp -- headless regression tests for the raster plugins:
     --mode raster   : plugins/osgdb_raster (SRTM .hgt, ESRI .hdr BIL/BIP/BSQ/FLT,
                       Esri ASCII grid .asc, XYZ grids) including georeferencing user values
     --mode geotiff  : plugins/osgdb_tiff GeoTIFF tag parsing (GeoKeyDirectory, tiepoint +
                       pixel scale, ModelTransformation, PixelIsPoint), world file + .prj
                       fallback and precedence (needs libtiff: skipped when not built)
   Fixtures are small synthetic files written into the test output directory. No GL context. */
#include <osg/Image>
#include <osg/ValueObject>
#include <osgDB/Options>
#include <osgDB/ReadFile>
#include <osgDB/Registry>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include <pipeline/Utilities.h>
#include <readerwriter/GeoRaster.h>
#include <readerwriter/Utilities.h>

using namespace osgVerse;

static bool nearD(double a, double b, double eps = 1e-6)
{ return std::fabs(a - b) <= eps; }

static bool nearVec(const double* a, const double* b, int count, double eps = 1e-6)
{
    for (int i = 0; i < count; ++i)
        if (!nearD(a[i], b[i], eps)) return false;
    return true;
}

static bool nearList(const double* actual, std::initializer_list<double> expected,
                     double eps = 1e-6)
{
    int index = 0;
    for (double value : expected)
    {
        if (!nearD(actual[index], value, eps)) return false;
        ++index;
    }
    return true;
}

static bool writeText(const std::string& file, const std::string& text)
{
    std::ofstream out(file.c_str(), std::ios::out | std::ios::binary);
    if (!out.good()) return false;
    out.write(text.data(), (std::streamsize)text.size());
    return out.good();
}

static bool writeBytes(const std::string& file, const std::vector<unsigned char>& data)
{
    std::ofstream out(file.c_str(), std::ios::out | std::ios::binary);
    if (!out.good()) return false;
    out.write((const char*)&data[0], (std::streamsize)data.size());
    return out.good();
}

static bool readExtent(const osg::Image* image, double extent[4])
{
    std::string text;
    if (!image || !image->getUserValue("GeoExtent", text)) return false;
    std::replace(text.begin(), text.end(), ',', ' ');
    std::istringstream iss(text);
    for (int i = 0; i < 4; ++i)
        if (!(iss >> extent[i])) return false;
    return true;
}

static bool readTransform(const osg::Image* image, double transform[6])
{
    std::string text;
    if (!image || !image->getUserValue("GeoTransform", text)) return false;
    GeoTransform value;
    if (!value.fromString(text)) return false;
    value.toArray(transform);
    return true;
}

static bool readStringValue(const osg::Image* image, const char* key, std::string& value)
{ return image && image->getUserValue(key, value); }

// ------------------------------------------------------------------ pixel helpers (bottom-up rows)
static bool checkFloatGray(const osg::Image* image, int width, int height,
                           const std::vector<float>& expectedTopDown, float eps = 1e-3f)
{
    if (!image || image->s() != width || image->t() != height) return false;
    if (image->getPixelFormat() != GL_RED || image->getDataType() != GL_FLOAT) return false;
    const float* data = (const float*)image->data();
    for (int row = 0; row < height; ++row)
    {
        const float* src = data + (height - 1 - row) * width;
        for (int col = 0; col < width; ++col)
            if (std::fabs(src[col] - expectedTopDown[(size_t)row * width + col]) > eps) return false;
    }
    return true;
}

static bool checkByteGray(const osg::Image* image, int width, int height,
                          const std::vector<unsigned char>& expectedTopDown)
{
    if (!image || image->s() != width || image->t() != height) return false;
    if (image->getPixelFormat() != GL_RED || image->getDataType() != GL_UNSIGNED_BYTE) return false;
    for (int row = 0; row < height; ++row)
    {
        const unsigned char* src = image->data(0, height - 1 - row);
        for (int col = 0; col < width; ++col)
            if (src[col] != expectedTopDown[(size_t)row * width + col]) return false;
    }
    return true;
}

static bool checkRgbBytes(const osg::Image* image, int channels, int width, int height,
                          const std::vector<unsigned char>& expectedTopDown)
{
    if (!image || image->s() != width || image->t() != height) return false;
    if (image->getDataType() != GL_UNSIGNED_BYTE) return false;
    GLenum format = (channels == 3) ? GL_RGB : GL_RGBA;
    if (image->getPixelFormat() != format) return false;
    for (int row = 0; row < height; ++row)
    {
        const unsigned char* src = image->data(0, height - 1 - row);
        for (int i = 0; i < width * channels; ++i)
            if (src[i] != expectedTopDown[(size_t)row * width * channels + i]) return false;
    }
    return true;
}

// ------------------------------------------------------------------ minimal GeoTIFF writer (test fixture)
struct TinyTiffEntry
{
    uint16_t tag, type; uint32_t count;
    std::vector<unsigned char> data;
};

static void appendU16(std::vector<unsigned char>& out, uint32_t value)
{
    out.push_back((unsigned char)(value & 0xFF));
    out.push_back((unsigned char)((value >> 8) & 0xFF));
}

static void appendU32(std::vector<unsigned char>& out, uint32_t value)
{
    for (int i = 0; i < 4; ++i) out.push_back((unsigned char)((value >> (8 * i)) & 0xFF));
}

static TinyTiffEntry makeLongEntry(uint16_t tag, const std::vector<uint32_t>& values)
{
    TinyTiffEntry e; e.tag = tag; e.type = 4; e.count = (uint32_t)values.size();
    for (size_t i = 0; i < values.size(); ++i) appendU32(e.data, values[i]);
    return e;
}

static TinyTiffEntry makeShortEntry(uint16_t tag, const std::vector<uint16_t>& values)
{
    TinyTiffEntry e; e.tag = tag; e.type = 3; e.count = (uint32_t)values.size();
    for (size_t i = 0; i < values.size(); ++i) appendU16(e.data, values[i]);
    return e;
}

static TinyTiffEntry makeDoubleEntry(uint16_t tag, const std::vector<double>& values)
{
    TinyTiffEntry e; e.tag = tag; e.type = 12; e.count = (uint32_t)values.size();
    for (size_t i = 0; i < values.size(); ++i)
    {
        const unsigned char* p = (const unsigned char*)&values[i];
        e.data.insert(e.data.end(), p, p + sizeof(double));
    }
    return e;
}

static TinyTiffEntry makeAsciiEntry(uint16_t tag, const std::string& text)
{
    TinyTiffEntry e; e.tag = tag; e.type = 2; e.count = (uint32_t)text.size() + 1;
    e.data.assign(text.begin(), text.end()); e.data.push_back(0);
    return e;
}

static bool writeTinyTiff(const std::string& file, int width, int height,
                          const std::vector<unsigned char>& pixels,
                          const std::vector<TinyTiffEntry>& extraEntries)
{
    std::vector<TinyTiffEntry> entries;
    entries.push_back(makeLongEntry(256, std::vector<uint32_t>(1, (uint32_t)width)));
    entries.push_back(makeLongEntry(257, std::vector<uint32_t>(1, (uint32_t)height)));
    entries.push_back(makeShortEntry(258, std::vector<uint16_t>(1, 8)));
    entries.push_back(makeShortEntry(259, std::vector<uint16_t>(1, 1)));
    entries.push_back(makeShortEntry(262, std::vector<uint16_t>(1, 1)));
    entries.push_back(makeLongEntry(273, std::vector<uint32_t>(1, 0)));  // StripOffsets
    entries.push_back(makeShortEntry(277, std::vector<uint16_t>(1, 1)));
    entries.push_back(makeLongEntry(278, std::vector<uint32_t>(1, (uint32_t)height)));
    entries.push_back(makeLongEntry(279, std::vector<uint32_t>(1, (uint32_t)pixels.size())));
    entries.push_back(makeShortEntry(284, std::vector<uint16_t>(1, 1)));
    entries.insert(entries.end(), extraEntries.begin(), extraEntries.end());
    std::sort(entries.begin(), entries.end(),
              [](const TinyTiffEntry& a, const TinyTiffEntry& b) { return a.tag < b.tag; });

    const uint32_t ifdOffset = 8;
    const uint32_t ifdSize = 2 + (uint32_t)entries.size() * 12 + 4;
    uint32_t externalOffset = ifdOffset + ifdSize;
    if (externalOffset % 4) externalOffset += 4 - externalOffset % 4;
    std::vector<uint32_t> offsets(entries.size(), 0);
    for (size_t i = 0; i < entries.size(); ++i)
    {
        if (entries[i].data.size() > 4)
        {
            offsets[i] = externalOffset;
            externalOffset += (uint32_t)entries[i].data.size();
            if (externalOffset % 4) externalOffset += 4 - externalOffset % 4;
        }
    }
    const uint32_t pixelOffset = externalOffset;
    for (size_t i = 0; i < entries.size(); ++i)
    {
        if (entries[i].tag == 273)
        {
            entries[i].data.clear();
            appendU32(entries[i].data, pixelOffset);
        }
    }

    std::vector<unsigned char> out;
    out.reserve((size_t)pixelOffset + pixels.size());
    out.push_back('I'); out.push_back('I');
    appendU16(out, 42); appendU32(out, ifdOffset);
    appendU16(out, (uint32_t)entries.size());
    for (size_t i = 0; i < entries.size(); ++i)
    {
        appendU16(out, entries[i].tag); appendU16(out, entries[i].type);
        appendU32(out, entries[i].count);
        if (entries[i].data.size() <= 4)
        {
            for (size_t b = 0; b < 4; ++b)
                out.push_back(b < entries[i].data.size() ? entries[i].data[b] : 0);
        }
        else
            appendU32(out, offsets[i]);
    }
    appendU32(out, 0);  // next IFD
    for (size_t i = 0; i < entries.size(); ++i)
    {
        if (entries[i].data.size() > 4)
        {
            if (out.size() < offsets[i]) out.resize(offsets[i], 0);
            out.insert(out.end(), entries[i].data.begin(), entries[i].data.end());
        }
    }
    if (out.size() < pixelOffset) out.resize(pixelOffset, 0);
    out.insert(out.end(), pixels.begin(), pixels.end());
    return writeBytes(file, out);
}

static std::vector<unsigned char> grayPattern(int width, int height)
{
    std::vector<unsigned char> pixels((size_t)width * height);
    for (int row = 0; row < height; ++row)
        for (int col = 0; col < width; ++col)
            pixels[(size_t)row * width + col] = (unsigned char)(10 + row * 20 + col);
    return pixels;
}

static bool checkGrayPattern(const osg::Image* image, int width, int height)
{
    if (!image || image->s() != width || image->t() != height) return false;
    if (image->getPixelFormat() != GL_LUMINANCE || image->getDataType() != GL_UNSIGNED_BYTE)
        return false;
    for (int row = 0; row < height; ++row)
    {
        const unsigned char* src = image->data(0, height - 1 - row);
        for (int col = 0; col < width; ++col)
            if (src[col] != (unsigned char)(10 + row * 20 + col)) return false;
    }
    return true;
}

static std::vector<TinyTiffEntry> makeGeographicEntries(uint16_t rasterType)
{
    std::string citation = "WGS 84|";
    std::vector<uint16_t> keys = {
        1, 1, 0, 4,
        1024, 0, 1, 2,                                   // GTModelType = geographic
        1025, 0, 1, rasterType,                          // GTRasterType
        2048, 0, 1, 4326,                                // GeographicType = EPSG:4326
        1026, 34737, (uint16_t)citation.size(), 0        // GTCitation
    };
    std::vector<TinyTiffEntry> entries;
    entries.push_back(makeDoubleEntry(33550, std::vector<double> { 0.5, 0.5, 0.0 }));
    entries.push_back(makeDoubleEntry(33922, std::vector<double>
        { 0.0, 0.0, 0.0, 100.0, 200.0, 0.0 }));
    entries.push_back(makeShortEntry(34735, keys));
    entries.push_back(makeAsciiEntry(34737, citation));
    entries.push_back(makeAsciiEntry(42113, "-9999"));
    return entries;
}

static std::vector<TinyTiffEntry> makeRotatedEntries()
{
    std::string citation = "UTM 50N|";
    std::vector<uint16_t> keys = {
        1, 1, 0, 4,
        1024, 0, 1, 1,                                   // GTModelType = projected
        1025, 0, 1, 1,                                   // GTRasterType = PixelIsArea
        3072, 0, 1, 32650,                               // ProjectedCSType = EPSG:32650
        1026, 34737, (uint16_t)citation.size(), 0
    };
    std::vector<double> matrix = {
        2.0, 0.5, 0.0, 100.0,
        1.0, -3.0, 0.0, 200.0,
        0.0, 0.0, 1.0, 0.0,
        0.0, 0.0, 0.0, 1.0
    };
    std::vector<TinyTiffEntry> entries;
    entries.push_back(makeDoubleEntry(34264, matrix));
    entries.push_back(makeShortEntry(34735, keys));
    entries.push_back(makeAsciiEntry(34737, citation));
    return entries;
}

static void testGeoTiff(Test::Context& ctx)
{
    const std::string wgs84 =
        "GEOGCS[\"WGS 84\",DATUM[\"WGS_1984\",SPHEROID[\"WGS 84\",6378137,298.257223563]],"
        "PRIMEM[\"Greenwich\",0],UNIT[\"degree\",0.0174532925199433]]";
    const int width = 4, height = 3;
    const std::vector<unsigned char> pixels = grayPattern(width, height);

    {   // 1) internal tags: tiepoint + pixel scale, PixelIsPoint, NoData, EPSG:4326
        std::string file = ctx.output("pixelispoint.tif");
        ctx.check(writeTinyTiff(file, width, height, pixels, makeGeographicEntries(2)),
                  "geotiff: pixelispoint.tif fixture written");
        osg::ref_ptr<osg::Image> image =
            osgDB::readImageFile(file + ".verse_tiff");
        ctx.check(image.valid(), "geotiff: PixelIsPoint file loads");
        ctx.check(checkGrayPattern(image.get(), width, height),
                  "geotiff: pixels are decoded bottom-up in OSG image order");
        double transform[6] = { 0, 0, 0, 0, 0, 0 };
        ctx.check(readTransform(image.get(), transform) &&
                  nearList(transform, { 99.75, 0.5, 0, 200.25, 0, -0.5 }),
                  "geotiff: PixelIsPoint shift moves the cell center origin to the corner");
        double extent[4] = { 0, 0, 0, 0 };
        ctx.check(readExtent(image.get(), extent) &&
                  nearList(extent, { 99.75, 198.75, 101.75, 200.25 }),
                  "geotiff: GeoExtent covers the raster corners");
        std::string text;
        ctx.check(readStringValue(image.get(), "CRS", text) && text == "EPSG:4326",
                  "geotiff: GeographicType gives EPSG:4326");
        ctx.check(readStringValue(image.get(), "NoData", text) && text == "-9999",
                  "geotiff: GDAL_NODATA tag is exported");
        int pointFlag = -1;
        ctx.check(image->getUserValue("GeoPixelIsPoint", pointFlag) && pointFlag == 1,
                  "geotiff: GeoPixelIsPoint marker is set");
    }

    {   // 2) ModelTransformation (rotated affine) + projected CRS citation
        std::string file = ctx.output("rotated.tif");
        ctx.check(writeTinyTiff(file, width, height, pixels, makeRotatedEntries()),
                  "geotiff: rotated.tif fixture written");
        osg::ref_ptr<osg::Image> image =
            osgDB::readImageFile(file + ".verse_tiff");
        double transform[6] = { 0, 0, 0, 0, 0, 0 };
        ctx.check(image.valid() && readTransform(image.get(), transform) &&
                  nearList(transform, { 100, 2, 0.5, 200, 1.0, -3.0 }),
                  "geotiff: ModelTransformation coefficients match GDAL");
        double extent[4] = { 0, 0, 0, 0 };
        ctx.check(readExtent(image.get(), extent) &&
                  nearList(extent, { 100, 191, 109.5, 204 }),
                  "geotiff: rotated GeoExtent covers all four corners");
        std::string text;
        ctx.check(readStringValue(image.get(), "CRS", text) && text == "EPSG:32650",
                  "geotiff: ProjectedCSType gives EPSG:32650");
        ctx.check(!image->getUserValue("NoData", text), "geotiff: NoData is absent without tag");
    }

    {   // 3) world file + .prj fallback when no georeferencing tags exist
        std::string file = ctx.output("worldfile.tif");
        ctx.check(writeTinyTiff(file, width, height, pixels, std::vector<TinyTiffEntry>()),
                  "geotiff: worldfile.tif fixture written");
        ctx.check(writeText(ctx.output("worldfile.tfw"),
                            "2.0\n0.0\n0.0\n-2.0\n101.0\n200.0\n"),
                  "geotiff: worldfile.tfw fixture written");
        ctx.check(writeText(ctx.output("worldfile.prj"), wgs84),
                  "geotiff: worldfile.prj fixture written");
        osg::ref_ptr<osg::Image> image =
            osgDB::readImageFile(file + ".verse_tiff");
        double transform[6] = { 0, 0, 0, 0, 0, 0 };
        ctx.check(image.valid() && readTransform(image.get(), transform) &&
                  nearList(transform, { 100, 2, 0, 201, 0, -2 }),
                  "geotiff: world file shift moves the cell center to the corner");
        std::string text;
        ctx.check(readStringValue(image.get(), "CRS", text) && text == "EPSG:4326",
                  "geotiff: .prj WKT is recognized as EPSG:4326");
        int pointFlag = -1;
        ctx.check(image->getUserValue("GeoPixelIsPoint", pointFlag) && pointFlag == 0,
                  "geotiff: world file fallback is corner based");
    }

    {   // 4) internal GeoTags win over a conflicting world file
        std::string file = ctx.output("both.tif");
        ctx.check(writeTinyTiff(file, width, height, pixels, makeGeographicEntries(1)),
                  "geotiff: both.tif fixture written");
        ctx.check(writeText(ctx.output("both.tfw"),
                            "9.0\n0.0\n0.0\n-9.0\n999.0\n999.0\n"),
                  "geotiff: conflicting both.tfw fixture written");
        osg::ref_ptr<osg::Image> image =
            osgDB::readImageFile(file + ".verse_tiff");
        double transform[6] = { 0, 0, 0, 0, 0, 0 };
        ctx.check(image.valid() && readTransform(image.get(), transform) &&
                  nearList(transform, { 100, 0.5, 0, 200, 0, -0.5 }),
                  "geotiff: internal tags take precedence over the world file");
        double extent[4] = { 0, 0, 0, 0 };
        ctx.check(readExtent(image.get(), extent) &&
                  nearList(extent, { 100, 198.5, 102, 200 }),
                  "geotiff: PixelIsArea extent matches the tag transform");
        std::string text;
        ctx.check(readStringValue(image.get(), "NoData", text) && text == "-9999",
                  "geotiff: NoData is exported with PixelIsArea");
    }
}

// ------------------------------------------------------------------ osgdb_raster fixtures
static void appendInt16LE(std::vector<unsigned char>& out, int value)
{
    uint16_t v = (uint16_t)(int16_t)value;
    out.push_back((unsigned char)(v & 0xFF)); out.push_back((unsigned char)(v >> 8));
}

static void testEsriBil(Test::Context& ctx)
{
    std::string bil = ctx.output("terrain.bil");
    std::string hdrText =
        "ncols 4\nnrows 3\nnbands 1\nnbits 16\npixeltype S\nbyteorder L\nlayout BIL\n"
        "skipbytes 0\nulxmap 100.5\nulymap 50.5\nxdim 2\nydim 2\nnodata_value -9999\n";
    ctx.check(writeText(ctx.output("terrain.hdr"), hdrText), "bil: terrain.hdr fixture written");
    std::vector<unsigned char> data;
    const int values[12] = { 1, 2, 3, 4, 5, -9999, 7, 8, 9, 10, 11, 12 };
    for (int i = 0; i < 12; ++i) appendInt16LE(data, values[i]);
    ctx.check(writeBytes(bil, data), "bil: terrain.bil fixture written");
    ctx.check(writeText(ctx.output("terrain.prj"),
        "GEOGCS[\"WGS 84\",DATUM[\"WGS_1984\",SPHEROID[\"WGS 84\",6378137,298.257223563]],"
        "PRIMEM[\"Greenwich\",0],UNIT[\"degree\",0.0174532925199433]]"),
        "bil: terrain.prj fixture written");

    osg::ref_ptr<osg::Image> image = osgDB::readImageFile(bil);  // alias verse_raster
    ctx.check(image.valid(), "bil: terrain.bil loads through the extension alias");
    std::vector<float> expected(values, values + 12);
    ctx.check(checkFloatGray(image.get(), 4, 3, expected),
              "bil: int16 samples become float32 elevation values");
    double transform[6] = { 0, 0, 0, 0, 0, 0 };
    ctx.check(readTransform(image.get(), transform) &&
              nearList(transform, { 99.5, 2, 0, 51.5, 0, -2 }),
              "bil: ulxmap/ulymap cell centers produce the corner transform");
    double extent[4] = { 0, 0, 0, 0 };
    ctx.check(readExtent(image.get(), extent) &&
              nearList(extent, { 99.5, 45.5, 107.5, 51.5 }),
              "bil: GeoExtent covers the raster corners");
    std::string text;
    ctx.check(readStringValue(image.get(), "CRS", text) && text == "EPSG:4326",
              "bil: sibling .prj is exported as CRS");
    ctx.check(readStringValue(image.get(), "NoData", text) && text == "-9999",
              "bil: nodata_value is exported as NoData");

    GeoRasterInfo info;
    double infoTransform[6] = { 0, 0, 0, 0, 0, 0 };
    bool hasInfo = readGeoRasterInfo(*image, info);
    info.transform.toArray(infoTransform);
    ctx.check(hasInfo && info.valid &&
              nearList(infoTransform, { 99.5, 2, 0, 51.5, 0, -2 }) &&
              info.crs == "EPSG:4326" && info.hasNoData && nearD(info.noData, -9999.0),
              "bil: GeoRasterInfo round-trips through the shared helper");
}

static void testEsriBip(Test::Context& ctx)
{
    std::string bip = ctx.output("ortho.bip");
    std::string hdrText =
        "ncols 2\nnrows 2\nnbands 3\nnbits 8\npixeltype U\nbyteorder L\nlayout BIP\n";
    ctx.check(writeText(ctx.output("ortho.hdr"), hdrText), "bip: ortho.hdr fixture written");
    const unsigned char rgb[12] = { 10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 110, 120 };
    std::vector<unsigned char> data(rgb, rgb + 12);
    ctx.check(writeBytes(bip, data), "bip: ortho.bip fixture written");

    osg::ref_ptr<osg::Image> image = osgDB::readImageFile(bip);
    ctx.check(image.valid(), "bip: ortho.bip loads through the extension alias");
    std::vector<unsigned char> expected(rgb, rgb + 12);
    ctx.check(checkRgbBytes(image.get(), 3, 2, 2, expected),
              "bip: three bands become an RGB byte image");
    std::string unusedText;
    ctx.check(!image->getUserValue("GeoTransform", unusedText),
              "bip: no georeferencing user values without header or world file");

    osg::ref_ptr<osgDB::Options> band3 = new osgDB::Options("Bands=3");
    osg::ref_ptr<osg::Image> single = osgDB::readImageFile(bip, band3.get());
    std::vector<unsigned char> expectedBand3 = { 30, 60, 90, 120 };
    ctx.check(checkByteGray(single.get(), 2, 2, expectedBand3),
              "bip: Bands=3 selects one 8-bit band as GL_RED");

    osg::ref_ptr<osgDB::Options> swizzle = new osgDB::Options("Bands=3,2,1");
    osg::ref_ptr<osg::Image> swapped = osgDB::readImageFile(bip, swizzle.get());
    std::vector<unsigned char> expectedSwap = { 30, 20, 10, 60, 50, 40, 90, 80, 70, 120, 110, 100 };
    ctx.check(checkRgbBytes(swapped.get(), 3, 2, 2, expectedSwap),
              "bip: Bands=3,2,1 reorders the output channels");
}

static void testEsriPalette(Test::Context& ctx)
{
    std::string bil = ctx.output("pal.bil");
    std::string hdrText =
        "ncols 2\nnrows 2\nnbands 1\nnbits 8\npixeltype U\nbyteorder L\nlayout BIP\n"
        "nodata_value 255\n";
    ctx.check(writeText(ctx.output("pal.hdr"), hdrText), "palette: pal.hdr fixture written");
    const unsigned char indices[4] = { 0, 1, 1, 255 };
    std::vector<unsigned char> data(indices, indices + 4);
    ctx.check(writeBytes(bil, data), "palette: pal.bil fixture written");
    ctx.check(writeText(ctx.output("pal.clr"), "0 255 0 0\n1 0 255 0\n"),
              "palette: pal.clr fixture written");

    osg::ref_ptr<osg::Image> image = osgDB::readImageFile(bil);
    std::vector<unsigned char> expected = {
        255, 0, 0, 255,   0, 255, 0, 255,
        0, 255, 0, 255,   0, 0, 0, 0
    };
    ctx.check(checkRgbBytes(image.get(), 4, 2, 2, expected),
              "palette: .clr maps indexes to RGBA with transparent NoData");
}

static void testHgt(Test::Context& ctx)
{
    const int width = 1201, height = 1201;
    std::string file = ctx.output("N47E016.hgt");
    std::vector<unsigned char> data((size_t)width * height * 2, 0);
    // big-endian int16 samples: top-left = 100, bottom-right = 200
    data[0] = 0; data[1] = 100;
    size_t last = ((size_t)(height - 1) * width + (width - 1)) * 2;
    data[last] = 0; data[last + 1] = 200;
    ctx.check(writeBytes(file, data), "hgt: N47E016.hgt fixture written");

    osg::ref_ptr<osg::Image> image = osgDB::readImageFile(file);
    ctx.check(image.valid() && image->s() == width && image->t() == height,
              "hgt: tile size follows the file size (1201 x 1201)");
    if (image.valid())
    {
        ctx.check(image->getPixelFormat() == GL_RED && image->getDataType() == GL_FLOAT,
                  "hgt: samples are converted to float32 elevation");
        const float* samples = (const float*)image->data();
        ctx.check(image->t() == height && nearD(samples[0 * width + 0], 0.0),
                  "hgt: conventional first bottom row reads as 0");
        ctx.check(nearD(samples[(height - 1) * width + 0], 100.0),
                  "hgt: top-left big-endian sample decodes to 100");
        ctx.check(nearD(samples[0 * width + width - 1], 200.0),
                  "hgt: bottom-right sample decodes to 200");
    }
    double transform[6] = { 0, 0, 0, 0, 0, 0 };
    ctx.check(readTransform(image.get(), transform) &&
              nearList(transform, { 16.0 - 0.5 / 1200, 1.0 / 1200, 0,
                                    48.0 + 0.5 / 1200, 0, -1.0 / 1200 }, 1e-9),
              "hgt: half-cell origin and arc-second spacing match the SRTM rule");
    std::string text;
    ctx.check(readStringValue(image.get(), "CRS", text) && text == "EPSG:4326",
              "hgt: tile CRS is EPSG:4326");
    ctx.check(readStringValue(image.get(), "NoData", text) && text == "-32768",
              "hgt: NoData is -32768");
}

static void testAsciiGrid(Test::Context& ctx)
{
    std::string file = ctx.output("dem.asc");
    std::string text =
        "ncols 3\nnrows 2\nxllcorner 100.0\nyllcorner 30.0\ncellsize 0.5\n"
        "NODATA_value -9999\n"
        "1.5 2.5 3.5\n"
        "4.5 -9999 6.5\n";
    ctx.check(writeText(file, text), "asc: dem.asc fixture written");

    osg::ref_ptr<osg::Image> image = osgDB::readImageFile(file + ".verse_raster");
    ctx.check(image.valid(), "asc: dem.asc loads through the pseudo extension");
    std::vector<float> expected = { 1.5f, 2.5f, 3.5f, 4.5f, -9999.0f, 6.5f };
    ctx.check(checkFloatGray(image.get(), 3, 2, expected),
              "asc: decimal values become float32 in top-down row order");
    double transform[6] = { 0, 0, 0, 0, 0, 0 };
    ctx.check(readTransform(image.get(), transform) &&
              nearList(transform, { 100.0, 0.5, 0, 31.0, 0, -0.5 }),
              "asc: xllcorner/yllcorner/cellsize define the transform");
    double extent[4] = { 0, 0, 0, 0 };
    ctx.check(readExtent(image.get(), extent) &&
              nearList(extent, { 100.0, 30.0, 101.5, 31.0 }),
              "asc: GeoExtent covers the grid");
    std::string stringValue;
    ctx.check(readStringValue(image.get(), "NoData", stringValue) && stringValue == "-9999",
              "asc: NODATA_value is exported");

    // Integer grid without decimal markers stays int32 internally and is promoted to float
    std::string intFile = ctx.output("int.asc");
    ctx.check(writeText(intFile,
        "ncols 2\nnrows 2\nxllcenter 10.5\nyllcenter 20.5\ndx 1.0\ndy 1.0\n"
        "1 2\n3 4\n"), "asc: int.asc fixture written");
    osg::ref_ptr<osg::Image> intImage = osgDB::readImageFile(intFile + ".verse_raster");
    std::vector<float> expectedInt = { 1.0f, 2.0f, 3.0f, 4.0f };
    ctx.check(checkFloatGray(intImage.get(), 2, 2, expectedInt),
              "asc: integer grid values are promoted to float32");
    double intTransform[6] = { 0, 0, 0, 0, 0, 0 };
    ctx.check(readTransform(intImage.get(), intTransform) &&
              nearList(intTransform, { 10.0, 1.0, 0, 22.0, 0, -1.0 }),
              "asc: xllcenter/yllcenter uses cell centers");
}

static void testXyz(Test::Context& ctx)
{
    std::string file = ctx.output("grid.xyz");
    ctx.check(writeText(file,
        "x y z\n"
        "100 30 1.5\n101 30 2.5\n102 30 3.5\n"
        "100 29 4.5\n101 29 5.5\n102 29 6.5\n"),
        "xyz: grid.xyz fixture written");
    osg::ref_ptr<osg::Image> image = osgDB::readImageFile(file + ".verse_raster");
    ctx.check(image.valid(), "xyz: grid.xyz loads through the pseudo extension");
    std::vector<float> expectedTop = { 1.5f, 2.5f, 3.5f, 4.5f, 5.5f, 6.5f };
    ctx.check(checkFloatGray(image.get(), 3, 2, expectedTop),
              "xyz: decimal values become float32 in top-down row order");
    double transform[6] = { 0, 0, 0, 0, 0, 0 };
    ctx.check(readTransform(image.get(), transform) &&
              nearList(transform, { 99.5, 1.0, 0, 30.5, 0, -1.0 }),
              "xyz: grid spacing and extent define the transform");
    std::string unusedText;
    ctx.check(!image->getUserValue("NoData", unusedText),
              "xyz: complete grid has no NoData");

    std::string missing = ctx.output("missing.xyz");
    ctx.check(writeText(missing,
        "100 30 300\n101 30 310\n102 30 320\n"
        "100 29 330\n102 29 350\n"),
        "xyz: missing.xyz fixture written");
    osg::ref_ptr<osg::Image> missingImage = osgDB::readImageFile(missing + ".verse_raster");
    std::vector<float> expectedMissing = { 300.0f, 310.0f, 320.0f, 330.0f, 0.0f, 350.0f };
    ctx.check(checkFloatGray(missingImage.get(), 3, 2, expectedMissing),
              "xyz: missing cells use NoData 0 (GDAL rule) and integer values promote to float");
    std::string noDataText;
    ctx.check(readStringValue(missingImage.get(), "NoData", noDataText) && noDataText == "0",
              "xyz: NoData 0 is exported for incomplete grids");
}

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments =
        osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    std::string mode = "all";
    arguments.read("--mode", mode);

    const bool doRaster = (mode == "all" || mode == "raster");
    const bool doGeoTiff = (mode == "all" || mode == "geotiff");
    Test::Context ctx(doGeoTiff && !doRaster ? "raster_geotiff" : "raster");
    ctx.parse(arguments);

    if (!doRaster && !doGeoTiff)
    {
        ctx.check(false, "unknown --mode (expected raster / geotiff / all)");
        return ctx.finish();
    }

    osgDB::Registry* registry = osgDB::Registry::instance();
    if (doGeoTiff && !registry->getReaderWriterForExtension("verse_tiff"))
        return ctx.skip("verse_tiff plugin is not built (libtiff missing)");
    if (doRaster && !registry->getReaderWriterForExtension("verse_raster"))
        return ctx.skip("verse_raster plugin is not built");

    if (doRaster)
    {
        testEsriBil(ctx);
        testEsriBip(ctx);
        testEsriPalette(ctx);
        testHgt(ctx);
        testAsciiGrid(ctx);
        testXyz(ctx);
    }
    if (doGeoTiff)
        testGeoTiff(ctx);

    std::cout << (ctx.failures() == 0 ? "All raster checks passed.\n"
                                      : "Some raster checks failed.\n");
    return ctx.finish();
}
