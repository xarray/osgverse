#include "PclRead.h"
#include "PclSupport.h"

#include <algorithm>
#include <sstream>

namespace pclio
{
namespace
{
const size_t DetectBufferSize = 512u * 1024u;

std::string normalizeExtension(const std::string& extension)
{
    std::string ext = lowerCase(extension);
    if (!ext.empty() && ext[0] != '.') ext = "." + ext;
    if (endsWithIgnoreCase(extension, ".copc.laz")) ext = ".copc.laz";
    return ext;
}

bool scanVlrUserId(const std::vector<unsigned char>& data, size_t headerSize, size_t vlrCount,
                   const std::string& userId, int recordId)
{
    size_t position = headerSize;
    for (size_t i = 0; i < vlrCount && i < 64; ++i)
    {
        if (position + 54 > data.size()) return false;
        std::string id = asciiZ((const char*)&data[position + 2], 16);
        unsigned short idNumber = readU16(&data[position + 18]);
        unsigned short length = readU16(&data[position + 20]);
        if (id == userId && (recordId < 0 || idNumber == (unsigned short)recordId)) return true;
        position += 54u + length;
    }
    return false;
}

bool isCopcHeader(const std::vector<unsigned char>& data)
{
    if (data.size() < 375) return false;
    if (data[24] != 1 || data[25] < 4) return false;
    size_t headerSize = readU16(&data[94]);
    uint64_t pointDataOffset = readU32(&data[96]);
    size_t vlrCount = readU32(&data[100]);
    if (headerSize < 375 || headerSize > pointDataOffset || pointDataOffset > data.size()) return false;
    if (vlrCount < 1 || vlrCount > 4096) return false;
    return scanVlrUserId(data, headerSize, vlrCount, "copc", 1);
}

bool isLazHeader(const std::vector<unsigned char>& data)
{
    if (data.size() < 105) return false;
    if (data[104] & 0x80) return true;
    size_t headerSize = readU16(&data[94]);
    uint64_t pointDataOffset = readU32(&data[96]);
    size_t vlrCount = readU32(&data[100]);
    if (headerSize < 227 || headerSize > pointDataOffset || pointDataOffset > data.size()) return false;
    if (vlrCount < 1 || vlrCount > 4096) return false;
    return scanVlrUserId(data, headerSize, vlrCount, "laszip encoded", 22204) ||
           scanVlrUserId(data, headerSize, vlrCount, "laszip encoded", 22205);
}

bool isNumericLine(const std::string& line, size_t* columnCount = NULL)
{
    std::vector<std::string> tokens = splitWhitespace(line);
    if (tokens.size() < 3 || tokens.size() > 10) return false;
    for (size_t i = 0; i < tokens.size(); ++i)
    {
        double value = 0.0;
        if (!parseDouble(tokens[i], value)) return false;
    }
    if (columnCount) *columnCount = tokens.size();
    return true;
}

bool isCommentLine(const std::string& line)
{
    std::string value = trim(line);
    return startsWith(value, "#") || startsWith(value, "//");
}

bool isXyzHeaderTokens(const std::vector<std::string>& tokens, size_t* x, size_t* y, size_t* z)
{
    static const char* XNames[] = { "x", "coord_x", "coordx", "pos_x", "posx", "easting", "x_coord" };
    static const char* YNames[] = { "y", "coord_y", "coordy", "pos_y", "posy", "northing", "y_coord" };
    static const char* ZNames[] = { "z", "coord_z", "coordz", "pos_z", "posz", "elevation", "height",
                                   "altitude", "depth", "z_coord" };
    *x = *y = *z = (size_t)-1;
    for (size_t i = 0; i < tokens.size(); ++i)
    {
        std::string name = lowerCase(tokens[i]);
        name.erase(std::remove(name.begin(), name.end(), ' '), name.end());
        name.erase(std::remove(name.begin(), name.end(), '"'), name.end());
        name.erase(std::remove(name.begin(), name.end(), '\''), name.end());
        for (size_t k = 0; k < sizeof(XNames) / sizeof(XNames[0]); ++k)
            if (name == XNames[k]) *x = i;
        for (size_t k = 0; k < sizeof(YNames) / sizeof(YNames[0]); ++k)
            if (name == YNames[k]) *y = i;
        for (size_t k = 0; k < sizeof(ZNames) / sizeof(ZNames[0]); ++k)
            if (name == ZNames[k]) *z = i;
    }
    return *x != (size_t)-1 && *y != (size_t)-1 && *z != (size_t)-1;
}

bool isPcdHeader(const std::vector<unsigned char>& data)
{
    if (data.size() < 7) return false;
    std::string text((const char*)&data[0], data.size());
    std::map<std::string, int> order;
    int lineNumber = 0;
    size_t position = 0;
    while (position < text.size())
    {
        size_t end = text.find('\n', position);
        if (end == std::string::npos) return false;
        std::string line = trim(text.substr(position, end - position));
        position = end + 1;
        if (++lineNumber > 4096 || line.size() > (1u << 20)) return false;
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> tokens = splitWhitespace(line);
        if (tokens.size() < 2) return false;
        if (tokens[0] == "DATA") return true;
        static const char* Ordered[] = { "FIELDS", "SIZE", "TYPE", "COUNT", "POINTS" };
        for (int i = 0; i < 5; ++i)
        {
            if (tokens[0] != Ordered[i]) continue;
            if (order.find(tokens[0]) != order.end()) return false;
            for (int k = 0; k < i; ++k)
                if (order.find(Ordered[k]) == order.end() || order[Ordered[k]] > i) return false;
            order[tokens[0]] = i;
        }
    }
    return false;
}

bool isPlyHeader(const std::vector<unsigned char>& data)
{
    if (data.size() < 7) return false;
    std::string text((const char*)&data[0], data.size());
    std::istringstream in(text);
    std::string line;
    if (!readAsciiLine(in, line) || trim(line) != "ply") return false;
    bool hasFormat = false;
    int lineNumber = 0;
    while (readAsciiLine(in, line))
    {
        if (++lineNumber > 4096 || line.size() > 4096) return false;
        line = trim(line);
        if (line.empty() || startsWith(line, "comment") || startsWith(line, "obj_info")) continue;
        std::vector<std::string> tokens = splitWhitespace(line);
        if (tokens.empty()) return false;
        if (tokens[0] == "end_header") return hasFormat;
        if (!hasFormat)
        {
            if (tokens[0] != "format" || tokens.size() < 3) return false;
            if (tokens[1] != "ascii" && tokens[1] != "binary_little_endian" &&
                tokens[1] != "binary_big_endian") return false;
            hasFormat = true;
        }
        else if (tokens[0] != "element" && tokens[0] != "property") return false;
    }
    return false;
}

bool isPtsHeader(const std::vector<unsigned char>& data, const std::string& ext)
{
    if (data.size() < 5) return false;
    std::string text((const char*)&data[0], data.size());
    if (text.find('\0') != std::string::npos) return false;
    std::istringstream in(text);
    std::vector<std::string> lines;
    std::string line;
    while (lines.size() < 3 && readAsciiLine(in, line))
    {
        line = trim(line);
        if (!line.empty()) lines.push_back(line);
    }
    if (lines.empty()) return false;
    long long count = 0;
    if (parseInteger(lines[0], count) && count >= 0)
    {
        if (lines.size() == 1) return count == 0;
        size_t columns = 0;
        if (!isNumericLine(lines[1], &columns)) return false;
        if (lines.size() > 2)
        {
            size_t moreColumns = 0;
            if (!isNumericLine(lines[2], &moreColumns) || moreColumns != columns) return false;
        }
        return true;
    }
    if (ext != ".pts") return false;
    size_t columns = 0;
    if (!isNumericLine(lines[0], &columns)) return false;
    if (lines.size() > 1)
    {
        size_t moreColumns = 0;
        return isNumericLine(lines[1], &moreColumns) && moreColumns == columns;
    }
    return true;
}

bool isXyzHeader(const std::vector<unsigned char>& data, const std::string& ext)
{
    if (data.size() < 5) return false;
    std::string text((const char*)&data[0], data.size());
    if (text.find('\0') != std::string::npos) return false;
    if (startsWith(text, "\xEF\xBB\xBF")) text = text.substr(3);
    std::istringstream in(text);
    std::vector<std::string> lines;
    std::string line;
    while (lines.size() < 5 && readAsciiLine(in, line))
    {
        line = trim(line);
        if (line.empty()) continue;
        if (isCommentLine(line))
        {
            std::string uncommented = line;
            size_t first = uncommented.find_first_not_of("#/ ");
            if (first != std::string::npos) uncommented = uncommented.substr(first);
            if (!lines.empty()) continue;
            std::vector<std::string> tokens = splitDelimited(uncommented, detectDelimiter(uncommented)[0]);
            size_t x = 0, y = 0, z = 0;
            if (isXyzHeaderTokens(tokens, &x, &y, &z)) lines.push_back(uncommented);
            continue;
        }
        lines.push_back(line);
    }
    if (lines.empty()) return false;
    size_t x = 0, y = 0, z = 0;
    std::string delimiter = detectDelimiter(lines[0]);
    std::vector<std::string> headerTokens = splitDelimited(lines[0], delimiter[0]);
    if (isXyzHeaderTokens(headerTokens, &x, &y, &z))
    {
        if (lines.size() == 1) return true;
        std::vector<std::string> values = splitDelimited(lines[1], delimiter[0]);
        size_t maxIndex = std::max(x, std::max(y, z));
        if (values.size() < headerTokens.size() || values.size() <= maxIndex) return false;
        for (size_t i = 0; i < 3; ++i)
        {
            size_t index = (i == 0) ? x : ((i == 1) ? y : z);
            double unused = 0.0;
            if (!parseDouble(values[index], unused)) return false;
        }
        return true;
    }
    if (ext != ".xyz" && ext != ".asc" && ext != ".txt" && ext != ".csv") return false;
    if (!isNumericLine(lines[0])) return false;
    size_t columns = splitWhitespace(lines[0]).size();
    for (size_t i = 1; i < lines.size(); ++i)
    {
        if (splitWhitespace(lines[i]).size() != columns || !isNumericLine(lines[i])) return false;
    }
    return true;
}
bool isCcBinStructure(const std::vector<unsigned char>& data, size_t fileSize)
{
    if (data.size() < 24 || fileSize < 24) return false;
    if (!startsWith(std::string((const char*)&data[0], 4), "CCB2")) return false;

    uint32_t entityType = readU32(&data[8], true);
    uint32_t zero = readU32(&data[12], true);
    if (entityType != 257 && entityType != 1) return false;
    if (zero != 0) return false;
    uint32_t nameLength = readU32(&data[20], false);
    return nameLength == 0xffffffff || (nameLength <= 2048 && (nameLength % 2) == 0);
}

bool isPtgBinary(const std::vector<unsigned char>& data)
{
    return data.size() >= 8 && data[0] == 'P' && data[1] == 'T' && data[2] == 'G' &&
           data[3] == '\0' && readU32(&data[4], true) == 0x928fa3c7u;
}

bool isPtgIndex(const std::vector<unsigned char>& data)
{
    if (data.empty()) return false;
    if (std::find(data.begin(), data.end(), '\0') != data.end()) return false;
    std::string text((const char*)&data[0], data.size());
    std::string first = trim(text.substr(0, text.find('\n')));
    if (startsWith(first, "PTG index")) return true;
    if (first.empty()) return false;
    std::vector<std::string> lines = splitWhitespace(text);
    for (size_t i = 0; i < lines.size(); ++i)
        if (!endsWithIgnoreCase(lines[i], ".ptg")) return false;
    return true;
}

bool isSbfDataHeader(const std::vector<unsigned char>& data, size_t fileSize,
                     const std::string& extension)
{
    if (data.size() < 12) return false;
    if (data[0] == '[' && startsWith(std::string((const char*)&data[0], data.size()), "[SBF]"))
        return true;
    if (data[0] != 0x2a || data[1] != 0x2a) return false;

    uint64_t countBE = readU64(&data[2], false);
    uint16_t fieldsBE = readU16(&data[10], false);
    uint64_t countLE = readU64(&data[2], true);
    uint16_t fieldsLE = readU16(&data[10], true);
    if (fieldsBE > 1024 || fieldsLE > 1024) return false;
    uint64_t beSize = 64 + countBE * (uint64_t)(12 + 4 * fieldsBE);
    uint64_t leSize = 64 + countLE * (uint64_t)(12 + 4 * fieldsLE);
    if ((uint64_t)fileSize == beSize || (uint64_t)fileSize == leSize) return true;
    if ((extension == ".data" || extension == ".sbf") && countBE > 0 &&
        beSize < (uint64_t)fileSize) return true;
    return false;
}

FileKind detectLeicaKind(std::istream& stream, const std::string& extension)
{
    const size_t FooterSize = 32;
    stream.seekg(0, std::ios::end);
    std::streamoff length = stream.tellg();
    stream.seekg(0, std::ios::beg);
    if (length > (std::streamoff)FooterSize)
    {
        std::vector<unsigned char> footer(FooterSize);
        stream.seekg(length - (std::streamoff)FooterSize, std::ios::beg);
        if (stream.read((char*)&footer[0], FooterSize))
        {
            std::string text((const char*)&footer[0], 19);
            if (text == "Leica Project File ")
                return footer[19] == '*' ? FileKind::LeicaLgs : FileKind::LeicaLgsx;
        }
        stream.seekg(0, std::ios::beg);
    }
    return extension == ".lgs" ? FileKind::LeicaLgs : FileKind::LeicaLgsx;
}
}

bool isPtxHeader(const std::vector<unsigned char>& data)
{
    if (data.size() < 16) return false;
    if (std::find(data.begin(), data.end(), '\0') != data.end()) return false;
    std::string text((const char*)&data[0], data.size());
    std::istringstream in(text);
    std::string line;
    int nonEmpty = 0;
    while (nonEmpty < 10 && readAsciiLine(in, line))
    {
        line = trim(line);
        if (line.empty()) continue;
        std::vector<std::string> tokens = splitWhitespace(line);
        if (nonEmpty < 2)
        {
            long long value = 0;
            if (tokens.size() != 1 || !parseInteger(tokens[0], value) || value < 0) return false;
        }
        else if (nonEmpty < 6)
        {
            if (tokens.size() != 3) return false;
            for (size_t i = 0; i < 3; ++i)
            {
                double number = 0.0;
                if (!parseDouble(tokens[i], number)) return false;
            }
        }
        else
        {
            if (tokens.size() != 4) return false;
            for (size_t i = 0; i < 4; ++i)
            {
                double number = 0.0;
                if (!parseDouble(tokens[i], number)) return false;
            }
        }
        ++nonEmpty;
    }
    return nonEmpty == 10;
}

FileKind detectKind(std::istream& stream, const std::string& extension)
{
    std::string ext = normalizeExtension(extension);
    stream.seekg(0, std::ios::end);
    std::streamoff streamSize = stream.tellg();
    size_t fileSize = streamSize > 0 ? (size_t)streamSize : 0;
    std::vector<unsigned char> data(DetectBufferSize);
    stream.seekg(0, std::ios::beg);
    stream.read((char*)&data[0], data.size());
    size_t length = (size_t)stream.gcount();
    data.resize(length);
    stream.seekg(0, std::ios::beg);

    if (startsWith(std::string((const char*)&data[0], std::min(length, (size_t)8)), "ASTM-E57"))
        return FileKind::E57;
    if (isCcBinStructure(data, fileSize)) return FileKind::CcBin;
    if (isPtgBinary(data) || (ext == ".ptg" && isPtgIndex(data))) return FileKind::LeicaPtg;
    if (startsWith(std::string((const char*)&data[0], std::min(length, (size_t)16)), "wild::geosystems"))
        return detectLeicaKind(stream, ext);
    if (startsWith(std::string((const char*)&data[0], std::min(length, (size_t)5)), "ADOCT"))
        return FileKind::RecapScan;
    if (length >= 8 && data[0] == 0xd0 && data[1] == 0xcf && data[2] == 0x11 &&
        data[3] == 0xe0 && data[4] == 0xa1 && data[5] == 0xb1 && data[6] == 0x1a &&
        data[7] == 0xe1 && ext == ".fls") return FileKind::FaroFls;
    if (startsWith(std::string((const char*)&data[0], std::min(length, (size_t)4)), "PK\x03\x04") &&
        ext == ".rcp") return FileKind::RecapProject;
    if (startsWith(std::string((const char*)&data[0], std::min(length, (size_t)1)), "{") &&
        (ext == ".smf" || ext == ".srf")) return FileKind::PinPoint;
    if (ext == ".c3db" || ext == ".c3ptx") return FileKind::EdgeWise;
    std::string textHead((const char*)&data[0], std::min(length, (size_t)16));
    if (startsWith(textHead, "2\r\n _Tr") || startsWith(textHead, "_Tree")) return FileKind::EdgeWise;

    if (startsWith(std::string((const char*)&data[0], std::min(length, (size_t)4)), "LASF"))
    {
        if (isCopcHeader(data)) return FileKind::Copc;
        if (ext == ".copc.laz") return FileKind::Unknown;
        if (ext == ".laz") return isLazHeader(data) ? FileKind::Laz : FileKind::Unknown;
        return FileKind::Las;
    }
    if (ext == ".ptx" && isPtxHeader(data)) return FileKind::Ptx;
    if (isPcdHeader(data)) return FileKind::Pcd;
    if (isPlyHeader(data)) return FileKind::Ply;
    if (isPtsHeader(data, ext)) return FileKind::Pts;
    if (isSbfDataHeader(data, fileSize, ext)) return FileKind::Sbf;
    if (isXyzHeader(data, ext)) return FileKind::Xyz;
    return FileKind::Unknown;
}

FileKind detectKind(const std::string& path)
{
    if (directoryExists(path))
    {
        if (pathExists(joinPath(path, "Scans/1/Params"))) return FileKind::FaroFls;
        if (pathExists(joinPath(path, "ScanProject.json")) ||
            !listFiles(path, ".smf", 1, 1).empty() || !listFiles(path, ".srf", 1, 1).empty())
            return FileKind::PinPoint;
        throw PclError("Unsupported or unrecognized point cloud directory: " + path);
    }
    if (!fileExists(path)) throw PclError("Point cloud file not found: " + path);
    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
    if (!in) throw PclError("Cannot open point cloud file: " + path);
    std::string ext;
    if (endsWithIgnoreCase(path, ".copc.laz")) ext = ".copc.laz";
    else
    {
        size_t dot = path.find_last_of('.');
        size_t slash = path.find_last_of("/\\");
        if (dot != std::string::npos && (slash == std::string::npos || dot > slash))
            ext = lowerCase(path.substr(dot));
    }
    return detectKind(in, ext);
}

Document open(const std::string& path, const ReadOptions& options)
{
    FileKind kind = detectKind(path);
    ReadOptions readerOptions(options);
    if (options.hasBounds || options.hasClassification) readerOptions.maxPoints = -1;
    switch (kind)
    {
    case FileKind::Las: return openLas(path, readerOptions);
    case FileKind::Laz: return openLaz(path, readerOptions);
    case FileKind::Copc: return openCopc(path, readerOptions);
    case FileKind::Xyz: return openXyz(path, readerOptions);
    case FileKind::Pts: return openPts(path, readerOptions);
    case FileKind::Ptx: return openPtx(path, readerOptions);
    case FileKind::Ply: return openPly(path, readerOptions);
    case FileKind::Pcd: return openPcd(path, readerOptions);
    case FileKind::RecapScan: return openRecapScan(path, readerOptions);
    case FileKind::RecapProject: return openRecapProject(path, readerOptions);
    case FileKind::LeicaLgs: return openLeicaLgs(path, readerOptions);
    case FileKind::LeicaLgsx: return openLeicaLgsx(path, readerOptions);
    case FileKind::LeicaPtg: return openLeicaPtg(path, readerOptions);
    case FileKind::FaroFls: return openFaro(path, readerOptions);
    case FileKind::PinPoint: return openPinPoint(path, readerOptions);
    case FileKind::EdgeWise: return openEdgeWise(path, readerOptions);
    case FileKind::Sbf: return openSbf(path, readerOptions);
    case FileKind::CcBin: return openCcBin(path, readerOptions);
    case FileKind::E57: return openE57(path, readerOptions);
    default: break;
    }
    throw PclError("Unsupported or unrecognized point cloud file: " + path);
}
}
