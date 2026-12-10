// EdgeWise (.c3db/.c3ptx), SBF (.sbf/.sbf.data) and CC BIN (.bin, CCB2) readers.
// Ported from PclIO (MIT) src/PclIO/Formats/EdgeWise/EdgeWiseDocument.cs,
// src/PclIO/Formats/Sbf/SbfDocument.cs and src/PclIO/Formats/CcBin/CcBinDocument.cs
// together with CcBinScan.cs. Error strings follow PclIO Internal/FormatError.cs.
//
// Deviations/simplifications: the two EdgeWise regexes are replaced by linear
// hand-written scanners (same matches, no regex backtracking); SBF companion SF
// indices are capped at 1024 because larger scalar counts are unsupported anyway;
// UTF-16BE names are decoded locally instead of using .NET Encoding; and scans
// stream their source files on demand instead of caching decoded points.
// This file is C++14/MSVC compatible and uses no C++17 facilities.

#include "PclRead.h"
#include "PclSupport.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace pclio
{
namespace
{
const size_t EDGEWISE_MAX_LINE = (size_t)1 << 20;
const long long EDGEWISE_MAX_SCANS = 1000000;
const int EDGEWISE_CHUNK_POINTS = 8192;
const size_t EDGEWISE_POINT_SIZE = 6;
const size_t EDGEWISE_CLUSTER_HEADER_SIZE = 16;

const size_t SBF_HEADER_SIZE = 64;
const int SBF_MAX_SCALAR_FIELDS = 1024;
const int SBF_BATCH_RECORDS = 1024;
const uint64_t SBF_MAX_COMPANION_BYTES = 10ULL * 1024ULL * 1024ULL;

const size_t CC_BIN_FOOTER_PREFIX = 8;
const size_t CC_BIN_FOOTER_WITH_MATRIX = CC_BIN_FOOTER_PREFIX + 16 * sizeof(float);
const int CC_BIN_BATCH_RECORDS = 1024;
const int CC_NORMAL_LEVELS = 9;
const uint32_t CC_ZERO_NORMAL_CODE = 1u << (2 * CC_NORMAL_LEVELS + 3);
const uint64_t CC_NO_OFFSET = std::numeric_limits<uint64_t>::max();

std::string corrupt(const std::string& message)
{
    return "Malformed point cloud file: " + message;
}

std::string truncated(const std::string& expected)
{
    return "Point cloud file is truncated; expected " + expected + ".";
}

std::string unsupported(const std::string& message)
{
    return "Unsupported point cloud feature: " + message;
}

std::string countText(long long value)
{
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << value;
    return out.str();
}

std::string numberText(double value)
{
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(17) << value;
    return out.str();
}

std::string fixed6(double value)
{
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::fixed << std::setprecision(6) << value;
    return out.str();
}

bool allDigits(const std::string& value)
{
    if (value.empty()) return false;
    for (size_t i = 0; i < value.size(); ++i)
        if (!std::isdigit((unsigned char)value[i])) return false;
    return true;
}

std::string extensionOf(const std::string& path)
{
    std::string name = fileNameOf(path);
    size_t dot = name.find_last_of('.');
    if (dot == std::string::npos) return std::string();
    return lowerCase(name.substr(dot));
}

std::string replaceExtension(const std::string& path, const std::string& extension)
{
    // PclSupport::changeExtension works on a bare file name, so keep the directory here.
    return joinPath(directoryOf(path), changeExtension(fileNameOf(path), extension));
}

uint64_t positionOf(std::ifstream& in)
{
    std::streamoff position = in.tellg();
    if (position < 0) throw PclError(truncated("a readable position in a point cloud file"));
    return (uint64_t)position;
}

void seekTo(std::ifstream& in, uint64_t position)
{
    if (position > (uint64_t)std::numeric_limits<std::streamoff>::max())
        throw PclError(truncated("a seekable position in a point cloud file"));
    in.clear();
    in.seekg((std::streamoff)position, std::ios::beg);
    if (!in) throw PclError(truncated("a seekable position in a point cloud file"));
}

void readExactly(std::ifstream& in, unsigned char* destination, size_t count, const char* what)
{
    if (count == 0) return;
    in.read((char*)destination, (std::streamsize)count);
    if ((size_t)in.gcount() != count) throw PclError(truncated(what));
}

bool readIfAvailable(std::ifstream& in, unsigned char* destination, size_t count)
{
    if (count == 0) return true;
    in.read((char*)destination, (std::streamsize)count);
    bool result = (size_t)in.gcount() == count;
    if (!result) in.clear();
    return result;
}

void skipChecked(std::ifstream& in, uint64_t count, uint64_t fileLength, const char* what)
{
    uint64_t position = positionOf(in);
    if (position > fileLength || count > fileLength - position) throw PclError(truncated(what));
    seekTo(in, position + count);
}

void appendUtf8(std::string& result, uint32_t codePoint)
{
    if (codePoint <= 0x7f)
    {
        result.push_back((char)codePoint);
    }
    else if (codePoint <= 0x7ff)
    {
        result.push_back((char)(0xc0 | (codePoint >> 6)));
        result.push_back((char)(0x80 | (codePoint & 0x3f)));
    }
    else if (codePoint <= 0xffff)
    {
        result.push_back((char)(0xe0 | (codePoint >> 12)));
        result.push_back((char)(0x80 | ((codePoint >> 6) & 0x3f)));
        result.push_back((char)(0x80 | (codePoint & 0x3f)));
    }
    else
    {
        result.push_back((char)(0xf0 | (codePoint >> 18)));
        result.push_back((char)(0x80 | ((codePoint >> 12) & 0x3f)));
        result.push_back((char)(0x80 | ((codePoint >> 6) & 0x3f)));
        result.push_back((char)(0x80 | (codePoint & 0x3f)));
    }
}

std::string utf16beToUtf8(const unsigned char* data, size_t byteLength)
{
    std::string result;
    size_t i = 0;
    for (; i + 1 < byteLength; i += 2)
    {
        uint16_t unit = readU16(data + i, false);
        uint32_t codePoint = unit;
        if (unit >= 0xd800 && unit <= 0xdbff && i + 3 < byteLength)
        {
            uint16_t low = readU16(data + i + 2, false);
            if (low >= 0xdc00 && low <= 0xdfff)
            {
                codePoint = 0x10000u + (((uint32_t)unit - 0xd800u) << 10) + ((uint32_t)low - 0xdc00u);
                i += 2;
            }
            else codePoint = 0xfffd;
        }
        else if (unit >= 0xd800 && unit <= 0xdfff)
        {
            codePoint = 0xfffd;
        }
        appendUtf8(result, codePoint);
    }
    return result;
}

size_t findCaseInsensitive(const std::string& value, const std::string& needle)
{
    if (needle.empty() || value.size() < needle.size()) return std::string::npos;
    for (size_t i = 0; i + needle.size() <= value.size(); ++i)
    {
        size_t j = 0;
        for (; j < needle.size(); ++j)
        {
            if (std::tolower((unsigned char)value[i + j]) !=
                std::tolower((unsigned char)needle[j])) break;
        }
        if (j == needle.size()) return i;
    }
    return std::string::npos;
}

bool skipWhitespace(const std::string& line, size_t& position)
{
    while (position < line.size() && std::isspace((unsigned char)line[position])) ++position;
    return true;
}

bool skipWhitespaceRequired(const std::string& line, size_t& position)
{
    size_t before = position;
    skipWhitespace(line, position);
    return position > before;
}

bool matchChar(const std::string& line, size_t& position, char expected)
{
    if (position > line.size() || position >= line.size() || line[position] != expected) return false;
    ++position;
    return true;
}

bool matchLiteral(const std::string& line, size_t& position, const char* text)
{
    size_t length = std::strlen(text);
    if (position > line.size() || line.compare(position, length, text) != 0) return false;
    position += length;
    return true;
}

bool readTreeNumber(const std::string& line, size_t& position, std::string& token)
{
    size_t begin = position;
    while (position < line.size() &&
           (std::isdigit((unsigned char)line[position]) || line[position] == '-' || line[position] == '.'))
        ++position;
    if (position == begin) return false;
    token = line.substr(begin, position - begin);
    return true;
}

// Equivalent to TreeRegex: _Tree ( max ) ( min ), with [-\d.]+ tokens.
bool parseTreeLine(const std::string& line, std::string values[6])
{
    size_t searchFrom = 0;
    while (searchFrom <= line.size())
    {
        size_t relative = findCaseInsensitive(line.substr(searchFrom), "_Tree");
        if (relative == std::string::npos) return false;
        size_t at = searchFrom + relative;
        size_t position = at + 5;
        std::string candidate[6];

        skipWhitespace(line, position);
        if (matchChar(line, position, '('))
        {
            bool matched = true;
            for (int i = 0; i < 6; ++i)
            {
                skipWhitespace(line, position);
                if (!readTreeNumber(line, position, candidate[i])) { matched = false; break; }
                if (i == 2)
                {
                    skipWhitespace(line, position);
                    if (!matchChar(line, position, ')')) { matched = false; break; }
                    skipWhitespace(line, position);
                    if (!matchChar(line, position, '(')) { matched = false; break; }
                }
                else if (i != 5 && !skipWhitespaceRequired(line, position))
                {
                    matched = false;
                    break;
                }
            }
            if (matched)
            {
                skipWhitespace(line, position);
                if (matchChar(line, position, ')'))
                {
                    for (int i = 0; i < 6; ++i) values[i] = candidate[i];
                    return true;
                }
            }
        }
        searchFrom = at + 5;
    }
    return false;
}

// Equivalent to NodeRegex: (?<!\d)(\d+)\s*\(\s*Count:(\d+)\s+File:\s*"([^"]+)".
bool parseNodeLine(const std::string& line, std::string& nodeId, std::string& countValue,
                   std::string& relativeFile)
{
    size_t position = 0;
    while (position < line.size())
    {
        if (!std::isdigit((unsigned char)line[position]) ||
            (position > 0 && std::isdigit((unsigned char)line[position - 1])))
        {
            ++position;
            continue;
        }

        size_t idBegin = position;
        while (position < line.size() && std::isdigit((unsigned char)line[position])) ++position;
        size_t idEnd = position;
        size_t probe = position;

        skipWhitespace(line, probe);
        if (!matchChar(line, probe, '(')) continue;
        skipWhitespace(line, probe);
        if (!matchLiteral(line, probe, "Count:")) continue;
        size_t countBegin = probe;
        while (probe < line.size() && std::isdigit((unsigned char)line[probe])) ++probe;
        if (probe == countBegin) continue;
        size_t countEnd = probe;
        if (!skipWhitespaceRequired(line, probe)) continue;
        if (!matchLiteral(line, probe, "File:")) continue;
        skipWhitespace(line, probe);
        if (!matchChar(line, probe, '"')) continue;
        size_t fileBegin = probe;
        while (probe < line.size() && line[probe] != '"') ++probe;
        if (probe >= line.size() || probe == fileBegin) continue;

        nodeId = line.substr(idBegin, idEnd - idBegin);
        countValue = line.substr(countBegin, countEnd - countBegin);
        relativeFile = line.substr(fileBegin, probe - fileBegin);
        return true;
    }
    return false;
}

long long countEdgeWisePoints(const std::string& path)
{
    uint64_t length = fileLength(path);
    if (length < 4) throw PclError(truncated("cluster count"));
    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
    if (!in) throw PclError("Cannot open point cloud file: " + path);

    unsigned char header[4];
    readExactly(in, header, sizeof(header), "cluster count");
    uint32_t clusterCount = readU32(header, true);
    uint64_t position = 4;
    long long total = 0;

    for (uint32_t c = 0; c < clusterCount; ++c)
    {
        if (length - position < EDGEWISE_CLUSTER_HEADER_SIZE)
            throw PclError(truncated("cluster header"));
        unsigned char clusterHeader[EDGEWISE_CLUSTER_HEADER_SIZE];
        readExactly(in, clusterHeader, sizeof(clusterHeader), "cluster header");
        position += sizeof(clusterHeader);

        int32_t count = (int32_t)readU32(clusterHeader + 12, true);
        if (count < 0) throw PclError(corrupt("negative cluster point count"));
        uint64_t bytes = (uint64_t)count * EDGEWISE_POINT_SIZE;
        if (bytes > length - position) throw PclError(truncated("cluster point data"));
        seekTo(in, position + bytes);
        position += bytes;

        if (total > std::numeric_limits<long long>::max() - (long long)count)
            throw PclError(corrupt("cluster point count is out of range"));
        total += count;
    }
    return total;
}

class EdgeWiseScan : public Scan
{
public:
    EdgeWiseScan(const std::string& id, const std::string& name, long long pointCount,
                 const std::string& filePath, uint64_t fileSize)
        : _filePath(filePath), _fileSize(fileSize)
    {
        this->id = id;
        this->name = name;
        this->pointCount = pointCount;
        this->hasColors = false;
        this->hasNormals = false;
        this->hasIntensities = false;
    }

    virtual void readPoints(std::vector<Point>& result, const ReadOptions& options) const
    {
        if (options.maxPoints == 0) return;
        long long target = options.maxPoints >= 0 ? options.maxPoints :
            std::numeric_limits<long long>::max();
        long long produced = 0;
        unsigned int step = options.subsampleStep == 0 ? 1u : options.subsampleStep;
        double scale = options.edgeWiseCoordinateScale;

        std::ifstream in(_filePath.c_str(), std::ios::in | std::ios::binary);
        if (!in) throw PclError("Cannot open point cloud file: " + _filePath);
        if (_fileSize < 4) throw PclError(truncated("cluster count"));

        unsigned char countBytes[4];
        readExactly(in, countBytes, sizeof(countBytes), "cluster count");
        uint32_t clusterCount = readU32(countBytes, true);
        uint64_t position = 4;
        std::vector<unsigned char> chunk(EDGEWISE_CHUNK_POINTS * EDGEWISE_POINT_SIZE);

        for (uint32_t c = 0; c < clusterCount && produced < target; ++c)
        {
            if (_fileSize - position < EDGEWISE_CLUSTER_HEADER_SIZE)
                throw PclError(truncated("cluster header"));
            unsigned char clusterHeader[EDGEWISE_CLUSTER_HEADER_SIZE];
            readExactly(in, clusterHeader, sizeof(clusterHeader), "cluster header");
            position += sizeof(clusterHeader);

            float cx = readF32(clusterHeader, true);
            float cy = readF32(clusterHeader + 4, true);
            float cz = readF32(clusterHeader + 8, true);
            int32_t localCount = (int32_t)readU32(clusterHeader + 12, true);
            if (!finite((double)cx) || !finite((double)cy) || !finite((double)cz))
                throw PclError(corrupt("cluster centre is not finite"));
            if (localCount < 0) throw PclError(corrupt("negative cluster point count"));
            if ((uint64_t)localCount * EDGEWISE_POINT_SIZE > _fileSize - position)
                throw PclError(truncated("cluster point data"));

            uint64_t index = 0;
            int remaining = localCount;
            while (remaining > 0 && produced < target)
            {
                size_t n = (size_t)std::min(remaining, EDGEWISE_CHUNK_POINTS);
                readExactly(in, &chunk[0], n * EDGEWISE_POINT_SIZE, "cluster point data");
                position += n * EDGEWISE_POINT_SIZE;
                remaining -= (int)n;

                for (size_t i = 0; i < n; ++i)
                {
                    if (index++ % step != 0) continue;
                    const unsigned char* record = &chunk[i * EDGEWISE_POINT_SIZE];
                    int16_t dx = (int16_t)readU16(record, true);
                    int16_t dy = (int16_t)readU16(record + 2, true);
                    int16_t dz = (int16_t)readU16(record + 4, true);

                    Point point;
                    point.position = Vec3((double)cx + (double)dx * scale,
                                          (double)cy + (double)dy * scale,
                                          (double)cz + (double)dz * scale);
                    if (options.applyTransform) point.position = transform.apply(point.position);
                    point.index = (uint64_t)produced;
                    result.push_back(point);
                    ++produced;
                    if (produced >= target) return;
                }
            }
        }
    }

private:
    std::string _filePath;
    uint64_t _fileSize;
};

void resolveSbfPaths(const std::string& path, std::string& dataPath, std::string& companionPath)
{
    dataPath.clear();
    companionPath.clear();
    std::string ext = extensionOf(path);

    if (ext == ".sbf")
    {
        companionPath = path;
        std::string candidate1 = path + ".data";
        std::string candidate2 = replaceExtension(path, ".data");
        if (fileExists(candidate1)) dataPath = candidate1;
        else if (fileExists(candidate2)) dataPath = candidate2;
        else throw PclError("Companion SBF data file not found for '" + path +
                            "'. Looked for '" + candidate1 + "' and '" + candidate2 + "'.");
    }
    else if (endsWithIgnoreCase(path, ".sbf.data"))
    {
        dataPath = path;
        std::string candidate = path.substr(0, path.size() - 5);
        if (fileExists(candidate)) companionPath = candidate;
    }
    else if (ext == ".data")
    {
        dataPath = path;
        std::string candidate = replaceExtension(path, ".sbf");
        if (fileExists(candidate)) companionPath = candidate;
    }
    else
    {
        std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
        unsigned char head[5] = { 0, 0, 0, 0, 0 };
        size_t got = 0;
        if (in)
        {
            in.read((char*)head, sizeof(head));
            got = (size_t)in.gcount();
        }
        bool textHeader = got >= 5 && head[0] == '[' && head[1] == 'S' && head[2] == 'B' &&
                          head[3] == 'F' && head[4] == ']';
        if (textHeader)
        {
            companionPath = path;
            std::string candidate1 = path + ".data";
            std::string candidate2 = path + ".sbf.data";
            if (fileExists(candidate1)) dataPath = candidate1;
            else if (fileExists(candidate2)) dataPath = candidate2;
            else throw PclError("Companion SBF data file not found for '" + path + "'.");
        }
        else
        {
            dataPath = path;
            std::string candidate1 = replaceExtension(path, ".sbf");
            std::string candidate2 = path + ".sbf";
            if (fileExists(candidate1)) companionPath = candidate1;
            else if (fileExists(candidate2)) companionPath = candidate2;
        }
    }
}

std::vector<std::string> splitTrimmed(const std::string& value, char delimiter)
{
    std::vector<std::string> result;
    size_t begin = 0;
    for (size_t i = 0; i <= value.size(); ++i)
    {
        if (i == value.size() || value[i] == delimiter)
        {
            std::string part = trim(value.substr(begin, i - begin));
            if (!part.empty()) result.push_back(part);
            begin = i + 1;
        }
    }
    return result;
}

std::vector<std::string> splitTrimmedAny(const std::string& value, const char* delimiters)
{
    std::vector<std::string> result;
    size_t begin = 0;
    for (size_t i = 0; i <= value.size(); ++i)
    {
        bool boundary = i == value.size();
        if (!boundary)
        {
            for (const char* d = delimiters; *d; ++d)
                if (value[i] == *d) { boundary = true; break; }
        }
        if (boundary)
        {
            std::string part = trim(value.substr(begin, i - begin));
            if (!part.empty()) result.push_back(part);
            begin = i + 1;
        }
    }
    return result;
}

struct SbfCompanion
{
    bool hasPoints, hasSfCount;
    long long points;
    int sfCount;
    Vec3 globalShift;
    double globalScale;
    std::vector<std::string> sfNames;
    SbfCompanion() : hasPoints(false), hasSfCount(false), points(0), sfCount(0), globalScale(1.0) {}
};

SbfCompanion readSbfCompanion(const std::string& path)
{
    SbfCompanion result;
    if (fileLength(path) > SBF_MAX_COMPANION_BYTES)
        throw PclError(corrupt("Companion SBF header file '" + path +
                               "' exceeds maximum allowed size."));

    std::string text = readTextFile(path, (size_t)SBF_MAX_COMPANION_BYTES);
    std::istringstream in(text);
    std::string line;
    bool sectionFound = false;

    while (readAsciiLine(in, line))
    {
        std::string value = trim(line);
        if (value.empty() || value[0] == '#' || value[0] == ';') continue;
        if (lowerCase(value) == "[sbf]")
        {
            sectionFound = true;
            continue;
        }
        if (!sectionFound) continue;
        if (value[0] == '[' && value[value.size() - 1] == ']') break;

        size_t equal = value.find('=');
        if (equal == std::string::npos || equal == 0) continue;
        std::string key = trim(value.substr(0, equal));
        std::string val = trim(value.substr(equal + 1));
        std::string lowerKey = lowerCase(key);

        if (lowerKey == "points")
        {
            unsigned long long parsed = 0;
            if (!allDigits(val) || !parseUnsigned(val, parsed) ||
                parsed > (unsigned long long)std::numeric_limits<long long>::max())
                throw PclError(corrupt("Invalid Points value '" + val + "' in companion file '" +
                                       path + "'."));
            result.points = (long long)parsed;
            result.hasPoints = true;
        }
        else if (lowerKey == "globalshift")
        {
            std::vector<std::string> parts = splitTrimmed(val, ',');
            if (parts.size() != 3) parts = splitTrimmedAny(val, " \t;");
            double sx = 0.0, sy = 0.0, sz = 0.0;
            if (parts.size() != 3 || !parseDouble(parts[0], sx) ||
                !parseDouble(parts[1], sy) || !parseDouble(parts[2], sz))
                throw PclError(corrupt("Invalid GlobalShift value '" + val +
                                       "' in companion file '" + path + "'."));
            result.globalShift = Vec3(sx, sy, sz);
        }
        else if (lowerKey == "globalscale")
        {
            double scale = 0.0;
            if (!parseDouble(val, scale) || !finite(scale) || scale <= 0.0)
                throw PclError(corrupt("Invalid GlobalScale value '" + val +
                                       "' in companion file '" + path + "'."));
            result.globalScale = scale;
        }
        else if (lowerKey == "sfcount")
        {
            unsigned long long parsed = 0;
            if (!allDigits(val) || !parseUnsigned(val, parsed) ||
                parsed > (unsigned long long)SBF_MAX_SCALAR_FIELDS)
                throw PclError(corrupt("Invalid SFCount value '" + val +
                                       "' in companion file '" + path + "'."));
            result.sfCount = (int)parsed;
            result.hasSfCount = true;
        }
        else if (lowerKey.size() > 2 && lowerKey.substr(0, 2) == "sf")
        {
            std::string indexText = lowerKey.substr(2);
            unsigned long long parsed = 0;
            if (!allDigits(indexText) || !parseUnsigned(indexText, parsed) || parsed == 0 ||
                parsed > (unsigned long long)SBF_MAX_SCALAR_FIELDS)
                throw PclError(corrupt("Invalid scalar field index in companion file '" +
                                       path + "'."));
            size_t index = (size_t)parsed;
            while (result.sfNames.size() < index) result.sfNames.push_back(std::string());
            result.sfNames[index - 1] = val;
        }
    }

    if (!sectionFound)
        throw PclError(corrupt("Companion SBF header file '" + path +
                               "' missing [SBF] section header."));
    return result;
}

struct SbfHeader
{
    std::string dataPath, companionPath;
    long long pointCount;
    int sfCount, recordSize;
    std::vector<std::string> names;
    Vec3 globalShift;
    double globalScale;
    bool bigEndian;
    int intensityIdx, redIdx, greenIdx, blueIdx, alphaIdx, nxIdx, nyIdx, nzIdx;
    bool hasColors, hasIntensities, hasNormals;
    Transform transform;
    SbfHeader() : pointCount(0), sfCount(0), recordSize(0), globalScale(1.0), bigEndian(true),
                  intensityIdx(-1), redIdx(-1), greenIdx(-1), blueIdx(-1), alphaIdx(-1),
                  nxIdx(-1), nyIdx(-1), nzIdx(-1), hasColors(false), hasIntensities(false),
                  hasNormals(false) {}
};

void setChannelIndex(int& index, int candidate)
{
    if (index < 0) index = candidate;
}

void mapSbfChannels(SbfHeader& header)
{
    for (size_t i = 0; i < header.names.size(); ++i)
    {
        std::string name = lowerCase(header.names[i]);
        if (name == "i" || name == "intensity" || name == "scalar_intensity" ||
            name == "reflectance" || name == "scalar" || name == "intensities")
            setChannelIndex(header.intensityIdx, (int)i);
        else if (name == "r" || name == "red" || name == "diffuse_r" || name == "color_r")
            setChannelIndex(header.redIdx, (int)i);
        else if (name == "g" || name == "green" || name == "diffuse_g" || name == "color_g")
            setChannelIndex(header.greenIdx, (int)i);
        else if (name == "b" || name == "blue" || name == "diffuse_b" || name == "color_b")
            setChannelIndex(header.blueIdx, (int)i);
        else if (name == "a" || name == "alpha" || name == "diffuse_a" || name == "color_a")
            setChannelIndex(header.alphaIdx, (int)i);
        else if (name == "nx" || name == "norm_x" || name == "normx" ||
                 name == "normal_x" || name == "normalx")
            setChannelIndex(header.nxIdx, (int)i);
        else if (name == "ny" || name == "norm_y" || name == "normy" ||
                 name == "normal_y" || name == "normaly")
            setChannelIndex(header.nyIdx, (int)i);
        else if (name == "nz" || name == "norm_z" || name == "normz" ||
                 name == "normal_z" || name == "normalz")
            setChannelIndex(header.nzIdx, (int)i);
    }

    if (header.intensityIdx < 0 && header.sfCount == 1 && header.redIdx < 0 && header.nxIdx < 0)
        header.intensityIdx = 0;
    header.hasColors = header.redIdx >= 0 && header.greenIdx >= 0 && header.blueIdx >= 0;
    header.hasIntensities = header.intensityIdx >= 0;
    header.hasNormals = header.nxIdx >= 0 && header.nyIdx >= 0 && header.nzIdx >= 0;
}

SbfHeader readSbfHeader(const std::string& dataPath, const std::string& companionPath,
                        uint64_t dataLength)
{
    SbfCompanion companion;
    if (!companionPath.empty()) companion = readSbfCompanion(companionPath);

    if (dataLength < SBF_HEADER_SIZE)
        throw PclError(truncated("SBF data file '" + dataPath +
                                 "' is smaller than the required 64-byte header."));
    std::ifstream in(dataPath.c_str(), std::ios::in | std::ios::binary);
    if (!in) throw PclError("Cannot open point cloud file: " + dataPath);
    unsigned char header[SBF_HEADER_SIZE];
    readExactly(in, header, sizeof(header), "64-byte header from SBF data file");

    if (header[0] != 0x2a || header[1] != 0x2a)
        throw PclError(corrupt("SBF data file '" + dataPath +
                               "' has invalid magic bytes; expected 0x2A, 0x2A ('**')."));

    uint64_t countBE = readU64(header + 2, false);
    uint16_t fieldsBE = readU16(header + 10, false);
    uint64_t countLE = readU64(header + 2, true);
    uint16_t fieldsLE = readU16(header + 10, true);
    int64_t recordBE = 12 + 4 * (int64_t)fieldsBE;
    int64_t recordLE = 12 + 4 * (int64_t)fieldsLE;
    uint64_t maxCountBE = (uint64_t)((std::numeric_limits<long long>::max() -
                                      (long long)SBF_HEADER_SIZE) / recordBE);
    uint64_t maxCountLE = (uint64_t)((std::numeric_limits<long long>::max() -
                                      (long long)SBF_HEADER_SIZE) / recordLE);
    bool beMatches = fieldsBE <= SBF_MAX_SCALAR_FIELDS && countBE <= maxCountBE &&
                     dataLength <= (uint64_t)std::numeric_limits<long long>::max() &&
                     SBF_HEADER_SIZE + countBE * (uint64_t)recordBE == dataLength;
    bool leMatches = fieldsLE <= SBF_MAX_SCALAR_FIELDS && countLE <= maxCountLE &&
                     dataLength <= (uint64_t)std::numeric_limits<long long>::max() &&
                     SBF_HEADER_SIZE + countLE * (uint64_t)recordLE == dataLength;

    SbfHeader result;
    // A tie between the two interpretations deliberately stays big-endian.
    if (!beMatches && leMatches)
    {
        result.bigEndian = false;
        result.pointCount = (long long)countLE;
        result.sfCount = fieldsLE;
    }
    else
    {
        result.bigEndian = true;
        result.pointCount = (long long)countBE;
        result.sfCount = fieldsBE;
    }
    result.dataPath = dataPath;
    result.companionPath = companionPath;
    result.globalShift = companion.globalShift;
    result.globalScale = companion.globalScale;
    result.recordSize = 12 + 4 * result.sfCount;

    if (result.sfCount > SBF_MAX_SCALAR_FIELDS)
        throw PclError(unsupported("SBF scalar field count " + countText(result.sfCount) +
                                   " exceeds maximum supported (1024)."));

    int64_t signedLength = (int64_t)dataLength;
    int64_t maxPoints = (signedLength - (int64_t)SBF_HEADER_SIZE) / result.recordSize;
    if (result.pointCount > maxPoints)
        throw PclError(truncated("SBF data file '" + dataPath + "' truncated: declares " +
                                 countText(result.pointCount) + " points, but file only has capacity for " +
                                 countText(maxPoints) + " points."));
    int64_t expected = (int64_t)SBF_HEADER_SIZE + result.pointCount * result.recordSize;
    if (signedLength < expected)
        throw PclError(truncated("SBF data file '" + dataPath + "' is truncated; length is " +
                                 countText(signedLength) + " bytes, expected " +
                                 countText(expected) + " bytes."));
    if (signedLength > expected)
        throw PclError(corrupt("SBF data file '" + dataPath + "' length " +
                               countText(signedLength) + " bytes exceeds declared length " +
                               countText(expected) + " bytes."));

    if (companion.hasPoints && companion.points != result.pointCount)
        throw PclError(corrupt("SBF companion file declares " + countText(companion.points) +
                               " points, but binary data declares " +
                               countText(result.pointCount) + " points."));
    if (companion.hasSfCount && companion.sfCount != result.sfCount)
        throw PclError(corrupt("SBF companion file declares " + countText(companion.sfCount) +
                               " scalar fields, but binary data declares " +
                               countText(result.sfCount) + " fields."));

    for (int i = 0; i < result.sfCount; ++i)
    {
        if ((size_t)i < companion.sfNames.size() && !trim(companion.sfNames[i]).empty())
            result.names.push_back(trim(companion.sfNames[i]));
        else
            result.names.push_back("SF" + countText(i + 1));
    }
    mapSbfChannels(result);

    // P_global = P_local / globalScale - globalShift. Normals use the same matrix/scale.
    result.transform.translation = Vec3(-result.globalShift.x, -result.globalShift.y,
                                        -result.globalShift.z);
    double inverse = 1.0 / result.globalScale;
    result.transform.scale = Vec3(inverse, inverse, inverse);
    return result;
}

std::string resolveSbfScanName(const std::string& path)
{
    std::string name = fileNameOf(path);
    if (endsWithIgnoreCase(name, ".sbf.data")) return name.substr(0, name.size() - 9);
    return stemName(name);
}

class SbfScan : public Scan
{
public:
    SbfScan(const std::string& id, const std::string& name, const SbfHeader& header)
        : _header(header)
    {
        this->id = id;
        this->name = name;
        this->pointCount = header.pointCount;
        this->hasColors = header.hasColors;
        this->hasIntensities = header.hasIntensities;
        this->hasNormals = header.hasNormals;
        this->transform = header.transform;

        properties["TotalPoints"] = countText(header.pointCount);
        properties["ScalarFieldCount"] = countText(header.sfCount);
        if (!header.names.empty())
        {
            std::string joined;
            for (size_t i = 0; i < header.names.size(); ++i)
            {
                if (i) joined += ", ";
                joined += header.names[i];
            }
            properties["ScalarFields"] = joined;
        }
        properties["GlobalShift"] = fixed6(header.globalShift.x) + ", " +
                                    fixed6(header.globalShift.y) + ", " +
                                    fixed6(header.globalShift.z);
        properties["GlobalScale"] = numberText(header.globalScale);
        properties["Endianness"] = header.bigEndian ? "BigEndian" : "LittleEndian";
        for (int i = 0; i < header.sfCount; ++i)
            properties["SF" + countText(i + 1)] = header.names[i];
    }

    virtual void readPoints(std::vector<Point>& result, const ReadOptions& options) const
    {
        if (options.maxPoints == 0 || _header.pointCount <= 0) return;
        long long target = options.maxPoints >= 0 ?
            std::min(options.maxPoints, _header.pointCount) : _header.pointCount;
        if (target <= 0) return;
        unsigned int step = options.subsampleStep == 0 ? 1u : options.subsampleStep;

        std::ifstream in(_header.dataPath.c_str(), std::ios::in | std::ios::binary);
        if (!in) throw PclError("Cannot open point cloud file: " + _header.dataPath);
        seekTo(in, SBF_HEADER_SIZE);

        int recordSize = _header.recordSize;
        std::vector<unsigned char> rawBuffer((size_t)SBF_BATCH_RECORDS * (size_t)recordSize);
        std::vector<float> scalarBuffer((size_t)_header.sfCount);
        long long pointIndex = 0, produced = 0;
        long long remaining = _header.pointCount;

        while (remaining > 0)
        {
            size_t toRead = (size_t)std::min<long long>(SBF_BATCH_RECORDS, remaining);
            size_t bytesToRead = toRead * (size_t)recordSize;
            readExactly(in, &rawBuffer[0], bytesToRead,
                        "SBF point records before the end of the data file");

            for (size_t p = 0; p < toRead; ++p)
            {
                ++pointIndex;
                if ((pointIndex - 1) % (long long)step != 0) continue;
                const unsigned char* record = &rawBuffer[p * (size_t)recordSize];

                float x = readF32(record, !_header.bigEndian);
                float y = readF32(record + 4, !_header.bigEndian);
                float z = readF32(record + 8, !_header.bigEndian);
                if (!finite((double)x) || !finite((double)y) || !finite((double)z)) continue;

                for (int s = 0; s < _header.sfCount; ++s)
                    scalarBuffer[s] = readF32(record + 12 + s * 4, !_header.bigEndian);

                Point point;
                point.position = Vec3(x, y, z);
                if (_header.hasIntensities)
                {
                    point.intensity = scalarBuffer[_header.intensityIdx];
                    point.hasIntensity = true;
                }
                if (_header.hasColors)
                {
                    point.color = Color(clampByte(scalarBuffer[_header.redIdx]),
                                        clampByte(scalarBuffer[_header.greenIdx]),
                                        clampByte(scalarBuffer[_header.blueIdx]),
                                        _header.alphaIdx >= 0 ?
                                            clampByte(scalarBuffer[_header.alphaIdx]) : (uint8_t)255);
                    point.hasColor = true;
                }
                if (_header.hasNormals)
                {
                    float nx = scalarBuffer[_header.nxIdx];
                    float ny = scalarBuffer[_header.nyIdx];
                    float nz = scalarBuffer[_header.nzIdx];
                    if (finite((double)nx) && finite((double)ny) && finite((double)nz))
                    {
                        point.normal = Vec3(nx, ny, nz);
                        point.hasNormal = true;
                    }
                }
                if (options.applyTransform && !transform.isIdentity())
                {
                    point.position = transform.apply(point.position);
                    if (point.hasNormal) point.normal = transform.applyVector(point.normal);
                }
                point.index = (uint64_t)produced;
                result.push_back(point);
                ++produced;
                if (produced >= target) return;
            }
            remaining -= (long long)toRead;
        }
    }

private:
    SbfHeader _header;
};

struct CcArrayHeader
{
    uint64_t type;
    unsigned char components;
    uint32_t count;
    CcArrayHeader() : type(0), components(0), count(0) {}
};

struct CcColorFooter
{
    double matrix[16];
    bool hasMatrix;
    CcColorFooter() : hasMatrix(false)
    {
        for (int i = 0; i < 16; ++i) matrix[i] = 0.0;
    }
};

int readCcArrayFlag(std::ifstream& in, const std::string& attribute)
{
    int value = in.get();
    if (value == std::char_traits<char>::eof())
        throw PclError(truncated("CC BIN " + attribute + " array flag"));
    if (value != 0 && value != 1)
        throw PclError(corrupt("CC BIN " + attribute + " array flag is invalid."));
    return value;
}

bool readCcArrayHeader(std::ifstream& in, uint64_t fileLength, const std::string& attribute,
                       CcArrayHeader& header)
{
    unsigned char raw[16];
    readExactly(in, raw, sizeof(raw), ("CC BIN " + attribute + " array header").c_str());
    uint32_t nameLength = readU32(raw + 12, false);
    if (nameLength > 500 || (nameLength & 1u) != 0)
        throw PclError(corrupt("CC BIN " + attribute + " array name has an invalid byte length."));
    skipChecked(in, nameLength, fileLength, ("CC BIN " + attribute + " array name").c_str());

    unsigned char properties[13];
    readExactly(in, properties, sizeof(properties),
                ("CC BIN " + attribute + " array properties").c_str());
    header.type = readU64(raw, true);
    header.components = properties[8];
    header.count = readU32(properties + 9, true);
    return true;
}

CcColorFooter readCcColorFooter(std::ifstream& in, uint32_t version)
{
    CcColorFooter result;
    bool shortFooter = version == 41 || version == 42;
    size_t footerSize = shortFooter ? CC_BIN_FOOTER_PREFIX : CC_BIN_FOOTER_WITH_MATRIX;
    std::vector<unsigned char> footer(footerSize);
    readExactly(in, &footer[0], footerSize, "CC BIN color array footer");
    if (shortFooter) return result;

    bool identity = true;
    for (int i = 0; i < 16; ++i)
    {
        float value = readF32(&footer[CC_BIN_FOOTER_PREFIX + i * sizeof(float)], true);
        if (!finite((double)value))
            throw PclError(corrupt("CC BIN has a non-finite coordinate matrix."));
        result.matrix[i] = value;
        double expected = (i % 5 == 0) ? 1.0 : 0.0;
        identity = identity && (std::fabs((double)value - expected) <= 1e-6);
    }
    result.hasMatrix = !identity;
    return result;
}

uint64_t readCcNormalOffset(std::ifstream& in, uint64_t fileLength, uint32_t version,
                            uint32_t pointCount)
{
    if (readCcArrayFlag(in, "normal") == 0) return CC_NO_OFFSET;
    bool shortFooter = version == 41 || version == 42;
    if (!shortFooter && version != 50)
        throw PclError(unsupported("CC BIN normals in version " + countText(version) + "."));

    CcArrayHeader header;
    readCcArrayHeader(in, fileLength, "normal", header);
    if (header.type != 0x40000012ULL || header.components != 1)
        throw PclError(unsupported("CC BIN normal array encoding."));
    if (header.count != pointCount)
        throw PclError(corrupt("CC BIN normal count " + countText(header.count) +
                               " does not match point count " + countText(pointCount) + "."));

    uint64_t offset = positionOf(in);
    uint64_t footerSize = shortFooter ? CC_BIN_FOOTER_PREFIX : CC_BIN_FOOTER_WITH_MATRIX;
    uint64_t bytes = (uint64_t)pointCount * 4 + footerSize;
    if (offset > fileLength || bytes > fileLength - offset)
        throw PclError(truncated("CC BIN normal array data or footer"));
    seekTo(in, offset + bytes);
    return offset;
}

void readCcScalarBytes(std::ifstream& in, unsigned char* destination, size_t count)
{
    readExactly(in, destination, count, "CC BIN scalar field header or metadata");
}

void skipCcScalarBytes(std::ifstream& in, uint64_t count, uint64_t fileLength)
{
    skipChecked(in, count, fileLength, "CC BIN scalar field data or metadata");
}

void skipCcScalarMetadata(std::ifstream& in, uint64_t fileLength)
{
    skipCcScalarBytes(in, 52, fileLength);
    int hasPalette = in.get();
    if (hasPalette == std::char_traits<char>::eof())
        throw PclError(truncated("CC BIN scalar field metadata"));
    if (hasPalette != 0 && hasPalette != 1)
        throw PclError(corrupt("CC BIN scalar field palette flag is invalid."));

    if (hasPalette == 1)
    {
        unsigned char word[4];
        for (int i = 0; i < 2; ++i)
        {
            readCcScalarBytes(in, word, sizeof(word));
            uint32_t byteLength = readU32(word, false);
            if (byteLength == std::numeric_limits<uint32_t>::max()) continue;
            if (byteLength > 4096 || (byteLength & 1u) != 0)
                throw PclError(corrupt("CC BIN scalar field palette string has an invalid byte length."));
            skipCcScalarBytes(in, byteLength, fileLength);
        }

        skipCcScalarBytes(in, 18, fileLength);
        readCcScalarBytes(in, word, sizeof(word));
        uint32_t steps = readU32(word, true);
        if (steps > 4096)
            throw PclError(unsupported("CC BIN scalar field palette exceeds 4096 steps."));
        skipCcScalarBytes(in, (uint64_t)steps * 19, fileLength);
    }
    skipCcScalarBytes(in, 16, fileLength);
}

Transform createCcTransform(double scale, const Vec3& translation, const double* matrix)
{
    Transform result;
    double inverse = 1.0 / scale;
    double combined[16];
    bool haveCombined = false;
    if (matrix && finite(inverse))
    {
        for (int i = 0; i < 12; ++i) combined[i] = inverse * matrix[i];
        combined[3] += translation.x;
        combined[7] += translation.y;
        combined[11] += translation.z;
        combined[15] = 1.0;
        haveCombined = true;
        for (int i = 0; i < 16; ++i)
            if (!finite(combined[i])) { haveCombined = false; break; }
    }

    if (!finite(inverse) || !haveCombined)
    {
        result.uniformScaleDivisor = scale;
        result.translation = translation;
        if (matrix)
        {
            result.hasMatrix = true;
            std::memcpy(result.matrix, matrix, sizeof(result.matrix));
        }
        return result;
    }

    result.translation = translation;
    if (matrix)
    {
        result.hasMatrix = true;
        std::memcpy(result.matrix, combined, sizeof(result.matrix));
    }
    else
    {
        result.scale = Vec3(inverse, inverse, inverse);
    }
    return result;
}

Vec3 decodeCcNormal(uint32_t code)
{
    if (code == CC_ZERO_NORMAL_CODE) return Vec3();

    int x = 0, y = 0, z = 0;
    int step = 1 << CC_NORMAL_LEVELS;
    for (int bit = 2 * (CC_NORMAL_LEVELS - 1); bit >= 0; bit -= 2)
    {
        step /= 2;
        switch ((code >> bit) & 3u)
        {
        case 0: x += step; break;
        case 1: y += step; break;
        case 2: z += step; break;
        default:
            x += step; y += step; z += step; step = -step; break;
        }
    }
    x = 2 * x + step;
    y = 2 * y + step;
    z = 2 * z + step;
    uint32_t signs = code >> (2 * CC_NORMAL_LEVELS);
    if (signs & 4u) x = -x;
    if (signs & 2u) y = -y;
    if (signs & 1u) z = -z;
    double length = std::sqrt((double)x * x + (double)y * y + (double)z * z);
    return Vec3((double)x / length, (double)y / length, (double)z / length);
}

class CcBinScan : public Scan
{
public:
    CcBinScan(const std::string& filePath, const std::string& id, const std::string& name,
              long long pointCount, uint64_t pointOffset, bool hasColors,
              uint64_t colorOffset, unsigned char colorChannels, uint64_t normalOffset,
              uint64_t intensityOffset, uint64_t intensityCount, double shiftX, double shiftY,
              double shiftZ, double scale, const Transform& transform,
              bool hasNormalTransform, const Transform& normalTransform,
              const std::map<std::string, std::string>& entityProperties)
        : _filePath(filePath), _pointOffset(pointOffset), _colorOffset(colorOffset),
          _colorChannels(colorChannels), _normalOffset(normalOffset),
          _intensityOffset(intensityOffset), _intensityCount(intensityCount),
          _shiftX(shiftX), _shiftY(shiftY), _shiftZ(shiftZ), _scale(scale),
          _hasNormalTransform(hasNormalTransform), _normalTransform(normalTransform)
    {
        this->id = id;
        this->name = name;
        this->pointCount = pointCount;
        this->hasColors = hasColors;
        this->hasNormals = normalOffset != CC_NO_OFFSET;
        this->hasIntensities = intensityCount > 0;
        this->transform = transform;

        properties["TotalPoints"] = countText(pointCount);
        properties["HasColors"] = hasColors ? "true" : "false";
        properties["HasNormals"] = this->hasNormals ? "true" : "false";
        properties["HasIntensity"] = this->hasIntensities ? "true" : "false";
        properties["GlobalShift"] = fixed6(shiftX) + ", " + fixed6(shiftY) + ", " + fixed6(shiftZ);
        properties["GlobalScale"] = numberText(scale);
        for (std::map<std::string, std::string>::const_iterator it = entityProperties.begin();
             it != entityProperties.end(); ++it)
            properties[it->first] = it->second;
    }

    virtual void readPoints(std::vector<Point>& result, const ReadOptions& options) const
    {
        if (this->pointCount <= 0 || options.maxPoints == 0) return;
        long long target = options.maxPoints >= 0 ?
            std::min(options.maxPoints, this->pointCount) : this->pointCount;
        if (target <= 0) return;
        unsigned int step = options.subsampleStep == 0 ? 1u : options.subsampleStep;

        std::ifstream in(_filePath.c_str(), std::ios::in | std::ios::binary);
        if (!in) throw PclError("Cannot open point cloud file: " + _filePath);
        std::vector<unsigned char> pointBuffer((size_t)CC_BIN_BATCH_RECORDS * 12);
        std::vector<unsigned char> colorBuffer;
        std::vector<unsigned char> normalBuffer;
        std::vector<unsigned char> intensityBuffer;
        if (this->hasColors)
            colorBuffer.resize((size_t)CC_BIN_BATCH_RECORDS * _colorChannels);
        if (this->hasNormals)
            normalBuffer.resize((size_t)CC_BIN_BATCH_RECORDS * 4);
        if (this->hasIntensities)
            intensityBuffer.resize((size_t)CC_BIN_BATCH_RECORDS * 4);

        long long produced = 0, pointIndex = 0;
        long long remaining = this->pointCount;
        while (remaining > 0 && produced < target)
        {
            size_t toRead = (size_t)std::min<long long>(CC_BIN_BATCH_RECORDS, remaining);
            seekTo(in, _pointOffset + (uint64_t)pointIndex * 12);
            readExactly(in, &pointBuffer[0], toRead * 12,
                        ("CC BIN file ended prematurely while reading point coordinates at index " +
                         countText(pointIndex)).c_str());

            if (this->hasColors)
            {
                seekTo(in, _colorOffset + (uint64_t)pointIndex * _colorChannels);
                readExactly(in, &colorBuffer[0], toRead * (size_t)_colorChannels,
                            ("CC BIN file ended prematurely while reading colors at index " +
                             countText(pointIndex)).c_str());
            }
            if (this->hasIntensities)
            {
                uint64_t available = 0;
                if (pointIndex < (long long)_intensityCount)
                    available = std::min<uint64_t>(_intensityCount - (uint64_t)pointIndex, toRead);
                if (available > 0)
                {
                    seekTo(in, _intensityOffset + (uint64_t)pointIndex * 4);
                    readExactly(in, &intensityBuffer[0], (size_t)available * 4,
                                ("CC BIN file ended prematurely while reading intensity at index " +
                                 countText(pointIndex)).c_str());
                }
            }
            if (this->hasNormals)
            {
                seekTo(in, _normalOffset + (uint64_t)pointIndex * 4);
                readExactly(in, &normalBuffer[0], toRead * 4,
                            ("CC BIN normal codes at index " + countText(pointIndex)).c_str());
            }

            for (size_t p = 0; p < toRead; ++p)
            {
                long long currentIndex = pointIndex + (long long)p;
                if (currentIndex % (long long)step != 0) continue;
                const unsigned char* raw = &pointBuffer[p * 12];
                float lx = readF32(raw, true);
                float ly = readF32(raw + 4, true);
                float lz = readF32(raw + 8, true);
                if (!finite((double)lx) || !finite((double)ly) || !finite((double)lz)) continue;

                Point point;
                if (this->hasColors)
                {
                    const unsigned char* color = &colorBuffer[p * (size_t)_colorChannels];
                    point.color = Color(color[0], color[1], color[2],
                                        _colorChannels >= 4 ? color[3] : (uint8_t)255);
                    point.hasColor = true;
                }
                if (this->hasIntensities && (uint64_t)currentIndex < _intensityCount)
                {
                    float value = readF32(&intensityBuffer[p * 4], true);
                    if (finite((double)value))
                    {
                        point.intensity = value;
                        point.hasIntensity = true;
                    }
                }

                Vec3 position(lx, ly, lz);
                if (options.applyTransform && !transform.isIdentity())
                {
                    position = transform.apply(position);
                    if (!finite(position)) continue;
                }
                point.position = position;

                if (this->hasNormals)
                {
                    uint32_t code = readU32(&normalBuffer[p * 4], true);
                    if (code > CC_ZERO_NORMAL_CODE)
                        throw PclError(corrupt("CC BIN normal code " + countText(code) +
                                               " is invalid at index " + countText(currentIndex) + "."));
                    Vec3 normal = decodeCcNormal(code);
                    if (options.applyTransform && _hasNormalTransform)
                        normal = _normalTransform.applyVector(normal);
                    point.normal = normal;
                    point.hasNormal = true;
                }

                point.index = (uint64_t)produced;
                result.push_back(point);
                ++produced;
                if (produced >= target) return;
            }
            pointIndex += (long long)toRead;
            remaining -= (long long)toRead;
        }
    }

private:
    std::string _filePath;
    uint64_t _pointOffset, _colorOffset, _normalOffset, _intensityOffset, _intensityCount;
    unsigned char _colorChannels;
    double _shiftX, _shiftY, _shiftZ, _scale;
    bool _hasNormalTransform;
    Transform _normalTransform;
};

bool tryParseCcPointCloud(std::ifstream& in, const std::string& filePath, uint64_t fileLength,
                          uint32_t version, uint64_t entityPos, long long scanIndex,
                          ScanPtr& scanOut, uint64_t& nextOffset)
{
    scanOut.reset();
    nextOffset = entityPos + 8;
    if (entityPos > fileLength || entityPos + 24 > fileLength) return false;

    seekTo(in, entityPos + 8);
    unsigned char head[8];
    if (!readIfAvailable(in, head, sizeof(head))) return false;
    // The id is read for layout validation only; the name length is big-endian.
    uint32_t nameLength = readU32(head + 4, false);
    if (nameLength == 0 || nameLength > 2000) return false;
    uint64_t position = positionOf(in);
    if (nameLength > fileLength - position) return false;

    std::vector<unsigned char> nameBytes(nameLength);
    if (!readIfAvailable(in, &nameBytes[0], nameLength)) return false;
    std::string name = utf16beToUtf8(&nameBytes[0], nameLength);

    unsigned char mapHead[8];
    if (!readIfAvailable(in, mapHead, sizeof(mapHead))) return false;
    uint32_t mapType = readU32(mapHead, true);
    uint32_t propertyCount = readU32(mapHead + 4, true);
    if (mapType != 2 || propertyCount > 1000) return false;

    std::map<std::string, std::string> properties;
    unsigned char lengthBytes[4], valueHead[5], stringLength[4];
    for (uint32_t p = 0; p < propertyCount; ++p)
    {
        if (!readIfAvailable(in, lengthBytes, sizeof(lengthBytes))) return false;
        uint32_t keyLength = readU32(lengthBytes, false);
        if (keyLength > 1000 || keyLength == 0) return false;
        position = positionOf(in);
        if (keyLength > fileLength - position) return false;
        std::vector<unsigned char> keyBytes(keyLength);
        if (!readIfAvailable(in, keyBytes.empty() ? NULL : &keyBytes[0], keyLength)) return false;
        std::string key = lowerCase(utf16beToUtf8(&keyBytes[0], keyLength));

        if (!readIfAvailable(in, valueHead, sizeof(valueHead))) return false;
        uint32_t valueType = readU32(valueHead, false);
        bool isNull = valueHead[4] != 0;

        if (valueType == 6)
        {
            unsigned char doubleBytes[8];
            if (!readIfAvailable(in, doubleBytes, sizeof(doubleBytes))) return false;
            if (!isNull)
                properties[key] = numberText(readF64(doubleBytes, false));
        }
        else if (valueType == 2 || valueType == 3)
        {
            unsigned char intBytes[4];
            if (!readIfAvailable(in, intBytes, sizeof(intBytes))) return false;
            if (!isNull)
                properties[key] = countText((int32_t)readU32(intBytes, false));
        }
        else if (valueType == 1)
        {
            int boolValue = in.get();
            if (boolValue == std::char_traits<char>::eof()) { in.clear(); return false; }
            if (!isNull) properties[key] = boolValue != 0 ? "true" : "false";
        }
        else if (valueType == 10)
        {
            if (!readIfAvailable(in, stringLength, sizeof(stringLength))) return false;
            uint32_t textLength = readU32(stringLength, false);
            if (textLength > 2000) return false;
            position = positionOf(in);
            if (textLength > fileLength - position) return false;
            std::vector<unsigned char> textBytes(textLength);
            if (!readIfAvailable(in, textBytes.empty() ? NULL : &textBytes[0], textLength)) return false;
            if (!isNull) properties[key] = utf16beToUtf8(textBytes.empty() ? NULL : &textBytes[0],
                                                         textLength);
        }
        else
        {
            return false;
        }
    }

    // 43 bytes: 8 flags, 3 x f64 shift, f64 scale, 3 marker bytes (last one is 3).
    unsigned char cloudHead[43];
    if (!readIfAvailable(in, cloudHead, sizeof(cloudHead)) || cloudHead[42] != 3) return false;
    double shiftX = readF64(cloudHead + 8, true);
    double shiftY = readF64(cloudHead + 16, true);
    double shiftZ = readF64(cloudHead + 24, true);
    double scale = readF64(cloudHead + 32, true);
    if (scale == 0.0 || !finite(scale) || !finite(shiftX) || !finite(shiftY) || !finite(shiftZ))
        throw PclError(corrupt("CC BIN has an invalid global shift or scale."));

    unsigned char countBytes[4];
    readExactly(in, countBytes, sizeof(countBytes),
                ("CC BIN point count for scan " + countText(scanIndex)).c_str());
    uint32_t pointCount = readU32(countBytes, true);
    if (pointCount == 0) return false;

    uint64_t pointStart = positionOf(in);
    uint64_t pointBytes = (uint64_t)pointCount * 12;
    if (pointStart > fileLength || pointBytes > fileLength - pointStart)
        throw PclError(truncated("CC BIN XYZ coordinates for scan " + countText(scanIndex) +
                                 " (" + countText(pointCount) + " declared points)"));
    nextOffset = pointStart + pointBytes;
    seekTo(in, nextOffset);

    bool hasColors = readCcArrayFlag(in, "color") != 0;
    uint64_t colorOffset = CC_NO_OFFSET;
    unsigned char channels = 3;
    CcColorFooter colorFooter;
    if (hasColors)
    {
        CcArrayHeader colorHeader;
        readCcArrayHeader(in, fileLength, "color", colorHeader);
        channels = colorHeader.components;
        if (channels != 3 && channels != 4)
            throw PclError("CC BIN unsupported color channels: " + countText(channels) + ".");
        if (colorHeader.count != pointCount)
            throw PclError("CC BIN color count " + countText(colorHeader.count) +
                           " does not match point count " + countText(pointCount) + ".");

        colorOffset = positionOf(in);
        uint64_t colorBytes = (uint64_t)colorHeader.count * channels;
        if (colorOffset > fileLength || colorBytes > fileLength - colorOffset)
            throw PclError("CC BIN RGB color data is truncated.");
        seekTo(in, colorOffset + colorBytes);
        colorFooter = readCcColorFooter(in, version);
    }

    uint64_t normalOffset = readCcNormalOffset(in, fileLength, version, pointCount);

    uint64_t intensityOffset = CC_NO_OFFSET, intensityCount = 0;
    unsigned char scalarCountBytes[4];
    readCcScalarBytes(in, scalarCountBytes, sizeof(scalarCountBytes));
    uint32_t fieldCount = readU32(scalarCountBytes, true);
    if (fieldCount >= 100)
        throw PclError(unsupported("CC BIN has 100 or more scalar fields."));

    std::vector<unsigned char> fieldHeader(261);
    for (uint32_t field = 0; field < fieldCount; ++field)
    {
        readCcScalarBytes(in, &fieldHeader[0], fieldHeader.size());
        uint32_t valueCount = readU32(&fieldHeader[257], true);
        uint64_t dataOffset = positionOf(in);
        skipCcScalarBytes(in, (uint64_t)valueCount * 4, fileLength);

        if (intensityOffset == CC_NO_OFFSET)
        {
            std::string fieldName((const char*)&fieldHeader[0], 256);
            while (!fieldName.empty() && fieldName[fieldName.size() - 1] == '\0')
                fieldName.erase(fieldName.size() - 1);
            if (lowerCase(fieldName) == "intensity")
            {
                intensityOffset = dataOffset;
                intensityCount = valueCount;
            }
        }
        if (field + 1 < fieldCount) skipCcScalarMetadata(in, fileLength);
    }

    Vec3 translation(-shiftX, -shiftY, -shiftZ);
    const double* matrix = colorFooter.hasMatrix ? colorFooter.matrix : NULL;
    Transform transform = createCcTransform(scale, translation, matrix);

    bool hasNormalTransform = false;
    Transform normalTransform;
    if (normalOffset != CC_NO_OFFSET && (colorFooter.hasMatrix || scale < 0.0))
    {
        hasNormalTransform = true;
        normalTransform.uniformScaleDivisor = scale < 0.0 ? -1.0 : 1.0;
        if (colorFooter.hasMatrix)
        {
            normalTransform.hasMatrix = true;
            std::memcpy(normalTransform.matrix, colorFooter.matrix, sizeof(normalTransform.matrix));
        }
    }

    scanOut.reset(new CcBinScan(filePath,
                                countText(scanIndex), name, (long long)pointCount, pointStart,
                                hasColors, colorOffset, channels, normalOffset,
                                intensityOffset, intensityCount, shiftX, shiftY, shiftZ, scale,
                                transform, hasNormalTransform, normalTransform, properties));
    nextOffset = std::max(nextOffset, positionOf(in));
    return true;
}

void scanCcPointClouds(std::ifstream& in, const std::string& filePath, uint64_t fileLength,
                       uint32_t version, std::vector<ScanPtr>& scans)
{
    const uint64_t blockSize = 65536;
    std::vector<unsigned char> buffer((size_t)blockSize + 512);
    uint64_t streamPosition = 8;

    while (streamPosition < fileLength)
    {
        uint64_t toRead = std::min(blockSize + 512, fileLength - streamPosition);
        seekTo(in, streamPosition);
        readExactly(in, &buffer[0], (size_t)toRead, "CC BIN entity block");
        uint64_t bytesRead = toRead;
        if (bytesRead < 44) break;

        uint64_t scanLimit = bytesRead - 44;
        bool found = false;
        for (uint64_t i = 0; i <= scanLimit; ++i)
        {
            if (buffer[i] != 1 || buffer[i + 1] != 1 || buffer[i + 2] != 0 || buffer[i + 3] != 0 ||
                buffer[i + 4] != 0 || buffer[i + 5] != 0 || buffer[i + 6] != 0 || buffer[i + 7] != 0)
                continue;
            uint64_t entityPos = streamPosition + i;
            ScanPtr scan;
            uint64_t nextOffset = 0;
            // The version is needed for the array footers and the normal encoding.
            if (tryParseCcPointCloud(in, filePath, fileLength, version, entityPos,
                                     (long long)scans.size(), scan, nextOffset))
            {
                scans.push_back(scan);
                streamPosition = std::max(entityPos + 8, nextOffset);
                found = true;
                break;
            }
        }
        if (!found) streamPosition += blockSize;
    }
}
} // namespace

Document openEdgeWise(const std::string& path, const ReadOptions& options)
{
    (void)options;
    if (!fileExists(path)) throw PclError("EdgeWise file not found: " + path);
    uint64_t length = fileLength(path);
    std::string projectName = stemName(path);

    Document document;
    document.kind = FileKind::EdgeWise;
    document.filePath = path;
    document.fileSize = length;
    document.metadata["ProjectName"] = projectName;
    document.metadata["Format"] = "ClearEdge3D EdgeWise";

    if (endsWithIgnoreCase(path, ".c3ptx"))
    {
        long long count = countEdgeWisePoints(path);
        ScanPtr scan(new EdgeWiseScan("0", projectName, count, path, length));
        document.scans.push_back(scan);
        return document;
    }

    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
    if (!in) throw PclError("Cannot open point cloud file: " + path);
    std::string baseDirectory = directoryOf(path);
    std::string line;
    bool sawTree = false;
    long long nodesListed = 0;

    while (true)
    {
        bool haveLine = false;
        try
        {
            haveLine = readAsciiLine(in, line, EDGEWISE_MAX_LINE);
        }
        catch (const PclError&)
        {
            throw PclError(corrupt("database line is too long"));
        }
        if (!haveLine) break;

        if (findCaseInsensitive(line, "_Tree") != std::string::npos)
        {
            sawTree = true;
            std::string bounds[6];
            if (parseTreeLine(line, bounds))
            {
                document.metadata["BoundsMax"] = bounds[0] + ", " + bounds[1] + ", " + bounds[2];
                document.metadata["BoundsMin"] = bounds[3] + ", " + bounds[4] + ", " + bounds[5];
            }
        }

        std::string nodeId, countValue, relativeFile;
        if (!parseNodeLine(line, nodeId, countValue, relativeFile)) continue;
        unsigned long long parsedCount = 0;
        if (!allDigits(countValue) || !parseUnsigned(countValue, parsedCount) ||
            parsedCount > (unsigned long long)std::numeric_limits<long long>::max())
            throw PclError(corrupt("node point count is out of range"));
        long long count = (long long)parsedCount;
        if (count <= 0) continue;

        if (++nodesListed > EDGEWISE_MAX_SCANS)
            throw PclError(corrupt("database lists too many nodes"));

        std::string targetFile;
        std::string pathError;
        if (!safePathCombine(baseDirectory, relativeFile, targetFile, &pathError))
            throw PclError(corrupt(pathError));
        if (!fileExists(targetFile))
        {
            document.addWarning("Node " + nodeId + ": cluster file not found.");
            continue;
        }
        ScanPtr scan(new EdgeWiseScan(nodeId, stemName(targetFile), count, targetFile,
                                      fileLength(targetFile)));
        document.scans.push_back(scan);
    }

    if (!sawTree) throw PclError(corrupt("database has no _Tree line"));
    return document;
}

Document openSbf(const std::string& path, const ReadOptions& options)
{
    (void)options;
    if (directoryExists(path))
        throw PclError("SBF does not support opening directories: '" + path + "'.");
    if (!fileExists(path)) throw PclError("SBF file not found: " + path);

    std::string dataPath, companionPath;
    resolveSbfPaths(path, dataPath, companionPath);
    if (!fileExists(dataPath))
        throw PclError("Companion SBF data file not found: '" + dataPath + "'");

    uint64_t dataLength = fileLength(dataPath);
    SbfHeader header = readSbfHeader(dataPath, companionPath, dataLength);

    Document document;
    document.kind = FileKind::Sbf;
    document.filePath = path;
    document.fileSize = fileLength(path);
    document.metadata["Format"] = "Simple Binary (SBF)";
    document.metadata["Endianness"] = header.bigEndian ? "BigEndian" : "LittleEndian";
    document.metadata["TotalPoints"] = countText(header.pointCount);
    document.metadata["ScalarFieldCount"] = countText(header.sfCount);
    if (!header.names.empty())
    {
        std::string joined;
        for (size_t i = 0; i < header.names.size(); ++i)
        {
            if (i) joined += ", ";
            joined += header.names[i];
        }
        document.metadata["ScalarFields"] = joined;
    }
    document.metadata["GlobalShift"] = fixed6(header.globalShift.x) + ", " +
                                       fixed6(header.globalShift.y) + ", " +
                                       fixed6(header.globalShift.z);
    document.metadata["GlobalScale"] = numberText(header.globalScale);
    if (!companionPath.empty())
        document.metadata["CompanionFile"] = fileNameOf(companionPath);

    ScanPtr scan(new SbfScan("0", resolveSbfScanName(companionPath.empty() ? dataPath :
                                                      companionPath), header));
    document.scans.push_back(scan);
    return document;
}

Document openCcBin(const std::string& path, const ReadOptions& options)
{
    (void)options;
    if (!fileExists(path)) throw PclError("CC BIN file not found: " + path);
    uint64_t length = fileLength(path);
    if (length < 8) throw PclError(truncated("CC BIN file header is smaller than 8 bytes."));

    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
    if (!in) throw PclError("Cannot open point cloud file: " + path);
    unsigned char head[8];
    readExactly(in, head, sizeof(head), "CC BIN file header");
    if (head[0] != 'C' || head[1] != 'C' || head[2] != 'B' || head[3] != '2')
        throw PclError(corrupt("Invalid CC BIN signature in '" + path + "'; expected 'CCB2'."));
    uint32_t version = readU32(head + 4, true);
    if (version < 20 || version > 2000)
        throw PclError(corrupt("Unsupported or invalid CC BIN format version " +
                               countText(version) + " in '" + path + "'."));

    Document document;
    document.kind = FileKind::CcBin;
    document.filePath = path;
    document.fileSize = length;
    scanCcPointClouds(in, path, length, version, document.scans);
    if (document.scans.empty())
        throw PclError(corrupt("CC BIN file '" + path +
                               "' contains no recognizable point cloud entities."));

    document.metadata["Format"] = "CC BIN";
    document.metadata["Version"] = countText(version);
    document.metadata["Scans"] = countText((long long)document.scans.size());
    document.metadata["TotalPoints"] = countText(document.totalPointCount());
    return document;
}
}
