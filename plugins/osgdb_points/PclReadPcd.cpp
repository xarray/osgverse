#include "PclRead.h"

#include <cstring>
#include <sstream>

namespace pclio
{
namespace
{
struct PcdField
{
    std::string name;
    int size, count, offset, bytes, start;
    char type;
    PcdField() : size(0), count(1), offset(0), bytes(0), start(0), type('F') {}
};

bool decompressLzf(const unsigned char* input, size_t inputLength, std::vector<unsigned char>& output)
{
    size_t inputPos = 0;
    while (inputPos < inputLength)
    {
        unsigned int control = input[inputPos++];
        if (control < 32)
        {
            unsigned int length = control + 1;
            if (inputPos + length > inputLength) return false;
            output.insert(output.end(), input + inputPos, input + inputPos + length);
            inputPos += length;
        }
        else
        {
            unsigned int length = (control >> 5) + 2;
            if (control >> 5 == 7)
            {
                if (inputPos >= inputLength) return false;
                length += input[inputPos++];
            }
            if (inputPos >= inputLength) return false;
            unsigned int offset = ((control & 0x1F) << 8) + input[inputPos++] + 1;
            if (offset > output.size()) return false;
            for (unsigned int k = 0; k < length; ++k)
                output.push_back(output[output.size() - offset]);
        }
    }
    return true;
}

double readValue(const unsigned char* data, const PcdField& field, double& unsignedValue)
{
    unsignedValue = 0.0;
    if (field.type == 'F')
    {
        if (field.size == 4) return readF32(data);
        if (field.size == 8) return readF64(data);
        return 0.0;
    }
    if (field.type == 'I')
    {
        switch (field.size)
        {
        case 1: return (int8_t)data[0];
        case 2: return (int16_t)readU16(data);
        case 4: return readI32(data);
        case 8: return (double)(int64_t)readU64(data);
        default: return 0.0;
        }
    }
    if (field.type == 'U')
    {
        uint64_t value = 0;
        switch (field.size)
        {
        case 1: value = data[0]; break;
        case 2: value = readU16(data); break;
        case 4: value = readU32(data); break;
        case 8: value = readU64(data); break;
        default: break;
        }
        unsignedValue = (double)value;
        return unsignedValue;
    }
    return 0.0;
}

double parseValue(const std::string& text, const PcdField& field)
{
    if (field.type == 'F')
    {
        if (text == "inf" || text == "+inf") return std::numeric_limits<double>::infinity();
        if (text == "-inf") return -std::numeric_limits<double>::infinity();
        double value = 0.0;
        if (!parseDouble(text, value)) throw PclError("Malformed PCD number: " + text);
        return value;
    }
    if (field.type == 'I')
    {
        long long value = 0;
        if (!parseInteger(text, value)) throw PclError("Malformed PCD number: " + text);
        return (double)value;
    }
    unsigned long long value = 0;
    if (!parseUnsigned(text, value)) throw PclError("Malformed PCD number: " + text);
    return (double)value;
}

bool interpretable(const PcdField& field)
{
    if (field.count != 1) return false;
    if (field.type == 'I') return field.size == 1 || field.size == 2 || field.size == 4 || field.size == 8;
    if (field.type == 'U') return field.size == 1 || field.size == 2 || field.size == 4 || field.size == 8;
    return field.type == 'F' && (field.size == 4 || field.size == 8);
}

int fieldIndex(const std::vector<PcdField>& fields, const std::string& name)
{
    for (size_t i = 0; i < fields.size(); ++i) if (fields[i].name == name && interpretable(fields[i])) return (int)i;
    return -1;
}

Document makeDocument(const std::string& path, FileKind kind, const std::shared_ptr<CachedScan>& scan)
{
    Document document;
    document.filePath = path;
    document.fileSize = fileLength(path);
    document.kind = kind;
    document.scans.push_back(scan);
    return document;
}
}

Document openPcd(const std::string& path, const ReadOptions& options)
{
    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
    if (!in) throw PclError("Cannot open point cloud file: " + path);
    uint64_t fileSize = fileLength(path);

    std::map<std::string, int> order;
    std::vector<PcdField> fields;
    long long pointCount = -1;
    std::string dataFormat, viewpoint, version;
    int lineNumber = 0;
    std::string line;
    while (readAsciiLine(in, line))
    {
        if (++lineNumber > 4096 || line.size() > (1u << 20)) throw PclError("Malformed point cloud file: PCD header");
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> tokens = splitWhitespace(line);
        if (tokens.size() < 2) throw PclError("Malformed point cloud file: PCD header");
        const std::string& keyword = tokens[0];
        if (order.find(keyword) != order.end()) throw PclError("Malformed point cloud file: duplicate PCD key");
        static const char* Ordered[] = { "FIELDS", "SIZE", "TYPE", "COUNT", "POINTS" };
        for (int i = 0; i < 5; ++i)
        {
            if (keyword != Ordered[i]) continue;
            if (order.find(keyword) != order.end()) throw PclError("Malformed point cloud file: PCD key order");
            for (int k = 0; k < i; ++k)
            {
                if (order.find(Ordered[k]) == order.end())
                    throw PclError("Malformed point cloud file: PCD key order");
            }
            order[keyword] = i;
        }
        if (keyword == "VERSION") version = tokens[1];
        else if (keyword == "FIELDS")
        {
            if (tokens.size() - 1 < 1 || tokens.size() - 1 > 1024) throw PclError("Malformed PCD fields");
            for (size_t i = 1; i < tokens.size(); ++i)
            {
                PcdField field; field.name = tokens[i];
                fields.push_back(field);
            }
        }
        else if (keyword == "SIZE")
        {
            if (tokens.size() - 1 != fields.size()) throw PclError("Malformed PCD field sizes");
            for (size_t i = 1; i < tokens.size(); ++i)
            {
                long long value = 0;
                if (!parseInteger(tokens[i], value) || (value != 1 && value != 2 && value != 4 && value != 8))
                    throw PclError("Malformed PCD field size");
                fields[i - 1].size = (int)value;
            }
        }
        else if (keyword == "TYPE")
        {
            if (tokens.size() - 1 != fields.size()) throw PclError("Malformed PCD field types");
            for (size_t i = 1; i < tokens.size(); ++i)
            {
                if (tokens[i].size() != 1 || (tokens[i][0] != 'I' && tokens[i][0] != 'U' && tokens[i][0] != 'F'))
                    throw PclError("Malformed PCD field type");
                fields[i - 1].type = tokens[i][0];
            }
        }
        else if (keyword == "COUNT")
        {
            if (tokens.size() - 1 != fields.size()) throw PclError("Malformed PCD field counts");
            for (size_t i = 1; i < tokens.size(); ++i)
            {
                long long value = 0;
                if (!parseInteger(tokens[i], value) || value < 1 || value > 65536)
                    throw PclError("Malformed PCD field count");
                fields[i - 1].count = (int)value;
            }
        }
        else if (keyword == "WIDTH" || keyword == "HEIGHT" || keyword == "POINTS")
        {
            long long value = 0;
            if (tokens.size() != 2 || !parseInteger(tokens[1], value) || value < 0)
                throw PclError("Malformed PCD point count");
            if (keyword == "POINTS") pointCount = value;
        }
        else if (keyword == "VIEWPOINT")
        {
            if (tokens.size() != 8) throw PclError("Malformed PCD viewpoint");
            viewpoint = tokens[1];
            for (size_t i = 2; i < tokens.size(); ++i) viewpoint += " " + tokens[i];
        }
        else if (keyword == "DATA")
        {
            dataFormat = tokens[1];
            break;
        }
    }
    if (pointCount < 0 || fields.empty() || dataFormat.empty())
        throw PclError("Malformed point cloud file: PCD header incomplete");
    if (dataFormat != "ascii" && dataFormat != "binary" && dataFormat != "binary_compressed")
        throw PclError("Unsupported point cloud feature: PCD data format");

    int recordSize = 0, elementCount = 0;
    for (size_t i = 0; i < fields.size(); ++i)
    {
        fields[i].offset = recordSize;
        fields[i].start = elementCount;
        fields[i].bytes = fields[i].size * fields[i].count;
        recordSize += fields[i].bytes;
        elementCount += fields[i].count;
    }
    int x = fieldIndex(fields, "x"), y = fieldIndex(fields, "y"), z = fieldIndex(fields, "z");
    if (x < 0 || y < 0 || z < 0) throw PclError("Unsupported point cloud feature: PCD has no xyz fields");
    int iField = fieldIndex(fields, "intensity");
    int nx = fieldIndex(fields, "normal_x"), ny = fieldIndex(fields, "normal_y"), nz = fieldIndex(fields, "normal_z");

    int colorField = -1;
    bool colorHasAlpha = false;
    for (size_t f = 0; f < fields.size(); ++f)
    {
        if (fields[f].name != "rgb" && fields[f].name != "rgba") continue;
        if (fields[f].count == 1 && ((fields[f].type == 'F' && fields[f].size == 4) ||
                                     (fields[f].type == 'U' && fields[f].size == 4)))
        {
            colorField = (int)f;
            colorHasAlpha = (fields[f].name == "rgba");
        }
    }

    uint64_t dataStart = (uint64_t)in.tellg();
    std::vector<unsigned char> binaryData;
    if (dataFormat == "binary")
    {
        uint64_t needed = (uint64_t)pointCount * (uint64_t)recordSize;
        if (needed > fileSize - dataStart) throw PclError("Point cloud file is truncated; expected PCD points.");
        binaryData.resize((size_t)needed);
        in.read((char*)&binaryData[0], binaryData.size());
    }
    else if (dataFormat == "binary_compressed")
    {
        unsigned char sizes[8];
        in.read((char*)sizes, 8);
        uint32_t compressedSize = readU32(sizes), uncompressedSize = readU32(sizes + 4);
        uint64_t expected = (uint64_t)pointCount * (uint64_t)recordSize;
        if (uncompressedSize != expected || uncompressedSize > (1u << 30))
            throw PclError("Malformed point cloud file: PCD compressed size");
        if ((uint64_t)compressedSize > fileSize - dataStart - 8)
            throw PclError("Point cloud file is truncated; expected PCD data.");
        std::vector<unsigned char> compressed(compressedSize);
        in.read((char*)&compressed[0], compressed.size());
        std::vector<unsigned char> flat;
        flat.reserve(uncompressedSize);
        if (!decompressLzf(&compressed[0], compressed.size(), flat) || flat.size() != uncompressedSize)
            throw PclError("Malformed point cloud file: PCD LZF stream");
        binaryData.resize((size_t)uncompressedSize);
        size_t flatOffset = 0;
        for (size_t f = 0; f < fields.size(); ++f)
        {
            size_t fieldBytes = (size_t)fields[f].bytes;
            for (long long p = 0; p < pointCount; ++p)
                std::memcpy(&binaryData[(size_t)p * recordSize + fields[f].offset],
                            &flat[flatOffset + (size_t)p * fieldBytes], fieldBytes);
            flatOffset += fieldBytes * (size_t)pointCount;
        }
    }

    std::shared_ptr<CachedScan> scan(new CachedScan);
    scan->id = "0"; scan->name = stemName(path);
    scan->pointCount = pointCount;
    scan->hasIntensities = iField >= 0;
    scan->hasNormals = nx >= 0 && ny >= 0 && nz >= 0;
    scan->hasColors = colorField >= 0;
    scan->properties["Format"] = "Point Cloud Library PCD";
    scan->properties["Version"] = version;
    scan->properties["Viewpoint"] = viewpoint;
    scan->properties["Data"] = dataFormat;

    if (dataFormat == "ascii") in.clear(), in.seekg((std::streamoff)dataStart, std::ios::beg);
    for (long long pointIndex = 0; pointIndex < pointCount; ++pointIndex)
    {
        if (options.maxPoints >= 0 && (long long)scan->points.size() >= options.maxPoints) break;
        std::vector<double> values(elementCount, 0.0);
        if (dataFormat == "ascii")
        {
            std::string text;
            if (!readAsciiLine(in, text)) throw PclError("Point cloud file is truncated; expected PCD points.");
            std::vector<std::string> tokens = splitWhitespace(text);
            if ((int)tokens.size() != elementCount) throw PclError("Malformed point cloud file: PCD columns");
            size_t tokenIndex = 0;
            for (size_t f = 0; f < fields.size(); ++f)
                for (int k = 0; k < fields[f].count; ++k)
                    values[fields[f].start + k] = parseValue(tokens[tokenIndex++], fields[f]);
        }
        else
        {
            const unsigned char* record = &binaryData[(size_t)pointIndex * recordSize];
            for (size_t f = 0; f < fields.size(); ++f)
            {
                double unsignedValue = 0.0;
                for (int k = 0; k < fields[f].count; ++k)
                {
                    double value = 0.0;
                    if (fields[f].type == 'F' && fields[f].size == 4)
                        value = readF32(record + fields[f].offset + k * 4);
                    else if (fields[f].type == 'F' && fields[f].size == 8)
                        value = readF64(record + fields[f].offset + k * 8);
                    else
                        value = readValue(record + fields[f].offset + k * fields[f].size, fields[f], unsignedValue);
                    values[fields[f].start + k] = value;
                }
            }
        }

        Point point;
        point.position = Vec3(values[fields[x].start], values[fields[y].start], values[fields[z].start]);
        if (!finite(point.position)) continue;
        if (colorField >= 0)
        {
            uint32_t bits = 0;
            if (fields[colorField].type == 'F')
            {
                float value = (float)values[fields[colorField].start];
                std::memcpy(&bits, &value, 4);
            }
            else
            {
                double value = values[fields[colorField].start];
                if (value >= 0.0 && value <= 4294967295.0) bits = (uint32_t)value;
            }
            point.hasColor = true;
            point.color = Color((uint8_t)((bits >> 16) & 0xFF), (uint8_t)((bits >> 8) & 0xFF),
                                (uint8_t)(bits & 0xFF),
                                colorHasAlpha ? (uint8_t)((bits >> 24) & 0xFF) : (uint8_t)255);
        }
        if (iField >= 0) { point.hasIntensity = true; point.intensity = (float)values[fields[iField].start]; }
        if (nx >= 0 && ny >= 0 && nz >= 0 && finite(values[fields[nx].start]) &&
            finite(values[fields[ny].start]) && finite(values[fields[nz].start]))
        {
            point.hasNormal = true;
            point.normal = Vec3(values[fields[nx].start], values[fields[ny].start], values[fields[nz].start]);
        }
        point.index = (uint64_t)scan->points.size();
        scan->bounds.expand(point.position);
        scan->points.push_back(point);
    }
    return makeDocument(path, FileKind::Pcd, scan);
}
}
