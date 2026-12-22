#ifndef VERSE_PLUGIN_POINTS_TYPES_H
#define VERSE_PLUGIN_POINTS_TYPES_H

#include <cmath>
#include <cstdint>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace pclio
{
enum class FileKind
{
    Unknown,
    Las,
    Pcd,
    Ply,
    Pts,
    Xyz,
    Laz,
    Copc,
    RecapScan,
    RecapProject,
    LeicaLgs,
    LeicaLgsx,
    LeicaPtg,
    FaroFls,
    PinPoint,
    EdgeWise,
    Sbf,
    CcBin,
    E57,
    Ptx,
    CopcStream
};

class PclError : public std::runtime_error
{
public:
    explicit PclError(const std::string& message) : std::runtime_error(message) {}
};

struct Vec3
{
    double x, y, z;
    Vec3() : x(0.0), y(0.0), z(0.0) {}
    Vec3(double vx, double vy, double vz) : x(vx), y(vy), z(vz) {}
    bool isZero() const { return x == 0.0 && y == 0.0 && z == 0.0; }
    Vec3 operator+(const Vec3& v) const { return Vec3(x + v.x, y + v.y, z + v.z); }
    Vec3 operator-(const Vec3& v) const { return Vec3(x - v.x, y - v.y, z - v.z); }
    Vec3 operator*(double s) const { return Vec3(x * s, y * s, z * s); }
    Vec3 operator/(double s) const { return Vec3(x / s, y / s, z / s); }
};

struct Color
{
    uint8_t r, g, b, a;
    Color() : r(0), g(0), b(0), a(255) {}
    Color(uint8_t vr, uint8_t vg, uint8_t vb, uint8_t va = 255) : r(vr), g(vg), b(vb), a(va) {}
};

struct Bounds
{
    Vec3 min, max;
    Bounds() : min(std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity(),
                   std::numeric_limits<double>::infinity()),
               max(-std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(),
                   -std::numeric_limits<double>::infinity()) {}
    Bounds(const Vec3& vmin, const Vec3& vmax) : min(vmin), max(vmax) {}
    bool empty() const { return min.x > max.x || min.y > max.y || min.z > max.z; }
    bool contains(const Vec3& p) const
    {
        return p.x >= min.x && p.x <= max.x && p.y >= min.y && p.y <= max.y &&
               p.z >= min.z && p.z <= max.z;
    }
    bool intersects(const Bounds& other) const
    {
        if (empty() || other.empty()) return false;
        return min.x <= other.max.x && max.x >= other.min.x &&
               min.y <= other.max.y && max.y >= other.min.y &&
               min.z <= other.max.z && max.z >= other.min.z;
    }
    void expand(const Vec3& p)
    {
        if (empty()) { min = p; max = p; return; }
        if (p.x < min.x) min.x = p.x; if (p.x > max.x) max.x = p.x;
        if (p.y < min.y) min.y = p.y; if (p.y > max.y) max.y = p.y;
        if (p.z < min.z) min.z = p.z; if (p.z > max.z) max.z = p.z;
    }
    void merge(const Bounds& other)
    {
        if (other.empty()) return;
        if (empty()) { *this = other; return; }
        expand(other.min); expand(other.max);
    }
};

struct Point
{
    Vec3 position;
    Color color;
    Vec3 normal;
    float intensity;
    uint8_t classification, classificationFlags;
    bool hasColor, hasNormal, hasIntensity, hasClassification, hasClassificationFlags;
    bool hasGridIndex, hasReturnInfo, hasTimeStamp, hasRange;
    int64_t rowIndex, columnIndex;
    int32_t returnIndex, returnCount;
    double timeStamp, range;
    uint64_t index;
    Point() : intensity(0.0f), classification(0), classificationFlags(0), hasColor(false),
              hasNormal(false), hasIntensity(false), hasClassification(false),
              hasClassificationFlags(false), hasGridIndex(false), hasReturnInfo(false),
              hasTimeStamp(false), hasRange(false), rowIndex(0), columnIndex(0),
              returnIndex(0), returnCount(0), timeStamp(0.0), range(0.0), index(0) {}
};

struct Transform
{
    Vec3 translation, rotation, scale;
    double matrix[16];
    double uniformScaleDivisor;
    bool hasMatrix;
    Transform() : scale(1.0, 1.0, 1.0), uniformScaleDivisor(1.0), hasMatrix(false)
    {
        for (int i = 0; i < 16; ++i) matrix[i] = (i % 5 == 0) ? 1.0 : 0.0;
    }
    bool isIdentity() const
    {
        if (uniformScaleDivisor != 1.0) return false;
        if (hasMatrix)
        {
            for (int i = 0; i < 16; ++i)
                if (matrix[i] != (i % 5 == 0 ? 1.0 : 0.0)) return false;
            return translation.isZero() && rotation.isZero();
        }
        return translation.isZero() && rotation.isZero() && scale.x == 1.0 &&
               scale.y == 1.0 && scale.z == 1.0;
    }
    Vec3 apply(const Vec3& v) const
    {
        if (hasMatrix)
        {
            const double* m = matrix;
            double x = v.x*m[0] + v.y*m[1] + v.z*m[2] + m[3];
            double y = v.x*m[4] + v.y*m[5] + v.z*m[6] + m[7];
            double z = v.x*m[8] + v.y*m[9] + v.z*m[10] + m[11];
            if (uniformScaleDivisor != 1.0)
                return Vec3(x, y, z) / uniformScaleDivisor + translation;
            return Vec3(x, y, z);
        }
        if (uniformScaleDivisor != 1.0) return v / uniformScaleDivisor + translation;
        return Vec3(v.x*scale.x + translation.x, v.y*scale.y + translation.y,
                    v.z*scale.z + translation.z);
    }
    Vec3 applyVector(const Vec3& v) const
    {
        double sign = uniformScaleDivisor < 0.0 ? -1.0 : 1.0;
        if (hasMatrix)
        {
            const double* m = matrix;
            Vec3 result(v.x*m[0] + v.y*m[1] + v.z*m[2],
                        v.x*m[4] + v.y*m[5] + v.z*m[6],
                        v.x*m[8] + v.y*m[9] + v.z*m[10]);
            double length = std::sqrt(result.x*result.x + result.y*result.y + result.z*result.z);
            return length > 0.0 ? result * (sign / length) : v;
        }
        Vec3 result(v.x*scale.x, v.y*scale.y, v.z*scale.z);
        double length = std::sqrt(result.x*result.x + result.y*result.y + result.z*result.z);
        return length > 0.0 ? result * (sign / length) : v;
    }
};

struct ReadOptions
{
    long long maxPoints;
    unsigned int subsampleStep;
    bool applyTransform, strict, excludeFilteredPoints;
    bool hasBounds, hasClassification, hasBlocks;
    Bounds boundsFilter;
    uint8_t classificationFilter;
    long long blockStart, blockCount;
    int maxDegreeOfParallelism;
    std::string textColumns, textDelimiter, textCommentPrefix;
    double textCoordinateScale;
    double edgeWiseCoordinateScale, maxCoordinateMagnitude, panoramaRadius;
    ReadOptions() : maxPoints(-1), subsampleStep(1), applyTransform(true), strict(false),
                    excludeFilteredPoints(false), hasBounds(false), hasClassification(false),
                    hasBlocks(false), classificationFilter(0), blockStart(0), blockCount(-1),
                    maxDegreeOfParallelism(1), textCommentPrefix("#"), textCoordinateScale(1.0),
                    edgeWiseCoordinateScale(0.128 / 32768.0), maxCoordinateMagnitude(5000.0),
                    panoramaRadius(1.0) {}
};

struct Scan
{
    std::string id, name;
    long long pointCount;
    Bounds bounds;
    bool hasColors, hasNormals, hasIntensities;
    Transform transform;
    std::map<std::string, std::string> properties;
    Scan() : pointCount(0), hasColors(false), hasNormals(false), hasIntensities(false) {}
    virtual ~Scan() {}
    virtual void readPoints(std::vector<Point>& result, const ReadOptions& options) const = 0;
};
typedef std::shared_ptr<Scan> ScanPtr;

struct CachedScan : public Scan
{
    std::vector<Point> points;
    virtual void readPoints(std::vector<Point>& result, const ReadOptions& options) const
    {
        size_t produced = 0;
        for (size_t i = 0; i < points.size(); ++i)
        {
            if (options.maxPoints >= 0 && produced >= (size_t)options.maxPoints) break;
            if (options.subsampleStep > 1 && i % options.subsampleStep != 0) continue;
            Point point = points[i];
            if (options.applyTransform && !transform.isIdentity())
                point.position = transform.apply(point.position);
            point.index = (uint64_t)produced;
            result.push_back(point);
            ++produced;
        }
    }
};

struct Panorama
{
    std::string id, name;
    std::string projection, imageType, imagePath;
    std::string description, associatedScanId;
    std::string sensorVendor, sensorModel, sensorSerialNumber;
    int width, height;
    Vec3 position;
    double quaternion[4]; // w, x, y, z
    double pixelWidth, pixelHeight, focalLength, principalPointX, principalPointY, radius;
    bool hasPixelWidth, hasPixelHeight, hasFocalLength, hasPrincipalPointX;
    bool hasPrincipalPointY, hasRadius, hasMask;
    std::string maskImageType;
    std::vector<unsigned char> imageData;
    std::vector<unsigned char> maskData;
    Panorama() : width(0), height(0), pixelWidth(0.0), pixelHeight(0.0), focalLength(0.0),
                 principalPointX(0.0), principalPointY(0.0), radius(0.0),
                 hasPixelWidth(false), hasPixelHeight(false), hasFocalLength(false),
                 hasPrincipalPointX(false), hasPrincipalPointY(false), hasRadius(false),
                 hasMask(false)
    {
        quaternion[0] = 1.0;
        quaternion[1] = quaternion[2] = quaternion[3] = 0.0;
    }
};

struct Document
{
    FileKind kind;
    std::string filePath;
    uint64_t fileSize;
    std::vector<ScanPtr> scans;
    std::vector<Panorama> panoramas;
    std::string coordinateSystem;
    std::map<std::string, std::string> metadata;
    std::vector<std::string> warnings;
    Document() : kind(FileKind::Unknown), fileSize(0) {}
    long long totalPointCount() const;
    Bounds overallBounds() const;
    void readAllPoints(std::vector<Point>& result, const ReadOptions& options) const;
    void addWarning(const std::string& text);
};

inline bool finite(double v) { return std::isfinite(v); }
inline bool finite(const Vec3& v) { return finite(v.x) && finite(v.y) && finite(v.z); }

bool fileExists(const std::string& path);
uint64_t fileLength(const std::string& path);
std::string lowerCase(const std::string& value);
std::string trim(const std::string& value);
bool startsWith(const std::string& value, const std::string& prefix);
bool endsWithIgnoreCase(const std::string& value, const std::string& suffix);
std::string stemName(const std::string& path);
std::string asciiZ(const char* data, size_t maxLength);
uint8_t clampByte(double value);
double roundToEven(double value);
bool parseDouble(const std::string& text, double& value);
bool parseFloat(const std::string& text, float& value);
bool parseInteger(const std::string& text, long long& value);
bool parseUnsigned(const std::string& text, unsigned long long& value);

bool readAsciiLine(std::istream& in, std::string& line, size_t maxLength = (1u << 20));
std::vector<std::string> splitWhitespace(const std::string& line);
std::vector<std::string> splitDelimited(const std::string& line, char delimiter);
std::string detectDelimiter(const std::string& line);
uint16_t readU16(const unsigned char* p, bool littleEndian = true);
uint32_t readU32(const unsigned char* p, bool littleEndian = true);
uint64_t readU64(const unsigned char* p, bool littleEndian = true);
int32_t readI32(const unsigned char* p, bool littleEndian = true);
float readF32(const unsigned char* p, bool littleEndian = true);
double readF64(const unsigned char* p, bool littleEndian = true);
}

#endif
