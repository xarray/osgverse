// PinPoint (.srf / .smf / ScanProject.json) reader, ported from PclIO (MIT)
// src/PclIO/Formats/PinPoint/PinPointDocument.cs, PinPointPackedLayout.cs and
// src/PclIO/Internal/SnappyReader.cs.
//
// Both PclIO data layouts are implemented: the older named-channel table and
// the sectioned layout with a property table and Snappy-compressed channels.
// The Snappy decoder is a minimal raw-stream implementation with an 8 MiB
// copy window; it does not use an external Snappy library. Paths derived from
// manifest strings are checked with safePathCombine. ReadOptions applies the
// PinPoint-specific 5000-unit coordinate plausibility rule; a non-positive
// maxCoordinateMagnitude disables that rule. The shared Scan API copies a
// Document by value, so non-strict dropped-point messages are retained in a
// per-scan warning sink; strict mode raises the same text as a PclError.
//
// This file is C++14/MSVC compatible and uses no C++17 facilities.

#include "PclRead.h"
#include "PclSupport.h"

#include <rapidjson/document.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace pclio
{
namespace
{
const uint64_t MAX_MANIFEST_BYTES = 64ull << 20;
const size_t MAX_SCANS = 100000;
const int MAX_NODE_DEPTH = 8;
const uint64_t MAX_PROPERTY_TABLE_BYTES = 1ull << 20;
const uint64_t PACKED_HEADER_SIZE = 24;
const uint64_t PACKED_ENTRY_SIZE = 20;
const uint64_t MAX_PACKED_SECTIONS = 16;
const uint64_t PACKED_PROPERTY_SECTION = 2;
const uint64_t PACKED_DATA_SECTION = 5;
const uint64_t PACKED_DATA_HEADER_SIZE = 16;
const size_t MAX_NAME_LENGTH = 64;
const size_t BATCH_POINTS = 4096;
const size_t SNAPPY_INPUT_SIZE = 64u << 10;
const size_t SNAPPY_MAX_PREAMBLE_BYTES = 5;
const uint64_t SNAPPY_MAX_WINDOW_BYTES = 8ull << 20;

typedef rapidjson::Value JsonValue;
typedef rapidjson::Document JsonDocument;

std::string corrupt(const std::string& message) { return "Malformed point cloud file: " + message; }
std::string truncated(const std::string& expected)
{
    return "Point cloud file is truncated; expected " + expected + ".";
}
std::string unsupported(const std::string& message)
{
    return "Unsupported point cloud feature: " + message;
}

std::string numberText(long long value)
{
    std::ostringstream out;
    out << value;
    return out.str();
}

std::string numberText(unsigned long long value)
{
    std::ostringstream out;
    out << value;
    return out.str();
}

std::string numberText(double value)
{
    std::ostringstream out;
    out << value;
    return out.str();
}

std::string hexText(unsigned int value)
{
    std::ostringstream out;
    out << "0x" << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << value;
    return out.str();
}

void readRange(std::ifstream& in, uint64_t offset, unsigned char* destination,
               size_t count, const char* what)
{
    if (count == 0) return;
    if (offset > (uint64_t)std::numeric_limits<std::streamoff>::max())
        throw PclError(truncated(what));
    in.clear();
    in.seekg((std::streamoff)offset, std::ios::beg);
    if (!in) throw PclError(truncated(what));
    in.read((char*)destination, (std::streamsize)count);
    if ((size_t)in.gcount() != count) throw PclError(truncated(what));
}

std::vector<unsigned char> readRange(std::ifstream& in, uint64_t offset, size_t count,
                                     const char* what)
{
    std::vector<unsigned char> result(count);
    readRange(in, offset, result.empty() ? NULL : &result[0], count, what);
    return result;
}

std::ifstream openBinary(const std::string& path)
{
    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
    if (!in) throw PclError("Cannot open point cloud file: " + path);
    return in;
}

bool tryProp(const JsonValue& value, const char* name, const JsonValue*& result)
{
    if (value.IsObject() && value.HasMember(name))
    {
        result = &value[name];
        return true;
    }
    result = NULL;
    return false;
}

std::string readText(const JsonValue& value)
{
    const JsonValue* current = &value;
    const JsonValue* inner = NULL;
    if (tryProp(*current, "value", inner)) current = inner;
    if (!current->IsString()) return std::string();
    return std::string(current->GetString(), current->GetStringLength());
}

bool tryCount(const JsonValue& value, const char* name, long long& result)
{
    const JsonValue* member = NULL;
    if (!tryProp(value, name, member)) return false;
    if (!member->IsInt64()) return false;
    long long parsed = member->GetInt64();
    if (parsed < 0) return false;
    result = parsed;
    return true;
}

Transform parseTransform(const JsonValue& element)
{
    Transform result;
    const JsonValue* values = &element;
    const JsonValue* inner = NULL;
    if (tryProp(*values, "value", inner)) values = inner;
    if (!values->IsArray()) return result;

    std::vector<double> m;
    for (JsonValue::ConstValueIterator itr = values->Begin();
         itr != values->End() && m.size() < 16; ++itr)
    {
        if (!itr->IsNumber()) continue;
        double value = itr->GetDouble();
        if (!finite(value)) continue;
        m.push_back(value);
    }
    if (m.size() < 12) return result;

    // PclIO treats 4x4 exactly; all other accepted lengths use the first 12
    // values and append the missing identity row.
    for (int i = 0; i < 16; ++i)
    {
        if (m.size() == 16) result.matrix[i] = m[i];
        else result.matrix[i] = (i < 12) ? m[i] : ((i == 15) ? 1.0 : 0.0);
    }
    result.translation = Vec3(m[3], m[7], m[11]);
    result.hasMatrix = true;
    return result;
}

std::string safeCombineOrThrow(const std::string& base, const std::string& relative)
{
    std::string result;
    std::string error;
    if (!safePathCombine(base, relative, result, &error))
        throw PclError(corrupt(error.empty() ? "invalid project path" : error));
    return result;
}

struct ChannelTable
{
    long long pointsOffset, pointsLength;
    long long colorsOffset, colorsLength;
    long long normalsOffset, normalsLength;
    long long intensitiesOffset, intensitiesLength;
    long long filterOffset, filterLength;
    bool packed;
    long long packedPoints;

    ChannelTable() : pointsOffset(0), pointsLength(0), colorsOffset(0), colorsLength(0),
                     normalsOffset(0), normalsLength(0), intensitiesOffset(0),
                     intensitiesLength(0), filterOffset(0), filterLength(0),
                     packed(false), packedPoints(0) {}

    long long pointCount() const { return packed ? packedPoints : pointsLength / 12; }
    int colorSize() const { return packed ? 3 : 4; }
    bool hasColors() const
    {
        return packed ? (packedPoints > 0 && colorsLength > 0) : colorsLength >= 4;
    }
    bool hasIntensities() const
    {
        return packed ? (packedPoints > 0 && intensitiesLength > 0) : intensitiesLength >= 1;
    }
    bool hasNormals() const
    {
        return packed ? (packedPoints > 0 && normalsLength > 0) : normalsLength >= 12;
    }
    bool hasFilterBits() const
    {
        return packed ? (packedPoints > 0 && filterLength > 0) : false;
    }
};

void assignUnpackedChannel(ChannelTable& table, const std::string& name,
                           uint64_t dataStart, long long length)
{
    int tag = 6;
    int kind = 0; // 0 = ignored, 1 = colours, 2 = normals, 3 = intensities
    std::string lower = lowerCase(name);
    if (lower == "points")
    {
        kind = 4;
    }
    else
    {
        tag = 7;
        if (lower == "colors" || lower == "rgb" || lower == "rgb8") kind = 1;
        else if (lower == "normals") kind = 2;
        else if (startsWith(lower, "intensities") || lower == "intensity") kind = 3;
    }

    if (length < tag) throw PclError(corrupt("channel is shorter than its header tag"));
    long long payload = length - tag;
    long long offset = (long long)(dataStart + (uint64_t)tag);
    if (kind == 4)
    {
        table.pointsOffset = offset;
        table.pointsLength = payload;
    }
    else if (kind == 1)
    {
        table.colorsOffset = offset;
        table.colorsLength = payload;
    }
    else if (kind == 2)
    {
        table.normalsOffset = offset;
        table.normalsLength = payload;
    }
    else if (kind == 3)
    {
        table.intensitiesOffset = offset;
        table.intensitiesLength = payload;
    }
}

uint64_t parseSnappyPreamble(const unsigned char* head, size_t length, size_t& used)
{
    uint64_t result = 0;
    for (size_t i = 0; i < length; ++i)
    {
        // The length is a 32-bit value: the fifth byte may carry four bits only.
        if (i == SNAPPY_MAX_PREAMBLE_BYTES - 1 && head[i] > 0x0F)
            throw PclError(corrupt("compressed stream declares a length above 32 bits"));
        result |= (uint64_t)(head[i] & 0x7F) << (7 * i);
        if (head[i] < 0x80)
        {
            used = i + 1;
            return result;
        }
    }
    throw PclError(truncated("the length at the start of a compressed stream"));
}

uint64_t snappyDeclaredLength(const std::string& path, uint64_t offset,
                              uint64_t compressedLength)
{
    std::ifstream in = openBinary(path);
    if (offset > (uint64_t)std::numeric_limits<std::streamoff>::max())
        throw PclError(truncated("the length at the start of a compressed stream"));
    in.clear();
    in.seekg((std::streamoff)offset, std::ios::beg);
    if (!in) throw PclError(truncated("the length at the start of a compressed stream"));

    unsigned char head[SNAPPY_MAX_PREAMBLE_BYTES];
    size_t want = (size_t)std::min<uint64_t>(SNAPPY_MAX_PREAMBLE_BYTES, compressedLength);
    size_t got = 0;
    if (want)
    {
        in.read((char*)head, (std::streamsize)want);
        got = (size_t)in.gcount();
    }
    size_t used = 0;
    return parseSnappyPreamble(head, got, used);
}

struct PropertyNode;
typedef std::shared_ptr<PropertyNode> PropertyPtr;

struct PropertyNode
{
    enum Kind { Empty, String, Array, Map };
    Kind kind;
    std::string text;
    std::vector<PropertyPtr> array;
    std::map<std::string, PropertyPtr> map;
    PropertyNode() : kind(Empty) {}
};

PropertyPtr parsePropertyNode(const std::vector<unsigned char>& data,
                              size_t& position, int depth)
{
    if (depth > MAX_NODE_DEPTH)
        throw PclError(corrupt("the property table is nested too deeply"));
    if (position >= data.size()) throw PclError(truncated("a property table value"));

    unsigned char tag = data[position++];
    int count = tag & 0x1F;
    PropertyPtr node(new PropertyNode);

    if ((tag & 0xE0) == 0x60)
    {
        if ((size_t)count > data.size() - position)
            throw PclError(truncated("a property table string"));
        node->kind = PropertyNode::String;
        node->text.assign((const char*)&data[position], (size_t)count);
        position += (size_t)count;
    }
    else if ((tag & 0xE0) == 0x80)
    {
        node->kind = PropertyNode::Array;
        node->array.reserve((size_t)count);
        for (int i = 0; i < count; ++i)
            node->array.push_back(parsePropertyNode(data, position, depth + 1));
    }
    else if ((tag & 0xE0) == 0xA0)
    {
        node->kind = PropertyNode::Map;
        for (int i = 0; i < count; ++i)
        {
            PropertyPtr keyNode = parsePropertyNode(data, position, depth + 1);
            if (!keyNode || keyNode->kind != PropertyNode::String)
                throw PclError(corrupt("a property table key is not a string"));
            PropertyPtr valueNode = parsePropertyNode(data, position, depth + 1);
            node->map[keyNode->text] = valueNode;
        }
    }
    else
    {
        throw PclError(unsupported("property table element " + hexText(tag)));
    }
    return node;
}

std::vector<std::string> readChannelNames(const std::vector<unsigned char>& data)
{
    size_t position = 0;
    PropertyPtr root = parsePropertyNode(data, position, 0);
    if (position != data.size()) throw PclError(corrupt("bytes after the property table"));
    if (!root || root->kind != PropertyNode::Map)
        throw PclError(corrupt("the property table has no list of properties"));

    std::map<std::string, PropertyPtr>::const_iterator tableIt = root->map.find("PropertyTable");
    if (tableIt == root->map.end() || !tableIt->second ||
        tableIt->second->kind != PropertyNode::Array)
        throw PclError(corrupt("the property table has no list of properties"));

    std::vector<std::string> names;
    const std::vector<PropertyPtr>& properties = tableIt->second->array;
    for (size_t i = 0; i < properties.size(); ++i)
    {
        PropertyPtr property = properties[i];
        if (!property || property->kind != PropertyNode::Map)
            throw PclError(corrupt("a property of the property table has no name"));
        std::map<std::string, PropertyPtr>::const_iterator nameIt = property->map.find("name");
        if (nameIt == property->map.end() || !nameIt->second ||
            nameIt->second->kind != PropertyNode::Map)
            throw PclError(corrupt("a property of the property table has no name"));
        std::map<std::string, PropertyPtr>::const_iterator valueIt =
            nameIt->second->map.find("value");
        if (valueIt == nameIt->second->map.end() || !valueIt->second ||
            valueIt->second->kind != PropertyNode::String)
            throw PclError(corrupt("a property of the property table has no name"));
        names.push_back(valueIt->second->text);
    }
    return names;
}

int elementSizeForChannel(const std::string& name)
{
    // Channel names in the packed layout are case-sensitive.
    if (name == "Points") return 12;
    if (name == "RGB8") return 3;
    if (name == "Intensities8") return 1;
    if (name == "FilterBits") return 1;
    if (name == "Normals") return 12;
    return 0;
}

bool tryReadPackedLayout(const std::string& path, uint64_t fileSize, ChannelTable& table)
{
    if (fileSize < PACKED_HEADER_SIZE) return false;
    std::ifstream in = openBinary(path);
    std::vector<unsigned char> header = readRange(in, 0, (size_t)PACKED_HEADER_SIZE,
                                                  "the sectioned file header");
    if (readU64(&header[8]) != 1) return false;
    uint64_t sectionCount = readU64(&header[16]);
    if (sectionCount == 0 || sectionCount > MAX_PACKED_SECTIONS) return false;

    uint64_t tableEnd = PACKED_HEADER_SIZE + sectionCount * PACKED_ENTRY_SIZE;
    if (fileSize < tableEnd) throw PclError(truncated("the section table"));
    std::vector<unsigned char> entries = readRange(in, PACKED_HEADER_SIZE,
        (size_t)(sectionCount * PACKED_ENTRY_SIZE), "the section table");

    uint64_t next = tableEnd;
    uint64_t propertyOffset = 0, propertyLength = 0;
    uint64_t dataOffset = 0, dataLength = 0;
    bool haveProperty = false, haveData = false;
    for (uint64_t i = 0; i < sectionCount; ++i)
    {
        const unsigned char* entry = &entries[(size_t)(i * PACKED_ENTRY_SIZE)];
        uint32_t id = readU32(entry);
        uint64_t offset = readU64(entry + 4);
        uint64_t length = readU64(entry + 12);

        if (offset != next)
            throw PclError(corrupt("the sections of a point data file are not contiguous"));
        if (length > fileSize - next) throw PclError(truncated("section data"));
        next += length;

        if (id == PACKED_PROPERTY_SECTION)
        {
            if (haveProperty) throw PclError(corrupt("duplicate property table"));
            haveProperty = true;
            propertyOffset = offset;
            propertyLength = length;
        }
        else if (id == PACKED_DATA_SECTION)
        {
            if (haveData) throw PclError(corrupt("duplicate data section"));
            haveData = true;
            dataOffset = offset;
            dataLength = length;
        }
    }
    if (next != fileSize)
        throw PclError(corrupt("bytes after the last section of a point data file"));
    if (!haveProperty || !haveData)
        throw PclError(corrupt("the property table or the data section is missing"));
    if (propertyLength > MAX_PROPERTY_TABLE_BYTES)
        throw PclError(corrupt("the property table is unreasonably large"));

    std::vector<unsigned char> propertyBytes = readRange(in, propertyOffset,
        (size_t)propertyLength, "the property table");
    std::vector<std::string> names = readChannelNames(propertyBytes);

    if (dataLength < PACKED_DATA_HEADER_SIZE)
        throw PclError(truncated("the data section header"));
    std::vector<unsigned char> dataHeader = readRange(in, dataOffset,
        (size_t)PACKED_DATA_HEADER_SIZE, "the data section header");
    if (readU64(&dataHeader[0]) != 0)
        throw PclError(unsupported("a point data section with a non-zero header value"));
    uint64_t declaredPoints = readU64(&dataHeader[8]);
    if (declaredPoints > (uint64_t)(std::numeric_limits<long long>::max() / 16))
        throw PclError(corrupt("the point count is unreasonably large"));

    ChannelTable result;
    result.packed = true;
    result.packedPoints = (long long)declaredPoints;

    uint64_t position = PACKED_DATA_HEADER_SIZE;
    std::set<std::string> seen;
    for (size_t i = 0; i < names.size(); ++i)
    {
        const std::string& name = names[i];
        std::string streamError = "the stream of channel '" + name + "'";
        if (dataLength - position < 8) throw PclError(truncated(streamError.c_str()));
        std::vector<unsigned char> lengthBytes = readRange(in, dataOffset + position, 8,
                                                           streamError.c_str());
        uint64_t streamLength = readU64(&lengthBytes[0]);
        position += 8;
        if (streamLength > dataLength - position) throw PclError(truncated(streamError.c_str()));
        uint64_t streamOffset = dataOffset + position;
        position += streamLength;

        int sizePerPoint = elementSizeForChannel(name);
        if (sizePerPoint == 0) continue;
        if (!seen.insert(name).second)
            throw PclError(corrupt("channel '" + name + "' is listed twice"));

        uint64_t expected = declaredPoints * (uint64_t)sizePerPoint;
        uint64_t decoded = snappyDeclaredLength(path, streamOffset, streamLength);
        if (decoded != expected)
        {
            std::string message = "channel '" + name + "' holds " +
                numberText((unsigned long long)decoded) + " bytes, not " +
                numberText((long long)sizePerPoint) + " per point for " +
                numberText((unsigned long long)declaredPoints) + " points";
            throw PclError(corrupt(message));
        }

        long long compressed = (long long)streamLength;
        long long offsetValue = (long long)streamOffset;
        if (name == "Points")
        {
            result.pointsOffset = offsetValue;
            result.pointsLength = compressed;
        }
        else if (name == "RGB8")
        {
            result.colorsOffset = offsetValue;
            result.colorsLength = compressed;
        }
        else if (name == "FilterBits")
        {
            result.filterOffset = offsetValue;
            result.filterLength = compressed;
        }
        else if (name == "Normals")
        {
            result.normalsOffset = offsetValue;
            result.normalsLength = compressed;
        }
        else
        {
            result.intensitiesOffset = offsetValue;
            result.intensitiesLength = compressed;
        }
    }
    if (position != dataLength)
        throw PclError(corrupt("bytes after the last channel of a point data section"));
    if (result.pointsLength == 0 && declaredPoints > 0)
        throw PclError(corrupt("the point data file has no Points channel"));

    table = result;
    return true;
}

bool tryReadChannelTable(const std::string& path, ChannelTable& table)
{
    uint64_t fileSize = fileLength(path);
    if (fileSize < 22) return false;
    std::ifstream in = openBinary(path);
    std::vector<unsigned char> head = readRange(in, 0, 22, "the point data file header");
    if (readU32(&head[12]) == 6 && std::memcmp(&head[16], "Points", 6) == 0)
    {
        ChannelTable result;
        uint64_t position = 12;
        while (position + 16 < fileSize)
        {
            std::vector<unsigned char> nameLengthBytes = readRange(in, position, 4,
                                                                   "a channel name length");
            int64_t nameLength = (int64_t)readU32(&nameLengthBytes[0]);
            position += 4;
            if (nameLength <= 0 || nameLength > (int64_t)MAX_NAME_LENGTH ||
                position + (uint64_t)nameLength + 12 > fileSize) break;

            std::vector<unsigned char> nameBytes = readRange(in, position,
                (size_t)nameLength, "a channel name");
            std::string name((const char*)&nameBytes[0], (size_t)nameLength);
            position += (uint64_t)nameLength;

            std::vector<unsigned char> entry = readRange(in, position, 12,
                                                          "a channel entry");
            position += 12;
            int64_t length = (int64_t)readU64(&entry[4]);
            uint64_t dataStart = position;
            if (length < 0 || (uint64_t)length > fileSize - dataStart)
                throw PclError(truncated((name + " channel data").c_str()));
            assignUnpackedChannel(result, name, dataStart, length);
            position = dataStart + (uint64_t)length;
        }
        table = result;
        return true;
    }
    return tryReadPackedLayout(path, fileSize, table);
}

bool readTableOrWarn(Document& document, const std::string& scanName,
                     const std::string& binPath, ChannelTable& table)
{
    if (binPath.empty()) return false;
    try
    {
        if (!tryReadChannelTable(binPath, table))
        {
            document.warnings.push_back("Scan '" + scanName +
                "': the point data file has no recognised channel layout; "
                "its points cannot be read.");
            return false;
        }
        return true;
    }
    catch (const PclError& error)
    {
        document.warnings.push_back("Scan '" + scanName + "': " + error.what());
        return false;
    }
}

class BinIndex
{
public:
    struct Entry
    {
        std::string name;
        std::string path;
        size_t rank;
        Entry() : rank(0) {}
        Entry(const std::string& n, const std::string& p, size_t r) : name(n), path(p), rank(r) {}
    };

    explicit BinIndex(const std::vector<std::string>& paths)
    {
        _entries.reserve(paths.size());
        for (size_t i = 0; i < paths.size(); ++i)
            _entries.push_back(Entry(lowerCase(fileNameOf(paths[i])), paths[i], i));
        struct EntryLess
        {
            bool operator()(const Entry& a, const Entry& b) const
            {
                if (a.name != b.name) return a.name < b.name;
                return a.rank < b.rank;
            }
        };
        std::sort(_entries.begin(), _entries.end(), EntryLess());
    }

    std::string firstWithPrefix(const std::string& prefix)
    {
        std::string key = lowerCase(prefix);
        std::map<std::string, std::string>::const_iterator cached = _answers.find(key);
        if (cached != _answers.end()) return cached->second;

        size_t lo = 0, hi = _entries.size();
        while (lo < hi)
        {
            size_t mid = lo + (hi - lo) / 2;
            if (_entries[mid].name < key) lo = mid + 1;
            else hi = mid;
        }
        std::string best;
        size_t bestRank = std::numeric_limits<size_t>::max();
        for (size_t i = lo; i < _entries.size() &&
             startsWith(_entries[i].name, key); ++i)
        {
            if (_entries[i].rank < bestRank)
            {
                bestRank = _entries[i].rank;
                best = _entries[i].path;
            }
        }
        _answers[key] = best;
        return best;
    }

private:
    std::vector<Entry> _entries;
    std::map<std::string, std::string> _answers;
};

std::string findScanBin(const std::string& dataDir, const std::string& name,
                        const std::string& hash, std::shared_ptr<BinIndex>& binIndex)
{
    if (name.empty()) return std::string();
    std::string relative = name + "_" + hash + "/" + name + ".bin";
    std::string candidate;
    std::string error;
    if (!safePathCombine(dataDir, relative, candidate, &error))
        throw PclError(corrupt(error.empty() ? "invalid scan path" : error));
    if (fileExists(candidate)) return candidate;

    if (!binIndex) binIndex.reset(new BinIndex(listFiles(dataDir, ".bin", 8, 100000)));
    return binIndex->firstWithPrefix(name);
}

class ChannelReader
{
public:
    virtual ~ChannelReader() {}
    virtual void readExact(unsigned char* destination, size_t count, const char* what) = 0;
    virtual bool hasExtraData() = 0;
};

class FileChannel : public ChannelReader
{
public:
    FileChannel(const std::string& path, uint64_t offset, uint64_t length)
        : _in(openBinary(path)), _remaining(length)
    {
        if (offset > (uint64_t)std::numeric_limits<std::streamoff>::max())
            throw PclError(truncated("channel data"));
        _in.clear();
        _in.seekg((std::streamoff)offset, std::ios::beg);
        if (!_in) throw PclError(truncated("channel data"));
    }

    virtual void readExact(unsigned char* destination, size_t count, const char* what)
    {
        if (count == 0) return;
        if ((uint64_t)count > _remaining) throw PclError(truncated(what));
        _in.read((char*)destination, (std::streamsize)count);
        if ((size_t)_in.gcount() != count) throw PclError(truncated(what));
        _remaining -= (uint64_t)count;
    }

    virtual bool hasExtraData() { return _remaining != 0; }

private:
    std::ifstream _in;
    uint64_t _remaining;
};

class SnappyChannel : public ChannelReader
{
public:
    SnappyChannel(const std::string& path, uint64_t offset, uint64_t compressedLength)
        : _in(openBinary(path)), _input(SNAPPY_INPUT_SIZE), _window(), _sourceLeft(0),
          _declaredLength(0), _produced(0), _literalLeft(0), _copyLeft(0),
          _copyOffset(0), _inputPos(0), _inputEnd(0), _windowMask(0)
    {
        if (offset > (uint64_t)std::numeric_limits<std::streamoff>::max())
            throw PclError(truncated("the length at the start of a compressed stream"));
        _in.clear();
        _in.seekg((std::streamoff)offset, std::ios::beg);
        if (!_in) throw PclError(truncated("the length at the start of a compressed stream"));

        unsigned char head[SNAPPY_MAX_PREAMBLE_BYTES];
        size_t want = (size_t)std::min<uint64_t>(SNAPPY_MAX_PREAMBLE_BYTES, compressedLength);
        size_t got = 0;
        if (want)
        {
            _in.read((char*)head, (std::streamsize)want);
            got = (size_t)_in.gcount();
        }
        size_t used = 0;
        _declaredLength = parseSnappyPreamble(head, got, used);

        uint64_t windowSize = 1;
        while (windowSize < _declaredLength && windowSize < SNAPPY_MAX_WINDOW_BYTES)
            windowSize <<= 1;
        _window.assign((size_t)windowSize, 0);
        _windowMask = (size_t)windowSize - 1;

        _sourceLeft = compressedLength - (uint64_t)got;
        if (got > used)
            std::memcpy(&_input[0], head + used, got - used);
        _inputPos = 0;
        _inputEnd = got - used;
    }

    virtual void readExact(unsigned char* destination, size_t count, const char* what)
    {
        size_t written = 0;
        while (written < count)
        {
            if (_literalLeft > 0)
            {
                if (_inputPos == _inputEnd) refill();
                size_t available = _inputEnd - _inputPos;
                size_t n = std::min(std::min(count - written, (size_t)_literalLeft), available);
                std::memcpy(destination + written, &_input[_inputPos], n);
                storeInWindow(&_input[_inputPos], n);
                _inputPos += n;
                _literalLeft -= (uint64_t)n;
                _produced += (uint64_t)n;
                written += n;
            }
            else if (_copyLeft > 0)
            {
                int n = (int)std::min(count - written, (size_t)_copyLeft);
                for (int i = 0; i < n; ++i)
                {
                    size_t source = (size_t)((_produced - (uint64_t)_copyOffset) &
                                             (uint64_t)_windowMask);
                    size_t target = (size_t)(_produced & (uint64_t)_windowMask);
                    unsigned char value = _window[source];
                    _window[target] = value;
                    destination[written + (size_t)i] = value;
                    ++_produced;
                }
                _copyLeft -= n;
                written += (size_t)n;
            }
            else if (!nextElement())
            {
                throw PclError(truncated(what));
            }
        }
    }

    virtual bool hasExtraData()
    {
        if (_produced < _declaredLength) return true;
        if (_inputPos != _inputEnd || _sourceLeft != 0)
            throw PclError(corrupt("compressed data continues after the declared length"));
        return false;
    }

private:
    void refill()
    {
        if (_sourceLeft == 0) throw PclError(truncated("more compressed data"));
        size_t want = (size_t)std::min<uint64_t>((uint64_t)SNAPPY_INPUT_SIZE, _sourceLeft);
        _in.read((char*)&_input[0], (std::streamsize)want);
        size_t got = (size_t)_in.gcount();
        if (got == 0) throw PclError(truncated("compressed data"));
        _inputPos = 0;
        _inputEnd = got;
        _sourceLeft -= (uint64_t)got;
    }

    unsigned char nextByte()
    {
        if (_inputPos == _inputEnd) refill();
        return _input[_inputPos++];
    }

    void storeInWindow(const unsigned char* data, size_t count)
    {
        size_t position = (size_t)(_produced & (uint64_t)_windowMask);
        size_t first = std::min(count, _window.size() - position);
        if (first) std::memcpy(&_window[position], data, first);
        if (first < count) std::memcpy(&_window[0], data + first, count - first);
    }

    bool nextElement()
    {
        uint64_t remaining = _declaredLength - _produced;
        if (remaining == 0)
        {
            if (_inputPos != _inputEnd || _sourceLeft != 0)
                throw PclError(corrupt("compressed data continues after the declared length"));
            return false;
        }

        unsigned char tag = nextByte();
        if ((tag & 3) == 0)
        {
            uint64_t length = (uint64_t)(tag >> 2);
            if (length >= 60)
            {
                int extra = (int)length - 59;
                length = 0;
                for (int i = 0; i < extra; ++i)
                    length |= (uint64_t)nextByte() << (8 * i);
            }
            ++length;
            if (length > remaining)
                throw PclError(corrupt("a literal runs past the declared length"));
            _literalLeft = length;
            return true;
        }

        int copyLength = 0;
        uint64_t offset = 0;
        switch (tag & 3)
        {
        case 1:
            copyLength = 4 + ((tag >> 2) & 7);
            offset = ((uint64_t)(tag >> 5) << 8) | (uint64_t)nextByte();
            break;
        case 2:
            copyLength = 1 + (tag >> 2);
            {
                uint64_t low = (uint64_t)nextByte();
                uint64_t high = (uint64_t)nextByte();
                offset = low | (high << 8);
            }
            break;
        default:
            copyLength = 1 + (tag >> 2);
            for (int i = 0; i < 4; ++i)
                offset |= (uint64_t)nextByte() << (8 * i);
            break;
        }

        if (offset == 0 || offset > _produced)
            throw PclError(corrupt("a copy reaches before the start of the data"));
        if (offset > (uint64_t)_window.size())
        {
            std::string message = "a compressed stream copies from more than " +
                numberText((unsigned long long)_window.size()) +
                " bytes back; the decoder keeps at most " +
                numberText((unsigned long long)SNAPPY_MAX_WINDOW_BYTES) + " bytes";
            throw PclError(unsupported(message));
        }
        if ((uint64_t)copyLength > remaining)
            throw PclError(corrupt("a copy runs past the declared length"));
        _copyLeft = copyLength;
        _copyOffset = (uint32_t)offset;
        return true;
    }

    std::ifstream _in;
    std::vector<unsigned char> _input;
    std::vector<unsigned char> _window;
    uint64_t _sourceLeft, _declaredLength, _produced, _literalLeft;
    int _copyLeft;
    uint32_t _copyOffset;
    size_t _inputPos, _inputEnd, _windowMask;
};

std::unique_ptr<ChannelReader> createChannel(const std::string& path,
                                             const ChannelTable& table,
                                             long long offset, long long length,
                                             bool present)
{
    if (!present || length <= 0 || offset < 0) return std::unique_ptr<ChannelReader>();
    if (table.packed)
        return std::unique_ptr<ChannelReader>(new SnappyChannel(path, (uint64_t)offset,
                                                                (uint64_t)length));
    return std::unique_ptr<ChannelReader>(new FileChannel(path, (uint64_t)offset,
                                                          (uint64_t)length));
}

struct WarningState
{
    std::vector<std::string> messages;
};

void addReadWarning(const std::shared_ptr<WarningState>& state, const std::string& message)
{
    if (!state) return;
    if (std::find(state->messages.begin(), state->messages.end(), message) == state->messages.end())
        state->messages.push_back(message);
}

class PinPointScan : public Scan
{
public:
    PinPointScan(const std::string& id, const std::string& name, long long pointCount,
                 const Transform& transform, const std::string& binPath,
                 bool hasTable, const ChannelTable& table,
                 const std::shared_ptr<WarningState>& warnings)
        : _binPath(binPath), _hasTable(hasTable), _table(table), _warnings(warnings)
    {
        this->id = id;
        this->name = name;
        this->pointCount = pointCount;
        this->transform = transform;
        if (hasTable)
        {
            hasColors = table.hasColors();
            hasNormals = table.hasNormals();
            hasIntensities = table.hasIntensities();
        }
    }

    virtual void readPoints(std::vector<Point>& result, const ReadOptions& options) const
    {
        if (_binPath.empty()) return;
        if (!_hasTable)
            throw PclError(unsupported("point data file without a recognised channel layout"));

        const ChannelTable& table = _table;
        long long pointTotal = table.pointCount();
        long long targetCount = 0;
        if (options.maxPoints >= 0) targetCount = options.maxPoints;
        else if (pointCount > 0) targetCount = pointCount;
        else targetCount = std::numeric_limits<long long>::max();
        if (targetCount <= 0) return;

        unsigned long long step = options.subsampleStep ? (unsigned long long)options.subsampleStep : 1ull;
        bool skipFiltered = options.excludeFilteredPoints && table.hasFilterBits();
        bool hasLimit = finite(options.maxCoordinateMagnitude) && options.maxCoordinateMagnitude > 0.0;
        double limit = options.maxCoordinateMagnitude;
        int colorSize = table.colorSize();

        long long colorTotal = 0, normalTotal = 0, intensityTotal = 0;
        if (table.hasColors()) colorTotal = table.packed ? pointTotal : table.colorsLength / colorSize;
        if (table.hasNormals()) normalTotal = table.packed ? pointTotal : table.normalsLength / 12;
        if (table.hasIntensities())
            intensityTotal = table.packed ? pointTotal : table.intensitiesLength;

        std::unique_ptr<ChannelReader> points = createChannel(_binPath, table,
            table.pointsOffset, table.pointsLength, pointTotal > 0);
        std::unique_ptr<ChannelReader> colors = createChannel(_binPath, table,
            table.colorsOffset, table.colorsLength, colorTotal > 0);
        std::unique_ptr<ChannelReader> normals = createChannel(_binPath, table,
            table.normalsOffset, table.normalsLength, normalTotal > 0);
        std::unique_ptr<ChannelReader> intensities = createChannel(_binPath, table,
            table.intensitiesOffset, table.intensitiesLength, intensityTotal > 0);
        std::unique_ptr<ChannelReader> filters = createChannel(_binPath, table,
            table.filterOffset, table.filterLength, skipFiltered);

        std::vector<unsigned char> pointBytes(BATCH_POINTS * 12);
        std::vector<unsigned char> colorBytes(BATCH_POINTS * (size_t)colorSize);
        std::vector<unsigned char> normalBytes(BATCH_POINTS * 12);
        std::vector<unsigned char> intensityBytes(BATCH_POINTS);
        std::vector<unsigned char> filterBytes(BATCH_POINTS);

        long long yielded = 0, start = 0, visited = 0;
        long long droppedNonFinite = 0, droppedOutOfRange = 0;

        for (; start < pointTotal && yielded < targetCount; start += (long long)BATCH_POINTS)
        {
            int count = (int)std::min<long long>((long long)BATCH_POINTS, pointTotal - start);
            if (points) points->readExact(&pointBytes[0], (size_t)count * 12, "Points channel data");

            int colorCount = 0, normalCount = 0, intensityCount = 0;
            if (colors) colorCount = (int)clampCount(colorTotal - start, 0, count);
            if (normals) normalCount = (int)clampCount(normalTotal - start, 0, count);
            if (intensities) intensityCount = (int)clampCount(intensityTotal - start, 0, count);
            if (colorCount > 0)
                colors->readExact(&colorBytes[0], (size_t)colorCount * (size_t)colorSize,
                                  "RGB8 channel data");
            if (normalCount > 0)
                normals->readExact(&normalBytes[0], (size_t)normalCount * 12, "Normals channel data");
            if (intensityCount > 0)
                intensities->readExact(&intensityBytes[0], (size_t)intensityCount,
                                       "Intensities8 channel data");
            if (filters) filters->readExact(&filterBytes[0], (size_t)count, "FilterBits channel data");

            for (int j = 0; j < count && yielded < targetCount; ++j)
            {
                ++visited;
                unsigned long long visitedIndex = (unsigned long long)(start + (long long)j);
                if (step > 1 && visitedIndex % step != 0) continue;
                if (filters && filterBytes[(size_t)j] != 0) continue;

                const unsigned char* record = &pointBytes[(size_t)j * 12];
                float fx = readF32(record);
                float fy = readF32(record + 4);
                float fz = readF32(record + 8);
                if (!finite((double)fx) || !finite((double)fy) || !finite((double)fz))
                {
                    ++droppedNonFinite;
                    continue;
                }
                if (hasLimit && (std::fabs((double)fx) > limit || std::fabs((double)fy) > limit ||
                                 std::fabs((double)fz) > limit))
                {
                    ++droppedOutOfRange;
                    continue;
                }

                Point point;
                point.position = Vec3((double)fx, (double)fy, (double)fz);
                if (options.applyTransform) point.position = transform.apply(point.position);

                if (j < colorCount)
                {
                    size_t offset = (size_t)j * (size_t)colorSize;
                    point.color = Color(colorBytes[offset], colorBytes[offset + 1],
                                        colorBytes[offset + 2]);
                    point.hasColor = true;
                }
                if (j < intensityCount)
                {
                    point.intensity = (float)intensityBytes[(size_t)j] / 255.0f;
                    point.hasIntensity = true;
                }
                if (j < normalCount)
                {
                    const unsigned char* n = &normalBytes[(size_t)j * 12];
                    float nx = readF32(n), ny = readF32(n + 4), nz = readF32(n + 8);
                    if (finite((double)nx) && finite((double)ny) && finite((double)nz) &&
                        (nx != 0.0f || ny != 0.0f || nz != 0.0f))
                    {
                        point.normal = Vec3((double)nx, (double)ny, (double)nz);
                        if (options.applyTransform) point.normal = transform.applyVector(point.normal);
                        point.hasNormal = true;
                    }
                }

                point.index = (uint64_t)yielded;
                result.push_back(point);
                ++yielded;
            }
        }

        if (table.packed && start >= pointTotal)
        {
            ChannelReader* streams[5] = { points.get(), colors.get(), normals.get(),
                                          intensities.get(), filters.get() };
            for (size_t i = 0; i < 5; ++i)
                if (streams[i] && streams[i]->hasExtraData())
                    throw PclError(corrupt("a compressed channel holds more data than it declares"));
        }

        if (visited >= pointTotal)
            reportDropped(options, hasLimit, limit, droppedNonFinite, droppedOutOfRange);
    }

private:
    static long long clampCount(long long value, long long low, long long high)
    {
        if (value < low) return low;
        if (value > high) return high;
        return value;
    }

    void reportDropped(const ReadOptions& options, bool hasLimit, double limit,
                       long long nonFinite, long long outOfRange) const
    {
        if (nonFinite == 0 && outOfRange == 0) return;
        std::string message;
        if (!hasLimit)
        {
            message = "The coordinate plausibility rule dropped " + numberText(nonFinite) +
                      " points with non-finite coordinates.";
        }
        else
        {
            message = "The coordinate plausibility rule dropped " +
                      numberText(nonFinite + outOfRange) + " points (" +
                      numberText(nonFinite) + " with non-finite coordinates, " +
                      numberText(outOfRange) + " beyond the magnitude limit of " +
                      numberText(limit) + ").";
        }
        if (options.strict) throw PclError(corrupt(message));
        addReadWarning(_warnings, message);
    }

    std::string _binPath;
    bool _hasTable;
    ChannelTable _table;
    std::shared_ptr<WarningState> _warnings;
};

void setScanCapabilities(const ScanPtr& scan, bool hasTable, const ChannelTable& table)
{
    if (!hasTable) return;
    scan->hasColors = table.hasColors();
    scan->hasNormals = table.hasNormals();
    scan->hasIntensities = table.hasIntensities();
}
} // namespace

Document openPinPoint(const std::string& path, const ReadOptions& options)
{
    (void)options;

    bool isDirectory = directoryExists(path);
    std::string rootDir = isDirectory ? path : directoryOf(path);
    std::string manifestPath = path;
    if (isDirectory)
    {
        manifestPath = joinPath(path, "ScanProject.json");
        if (!fileExists(manifestPath))
        {
            std::vector<std::string> smfFiles = listFiles(path, ".smf", 0, 100000);
            std::vector<std::string> srfFiles = listFiles(path, ".srf", 0, 100000);
            if (!smfFiles.empty()) manifestPath = smfFiles[0];
            else if (!srfFiles.empty()) manifestPath = srfFiles[0];
        }
    }
    else if (endsWithIgnoreCase(path, ".srf"))
    {
        std::string sidecar = joinPath(path + ".data", "ScanProject.json");
        if (fileExists(sidecar)) manifestPath = sidecar;
    }
    if (!fileExists(manifestPath)) throw PclError("PinPoint manifest file not found.");

    uint64_t manifestSize = fileLength(manifestPath);
    if (manifestSize > MAX_MANIFEST_BYTES)
        throw PclError(corrupt("PinPoint manifest is unreasonably large"));

    std::string text = readTextFile(manifestPath, (size_t)MAX_MANIFEST_BYTES);
    size_t textOffset = startsWith(text, "\xEF\xBB\xBF") ? 3 : 0;
    JsonDocument json;
    json.Parse<rapidjson::kParseValidateEncodingFlag>(text.c_str() + textOffset,
                                                      text.size() - textOffset);
    if (json.HasParseError()) throw PclError(corrupt("PinPoint manifest is not valid JSON"));

    std::string projectName = stemName(path);
    const JsonValue* header = NULL;
    if (tryProp(json, "ProjectHeader", header))
    {
        const JsonValue* nameValue = NULL;
        if (tryProp(*header, "projectName", nameValue))
        {
            std::string headerName = readText(*nameValue);
            if (!headerName.empty()) projectName = headerName;
        }
    }

    Document document;
    document.kind = FileKind::PinPoint;
    document.filePath = path;
    document.fileSize = manifestSize;
    document.metadata["ProjectName"] = projectName;

    std::shared_ptr<WarningState> warningState(new WarningState);
    const JsonValue* positions = NULL;
    const JsonValue* dataObjects = NULL;

    if (tryProp(json, "ScanPositions", positions) && positions->IsArray())
    {
        std::string projectDataDir = safeCombineOrThrow(rootDir,
            projectName + ".srf.data/PointClouds/Input");
        if (!directoryExists(projectDataDir))
            projectDataDir = joinPath(rootDir, "PointClouds/Input");

        std::shared_ptr<BinIndex> binIndex;
        for (JsonValue::ConstValueIterator itr = positions->Begin();
             itr != positions->End(); ++itr)
        {
            const JsonValue& position = *itr;
            const JsonValue* scanHeader = NULL;
            if (!tryProp(position, "ScanPosHeader", scanHeader)) scanHeader = &position;

            std::string name, hash;
            const JsonValue* member = NULL;
            if (tryProp(*scanHeader, "name", member)) name = readText(*member);
            else if (tryProp(*scanHeader, "Name", member)) name = readText(*member);
            if (tryProp(*scanHeader, "hash", member)) hash = readText(*member);
            else if (tryProp(*scanHeader, "Id", member)) hash = readText(*member);

            Transform transform;
            const JsonValue* sop = NULL;
            if (tryProp(*scanHeader, "sop", sop)) transform = parseTransform(*sop);

            std::string binPath = findScanBin(projectDataDir, name, hash, binIndex);
            ChannelTable table;
            bool hasTable = readTableOrWarn(document, name, binPath, table);

            long long pointCount = 0;
            if (!tryCount(position, "Count", pointCount) &&
                !tryCount(*scanHeader, "Count", pointCount) && hasTable)
                pointCount = table.pointCount();

            if (binPath.empty())
                document.warnings.push_back("Scan '" + name + "': point data file not found.");

            if (document.scans.size() >= MAX_SCANS)
                throw PclError(corrupt("PinPoint manifest lists too many scans"));
            ScanPtr scan(new PinPointScan(hash, name, pointCount, transform, binPath,
                                          hasTable, table, warningState));
            setScanCapabilities(scan, hasTable, table);
            document.scans.push_back(scan);
        }
    }
    else if (tryProp(json, "DataObjects", dataObjects) && dataObjects->IsArray())
    {
        std::string smfDataDir = safeCombineOrThrow(rootDir, projectName + ".smf.data");
        if (!directoryExists(smfDataDir)) smfDataDir = rootDir;

        for (JsonValue::ConstValueIterator itr = dataObjects->Begin();
             itr != dataObjects->End(); ++itr)
        {
            const JsonValue& dataObject = *itr;
            std::string objectHash;
            const JsonValue* member = NULL;
            if (tryProp(dataObject, "HashId", member)) objectHash = readText(*member);

            std::string binPath;
            if (!objectHash.empty())
            {
                std::string candidate = safeCombineOrThrow(smfDataDir, objectHash + ".bin");
                if (fileExists(candidate)) binPath = candidate;
            }

            const JsonValue* locations = NULL;
            if (!tryProp(dataObject, "Locations", locations) || !locations->IsArray()) continue;
            for (JsonValue::ConstValueIterator locItr = locations->Begin();
                 locItr != locations->End(); ++locItr)
            {
                const JsonValue& location = *locItr;
                std::string locationHash;
                if (tryProp(location, "HashId", member)) locationHash = readText(*member);

                Transform transform;
                const JsonValue* pose = NULL;
                if (tryProp(location, "Pose", pose)) transform = parseTransform(*pose);

                if (binPath.empty())
                    document.warnings.push_back("Location '" + locationHash +
                                                "': point data file not found.");
                ChannelTable table;
                bool hasTable = readTableOrWarn(document, locationHash, binPath, table);
                long long pointCount = hasTable ? table.pointCount() : 0;

                if (document.scans.size() >= MAX_SCANS)
                    throw PclError(corrupt("PinPoint manifest lists too many scans"));
                ScanPtr scan(new PinPointScan(locationHash, locationHash, pointCount,
                                              transform, binPath, hasTable, table,
                                              warningState));
                setScanCapabilities(scan, hasTable, table);
                document.scans.push_back(scan);
            }
        }
    }

    return document;
}
} // namespace pclio
