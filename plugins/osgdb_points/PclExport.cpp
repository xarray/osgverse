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
    void f64(double value, bool littleEndian = true)
    {
        uint64_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        u64(bits, littleEndian);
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

struct Wkt1Parser
{
    enum AxisRole { Any = 0, Horizontal = 1, Vertical = 2 };
    const std::string& text;
    size_t pos;

    explicit Wkt1Parser(const std::string& value) : text(value), pos(0) {}

    static bool equalsIgnoreCase(const std::string& a, const char* b)
    {
        size_t n = std::strlen(b);
        if (a.size() != n) return false;
        for (size_t i = 0; i < n; ++i)
            if (std::tolower((unsigned char)a[i]) != std::tolower((unsigned char)b[i])) return false;
        return true;
    }

    static bool equalsIgnoreCase(const std::string& a, const std::string& b)
    {
        return equalsIgnoreCase(a, b.c_str());
    }

    void skipSpace() { while (pos < text.size() && std::isspace((unsigned char)text[pos])) ++pos; }

    bool take(char token)
    {
        skipSpace();
        if (pos >= text.size() || text[pos] != token) return false;
        ++pos;
        return true;
    }

    bool comma() { return take(','); }

    bool open(char& end)
    {
        if (take('[')) { end = ']'; return true; }
        if (take('(')) { end = ')'; return true; }
        end = 0;
        return false;
    }

    std::string identifier()
    {
        skipSpace();
        size_t begin = pos;
        while (pos < text.size() &&
               (std::isalnum((unsigned char)text[pos]) || text[pos] == '_')) ++pos;
        return text.substr(begin, pos - begin);
    }

    std::string word()
    {
        std::string result = identifier();
        for (size_t i = 0; i < result.size(); ++i)
            result[i] = (char)std::toupper((unsigned char)result[i]);
        return result;
    }

    bool quoted()
    {
        if (!take('"')) return false;
        bool hasText = false;
        while (true)
        {
            size_t quote = text.find('"', pos);
            if (quote == std::string::npos) return false;
            hasText = hasText || !trim(text.substr(pos, quote - pos)).empty();
            pos = quote + 1;
            if (pos >= text.size() || text[pos] != '"') return hasText;
            hasText = true;
            ++pos;
        }
    }

    bool number(double& value)
    {
        skipSpace();
        size_t begin = pos;
        while (pos < text.size())
        {
            char ch = text[pos];
            if (std::isdigit((unsigned char)ch) || ch == '+' || ch == '-' || ch == '.' ||
                ch == 'e' || ch == 'E') ++pos;
            else break;
        }
        if (pos == begin) return false;
        if (!parseDouble(text.substr(begin, pos - begin), value) || !finite(value)) return false;
        return true;
    }

    bool hasChild(const std::string& kind)
    {
        Wkt1Parser lookahead(text);
        lookahead.pos = pos;
        return lookahead.comma() && equalsIgnoreCase(lookahead.identifier(), kind);
    }

    bool optionalChild(const std::string& kind)
    {
        if (!hasChild(kind)) return true;
        return child(kind, Any);
    }

    bool authority() { return optionalChild("AUTHORITY"); }

    bool axisDirection(AxisRole role)
    {
        std::string direction = word();
        if (direction == "NORTH" || direction == "SOUTH" || direction == "EAST" || direction == "WEST")
            return role == Any || role == Horizontal;
        if (direction == "UP" || direction == "DOWN")
            return role == Any || role == Vertical;
        if (direction == "OTHER") return role == Any;
        return false;
    }

    bool axes(int minWhenPresent, int maxCount, AxisRole role)
    {
        int count = 0;
        while (hasChild("AXIS"))
        {
            ++count;
            if (count > maxCount || !child("AXIS", role)) return false;
        }
        return count == 0 || count >= minWhenPresent;
    }

    bool parameters()
    {
        while (hasChild("PARAMETER"))
            if (!child("PARAMETER", Any)) return false;
        return true;
    }

    bool child(const std::string& kind, AxisRole role)
    {
        if (!comma()) return false;
        if (!equalsIgnoreCase(identifier(), kind)) return false;
        char end = 0;
        if (!open(end)) return false;
        if (kind == "TOWGS84")
        {
            int count = 0;
            do
            {
                double ignored = 0.0;
                if (++count > 7 || !number(ignored)) return false;
            } while (comma());
            return (count == 3 || count == 7) && take(end);
        }
        if (!quoted()) return false;
        bool valid = false;
        if (kind == "DATUM")
        {
            valid = child("SPHEROID", Any) && optionalChild("TOWGS84") && authority();
        }
        else if (kind == "SPHEROID")
        {
            double major = 0.0, inverseFlattening = 0.0;
            valid = comma() && number(major) && major > 0.0 && comma() &&
                    number(inverseFlattening) && (inverseFlattening == 0.0 || inverseFlattening > 1.0) &&
                    authority();
        }
        else if (kind == "PROJECTION") valid = authority();
        else if (kind == "UNIT")
        {
            double factor = 0.0;
            valid = comma() && number(factor) && factor > 0.0 && authority();
        }
        else if (kind == "PRIMEM" || kind == "VERT_DATUM" || kind == "LOCAL_DATUM")
        {
            double ignored = 0.0;
            valid = comma() && number(ignored) && authority();
        }
        else if (kind == "PARAMETER")
        {
            double ignored = 0.0;
            valid = comma() && number(ignored);
        }
        else if (kind == "AUTHORITY") valid = comma() && quoted();
        else if (kind == "AXIS") valid = comma() && axisDirection(role);
        return valid && take(end);
    }

    bool transform(int depth)
    {
        if (depth == 32) return false;
        std::string kind = word();
        char end = 0;
        if (!open(end)) return false;
        if (kind == "PARAM_MT")
        {
            if (!quoted() || !parameters()) return false;
        }
        else if (kind == "CONCAT_MT")
        {
            do { if (!transform(depth + 1)) return false; } while (comma());
        }
        else if (kind == "INVERSE_MT")
        {
            if (!transform(depth + 1)) return false;
        }
        else if (kind == "PASSTHROUGH_MT")
        {
            double ordinate = 0.0;
            if (!number(ordinate) || ordinate < 0.0 || ordinate != std::floor(ordinate) ||
                !comma() || !transform(depth + 1)) return false;
        }
        else return false;
        return take(end);
    }

    bool crsNamed(const std::string& kind, int depth, AxisRole role)
    {
        Wkt1Parser lookahead(text);
        lookahead.pos = pos;
        return equalsIgnoreCase(lookahead.identifier(), kind) && crs(depth + 1, role);
    }

    bool crs(int depth, AxisRole role)
    {
        if (depth == 32) return false;
        std::string kind = word();
        if (role == Horizontal &&
            kind != "GEOGCS" && kind != "PROJCS" && kind != "LOCAL_CS") return false;
        char end = 0;
        if (!open(end) || !quoted()) return false;
        bool valid = false;
        if (kind == "GEOGCS")
        {
            valid = child("DATUM", Any) && child("PRIMEM", Any) && child("UNIT", Any) &&
                    axes(2, 2, role) && authority();
        }
        else if (kind == "PROJCS")
        {
            valid = comma() && crsNamed("GEOGCS", depth, Any) && child("PROJECTION", Any) &&
                    parameters() && child("UNIT", Any) && axes(2, 2, role) && authority();
        }
        else if (kind == "GEOCCS")
        {
            valid = child("DATUM", Any) && child("PRIMEM", Any) && child("UNIT", Any) &&
                    axes(3, 3, Any) && authority();
        }
        else if (kind == "VERT_CS")
        {
            valid = child("VERT_DATUM", Any) && child("UNIT", Any) && axes(1, 1, role) && authority();
        }
        else if (kind == "LOCAL_CS")
        {
            valid = child("LOCAL_DATUM", Any) && child("UNIT", Any) && child("AXIS", role) &&
                    (role == Horizontal ? child("AXIS", role) : axes(0, 0x7fffffff, Any)) && authority();
        }
        else if (kind == "COMPD_CS")
        {
            valid = comma() && crs(depth + 1, Horizontal) && comma() &&
                    crsNamed("VERT_CS", depth, Vertical) && authority();
        }
        else if (kind == "FITTED_CS")
        {
            valid = comma() && transform(depth + 1) && comma() && crs(depth + 1, Any);
        }
        return valid && take(end);
    }
};

bool isWkt1CoordinateSystem(const std::string& text)
{
    if (text.find('\0') != std::string::npos) return false;
    Wkt1Parser parser(text);
    if (!parser.crs(0, Wkt1Parser::Any)) return false;
    parser.skipSpace();
    return parser.pos == text.size();
}

void convertWktToSquareBrackets(std::vector<unsigned char>& utf8)
{
    bool quoted = false;
    for (size_t i = 0; i < utf8.size(); ++i)
    {
        unsigned char ch = utf8[i];
        if (ch == '"') quoted = !quoted;
        else if (!quoted && ch == '(') utf8[i] = '[';
        else if (!quoted && ch == ')') utf8[i] = ']';
    }
}

bool parseProjectedEpsg(const std::string& coordinateSystem, unsigned int& code)
{
    code = 0;
    std::string text = trim(coordinateSystem);
    if (text.size() <= 5) return false;
    if (lowerCase(text.substr(0, 5)) != "epsg:") return false;
    unsigned long long value = 0;
    if (!parseUnsigned(text.substr(5), value)) return false;
    if (value < 1 || value > 65535) return false;
    if (value >= 4000 && value <= 4999) return false;
    if (value == 32767) return false;
    code = (unsigned int)value;
    return true;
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
    const bool is14 = (options.version == 4);

    std::vector<Point> points;
    document.readAllPoints(points, options.readOptions);
    points.erase(std::remove_if(points.begin(), points.end(), [](const Point& p) { return !finite(p.position); }),
                 points.end());
    skippedPoints = 0;
    if (points.empty()) return 0;
    if (points.size() > (size_t)std::numeric_limits<uint32_t>::max() && !is14)
        throw PclError("Too many points for LAS 1.2");

    // Coordinate system records. LAS 1.4 formats 6-8 require a complete OGC WKT1
    // string in a record 2112 VLR with the WKT global-encoding bit set.
    std::string coordinateSystem = trim(options.wkt.empty() ? document.coordinateSystem : options.wkt);
    std::vector<unsigned char> wktData;
    std::vector<unsigned char> geotiffData;
    if (is14)
    {
        if (coordinateSystem.empty())
            throw PclError("LAS 1.4 point formats 6 to 8 require an OGC WKT1 coordinate system "
                           "(set Document::coordinateSystem or the WKT option)");
        if (!isWkt1CoordinateSystem(coordinateSystem))
            throw PclError("LAS 1.4 point formats 6 to 8 require a complete OGC WKT1 coordinate system");
        if (coordinateSystem.size() + 1 > 65535)
            throw PclError("The WKT coordinate system is too long for a LAS variable length record");
        wktData.assign(coordinateSystem.begin(), coordinateSystem.end());
        convertWktToSquareBrackets(wktData);
        wktData.push_back(0);
    }
    else if (options.writeCoordinateSystem)
    {
        unsigned int code = 0;
        if (parseProjectedEpsg(coordinateSystem, code))
        {
            geotiffData.resize(24, 0);
            geotiffData[0] = 1; geotiffData[1] = 0; // key directory version 1
            geotiffData[2] = 1; geotiffData[3] = 0; // key revision 1
            geotiffData[4] = 0; geotiffData[5] = 0; // minor revision 0
            geotiffData[6] = 2; geotiffData[7] = 0; // number of keys
            geotiffData[8] = 0; geotiffData[9] = 4; // GTModelTypeGeoKey 1024
            geotiffData[14] = 1; geotiffData[15] = 0; // ModelTypeProjected
            geotiffData[16] = 0; geotiffData[17] = 12; // ProjectedCSTypeGeoKey 3072
            geotiffData[22] = (unsigned char)(code & 0xff);
            geotiffData[23] = (unsigned char)((code >> 8) & 0xff);
        }
    }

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
    header->header_size = is14 ? 375 : 227;
    header->offset_to_point_data = header->header_size;
    header->x_scale_factor = header->y_scale_factor = header->z_scale_factor = options.scale;
    header->x_offset = offset.x; header->y_offset = offset.y; header->z_offset = offset.z;
    header->max_x = bounds.max.x; header->min_x = bounds.min.x;
    header->max_y = bounds.max.y; header->min_y = bounds.min.y;
    header->max_z = bounds.max.z; header->min_z = bounds.min.z;
    header->number_of_point_records = (uint32_t)std::min((size_t)std::numeric_limits<uint32_t>::max(), points.size());
    header->extended_number_of_point_records = (uint64_t)points.size();
    if (is14) header->global_encoding = (laszip_U16)(header->global_encoding | 0x10u);
    if (is14 && laszip_add_vlr(writer, "LASF_Projection", 2112, (laszip_U16)wktData.size(),
                               "OGC Coordinate System WKT", &wktData[0]) != 0)
    {
        laszip_destroy(writer);
        throw PclError("Cannot add LAS WKT coordinate system record");
    }
    if (!is14 && !geotiffData.empty() &&
        laszip_add_vlr(writer, "LASF_Projection", 34735, (laszip_U16)geotiffData.size(),
                       "GeoTIFF", &geotiffData[0]) != 0)
    {
        laszip_destroy(writer);
        throw PclError("Cannot add LAS GeoTIFF coordinate system record");
    }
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

    bool legacyClassificationSource = false;
    if (document.kind == FileKind::Las || document.kind == FileKind::Laz)
    {
        std::map<std::string, std::string>::const_iterator versionItr = document.metadata.find("Version");
        if (versionItr == document.metadata.end() || versionItr->second != "1.0")
        {
            for (size_t i = 0; i < document.scans.size(); ++i)
            {
                std::map<std::string, std::string>::const_iterator fmt =
                    document.scans[i]->properties.find("PointDataFormat");
                long long code = 0;
                if (fmt != document.scans[i]->properties.end() &&
                    parseInteger(fmt->second, code) && code < 6)
                {
                    legacyClassificationSource = true;
                    break;
                }
            }
        }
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
        uint8_t flags = point.hasClassificationFlags ? point.classificationFlags : 0;
        Color color = colorOrWhite(point);
        output->rgb[0] = (uint16_t)((int)color.r * 257);
        output->rgb[1] = (uint16_t)((int)color.g * 257);
        output->rgb[2] = (uint16_t)((int)color.b * 257);
        if (options.pointFormat == 2)
        {
            if (classification > 31)
            {
                laszip_close_writer(writer); laszip_destroy(writer);
                throw PclError("Classification does not fit LAS 1.2 (0-31); use LAS 1.4 point format 6, 7 or 8");
            }
            if ((flags & 0x08) != 0)
            {
                laszip_close_writer(writer); laszip_destroy(writer);
                throw PclError("The Overlap classification flag does not fit LAS 1.2; use LAS 1.4");
            }
            output->classification = (uint8_t)(classification & 0x1F);
            output->synthetic_flag = (flags & 0x01) ? 1 : 0;
            output->keypoint_flag = (flags & 0x02) ? 1 : 0;
            output->withheld_flag = (flags & 0x04) ? 1 : 0;
        }
        else
        {
            if (legacyClassificationSource && (classification == 8 || classification == 12))
            {
                flags |= (classification == 8) ? 0x02 : 0x08;
                classification = 0;
            }
            output->extended_classification = classification;
            output->extended_classification_flags = (uint8_t)(flags & 0x0F);
            output->synthetic_flag = (flags & 0x01) ? 1 : 0;
            output->keypoint_flag = (flags & 0x02) ? 1 : 0;
            output->withheld_flag = (flags & 0x04) ? 1 : 0;
            output->extended_return_number = 1;
            output->extended_number_of_returns = 1;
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
                 const ExportOptions& options, size_t& skippedPoints)
{
    std::vector<Point> points;
    document.readAllPoints(points, options.readOptions);
    std::vector<Point> valid;
    skippedPoints = 0;
    for (size_t i = 0; i < points.size(); ++i)
    {
        if (finite(points[i].position)) valid.push_back(points[i]);
        else ++skippedPoints;
    }
    if (options.ptsSignedIntensity)
    {
        for (size_t i = 0; i < valid.size(); ++i)
        {
            const Point& point = valid[i];
            if (!point.hasIntensity) continue;
            float value = point.intensity;
            if (!finite((double)value) || value < -2048.0f || value > 2047.0f ||
                value != std::floor(value))
                throw PclError("Preserving signed PTS intensity requires integers in -2048..2047");
        }
    }
    std::ofstream out(path.c_str(), std::ios::out | std::ios::trunc);
    if (!out) throw PclError("Cannot write point cloud file: " + path);
    out << valid.size() << '\n';
    for (size_t i = 0; i < valid.size(); ++i)
    {
        const Point& point = valid[i];
        Color color = colorOrWhite(point);
        int intensity = 2047;
        if (options.ptsSignedIntensity)
        {
            if (point.hasIntensity) intensity = (int)point.intensity;
        }
        else intensity = (int)roundToEven((double)intensity01(point) * 2047.0);
        out << std::fixed << std::setprecision(4) << point.position.x << ' ' << point.position.y << ' '
            << point.position.z << ' ' << intensity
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

    const char* kindNames[] = { "Unknown", "Las", "Pcd", "Ply", "Pts", "Xyz", "Laz", "Copc",
        "RecapScan", "RecapProject", "LeicaLgs", "LeicaLgsx", "LeicaPtg", "FaroFls", "PinPoint",
        "EdgeWise", "Sbf", "CcBin", "E57", "Ptx", "CopcStream" };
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
    const bool doublePrecision = options.pcdDoublePrecision;
    const bool includeAlpha = options.pcdIncludeAlpha;

    std::string format = lowerCase(options.pcdFormat);
    if (format.empty()) format = "binary";
    if (format != "ascii" && format != "binary")
        throw PclError("Unsupported PCD export format: " + options.pcdFormat);

    std::string vectorSizeText = doublePrecision ? "8" : "4";
    std::vector<std::string> fields, sizes, types, counts;
    appendPcdField(fields, sizes, types, counts, "x", vectorSizeText.c_str(), "F");
    appendPcdField(fields, sizes, types, counts, "y", vectorSizeText.c_str(), "F");
    appendPcdField(fields, sizes, types, counts, "z", vectorSizeText.c_str(), "F");
    if (normals)
    {
        appendPcdField(fields, sizes, types, counts, "normal_x", vectorSizeText.c_str(), "F");
        appendPcdField(fields, sizes, types, counts, "normal_y", vectorSizeText.c_str(), "F");
        appendPcdField(fields, sizes, types, counts, "normal_z", vectorSizeText.c_str(), "F");
    }
    if (colors) appendPcdField(fields, sizes, types, counts, includeAlpha ? "rgba" : "rgb", "4", "U");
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
            if (doublePrecision)
                line << std::setprecision(17) << point.position.x << ' ' << point.position.y << ' '
                     << point.position.z;
            else
                line << std::setprecision(9) << (float)point.position.x << ' ' << (float)point.position.y << ' '
                     << (float)point.position.z;
            if (normals)
            {
                Vec3 normal = point.hasNormal ? point.normal : Vec3(0.0, 0.0, 1.0);
                if (doublePrecision)
                    line << ' ' << normal.x << ' ' << normal.y << ' ' << normal.z;
                else
                    line << ' ' << (float)normal.x << ' ' << (float)normal.y << ' ' << (float)normal.z;
            }
            if (colors)
            {
                Color color = colorOrWhite(point);
                uint32_t packed = (includeAlpha ? ((uint32_t)color.a << 24) : 0u) |
                                  ((uint32_t)color.r << 16) | ((uint32_t)color.g << 8) | (uint32_t)color.b;
                line << ' ' << packed;
            }
            if (intensity) line << ' ' << (point.hasIntensity ? point.intensity : 0.0f);
            line << '\n';
            std::string text = line.str();
            appendBytes(data, text.data(), text.size());
            continue;
        }

        if (doublePrecision)
        {
            binary.f64(point.position.x);
            binary.f64(point.position.y);
            binary.f64(point.position.z);
        }
        else
        {
            binary.f32((float)point.position.x);
            binary.f32((float)point.position.y);
            binary.f32((float)point.position.z);
        }
        if (normals)
        {
            Vec3 normal = point.hasNormal ? point.normal : Vec3(0.0, 0.0, 1.0);
            if (doublePrecision)
            {
                binary.f64(normal.x); binary.f64(normal.y); binary.f64(normal.z);
            }
            else
            {
                binary.f32((float)normal.x); binary.f32((float)normal.y); binary.f32((float)normal.z);
            }
        }
        if (colors)
        {
            Color color = colorOrWhite(point);
            binary.u32((includeAlpha ? ((uint32_t)color.a << 24) : 0u) |
                       ((uint32_t)color.r << 16) | ((uint32_t)color.g << 8) | (uint32_t)color.b);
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

namespace
{
const size_t E57X_PAGE_SIZE = 1024;
const size_t E57X_PAYLOAD_SIZE = 1020;
const size_t E57X_HEADER_SIZE = 48;
const size_t E57X_SECTION_HEADER_SIZE = 32;
const size_t E57X_INDEX_SIZE = 32;
const size_t E57X_PACKET_POINTS = 1024;

uint32_t e57Crc32c(const unsigned char* data, size_t length)
{
    static uint32_t table[256];
    static bool initialized = false;
    if (!initialized)
    {
        for (uint32_t i = 0; i < 256; ++i)
        {
            uint32_t entry = i;
            for (int bit = 0; bit < 8; ++bit)
                entry = (entry & 1u) ? ((entry >> 1) ^ 0x82f63b78u) : (entry >> 1);
            table[i] = entry;
        }
        initialized = true;
    }
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < length; ++i) crc = (crc >> 8) ^ table[(crc ^ data[i]) & 0xff];
    return ~crc;
}

uint64_t e57PhysicalOffset(uint64_t logical)
{
    return (logical / E57X_PAYLOAD_SIZE) * E57X_PAGE_SIZE + logical % E57X_PAYLOAD_SIZE;
}

uint64_t e57PhysicalLength(uint64_t logicalLength)
{
    return ((logicalLength + E57X_PAYLOAD_SIZE - 1) / E57X_PAYLOAD_SIZE) * E57X_PAGE_SIZE;
}

class E57PageWriter
{
public:
    E57PageWriter() : _used(0) { std::memset(_page, 0, sizeof(_page)); }
    std::vector<unsigned char> bytes;

    void write(const unsigned char* data, size_t length)
    {
        while (length > 0)
        {
            size_t count = std::min(length, E57X_PAYLOAD_SIZE - _used);
            std::memcpy(_page + _used, data, count);
            _used += count;
            data += count;
            length -= count;
            if (_used == E57X_PAYLOAD_SIZE) flush();
        }
    }
    void finish()
    {
        if (_used == 0) return;
        std::memset(_page + _used, 0, E57X_PAYLOAD_SIZE - _used);
        flush();
    }
private:
    unsigned char _page[E57X_PAGE_SIZE];
    size_t _used;
    void flush()
    {
        uint32_t crc = e57Crc32c(_page, E57X_PAYLOAD_SIZE);
        _page[E57X_PAYLOAD_SIZE + 0] = (unsigned char)((crc >> 24) & 0xff);
        _page[E57X_PAYLOAD_SIZE + 1] = (unsigned char)((crc >> 16) & 0xff);
        _page[E57X_PAYLOAD_SIZE + 2] = (unsigned char)((crc >> 8) & 0xff);
        _page[E57X_PAYLOAD_SIZE + 3] = (unsigned char)(crc & 0xff);
        bytes.insert(bytes.end(), _page, _page + E57X_PAGE_SIZE);
        std::memset(_page, 0, sizeof(_page));
        _used = 0;
    }
};

void e57PutU16(unsigned char* p, uint16_t v)
{
    p[0] = (unsigned char)(v & 0xff); p[1] = (unsigned char)((v >> 8) & 0xff);
}
void e57PutU32(unsigned char* p, uint32_t v)
{
    for (int i = 0; i < 4; ++i) p[i] = (unsigned char)((v >> (i * 8)) & 0xff);
}
void e57PutU64(unsigned char* p, uint64_t v)
{
    for (int i = 0; i < 8; ++i) p[i] = (unsigned char)((v >> (i * 8)) & 0xff);
}
void e57PutF32(unsigned char* p, float v)
{
    uint32_t bits = 0; std::memcpy(&bits, &v, sizeof(bits)); e57PutU32(p, bits);
}
void e57PutF64(unsigned char* p, double v)
{
    uint64_t bits = 0; std::memcpy(&bits, &v, sizeof(bits)); e57PutU64(p, bits);
}

std::string e57Escape(const std::string& value)
{
    std::string result;
    result.reserve(value.size());
    for (size_t i = 0; i < value.size(); ++i)
    {
        unsigned char ch = (unsigned char)value[i];
        if (ch == '&') result += "&amp;";
        else if (ch == '<') result += "&lt;";
        else if (ch == '>') result += "&gt;";
        else if (ch == '"') result += "&quot;";
        else if (ch == '\'') result += "&apos;";
        else if (ch < 32 && ch != '\t' && ch != '\n' && ch != '\r') result += ' ';
        else result.push_back((char)ch);
    }
    return result;
}

std::string e57FloatText(double value)
{
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(17) << value;
    return stream.str();
}

std::string e57Guid(const std::string& seed, unsigned int index)
{
    uint64_t h1 = 1469598103934665603ull, h2 = 1099511628211ull;
    for (size_t i = 0; i < seed.size(); ++i)
    {
        h1 ^= (unsigned char)seed[i]; h1 *= 1099511628211ull;
        h2 ^= (unsigned char)seed[i] + (uint64_t)i; h2 *= 1469598103934665603ull;
    }
    h1 ^= index; h1 *= 1099511628211ull; h2 ^= index * 0x9e3779b97f4a7c15ull;
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "{%08X-%04X-%04X-%04X-%012I64X}",
                  (unsigned int)(h1 & 0xffffffffu), (unsigned int)((h1 >> 32) & 0xffffu),
                  (unsigned int)((h1 >> 48) & 0x0fffu) | 0x4000u,
                  (unsigned int)(h2 & 0x3fffu) | 0x8000u,
                  (unsigned long long)((h2 >> 14) & 0xffffffffffffull));
    return buffer;
}

struct E57ExportScan
{
    std::string name, guid;
    std::vector<Point> points;
    bool color, intensity, missingColor, missingIntensity, byteIntensity;
    double intensityMin, intensityMax;
    Bounds bounds;
    uint64_t logicalOffset, sectionLength;
    E57ExportScan() : color(false), intensity(false), missingColor(false),
                      missingIntensity(false), byteIntensity(false), intensityMin(0.0),
                      intensityMax(0.0), logicalOffset(0), sectionLength(0) {}
    int validityStreams() const
    {
        return (color && missingColor ? 1 : 0) + (intensity && missingIntensity ? 1 : 0);
    }
    int streamCount() const
    {
        return 3 + (color ? 3 : 0) + (intensity ? 1 : 0) + validityStreams();
    }
    int intensityBytes() const { return byteIntensity ? 1 : 4; }
    double intensityScale() const
    {
        return intensityMin == intensityMax ? 1.0 : (intensityMax - intensityMin) / 255.0;
    }
    int packetSize(int n) const
    {
        if (n == 0) return 8;
        int size = 6 + 2 * streamCount() + n * (24 + (color ? 3 : 0) + (intensity ? intensityBytes() : 0)) +
                   ((n + 7) / 8) * validityStreams();
        return (size + 3) & ~3;
    }
};

bool e57ValidIntensity(const Point& point)
{
    return point.hasIntensity && finite((double)point.intensity);
}
}

size_t exportE57(const Document& document, const std::string& path,
                 const ExportOptions& options, size_t& skippedPoints)
{
    skippedPoints = 0;
    std::vector<E57ExportScan> scans;
    long long remaining = options.readOptions.maxPoints;
    for (size_t s = 0; s < document.scans.size(); ++s)
    {
        if (remaining == 0) break;
        ReadOptions local(options.readOptions);
        if (remaining > 0) local.maxPoints = remaining;
        size_t skippedBefore = skippedPoints;
        Document single;
        single.kind = document.kind;
        single.filePath = document.filePath;
        single.scans.push_back(document.scans[s]);
        std::vector<Point> raw;
        single.readAllPoints(raw, local);
        E57ExportScan scan;
        scan.name = document.scans[s]->name.empty() ? ("Scan " + std::to_string((long long)s)) :
                    document.scans[s]->name;
        scan.guid = e57Guid(scan.name + ":" + std::to_string((long long)s), (unsigned int)s);
        scan.byteIntensity = options.e57ByteIntensity;
        bool anyColor = false, missingColor = false, anyIntensity = false, missingIntensity = false;
        bool hasIntensityRange = false;
        for (size_t i = 0; i < raw.size(); ++i)
        {
            const Point& point = raw[i];
            if (!finite(point.position))
            {
                ++skippedPoints;
                continue;
            }
            if (point.hasColor) anyColor = true; else missingColor = true;
            if (e57ValidIntensity(point))
            {
                anyIntensity = true;
                if (!hasIntensityRange)
                {
                    scan.intensityMin = scan.intensityMax = point.intensity;
                    hasIntensityRange = true;
                }
                else
                {
                    scan.intensityMin = std::min(scan.intensityMin, (double)point.intensity);
                    scan.intensityMax = std::max(scan.intensityMax, (double)point.intensity);
                }
            }
            else missingIntensity = true;
            scan.bounds.expand(point.position);
            scan.points.push_back(point);
        }
        scan.color = anyColor;
        scan.missingColor = anyColor && missingColor;
        scan.intensity = anyIntensity;
        scan.missingIntensity = anyIntensity && missingIntensity;
        scans.push_back(scan);
        if (remaining > 0)
        {
            long long seen = (long long)raw.size() + (long long)(skippedPoints - skippedBefore);
            remaining -= seen;
            if (remaining < 0) remaining = 0;
        }
    }

    uint64_t offset = E57X_HEADER_SIZE;
    for (size_t i = 0; i < scans.size(); ++i)
    {
        E57ExportScan& scan = scans[i];
        long long count = (long long)scan.points.size();
        long long fullPackets = count / (long long)E57X_PACKET_POINTS;
        long long remainder = count % (long long)E57X_PACKET_POINTS;
        uint64_t dataBytes = (uint64_t)fullPackets * (uint64_t)scan.packetSize((int)E57X_PACKET_POINTS);
        if (count == 0 || remainder != 0) dataBytes += (uint64_t)scan.packetSize((int)remainder);
        scan.logicalOffset = offset;
        scan.sectionLength = E57X_SECTION_HEADER_SIZE + dataBytes + E57X_INDEX_SIZE;
        offset += scan.sectionLength;
    }
    uint64_t xmlLogicalOffset = offset;

    std::ostringstream xml;
    xml.imbue(std::locale::classic());
    xml << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    xml << "<e57Root type=\"Structure\" xmlns=\"http://www.astm.org/COMMIT/E57/2010-e57-v1.0\">\n";
    xml << "  <formatName type=\"String\">ASTM E57 3D Imaging Data File</formatName>\n";
    xml << "  <guid type=\"String\">" << e57Guid(stemName(path), 0) << "</guid>\n";
    xml << "  <versionMajor type=\"Integer\">1</versionMajor>\n";
    xml << "  <versionMinor type=\"Integer\">0</versionMinor>\n";
    xml << "  <e57LibraryVersion type=\"String\">osgVerse osgdb_points</e57LibraryVersion>\n";
    if (!document.coordinateSystem.empty())
        xml << "  <coordinateMetadata type=\"String\">" << e57Escape(document.coordinateSystem)
            << "</coordinateMetadata>\n";
    xml << "  <data3D type=\"Vector\" allowHeterogeneousChildren=\"1\">\n";
    for (size_t i = 0; i < scans.size(); ++i)
    {
        const E57ExportScan& scan = scans[i];
        xml << "    <vectorChild type=\"Structure\">\n";
        xml << "      <guid type=\"String\">" << scan.guid << "</guid>\n";
        xml << "      <name type=\"String\">" << e57Escape(scan.name) << "</name>\n";
        if (!scan.bounds.empty())
        {
            xml << "      <cartesianBounds type=\"Structure\">\n";
            xml << "        <xMinimum type=\"Float\" precision=\"double\">" << e57FloatText(scan.bounds.min.x) << "</xMinimum>\n";
            xml << "        <xMaximum type=\"Float\" precision=\"double\">" << e57FloatText(scan.bounds.max.x) << "</xMaximum>\n";
            xml << "        <yMinimum type=\"Float\" precision=\"double\">" << e57FloatText(scan.bounds.min.y) << "</yMinimum>\n";
            xml << "        <yMaximum type=\"Float\" precision=\"double\">" << e57FloatText(scan.bounds.max.y) << "</yMaximum>\n";
            xml << "        <zMinimum type=\"Float\" precision=\"double\">" << e57FloatText(scan.bounds.min.z) << "</zMinimum>\n";
            xml << "        <zMaximum type=\"Float\" precision=\"double\">" << e57FloatText(scan.bounds.max.z) << "</zMaximum>\n";
            xml << "      </cartesianBounds>\n";
        }
        if (scan.color)
        {
            xml << "      <colorLimits type=\"Structure\">\n";
            xml << "        <colorRedMinimum type=\"Integer\">0</colorRedMinimum>\n";
            xml << "        <colorRedMaximum type=\"Integer\">255</colorRedMaximum>\n";
            xml << "        <colorGreenMinimum type=\"Integer\">0</colorGreenMinimum>\n";
            xml << "        <colorGreenMaximum type=\"Integer\">255</colorGreenMaximum>\n";
            xml << "        <colorBlueMinimum type=\"Integer\">0</colorBlueMinimum>\n";
            xml << "        <colorBlueMaximum type=\"Integer\">255</colorBlueMaximum>\n";
            xml << "      </colorLimits>\n";
        }
        if (scan.intensity)
        {
            xml << "      <intensityLimits type=\"Structure\">\n";
            xml << "        <intensityMinimum type=\"Float\" precision=\"double\">" << e57FloatText(scan.intensityMin) << "</intensityMinimum>\n";
            xml << "        <intensityMaximum type=\"Float\" precision=\"double\">" << e57FloatText(scan.intensityMax) << "</intensityMaximum>\n";
            xml << "      </intensityLimits>\n";
        }
        xml << "      <points type=\"CompressedVector\" fileOffset=\"" << e57PhysicalOffset(scan.logicalOffset)
            << "\" recordCount=\"" << scan.points.size() << "\">\n";
        xml << "        <prototype type=\"Structure\">\n";
        xml << "          <cartesianX type=\"Float\" precision=\"double\">0</cartesianX>\n";
        xml << "          <cartesianY type=\"Float\" precision=\"double\">0</cartesianY>\n";
        xml << "          <cartesianZ type=\"Float\" precision=\"double\">0</cartesianZ>\n";
        if (scan.color)
        {
            xml << "          <colorRed type=\"Integer\" minimum=\"0\" maximum=\"255\">0</colorRed>\n";
            xml << "          <colorGreen type=\"Integer\" minimum=\"0\" maximum=\"255\">0</colorGreen>\n";
            xml << "          <colorBlue type=\"Integer\" minimum=\"0\" maximum=\"255\">0</colorBlue>\n";
            if (scan.missingColor)
                xml << "          <isColorInvalid type=\"Integer\" minimum=\"0\" maximum=\"1\">0</isColorInvalid>\n";
        }
        if (scan.intensity)
        {
            if (scan.byteIntensity)
                xml << "          <intensity type=\"ScaledInteger\" minimum=\"0\" maximum=\"255\" scale=\""
                    << e57FloatText(scan.intensityScale()) << "\" offset=\""
                    << e57FloatText(scan.intensityMin) << "\">0</intensity>\n";
            else
                xml << "          <intensity type=\"Float\" precision=\"single\">0</intensity>\n";
            if (scan.missingIntensity)
                xml << "          <isIntensityInvalid type=\"Integer\" minimum=\"0\" maximum=\"1\">0</isIntensityInvalid>\n";
        }
        xml << "        </prototype>\n";
        xml << "        <codecs type=\"Vector\" allowHeterogeneousChildren=\"1\"/>\n";
        xml << "      </points>\n";
        xml << "    </vectorChild>\n";
    }
    xml << "  </data3D>\n";
    xml << "  <images2D type=\"Vector\" allowHeterogeneousChildren=\"1\"/>\n";
    xml << "</e57Root>\n";
    std::string xmlText = xml.str();
    std::vector<unsigned char> xmlBytes(xmlText.begin(), xmlText.end());
    uint64_t totalLogical = xmlLogicalOffset + (uint64_t)xmlBytes.size();
    uint64_t physicalFileLength = e57PhysicalLength(totalLogical);

    unsigned char header[E57X_HEADER_SIZE];
    std::memset(header, 0, sizeof(header));
    std::memcpy(header, "ASTM-E57", 8);
    e57PutU32(header + 8, 1);
    e57PutU32(header + 12, 0);
    e57PutU64(header + 16, physicalFileLength);
    e57PutU64(header + 24, e57PhysicalOffset(xmlLogicalOffset));
    e57PutU64(header + 32, (uint64_t)xmlBytes.size());
    e57PutU64(header + 40, (uint64_t)E57X_PAGE_SIZE);

    E57PageWriter pages;
    pages.write(header, sizeof(header));
    for (size_t s = 0; s < scans.size(); ++s)
    {
        const E57ExportScan& scan = scans[s];
        uint64_t dataPhysical = e57PhysicalOffset(scan.logicalOffset + E57X_SECTION_HEADER_SIZE);
        uint64_t indexPhysical = e57PhysicalOffset(scan.logicalOffset + scan.sectionLength - E57X_INDEX_SIZE);
        unsigned char section[E57X_SECTION_HEADER_SIZE];
        std::memset(section, 0, sizeof(section));
        section[0] = 1;
        e57PutU64(section + 8, scan.sectionLength);
        e57PutU64(section + 16, dataPhysical);
        e57PutU64(section + 24, indexPhysical);
        pages.write(section, sizeof(section));

        const int streamCount = scan.streamCount();
        const int colorBytes = scan.color ? 3 : 0;
        const int intensityBytes = scan.intensity ? scan.intensityBytes() : 0;
        size_t position = 0;
        while (position < scan.points.size() || (scan.points.empty() && position == 0))
        {
            size_t n = std::min(scan.points.size() - position, E57X_PACKET_POINTS);
            int packetSize = scan.packetSize((int)n);
            std::vector<unsigned char> packet((size_t)packetSize, 0);
            packet[0] = 1;
            e57PutU16(&packet[2], (uint16_t)(packetSize - 1));
            if (n == 0)
            {
                pages.write(&packet[0], packet.size());
                break;
            }
            e57PutU16(&packet[4], (uint16_t)streamCount);
            int table = 6;
            int pos = 6 + 2 * streamCount;
            for (int dim = 0; dim < 3; ++dim)
            {
                e57PutU16(&packet[table], (uint16_t)(n * 8));
                table += 2;
                for (size_t i = 0; i < n; ++i)
                {
                    const Point& point = scan.points[position + i];
                    double value = dim == 0 ? point.position.x : (dim == 1 ? point.position.y : point.position.z);
                    e57PutF64(&packet[pos], value);
                    pos += 8;
                }
            }
            if (scan.color)
            {
                for (int channel = 0; channel < 3; ++channel)
                {
                    e57PutU16(&packet[table], (uint16_t)n);
                    table += 2;
                    for (size_t i = 0; i < n; ++i)
                    {
                        const Point& point = scan.points[position + i];
                        Color color = point.hasColor ? point.color : Color(255, 255, 255);
                        packet[pos++] = channel == 0 ? color.r : (channel == 1 ? color.g : color.b);
                    }
                }
                if (scan.missingColor)
                {
                    int bytes = (int)((n + 7) / 8);
                    e57PutU16(&packet[table], (uint16_t)bytes);
                    table += 2;
                    for (size_t i = 0; i < n; ++i)
                        if (!scan.points[position + i].hasColor)
                            packet[pos + i / 8] |= (unsigned char)(1u << (i % 8));
                    pos += bytes;
                }
            }
            if (scan.intensity)
            {
                e57PutU16(&packet[table], (uint16_t)(n * intensityBytes));
                table += 2;
                double scale = scan.intensityScale();
                for (size_t i = 0; i < n; ++i)
                {
                    const Point& point = scan.points[position + i];
                    bool valid = e57ValidIntensity(point);
                    if (scan.byteIntensity)
                    {
                        unsigned char value = 0;
                        if (valid)
                        {
                            double scaled = roundToEven(((double)point.intensity - scan.intensityMin) / scale);
                            if (scaled < 0.0) scaled = 0.0;
                            if (scaled > 255.0) scaled = 255.0;
                            value = (unsigned char)scaled;
                        }
                        packet[pos++] = value;
                    }
                    else
                    {
                        e57PutF32(&packet[pos], valid ? point.intensity : 0.0f);
                        pos += 4;
                    }
                }
                if (scan.missingIntensity)
                {
                    int bytes = (int)((n + 7) / 8);
                    e57PutU16(&packet[table], (uint16_t)bytes);
                    table += 2;
                    for (size_t i = 0; i < n; ++i)
                        if (!e57ValidIntensity(scan.points[position + i]))
                            packet[pos + i / 8] |= (unsigned char)(1u << (i % 8));
                    pos += bytes;
                }
            }
            pages.write(&packet[0], packet.size());
            position += n;
            if (scan.points.empty()) break;
        }

        unsigned char indexPacket[E57X_INDEX_SIZE];
        std::memset(indexPacket, 0, sizeof(indexPacket));
        e57PutU16(indexPacket + 2, (uint16_t)(E57X_INDEX_SIZE - 1));
        e57PutU16(indexPacket + 4, 1);
        e57PutU64(indexPacket + 24, dataPhysical);
        pages.write(indexPacket, sizeof(indexPacket));
    }
    pages.write(&xmlBytes[0], xmlBytes.size());
    pages.finish();
    writeAllBytes(path, pages.bytes);
    size_t totalWritten = 0;
    for (size_t i = 0; i < scans.size(); ++i) totalWritten += scans[i].points.size();
    return totalWritten;
}

}
