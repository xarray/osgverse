#include "PclRead.h"

#include <sstream>

namespace pclio
{
namespace
{
struct PlyProperty
{
    std::string name, type;
    int size, offset;
    bool isFloat, isSigned, isList;
    std::string countType;
    PlyProperty() : size(0), offset(0), isFloat(false), isSigned(false), isList(false) {}
};

struct PlyElement
{
    std::string name;
    long long count;
    int stride;
    std::vector<PlyProperty> properties;
    PlyElement() : count(0), stride(0) {}
};

enum PlyFormat { PlyAscii, PlyLittle, PlyBig };

int scalarSize(const std::string& type)
{
    if (type == "char" || type == "int8" || type == "uchar" || type == "uint8") return 1;
    if (type == "short" || type == "int16" || type == "ushort" || type == "uint16") return 2;
    if (type == "int" || type == "int32" || type == "uint" || type == "uint32" ||
        type == "float" || type == "float32") return 4;
    if (type == "double" || type == "float64") return 8;
    return 0;
}

bool scalarIsFloat(const std::string& type)
{
    return type == "float" || type == "float32" || type == "double" || type == "float64";
}

bool scalarIsSigned(const std::string& type)
{
    return type == "char" || type == "int8" || type == "short" || type == "int16" ||
           type == "int" || type == "int32";
}

double readScalar(const unsigned char* data, const PlyProperty& property, bool littleEndian)
{
    if (property.isFloat) return property.size == 4 ? readF32(data, littleEndian) : readF64(data, littleEndian);
    if (property.isSigned)
    {
        switch (property.size)
        {
        case 1: return (double)(int8_t)data[0];
        case 2: return (double)(int16_t)readU16(data, littleEndian);
        case 4: return (double)readI32(data, littleEndian);
        case 8: return (double)(int64_t)readU64(data, littleEndian);
        default: return 0.0;
        }
    }
    switch (property.size)
    {
    case 1: return (double)data[0];
    case 2: return (double)readU16(data, littleEndian);
    case 4: return (double)readU32(data, littleEndian);
    case 8: return (double)readU64(data, littleEndian);
    default: return 0.0;
    }
}

double parseScalar(const std::string& text, const PlyProperty& property)
{
    if (property.isFloat)
    {
        if (text == "inf" || text == "+inf") return std::numeric_limits<double>::infinity();
        if (text == "-inf") return -std::numeric_limits<double>::infinity();
        double value = 0.0;
        if (!parseDouble(text, value)) throw PclError("Malformed PLY number: " + text);
        return value;
    }
    long long value = 0;
    if (!parseInteger(text, value)) throw PclError("Malformed PLY number: " + text);
    return (double)value;
}

int findProperty(const PlyElement& element, const char* name)
{
    for (size_t i = 0; i < element.properties.size(); ++i)
        if (element.properties[i].name == name) return (int)i;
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

Document openPly(const std::string& path, const ReadOptions& options)
{
    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
    if (!in) throw PclError("Cannot open point cloud file: " + path);
    uint64_t fileSize = fileLength(path);

    std::string line;
    if (!readAsciiLine(in, line) || trim(line) != "ply")
        throw PclError("Malformed point cloud file: PLY signature");
    PlyFormat format = PlyAscii;
    bool hasFormat = false;
    std::vector<PlyElement> elements;
    int lineNumber = 0;
    while (readAsciiLine(in, line))
    {
        if (++lineNumber > 4096 || line.size() > (1u << 20)) throw PclError("Malformed point cloud file: PLY header");
        line = trim(line);
        if (line.empty() || startsWith(line, "comment") || startsWith(line, "obj_info")) continue;
        std::vector<std::string> tokens = splitWhitespace(line);
        if (tokens.empty()) throw PclError("Malformed point cloud file: PLY header");
        if (tokens[0] == "end_header") break;
        if (!hasFormat)
        {
            if (tokens[0] != "format" || tokens.size() < 3)
                throw PclError("Malformed point cloud file: PLY format");
            if (tokens[2] != "1.0") throw PclError("Unsupported point cloud feature: PLY version");
            if (tokens[1] == "ascii") format = PlyAscii;
            else if (tokens[1] == "binary_little_endian") format = PlyLittle;
            else if (tokens[1] == "binary_big_endian") format = PlyBig;
            else throw PclError("Malformed point cloud file: PLY format");
            hasFormat = true;
        }
        else if (tokens[0] == "element")
        {
            if (tokens.size() != 3 || elements.size() >= 1024)
                throw PclError("Malformed point cloud file: PLY element");
            unsigned long long count = 0;
            if (!parseUnsigned(tokens[2], count) || count > (unsigned long long)std::numeric_limits<long long>::max())
                throw PclError("Malformed point cloud file: PLY element count");
            PlyElement element; element.name = tokens[1]; element.count = (long long)count;
            elements.push_back(element);
        }
        else if (tokens[0] == "property")
        {
            if (elements.empty() || tokens.size() < 3)
                throw PclError("Malformed point cloud file: PLY property");
            PlyElement& element = elements.back();
            if (element.properties.size() >= 1024) throw PclError("Malformed point cloud file: PLY property count");
            PlyProperty property;
            if (tokens[1] == "list")
            {
                if (tokens.size() < 5) throw PclError("Malformed point cloud file: PLY list property");
                property.isList = true;
                property.countType = tokens[2];
                property.type = tokens[3];
                property.name = tokens[4];
                if (scalarSize(property.countType) == 0 || scalarSize(property.type) == 0)
                    throw PclError("Unsupported point cloud feature: PLY list type");
            }
            else
            {
                property.type = tokens[1];
                property.name = tokens[2];
                property.size = scalarSize(property.type);
                if (property.size == 0) throw PclError("Unsupported point cloud feature: PLY scalar type");
                property.isFloat = scalarIsFloat(property.type);
                property.isSigned = scalarIsSigned(property.type);
                property.offset = element.stride;
                element.stride += property.size;
                if (element.stride > (1u << 20)) throw PclError("Malformed point cloud file: PLY vertex stride");
            }
            for (size_t i = 0; i < element.properties.size(); ++i)
                if (element.properties[i].name == property.name)
                    throw PclError("Malformed point cloud file: duplicate PLY property");
            element.properties.push_back(property);
        }
        else throw PclError("Malformed point cloud file: PLY header");
    }
    if (!hasFormat) throw PclError("Malformed point cloud file: PLY header");

    size_t vertexIndex = elements.size();
    for (size_t i = 0; i < elements.size(); ++i)
        if (elements[i].name == "vertex") { vertexIndex = i; break; }
    if (vertexIndex == elements.size())
        throw PclError("Unsupported point cloud feature: PLY has no vertex element");
    PlyElement& vertex = elements[vertexIndex];
    int x = findProperty(vertex, "x"), y = findProperty(vertex, "y"), z = findProperty(vertex, "z");
    if (x < 0 || y < 0 || z < 0) throw PclError("Unsupported point cloud feature: PLY has no xyz properties");
    int r = findProperty(vertex, "red"), g = findProperty(vertex, "green"), b = findProperty(vertex, "blue");
    int a = findProperty(vertex, "alpha"), intensity = findProperty(vertex, "intensity");
    int nx = findProperty(vertex, "nx"), ny = findProperty(vertex, "ny"), nz = findProperty(vertex, "nz");
    bool colorIsByte = (r >= 0 && g >= 0 && b >= 0);
    for (int index = 0; index < 4 && colorIsByte; ++index)
    {
        int propertyIndex = (index == 0) ? r : ((index == 1) ? g : ((index == 2) ? b : a));
        if (propertyIndex < 0) continue;
        const PlyProperty& property = vertex.properties[propertyIndex];
        if (property.size != 1 || property.isFloat || property.isList) colorIsByte = false;
    }

    uint64_t dataStart = (uint64_t)in.tellg();
    uint64_t vertexOffset = dataStart;
    long long linesToSkip = 0;
    for (size_t i = 0; i < vertexIndex; ++i)
    {
        if (!elements[i].properties.empty() && elements[i].properties[0].isList)
            throw PclError("Unsupported point cloud feature: PLY list property before vertex");
        vertexOffset += (uint64_t)elements[i].count * (uint64_t)elements[i].stride;
        linesToSkip += elements[i].count;
    }
    if (format != PlyAscii && (vertexOffset > fileSize ||
        (uint64_t)vertex.count * (uint64_t)vertex.stride > fileSize - vertexOffset))
        throw PclError("Point cloud file is truncated; expected PLY vertex data.");

    std::shared_ptr<CachedScan> scan(new CachedScan);
    scan->id = "0"; scan->name = stemName(path);
    scan->pointCount = vertex.count;
    scan->hasColors = colorIsByte;
    scan->hasNormals = nx >= 0 && ny >= 0 && nz >= 0;
    scan->hasIntensities = intensity >= 0;
    scan->properties["Format"] = "Stanford PLY";
    if (!colorIsByte && r >= 0)
        scan->properties["Warning"] = "PLY colour is not stored as 8-bit integers; colour is not read.";

    std::vector<unsigned char> record(vertex.stride > 0 ? vertex.stride : 1);
    if (format == PlyAscii)
    {
        in.clear(); in.seekg((std::streamoff)dataStart, std::ios::beg);
        std::string text;
        for (long long i = 0; i < linesToSkip; ++i)
            if (!readAsciiLine(in, text)) throw PclError("Point cloud file is truncated; expected PLY vertices.");
    }
    else in.seekg((std::streamoff)vertexOffset, std::ios::beg);

    bool littleEndian = (format == PlyLittle);
    for (long long pointIndex = 0; pointIndex < vertex.count; ++pointIndex)
    {
        if (options.maxPoints >= 0 && (long long)scan->points.size() >= options.maxPoints) break;
        std::vector<double> values(vertex.properties.size(), 0.0);
        if (format == PlyAscii)
        {
            std::string text;
            if (!readAsciiLine(in, text)) throw PclError("Point cloud file is truncated; expected PLY vertices.");
            std::vector<std::string> tokens = splitWhitespace(text);
            if (tokens.size() != vertex.properties.size())
                throw PclError("Malformed point cloud file: PLY vertex columns");
            for (size_t k = 0; k < tokens.size(); ++k)
                values[k] = parseScalar(tokens[k], vertex.properties[k]);
        }
        else
        {
            in.read((char*)&record[0], record.size());
            if (!in) throw PclError("Point cloud file is truncated; expected PLY vertices.");
            for (size_t k = 0; k < vertex.properties.size(); ++k)
                values[k] = readScalar(&record[vertex.properties[k].offset], vertex.properties[k], littleEndian);
        }

        Point point;
        point.position = Vec3(values[x], values[y], values[z]);
        if (!finite(point.position)) continue;
        if (colorIsByte)
        {
            point.hasColor = true;
            point.color = Color(clampByte(values[r]), clampByte(values[g]), clampByte(values[b]),
                                a >= 0 ? clampByte(values[a]) : 255);
        }
        if (intensity >= 0) { point.hasIntensity = true; point.intensity = (float)values[intensity]; }
        if (nx >= 0 && ny >= 0 && nz >= 0 && finite(values[nx]) && finite(values[ny]) && finite(values[nz]))
        {
            point.hasNormal = true;
            point.normal = Vec3(values[nx], values[ny], values[nz]);
        }
        point.index = (uint64_t)scan->points.size();
        scan->bounds.expand(point.position);
        scan->points.push_back(point);
    }
    return makeDocument(path, FileKind::Ply, scan);
}
}
