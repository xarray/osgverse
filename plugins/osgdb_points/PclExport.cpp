#include "PclExport.h"

#include <osgDB/ConvertUTF>

#include <algorithm>
#include <cstdio>
#include <iomanip>
#include <sstream>

#include "3rdparty/laszip/laszip_api.h"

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
}
