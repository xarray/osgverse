#include "RasterData.h"
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <ghc/filesystem.hpp>
#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace fs = ghc::filesystem;

// Format details (SRTM .hgt layout and NoData, ESRI .hdr keywords and type guessing,
// Esri ASCII grid and XYZ grid rules) follow GDAL's behavior as implemented by
// RasterNet.Core (https://github.com/jugstalt/RasterNet.Core, Apache-2.0).
namespace verse_raster
{
namespace
{
    bool hostIsLittleEndian()
    {
        const uint16_t v = 1;
        return *(const unsigned char*)&v == 1;
    }

    template<typename T> T swapBytes(T value)
    {
        unsigned char bytes[sizeof(T)];
        memcpy(bytes, &value, sizeof(T));
        std::reverse(bytes, bytes + sizeof(T));
        T result; memcpy(&result, bytes, sizeof(T));
        return result;
    }

    std::string lowerCopy(const std::string& s)
    {
        std::string r(s);
        std::transform(r.begin(), r.end(), r.begin(),
                       [](unsigned char c) { return (char)std::tolower(c); });
        return r;
    }

    bool isSpaceChar(char c)
    { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f'; }

    std::string trimCopy(const std::string& s)
    {
        size_t b = s.find_first_not_of(" \t\r\n");
        if (b == std::string::npos) return std::string();
        size_t e = s.find_last_not_of(" \t\r\n");
        return s.substr(b, e - b + 1);
    }

    // Parse a floating point token, accepting a decimal comma or thousands separators
    bool parseNumber(std::string text, double& value)
    {
        text = trimCopy(text);
        if (text.empty()) return false;
        size_t dot = text.find('.'), comma = text.find(',');
        if (comma != std::string::npos)
        {
            if (dot == std::string::npos)
            { std::replace(text.begin(), text.end(), ',', '.'); }
            else
                text.erase(std::remove(text.begin(), text.end(), ','), text.end());
        }
        char* end = NULL; value = strtod(text.c_str(), &end);
        return end != text.c_str() && *end == '\0';
    }

    template<typename T> T valueFromDouble(double v);

    template<> uint8_t valueFromDouble<uint8_t>(double v)
    { return (uint8_t)std::max(0.0, std::min(255.0, v + (v >= 0 ? 0.5 : -0.5))); }
    template<> int8_t valueFromDouble<int8_t>(double v)
    { return (int8_t)std::max(-128.0, std::min(127.0, v + (v >= 0 ? 0.5 : -0.5))); }
    template<> uint16_t valueFromDouble<uint16_t>(double v)
    { return (uint16_t)std::max(0.0, std::min(65535.0, v + (v >= 0 ? 0.5 : -0.5))); }
    template<> int16_t valueFromDouble<int16_t>(double v)
    { return (int16_t)std::max(-32768.0, std::min(32767.0, v + (v >= 0 ? 0.5 : -0.5))); }
    template<> uint32_t valueFromDouble<uint32_t>(double v)
    { return (uint32_t)std::max(0.0, std::min(4294967295.0, v + (v >= 0 ? 0.5 : -0.5))); }
    template<> int32_t valueFromDouble<int32_t>(double v)
    { return (int32_t)std::max(-2147483648.0, std::min(2147483647.0, v + (v >= 0 ? 0.5 : -0.5))); }
    template<> float valueFromDouble<float>(double v) { return (float)v; }
    template<> double valueFromDouble<double>(double v) { return v; }

    template<typename T>
    void storeValue(std::vector<unsigned char>& buffer, size_t offset, double value)
    {
        T v = valueFromDouble<T>(value);
        memcpy(&buffer[offset], &v, sizeof(T));
    }

    void storeSample(std::vector<unsigned char>& buffer, size_t offset, SampleType type, double value)
    {
        switch (type)
        {
        case SAMPLE_UINT8: storeValue<uint8_t>(buffer, offset, value); break;
        case SAMPLE_INT8: storeValue<int8_t>(buffer, offset, value); break;
        case SAMPLE_UINT16: storeValue<uint16_t>(buffer, offset, value); break;
        case SAMPLE_INT16: storeValue<int16_t>(buffer, offset, value); break;
        case SAMPLE_UINT32: storeValue<uint32_t>(buffer, offset, value); break;
        case SAMPLE_INT32: storeValue<int32_t>(buffer, offset, value); break;
        case SAMPLE_FLOAT32: storeValue<float>(buffer, offset, value); break;
        case SAMPLE_FLOAT64: storeValue<double>(buffer, offset, value); break;
        }
    }

    bool readWholeFile(const std::string& path, std::string& content, size_t maxBytes,
                       std::string& error)
    {
        std::error_code ec;
        uintmax_t size = fs::file_size(path, ec);
        if (ec) { error = "cannot stat file"; return false; }
        if (size > maxBytes) { error = "file is too large to load"; return false; }
        std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
        if (!in) { error = "cannot open file"; return false; }
        content.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        if (content.empty()) { error = "empty file"; return false; }
        return true;
    }

    // ------------------------------------------------------------------ SRTM .hgt
    struct HgtLayout { int width, height; SampleType type; };

    bool getHgtLayout(uintmax_t size, HgtLayout& layout)
    {
        struct Known { uintmax_t size; HgtLayout layout; };
        static const Known known[] =
        {
            { (uintmax_t)1201 * 1201 * 2, { 1201, 1201, SAMPLE_INT16 } },
            { (uintmax_t)1801 * 3601 * 2, { 1801, 3601, SAMPLE_INT16 } },
            { (uintmax_t)3601 * 3601,     { 3601, 3601, SAMPLE_UINT8 } },
            { (uintmax_t)3601 * 3601 * 2, { 3601, 3601, SAMPLE_INT16 } },
            { (uintmax_t)3601 * 3601 * 4, { 3601, 3601, SAMPLE_FLOAT32 } },
            { (uintmax_t)7201 * 7201 * 2, { 7201, 7201, SAMPLE_INT16 } },
        };
        for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); ++i)
        {
            if (known[i].size == size) { layout = known[i].layout; return true; }
        }
        return false;
    }

    int parseInt(const char* text) { return atoi(text); }

    // Tile name like N47E016 (or its NASADEM variants), same rule as GDAL's SRTMHGT driver
    bool parseHgtName(const std::string& baseName, int& latitude, int& longitude)
    {
        if (baseName.size() < 7) return false;
        const char* text = baseName.c_str();
        char ns = (char)std::toupper((unsigned char)text[0]);
        char ew = (char)std::toupper((unsigned char)text[3]);
        if (ns != 'N' && ns != 'S') return false;
        if (ew != 'E' && ew != 'W') return false;
        for (int i = 1; i <= 2; ++i)
            if (!std::isdigit((unsigned char)text[i])) return false;
        for (int i = 4; i <= 6; ++i)
            if (!std::isdigit((unsigned char)text[i])) return false;
        latitude = (text[1] - '0') * 10 + (text[2] - '0');
        longitude = (text[4] - '0') * 100 + (text[5] - '0') * 10 + (text[6] - '0');
        if (ns == 'S') latitude = -latitude;
        if (ew == 'W') longitude = -longitude;
        return true;
    }

    bool loadHgt(const std::string& path, RasterData& data, std::string& error)
    {
        std::string baseName = osgDB::getStrippedName(path);
        int latitude = 0, longitude = 0;
        std::error_code ec;
        uintmax_t fileSize = fs::file_size(path, ec);
        HgtLayout layout;
        if (ec || !parseHgtName(baseName, latitude, longitude) || !getHgtLayout(fileSize, layout))
        { error = "not a recognized SRTM .hgt tile (name or file size)"; return false; }

        std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
        if (!in) { error = "cannot open .hgt file"; return false; }
        std::vector<unsigned char> raw((size_t)fileSize);
        in.read((char*)&raw[0], (std::streamsize)raw.size());
        if (!in) { error = "short read of .hgt file"; return false; }

        const int count = layout.width * layout.height;
        const bool swap = hostIsLittleEndian();  // SRTM tiles are big-endian
        data.width = layout.width; data.height = layout.height;
        data.bands = 1; data.type = SAMPLE_FLOAT32;
        data.pixels.resize((size_t)count * sizeof(float));
        float* out = (float*)&data.pixels[0];
        for (int i = 0; i < count; ++i)
        {
            if (layout.type == SAMPLE_INT16)
            {
                int16_t v; memcpy(&v, &raw[(size_t)i * 2], 2);
                if (swap) v = swapBytes(v);
                out[i] = (float)v;
            }
            else if (layout.type == SAMPLE_FLOAT32)
            {
                float v; memcpy(&v, &raw[(size_t)i * 4], 4);
                if (swap) v = swapBytes(v);
                out[i] = v;
            }
            else
                out[i] = (float)raw[i];
        }

        double cellX = 1.0 / (layout.width - 1), cellY = 1.0 / (layout.height - 1);
        data.geo.valid = true;
        data.geo.transform[0] = longitude - 0.5 * cellX;
        data.geo.transform[1] = cellX; data.geo.transform[2] = 0.0;
        data.geo.transform[3] = latitude + 1.0 + 0.5 * cellY;
        data.geo.transform[4] = 0.0; data.geo.transform[5] = -cellY;
        data.geo.crs = "EPSG:4326";
        if (layout.type != SAMPLE_UINT8)
        { data.geo.hasNoData = true; data.geo.noData = -32768.0; }
        return true;
    }

    // ------------------------------------------------------------------ ESRI .hdr (BIL/BIP/BSQ/FLT)
    struct EsriHeader
    {
        int cols = -1, rows = -1, bands = 1;
        long long skipBytes = 0;
        double ulx = 0.5, uly = 0.5, yllCorner = 0.0;
        bool hasYll = false;
        bool center = true;
        double xdim = 1.0, ydim = 1.0;
        double noData = 0.0;
        bool hasNoData = false;
        int bits = -1;
        char pixelType = 'N';
        char byteOrder = 'M';
        std::string layout;
        bool hasX = false, hasY = false, hasCellSize = false;
    };

    void splitFields(const std::string& line, bool commaIsSeparator, std::vector<std::string>& fields)
    {
        fields.clear(); std::string current; bool inField = false;
        for (size_t i = 0; i < line.size(); ++i)
        {
            char ch = line[i];
            bool isSep = isSpaceChar(ch) || ch == ';' || (ch == ',' && commaIsSeparator);
            if (isSep)
            {
                if (inField) { fields.push_back(current); current.clear(); inField = false; }
            }
            else { current += ch; inField = true; }
        }
        if (inField) fields.push_back(current);
    }

    bool parseEsriHeader(const std::string& path, EsriHeader& header)
    {
        std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
        if (!in) return false;
        std::string line; int lineCount = 0;
        while (std::getline(in, line) && ++lineCount <= 50)
        {
            std::vector<std::string> tokens; splitFields(line, true, tokens);
            if (tokens.size() < 2) continue;
            std::string key = lowerCopy(tokens[0]);
            const std::string& text = tokens[1];
            double value = 0.0; bool hasNumber = parseNumber(text, value);
            if (key == "ncols") header.cols = parseInt(text.c_str());
            else if (key == "nrows") header.rows = parseInt(text.c_str());
            else if (key == "nbands") header.bands = parseInt(text.c_str());
            else if (key == "skipbytes") header.skipBytes = atoll(text.c_str());
            else if (key == "nbits") header.bits = parseInt(text.c_str());
            else if (key == "pixeltype") header.pixelType = (char)std::toupper((unsigned char)text[0]);
            else if (key == "byteorder") header.byteOrder = (char)std::toupper((unsigned char)text[0]);
            else if (key == "layout") header.layout = text.substr(0, 9);
            else if (key == "nodata_value" || key == "nodata")
            { if (hasNumber) { header.noData = value; header.hasNoData = true; } }
            else if (key == "ulxmap") { if (hasNumber) { header.ulx = value; header.hasX = true; } }
            else if (key == "ulymap") { if (hasNumber) { header.uly = value; header.hasY = true; } }
            else if (key == "xllcorner")
            { if (hasNumber) { header.ulx = value; header.center = false; header.hasX = true; } }
            else if (key == "xllcenter")
            { if (hasNumber) { header.ulx = value; header.hasX = true; } }
            else if (key == "yllcorner")
            { if (hasNumber) { header.yllCorner = value; header.hasYll = true; header.center = false; header.hasY = true; } }
            else if (key == "yllcenter")
            { if (hasNumber) { header.yllCorner = value; header.hasYll = true; header.hasY = true; } }
            else if (key == "xdim") { if (hasNumber) { header.xdim = value; header.hasCellSize = true; } }
            else if (key == "ydim") { if (hasNumber) { header.ydim = value; header.hasCellSize = true; } }
            else if (key == "cellsize")
            { if (hasNumber) { header.xdim = value; header.ydim = value; header.hasCellSize = true; } }
        }
        return header.cols > 0 && header.rows > 0;
    }

    bool readColorTable(const std::string& path, std::vector<unsigned char>& palette)
    {
        std::string file = osgVerse::findSiblingFile(path, "clr");
        if (file.empty()) return false;
        std::ifstream in(file.c_str(), std::ios::in | std::ios::binary);
        if (!in) return false;

        std::map<int, unsigned> colors; int maxIndex = -1;
        std::string line;
        while (std::getline(in, line))
        {
            std::string text = trimCopy(line);
            if (text.empty() || text[0] == '#' || text[0] == '!') continue;
            std::vector<std::string> tokens; splitFields(text, false, tokens);
            if (tokens.size() < 4) continue;
            int index = parseInt(tokens[0].c_str());
            if (index < 0 || index >= 65536) continue;
            int r = std::max(0, std::min(255, parseInt(tokens[1].c_str())));
            int g = std::max(0, std::min(255, parseInt(tokens[2].c_str())));
            int b = std::max(0, std::min(255, parseInt(tokens[3].c_str())));
            colors[index] = ((unsigned)r << 24) | ((unsigned)g << 16) | ((unsigned)b << 8) | 255u;
            if (index > maxIndex) maxIndex = index;
        }
        if (maxIndex < 0) return false;
        palette.assign((size_t)(maxIndex + 1) * 4, 0);
        for (std::map<int, unsigned>::const_iterator it = colors.begin(); it != colors.end(); ++it)
        {
            int index = it->first; unsigned c = it->second;
            palette[index * 4 + 0] = (unsigned char)((c >> 24) & 0xFF);
            palette[index * 4 + 1] = (unsigned char)((c >> 16) & 0xFF);
            palette[index * 4 + 2] = (unsigned char)((c >> 8) & 0xFF);
            palette[index * 4 + 3] = (unsigned char)(c & 0xFF);
        }
        return true;
    }

    void swapSamplesInPlace(unsigned char* data, size_t count, int sampleSize, bool swap)
    {
        if (!swap || sampleSize <= 1) return;
        for (size_t i = 0; i < count; ++i)
        {
            unsigned char* p = data + i * sampleSize;
            std::reverse(p, p + sampleSize);
        }
    }

    bool loadEsriHdr(const std::string& path, RasterData& data, std::string& error)
    {
        std::string headerPath = osgVerse::findSiblingFile(path, "hdr");
        if (headerPath.empty()) { error = "missing ESRI .hdr file"; return false; }
        EsriHeader header;
        if (!parseEsriHeader(headerPath, header))
        { error = "invalid ESRI .hdr (ncols / nrows missing)"; return false; }
        if (header.bands < 1 || header.bands > 65536)
        { error = "invalid band count in ESRI .hdr"; return false; }

        std::string layout = lowerCopy(header.layout);
        if (layout != "bip" && layout != "bsq" && layout != "bil")
        {
            layout = lowerCopy(osgDB::getLowerCaseFileExtension(path));
            if (layout != "bip" && layout != "bsq") layout = "bil";
        }

        std::error_code ec;
        uintmax_t fileSize = fs::file_size(path, ec);
        if (ec) { error = "cannot stat ESRI data file"; return false; }

        int bits = header.bits; char pixelType = header.pixelType;
        int bands = header.bands, cols = header.cols, rows = header.rows;
        if (bits == -1 && pixelType == 'N')
        {   // like GDAL: guess the sample size from the file size, 4 bytes means float
            uintmax_t bytes = fileSize / (uintmax_t)cols / (uintmax_t)rows / (uintmax_t)bands;
            if (bytes > 8) { error = "ESRI sample size cannot be inferred from the file size"; return false; }
            if (bytes > 0 && bytes != 3) bits = (int)bytes * 8;
            if (bytes == 4) pixelType = 'F';
        }
        if (pixelType == 'N' && lowerCopy(osgDB::getLowerCaseFileExtension(path)) == "flt")
            pixelType = 'F';
        if (header.hasNoData && header.noData < 0 && pixelType == 'N')
            pixelType = 'S';

        SampleType type;
        if (bits >= 1 && bits <= 8) type = (pixelType == 'S') ? SAMPLE_INT8 : SAMPLE_UINT8;
        else if (bits == 16) type = (pixelType == 'S') ? SAMPLE_INT16 : SAMPLE_UINT16;
        else if (bits == 32)
        {
            if (pixelType == 'F') type = SAMPLE_FLOAT32;
            else if (pixelType == 'S') type = SAMPLE_INT32;
            else type = SAMPLE_UINT32;
        }
        else { error = "unsupported ESRI NBITS"; return false; }

        const int sampleSize = sampleSizeOf(type);
        const bool littleEndian = (header.byteOrder == 'I' || header.byteOrder == 'L');
        const bool swap = (littleEndian != hostIsLittleEndian());
        const long long pixelOffset = (layout == "bip") ? (long long)sampleSize * bands : sampleSize;
        const long long lineOffset = (layout == "bip") ? pixelOffset * cols :
                                    (layout == "bsq") ? (long long)sampleSize * cols :
                                                        (long long)sampleSize * bands * cols;
        const long long bandOffset = (layout == "bip") ? sampleSize :
                                    (layout == "bsq") ? lineOffset * rows :
                                                        (long long)sampleSize * cols;
        const long long expected = header.skipBytes + bandOffset * (bands - 1) +
                                   (long long)(rows - 1) * lineOffset +
                                   (long long)(cols - 1) * pixelOffset + sampleSize;
        if ((long long)fileSize < expected)
        { error = "ESRI data file is shorter than its header describes"; return false; }

        const size_t bytesPerPixel = (size_t)sampleSize * bands;
        data.width = cols; data.height = rows; data.bands = bands; data.type = type;
        data.pixels.assign((size_t)cols * rows * bytesPerPixel, 0);

        std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
        if (!in) { error = "cannot open ESRI data file"; return false; }
        std::vector<unsigned char> buffer((size_t)cols * sampleSize * bands);
        for (int row = 0; row < rows; ++row)
        {
            if (layout == "bsq")
            {
                std::vector<unsigned char> line((size_t)cols * sampleSize);
                for (int band = 0; band < bands; ++band)
                {
                    long long offset = header.skipBytes + band * bandOffset + (long long)row * lineOffset;
                    in.seekg(offset, std::ios::beg);
                    in.read((char*)&line[0], (std::streamsize)line.size());
                    if (in.gcount() != (std::streamsize)line.size())
                    { error = "short read of ESRI data file"; return false; }
                    swapSamplesInPlace(&line[0], cols, sampleSize, swap);
                    for (int col = 0; col < cols; ++col)
                    {
                        unsigned char* dst = &data.pixels[((size_t)row * cols + col) * bytesPerPixel +
                                                           (size_t)band * sampleSize];
                        memcpy(dst, &line[(size_t)col * sampleSize], sampleSize);
                    }
                }
            }
            else
            {
                long long offset = header.skipBytes + (long long)row * lineOffset;
                in.seekg(offset, std::ios::beg);
                in.read((char*)&buffer[0], (std::streamsize)buffer.size());
                if (in.gcount() != (std::streamsize)buffer.size())
                { error = "short read of ESRI data file"; return false; }
                swapSamplesInPlace(&buffer[0], (size_t)cols * bands, sampleSize, swap);
                unsigned char* dstRow = &data.pixels[(size_t)row * cols * bytesPerPixel];
                if (layout == "bip")
                    memcpy(dstRow, &buffer[0], (size_t)cols * bytesPerPixel);
                else
                {
                    for (int col = 0; col < cols; ++col)
                        for (int band = 0; band < bands; ++band)
                            memcpy(dstRow + (size_t)col * bytesPerPixel + (size_t)band * sampleSize,
                                   &buffer[((size_t)band * cols + col) * sampleSize], sampleSize);
                }
            }
        }

        if (sampleSize <= 2 && bands == 1)
            readColorTable(path, data.palette);

        if (header.hasX || header.hasY)
        {
            double ulx = header.ulx, uly = header.uly;
            if (header.hasYll)
                uly = header.center ? header.yllCorner + (rows - 1) * header.ydim
                                    : header.yllCorner + rows * header.ydim;
            if (header.center)
            {
                data.geo.transform[0] = ulx - 0.5 * header.xdim;
                data.geo.transform[3] = uly + 0.5 * header.ydim;
            }
            else
            {
                data.geo.transform[0] = ulx;
                data.geo.transform[3] = uly;
            }
            data.geo.transform[1] = header.xdim; data.geo.transform[2] = 0.0;
            data.geo.transform[4] = 0.0; data.geo.transform[5] = -header.ydim;
            data.geo.valid = data.geo.transform.isInvertible();
        }
        else
        {
            std::string worldFile = osgVerse::findWorldFile(path);
            if (!worldFile.empty() && osgVerse::readWorldFile(worldFile, data.geo.transform))
                data.geo.valid = true;
        }
        data.geo.crs = osgVerse::readPrjFile(path);
        if (header.hasNoData) { data.geo.hasNoData = true; data.geo.noData = header.noData; }
        return true;
    }

    // ------------------------------------------------------------------ Esri ASCII grid (.asc)
    struct AsciiHeader
    {
        int width = 0, height = 0;
        double cellX = 0.0, cellY = 0.0;
        double x0 = 0.0, y0 = 0.0;
        bool hasNoData = false;
        double noData = 0.0;
        bool forceFloat = false;
        size_t dataStart = 0;
    };

    bool parseAsciiHeader(const std::string& content, AsciiHeader& header, std::string& error)
    {
        const size_t limit = std::min<size_t>(content.size(), 1024);
        struct Token { std::string text; size_t start, end; };
        std::vector<Token> tokens; size_t pos = 0;
        if (limit >= 3 && (unsigned char)content[0] == 0xEF &&
            (unsigned char)content[1] == 0xBB && (unsigned char)content[2] == 0xBF) pos = 3;
        while (pos < limit)
        {
            while (pos < limit && isSpaceChar(content[pos])) ++pos;
            if (pos >= limit) break;
            size_t start = pos;
            while (pos < limit && !isSpaceChar(content[pos]) && content[pos] != '\0') ++pos;
            if (pos == start) break;
            Token token; token.text = lowerCopy(content.substr(start, pos - start));
            token.start = start; token.end = pos; tokens.push_back(token);
            if (tokens.size() >= 64) break;
        }
        if (tokens.empty()) { error = "not an Esri ASCII grid"; return false; }

        static const char* keys[] = { "ncols", "nrows", "xllcorner", "yllcorner", "xllcenter",
                                      "yllcenter", "dx", "dy", "cellsize", "nodata_value", NULL };
        std::map<std::string, std::string> values;
        size_t index = 0;
        while (index + 1 < tokens.size())
        {
            bool known = false;
            for (int k = 0; keys[k] != NULL; ++k)
                if (tokens[index].text == keys[k]) { known = true; break; }
            if (!known) break;
            values[tokens[index].text] = tokens[index + 1].text;
            index += 2;
        }
        header.dataStart = (index < tokens.size()) ? tokens[index].start : tokens.back().end;

        if (!values.count("ncols") || !values.count("nrows"))
        { error = "ASCII grid header has no ncols / nrows"; return false; }
        header.width = parseInt(values["ncols"].c_str());
        header.height = parseInt(values["nrows"].c_str());
        if (header.width <= 0 || header.height <= 0)
        { error = "ASCII grid has an invalid size"; return false; }

        if (values.count("cellsize"))
        {
            if (!parseNumber(values["cellsize"], header.cellX))
            { error = "bad ASCII grid cellsize"; return false; }
            header.cellY = header.cellX;
        }
        else if (values.count("dx") && values.count("dy"))
        {
            if (!parseNumber(values["dx"], header.cellX) || !parseNumber(values["dy"], header.cellY))
            { error = "bad ASCII grid dx / dy"; return false; }
        }
        else
        { error = "ASCII grid has no cellsize"; return false; }

        double xll = 0.0, yll = 0.0;
        if (values.count("xllcorner") && values.count("yllcorner"))
        {
            if (!parseNumber(values["xllcorner"], xll) || !parseNumber(values["yllcorner"], yll))
            { error = "bad ASCII grid origin"; return false; }
            if (header.width % 360 == 0 && std::fabs(xll + 180.0) < 1e-12 &&
                header.cellX == header.cellY &&
                std::fabs(header.cellX - 360.0 / header.width) < 1e-9)
            {
                header.cellX = header.cellY = 360.0 / header.width;
            }
            header.x0 = xll;
            header.y0 = yll + header.height * header.cellY;
        }
        else if (values.count("xllcenter") && values.count("yllcenter"))
        {
            if (!parseNumber(values["xllcenter"], xll) || !parseNumber(values["yllcenter"], yll))
            { error = "bad ASCII grid origin"; return false; }
            header.x0 = xll - 0.5 * header.cellX;
            header.y0 = yll - 0.5 * header.cellY + header.height * header.cellY;
        }

        if (values.count("nodata_value"))
        {
            const std::string& text = values["nodata_value"];
            header.hasNoData = true;
            if (text == "null")
            { header.forceFloat = true; header.noData = -FLT_MAX; }
            else
            {
                double value = 0.0;
                if (!parseNumber(text, value))
                { error = "bad ASCII grid NODATA_value"; return false; }
                if (text.find('.') != std::string::npos || text.find(',') != std::string::npos ||
                    text.find('e') != std::string::npos || text.find('E') != std::string::npos ||
                    std::isnan(value) || value < -2147483648.0 || value > 2147483647.0)
                    header.forceFloat = true;
                header.noData = value;
            }
        }
        return true;
    }

    bool loadAsciiGrid(const std::string& path, RasterData& data, std::string& error)
    {
        std::string content;
        if (!readWholeFile(path, content, (size_t)1 << 30, error)) return false;
        AsciiHeader header;
        if (!parseAsciiHeader(content, header, error)) return false;

        bool floatType = header.forceFloat;
        if (!floatType)
        {
            for (size_t i = header.dataStart; i < content.size(); ++i)
            {
                char c = content[i];
                if (c == '.' || c == 'e' || c == 'E' || c == ',') { floatType = true; break; }
            }
        }

        const long long total = (long long)header.width * header.height;
        if (total <= 0 || total > (long long)1 << 30)
        { error = "ASCII grid is too large"; return false; }
        data.width = header.width; data.height = header.height; data.bands = 1;
        data.type = floatType ? SAMPLE_FLOAT32 : SAMPLE_INT32;
        data.pixels.assign((size_t)total * 4, 0);

        size_t pos = header.dataStart;
        for (long long k = 0; k < total; ++k)
        {
            while (pos < content.size() && (isSpaceChar(content[pos]) || content[pos] == '\0')) ++pos;
            if (pos >= content.size()) { error = "ASCII grid ends before all values were read"; return false; }
            size_t start = pos;
            while (pos < content.size() && !isSpaceChar(content[pos]) && content[pos] != '\0') ++pos;
            std::string token = content.substr(start, pos - start);
            std::string low = lowerCopy(token);
            if (floatType)
            {
                float value = 0.0f;
                if (low == "null") value = -FLT_MAX;
                else
                {
                    double v = 0.0;
                    if (!parseNumber(token, v)) { error = "bad ASCII grid value"; return false; }
                    value = (float)v;
                }
                memcpy(&data.pixels[(size_t)k * 4], &value, 4);
            }
            else
            {
                int32_t value = (low == "null") ? 0 : (int32_t)strtol(token.c_str(), NULL, 10);
                memcpy(&data.pixels[(size_t)k * 4], &value, 4);
            }
        }

        data.geo.transform[0] = header.x0; data.geo.transform[1] = header.cellX;
        data.geo.transform[2] = 0.0;
        data.geo.transform[3] = header.y0; data.geo.transform[4] = 0.0;
        data.geo.transform[5] = -header.cellY;
        data.geo.valid = data.geo.transform.isInvertible();
        data.geo.hasNoData = header.hasNoData;
        data.geo.noData = header.noData;
        data.geo.crs = osgVerse::readPrjFile(path);
        return true;
    }

    // ------------------------------------------------------------------ XYZ grids
    struct XyzPoint { double x, y, z; };

    std::vector<double> makeUniqueValues(std::vector<double> values)
    {
        std::sort(values.begin(), values.end());
        std::vector<double> result;
        if (values.empty()) return result;
        double tolerance = std::max(1e-9, 1e-6 * (values.back() - values.front()));
        result.push_back(values[0]);
        int clusterCount = 1;
        for (size_t i = 1; i < values.size(); ++i)
        {
            if (values[i] - result.back() <= tolerance)
            {
                result.back() = (result.back() * clusterCount + values[i]) / (clusterCount + 1);
                ++clusterCount;
            }
            else
            {
                result.push_back(values[i]); clusterCount = 1;
            }
        }
        return result;
    }

    bool parseXyzLine(const std::string& line, char decimalPoint, int xIndex, int yIndex, int zIndex,
                      XyzPoint& point)
    {
        std::vector<std::string> fields;
        splitFields(line, decimalPoint != ',', fields);
        int maxIndex = std::max(xIndex, std::max(yIndex, zIndex));
        if ((int)fields.size() <= maxIndex) return false;
        if (!parseNumber(fields[xIndex], point.x) || !parseNumber(fields[yIndex], point.y) ||
            !parseNumber(fields[zIndex], point.z)) return false;
        return true;
    }

    bool loadXyz(const std::string& path, RasterData& data, std::string& error)
    {
        std::string content;
        if (!readWholeFile(path, content, (size_t)1 << 30, error)) return false;

        size_t pos = 0, size = content.size();
        std::vector<std::string> lines;
        while (pos < size)
        {
            if (content[pos] == '\n' || content[pos] == '\r')
            { ++pos; continue; }
            size_t start = pos;
            while (pos < size && content[pos] != '\n' && content[pos] != '\r') ++pos;
            std::string line = content.substr(start, pos - start);
            if (pos < size)
            {
                char first = content[pos++];
                if (pos < size && (content[pos] == '\n' || content[pos] == '\r') &&
                    content[pos] != first) ++pos;
            }
            std::string text = trimCopy(line);
            if (text.empty()) continue;
            if (text[0] == '/') continue;
            lines.push_back(text);
        }
        if (lines.empty()) { error = "XYZ file has no data lines"; return false; }

        int xIndex = 0, yIndex = 1, zIndex = 2;
        size_t firstData = 0;
        {   // optional header line naming the columns
            std::string header = lines[0];
            bool hasLetters = false;
            for (size_t i = 0; i < header.size(); ++i)
            {
                unsigned char c = (unsigned char)header[i];
                if (std::isalpha(c) || header[i] == '"') { hasLetters = true; break; }
            }
            if (hasLetters)
            {
                std::vector<std::string> tokens; splitFields(header, true, tokens);
                int xi = -1, yi = -1, zi = -1;
                for (size_t i = 0; i < tokens.size(); ++i)
                {
                    std::string token = lowerCopy(tokens[i]);
                    if (token == "x" || token.compare(0, 3, "lon") == 0 ||
                        token.compare(0, 4, "east") == 0) xi = (int)i;
                    else if (token == "y" || token.compare(0, 3, "lat") == 0 ||
                             token.compare(0, 5, "north") == 0) yi = (int)i;
                    else if (token == "z" || token.compare(0, 3, "alt") == 0 ||
                             token == "height") zi = (int)i;
                }
                if (xi < 0 || yi < 0 || zi < 0)
                { error = "XYZ header line does not name x / y / z columns"; return false; }
                xIndex = xi; yIndex = yi; zIndex = zi; firstData = 1;
            }
        }

        char decimalPoint = '.';
        {
            const std::string& line = lines[firstData];
            bool hasDot = false, hasComma = false, hasOtherSeparator = false;
            for (size_t i = 0; i < line.size(); ++i)
            {
                char c = line[i];
                if (c == '.') hasDot = true;
                else if (c == ',') hasComma = true;
                else if (c == ' ' || c == '\t' || c == ';') hasOtherSeparator = true;
            }
            if (!hasDot && hasComma && !hasOtherSeparator) decimalPoint = ',';
        }

        std::vector<XyzPoint> points;
        points.reserve(lines.size() - firstData);
        double minZ = 0.0, maxZ = 0.0; bool allIntegral = true;
        for (size_t i = firstData; i < lines.size(); ++i)
        {
            XyzPoint point;
            if (!parseXyzLine(lines[i], decimalPoint, xIndex, yIndex, zIndex, point))
            { error = "XYZ line has no numeric x / y / z values"; return false; }
            if (points.empty()) minZ = maxZ = point.z;
            else { minZ = std::min(minZ, point.z); maxZ = std::max(maxZ, point.z); }
            if (!std::isfinite(point.z) || point.z != std::floor(point.z)) allIntegral = false;
            points.push_back(point);
        }
        if (!std::isfinite(minZ) || !std::isfinite(maxZ)) allIntegral = false;

        std::vector<double> xs, ys;
        xs.reserve(points.size()); ys.reserve(points.size());
        for (size_t i = 0; i < points.size(); ++i)
        { xs.push_back(points[i].x); ys.push_back(points[i].y); }
        std::vector<double> ux = makeUniqueValues(xs), uy = makeUniqueValues(ys);
        int width = (int)ux.size(), height = (int)uy.size();
        if (width <= 0 || height <= 0 || (width == 1 && height == 1))
        { error = "cannot determine the XYZ grid dimensions"; return false; }

        double stepX = (width >= 2) ? (ux.back() - ux.front()) / (width - 1) : 0.0;
        double stepY = (height >= 2) ? (uy.back() - uy.front()) / (height - 1) : 0.0;
        if (width == 1) stepX = stepY;
        if (height == 1) stepY = stepX;
        if (!(stepX > 0.0) || !(stepY > 0.0))
        { error = "cannot determine the XYZ grid spacing"; return false; }
        if ((long long)width * height > ((long long)1 << 28))
        { error = "XYZ grid is too large"; return false; }

        SampleType type;
        if (!allIntegral || minZ < -2147483648.0 || maxZ > 2147483647.0) type = SAMPLE_FLOAT32;
        else if (minZ >= 0.0 && maxZ <= 255.0) type = SAMPLE_UINT8;
        else if (minZ >= -32768.0 && maxZ <= 32767.0) type = SAMPLE_INT16;
        else type = SAMPLE_INT32;

        bool same = (points.size() == (size_t)width * height);
        bool hasNoData = false; double noData = 0.0;
        if (!same)
        {   // GDAL's NoData rule for grids with missing cells
            if (minZ > -32768.0 && type != SAMPLE_UINT8)
            { hasNoData = true; noData = (minZ > 0.0) ? 0.0 : -32768.0; }
            else if (minZ > 0.0 && type == SAMPLE_UINT8)
            { hasNoData = true; noData = 0.0; }
        }

        const int sampleSize = sampleSizeOf(type);
        data.width = width; data.height = height; data.bands = 1; data.type = type;
        data.pixels.assign((size_t)width * height * sampleSize, 0);
        if (hasNoData)
        {
            for (size_t i = 0; i < (size_t)width * height; ++i)
                storeSample(data.pixels, i * sampleSize, type, noData);
        }
        for (size_t i = 0; i < points.size(); ++i)
        {
            int col = (int)std::llround((points[i].x - ux.front()) / stepX);
            int row = (int)std::llround((uy.back() - points[i].y) / stepY);
            if (col < 0 || col >= width || row < 0 || row >= height) continue;
            size_t offset = ((size_t)row * width + col) * sampleSize;
            storeSample(data.pixels, offset, type, points[i].z);
        }

        data.geo.valid = true;
        data.geo.transform[0] = ux.front() - 0.5 * stepX;
        data.geo.transform[1] = stepX; data.geo.transform[2] = 0.0;
        data.geo.transform[3] = uy.back() + 0.5 * stepY;
        data.geo.transform[4] = 0.0; data.geo.transform[5] = -stepY;
        data.geo.hasNoData = hasNoData; data.geo.noData = noData;
        data.geo.crs = osgVerse::readPrjFile(path);
        return true;
    }
}

    int sampleSizeOf(SampleType type)
    {
        switch (type)
        {
        case SAMPLE_UINT8: case SAMPLE_INT8: return 1;
        case SAMPLE_UINT16: case SAMPLE_INT16: return 2;
        case SAMPLE_UINT32: case SAMPLE_INT32: case SAMPLE_FLOAT32: return 4;
        case SAMPLE_FLOAT64: return 8;
        }
        return 1;
    }

    double RasterData::readSample(int col, int row, int band) const
    {
        if (col < 0 || col >= width || row < 0 || row >= height || band < 0 || band >= bands)
            return 0.0;
        int size = sampleSizeOf(type);
        size_t offset = ((size_t)row * width + col) * bands * size + (size_t)band * size;
        if (offset + (size_t)size > pixels.size()) return 0.0;
        const unsigned char* ptr = &pixels[offset];
        switch (type)
        {
        case SAMPLE_UINT8: return *ptr;
        case SAMPLE_INT8: return (double)(int8_t)*ptr;
        case SAMPLE_UINT16: { uint16_t v; memcpy(&v, ptr, 2); return v; }
        case SAMPLE_INT16: { int16_t v; memcpy(&v, ptr, 2); return v; }
        case SAMPLE_UINT32: { uint32_t v; memcpy(&v, ptr, 4); return v; }
        case SAMPLE_INT32: { int32_t v; memcpy(&v, ptr, 4); return v; }
        case SAMPLE_FLOAT32: { float v; memcpy(&v, ptr, 4); return v; }
        case SAMPLE_FLOAT64: { double v; memcpy(&v, ptr, 8); return v; }
        }
        return 0.0;
    }

    bool loadRasterFile(const std::string& path, const std::string& extension,
                        RasterData& data, std::string& error)
    {
        std::string ext = lowerCopy(extension);
        if (ext == "hgt" || ext == "hgts" || ext == "err" || ext == "img" ||
            ext == "num" || ext == "raw" || ext == "swb")
            return loadHgt(path, data, error);
        if (ext == "bil" || ext == "bip" || ext == "bsq" || ext == "flt")
            return loadEsriHdr(path, data, error);
        if (ext == "asc")
            return loadAsciiGrid(path, data, error);
        if (ext == "xyz")
            return loadXyz(path, data, error);
        error = "unsupported raster format '" + ext + "'";
        return false;
    }
}
