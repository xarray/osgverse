// ReCap .rcs/.rcp reader, ported from PclIO (MIT) src/PclIO/Formats/Recap/RcsScanDocument.cs
// and RcpProjectDocument.cs. Point decoding supports container version 3.2 only; other
// versions still expose their header metadata but fail when points are requested.
// Paths stored in an .rcp manifest are resolved lexically inside the project directory
// (no symlink resolution). This file is C++14/MSVC compatible and uses no C++17 facilities.
// Deviations from the C# reader: a 3.2 scan computes/stores its leaf plan when opened so
// that Scan::pointCount is available without a lazy property, and a project reads the
// 512-byte header of each resolved .rcs when opened to fill the declared channel flags.
// Neither deviation loads point records into memory; points are always streamed on demand.

#include "PclRead.h"
#include "PclSupport.h"

#include <rapidxml/rapidxml.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace pclio
{
namespace
{
const size_t RCS_HEADER_SIZE = 512;
const size_t SECTION_COUNT_OFFSET = 297;
const size_t SECTION_ENTRY_SIZE = 24;
const size_t LEAF_SIZE = 368;
const size_t POINT_SIZE = 16;
const uint64_t AXIS_MASK = (1ULL << 18) - 1ULL;
const double POSITION_SCALE = 0.001;
const int CELL_SIDE = 52;
const int FACE_CELLS = CELL_SIDE * CELL_SIDE;
const double PI_VALUE = 3.14159265358979323846;
const size_t POINT_CHUNK_BYTES = 64u << 10;
const size_t MAX_LEAVES = 500000;

const size_t MAX_MANIFEST_BYTES = 64u << 20;
const int MAX_XML_DEPTH = 64;
const size_t MAX_XML_ELEMENTS = 1000000;
const size_t MAX_SCAN_NODES = 65536;

typedef rapidxml::xml_node<> XmlNode;
typedef rapidxml::xml_attribute<> XmlAttribute;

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

std::string versionText(unsigned int major, unsigned int minor)
{
    std::ostringstream out;
    out << major << "." << minor;
    return out.str();
}

std::string countText(long long value)
{
    std::ostringstream out;
    out << value;
    return out.str();
}

bool sameAscii(const unsigned char* data, const char* text, size_t length)
{
    for (size_t i = 0; i < length; ++i)
        if (data[i] != (unsigned char)text[i]) return false;
    return true;
}

bool containsIgnoreCase(const std::vector<unsigned char>& data, const char* needle)
{
    size_t needleLength = std::strlen(needle);
    if (needleLength == 0 || data.size() < needleLength) return false;
    for (size_t i = 0; i + needleLength <= data.size(); ++i)
    {
        size_t j = 0;
        for (; j < needleLength; ++j)
        {
            int a = std::tolower((unsigned char)data[i + j]);
            int b = std::tolower((unsigned char)needle[j]);
            if (a != b) break;
        }
        if (j == needleLength) return true;
    }
    return false;
}

void readExactly(std::ifstream& in, unsigned char* destination, size_t count,
                 const char* what = "the RCS point data")
{
    if (count == 0) return;
    in.read((char*)destination, (std::streamsize)count);
    if ((size_t)in.gcount() != count) throw PclError(truncated(what));
}

struct RcsHeader
{
    unsigned int major, minor;
    std::string guid, coordinateSystem;
    Vec3 translation, rotation, scale;
    Transform transform;
    Bounds localBounds, octreeBounds;
    long long declaredPointCount;
    bool hasColor, hasNormal, hasIntensity;
    RcsHeader() : major(0), minor(0), declaredPointCount(0),
                  hasColor(false), hasNormal(false), hasIntensity(false) {}
};

void readRcsHeader(const std::string& path, RcsHeader& header)
{
    if (!fileExists(path)) throw PclError("RCS file not found: " + path);
    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
    if (!in) throw PclError("Cannot open point cloud file: " + path);

    unsigned char data[RCS_HEADER_SIZE];
    readExactly(in, data, sizeof(data), "512-byte RCS header");
    if (!sameAscii(data, "ADOCT", 5))
        throw PclError(corrupt("Missing container signature in RCS file."));

    header.major = readU32(data + 8);
    header.minor = readU32(data + 12);

    double tx = readF64(data + 16), ty = readF64(data + 24), tz = readF64(data + 32);
    double rx = readF64(data + 40), ry = readF64(data + 48), rz = readF64(data + 56);
    double sx = readF64(data + 64), sy = readF64(data + 72), sz = readF64(data + 80);
    if (!finite(tx) || !finite(ty) || !finite(tz) || !finite(rx) || !finite(ry) || !finite(rz) ||
        !finite(sx) || !finite(sy) || !finite(sz))
        throw PclError(corrupt("RCS header transform contains non-finite values."));

    header.translation = Vec3(tx, ty, tz);
    header.rotation = Vec3(rx, ry, rz);
    // A zero scale component is treated as "not set" by PclIO.
    header.scale = Vec3(sx == 0.0 ? 1.0 : sx, sy == 0.0 ? 1.0 : sy, sz == 0.0 ? 1.0 : sz);
    header.transform.translation = header.translation;
    header.transform.rotation = header.rotation;
    header.transform.scale = header.scale;

    header.octreeBounds = Bounds(Vec3(readF64(data + 112), readF64(data + 120), readF64(data + 128)),
                                 Vec3(readF64(data + 136), readF64(data + 144), readF64(data + 152)));
    header.localBounds = Bounds(Vec3(readF64(data + 160), readF64(data + 168), readF64(data + 176)),
                                Vec3(readF64(data + 184), readF64(data + 192), readF64(data + 200)));

    uint64_t rawPointCount = readU64(data + 216);
    if (rawPointCount > (uint64_t)std::numeric_limits<long long>::max())
        throw PclError(corrupt("RCS point count is out of range."));
    header.declaredPointCount = (long long)rawPointCount;

    size_t guidBegin = 227, guidEnd = 227 + 38;
    while (guidBegin < guidEnd && data[guidBegin] == 0) ++guidBegin;
    while (guidEnd > guidBegin && data[guidEnd - 1] == 0) --guidEnd;
    header.guid.assign((const char*)data + guidBegin, guidEnd - guidBegin);

    header.coordinateSystem = asciiZ((const char*)data + 0x1b9, 32);
    header.hasColor = data[224] != 0;
    header.hasNormal = data[225] != 0;
    header.hasIntensity = data[226] != 0;
}

struct RcsRange
{
    uint64_t start, end;
    RcsRange() : start(0), end(0) {}
    RcsRange(uint64_t s, uint64_t e) : start(s), end(e) {}
    uint64_t length() const { return end >= start ? end - start : 0; }
};

struct RcsLeaf
{
    uint64_t pointsAt;
    uint32_t count;
    Vec3 corner;
    RcsLeaf() : pointsAt(0), count(0) {}
};

std::map<uint64_t, RcsRange> readRcsSections(std::ifstream& in, uint64_t fileLength)
{
    in.seekg((std::streamoff)SECTION_COUNT_OFFSET, std::ios::beg);
    unsigned char countBytes[4];
    readExactly(in, countBytes, sizeof(countBytes));
    uint32_t sectionCount = readU32(countBytes);
    if (sectionCount == 0 || sectionCount > 64)
        throw PclError(corrupt("RCS section count is out of range."));

    uint64_t tableEnd = SECTION_COUNT_OFFSET + 4 + (uint64_t)sectionCount * SECTION_ENTRY_SIZE;
    if (tableEnd > fileLength) throw PclError(truncated("the RCS section table"));

    std::map<uint64_t, RcsRange> ranges;
    for (uint32_t i = 0; i < sectionCount; ++i)
    {
        unsigned char entry[SECTION_ENTRY_SIZE];
        readExactly(in, entry, sizeof(entry));
        uint64_t type = readU64(entry), start = readU64(entry + 8), size = readU64(entry + 16);
        if (start > fileLength || size > fileLength - start || (size > 0 && start < tableEnd))
            throw PclError(truncated("an RCS section outside the file"));
        if (!ranges.insert(std::make_pair(type, RcsRange(start, start + size))).second)
            throw PclError(corrupt("RCS section type appears twice."));
    }
    return ranges;
}

void planRcsLeaves(const std::string& path, std::vector<RcsLeaf>& leaves, long long& pointCount)
{
    leaves.clear();
    pointCount = 0;
    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
    if (!in) throw PclError("Cannot open point cloud file: " + path);
    in.seekg(0, std::ios::end);
    std::streamoff streamLength = in.tellg();
    if (streamLength < 0) throw PclError("Cannot determine the size of point cloud file: " + path);
    uint64_t fileLength = (uint64_t)streamLength;

    std::map<uint64_t, RcsRange> ranges = readRcsSections(in, fileLength);
    std::map<uint64_t, RcsRange>::const_iterator pointsIt = ranges.find(1);
    std::map<uint64_t, RcsRange>::const_iterator leavesIt = ranges.find(2);
    if (pointsIt == ranges.end() || leavesIt == ranges.end())
        throw PclError(corrupt("RCS needs both a points section and a leaf section."));
    const RcsRange& points = pointsIt->second;
    const RcsRange& leavesRange = leavesIt->second;
    if (points.length() != 0 && points.start < leavesRange.end && leavesRange.start < points.end)
        throw PclError(corrupt("RCS point and leaf sections overlap."));
    if (leavesRange.length() < 8) throw PclError(truncated("the RCS leaf section header"));

    in.seekg((std::streamoff)leavesRange.start, std::ios::beg);
    unsigned char headerBytes[8];
    readExactly(in, headerBytes, sizeof(headerBytes), "the RCS leaf section header");
    uint32_t leafCount = readU32(headerBytes);
    if (leafCount > MAX_LEAVES ||
        leavesRange.length() != 8 + (uint64_t)leafCount * LEAF_SIZE)
        throw PclError(corrupt("RCS leaf count does not match the section size or exceeds the limit."));

    leaves.reserve(leafCount);
    uint64_t cursor = points.start;
    for (uint32_t i = 0; i < leafCount; ++i)
    {
        unsigned char leaf[LEAF_SIZE];
        readExactly(in, leaf, sizeof(leaf));
        uint32_t records = readU32(leaf + 100), blockBytes = readU32(leaf + 104);
        int64_t prefixBytes = (int64_t)blockBytes - (int64_t)records * (int64_t)POINT_SIZE;
        if (prefixBytes < (int64_t)records * 4 || prefixBytes % 4 != 0 ||
            (uint64_t)blockBytes > points.end - cursor)
            throw PclError(corrupt("RCS leaf block does not fit its point count or the points section."));

        Vec3 corner(readF64(leaf), readF64(leaf + 8), readF64(leaf + 16));
        if (!finite(corner)) throw PclError(corrupt("RCS leaf origin is not finite."));

        RcsLeaf item;
        item.pointsAt = cursor + (uint64_t)prefixBytes;
        item.count = records;
        item.corner = corner;
        leaves.push_back(item);
        cursor += blockBytes;
        pointCount += (long long)records;
    }
    if (cursor != points.end)
        throw PclError(corrupt("RCS leaf blocks do not fill the points section."));
}

double cellSlope(int index)
{
    return std::tan(PI_VALUE * 0.5 * (((index + 0.5) / CELL_SIDE) - 0.5));
}

bool decodeNormal(uint16_t code, Vec3& normal)
{
    if (code == 0 || code >= 6 * FACE_CELLS) return false;
    int face = code / FACE_CELLS;
    int cell = code % FACE_CELLS;
    double u = cellSlope(cell % CELL_SIDE), v = cellSlope(cell / CELL_SIDE);
    double side = (face & 1) == 0 ? 1.0 : -1.0;
    Vec3 direction;
    switch (face / 2)
    {
    case 0: direction = Vec3(side, u, v); break;
    case 1: direction = Vec3(u, side, v); break;
    default: direction = Vec3(u, v, side); break;
    }
    normal = direction * (1.0 / std::sqrt(1.0 + u * u + v * v));
    return true;
}

bool scaleIsOne(const Vec3& scale)
{
    return scale.x == 1.0 && scale.y == 1.0 && scale.z == 1.0;
}

class RcsScan : public Scan
{
public:
    RcsScan(const std::string& path, const RcsHeader& header, const std::vector<RcsLeaf>& leaves)
        : _path(path), _header(header), _leaves(leaves) {}

    virtual void readPoints(std::vector<Point>& result, const ReadOptions& options) const
    {
        if (_header.major != 3 || _header.minor != 2)
            throw PclError(unsupported("RCS container version " +
                versionText(_header.major, _header.minor) + "; point decoding supports 3.2."));
        if (options.maxPoints == 0) return;

        std::ifstream in(_path.c_str(), std::ios::in | std::ios::binary);
        if (!in) throw PclError("Cannot open point cloud file: " + _path);
        std::vector<unsigned char> chunk(POINT_CHUNK_BYTES);
        const size_t recordsPerChunk = POINT_CHUNK_BYTES / POINT_SIZE;
        unsigned int step = options.subsampleStep == 0 ? 1u : options.subsampleStep;
        long long limit = options.maxPoints < 0 ? std::numeric_limits<long long>::max() : options.maxPoints;
        uint64_t read = 0;
        long long emitted = 0;

        for (size_t l = 0; l < _leaves.size(); ++l)
        {
            const RcsLeaf& leaf = _leaves[l];
            in.seekg((std::streamoff)leaf.pointsAt, std::ios::beg);
            uint64_t remaining = leaf.count;
            while (remaining > 0)
            {
                size_t records = (size_t)std::min<uint64_t>(remaining, (uint64_t)recordsPerChunk);
                readExactly(in, &chunk[0], records * POINT_SIZE);
                for (size_t i = 0; i < records; ++i)
                {
                    if (read++ % step != 0) continue;
                    const unsigned char* record = &chunk[i * POINT_SIZE];
                    uint64_t bits = readU64(record);

                    Point point;
                    point.position = Vec3(leaf.corner.x + (double)(bits & AXIS_MASK) * POSITION_SCALE,
                        leaf.corner.y + (double)((bits >> 18) & AXIS_MASK) * POSITION_SCALE,
                        leaf.corner.z + (double)((bits >> 36) & AXIS_MASK) * POSITION_SCALE);

                    bool hasNormal = false;
                    Vec3 normal;
                    if (_header.hasNormal) hasNormal = decodeNormal(readU16(record + 12), normal);
                    if (options.applyTransform && !_header.transform.isIdentity())
                    {
                        point.position = _header.transform.apply(point.position);
                        if (hasNormal && !scaleIsOne(_header.scale))
                            normal = _header.transform.applyVector(normal);
                    }
                    point.hasNormal = hasNormal;
                    if (hasNormal) point.normal = normal;

                    if (_header.hasColor)
                    {
                        point.color = Color(record[11], record[10], record[9]);
                        point.hasColor = true;
                    }
                    if (_header.hasIntensity)
                    {
                        point.intensity = (float)record[8] / 255.0f;
                        point.hasIntensity = true;
                    }
                    point.index = (uint64_t)emitted;
                    result.push_back(point);
                    if (++emitted >= limit) return;
                }
                remaining -= records;
            }
        }
    }

private:
    std::string _path;
    RcsHeader _header;
    std::vector<RcsLeaf> _leaves;
};

class RcpScan : public Scan
{
public:
    RcpScan(const std::string& rcsPath, const Transform& transform, bool transformStated)
        : _rcsPath(rcsPath), _transform(transform), _transformStated(transformStated) {}

    virtual void readPoints(std::vector<Point>& result, const ReadOptions& options) const
    {
        if (_rcsPath.empty() || options.maxPoints == 0) return;
        Document rcsDocument = openRecapScan(_rcsPath, options);
        if (rcsDocument.scans.empty()) return;

        size_t first = result.size();
        bool place = options.applyTransform && _transformStated;
        ReadOptions inner(options);
        if (place) inner.applyTransform = false;
        rcsDocument.scans[0]->readPoints(result, inner);
        if (!place) return;

        for (size_t i = first; i < result.size(); ++i)
        {
            Point& point = result[i];
            point.position = _transform.apply(point.position);
            if (point.hasNormal) point.normal = _transform.applyVector(point.normal);
        }
    }

private:
    std::string _rcsPath;
    Transform _transform;
    bool _transformStated;
};

std::string localName(const char* name, size_t length)
{
    std::string value(name, length);
    size_t colon = value.find(':');
    return colon == std::string::npos ? value : value.substr(colon + 1);
}

std::string nodeLocalName(const XmlNode* node)
{
    return localName(node->name(), node->name_size());
}

std::string attributeLocalName(const XmlAttribute* attribute)
{
    return localName(attribute->name(), attribute->name_size());
}

std::string nodeText(const XmlNode* node)
{
    if (!node) return std::string();
    return std::string(node->value(), node->value_size());
}

const XmlAttribute* findAttribute(const XmlNode* node, const char* name)
{
    if (!node) return NULL;
    for (const XmlAttribute* attribute = node->first_attribute(); attribute;
         attribute = attribute->next_attribute())
        if (attributeLocalName(attribute) == name) return attribute;
    return NULL;
}

bool attributeValue(const XmlNode* node, const char* name, std::string& value)
{
    const XmlAttribute* attribute = findAttribute(node, name);
    if (!attribute) return false;
    value.assign(attribute->value(), attribute->value_size());
    return true;
}

const XmlNode* findChild(const XmlNode* node, const char* name)
{
    if (!node) return NULL;
    for (const XmlNode* child = node->first_node(); child; child = child->next_sibling())
        if (child->type() == rapidxml::node_element && nodeLocalName(child) == name) return child;
    return NULL;
}

std::string childText(const XmlNode* node, const char* name)
{
    return nodeText(findChild(node, name));
}

double parseNodeDouble(const XmlNode* node, const char* lowerName, const char* upperName,
                       const char* extraName, double fallback)
{
    std::string text;
    if (node && attributeValue(node, lowerName, text)) { /* first spelling wins */ }
    else if (node && attributeValue(node, upperName, text)) { /* second spelling */ }
    else if (extraName && node && attributeValue(node, extraName, text)) { /* rotation alias */ }
    else return fallback;

    text = trim(text);
    if (text.empty()) return fallback;
    double value = 0.0;
    if (!parseDouble(text, value) || !finite(value))
        throw PclError(corrupt("Invalid number in RCP project transform."));
    return value;
}

bool parseNodeTransform(const XmlNode* node, Transform& transform)
{
    const XmlNode* translation = findChild(node, "Translation");
    const XmlNode* rotation = findChild(node, "Rotation");
    const XmlNode* scale = findChild(node, "Scale");

    transform.translation = Vec3(
        parseNodeDouble(translation, "x", "X", NULL, 0.0),
        parseNodeDouble(translation, "y", "Y", NULL, 0.0),
        parseNodeDouble(translation, "z", "Z", NULL, 0.0));
    transform.rotation = Vec3(
        parseNodeDouble(rotation, "x", "X", "Yaw", 0.0),
        parseNodeDouble(rotation, "y", "Y", "Pitch", 0.0),
        parseNodeDouble(rotation, "z", "Z", "Roll", 0.0));
    transform.scale = Vec3(
        parseNodeDouble(scale, "x", "X", NULL, 1.0),
        parseNodeDouble(scale, "y", "Y", NULL, 1.0),
        parseNodeDouble(scale, "z", "Z", NULL, 1.0));
    return translation != NULL || scale != NULL;
}

void validateXmlHierarchy(const XmlNode* element, int depth, size_t& elementCount)
{
    if (depth >= MAX_XML_DEPTH)
        throw PclError(corrupt("RCP project manifest is nested too deeply."));
    if (++elementCount > MAX_XML_ELEMENTS)
        throw PclError(corrupt("RCP project manifest has too many elements."));

    for (const XmlNode* child = element->first_node(); child; child = child->next_sibling())
    {
        if (child->type() == rapidxml::node_doctype)
            throw PclError(corrupt("RCP project manifest is not valid XML (DTD is forbidden)."));
        if (child->type() == rapidxml::node_element)
            validateXmlHierarchy(child, depth + 1, elementCount);
    }
}

bool findRcsFile(const std::string& baseDirectory, const std::string& relativePath, std::string& result)
{
    std::string candidate;
    if (!safePathCombine(baseDirectory, relativePath, candidate, NULL)) return false;
    if (!fileExists(candidate)) return false;
    result = candidate;
    return true;
}

std::string resolveRcsPath(const std::string& projectDir, const std::string& supportDir,
                           const std::string& rawPath, const std::string& nodeName)
{
    std::string found;
    if (!rawPath.empty())
    {
        std::string fileName = fileNameOf(rawPath);
        if (findRcsFile(projectDir, rawPath, found) ||
            findRcsFile(supportDir, fileName, found) ||
            findRcsFile(projectDir, fileName, found)) return found;
    }
    if (findRcsFile(supportDir, nodeName + ".rcs", found)) return found;
    return std::string();
}
}

Document openRecapScan(const std::string& path, const ReadOptions& options)
{
    (void)options;
    RcsHeader header;
    readRcsHeader(path, header);

    Document document;
    document.kind = FileKind::RecapScan;
    document.filePath = path;
    document.fileSize = fileLength(path);
    document.coordinateSystem = header.coordinateSystem;
    document.metadata["ScanGuid"] = header.guid;
    document.metadata["OctreeVersion"] = versionText(header.major, header.minor);
    document.metadata["PointCount"] = countText(header.declaredPointCount);
    if (!header.coordinateSystem.empty())
        document.metadata["CoordinateSystem"] = header.coordinateSystem;

    std::vector<RcsLeaf> leaves;
    long long storedCount = header.declaredPointCount;
    if (header.major == 3 && header.minor == 2)
        planRcsLeaves(path, leaves, storedCount);

    ScanPtr scan(new RcsScan(path, header, leaves));
    scan->id = header.guid;
    scan->name = stemName(path);
    scan->pointCount = storedCount;
    scan->hasColors = header.hasColor;
    scan->hasNormals = header.hasNormal;
    scan->hasIntensities = header.hasIntensity;
    scan->bounds = header.localBounds;
    scan->transform = header.transform;
    document.scans.push_back(scan);
    return document;
}

Document openRecapProject(const std::string& path, const ReadOptions& options)
{
    (void)options;
    if (!fileExists(path)) throw PclError("RCP file not found: " + path);
    std::vector<unsigned char> archive = readAllBytes(path);
    std::vector<ZipEntry> entries;
    std::string zipError;
    if (!readZipDirectory(archive, entries, &zipError)) throw PclError(corrupt(zipError));

    size_t manifestIndex = entries.size();
    for (size_t i = 0; i < entries.size(); ++i)
    {
        if (endsWithIgnoreCase(entries[i].name, ".xml")) { manifestIndex = i; break; }
    }
    if (manifestIndex == entries.size())
        throw PclError(corrupt("RCP archive does not contain project XML manifest."));

    const ZipEntry& manifestEntry = entries[manifestIndex];
    if (manifestEntry.uncompressedSize > (uint64_t)MAX_MANIFEST_BYTES)
        throw PclError(corrupt("RCP project manifest is too large."));
    std::vector<unsigned char> manifest;
    if (!extractZipEntry(archive, manifestEntry, manifest, &zipError))
        throw PclError(corrupt(zipError));
    if (manifest.size() > MAX_MANIFEST_BYTES)
        throw PclError(corrupt("RCP project manifest is too large."));
    if (manifest.empty()) throw PclError(corrupt("RCP project manifest is not valid XML (empty document)."));
    if (containsIgnoreCase(manifest, "<!DOCTYPE") || containsIgnoreCase(manifest, "<!ENTITY"))
        throw PclError(corrupt("RCP project manifest is not valid XML (DTD is forbidden)."));

    std::vector<char> xmlBuffer(manifest.begin(), manifest.end());
    xmlBuffer.push_back('\0');
    rapidxml::xml_document<> xmlDocument;
    try
    {
        xmlDocument.parse<rapidxml::parse_validate_closing_tags>(&xmlBuffer[0]);
    }
    catch (rapidxml::parse_error& error)
    {
        throw PclError(corrupt(std::string("RCP project manifest is not valid XML (") +
            error.what() + ")."));
    }

    const XmlNode* root = NULL;
    int rootCount = 0;
    for (const XmlNode* node = xmlDocument.first_node(); node; node = node->next_sibling())
    {
        if (node->type() != rapidxml::node_element) continue;
        if (++rootCount > 1)
            throw PclError(corrupt("RCP project manifest is not valid XML (multiple root elements)."));
        root = node;
    }
    if (!root)
        throw PclError(corrupt("RCP project manifest is not valid XML (no root element)."));

    size_t elementCount = 0;
    validateXmlHierarchy(root, 0, elementCount);

    Document document;
    document.kind = FileKind::RecapProject;
    document.filePath = path;
    document.fileSize = fileLength(path);

    std::string projectId;
    const XmlNode* projectIdElement = findChild(root, "ProjectId");
    if (!attributeValue(projectIdElement, "UUID", projectId))
    {
        if (!attributeValue(root, "ProjectId", projectId))
            projectId = childText(root, "ProjectId");
    }
    if (!projectId.empty()) document.metadata["ProjectId"] = projectId;

    const XmlNode* coordinateSystem = findChild(root, "CoordinateSystem");
    if (coordinateSystem)
    {
        document.coordinateSystem = nodeText(coordinateSystem);
        if (document.coordinateSystem.empty())
            attributeValue(coordinateSystem, "Value", document.coordinateSystem);
    }

    std::string projectDir = directoryOf(path);
    std::string projectName = stemName(path);
    std::string supportDir = joinPath(projectDir, projectName + " Support");

    std::vector<const XmlNode*> scanNodes;
    std::vector<const XmlNode*> pending;
    for (const XmlNode* child = root->first_node(); child; child = child->next_sibling())
        if (child->type() == rapidxml::node_element) pending.push_back(child);
    for (size_t i = 0; i < pending.size(); ++i)
    {
        const XmlNode* node = pending[i];
        if (nodeLocalName(node) == "VoxelTreeRunTime") scanNodes.push_back(node);
        for (const XmlNode* child = node->first_node(); child; child = child->next_sibling())
            if (child->type() == rapidxml::node_element) pending.push_back(child);
    }

    for (size_t index = 0; index < scanNodes.size(); ++index)
    {
        if (index >= MAX_SCAN_NODES)
            throw PclError(corrupt("RCP project lists too many scans."));
        const XmlNode* node = scanNodes[index];

        std::string id, name;
        if (!attributeValue(node, "Id", id))
        {
            if (!attributeValue(node, "ScanId", id))
            {
                std::ostringstream generated;
                generated << "scan-" << index;
                id = generated.str();
            }
        }
        if (!attributeValue(findChild(node, "NodeName"), "Value", name))
        {
            if (!attributeValue(node, "ScanName", name)) name = id;
        }

        std::string rawPath;
        if (!attributeValue(findChild(node, "Path"), "Value", rawPath))
            rawPath = childText(node, "RelativePath");

        long long numPoints = 0;
        std::string numPointsText;
        if (!attributeValue(findChild(node, "NumPoints"), "Value", numPointsText))
            attributeValue(node, "TotalPoints", numPointsText);
        std::string numPointsValue = trim(numPointsText);
        if (!numPointsValue.empty() &&
            (!parseInteger(numPointsValue, numPoints) || numPoints < 0))
            throw PclError(corrupt("Invalid point count for scan '" + name + "'."));

        Transform transform;
        bool transformStated = parseNodeTransform(node, transform);

        std::string rcsPath = resolveRcsPath(projectDir, supportDir, rawPath, name);
        if (rcsPath.empty())
            document.warnings.push_back("Scan '" + name +
                "': scan file was not found next to the project or its path was rejected; it yields no points.");

        ScanPtr scan(new RcpScan(rcsPath, transform, transformStated));
        scan->id = id;
        scan->name = name;
        scan->pointCount = numPoints;
        scan->transform = transform;
        if (!rcsPath.empty())
        {
            RcsHeader rcsHeader;
            readRcsHeader(rcsPath, rcsHeader);
            scan->hasColors = rcsHeader.hasColor;
            scan->hasNormals = rcsHeader.hasNormal;
            scan->hasIntensities = rcsHeader.hasIntensity;
        }
        document.scans.push_back(scan);
    }
    return document;
}
}
