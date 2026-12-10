#include "PclExport.h"

#include <osgDB/ConvertUTF>
#include <osgDB/FileUtils>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <sstream>

#include "3rdparty/laszip/laszip_api.h"
#include "PclSupport.h"

namespace pclio
{
namespace
{
float intensity01(const Point& point)
{
    if (!point.hasIntensity || !finite((double)point.intensity)) return 1.0f;
    float value = point.intensity;
    if (value < 0.0f) return 0.0f;
    if (value > 1.0f) return 1.0f;
    return value;
}

Color colorOrWhite(const Point& point)
{
    return point.hasColor ? point.color : Color(255, 255, 255);
}

std::string jsonString(const std::string& value)
{
    std::string result = "\"";
    for (size_t i = 0; i < value.size(); ++i)
    {
        unsigned char ch = (unsigned char)value[i];
        if (ch == '"') result += "\\\"";
        else if (ch == '\\') result += "\\\\";
        else if (ch == '\n') result += "\\n";
        else if (ch == '\r') result += "\\r";
        else if (ch == '\t') result += "\\t";
        else if (ch < 32)
        {
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", (int)ch);
            result += buffer;
        }
        else result.push_back((char)ch);
    }
    result += "\"";
    return result;
}

std::string jsonNumber(double value, int precision = 4)
{
    if (!finite(value)) return "null";
    std::ostringstream stream;
    stream << std::setprecision(precision) << value;
    return stream.str();
}

std::string jsonVec(const Vec3& value)
{
    return "[" + jsonNumber(value.x) + "," + jsonNumber(value.y) + "," + jsonNumber(value.z) + "]";
}

std::string numberText(double value, int precision)
{
    if (!finite(value)) return "0";
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(precision) << value;
    return stream.str();
}

void appendBytes(std::vector<unsigned char>& target, const void* source, size_t count)
{
    const unsigned char* bytes = (const unsigned char*)source;
    target.insert(target.end(), bytes, bytes + count);
}

class ByteWriter
{
public:
    std::vector<unsigned char> data;

    void u8(unsigned char value) { data.push_back(value); }
    void i16(int16_t value, bool littleEndian = true) { u16((uint16_t)value, littleEndian); }
    void u16(uint16_t value, bool littleEndian = true)
    {
        unsigned char bytes[2];
        bytes[0] = (unsigned char)(value & 0xff);
        bytes[1] = (unsigned char)((value >> 8) & 0xff);
        if (littleEndian) appendBytes(data, bytes, 2);
        else { data.push_back(bytes[1]); data.push_back(bytes[0]); }
    }
    void u32(uint32_t value, bool littleEndian = true)
    {
        unsigned char bytes[4];
        for (int i = 0; i < 4; ++i) bytes[i] = (unsigned char)((value >> (i * 8)) & 0xff);
        if (littleEndian) appendBytes(data, bytes, 4);
        else for (int i = 3; i >= 0; --i) data.push_back(bytes[i]);
    }
    void u64(uint64_t value, bool littleEndian = true)
    {
        unsigned char bytes[8];
        for (int i = 0; i < 8; ++i) bytes[i] = (unsigned char)((value >> (i * 8)) & 0xff);
        if (littleEndian) appendBytes(data, bytes, 8);
        else for (int i = 7; i >= 0; --i) data.push_back(bytes[i]);
    }
    void f32(float value, bool littleEndian = true)
    {
        uint32_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        u32(bits, littleEndian);
    }
    void ascii(const std::string& value) { appendBytes(data, value.data(), value.size()); }
};

void writeAllBytes(const std::string& path, const std::vector<unsigned char>& data)
{
    std::ofstream out(path.c_str(), std::ios::out | std::ios::binary | std::ios::trunc);
    if (!out) throw PclError("Cannot write point cloud file: " + path);
    if (!data.empty()) out.write((const char*)&data[0], (std::streamsize)data.size());
    if (!out) throw PclError("Cannot write point cloud file: " + path);
}

void writeTextFile(const std::string& path, const std::string& text)
{
    std::vector<unsigned char> data;
    appendBytes(data, text.data(), text.size());
    writeAllBytes(path, data);
}

std::vector<Point> validPoints(const Document& document, const ReadOptions& options,
                               size_t& skippedPoints)
{
    std::vector<Point> result;
    document.readAllPoints(result, options);
    std::vector<Point> valid;
    valid.reserve(result.size());
    skippedPoints = 0;
    for (size_t i = 0; i < result.size(); ++i)
    {
        if (finite(result[i].position)) valid.push_back(result[i]);
        else ++skippedPoints;
    }
    return valid;
}

bool hasAnyColor(const std::vector<Point>& points)
{
    for (size_t i = 0; i < points.size(); ++i) if (points[i].hasColor) return true;
    return false;
}

bool hasAnyNormal(const std::vector<Point>& points)
{
    for (size_t i = 0; i < points.size(); ++i) if (points[i].hasNormal) return true;
    return false;
}

bool hasAnyIntensity(const std::vector<Point>& points)
{
    for (size_t i = 0; i < points.size(); ++i) if (points[i].hasIntensity) return true;
    return false;
}

void ensureParentDirectory(const std::string& path)
{
    std::string directory = directoryOf(path);
    if (directory.empty()) return;
    std::string current;
    size_t begin = 0;
    if (directory.size() >= 3 && directory[1] == ':' &&
        (directory[2] == '/' || directory[2] == '\\'))
    {
        current = directory.substr(0, 3);
        begin = 3;
    }
    while (begin <= directory.size())
    {
        size_t end = directory.find_first_of("/\\", begin);
        if (end == std::string::npos) end = directory.size();
        if (end > begin)
        {
            current += directory.substr(begin, end - begin);
            osgDB::makeDirectory(current);
        }
        if (end == directory.size()) break;
        current += directory[end];
        begin = end + 1;
    }
}
}

size_t exportLas(const Document& document, const std::string& path, bool compress,
                 const ExportOptions& options, size_t& skippedPoints)
{
    if (options.version != 2 && options.version != 4)
        throw PclError("Unsupported point cloud feature: LAS version");
    if (options.pointFormat != 2 && options.pointFormat != 6 &&
        options.pointFormat != 7 && options.pointFormat != 8)
        throw PclError("Unsupported point cloud feature: LAS point format");
    if ((options.version == 4 && options.pointFormat == 2) ||
        (options.version == 2 && options.pointFormat != 2))
        throw PclError("Unsupported point cloud feature: LAS version/point format combination");
    if (!finite(options.scale) || options.scale <= 0.0)
        throw PclError("Invalid LAS export scale");

    std::vector<Point> points;
    document.readAllPoints(points, options.readOptions);
    points.erase(std::remove_if(points.begin(), points.end(), [](const Point& p) { return !finite(p.position); }),
                 points.end());
    skippedPoints = 0;
    if (points.empty()) return 0;
    if (points.size() > (size_t)std::numeric_limits<uint32_t>::max() && options.version < 4)
        throw PclError("Too many points for LAS 1.2");

    Bounds bounds;
    for (size_t i = 0; i < points.size(); ++i) bounds.expand(points[i].position);
    Vec3 offset = options.hasOffset ? options.offset : bounds.min;
    int recordSize = (options.pointFormat == 2) ? 26 : ((options.pointFormat == 6) ? 30 :
                     ((options.pointFormat == 7) ? 36 : 38));

    laszip_POINTER writer = NULL;
    if (laszip_create(&writer)) throw PclError("Cannot create LASzip writer");
    laszip_header* header = NULL;
    if (laszip_get_header_pointer(writer, &header) || !header)
    {
        laszip_destroy(writer);
        throw PclError("Cannot access LASzip writer header");
    }
    header->version_major = 1;
    header->version_minor = (uint8_t)options.version;
    header->x_scale_factor = header->y_scale_factor = header->z_scale_factor = options.scale;
    header->x_offset = offset.x; header->y_offset = offset.y; header->z_offset = offset.z;
    header->max_x = bounds.max.x; header->min_x = bounds.min.x;
    header->max_y = bounds.max.y; header->min_y = bounds.min.y;
    header->max_z = bounds.max.z; header->min_z = bounds.min.z;
    header->number_of_point_records = (uint32_t)std::min((size_t)std::numeric_limits<uint32_t>::max(), points.size());
    header->extended_number_of_point_records = (uint64_t)points.size();
    if (laszip_set_point_type_and_size(writer, (uint8_t)options.pointFormat, (uint16_t)recordSize))
    {
        laszip_destroy(writer);
        throw PclError("Cannot configure LASzip writer");
    }

    std::string utf8Path = osgDB::convertStringFromCurrentCodePageToUTF8(path);
    if (laszip_open_writer(writer, utf8Path.c_str(), compress ? 1 : 0))
    {
        char* message = NULL;
        laszip_get_error(writer, &message);
        std::string error = message ? message : "unknown LASzip error";
        laszip_destroy(writer);
        throw PclError("Cannot write " + path + ": " + error);
    }

    laszip_point* output = NULL;
    laszip_get_point_pointer(writer, &output);
    for (size_t i = 0; i < points.size(); ++i)
    {
        const Point& point = points[i];
        output->X = (int32_t)roundToEven((point.position.x - offset.x) / options.scale);
        output->Y = (int32_t)roundToEven((point.position.y - offset.y) / options.scale);
        output->Z = (int32_t)roundToEven((point.position.z - offset.z) / options.scale);
        output->intensity = (uint16_t)roundToEven((double)intensity01(point) * 65535.0);
        output->return_number = 1;
        output->number_of_returns = 1;
        uint8_t classification = point.hasClassification ? point.classification : 0;
        Color color = colorOrWhite(point);
        if (options.pointFormat == 2)
        {
            output->classification = (uint8_t)(classification & 0x1F);
            output->rgb[0] = (uint16_t)((int)color.r * 257);
            output->rgb[1] = (uint16_t)((int)color.g * 257);
            output->rgb[2] = (uint16_t)((int)color.b * 257);
        }
        else
        {
            output->extended_classification = classification;
            output->rgb[0] = (uint16_t)((int)color.r * 257);
            output->rgb[1] = (uint16_t)((int)color.g * 257);
            output->rgb[2] = (uint16_t)((int)color.b * 257);
        }
        if (laszip_write_point(writer) != 0) break;
    }
    laszip_close_writer(writer);
    laszip_destroy(writer);
    return points.size();
}

size_t exportXyz(const Document& document, const std::string& path,
                 const ReadOptions& options, size_t& skippedPoints)
{
    std::vector<Point> points;
    document.readAllPoints(points, options);
    std::ofstream out(path.c_str(), std::ios::out | std::ios::trunc);
    if (!out) throw PclError("Cannot write point cloud file: " + path);
    skippedPoints = 0;
    size_t written = 0;
    for (size_t i = 0; i < points.size(); ++i)
    {
        const Point& point = points[i];
        if (!finite(point.position)) { ++skippedPoints; continue; }
        out << std::fixed << std::setprecision(4) << point.position.x << ' ' << point.position.y << ' '
            << point.position.z;
        if (point.hasColor)
        {
            Color color = point.color;
            out << ' ' << (int)color.r << ' ' << (int)color.g << ' ' << (int)color.b;
        }
        else if (point.hasIntensity)
            out << ' ' << std::setprecision(3) << point.intensity;
        out << '\n';
        ++written;
    }
    return written;
}

size_t exportPts(const Document& document, const std::string& path,
                 const ReadOptions& options, size_t& skippedPoints)
{
    std::vector<Point> points;
    document.readAllPoints(points, options);
    std::vector<Point> valid;
    for (size_t i = 0; i < points.size(); ++i)
    {
        if (finite(points[i].position)) valid.push_back(points[i]);
        else ++skippedPoints;
    }
    std::ofstream out(path.c_str(), std::ios::out | std::ios::trunc);
    if (!out) throw PclError("Cannot write point cloud file: " + path);
    out << valid.size() << '\n';
    for (size_t i = 0; i < valid.size(); ++i)
    {
        const Point& point = valid[i];
        Color color = colorOrWhite(point);
        out << std::fixed << std::setprecision(4) << point.position.x << ' ' << point.position.y << ' '
            << point.position.z << ' ' << (int)roundToEven((double)intensity01(point) * 2047.0)
            << ' ' << (int)color.r << ' ' << (int)color.g << ' ' << (int)color.b << '\n';
    }
    return valid.size();
}

size_t exportJson(const Document& document, const std::string& path, long long maxSamplePoints,
                  const ReadOptions& options, size_t& skippedPoints)
{
    std::ofstream out(path.c_str(), std::ios::out | std::ios::trunc);
    if (!out) throw PclError("Cannot write point cloud file: " + path);
    skippedPoints = 0;

    const char* kindNames[] = { "Unknown", "Las", "Pcd", "Ply", "Pts", "Xyz", "Laz", "Copc" };
    std::string kindName = "Unknown";
    if ((int)document.kind >= 0 && (int)document.kind < (int)(sizeof(kindNames) / sizeof(kindNames[0])))
        kindName = kindNames[(int)document.kind];
    out << "{\n  \"format\": " << jsonString(kindName)
        << ",\n  \"fileName\": " << jsonString(stemName(document.filePath))
        << ",\n  \"fileSize\": " << document.fileSize
        << ",\n  \"totalPointCount\": " << document.totalPointCount();
    if (!document.coordinateSystem.empty())
        out << ",\n  \"coordinateSystem\": " << jsonString(document.coordinateSystem);
    Bounds bounds = document.overallBounds();
    out << ",\n  \"overallBounds\": ";
    if (bounds.empty()) out << "null";
    else out << "{\"min\":" << jsonVec(bounds.min) << ",\"max\":" << jsonVec(bounds.max) << "}";

    out << ",\n  \"metadata\": {";
    bool first = true;
    for (std::map<std::string, std::string>::const_iterator itr = document.metadata.begin();
         itr != document.metadata.end(); ++itr)
    {
        if (!first) out << ',';
        first = false;
        out << '\n' << "    " << jsonString(itr->first) << ": " << jsonString(itr->second);
    }
    out << "\n  },\n  \"scans\": [";
    for (size_t i = 0; i < document.scans.size(); ++i)
    {
        ScanPtr scan = document.scans[i];
        if (i) out << ',';
        out << "\n    {\"id\": " << jsonString(scan->id) << ", \"name\": " << jsonString(scan->name)
            << ", \"pointCount\": " << scan->pointCount
            << ", \"hasColors\": " << (scan->hasColors ? "true" : "false")
            << ", \"hasNormals\": " << (scan->hasNormals ? "true" : "false")
            << ", \"hasIntensities\": " << (scan->hasIntensities ? "true" : "false")
            << ", \"transform\": {\"translation\":" << jsonVec(scan->transform.translation)
            << ",\"rotation\":[0,0,0],\"scale\":" << jsonVec(scan->transform.scale) << "}}";
    }
    out << "\n  ]";

    if (maxSamplePoints > 0)
    {
        ReadOptions sampleOptions(options);
        sampleOptions.maxPoints = maxSamplePoints;
        std::vector<Point> samples;
        document.readAllPoints(samples, sampleOptions);
        out << ",\n  \"samplePoints\": [";
        size_t written = 0;
        for (size_t i = 0; i < samples.size(); ++i)
        {
            const Point& point = samples[i];
            if (!finite(point.position)) { ++skippedPoints; continue; }
            if (written) out << ',';
            ++written;
            out << "\n    {\"x\":" << jsonNumber(point.position.x) << ",\"y\":"
                << jsonNumber(point.position.y) << ",\"z\":" << jsonNumber(point.position.z);
            if (point.hasIntensity) out << ",\"intensity\":" << jsonNumber(point.intensity, 3);
            if (point.hasColor)
                out << ",\"r\":" << (int)point.color.r << ",\"g\":" << (int)point.color.g
                    << ",\"b\":" << (int)point.color.b;
            out << '}';
        }
        out << "\n  ]";
    }
    out << "\n}\n";
    return 0;
}

namespace
{
void appendPlyProperties(std::vector<std::string>& lines, bool hasColors,
                         bool hasNormals, bool hasIntensity)
{
    lines.push_back("property float x");
    lines.push_back("property float y");
    lines.push_back("property float z");
    if (hasIntensity) lines.push_back("property float intensity");
    if (hasColors)
    {
        lines.push_back("property uchar red");
        lines.push_back("property uchar green");
        lines.push_back("property uchar blue");
    }
    if (hasNormals)
    {
        lines.push_back("property float nx");
        lines.push_back("property float ny");
        lines.push_back("property float nz");
    }
}

void appendPcdField(std::vector<std::string>& fields, std::vector<std::string>& sizes,
                    std::vector<std::string>& types, std::vector<std::string>& counts,
                    const char* name, const char* size, const char* type)
{
    fields.push_back(name);
    sizes.push_back(size);
    types.push_back(type);
    counts.push_back("1");
}

void writePinPointChannel(ByteWriter& writer, const std::string& name,
                          size_t tagSize, const std::vector<unsigned char>& payload)
{
    writer.u32((uint32_t)name.size());
    writer.ascii(name);
    writer.u32(0);
    writer.u64((uint64_t)tagSize + (uint64_t)payload.size());
    for (size_t i = 0; i < tagSize; ++i) writer.u8(0);
    if (!payload.empty()) appendBytes(writer.data, &payload[0], payload.size());
}

std::string sanitizePinPointId(const std::string& value)
{
    std::string result;
    for (size_t i = 0; i < value.size(); ++i)
    {
        unsigned char ch = (unsigned char)value[i];
        if (std::isalnum(ch) || ch == '_' || ch == '-') result.push_back((char)ch);
        else result.push_back('_');
    }
    return result.empty() ? std::string("scan") : result;
}

struct EdgeWiseCell
{
    int64_t x, y, z;
    EdgeWiseCell() : x(0), y(0), z(0) {}
    EdgeWiseCell(int64_t vx, int64_t vy, int64_t vz) : x(vx), y(vy), z(vz) {}
    bool operator<(const EdgeWiseCell& other) const
    {
        if (x != other.x) return x < other.x;
        if (y != other.y) return y < other.y;
        return z < other.z;
    }
};

struct EdgeWiseCluster
{
    EdgeWiseCell cell;
    std::vector<Point> points;
};

int64_t edgeWiseCellIndex(double value, double cellSize)
{
    double scaled = std::floor(value / cellSize);
    if (!finite(scaled) || scaled < -9.0e15 || scaled > 9.0e15) return 0;
    return (int64_t)scaled;
}

void writeEdgeWiseClusters(const std::string& path,
                           const std::vector<EdgeWiseCluster>& clusters,
                           double scale, double cellSize)
{
    if (clusters.size() > (size_t)std::numeric_limits<uint32_t>::max())
        throw PclError("Too many EdgeWise clusters");
    ByteWriter writer;
    writer.u32((uint32_t)clusters.size());
    for (size_t clusterIndex = 0; clusterIndex < clusters.size(); ++clusterIndex)
    {
        const EdgeWiseCell& cell = clusters[clusterIndex].cell;
        const std::vector<Point>& points = clusters[clusterIndex].points;
        if (points.size() > (size_t)std::numeric_limits<int32_t>::max())
            throw PclError("Too many points in one EdgeWise cluster");
        Vec3 center((cell.x + 0.5) * cellSize, (cell.y + 0.5) * cellSize,
                    (cell.z + 0.5) * cellSize);
        writer.f32((float)center.x);
        writer.f32((float)center.y);
        writer.f32((float)center.z);
        writer.u32((uint32_t)points.size());
        for (size_t i = 0; i < points.size(); ++i)
        {
            double dx = roundToEven((points[i].position.x - center.x) / scale);
            double dy = roundToEven((points[i].position.y - center.y) / scale);
            double dz = roundToEven((points[i].position.z - center.z) / scale);
            dx = std::max(-32768.0, std::min(32767.0, dx));
            dy = std::max(-32768.0, std::min(32767.0, dy));
            dz = std::max(-32768.0, std::min(32767.0, dz));
            writer.i16((int16_t)dx);
            writer.i16((int16_t)dy);
            writer.i16((int16_t)dz);
        }
    }
    writeAllBytes(path, writer.data);
}
}

size_t exportPly(const Document& document, const std::string& path,
                 const ExportOptions& options, size_t& skippedPoints)
{
    std::vector<Point> points = validPoints(document, options.readOptions, skippedPoints);
    bool colors = hasAnyColor(points);
    bool normals = hasAnyNormal(points);
    bool intensity = hasAnyIntensity(points);

    std::string format = lowerCase(options.plyFormat);
    if (format.empty()) format = "binary_little_endian";
    bool ascii = (format == "ascii");
    bool bigEndian = (format == "binary_big_endian");
    if (!ascii && format != "binary_little_endian" && !bigEndian)
        throw PclError("Unsupported PLY export format: " + options.plyFormat);

    std::vector<std::string> lines;
    lines.push_back("ply");
    lines.push_back("format " + format + " 1.0");
    lines.push_back("comment Exported by osgVerse osgdb_points");
    lines.push_back("element vertex " + numberText((double)points.size(), 0));
    appendPlyProperties(lines, colors, normals, intensity);
    lines.push_back("end_header");

    std::ostringstream header;
    header.imbue(std::locale::classic());
    for (size_t i = 0; i < lines.size(); ++i) header << lines[i] << '\n';
    std::string headerText = header.str();

    std::vector<unsigned char> data(headerText.begin(), headerText.end());
    ByteWriter writer;
    for (size_t i = 0; i < points.size(); ++i)
    {
        const Point& point = points[i];
        if (ascii)
        {
            std::ostringstream line;
            line.imbue(std::locale::classic());
            line << std::setprecision(9) << point.position.x << ' ' << point.position.y << ' '
                 << point.position.z;
            if (intensity) line << ' ' << (point.hasIntensity ? point.intensity : 0.0f);
            if (colors)
            {
                Color color = colorOrWhite(point);
                line << ' ' << (int)color.r << ' ' << (int)color.g << ' ' << (int)color.b;
            }
            if (normals)
            {
                Vec3 normal = point.hasNormal ? point.normal : Vec3(0.0, 0.0, 1.0);
                line << ' ' << normal.x << ' ' << normal.y << ' ' << normal.z;
            }
            line << '\n';
            std::string text = line.str();
            appendBytes(data, text.data(), text.size());
            continue;
        }

        bool little = !bigEndian;
        writer.f32((float)point.position.x, little);
        writer.f32((float)point.position.y, little);
        writer.f32((float)point.position.z, little);
        if (intensity) writer.f32(point.hasIntensity ? point.intensity : 0.0f, little);
        if (colors)
        {
            Color color = colorOrWhite(point);
            writer.u8(color.r); writer.u8(color.g); writer.u8(color.b);
        }
        if (normals)
        {
            Vec3 normal = point.hasNormal ? point.normal : Vec3(0.0, 0.0, 1.0);
            writer.f32((float)normal.x, little);
            writer.f32((float)normal.y, little);
            writer.f32((float)normal.z, little);
        }
    }
    if (!ascii && !writer.data.empty()) appendBytes(data, &writer.data[0], writer.data.size());
    writeAllBytes(path, data);
    return points.size();
}

size_t exportPcd(const Document& document, const std::string& path,
                 const ExportOptions& options, size_t& skippedPoints)
{
    std::vector<Point> points = validPoints(document, options.readOptions, skippedPoints);
    bool colors = hasAnyColor(points);
    bool normals = hasAnyNormal(points);
    bool intensity = hasAnyIntensity(points);

    std::string format = lowerCase(options.pcdFormat);
    if (format.empty()) format = "binary";
    if (format != "ascii" && format != "binary")
        throw PclError("Unsupported PCD export format: " + options.pcdFormat);

    std::vector<std::string> fields, sizes, types, counts;
    appendPcdField(fields, sizes, types, counts, "x", "4", "F");
    appendPcdField(fields, sizes, types, counts, "y", "4", "F");
    appendPcdField(fields, sizes, types, counts, "z", "4", "F");
    if (normals)
    {
        appendPcdField(fields, sizes, types, counts, "normal_x", "4", "F");
        appendPcdField(fields, sizes, types, counts, "normal_y", "4", "F");
        appendPcdField(fields, sizes, types, counts, "normal_z", "4", "F");
    }
    if (colors) appendPcdField(fields, sizes, types, counts, "rgb", "4", "U");
    if (intensity) appendPcdField(fields, sizes, types, counts, "intensity", "4", "F");

    std::ostringstream header;
    header.imbue(std::locale::classic());
    header << "# .PCD v0.7 - point cloud data file format\nVERSION 0.7\nFIELDS";
    for (size_t i = 0; i < fields.size(); ++i) header << ' ' << fields[i];
    header << "\nSIZE";
    for (size_t i = 0; i < sizes.size(); ++i) header << ' ' << sizes[i];
    header << "\nTYPE";
    for (size_t i = 0; i < types.size(); ++i) header << ' ' << types[i];
    header << "\nCOUNT";
    for (size_t i = 0; i < counts.size(); ++i) header << ' ' << counts[i];
    header << "\nWIDTH " << points.size() << "\nHEIGHT 1\n"
           << "VIEWPOINT 0 0 0 1 0 0 0\nPOINTS " << points.size()
           << "\nDATA " << format << '\n';
    std::string headerText = header.str();

    ByteWriter binary;
    std::vector<unsigned char> data(headerText.begin(), headerText.end());
    for (size_t i = 0; i < points.size(); ++i)
    {
        const Point& point = points[i];
        if (format == "ascii")
        {
            std::ostringstream line;
            line.imbue(std::locale::classic());
            line << std::setprecision(9) << point.position.x << ' ' << point.position.y << ' '
                 << point.position.z;
            if (normals)
            {
                Vec3 normal = point.hasNormal ? point.normal : Vec3(0.0, 0.0, 1.0);
                line << ' ' << normal.x << ' ' << normal.y << ' ' << normal.z;
            }
            if (colors)
            {
                Color color = colorOrWhite(point);
                uint32_t packed = ((uint32_t)color.r << 16) | ((uint32_t)color.g << 8) |
                                  (uint32_t)color.b;
                line << ' ' << packed;
            }
            if (intensity) line << ' ' << (point.hasIntensity ? point.intensity : 0.0f);
            line << '\n';
            std::string text = line.str();
            appendBytes(data, text.data(), text.size());
            continue;
        }

        binary.f32((float)point.position.x);
        binary.f32((float)point.position.y);
        binary.f32((float)point.position.z);
        if (normals)
        {
            Vec3 normal = point.hasNormal ? point.normal : Vec3(0.0, 0.0, 1.0);
            binary.f32((float)normal.x); binary.f32((float)normal.y); binary.f32((float)normal.z);
        }
        if (colors)
        {
            Color color = colorOrWhite(point);
            binary.u32(((uint32_t)color.r << 16) | ((uint32_t)color.g << 8) | (uint32_t)color.b);
        }
        if (intensity) binary.f32(point.hasIntensity ? point.intensity : 0.0f);
    }
    if (format == "binary" && !binary.data.empty())
        appendBytes(data, &binary.data[0], binary.data.size());
    writeAllBytes(path, data);
    return points.size();
}

size_t exportEdgeWise(const Document& document, const std::string& path,
                      const ExportOptions& options, size_t& skippedPoints)
{
    std::vector<Point> points = validPoints(document, options.readOptions, skippedPoints);
    double scale = options.readOptions.edgeWiseCoordinateScale;
    if (!finite(scale) || scale <= 0.0)
        throw PclError("Invalid EdgeWise coordinate scale");
    double cellSize = scale * 30000.0;
    std::map<EdgeWiseCell, size_t> clusterIndices;
    std::vector<EdgeWiseCluster> clusters;
    for (size_t i = 0; i < points.size(); ++i)
    {
        EdgeWiseCell cell(edgeWiseCellIndex(points[i].position.x, cellSize),
                          edgeWiseCellIndex(points[i].position.y, cellSize),
                          edgeWiseCellIndex(points[i].position.z, cellSize));
        std::map<EdgeWiseCell, size_t>::iterator found = clusterIndices.find(cell);
        if (found == clusterIndices.end())
        {
            EdgeWiseCluster cluster;
            cluster.cell = cell;
            cluster.points.push_back(points[i]);
            clusterIndices[cell] = clusters.size();
            clusters.push_back(cluster);
        }
        else clusters[found->second].points.push_back(points[i]);
    }

    std::string clusterPath = path;
    if (endsWithIgnoreCase(path, ".c3db"))
        clusterPath = joinPath(directoryOf(path), stemName(path) + ".c3ptx");

    writeEdgeWiseClusters(clusterPath, clusters, scale, cellSize);
    if (endsWithIgnoreCase(path, ".c3ptx")) return points.size();

    Bounds bounds;
    for (size_t i = 0; i < points.size(); ++i) bounds.expand(points[i].position);
    double mx = bounds.empty() ? 0.0 : bounds.max.x;
    double my = bounds.empty() ? 0.0 : bounds.max.y;
    double mz = bounds.empty() ? 0.0 : bounds.max.z;
    double nx = bounds.empty() ? 0.0 : bounds.min.x;
    double ny = bounds.empty() ? 0.0 : bounds.min.y;
    double nz = bounds.empty() ? 0.0 : bounds.min.z;

    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::setprecision(17)
         << "_Tree ( " << mx << ' ' << my << ' ' << mz << " ) ( " << nx << ' ' << ny << ' '
         << nz << " )\n";
    if (!clusters.empty())
        text << "1 (Count:" << points.size() << " File: \"" << fileNameOf(clusterPath) << "\"\n";
    writeTextFile(path, text.str());
    return points.size();
}

size_t exportSbf(const Document& document, const std::string& path,
                 const ExportOptions& options, size_t& skippedPoints)
{
    std::vector<Point> points = validPoints(document, options.readOptions, skippedPoints);
    bool colors = hasAnyColor(points);
    bool normals = hasAnyNormal(points);
    bool intensity = hasAnyIntensity(points);

    std::vector<std::string> names;
    int intensityIndex = -1, redIndex = -1, greenIndex = -1, blueIndex = -1;
    int nxIndex = -1, nyIndex = -1, nzIndex = -1;
    if (intensity) { intensityIndex = (int)names.size(); names.push_back("Intensity"); }
    if (colors)
    {
        redIndex = (int)names.size(); names.push_back("R");
        greenIndex = (int)names.size(); names.push_back("G");
        blueIndex = (int)names.size(); names.push_back("B");
    }
    if (normals)
    {
        nxIndex = (int)names.size(); names.push_back("NX");
        nyIndex = (int)names.size(); names.push_back("NY");
        nzIndex = (int)names.size(); names.push_back("NZ");
    }

    ByteWriter header;
    header.u8('*'); header.u8('*');
    header.u64((uint64_t)points.size(), false);
    header.u16((uint16_t)names.size(), false);
    for (int i = (int)header.data.size(); i < 64; ++i) header.u8(0);

    ByteWriter data;
    std::vector<float> scalars(names.size(), 0.0f);
    for (size_t i = 0; i < points.size(); ++i)
    {
        const Point& point = points[i];
        data.f32((float)point.position.x, false);
        data.f32((float)point.position.y, false);
        data.f32((float)point.position.z, false);
        if (intensityIndex >= 0) scalars[(size_t)intensityIndex] = point.intensity;
        if (colors)
        {
            Color color = colorOrWhite(point);
            scalars[(size_t)redIndex] = (float)color.r;
            scalars[(size_t)greenIndex] = (float)color.g;
            scalars[(size_t)blueIndex] = (float)color.b;
        }
        if (normals)
        {
            Vec3 normal = point.hasNormal ? point.normal : Vec3(0.0, 0.0, 1.0);
            scalars[(size_t)nxIndex] = (float)normal.x;
            scalars[(size_t)nyIndex] = (float)normal.y;
            scalars[(size_t)nzIndex] = (float)normal.z;
        }
        for (size_t field = 0; field < scalars.size(); ++field)
            data.f32(scalars[field], false);
    }
    if (!data.data.empty()) appendBytes(header.data, &data.data[0], data.data.size());
    writeAllBytes(path + ".data", header.data);

    std::ostringstream companion;
    companion.imbue(std::locale::classic());
    companion << "[SBF]\nPoints=" << points.size() << "\nGlobalShift=0, 0, 0\nGlobalScale=1\n"
              << "SFCount=" << names.size() << '\n';
    for (size_t i = 0; i < names.size(); ++i)
        companion << "SF" << (i + 1) << '=' << names[i] << '\n';
    writeTextFile(path, companion.str());
    return points.size();
}

size_t exportPinPoint(const Document& document, const std::string& path,
                      const ExportOptions& options, size_t& skippedPoints)
{
    std::vector<Point> points = validPoints(document, options.readOptions, skippedPoints);
    bool colors = hasAnyColor(points);
    bool normals = hasAnyNormal(points);
    bool intensity = hasAnyIntensity(points);
    std::string id = sanitizePinPointId(stemName(path));

    ByteWriter pointsChannel;
    ByteWriter colorsChannel;
    ByteWriter normalsChannel;
    ByteWriter intensityChannel;
    for (size_t i = 0; i < points.size(); ++i)
    {
        const Point& point = points[i];
        pointsChannel.f32((float)point.position.x);
        pointsChannel.f32((float)point.position.y);
        pointsChannel.f32((float)point.position.z);
        if (colors)
        {
            Color color = colorOrWhite(point);
            colorsChannel.u8(color.r); colorsChannel.u8(color.g);
            colorsChannel.u8(color.b); colorsChannel.u8(color.a);
        }
        if (normals)
        {
            Vec3 normal = point.hasNormal ? point.normal : Vec3(0.0, 0.0, 1.0);
            normalsChannel.f32((float)normal.x);
            normalsChannel.f32((float)normal.y);
            normalsChannel.f32((float)normal.z);
        }
        if (intensity)
            intensityChannel.u8((unsigned char)roundToEven((double)intensity01(point) * 255.0));
    }

    ByteWriter bin;
    for (int i = 0; i < 12; ++i) bin.u8(0);
    writePinPointChannel(bin, "Points", 6, pointsChannel.data);
    if (colors) writePinPointChannel(bin, "RGB8", 7, colorsChannel.data);
    if (normals) writePinPointChannel(bin, "Normals", 7, normalsChannel.data);
    if (intensity) writePinPointChannel(bin, "Intensities8", 7, intensityChannel.data);

    std::string root = directoryOf(path);
    std::string binPath;
    std::ostringstream manifest;
    manifest.imbue(std::locale::classic());
    manifest << "{\"ProjectHeader\":{\"projectName\":" << jsonString(stemName(path)) << "},";

    if (endsWithIgnoreCase(path, ".srf"))
    {
        binPath = joinPath(root, stemName(path) + ".srf.data/PointClouds/Input/" +
                           id + "_" + id + "/" + id + ".bin");
        ensureParentDirectory(binPath);
        manifest << "\"ScanPositions\":[{\"name\":" << jsonString(id) << ",\"hash\":"
                 << jsonString(id) << ",\"sop\":[1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1],\"Count\":"
                 << points.size() << "}]}";
    }
    else
    {
        binPath = joinPath(root, id + ".bin");
        manifest << "\"DataObjects\":[{\"HashId\":" << jsonString(id)
                 << ",\"Locations\":[{\"HashId\":" << jsonString(id)
                 << ",\"Pose\":[1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1]}]}]}";
    }

    writeAllBytes(binPath, bin.data);
    writeTextFile(path, manifest.str());
    return points.size();
}
}
