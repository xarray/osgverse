// ASTM E57 (.e57) reader. The point-data subset follows PclIO (MIT)
// src/PclIO/Formats/E57/E57Document.cs and E57PacketReader.cs: paged XML with
// CRC-32C, plain bit-packed compressed vectors, Cartesian or spherical fields,
// 8/16/32-bit colour and intensity with optional validity flags. In addition
// to the PclIO subset this reader exposes Image2D JPEG/PNG blobs as panoramas.
// C++14/MSVC compatible, no C++17 facilities.

#include "PclRead.h"
#include "PclSupport.h"

#include <rapidxml/rapidxml.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace pclio
{
namespace
{
typedef rapidxml::xml_node<char> XmlNode;

const size_t E57_HEADER_SIZE = 48;
const uint64_t E57_PAGE_SIZE = 1024;
const size_t E57_PAYLOAD_SIZE = 1020;
const size_t E57_SECTION_HEADER_SIZE = 32;
const uint64_t E57_MAX_XML_BYTES = 32ull << 20;
const uint64_t E57_MAX_RECORD_COUNT = 1ull << 40;
const uint64_t E57_MAX_IMAGE_BYTES = 16ull << 20;
const uint64_t E57_MAX_POINTS_IN_MEMORY = 1ull << 24;
const int E57_MAX_IDLE_PACKETS = 4096;

std::string corrupt(const std::string& message) { return "Malformed point cloud file: " + message; }
std::string truncated(const std::string& expected)
{
    return "Point cloud file is truncated; expected " + expected + ".";
}
std::string unsupported(const std::string& message)
{
    return "Unsupported point cloud feature: " + message;
}

std::string numberText(unsigned long long value)
{
    std::ostringstream out;
    out << value;
    return out.str();
}

bool parseCount(const char* text, uint64_t& result)
{
    if (!text || !*text) { result = 0; return true; }
    std::string value = trim(text);
    if (value.empty()) { result = 0; return true; }
    unsigned long long parsed = 0;
    if (!parseUnsigned(value, parsed) || parsed > E57_MAX_RECORD_COUNT) return false;
    result = parsed;
    return true;
}

bool parseOffset(const char* text, uint64_t& result)
{
    if (!text || !*text) { result = 0; return true; }
    unsigned long long parsed = 0;
    if (!parseUnsigned(trim(text), parsed)) return false;
    result = parsed;
    return true;
}

double parseNumber(const char* text, double defaultValue)
{
    if (!text || !*text) return defaultValue;
    std::string value = trim(text);
    if (value.empty()) return defaultValue;
    double result = 0.0;
    if (!parseDouble(value, result) || !finite(result))
        throw PclError(corrupt(std::string("E57 value '") + value + "' is not a finite number."));
    return result;
}

long long parseIntegerText(const char* text, long long defaultValue)
{
    if (!text || !*text) return defaultValue;
    long long result = 0;
    if (!parseInteger(trim(text), result)) return defaultValue;
    return result;
}

std::string localName(const XmlNode* node)
{
    if (!node) return std::string();
    const char* name = node->name();
    if (!name) return std::string();
    const char* colon = std::strrchr(name, ':');
    return colon ? std::string(colon + 1) : std::string(name);
}

XmlNode* child(XmlNode* parent, const char* name)
{
    if (!parent) return NULL;
    for (XmlNode* node = parent->first_node(); node; node = node->next_sibling())
        if (localName(node) == name) return node;
    return NULL;
}

std::string childText(XmlNode* parent, const char* name)
{
    XmlNode* node = child(parent, name);
    return node ? std::string(node->value(), node->value_size()) : std::string();
}

const char* attribute(XmlNode* node, const char* name)
{
    if (!node) return NULL;
    rapidxml::xml_attribute<char>* attr = node->first_attribute(name);
    return attr ? attr->value() : NULL;
}

struct Crc32C
{
    uint32_t table[256];
    Crc32C()
    {
        for (uint32_t i = 0; i < 256; ++i)
        {
            uint32_t entry = i;
            for (int bit = 0; bit < 8; ++bit)
                entry = (entry & 1u) ? ((entry >> 1) ^ 0x82f63b78u) : (entry >> 1);
            table[i] = entry;
        }
    }
    uint32_t compute(const unsigned char* data, size_t length) const
    {
        uint32_t crc = 0xffffffffu;
        for (size_t i = 0; i < length; ++i) crc = (crc >> 8) ^ table[(crc ^ data[i]) & 0xff];
        return ~crc;
    }
};

const Crc32C CRC32C_TABLE;

class PagedReader
{
public:
    explicit PagedReader(const std::string& path) : majorVersion(0), minorVersion(0),
        _pageNumber(~0ull), _fileLength(0), _pageSize(0)
    {
        _in.open(path.c_str(), std::ios::in | std::ios::binary);
        if (!_in) throw PclError("Cannot open point cloud file: " + path);
        _in.seekg(0, std::ios::end);
        std::streamoff length = _in.tellg();
        _fileLength = length > 0 ? (uint64_t)length : 0;
        _pageCount = _fileLength / E57_PAGE_SIZE;
        if (_fileLength < E57_HEADER_SIZE)
            throw PclError(truncated("48-byte E57 header"));
        std::vector<unsigned char> header = readRaw(0, E57_HEADER_SIZE);
        if (std::string((const char*)&header[0], 8) != "ASTM-E57")
            throw PclError(corrupt("Missing 'ASTM-E57' file signature."));
        uint32_t major = readU32(&header[8]);
        uint32_t minor = readU32(&header[12]);
        uint64_t declaredLength = readU64(&header[16]);
        _xmlOffset = readU64(&header[24]);
        _xmlLength = readU64(&header[32]);
        _pageSize = readU64(&header[40]);
        if (major != 1) throw PclError(unsupported("E57 major version " + numberText(major)));
        if (declaredLength > _fileLength) throw PclError(truncated(numberText(declaredLength) + " bytes"));
        if (_pageSize != E57_PAGE_SIZE)
            throw PclError(corrupt("E57 page size must be 1024 bytes"));
        if (_xmlLength == 0 || _xmlLength > E57_MAX_XML_BYTES)
            throw PclError(corrupt("E57 XML section has an invalid length."));
        majorVersion = major; minorVersion = minor;
    }

    uint64_t majorVersion, minorVersion;

    uint64_t toLogicalOffset(uint64_t physicalOffset) const
    {
        uint64_t inPage = physicalOffset % E57_PAGE_SIZE;
        if (inPage >= E57_PAYLOAD_SIZE)
            throw PclError(corrupt("E57 offset points into a page checksum."));
        return (physicalOffset / E57_PAGE_SIZE) * E57_PAYLOAD_SIZE + inPage;
    }

    std::vector<unsigned char> readLogical(uint64_t logicalOffset, uint64_t length)
    {
        if (length == 0) return std::vector<unsigned char>();
        uint64_t logicalSize = _pageCount * E57_PAYLOAD_SIZE;
        if (logicalOffset >= logicalSize || length > logicalSize - logicalOffset)
            throw PclError(truncated(numberText(length) + " bytes at logical offset " +
                                     numberText(logicalOffset)));
        if (length > (uint64_t)std::numeric_limits<size_t>::max())
            throw PclError(corrupt("E57 read length is too large."));
        std::vector<unsigned char> result((size_t)length);
        size_t done = 0;
        uint64_t position = logicalOffset;
        while (done < result.size())
        {
            size_t inPage = (size_t)(position % E57_PAYLOAD_SIZE);
            const unsigned char* page = loadPage(position / E57_PAYLOAD_SIZE);
            size_t count = std::min(result.size() - done, E57_PAYLOAD_SIZE - inPage);
            std::memcpy(&result[done], page + inPage, count);
            done += count;
            position += count;
        }
        return result;
    }

    std::vector<unsigned char> readLogicalAt(uint64_t physicalOffset, uint64_t length)
    {
        return readLogical(toLogicalOffset(physicalOffset), length);
    }

    std::vector<unsigned char> readXml()
    {
        return readLogicalAt(_xmlOffset, _xmlLength);
    }

    std::vector<unsigned char> readBlob(uint64_t physicalOffset, uint64_t length)
    {
        if (length < 4 || length > E57_MAX_IMAGE_BYTES)
            throw PclError(corrupt("E57 image blob size is outside the supported range."));
        std::vector<unsigned char> bytes = readLogicalAt(physicalOffset, 16 + length);
        if (bytes[0] != 0 || readU64(&bytes[8]) != ((16 + length + 3) & ~(uint64_t)3))
            throw PclError(corrupt("E57 image blob section header does not match its XML length."));
        return std::vector<unsigned char>(bytes.begin() + 16, bytes.end());
    }

private:
    std::ifstream _in;
    uint64_t _fileLength, _pageCount, _pageSize, _xmlOffset, _xmlLength;
    uint64_t _pageNumber;
    unsigned char _page[E57_PAGE_SIZE];

    std::vector<unsigned char> readRaw(uint64_t offset, size_t length)
    {
        std::vector<unsigned char> result(length);
        _in.clear();
        _in.seekg((std::streamsize)offset, std::ios::beg);
        _in.read((char*)&result[0], (std::streamsize)length);
        if ((size_t)_in.gcount() != length) throw PclError(truncated("E57 header"));
        return result;
    }

    const unsigned char* loadPage(uint64_t pageNumber)
    {
        if (pageNumber == _pageNumber) return _page;
        if (pageNumber >= _pageCount) throw PclError(truncated("E57 page " + numberText(pageNumber)));
        _pageNumber = ~0ull;
        _in.clear();
        _in.seekg((std::streamsize)(pageNumber * E57_PAGE_SIZE), std::ios::beg);
        _in.read((char*)_page, (std::streamsize)E57_PAGE_SIZE);
        if (_in.gcount() != (std::streamsize)E57_PAGE_SIZE)
            throw PclError(truncated("E57 page " + numberText(pageNumber)));
        uint32_t stored = readU32(_page + E57_PAYLOAD_SIZE, false);
        if (CRC32C_TABLE.compute(_page, E57_PAYLOAD_SIZE) != stored)
            throw PclError(corrupt("E57 page " + numberText(pageNumber) + " fails its checksum."));
        _pageNumber = pageNumber;
        return _page;
    }
};

struct E57Layout
{
    int streamCount;
    int coordinate[3], coordinateSize[3];
    bool coordinateScaled[3], coordinateUnsigned[3];
    double coordinateScale[3], coordinateOffset[3];
    bool useSpherical;
    int spherical[3], sphericalSize[3];
    bool sphericalScaled[3], sphericalUnsigned[3];
    double sphericalScale[3], sphericalOffset[3];
    int color[3], colorSize[3];
    uint64_t colorMax[3];
    int intensity, intensitySize;
    bool intensityScaled, intensityUnsigned;
    double intensityScale, intensityOffset;
    int invalid[4];
    std::string unsupportedReason;

    E57Layout() : streamCount(0), useSpherical(false), intensity(-1), intensitySize(1),
                  intensityScaled(true), intensityUnsigned(true), intensityScale(1.0 / 255.0),
                  intensityOffset(0.0)
    {
        for (int i = 0; i < 3; ++i)
        {
            coordinate[i] = spherical[i] = color[i] = -1;
            coordinateSize[i] = sphericalSize[i] = colorSize[i] = 0;
            coordinateScaled[i] = sphericalScaled[i] = false;
            coordinateUnsigned[i] = sphericalUnsigned[i] = true;
            coordinateScale[i] = sphericalScale[i] = 1.0;
            coordinateOffset[i] = sphericalOffset[i] = 0.0;
            colorMax[i] = 255;
        }
        for (int i = 0; i < 4; ++i) invalid[i] = -1;
    }

    bool hasColor() const { return color[0] >= 0; }
};

int integerByteSize(long long minimum, long long maximum, bool& isUnsigned)
{
    isUnsigned = true;
    if (minimum >= 0)
    {
        if ((unsigned long long)maximum <= 0xffull) return 1;
        if ((unsigned long long)maximum <= 0xffffull) return 2;
        if ((unsigned long long)maximum <= 0xffffffffull) return 4;
        return 8;
    }
    isUnsigned = false;
    if (minimum >= -0x80 && maximum <= 0x7f) return 1;
    if (minimum >= -0x8000 && maximum <= 0x7fff) return 2;
    if (minimum >= -0x80000000LL && maximum <= 0x7fffffffLL) return 4;
    return 8;
}

int integerSize(XmlNode* field, long long& minimum, long long& maximum, bool& isUnsigned)
{
    minimum = maximum = 0; isUnsigned = true;
    const char* type = attribute(field, "type");
    if (!type || std::string(type) != "Integer") return 0;
    if (!parseInteger(attribute(field, "minimum") ? attribute(field, "minimum") : "", minimum) ||
        !parseInteger(attribute(field, "maximum") ? attribute(field, "maximum") : "", maximum) ||
        minimum > maximum) return 0;
    return integerByteSize(minimum, maximum, isUnsigned);
}

int floatSize(XmlNode* field)
{
    const char* type = attribute(field, "type");
    if (!type || std::string(type) != "Float") return 0;
    const char* precision = attribute(field, "precision");
    if (!precision || std::string(precision) == "double") return 8;
    if (std::string(precision) == "single") return 4;
    return 0;
}

int scaledIntegerSize(XmlNode* field, double& scale, double& offset, bool& isUnsigned)
{
    scale = 1.0; offset = 0.0; isUnsigned = true;
    const char* type = attribute(field, "type");
    if (!type || std::string(type) != "ScaledInteger") return 0;
    long long minimum = 0, maximum = 0;
    const char* minText = attribute(field, "minimum");
    const char* maxText = attribute(field, "maximum");
    if (!parseInteger(minText ? minText : "", minimum) || !parseInteger(maxText ? maxText : "", maximum) ||
        minimum > maximum)
        throw PclError(corrupt("E57 scaled integer minimum or maximum is not valid."));
    const char* scaleText = attribute(field, "scale");
    if (scaleText && *scaleText)
    {
        scale = parseNumber(scaleText, 1.0);
        if (scale == 0.0) throw PclError(corrupt("E57 scaled integer scale is zero."));
    }
    const char* offsetText = attribute(field, "offset");
    if (offsetText && *offsetText) offset = parseNumber(offsetText, 0.0);
    return integerByteSize(minimum, maximum, isUnsigned);
}

bool tryColorField(XmlNode* field, int& size, uint64_t& maximum)
{
    long long minimum = 0, maxValue = 0; bool isUnsigned = true;
    if (integerSize(field, minimum, maxValue, isUnsigned) == 0 || minimum != 0 ||
        (maxValue != 0xff && maxValue != 0xffff && maxValue != 0xffffffffLL)) return false;
    size = integerByteSize(minimum, maxValue, isUnsigned);
    maximum = (uint64_t)maxValue;
    return true;
}

bool tryIntensityField(XmlNode* field, int& size, bool& isFloat, bool& isUnsigned,
                       double& scale, double& offset)
{
    size = 1; isFloat = false; isUnsigned = true;
    scale = 1.0 / 255.0; offset = 0.0;
    int floatBytes = floatSize(field);
    if (floatBytes) { size = floatBytes; isFloat = true; scale = 1.0; return true; }
    int scaledBytes = scaledIntegerSize(field, scale, offset, isUnsigned);
    if (scaledBytes) { size = scaledBytes; return true; }
    long long minimum = 0, maxValue = 0;
    if (integerSize(field, minimum, maxValue, isUnsigned) == 0 || minimum != 0 ||
        (maxValue != 0xff && maxValue != 0xffff && maxValue != 0xffffffffLL)) return false;
    size = integerByteSize(minimum, maxValue, isUnsigned);
    scale = 1.0 / (double)maxValue;
    return true;
}

E57Layout makeLayout(XmlNode* points)
{
    E57Layout layout;
    XmlNode* codecs = child(points, "codecs");
    if (codecs && codecs->first_node())
    {
        layout.unsupportedReason = "the scan uses compressed vector codecs other than plain bit-packing";
        return layout;
    }
    XmlNode* prototype = child(points, "prototype");
    if (!prototype)
    {
        layout.unsupportedReason = "the scan has no point prototype";
        return layout;
    }
    std::vector<XmlNode*> fields;
    for (XmlNode* node = prototype->first_node(); node; node = node->next_sibling()) fields.push_back(node);
    if (fields.empty() || fields.size() > 65535)
    {
        layout.unsupportedReason = "the point prototype has no fields or more than 65535 fields";
        return layout;
    }
    layout.streamCount = (int)fields.size();

    for (int i = 0; i < (int)fields.size(); ++i)
    {
        XmlNode* field = fields[i];
        std::string name = localName(field);
        int axis = -1, sphericalAxis = -1, invalidKind = -1;
        if (name == "cartesianX") axis = 0;
        else if (name == "cartesianY") axis = 1;
        else if (name == "cartesianZ") axis = 2;
        else if (name == "sphericalRange") sphericalAxis = 0;
        else if (name == "sphericalAzimuth") sphericalAxis = 1;
        else if (name == "sphericalElevation") sphericalAxis = 2;
        else if (name == "cartesianInvalidState") invalidKind = 0;
        else if (name == "sphericalInvalidState") invalidKind = 1;
        else if (name == "isColorInvalid") invalidKind = 2;
        else if (name == "isIntensityInvalid") invalidKind = 3;

        if (axis >= 0)
        {
            if (layout.coordinate[axis] >= 0) { layout.unsupportedReason = "a cartesian field is duplicated"; return layout; }
            int size = floatSize(field);
            if (size) { layout.coordinate[axis] = i; layout.coordinateSize[axis] = size; continue; }
            double scale = 1.0, offset = 0.0; bool isUnsigned = true;
            size = scaledIntegerSize(field, scale, offset, isUnsigned);
            if (!size) { layout.unsupportedReason = "a cartesian field uses an unsupported encoding"; return layout; }
            layout.coordinate[axis] = i; layout.coordinateSize[axis] = size;
            layout.coordinateScaled[axis] = true; layout.coordinateUnsigned[axis] = isUnsigned;
            layout.coordinateScale[axis] = scale; layout.coordinateOffset[axis] = offset;
        }
        else if (sphericalAxis >= 0)
        {
            if (layout.spherical[sphericalAxis] >= 0) { layout.unsupportedReason = "a spherical field is duplicated"; return layout; }
            int size = floatSize(field);
            if (size) { layout.spherical[sphericalAxis] = i; layout.sphericalSize[sphericalAxis] = size; continue; }
            double scale = 1.0, offset = 0.0; bool isUnsigned = true;
            size = scaledIntegerSize(field, scale, offset, isUnsigned);
            if (!size) { layout.unsupportedReason = "a spherical field uses an unsupported encoding"; return layout; }
            layout.spherical[sphericalAxis] = i; layout.sphericalSize[sphericalAxis] = size;
            layout.sphericalScaled[sphericalAxis] = true; layout.sphericalUnsigned[sphericalAxis] = isUnsigned;
            layout.sphericalScale[sphericalAxis] = scale; layout.sphericalOffset[sphericalAxis] = offset;
        }
        else if (invalidKind >= 0)
        {
            long long minimum = 0, maximum = 0; bool isUnsigned = true;
            if (layout.invalid[invalidKind] < 0 && integerSize(field, minimum, maximum, isUnsigned) == 1)
                layout.invalid[invalidKind] = i;
        }
        else if (name == "colorRed" || name == "colorGreen" || name == "colorBlue")
        {
            int channel = (name == "colorRed") ? 0 : ((name == "colorGreen") ? 1 : 2);
            int size = 0; uint64_t maximum = 0;
            if (layout.color[channel] < 0 && tryColorField(field, size, maximum))
            {
                layout.color[channel] = i; layout.colorSize[channel] = size; layout.colorMax[channel] = maximum;
            }
        }
        else if (name == "intensity" && layout.intensity < 0)
        {
            int size = 0; bool isFloat = false, isUnsigned = true;
            double scale = 1.0, offset = 0.0;
            if (tryIntensityField(field, size, isFloat, isUnsigned, scale, offset))
            {
                layout.intensity = i; layout.intensitySize = size;
                layout.intensityScaled = !isFloat; layout.intensityUnsigned = isUnsigned;
                layout.intensityScale = scale; layout.intensityOffset = offset;
            }
        }
    }

    bool hasCartesian = true, hasSpherical = true;
    for (int i = 0; i < 3; ++i)
    {
        hasCartesian = hasCartesian && layout.coordinate[i] >= 0;
        hasSpherical = hasSpherical && layout.spherical[i] >= 0;
    }
    if (hasCartesian && hasSpherical) { layout.unsupportedReason = "both cartesian and spherical coordinates are present"; return layout; }
    if (!hasCartesian && !hasSpherical)
    {
        layout.unsupportedReason = layout.spherical[0] >= 0 ?
            "the spherical coordinate set is incomplete" : "the cartesian coordinate set is incomplete";
        return layout;
    }
    layout.useSpherical = hasSpherical;
    for (int i = 0; i < 3; ++i)
        if (layout.color[i] < 0 || layout.colorSize[i] != layout.colorSize[0] ||
            layout.colorMax[i] != layout.colorMax[0])
        {
            for (int k = 0; k < 3; ++k) layout.color[k] = -1;
            break;
        }
    return layout;
}

double readRawNumber(const unsigned char* data, int start, int size, int index, bool isUnsigned)
{
    const unsigned char* p = data + start + (size_t)index * (size_t)size;
    switch (size)
    {
    case 1: return isUnsigned ? (double)p[0] : (double)(int8_t)p[0];
    case 2: return isUnsigned ? (double)readU16(p) : (double)(int16_t)readU16(p);
    case 4: return isUnsigned ? (double)readU32(p) : (double)readI32(p);
    case 8: return isUnsigned ? (double)readU64(p) : (double)(int64_t)readU64(p);
    default: return 0.0;
    }
}

double readFieldNumber(const unsigned char* data, int start, int size, int index,
                       bool scaled, bool isUnsigned, double scale, double offset)
{
    if (!scaled) return (size == 4) ? (double)readF32(data + start + (size_t)index * 4) :
                                      (double)readF64(data + start + (size_t)index * 8);
    return readRawNumber(data, start, size, index, isUnsigned) * scale + offset;
}

class E57PointScan : public Scan
{
public:
    E57PointScan(const std::string& filePath, uint64_t pageSize, uint64_t fileOffset,
                 long long pointCount, const E57Layout& layout, const std::string& unsupportedReason)
        : _filePath(filePath), _pageSize(pageSize), _fileOffset(fileOffset),
          _layout(layout), _unsupportedReason(unsupportedReason)
    {
        this->id = "0";
        this->pointCount = pointCount;
        this->hasColors = layout.hasColor();
        this->hasIntensities = layout.intensity >= 0;
    }

    virtual void readPoints(std::vector<Point>& result, const ReadOptions& options) const
    {
        if (pointCount <= 0 || _fileOffset == 0) return;
        if (!_layout.streamCount || !_layout.unsupportedReason.empty())
            throw PclError(unsupported("E57 points cannot be decoded: " + _unsupportedReason));
        long long limit = options.maxPoints >= 0 ? options.maxPoints : std::numeric_limits<long long>::max();
        if (limit <= 0) return;
        int step = std::max(1, (int)options.subsampleStep);

        PagedReader reader(_filePath);
        std::vector<unsigned char> section = reader.readLogicalAt(_fileOffset, E57_SECTION_HEADER_SIZE);
        if (section[0] != 1) throw PclError(corrupt("E57 compressed vector section header expected."));
        uint64_t dataOffset = readU64(&section[16]);
        if (dataOffset == 0) throw PclError(corrupt("E57 compressed vector section has no data packets."));

        uint64_t position = reader.toLogicalOffset(dataOffset);
        std::vector<int> starts((size_t)_layout.streamCount, 0);
        std::vector<int> lengths((size_t)_layout.streamCount, 0);
        long long consumed = 0, yielded = 0;
        int idlePackets = 0;

        while (consumed < pointCount && yielded < limit)
        {
            std::vector<unsigned char> head = reader.readLogical(position, 4);
            uint64_t packetLength = (uint64_t)readU16(&head[2]) + 1;
            if (packetLength < 4) throw PclError(corrupt("E57 packet is shorter than its header."));
            if (head[0] > 2) throw PclError(corrupt("E57 packet has an unknown type."));
            if (head[0] != 1)
            {
                if (++idlePackets > E57_MAX_IDLE_PACKETS)
                    throw PclError(corrupt("E57 data has too many consecutive packets without points."));
                position += packetLength;
                continue;
            }
            if (packetLength < 6) throw PclError(corrupt("E57 data packet is shorter than its header."));
            std::vector<unsigned char> packet = reader.readLogical(position, packetLength);
            position += packetLength;
            int streamCount = (int)readU16(&packet[4]);
            if (streamCount != _layout.streamCount)
                throw PclError(corrupt("E57 data packet stream count does not match the point prototype."));
            size_t offset = 6 + (size_t)streamCount * 2;
            if (offset > packetLength) throw PclError(corrupt("E57 data packet header exceeds the packet length."));
            for (int s = 0; s < streamCount; ++s)
            {
                lengths[(size_t)s] = (int)readU16(&packet[6 + (size_t)s * 2]);
                starts[(size_t)s] = (int)offset;
                offset += (size_t)lengths[(size_t)s];
                if (offset > packetLength) throw PclError(corrupt("E57 data packet streams exceed the packet length."));
            }

            int records = recordsInPacket(lengths);
            long long take = std::min<long long>(records, pointCount - consumed);
            if (take == 0 && ++idlePackets > E57_MAX_IDLE_PACKETS)
                throw PclError(corrupt("E57 data has too many consecutive packets without points."));
            if (take > 0) idlePackets = 0;

            for (long long i = 0; i < take && yielded < limit; ++i)
            {
                if ((consumed + i) % step != 0) continue;
                int pointInvalid = _layout.useSpherical ? _layout.invalid[1] : _layout.invalid[0];
                if (honorsFlags(lengths, pointInvalid, records) &&
                    packet[(size_t)starts[(size_t)pointInvalid] + (size_t)i] != 0) continue;

                Point point;
                if (_layout.useSpherical)
                {
                    double range = readFieldNumber(&packet[0], starts[(size_t)_layout.spherical[0]],
                        _layout.sphericalSize[0], (int)i, _layout.sphericalScaled[0],
                        _layout.sphericalUnsigned[0], _layout.sphericalScale[0], _layout.sphericalOffset[0]);
                    double azimuth = readFieldNumber(&packet[0], starts[(size_t)_layout.spherical[1]],
                        _layout.sphericalSize[1], (int)i, _layout.sphericalScaled[1],
                        _layout.sphericalUnsigned[1], _layout.sphericalScale[1], _layout.sphericalOffset[1]);
                    double elevation = readFieldNumber(&packet[0], starts[(size_t)_layout.spherical[2]],
                        _layout.sphericalSize[2], (int)i, _layout.sphericalScaled[2],
                        _layout.sphericalUnsigned[2], _layout.sphericalScale[2], _layout.sphericalOffset[2]);
                    double cosElevation = std::cos(elevation);
                    point.position = Vec3(range * cosElevation * std::cos(azimuth),
                                          range * cosElevation * std::sin(azimuth),
                                          range * std::sin(elevation));
                }
                else
                {
                    double x = readFieldNumber(&packet[0], starts[(size_t)_layout.coordinate[0]],
                        _layout.coordinateSize[0], (int)i, _layout.coordinateScaled[0],
                        _layout.coordinateUnsigned[0], _layout.coordinateScale[0], _layout.coordinateOffset[0]);
                    double y = readFieldNumber(&packet[0], starts[(size_t)_layout.coordinate[1]],
                        _layout.coordinateSize[1], (int)i, _layout.coordinateScaled[1],
                        _layout.coordinateUnsigned[1], _layout.coordinateScale[1], _layout.coordinateOffset[1]);
                    double z = readFieldNumber(&packet[0], starts[(size_t)_layout.coordinate[2]],
                        _layout.coordinateSize[2], (int)i, _layout.coordinateScaled[2],
                        _layout.coordinateUnsigned[2], _layout.coordinateScale[2], _layout.coordinateOffset[2]);
                    point.position = Vec3(x, y, z);
                }
                if (!finite(point.position)) continue;

                bool colorInvalid = honorsFlags(lengths, _layout.invalid[2], records) &&
                    packet[(size_t)starts[(size_t)_layout.invalid[2]] + (size_t)i] != 0;
                if (_layout.hasColor() && !colorInvalid)
                {
                    unsigned char rgb[3];
                    for (int c = 0; c < 3; ++c)
                    {
                        double raw = readRawNumber(&packet[0], starts[(size_t)_layout.color[c]],
                                                   _layout.colorSize[c], (int)i, true);
                        rgb[c] = (unsigned char)roundToEven(raw * 255.0 / (double)_layout.colorMax[c]);
                    }
                    point.hasColor = true;
                    point.color = Color(rgb[0], rgb[1], rgb[2]);
                }
                bool intensityInvalid = honorsFlags(lengths, _layout.invalid[3], records) &&
                    packet[(size_t)starts[(size_t)_layout.invalid[3]] + (size_t)i] != 0;
                if (_layout.intensity >= 0 && !intensityInvalid)
                {
                    double value = _layout.intensityScaled ?
                        readRawNumber(&packet[0], starts[(size_t)_layout.intensity], _layout.intensitySize,
                                      (int)i, _layout.intensityUnsigned) * _layout.intensityScale +
                            _layout.intensityOffset :
                        readFieldNumber(&packet[0], starts[(size_t)_layout.intensity],
                                        _layout.intensitySize, (int)i, false, true, 1.0, 0.0);
                    point.hasIntensity = true;
                    point.intensity = (float)value;
                }
                if (options.applyTransform) point.position = transform.apply(point.position);
                point.index = (uint64_t)yielded;
                result.push_back(point);
                ++yielded;
            }
            consumed += take;
        }
    }

private:
    std::string _filePath;
    uint64_t _pageSize, _fileOffset;
    E57Layout _layout;
    std::string _unsupportedReason;

    bool honorsFlags(const std::vector<int>& lengths, int stream, int records) const
    {
        return stream >= 0 && lengths[(size_t)stream] == records;
    }

    void agree(int& records, int count) const
    {
        if (records >= 0 && records != count)
            throw PclError(unsupported("E57 packets whose streams hold different record counts."));
        records = count;
    }

    int recordsInPacket(const std::vector<int>& lengths) const
    {
        int records = -1;
        if (_layout.useSpherical)
        {
            for (int c = 0; c < 3; ++c)
            {
                int length = lengths[(size_t)_layout.spherical[c]];
                int size = _layout.sphericalSize[c];
                if (size <= 0 || length % size != 0)
                    throw PclError(corrupt("E57 spherical stream holds a partial record."));
                agree(records, length / size);
            }
        }
        else
        {
            for (int c = 0; c < 3; ++c)
            {
                int length = lengths[(size_t)_layout.coordinate[c]];
                int size = _layout.coordinateSize[c];
                if (size <= 0 || length % size != 0)
                    throw PclError(corrupt("E57 coordinate stream holds a partial record."));
                agree(records, length / size);
            }
        }
        if (_layout.hasColor())
        {
            for (int c = 0; c < 3; ++c)
            {
                int length = lengths[(size_t)_layout.color[c]];
                int size = _layout.colorSize[c];
                if (size <= 0 || length % size != 0)
                    throw PclError(corrupt("E57 colour stream holds a partial record."));
                agree(records, length / size);
            }
        }
        if (_layout.intensity >= 0)
        {
            int length = lengths[(size_t)_layout.intensity];
            int size = _layout.intensitySize;
            if (size <= 0 || length % size != 0)
                throw PclError(corrupt("E57 intensity stream holds a partial record."));
            agree(records, length / size);
        }
        return records < 0 ? 0 : records;
    }
};

Transform parsePose(XmlNode* parent)
{
    Transform result;
    XmlNode* poseNode = child(parent, "pose");
    if (!poseNode) return result;
    XmlNode* translation = child(poseNode, "translation");
    double tx = parseNumber(childText(translation, "x").c_str(), 0.0);
    double ty = parseNumber(childText(translation, "y").c_str(), 0.0);
    double tz = parseNumber(childText(translation, "z").c_str(), 0.0);
    result.translation = Vec3(tx, ty, tz);

    XmlNode* rotation = child(poseNode, "rotation");
    if (!rotation) return result;
    double w = parseNumber(childText(rotation, "w").c_str(), 1.0);
    double x = parseNumber(childText(rotation, "x").c_str(), 0.0);
    double y = parseNumber(childText(rotation, "y").c_str(), 0.0);
    double z = parseNumber(childText(rotation, "z").c_str(), 0.0);
    if (w == 1.0 && x == 0.0 && y == 0.0 && z == 0.0)
    {
        XmlNode* first = rotation->first_node();
        int index = 0;
        std::vector<double> values;
        for (; first && index < 4; first = first->next_sibling(), ++index)
        {
            std::string value = first->value();
            if (value.empty()) continue;
            double number = parseNumber(value.c_str(), 0.0);
            values.push_back(number);
        }
        if (values.size() == 4) { w = values[0]; x = values[1]; y = values[2]; z = values[3]; }
    }
    double norm = std::sqrt(w * w + x * x + y * y + z * z);
    if (!(norm > 1e-9))
        throw PclError(corrupt("E57 pose rotation is not a valid quaternion."));
    w /= norm; x /= norm; y /= norm; z /= norm;
    result.translation = Vec3(tx, ty, tz);
    result.hasMatrix = true;
    double m[16] = {
        1.0 - 2.0 * (y*y + z*z), 2.0 * (x*y - z*w), 2.0 * (x*z + y*w), tx,
        2.0 * (x*y + z*w), 1.0 - 2.0 * (x*x + z*z), 2.0 * (y*z - x*w), ty,
        2.0 * (x*z - y*w), 2.0 * (y*z + x*w), 1.0 - 2.0 * (x*x + y*y), tz,
        0.0, 0.0, 0.0, 1.0
    };
    std::memcpy(result.matrix, m, sizeof(m));
    return result;
}

void readPoseFields(XmlNode* parent, Vec3& position, double quaternion[4])
{
    Transform transform = parsePose(parent);
    position = transform.translation;
    quaternion[0] = 1.0; quaternion[1] = quaternion[2] = quaternion[3] = 0.0;
    XmlNode* poseNode = child(parent, "pose");
    if (!poseNode) return;
    XmlNode* rotation = child(poseNode, "rotation");
    if (!rotation) return;
    double w = parseNumber(childText(rotation, "w").c_str(), 1.0);
    double x = parseNumber(childText(rotation, "x").c_str(), 0.0);
    double y = parseNumber(childText(rotation, "y").c_str(), 0.0);
    double z = parseNumber(childText(rotation, "z").c_str(), 0.0);
    if (w == 1.0 && x == 0.0 && y == 0.0 && z == 0.0)
    {
        std::vector<double> values;
        for (XmlNode* node = rotation->first_node(); node && values.size() < 4; node = node->next_sibling())
        {
            std::string text = node->value();
            if (!trim(text).empty()) values.push_back(parseNumber(text.c_str(), 0.0));
        }
        if (values.size() == 4) { w = values[0]; x = values[1]; y = values[2]; z = values[3]; }
    }
    double norm = std::sqrt(w*w + x*x + y*y + z*z);
    if (norm > 1e-9)
    {
        quaternion[0] = w / norm; quaternion[1] = x / norm;
        quaternion[2] = y / norm; quaternion[3] = z / norm;
    }
}

std::string panoramaName(XmlNode* image, int index);

void readPanoramas(XmlNode* root, PagedReader& reader, Document& document)
{
    XmlNode* images = child(root, "images2D");
    if (!images) return;
    static const char* RepresentationNames[] = {
        "sphericalRepresentation", "visualReferenceRepresentation",
        "pinholeRepresentation", "cylindricalRepresentation"
    };
    int index = 0;
    for (XmlNode* image = images->first_node(); image; image = image->next_sibling(), ++index)
    {
        XmlNode* representation = NULL;
        std::string projection;
        for (size_t r = 0; r < sizeof(RepresentationNames) / sizeof(RepresentationNames[0]); ++r)
        {
            representation = child(image, RepresentationNames[r]);
            if (representation) { projection = RepresentationNames[r]; break; }
        }
        if (!representation) continue;
        XmlNode* blob = child(representation, "jpegImage");
        std::string imageType = "jpg";
        if (!blob) { blob = child(representation, "pngImage"); imageType = "png"; }
        if (!blob) continue;
        uint64_t fileOffset = 0, length = 0;
        if (!parseOffset(attribute(blob, "fileOffset"), fileOffset) ||
            !parseCount(attribute(blob, "length"), length)) continue;
        try
        {
            Panorama panorama;
            panorama.id = childText(image, "guid");
            panorama.name = childText(image, "name");
            if (panorama.id.empty()) panorama.id = "image-" + numberText((unsigned long long)index);
            if (panorama.name.empty()) panorama.name = panorama.id;
            panorama.projection = projection;
            panorama.imageType = imageType;
            panorama.width = (int)parseIntegerText(childText(representation, "imageWidth").c_str(), 0);
            panorama.height = (int)parseIntegerText(childText(representation, "imageHeight").c_str(), 0);
            readPoseFields(image, panorama.position, panorama.quaternion);
            panorama.imageData = reader.readBlob(fileOffset, length);
            document.panoramas.push_back(panorama);
        }
        catch (const std::exception& e)
        {
            document.addWarning(std::string("E57 image '") + panoramaName(image, index) + "': " + e.what());
        }
    }
}

std::string panoramaName(XmlNode* image, int index)
{
    std::string name = childText(image, "name");
    return name.empty() ? std::string("image-") + numberText((unsigned long long)index) : name;
}
}

Document openE57(const std::string& path, const ReadOptions& options)
{
    (void)options;
    PagedReader reader(path);
    std::vector<unsigned char> xmlBytes = reader.readXml();
    size_t logicalLength = xmlBytes.size();
    while (logicalLength > 0 && xmlBytes[logicalLength - 1] == 0) --logicalLength;
    std::string text((const char*)&xmlBytes[0], logicalLength);
    if (text.find("<!DOCTYPE") != std::string::npos || text.find("<!ENTITY") != std::string::npos)
        throw PclError(corrupt("E57 DTD/entity declarations are not allowed."));

    std::vector<char> buffer(text.begin(), text.end());
    buffer.push_back('\0');
    rapidxml::xml_document<char> xml;
    xml.parse<rapidxml::parse_declaration_node>(&buffer[0]);
    XmlNode* root = xml.first_node();
    while (root && localName(root) != "e57Root") root = root->next_sibling();
    if (!root) throw PclError(corrupt("E57 XML section has no e57Root element."));

    Document document;
    document.kind = FileKind::E57;
    document.filePath = path;
    document.fileSize = fileLength(path);
    document.metadata["FormatVersion"] = numberText(reader.majorVersion) + "." +
                                         numberText(reader.minorVersion);
    document.metadata["PageSize"] = "1024";
    std::string guid = childText(root, "guid");
    if (!guid.empty()) document.metadata["ProjectGuid"] = guid;

    XmlNode* data3D = child(root, "data3D");
    if (data3D)
    {
        int scanIndex = 0;
        for (XmlNode* scanNode = data3D->first_node(); scanNode; scanNode = scanNode->next_sibling(), ++scanIndex)
        {
            std::string scanGuid = childText(scanNode, "guid");
            std::string scanName = childText(scanNode, "name");
            if (scanGuid.empty()) scanGuid = "scan-" + numberText((unsigned long long)scanIndex);
            if (scanName.empty()) scanName = "Scan " + numberText((unsigned long long)scanIndex);
            uint64_t count = 0, fileOffset = 0;
            E57Layout layout;
            std::string reason;
            XmlNode* points = child(scanNode, "points");
            if (points)
            {
                if (!parseCount(attribute(points, "recordCount"), count))
                    throw PclError(corrupt("E57 recordCount is not a valid count."));
                if (!parseOffset(attribute(points, "fileOffset"), fileOffset))
                    throw PclError(corrupt("E57 fileOffset is not a valid offset."));
                layout = makeLayout(points);
                reason = layout.unsupportedReason;
            }
            else
            {
                XmlNode* countNode = child(scanNode, "pointsRecordCount");
                if (countNode && !parseCount(countNode->value(), count))
                    throw PclError(corrupt("E57 pointsRecordCount is not valid."));
                if (!parseOffset(attribute(scanNode, "fileOffset"), fileOffset))
                    throw PclError(corrupt("E57 fileOffset is not valid."));
                reason = "the scan has no point prototype";
            }
            if (fileOffset && fileOffset >= document.fileSize)
                throw PclError(corrupt("E57 point data offset lies outside the file."));

            ScanPtr scan(new E57PointScan(path, 1024, fileOffset, (long long)count, layout, reason));
            scan->id = scanGuid;
            scan->name = scanName;
            scan->bounds = Bounds();
            XmlNode* boundsNode = child(scanNode, "cartesianBounds");
            if (boundsNode)
            {
                double xmin = parseNumber(childText(boundsNode, "xMinimum").c_str(), 0.0);
                double xmax = parseNumber(childText(boundsNode, "xMaximum").c_str(), 0.0);
                double ymin = parseNumber(childText(boundsNode, "yMinimum").c_str(), 0.0);
                double ymax = parseNumber(childText(boundsNode, "yMaximum").c_str(), 0.0);
                double zmin = parseNumber(childText(boundsNode, "zMinimum").c_str(), 0.0);
                double zmax = parseNumber(childText(boundsNode, "zMaximum").c_str(), 0.0);
                scan->bounds = Bounds(Vec3(xmin, ymin, zmin), Vec3(xmax, ymax, zmax));
            }
            scan->transform = parsePose(scanNode);
            document.scans.push_back(scan);
            if (!reason.empty()) document.addWarning("E57 scan '" + scanName + "': " + reason);
        }
    }

    readPanoramas(root, reader, document);
    document.metadata["Scans"] = numberText((unsigned long long)document.scans.size());
    document.metadata["Panoramas"] = numberText((unsigned long long)document.panoramas.size());
    return document;
}
}
