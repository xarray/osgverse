// Leica LGS / LGSx / PTG readers, ported from PclIO (MIT) sources:
// src/PclIO/Formats/Leica/LegacyLgsScan.cs, LgsxDocument.cs and Formats/Ptg/*.cs.
// Only the format logic is ported; the shared point model comes from PclTypes.h.
// LGSx honors the Blocks range and MaxDegreeOfParallelism options; the v22
// 96-bit Morton code uses a small byte-array type instead of UInt128, and
// legacy LGS points ignore applyTransform just as the original reader does.
// LGSx channel flags, point counts and incomplete-data warnings are collected
// eagerly when the document opens (the shared Scan API has no lazy metadata);
// strict mode still raises the same warning text as a PclError while reading.
// Paths in a PTG index are checked lexically; symlinks are not resolved.
// This file is C++14/MSVC compatible and uses no C++17 facilities.

#include "PclRead.h"
#include "PclSupport.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace pclio
{
namespace
{
const char* const LEGACY_UNSUPPORTED_MESSAGE =
    "The Leica LGS point encoding or data mask is unsupported. Convert the project to LGSx to read its points.";

std::string corrupt(const std::string& message) { return "Malformed point cloud file: " + message; }
std::string truncated(const std::string& expected)
{
    return "Point cloud file is truncated; expected " + expected + ".";
}
std::string unsupported(const std::string& message) { return "Unsupported point cloud feature: " + message; }

std::string numberText(long long value)
{
    std::ostringstream out;
    out << value;
    return out.str();
}

std::string hexText(unsigned int value)
{
    std::ostringstream out;
    out << "0x" << std::hex << std::uppercase << value;
    return out.str();
}

bool asciiMatch(const unsigned char* data, const char* text, size_t length)
{
    return std::memcmp(data, text, length) == 0;
}

bool equalsIgnoreCase(const std::string& value, const char* other)
{
    return lowerCase(value) == lowerCase(std::string(other));
}

bool startsWithIgnoreCase(const std::string& value, const char* prefix)
{
    std::string a = lowerCase(value), b = lowerCase(std::string(prefix));
    return startsWith(a, b);
}

unsigned int subsampleStep(const ReadOptions& options)
{
    unsigned int step = options.subsampleStep == 0 ? 1u : options.subsampleStep;
    return step > (unsigned int)std::numeric_limits<int>::max() ?
        (unsigned int)std::numeric_limits<int>::max() : step;
}

uint64_t streamLength(std::ifstream& in)
{
    in.clear();
    in.seekg(0, std::ios::end);
    std::streamoff end = in.tellg();
    in.seekg(0, std::ios::beg);
    return end > 0 ? (uint64_t)end : 0;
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

std::vector<unsigned char> readRange(std::ifstream& in, uint64_t offset,
                                     size_t count, const char* what)
{
    std::vector<unsigned char> result(count);
    readRange(in, offset, result.empty() ? NULL : &result[0], count, what);
    return result;
}

size_t clampSize(uint64_t value)
{
    return value > (uint64_t)std::numeric_limits<size_t>::max() ?
        std::numeric_limits<size_t>::max() : (size_t)value;
}

// ---------------------------------------------------------------------------
// Legacy LGS point section (LegacyLgsScan.cs)
// ---------------------------------------------------------------------------

const unsigned char LEGACY_SIGNATURE[8] = { 'U', 'D', 'S', '4', 0x07, 0, 0, 0 };
const size_t LEGACY_MASK_SIZE = 1024;
const uint64_t LEGACY_MASK_SEARCH_BYTES = 16u << 20;
const uint64_t LEGACY_MAX_METADATA_BYTES = 64u << 10;
const uint64_t LEGACY_MAX_BLOCKS = 1000000;
const uint64_t LEGACY_MAX_GEOMETRY_BYTES = 512u << 20;
const size_t LEGACY_ATTRIBUTE_PAGE_POINTS = 4096;

struct LegacyHeader
{
    int count, depth;
    Vec3 origin, size;
    Bounds bounds;
    std::vector<int> widths;
    int color, intensity;
    int blocks, groups;
    uint64_t directoryEnd;
    LegacyHeader() : count(0), depth(0), color(-1), intensity(-1), blocks(0), groups(0),
                     directoryEnd(0) {}
};

struct LegacyBlock
{
    int firstRecord, records;
    uint64_t geometryOffset;
    size_t geometryLength;
    uint64_t colorOffset, intensityOffset;
    uint32_t children;
    LegacyBlock() : firstRecord(0), records(0), geometryOffset(0), geometryLength(0),
                    colorOffset(0), intensityOffset(0), children(0) {}
};

void xorBytes(unsigned char* data, size_t length, const std::vector<unsigned char>& mask,
              uint64_t offset)
{
    if (length == 0) return;
    size_t phase = (size_t)(offset & (LEGACY_MASK_SIZE - 1));
    size_t first = std::min(length, LEGACY_MASK_SIZE - phase);
    for (size_t i = 0; i < first; ++i) data[i] ^= mask[phase + i];
    for (size_t start = first; start < length;)
    {
        size_t n = std::min(LEGACY_MASK_SIZE, length - start);
        for (size_t i = 0; i < n; ++i) data[start + i] ^= mask[i];
        start += n;
    }
}

bool findLegacyMask(const unsigned char* data, size_t length, std::vector<unsigned char>& mask)
{
    mask.assign(LEGACY_MASK_SIZE, 0);
    if (length >= 8 && asciiMatch(data, "UDS4\x07\0\0\0", 8)) return true;
    if (length < 8) return false;

    unsigned char tag[8];
    for (size_t i = 0; i < 8; ++i) tag[i] = (unsigned char)(data[i] ^ LEGACY_SIGNATURE[i]);
    bool found = false;
    std::vector<unsigned char> match(LEGACY_MASK_SIZE);
    for (size_t offset = LEGACY_MASK_SIZE; offset + 2 * LEGACY_MASK_SIZE <= length;
         offset += LEGACY_MASK_SIZE)
    {
        const unsigned char* sector = data + offset;
        if (std::memcmp(sector, tag, 8) != 0 ||
            std::memcmp(sector, sector + LEGACY_MASK_SIZE, LEGACY_MASK_SIZE) != 0) continue;
        if (found && std::memcmp(sector, &match[0], LEGACY_MASK_SIZE) != 0) return false;
        std::memcpy(&match[0], sector, LEGACY_MASK_SIZE);
        found = true;
    }
    if (!found) return false;
    mask.swap(match);
    return true;
}

Vec3 legacyVector(const unsigned char* data)
{
    return Vec3(readF64(data), readF64(data + 8), readF64(data + 16));
}

bool legacyFinite(const Vec3& value) { return finite(value); }

Vec3 legacyToWorld(const Vec3& position, const Vec3& origin, const Vec3& size)
{
    return Vec3(origin.x + size.x * position.x,
                origin.y + size.y * position.y,
                origin.z + size.z * position.z);
}

std::string legacyMetadataString(const unsigned char*& cursor, const unsigned char* end)
{
    if (end - cursor < 2) throw PclError(truncated("point metadata"));
    size_t size = readU16(cursor);
    if (size == 0 || size > (size_t)(end - cursor) - 2 || cursor[size + 1] != 0)
        throw PclError(corrupt("invalid point metadata string."));
    std::string value((const char*)cursor + 2, size - 1);
    cursor += 2 + size;
    return value;
}

void parseLegacyHeader(const std::vector<unsigned char>& data, uint64_t length,
                       size_t directory, LegacyHeader& header)
{
    double edge = readF64(&data[12]);
    uint32_t levels = readU32(&data[28]);
    Vec3 scale = legacyVector(&data[32]);
    Vec3 origin = legacyVector(&data[56]);
    Vec3 size = Vec3(scale.x * edge, scale.y * edge, scale.z * edge);
    if (!finite(edge) || edge <= 0.0 || levels < 2 || levels > 30 ||
        !legacyFinite(origin) || !legacyFinite(size) ||
        !legacyFinite(origin + size) ||
        size.x <= 0.0 || size.y <= 0.0 || size.z <= 0.0)
        throw PclError(corrupt("invalid point grid transform."));

    uint32_t pairs = readU32(&data[152]);
    if (pairs > 256) throw PclError(corrupt("too many point metadata fields."));
    const unsigned char* cursor = &data[156];
    const unsigned char* end = &data[directory];
    int count = 0;
    bool haveAttributes = false;
    std::string modelAttributes;
    for (uint32_t i = 0; i < pairs; ++i)
    {
        std::string key = legacyMetadataString(cursor, end);
        std::string value = legacyMetadataString(cursor, end);
        if (key == "UniquePointCount")
        {
            long long parsed = 0;
            if (parseInteger(value, parsed) && parsed >= 0 && parsed <= std::numeric_limits<int>::max())
                count = (int)parsed;
        }
        else if (key == "ModelAttributes")
        {
            modelAttributes = value;
            haveAttributes = true;
        }
    }
    if (cursor != end || count <= 0 || !haveAttributes)
        throw PclError(corrupt("missing point count or attribute metadata."));

    std::vector<std::string> attributes;
    std::istringstream words(modelAttributes);
    std::string word;
    while (words >> word) attributes.push_back(word);
    if (attributes.empty() || attributes.size() > 64)
        throw PclError(unsupported("unrecognized Leica LGS point directory."));

    const unsigned char* table = &data[directory];
    uint32_t blocks = readU32(table + 24);
    uint32_t groups = readU32(table + 28);
    if (readU32(table) != 2 || readU32(table + 4) != 256 ||
        (uint32_t)attributes.size() != readU32(table + 12))
        throw PclError(unsupported("unrecognized Leica LGS point directory."));
    if (groups == 0 || groups > blocks || blocks > LEGACY_MAX_BLOCKS || blocks > (uint32_t)count)
        throw PclError(corrupt("invalid point block count."));

    int totalWidth = 0;
    for (size_t i = 0; i < attributes.size(); ++i)
    {
        size_t colon = attributes[i].find_last_of(':');
        std::string suffix = colon == std::string::npos ? std::string() : attributes[i].substr(colon + 1);
        int width = 0;
        if (suffix == "u8") width = 1;
        else if (suffix == "u16") width = 2;
        else if (suffix == "u32") width = 4;
        else throw PclError(unsupported("unrecognized Leica LGS point attribute type."));
        header.widths.push_back(width);
        totalWidth += width;
        if (attributes[i] == "udRGB:u32" && header.color < 0) header.color = (int)i;
        if (attributes[i] == "udIntensity:u16" && header.intensity < 0) header.intensity = (int)i;
    }
    if ((uint64_t)count * (uint64_t)totalWidth > length)
        throw PclError(corrupt("the declared points exceed the point section."));

    Vec3 center = legacyVector(&data[104]);
    Vec3 half = legacyVector(&data[128]);
    Vec3 minimum = legacyToWorld(center - half, origin, size);
    Vec3 maximum = legacyToWorld(center + half, origin, size);
    header.count = count;
    header.depth = (int)levels - 1;
    header.origin = origin;
    header.size = size;
    header.bounds = legacyFinite(minimum) && legacyFinite(maximum) ? Bounds(minimum, maximum) : Bounds();
    header.blocks = (int)blocks;
    header.groups = (int)groups;
    header.directoryEnd = (uint64_t)directory + 32 + 8 * header.widths.size();
}

class LegacyLgsScan : public Scan
{
public:
    LegacyLgsScan(const std::string& path, uint64_t offset, uint64_t length,
                  const std::vector<unsigned char>& mask, const LegacyHeader& header)
        : _path(path), _offset(offset), _length(length), _mask(mask), _header(header) {}

    virtual void readPoints(std::vector<Point>& result, const ReadOptions& options) const
    {
        if (options.maxPoints == 0) return;
        std::ifstream in(_path.c_str(), std::ios::in | std::ios::binary);
        if (!in) throw PclError("Cannot open point cloud file: " + _path);

        std::vector<LegacyBlock> blocks;
        size_t geometryBytes = 0;
        readBlocks(in, blocks, geometryBytes);
        std::vector<unsigned char> masks(geometryBytes, 0);
        std::vector<int> levelStarts, levelCounts;
        readLevels(in, blocks, masks, levelStarts, levelCounts);

        struct Node
        {
            int x, y, z;
            uint32_t remaining;
            bool first;
            int record, recordDepth;
            Node() : x(0), y(0), z(0), remaining(0), first(false), record(0), recordDepth(0) {}
            Node(int vx, int vy, int vz, uint32_t r, bool f, int rec, int rd)
                : x(vx), y(vy), z(vz), remaining(r), first(f), record(rec), recordDepth(rd) {}
        };

        std::vector<Node> nodes((size_t)_header.depth);
        std::vector<int> nextRecords((size_t)_header.depth, 0);
        std::vector<AttributePage> pages((size_t)_header.depth + 1);

        long long limit = options.maxPoints < 0 ? std::numeric_limits<long long>::max() : options.maxPoints;
        unsigned int step = subsampleStep(options);
        int depth = 0, index = 0, skip = 0;
        uint64_t yielded = 0;
        double resolution = 1.0 / (double)(1 << _header.depth);
        nodes[0].remaining = masks[(size_t)levelStarts[0]++];
        nodes[0].first = true;

        while (depth >= 0)
        {
            Node node = nodes[(size_t)depth];
            if (node.remaining == 0) { --depth; continue; }

            int slot = trailingZeroCount64((uint64_t)node.remaining);
            nodes[(size_t)depth].remaining &= node.remaining - 1;
            nodes[(size_t)depth].first = false;
            int x = (node.x << 1) | (slot & 1);
            int y = (node.y << 1) | ((slot >> 1) & 1);
            int z = (node.z << 1) | ((slot >> 2) & 1);
            int record = node.first ? node.record : nextRecords[(size_t)depth]++;
            int recordDepth = node.first ? node.recordDepth : depth + 1;

            if (depth + 1 < (int)nodes.size())
            {
                ++depth;
                nodes[(size_t)depth] = Node(x, y, z, masks[(size_t)levelStarts[(size_t)depth]++],
                                            true, record, recordDepth);
                continue;
            }

            ++index;
            if (skip-- > 0) continue;
            skip = (int)step - 1;
            Vec3 local(((double)x + 0.5) * resolution, ((double)y + 0.5) * resolution,
                       ((double)z + 0.5) * resolution);
            Vec3 position = legacyToWorld(local, _header.origin, _header.size);

            Point point;
            point.position = position;
            readAttributes(in, blocks, pages[(size_t)recordDepth], record, point);
            point.index = yielded++;
            result.push_back(point);
            if ((long long)yielded >= limit) return;
        }
        if (index != _header.count) throw PclError(corrupt("point traversal ended early."));
    }

private:
    std::string _path;
    uint64_t _offset, _length;
    std::vector<unsigned char> _mask;
    LegacyHeader _header;

    void readXor(std::ifstream& in, uint64_t offset, unsigned char* destination,
                 size_t length) const
    {
        if (length == 0) return;
        if (offset > _length || (uint64_t)length > _length - offset)
            throw PclError(truncated("legacy point section"));
        readRange(in, _offset + offset, destination, length, "the legacy point section");
        xorBytes(destination, length, _mask, offset);
    }

    int countRecords(const unsigned char* descriptor) const
    {
        uint32_t bytes = readU32(descriptor + 8);
        int width = _header.widths[0];
        if (bytes % (uint32_t)width != 0 || bytes / (uint32_t)width > (uint32_t)std::numeric_limits<int>::max())
            throw PclError(corrupt("invalid point attribute length."));
        int records = (int)(bytes / (uint32_t)width);
        for (size_t i = 1; i < _header.widths.size(); ++i)
        {
            if ((uint64_t)readU32(descriptor + 8 + 4 * i) !=
                (uint64_t)records * (uint64_t)_header.widths[i])
                throw PclError(corrupt("inconsistent point attribute lengths."));
        }
        return records;
    }

    uint64_t attributeOffset(uint64_t start, int records, int channel) const
    {
        if (channel < 0) return 0;
        for (int i = 0; i < channel; ++i)
            start += (uint64_t)records * (uint64_t)_header.widths[(size_t)i];
        return start;
    }

    void readBlocks(std::ifstream& in, std::vector<LegacyBlock>& blocks, size_t& geometryBytes) const
    {
        size_t descriptorSize = (2 + _header.widths.size()) * sizeof(uint32_t);
        std::vector<unsigned char> descriptors((size_t)_header.blocks * descriptorSize);
        std::vector<bool> known((size_t)_header.blocks, false);
        std::vector<uint64_t> blockOffsets((size_t)_header.blocks, 0);
        blocks.resize((size_t)_header.blocks);

        uint64_t position = _header.directoryEnd;
        readXor(in, position, &descriptors[0], descriptorSize);
        position += descriptorSize;
        known[0] = true;
        uint64_t blocksStart = position;
        int firstRecord = 0, groups = 0;
        geometryBytes = 0;
        unsigned char groupHeader[20];
        std::vector<unsigned char> descriptor(descriptorSize);

        for (int i = 0; i < _header.blocks; ++i)
        {
            if (!known[(size_t)i] ||
                (blockOffsets[(size_t)i] != 0 && blockOffsets[(size_t)i] != position))
                throw PclError(corrupt("missing or inconsistent point block entry."));
            const unsigned char* description = &descriptors[(size_t)i * descriptorSize];
            int64_t end = (int64_t)position + (int64_t)readU32(description);
            int records = countRecords(description);
            int64_t attributes = (int64_t)records * (int64_t)headerWidthSum();
            int64_t geometryEnd = end - attributes;
            if (records > _header.count - firstRecord || geometryEnd < (int64_t)position ||
                end > (int64_t)_length)
                throw PclError(corrupt("invalid point block size."));
            uint64_t geometryEndU = (uint64_t)geometryEnd, endU = (uint64_t)end;

            uint32_t children = 0;
            if (geometryEndU != position)
            {
                if (geometryEndU - position < sizeof(groupHeader))
                    throw PclError(truncated("point geometry header"));
                readXor(in, position, groupHeader, sizeof(groupHeader));
                uint64_t nextOffset = readU64(groupHeader);
                uint64_t next = readU32(groupHeader + 8);
                children = readU32(groupHeader + 12);
                uint32_t flags = readU32(groupHeader + 16);
                uint64_t n = flags & 0xffff;
                position += sizeof(groupHeader);
                if (n == 0 || next + n > (uint64_t)_header.blocks ||
                    blocksStart > _length || nextOffset > _length - blocksStart ||
                    n * (uint64_t)descriptorSize > geometryEndU - position)
                    throw PclError(corrupt("invalid child block range."));
                uint64_t childOffset = blocksStart + nextOffset;
                uint64_t childRecords = 0;
                for (uint64_t j = next; j < next + n; ++j)
                {
                    readXor(in, position, &descriptor[0], descriptorSize);
                    unsigned char* target = &descriptors[(size_t)j * descriptorSize];
                    if ((known[(size_t)j] && std::memcmp(&descriptor[0], target, descriptorSize) != 0) ||
                        (blockOffsets[(size_t)j] != 0 && blockOffsets[(size_t)j] != childOffset))
                        throw PclError(corrupt("contradictory point block entries."));
                    std::memcpy(target, &descriptor[0], descriptorSize);
                    known[(size_t)j] = true;
                    blockOffsets[(size_t)j] = childOffset;
                    childOffset += readU32(&descriptor[0]);
                    childRecords += countRecords(&descriptor[0]);
                    position += descriptorSize;
                }
                int64_t expected = (int64_t)children - (int64_t)(geometryEndU - position) +
                    ((flags & 0x10000) != 0 ? 1 : 0);
                if ((int64_t)childRecords != expected)
                    throw PclError(corrupt("point attributes do not match their geometry group."));
                ++groups;
            }

            uint64_t geometryLength = geometryEndU - position;
            if (geometryLength > LEGACY_MAX_GEOMETRY_BYTES - (uint64_t)geometryBytes)
                throw PclError(unsupported("the Leica LGS point grid exceeds the supported size."));
            geometryBytes += (size_t)geometryLength;
            LegacyBlock& block = blocks[(size_t)i];
            block.firstRecord = firstRecord;
            block.records = records;
            block.geometryOffset = position;
            block.geometryLength = (size_t)geometryLength;
            block.colorOffset = attributeOffset(geometryEndU, records, _header.color);
            block.intensityOffset = attributeOffset(geometryEndU, records, _header.intensity);
            block.children = children;
            firstRecord += records;
            position = endU;
        }
        if (groups != _header.groups || firstRecord != _header.count)
            throw PclError(corrupt("the point directory disagrees with its declared counts."));
    }

    int headerWidthSum() const
    {
        int total = 0;
        for (size_t i = 0; i < _header.widths.size(); ++i) total += _header.widths[i];
        return total;
    }

    void readLevels(std::ifstream& in, const std::vector<LegacyBlock>& blocks,
                    std::vector<unsigned char>& masks, std::vector<int>& starts,
                    std::vector<int>& counts) const
    {
        size_t offset = 0;
        for (size_t i = 0; i < blocks.size(); ++i)
        {
            if (blocks[i].geometryLength == 0) continue;
            unsigned char* destination = &masks[offset];
            readXor(in, blocks[i].geometryOffset, destination, blocks[i].geometryLength);
            uint64_t children = 0;
            for (size_t k = 0; k < blocks[i].geometryLength; ++k)
                children += popCount8(destination[k]);
            if (children != blocks[i].children)
                throw PclError(corrupt("point occupancy disagrees with a geometry group."));
            offset += blocks[i].geometryLength;
        }

        offset = 0;
        uint64_t count = 1;
        starts.assign((size_t)_header.depth, 0);
        counts.assign((size_t)_header.depth, 0);
        for (int depth = 0; depth < _header.depth; ++depth)
        {
            if (count == 0 || count > masks.size() - offset)
                throw PclError(corrupt("the point grid is missing an occupancy level."));
            starts[(size_t)depth] = (int)offset;
            counts[(size_t)depth] = (int)count;
            uint64_t children = 0;
            for (size_t i = 0; i < (size_t)count; ++i)
            {
                unsigned char value = masks[offset + i];
                if (value == 0) throw PclError(corrupt("an internal voxel has no children."));
                children += popCount8(value);
            }
            if (children > (uint64_t)_header.count)
                throw PclError(corrupt("an occupancy level exceeds the declared point count."));
            offset += (size_t)count;
            count = children;
        }
        if (offset != masks.size() || count != (uint64_t)_header.count)
            throw PclError(corrupt("the point grid disagrees with its declared leaf count."));
    }

    struct AttributePage
    {
        int start, end, block;
        std::vector<unsigned char> color, intensity;
        AttributePage() : start(0), end(0), block(0) {}
    };

    void readAttributes(std::ifstream& in, const std::vector<LegacyBlock>& blocks,
                        AttributePage& page, int record, Point& point) const
    {
        bool hasColor = _header.color >= 0, hasIntensity = _header.intensity >= 0;
        if (!hasColor && !hasIntensity) return;
        if (record < page.start || record >= page.end)
        {
            int low = page.block, high = (int)blocks.size() - 1;
            while (low < high)
            {
                int mid = low + (high - low) / 2;
                if (record < blocks[(size_t)mid].firstRecord + blocks[(size_t)mid].records) high = mid;
                else low = mid + 1;
            }
            const LegacyBlock& block = blocks[(size_t)low];
            int within = record - block.firstRecord;
            int begin = within / (int)LEGACY_ATTRIBUTE_PAGE_POINTS * (int)LEGACY_ATTRIBUTE_PAGE_POINTS;
            int count = std::min((int)LEGACY_ATTRIBUTE_PAGE_POINTS, block.records - begin);
            if (hasColor)
            {
                if (page.color.size() != 4 * LEGACY_ATTRIBUTE_PAGE_POINTS)
                    page.color.resize(4 * LEGACY_ATTRIBUTE_PAGE_POINTS);
                readXor(in, block.colorOffset + 4ULL * (uint64_t)begin, &page.color[0],
                        (size_t)count * 4);
            }
            if (hasIntensity)
            {
                if (page.intensity.size() != 2 * LEGACY_ATTRIBUTE_PAGE_POINTS)
                    page.intensity.resize(2 * LEGACY_ATTRIBUTE_PAGE_POINTS);
                readXor(in, block.intensityOffset + 2ULL * (uint64_t)begin, &page.intensity[0],
                        (size_t)count * 2);
            }
            page.start = block.firstRecord + begin;
            page.end = page.start + count;
            page.block = low;
        }
        size_t index = (size_t)(record - page.start);
        if (hasColor)
        {
            point.color = Color(page.color[4 * index + 2], page.color[4 * index + 1],
                                page.color[4 * index]);
            point.hasColor = true;
        }
        if (hasIntensity)
        {
            point.intensity = (float)readU16(&page.intensity[2 * index]) / 65535.0f;
            point.hasIntensity = true;
        }
    }
};

struct LgsxEntry
{
    std::string name;
    uint64_t offset, length;
    LgsxEntry() : offset(0), length(0) {}
};

bool tryOpenLegacy(std::ifstream& in, uint64_t fileLength, const std::string& path,
                   const LgsxEntry& entry, ScanPtr& result)
{
    uint64_t prefixLength64 = std::min(entry.length, LEGACY_MASK_SEARCH_BYTES);
    if (prefixLength64 < 156 || entry.offset > fileLength) return false;
    size_t prefixLength = clampSize(prefixLength64);
    std::vector<unsigned char> prefix = readRange(in, entry.offset, prefixLength,
                                                   "the legacy point section");
    std::vector<unsigned char> mask;
    if (!findLegacyMask(&prefix[0], prefix.size(), mask)) return false;

    xorBytes(&prefix[0], 156, mask, 0);
    uint32_t metadataSize = readU32(&prefix[8]);
    if (metadataSize < 148 || metadataSize > LEGACY_MAX_METADATA_BYTES ||
        (uint64_t)metadataSize + 8 > prefixLength - 32)
        throw PclError(corrupt("invalid point metadata size."));
    size_t directory = (size_t)metadataSize + 8;
    if (directory + 32 > prefix.size()) throw PclError(truncated("point metadata"));
    if (directory > 156) xorBytes(&prefix[156], directory + 32 - 156, mask, 156);

    LegacyHeader header;
    parseLegacyHeader(prefix, entry.length, directory, header);
    ScanPtr scan(new LegacyLgsScan(path, entry.offset, entry.length, mask, header));
    scan->id = "unified-cloud";
    scan->name = stemName(path);
    scan->pointCount = header.count;
    scan->hasColors = header.color >= 0;
    scan->hasIntensities = header.intensity >= 0;
    scan->bounds = header.bounds;
    result = scan;
    return true;
}

// ---------------------------------------------------------------------------
// LGSx container (LgsxDocument.cs / LgsxScan)
// ---------------------------------------------------------------------------

const char* const CONTAINER_MAGIC = "wild::geosystems";
const char* const POINT_DATA_MAGIC = "mMPK";
const char* const BLOCK_MAGIC = "APRN";
const unsigned char FRAME_MAGIC[4] = { 0x28, 0xB5, 0x2F, 0xFD };
const uint32_t MORTON96_VERSION = 22;
const size_t MAX_TOC_ENTRIES = 10000;
const size_t ENTRY_HEADER_BYTES = 128;
const uint64_t TAIL_BYTES = 4096;
const size_t SETUP_RECORD_SIZE = 96;
const size_t PAYLOAD_POINT_COUNT_OFFSET = 0x28;
const size_t MAX_COMPRESSED_FRAME_BYTES = 10000000;
const size_t MAX_FRAME_BYTES = 16u << 20;
const size_t MAX_FRAMES_PER_BLOCK = 64;
const uint64_t MAX_BLOCK_BYTES = 128ULL << 20;
const int COLOR_FRAMES = 14;
const int MORTON96_PLANES = 12;
const int INTENSITY_FRAMES = 16;
const int NORMAL_FRAMES = 19;

struct LgsxSetup
{
    std::string id, name;
    uint64_t offset, length;
    uint64_t pointOffset, pointLength;
    long long pointCount;
    bool hasTranslation, hasBounds;
    Vec3 translation;
    Bounds bounds;
    LgsxSetup() : offset(0), length(0), pointOffset(0), pointLength(0), pointCount(-1),
                  hasTranslation(false), hasBounds(false) {}
};

struct BlockSpan
{
    uint64_t start, length;
    BlockSpan() : start(0), length(0) {}
    BlockSpan(uint64_t s, uint64_t l) : start(s), length(l) {}
};

bool isHexDigit(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

std::string findGuid(const std::string& text)
{
    const size_t dashes[4] = { 8, 13, 18, 23 };
    for (size_t i = 0; i + 36 <= text.size(); ++i)
    {
        if (text[i + 8] != '-' || text[i + 13] != '-' || text[i + 18] != '-' || text[i + 23] != '-')
            continue;
        bool ok = true;
        for (size_t k = 0; k < 36 && ok; ++k)
        {
            bool isDash = k == dashes[0] || k == dashes[1] || k == dashes[2] || k == dashes[3];
            if (!isDash && !isHexDigit(text[i + k])) ok = false;
        }
        if (ok) return text.substr(i, 36);
    }
    return std::string();
}

std::string findVersion(const std::string& text)
{
    for (size_t i = 0; i + 8 <= text.size(); ++i)
    {
        if (text[i] != '2' || text[i + 1] != '0' || !isHexDigit(text[i + 2]) || !isHexDigit(text[i + 3]) ||
            text[i + 4] != '.') continue;
        size_t p = i + 5;
        size_t beginDigits = p;
        while (p < text.size() && std::isdigit((unsigned char)text[p])) ++p;
        if (p == beginDigits || p >= text.size() || text[p] != '.') continue;
        ++p;
        size_t moreDigits = p;
        while (p < text.size() && std::isdigit((unsigned char)text[p])) ++p;
        if (p == moreDigits) continue;
        while (p < text.size() &&
               (std::isalnum((unsigned char)text[p]) || text[p] == '_' || text[p] == '.')) ++p;
        return text.substr(i, p - i);
    }
    return std::string();
}

std::vector<BlockSpan> readBlockChain(std::ifstream& in, uint64_t fileLength, const LgsxEntry& entry)
{
    std::vector<BlockSpan> chain;
    if (entry.offset > fileLength || fileLength - entry.offset < 64)
        throw PclError(truncated("the point data header"));
    std::vector<unsigned char> header = readRange(in, entry.offset, 64, "the point data header");
    if (!asciiMatch(&header[0], POINT_DATA_MAGIC, 4))
        throw PclError(corrupt("point data signature mismatch."));

    uint64_t current = entry.offset + readU32(&header[0x20]);
    if (current <= entry.offset || current >= fileLength)
        throw PclError(corrupt("first point block offset is outside the file."));
    unsigned char magic[8];
    while (current + 64 < fileLength)
    {
        readRange(in, current, magic, sizeof(magic), "a point block header");
        if (!asciiMatch(magic, BLOCK_MAGIC, 4)) break;
        uint32_t chunkLength = readU32(magic + 4);
        if (chunkLength < 8 + 128 || (uint64_t)chunkLength > fileLength - current)
            throw PclError(corrupt("point block length is outside the file."));
        chain.push_back(BlockSpan(current, chunkLength));
        current += chunkLength;
    }
    return chain;
}

bool readDeclaredPointCount(std::ifstream& in, const LgsxEntry& entry, long long& count)
{
    count = -1;
    uint64_t fileLength = streamLength(in);
    if (entry.offset > fileLength || fileLength - entry.offset < 64) return false;
    std::vector<unsigned char> header = readRange(in, entry.offset, 64, "the point data header");
    if (!asciiMatch(&header[0], POINT_DATA_MAGIC, 4)) return false;
    uint64_t raw = readU64(&header[PAYLOAD_POINT_COUNT_OFFSET]);
    if (raw == 0 || raw > (uint64_t)std::numeric_limits<long long>::max()) return false;
    count = (long long)raw;
    return true;
}

bool readSetupRecord(std::ifstream& in, const LgsxEntry& setup, LgsxSetup& result)
{
    uint64_t fileLength = streamLength(in);
    if (setup.length < SETUP_RECORD_SIZE || setup.offset >= fileLength ||
        setup.length > fileLength - setup.offset) return false;
    std::vector<unsigned char> data = readRange(in, setup.offset, SETUP_RECORD_SIZE,
                                                 "a setup record");
    double tx = readF64(&data[0]), ty = readF64(&data[8]), tz = readF64(&data[16]);
    double minX = readF64(&data[24]), minY = readF64(&data[32]), minZ = readF64(&data[40]);
    double maxX = readF64(&data[48]), maxY = readF64(&data[56]), maxZ = readF64(&data[64]);
    if (!finite(tx) || !finite(ty) || !finite(tz) || !finite(minX) || !finite(minY) ||
        !finite(minZ) || !finite(maxX) || !finite(maxY) || !finite(maxZ)) return false;
    Bounds bounds(Vec3(minX, minY, minZ), Vec3(maxX, maxY, maxZ));
    if (bounds.empty()) return false;
    uint64_t rawCount = readU64(&data[88]);
    result.translation = Vec3(tx, ty, tz);
    result.hasTranslation = true;
    result.bounds = bounds;
    result.hasBounds = true;
    result.pointOffset = readU64(&data[72]);
    result.pointLength = readU64(&data[80]);
    result.pointCount = rawCount > (uint64_t)std::numeric_limits<long long>::max() ?
        -1 : (long long)rawCount;
    return true;
}

bool assignBlocksToSetups(std::ifstream& in, uint64_t fileLength, const LgsxEntry& pointCloud,
                          std::vector<LgsxSetup>& setups,
                          std::vector<std::vector<uint64_t> >& starts)
{
    starts.assign(setups.size(), std::vector<uint64_t>());
    if (setups.empty()) return false;

    uint64_t payloadStart = pointCloud.offset;
    uint64_t payloadEnd = payloadStart + pointCloud.length;
    struct Owner { size_t setup; uint64_t start, end; };
    std::vector<Owner> owners;
    for (size_t i = 0; i < setups.size(); ++i)
    {
        if (setups[i].pointLength == 0) continue;
        uint64_t start = setups[i].pointOffset;
        if (start < payloadStart) continue;
        if (setups[i].pointLength > payloadEnd - start) continue;
        uint64_t end = start + setups[i].pointLength;
        owners.push_back(Owner{ i, start, end });
    }
    if (owners.empty()) return false;

    for (size_t i = 0; i < setups.size(); ++i)
        for (size_t j = i + 1; j < setups.size(); ++j)
            if (setups[i].id == setups[j].id) return false;
    for (size_t i = 0; i < owners.size(); ++i)
        for (size_t j = i + 1; j < owners.size(); ++j)
            if (owners[i].start < owners[j].end && owners[j].start < owners[i].end) return false;

    std::vector<BlockSpan> chain;
    try
    {
        chain = readBlockChain(in, fileLength, pointCloud);
    }
    catch (const PclError&)
    {
        return false;
    }
    size_t used = 0;
    for (size_t k = 0; k < chain.size(); ++k)
    {
        size_t owner = owners.size();
        for (size_t i = 0; i < owners.size(); ++i)
        {
            if (chain[k].start >= owners[i].start && chain[k].start < owners[i].end)
            {
                owner = i;
                break;
            }
        }
        if (owner == owners.size()) return false;
        starts[owners[owner].setup].push_back(chain[(size_t)k].start);
    }
    for (size_t i = 0; i < starts.size(); ++i)
        if (!starts[i].empty()) ++used;
    return used != 0;
}

struct Morton96
{
    unsigned char byte[12];
    Morton96() { std::memset(byte, 0, sizeof(byte)); }
};

void addMorton(Morton96& value, const unsigned char* delta)
{
    unsigned int carry = 0;
    for (size_t i = 0; i < 12; ++i)
    {
        unsigned int sum = (unsigned int)value.byte[i] + (unsigned int)delta[i] + carry;
        value.byte[i] = (unsigned char)(sum & 255u);
        carry = sum >> 8;
    }
    if (carry) throw PclError(corrupt("point block Morton position exceeds 96 bits."));
}

uint64_t mortonWordAt(const Morton96& value, size_t offset)
{
    uint64_t word = 0;
    for (size_t i = 0; i < 8; ++i)
        if (offset + i < 12) word |= (uint64_t)value.byte[offset + i] << (8 * i);
    return word;
}

uint32_t compactMortonAxis(uint64_t code)
{
    code &= 0x1249249249249249ULL;
    code = (code ^ (code >> 2)) & 0x10C30C30C30C30C3ULL;
    code = (code ^ (code >> 4)) & 0x100F00F00F00F00FULL;
    code = (code ^ (code >> 8)) & 0x1F0000FF0000FFULL;
    code = (code ^ (code >> 16)) & 0x1F00000000FFFFULL;
    return (uint32_t)((code ^ (code >> 32)) & 0x1FFFFFULL);
}

int64_t unpackMortonAxis(const Morton96& code)
{
    uint32_t coordinate = compactMortonAxis(mortonWordAt(code, 0)) |
                          (compactMortonAxis(mortonWordAt(code, 7) >> 7) << 21);
    return (int64_t)coordinate - (1LL << 31);
}

Morton96 shiftRightMorton(const Morton96& value, unsigned int bits)
{
    Morton96 result;
    for (unsigned int bit = 0; bit < 96; ++bit)
    {
        unsigned int source = bit + bits;
        if (source < 96 && (value.byte[source / 8] & (1u << (source % 8))) != 0)
            result.byte[bit / 8] = (unsigned char)(result.byte[bit / 8] | (1u << (bit % 8)));
    }
    return result;
}

typedef std::vector<std::vector<unsigned char> > FrameList;

struct NativeLayout
{
    int pointCount, intensityPlane, colorPlane;
    NativeLayout() : pointCount(0), intensityPlane(-1), colorPlane(-1) {}
};

struct DecodedBlock
{
    double scaleX, scaleY, scaleZ, minX, minY, minZ;
    FrameList frames;
    NativeLayout layout;
    bool hasLayout;
    DecodedBlock() : scaleX(1.0), scaleY(1.0), scaleZ(1.0), minX(0.0), minY(0.0),
                     minZ(0.0), hasLayout(false) {}
};

struct DecodeResult
{
    DecodedBlock block;
    long long decodedBytes, skippedStreams, unusableBlocks, incompleteBlocks;
    DecodeResult() : decodedBytes(0), skippedStreams(0), unusableBlocks(0),
                     incompleteBlocks(0) {}
};

void readAllFrames(std::ifstream& in, uint64_t offset, uint64_t limit, FrameList& frames,
                   long long& decodedBytes, long long& skippedStreams, long long& incomplete)
{
    uint64_t position = offset;
    while (position + 8 <= limit)
    {
        unsigned char lengthBytes[8];
        readRange(in, position, lengthBytes, sizeof(lengthBytes), "a compressed frame length");
        position += 8;
        uint64_t frameLength = readU64(lengthBytes);
        if (frameLength == 0) break;
        if (frameLength > MAX_COMPRESSED_FRAME_BYTES)
        {
            ++skippedStreams;
            break;
        }
        if (frameLength > limit - position)
        {
            incomplete = 1;
            break;
        }
        std::vector<unsigned char> data = readRange(in, position, clampSize(frameLength),
                                                    "a compressed frame");
        position += frameLength;
        if (data.size() < 4 || !asciiMatch(&data[0], (const char*)FRAME_MAGIC, 4))
        {
            incomplete = 1;
            break;
        }
        if (frames.size() >= MAX_FRAMES_PER_BLOCK)
            throw PclError(corrupt("point block has more than 64 planes."));
        std::string zstdError;
        std::vector<unsigned char> plane;
        if (!zstdDecompress(&data[0], data.size(), MAX_FRAME_BYTES, plane, &zstdError))
            throw PclError(corrupt(zstdError.empty() ? "cannot decompress a point plane." : zstdError));
        decodedBytes += (long long)plane.size();
        if (decodedBytes > (long long)MAX_BLOCK_BYTES)
            throw PclError(corrupt("point block decompresses to more than 128 MiB bytes."));
        frames.push_back(plane);
    }
}

bool asciiEquals(const unsigned char* data, size_t length, const char* text)
{
    size_t textLength = std::strlen(text);
    if (length != textLength) return false;
    return length == 0 || std::memcmp(data, text, textLength) == 0;
}

void readNativeLayout(const std::vector<unsigned char>& header, const FrameList& frames,
                      NativeLayout& layout)
{
    const size_t attributesOffset = 160;
    if (header.size() < attributesOffset + 20)
        throw PclError(truncated("the point block attributes"));

    uint32_t attributeCount = readU32(&header[attributesOffset]);
    uint64_t points = readU64(&header[12]);
    if (attributeCount == 0 || points == 0 || points > MAX_FRAME_BYTES ||
        frames.size() < (size_t)MORTON96_PLANES)
        throw PclError(corrupt("point block has invalid Morton position planes."));

    size_t offset = attributesOffset + 4;
    int intensity = -1;
    bool red = false, green = false, blue = false;
    int widerPlanes = 0, twoBytePlanes = 0, planeCount = 0;
    for (uint32_t i = 0; i < attributeCount; ++i)
    {
        int width = MORTON96_PLANES;
        if (i > 0)
        {
            if (offset >= header.size() || header[offset] > 2)
                throw PclError(unsupported("unknown point block attribute size."));
            width = 1 << header[offset++];
        }
        size_t descriptorSize = i == 0 ? 8 : 7;
        if (offset > header.size() - descriptorSize)
            throw PclError(truncated("a point block attribute"));
        offset += descriptorSize;
        size_t nameLength = readU16(&header[offset - 2]);
        if (nameLength > header.size() - offset)
            throw PclError(truncated("a point block attribute name"));
        const unsigned char* name = nameLength == 0 ? NULL : &header[offset];
        if (i == 0 && !asciiEquals(name, nameLength, "POSITION"))
            throw PclError(corrupt("the first block attribute is not POSITION."));
        if (width > 2) widerPlanes += width;
        if (width == 2)
        {
            if (asciiEquals(name, nameLength, "INTENSITY")) intensity = twoBytePlanes;
            twoBytePlanes += width;
        }
        if (width == 1)
        {
            if (asciiEquals(name, nameLength, "R")) red = true;
            if (asciiEquals(name, nameLength, "G")) green = true;
            if (asciiEquals(name, nameLength, "B")) blue = true;
        }
        offset += nameLength;
        planeCount += width;
        if (planeCount > (int)frames.size())
            throw PclError(truncated("a point block attribute plane"));
    }
    for (int i = 0; i < planeCount; ++i)
        if ((uint64_t)frames[(size_t)i].size() != points)
            throw PclError(corrupt("point block attribute length does not match the point count."));

    layout.pointCount = (int)points;
    layout.intensityPlane = intensity >= 0 ? widerPlanes + intensity : -1;
    layout.colorPlane = red && green && blue ? planeCount - 3 : -1;
}

DecodeResult decodeBlock(std::ifstream& in, uint64_t fileLength, uint64_t blockStart,
                         uint64_t blockLength)
{
    DecodeResult result;
    if (blockStart > fileLength || blockLength < 8 + 128 ||
        blockLength > fileLength - blockStart)
        throw PclError(corrupt("point block range is outside the file."));
    uint64_t blockEnd = blockStart + blockLength;

    std::vector<unsigned char> blockHeader = readRange(in, blockStart + 8, 128,
                                                        "a point block header");
    double scaleX = readF64(&blockHeader[0x34]), scaleY = readF64(&blockHeader[0x3C]);
    double scaleZ = readF64(&blockHeader[0x44]), minX = readF64(&blockHeader[0x4C]);
    double minY = readF64(&blockHeader[0x54]), minZ = readF64(&blockHeader[0x5C]);

    size_t searchSize = clampSize(std::min<uint64_t>(1024, blockLength));
    std::vector<unsigned char> search = readRange(in, blockStart + 8, searchSize,
                                                   "a point block frame list");
    size_t firstFrame = search.size();
    for (size_t s = 0; s + 4 < search.size(); ++s)
    {
        if (asciiMatch(&search[s], (const char*)FRAME_MAGIC, 4)) { firstFrame = s; break; }
    }
    if (firstFrame < 8)
    {
        result.unusableBlocks = 1;
        return result;
    }

    uint64_t firstFrameOffset = blockStart + firstFrame;
    readAllFrames(in, firstFrameOffset, blockEnd, result.block.frames,
                  result.decodedBytes, result.skippedStreams, result.incompleteBlocks);
    if (result.block.frames.size() < 4)
    {
        result.unusableBlocks = 1;
        return result;
    }
    if (!finite(scaleX) || scaleX <= 0.0 || !finite(scaleY) || scaleY <= 0.0 ||
        !finite(scaleZ) || scaleZ <= 0.0 || !finite(minX) || !finite(minY) || !finite(minZ))
        throw PclError(corrupt("point block has an invalid coordinate scale or origin."));

    result.block.scaleX = scaleX;
    result.block.scaleY = scaleY;
    result.block.scaleZ = scaleZ;
    result.block.minX = minX;
    result.block.minY = minY;
    result.block.minZ = minZ;
    if (readU32(&blockHeader[4]) == MORTON96_VERSION)
    {
        std::vector<unsigned char> header(search.begin(), search.begin() + firstFrame - 8);
        readNativeLayout(header, result.block.frames, result.block.layout);
        result.block.hasLayout = true;
    }
    return result;
}

struct UnpackState
{
    uint64_t nextIndex;
    long long produced;
    long long dropped;
    bool hitLimit;
    UnpackState() : nextIndex(0), produced(0), dropped(0), hitLimit(false) {}
};

void unpackBlock(const DecodedBlock& block, unsigned int step, bool applyTransform,
                 const Transform& transform, long long limit, UnpackState& state,
                 std::vector<Point>& result)
{
    const FrameList& frames = block.frames;
    if (block.hasLayout)
    {
        const NativeLayout& layout = block.layout;
        Morton96 morton;
        unsigned char delta[12];
        unsigned int intensity = 0;
        int green = 0;
        const std::vector<unsigned char>* greenDeltas = layout.colorPlane >= 0 ?
            &frames[(size_t)layout.colorPlane] : NULL;
        for (int i = 0; i < layout.pointCount; ++i)
        {
            size_t slot = (size_t)(i ^ 1);
            if (slot >= (size_t)layout.pointCount) slot = (size_t)i;
            for (int b = 0; b < MORTON96_PLANES; ++b)
                delta[b] = frames[(size_t)b][slot];
            addMorton(morton, delta);
            if (layout.intensityPlane >= 0)
            {
                size_t p = (size_t)layout.intensityPlane;
                int code = (int)frames[p][slot] | ((int)frames[p + 1][slot] << 8);
                intensity = (unsigned int)(uint16_t)(intensity + (unsigned int)(uint16_t)code);
            }
            if (greenDeltas != NULL) green = (green + (int)(*greenDeltas)[slot]) & 255;
            if (i % (int)step != 0) continue;

            Point point;
            if (greenDeltas != NULL)
            {
                int colorPlane = layout.colorPlane;
                point.color = Color((unsigned char)(green + (int)frames[(size_t)(colorPlane + 2)][slot]),
                                    (unsigned char)green,
                                    (unsigned char)(green + (int)frames[(size_t)(colorPlane + 1)][slot]));
                point.hasColor = true;
            }
            if (layout.intensityPlane >= 0)
            {
                point.intensity = (float)intensity / 65535.0f;
                point.hasIntensity = true;
            }
            int64_t xCode = unpackMortonAxis(morton);
            int64_t yCode = unpackMortonAxis(shiftRightMorton(morton, 1));
            int64_t zCode = unpackMortonAxis(shiftRightMorton(morton, 2));
            point.position = Vec3(block.minX + (double)xCode * block.scaleX,
                                  block.minY + (double)yCode * block.scaleY,
                                  block.minZ + (double)zCode * block.scaleZ);
            if (applyTransform) point.position = transform.apply(point.position);
            point.index = state.nextIndex++;
            result.push_back(point);
            ++state.produced;
            if (state.produced >= limit) { state.hitLimit = true; return; }
        }
        return;
    }

    const std::vector<unsigned char>& p0 = frames[0];
    const std::vector<unsigned char>& p1 = frames[1];
    const std::vector<unsigned char>& p2 = frames[2];
    const std::vector<unsigned char>& p3 = frames[3];
    const std::vector<unsigned char>* colorPlanes[2] = { NULL, NULL };
    const std::vector<unsigned char>* intensityPlanes[2] = { NULL, NULL };
    const std::vector<unsigned char>* normalPlanes[3] = { NULL, NULL, NULL };
    if (frames.size() >= (size_t)COLOR_FRAMES)
    {
        colorPlanes[0] = &frames[12];
        colorPlanes[1] = &frames[13];
    }
    if (frames.size() >= (size_t)INTENSITY_FRAMES)
    {
        intensityPlanes[0] = &frames[14];
        intensityPlanes[1] = &frames[15];
    }
    if (frames.size() >= (size_t)NORMAL_FRAMES)
    {
        normalPlanes[0] = &frames[frames.size() - 3];
        normalPlanes[1] = &frames[frames.size() - 2];
        normalPlanes[2] = &frames[frames.size() - 1];
    }

    size_t numPoints = std::min(p0.size(), std::min(p1.size(), std::min(p2.size(), p3.size())));
    for (size_t i = 0; i < numPoints; ++i)
    {
        if (i % step != 0) continue;
        uint32_t value = (uint32_t)p0[i] | ((uint32_t)p1[i] << 8) |
                         ((uint32_t)p2[i] << 16) | ((uint32_t)p3[i] << 24);
        if (value == 0 && i > 0 && p0[i] == 0 && p1[i] == 0)
        {
            ++state.dropped;
            continue;
        }
        uint32_t xm = 0, ym = 0, zm = 0;
        for (int b = 0; b < 10; ++b)
        {
            xm |= ((value >> (b * 3)) & 1u) << b;
            ym |= ((value >> (b * 3 + 1)) & 1u) << b;
            zm |= ((value >> (b * 3 + 2)) & 1u) << b;
        }
        Point point;
        point.position = Vec3(block.minX + (double)xm * block.scaleX,
                              block.minY + (double)ym * block.scaleY,
                              block.minZ + (double)zm * block.scaleZ);
        if (colorPlanes[0] != NULL && i < colorPlanes[0]->size() && i < colorPlanes[1]->size())
        {
            uint16_t code = (uint16_t)((*colorPlanes[0])[i] | ((*colorPlanes[1])[i] << 8));
            if (code != 0)
            {
                point.color = Color((uint8_t)(((code >> 11) & 0x1F) * 255 / 31),
                                    (uint8_t)(((code >> 5) & 0x3F) * 255 / 63),
                                    (uint8_t)((code & 0x1F) * 255 / 31));
                point.hasColor = true;
            }
        }
        if (intensityPlanes[0] != NULL && i < intensityPlanes[0]->size() && i < intensityPlanes[1]->size())
        {
            uint16_t code = (uint16_t)((*intensityPlanes[0])[i] | ((*intensityPlanes[1])[i] << 8));
            point.intensity = (float)code / 65535.0f;
            point.hasIntensity = true;
        }
        if (normalPlanes[0] != NULL && i < normalPlanes[0]->size() &&
            i < normalPlanes[1]->size() && i < normalPlanes[2]->size())
        {
            int8_t nx = (int8_t)(*normalPlanes[0])[i];
            int8_t ny = (int8_t)(*normalPlanes[1])[i];
            int8_t nz = (int8_t)(*normalPlanes[2])[i];
            if (nx != 0 || ny != 0 || nz != 0)
            {
                point.normal = Vec3((double)nx / 127.0, (double)ny / 127.0, (double)nz / 127.0);
                point.hasNormal = true;
            }
        }
        if (applyTransform) point.position = transform.apply(point.position);
        point.index = state.nextIndex++;
        result.push_back(point);
        ++state.produced;
        if (state.produced >= limit) { state.hitLimit = true; return; }
    }
}

struct ReadState
{
    long long dropped, skippedStreams, blocksRead, unusableBlocks, incompleteBlocks;
    bool chainEndedEarly;
    long long chainBlocks;
    ReadState() : dropped(0), skippedStreams(0), blocksRead(0), unusableBlocks(0),
                  incompleteBlocks(0), chainEndedEarly(false), chainBlocks(0) {}
};

void reportIncompleteData(const ReadState& state, bool strict, Document* document)
{
    std::vector<std::string> problems;
    if (state.dropped > 0)
        problems.push_back(numberText(state.dropped) + " points were dropped because their slot holds no point");
    if (state.skippedStreams > 0)
        problems.push_back(numberText(state.skippedStreams) +
                           " compressed streams were skipped because they are larger than the accepted size");
    if (state.unusableBlocks > 0)
        problems.push_back(numberText(state.unusableBlocks) +
                           " point blocks were skipped because they hold fewer than four planes");
    if (state.incompleteBlocks > 0)
        problems.push_back(numberText(state.incompleteBlocks) +
                           " point blocks have a frame list that ends before the block does");
    if (state.chainEndedEarly)
        problems.push_back("the point data ends after " + numberText(state.chainBlocks) +
                           " blocks at a block that is not a point block");
    if (problems.empty()) return;

    std::string message = "The point data is incomplete: ";
    for (size_t i = 0; i < problems.size(); ++i)
    {
        if (i) message += "; ";
        message += problems[i];
    }
    message += ".";
    if (strict) throw PclError(corrupt(message));
    if (document != NULL) document->addWarning(message);
}

long long countLgsxPoints(const std::string& path, const LgsxEntry& entry,
                          const std::vector<uint64_t>& blockStarts)
{
    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
    if (!in) throw PclError("Cannot open point cloud file: " + path);
    uint64_t fileLength = streamLength(in);
    std::vector<BlockSpan> chain = readBlockChain(in, fileLength, entry);
    long long total = 0;
    for (size_t i = 0; i < chain.size(); ++i)
    {
        if (!blockStarts.empty() &&
            std::binary_search(blockStarts.begin(), blockStarts.end(), chain[i].start) == false) continue;
        DecodeResult decoded = decodeBlock(in, fileLength, chain[i].start, chain[i].length);
        if (!decoded.block.hasLayout)
        {
            size_t points = decoded.block.frames.empty() ? 0 : decoded.block.frames[0].size();
            for (size_t f = 1; f < decoded.block.frames.size(); ++f)
                points = std::min(points, decoded.block.frames[f].size());
            total += (long long)points;
        }
        else total += decoded.block.layout.pointCount;
    }
    return total;
}

void detectLgsxChannels(const std::string& path, const LgsxEntry& entry,
                        const std::vector<uint64_t>& blockStarts,
                        bool& hasColors, bool& hasIntensities, bool& hasNormals)
{
    hasColors = false;
    hasIntensities = false;
    hasNormals = false;
    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
    if (!in) return;
    uint64_t fileLength = streamLength(in);
    std::vector<BlockSpan> chain = readBlockChain(in, fileLength, entry);
    for (size_t i = 0; i < chain.size(); ++i)
    {
        if (!blockStarts.empty() &&
            std::binary_search(blockStarts.begin(), blockStarts.end(), chain[i].start) == false) continue;
        DecodeResult decoded = decodeBlock(in, fileLength, chain[i].start, chain[i].length);
        if (decoded.block.frames.size() < 4) continue;
        if (decoded.block.hasLayout)
        {
            hasColors = decoded.block.layout.colorPlane >= 0;
            hasIntensities = decoded.block.layout.intensityPlane >= 0;
        }
        else
        {
            int planes = (int)decoded.block.frames.size();
            hasColors = planes >= COLOR_FRAMES;
            hasIntensities = planes >= INTENSITY_FRAMES;
            hasNormals = planes >= NORMAL_FRAMES;
        }
        return;
    }
}

bool belongsToBlockSet(const std::vector<uint64_t>& blockStarts, uint64_t blockStart)
{
    if (blockStarts.empty()) return true;
    return std::binary_search(blockStarts.begin(), blockStarts.end(), blockStart);
}

void setChainEndFor(std::ifstream& in, const LgsxEntry& entry,
                    const std::vector<BlockSpan>& full, uint64_t payloadEnd,
                    const std::vector<uint64_t>& blockStarts, ReadState& state)
{
    state.chainBlocks = (long long)full.size();
    if (!blockStarts.empty() &&
        (full.empty() || !belongsToBlockSet(blockStarts, full[full.size() - 1].start))) return;

    const char* descriptor = "{\n\t\"tree-header-info\"";
    size_t descriptorLength = std::strlen(descriptor);
    if (!full.empty())
    {
        uint64_t lastEnd = full[full.size() - 1].start + full[full.size() - 1].length;
        if (payloadEnd >= lastEnd && payloadEnd - lastEnd >= 8 + 128)
        {
            std::vector<unsigned char> prefix = readRange(in, lastEnd, descriptorLength,
                                                           "the tree descriptor");
            state.chainEndedEarly = !asciiMatch(&prefix[0], descriptor, descriptorLength);
        }
    }
    else if (entry.offset <= payloadEnd)
    {
        std::vector<unsigned char> header = readRange(in, entry.offset, 64,
                                                       "the point data header");
        uint64_t firstBlock = entry.offset + readU32(&header[0x20]);
        if (payloadEnd >= firstBlock && payloadEnd - firstBlock >= 8 + 128)
            state.chainEndedEarly = true;
    }
}

long long countDroppedSlots(const DecodedBlock& block)
{
    if (block.hasLayout || block.frames.size() < 4) return 0;
    const std::vector<unsigned char>& p0 = block.frames[0];
    const std::vector<unsigned char>& p1 = block.frames[1];
    const std::vector<unsigned char>& p2 = block.frames[2];
    const std::vector<unsigned char>& p3 = block.frames[3];
    size_t points = std::min(p0.size(), std::min(p1.size(), std::min(p2.size(), p3.size())));
    long long dropped = 0;
    for (size_t i = 1; i < points; ++i)
    {
        uint32_t value = (uint32_t)p0[i] | ((uint32_t)p1[i] << 8) |
                         ((uint32_t)p2[i] << 16) | ((uint32_t)p3[i] << 24);
        if (value == 0 && p0[i] == 0 && p1[i] == 0) ++dropped;
    }
    return dropped;
}

void collectLgsxIncompleteState(const std::string& path, const LgsxEntry& entry,
                                const std::vector<uint64_t>& blockStarts, ReadState& state)
{
    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
    if (!in) return;
    uint64_t fileLength = streamLength(in);
    std::vector<BlockSpan> full = readBlockChain(in, fileLength, entry);
    setChainEndFor(in, entry, full, entry.offset + entry.length, blockStarts, state);
    for (size_t i = 0; i < full.size(); ++i)
    {
        if (!belongsToBlockSet(blockStarts, full[i].start)) continue;
        DecodeResult decoded = decodeBlock(in, fileLength, full[i].start, full[i].length);
        state.skippedStreams += decoded.skippedStreams;
        state.unusableBlocks += decoded.unusableBlocks;
        state.incompleteBlocks += decoded.incompleteBlocks;
        state.dropped += countDroppedSlots(decoded.block);
    }
}

class LgsxScan : public Scan
{
public:
    LgsxScan(const std::string& path, const LgsxEntry& entry, bool hasEntry,
             const std::vector<uint64_t>& blockStarts, const Transform& transform,
             bool hasTranslation, long long declaredCount, bool unsupportedLegacy)
        : _path(path), _entry(entry), _hasEntry(hasEntry), _blockStarts(blockStarts),
          _transform(transform), _hasTranslation(hasTranslation), _declaredCount(declaredCount),
          _unsupportedLegacy(unsupportedLegacy) {}

    virtual void readPoints(std::vector<Point>& result, const ReadOptions& options) const
    {
        if (_unsupportedLegacy) throw PclError(unsupported(LEGACY_UNSUPPORTED_MESSAGE));
        if (!_hasEntry || options.maxPoints == 0) return;

        std::ifstream in(_path.c_str(), std::ios::in | std::ios::binary);
        if (!in) throw PclError("Cannot open point cloud file: " + _path);
        uint64_t fileLength = streamLength(in);
        std::vector<BlockSpan> chain = readBlockChain(in, fileLength, _entry);
        uint64_t payloadEnd = _entry.offset + _entry.length;
        ReadState state;
        state.chainBlocks = (long long)chain.size();
        setChainEndFor(in, _entry, chain, payloadEnd, _blockStarts, state);

        std::vector<BlockSpan> selected;
        for (size_t i = 0; i < chain.size(); ++i)
            if (belongsToScan(chain[i].start)) selected.push_back(chain[i]);
        if (options.hasBlocks)
        {
            long long start = std::max(0LL, options.blockStart);
            if (start >= (long long)selected.size()) selected.clear();
            else
            {
                long long count = options.blockCount < 0 ? ((long long)selected.size() - start) :
                                  options.blockCount;
                if (count < 0) count = 0;
                if (start + count > (long long)selected.size())
                    count = (long long)selected.size() - start;
                selected = std::vector<BlockSpan>(selected.begin() + (size_t)start,
                                                  selected.begin() + (size_t)(start + count));
            }
        }
        if (selected.empty())
        {
            reportIncompleteData(state, options.strict, NULL);
            return;
        }

        uint64_t allowance = std::numeric_limits<uint64_t>::max();
        if (fileLength <= (allowance - (1ULL << 30)) / 64ULL)
            allowance = (1ULL << 30) + fileLength * 64ULL;
        long long decodedLimit = allowance > (uint64_t)std::numeric_limits<long long>::max() ?
            std::numeric_limits<long long>::max() : (long long)allowance;
        unsigned int step = subsampleStep(options);
        long long limit = options.maxPoints < 0 ? std::numeric_limits<long long>::max() : options.maxPoints;
        bool applyTransform = options.applyTransform && _hasTranslation;

        if (options.maxDegreeOfParallelism > 1 && selected.size() > 1)
        {
            struct BlockOutcome
            {
                std::vector<Point> points;
                long long decodedBytes, skippedStreams, unusableBlocks, incompleteBlocks, dropped;
                bool valid, usable;
                BlockOutcome() : decodedBytes(0), skippedStreams(0), unusableBlocks(0),
                                 incompleteBlocks(0), dropped(0), valid(false), usable(false) {}
            };
            std::vector<BlockOutcome> outcomes(selected.size());
            std::atomic<size_t> nextBlock(0);
            std::mutex errorMutex;
            std::string errorMessage;
            bool hasError = false;
            unsigned int threadCount = std::min<unsigned int>((unsigned int)options.maxDegreeOfParallelism,
                                                              (unsigned int)selected.size());
            threadCount = std::max(1u, threadCount);
            std::vector<std::thread> workers;
            for (unsigned int t = 0; t < threadCount; ++t)
            {
                workers.push_back(std::thread([&]()
                {
                    try
                    {
                        std::ifstream local(_path.c_str(), std::ios::in | std::ios::binary);
                        if (!local) throw PclError("Cannot open point cloud file: " + _path);
                        while (true)
                        {
                            size_t i = nextBlock.fetch_add(1);
                            if (i >= selected.size()) break;
                            { std::lock_guard<std::mutex> lock(errorMutex); if (hasError) break; }
                            DecodeResult decoded = decodeBlock(local, fileLength,
                                                               selected[i].start, selected[i].length);
                            BlockOutcome& outcome = outcomes[i];
                            outcome.decodedBytes = decoded.decodedBytes;
                            outcome.skippedStreams = decoded.skippedStreams;
                            outcome.unusableBlocks = decoded.unusableBlocks;
                            outcome.incompleteBlocks = decoded.incompleteBlocks;
                            if (!decoded.block.hasLayout && decoded.block.frames.size() < 4)
                            {
                                outcome.valid = true;
                                continue;
                            }
                            UnpackState localUnpack;
                            unpackBlock(decoded.block, step, applyTransform, _transform, limit,
                                        localUnpack, outcome.points);
                            outcome.dropped = localUnpack.dropped;
                            outcome.usable = true;
                            outcome.valid = true;
                        }
                    }
                    catch (const std::exception& e)
                    {
                        std::lock_guard<std::mutex> lock(errorMutex);
                        if (!hasError) { hasError = true; errorMessage = e.what(); }
                    }
                }));
            }
            for (size_t t = 0; t < workers.size(); ++t) workers[t].join();
            if (hasError) throw PclError(errorMessage);

            long long decodedBytes = 0, yielded = 0;
            for (size_t i = 0; i < outcomes.size(); ++i)
            {
                const BlockOutcome& outcome = outcomes[i];
                state.skippedStreams += outcome.skippedStreams;
                state.unusableBlocks += outcome.unusableBlocks;
                state.incompleteBlocks += outcome.incompleteBlocks;
                state.dropped += outcome.dropped;
                decodedBytes += outcome.decodedBytes;
                if (decodedBytes > decodedLimit)
                    throw PclError(corrupt("the point data decompresses to more than the accepted total size."));
                if (!outcome.valid || !outcome.usable) continue;
                ++state.blocksRead;
                for (size_t k = 0; k < outcome.points.size() && yielded < limit; ++k)
                {
                    Point point = outcome.points[k];
                    point.index = (uint64_t)yielded;
                    result.push_back(point);
                    ++yielded;
                }
                if (yielded >= limit) break;
            }
            if (yielded < limit) reportIncompleteData(state, options.strict, NULL);
            return;
        }

        long long decodedBytes = 0;
        UnpackState unpack;
        bool complete = true;
        for (size_t i = 0; i < selected.size(); ++i)
        {
            DecodeResult decoded = decodeBlock(in, fileLength, selected[i].start, selected[i].length);
            state.skippedStreams += decoded.skippedStreams;
            state.unusableBlocks += decoded.unusableBlocks;
            state.incompleteBlocks += decoded.incompleteBlocks;
            decodedBytes += decoded.decodedBytes;
            if (decodedBytes > decodedLimit)
                throw PclError(corrupt("the point data decompresses to more than the accepted total size."));
            if (!decoded.block.hasLayout && decoded.block.frames.size() < 4) continue;

            ++state.blocksRead;
            unpackBlock(decoded.block, step, applyTransform, _transform, limit, unpack, result);
            if (unpack.hitLimit) { complete = false; break; }
        }
        if (complete) reportIncompleteData(state, options.strict, NULL);
    }

private:
    std::string _path;
    LgsxEntry _entry;
    bool _hasEntry;
    std::vector<uint64_t> _blockStarts;
    Transform _transform;
    bool _hasTranslation;
    long long _declaredCount;
    bool _unsupportedLegacy;

    bool belongsToScan(uint64_t blockStart) const
    {
        if (_blockStarts.empty()) return true;
        return std::binary_search(_blockStarts.begin(), _blockStarts.end(), blockStart);
    }

};

Document openLgsContainer(const std::string& path)
{
    if (!fileExists(path)) throw PclError("Leica LGSx file not found: " + path);
    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
    if (!in) throw PclError("Cannot open point cloud file: " + path);
    uint64_t fileLength = streamLength(in);
    if (fileLength < 16)
        throw PclError(corrupt("not a Leica LGSx file, container signature mismatch."));
    std::vector<unsigned char> magic = readRange(in, 0, 16, "the container signature");
    if (!asciiMatch(&magic[0], CONTAINER_MAGIC, 16))
        throw PclError(corrupt("not a Leica LGSx file, container signature mismatch."));

    bool legacy = false;
    bool haveFooterKind = false;
    const size_t footerLength = 19 + 1 + sizeof(uint32_t) + sizeof(uint64_t);
    if (fileLength >= footerLength)
    {
        std::vector<unsigned char> footer = readRange(in, fileLength - footerLength, footerLength,
                                                       "the container footer");
        if (asciiMatch(&footer[0], "Leica Project File ", 19))
        {
            haveFooterKind = true;
            legacy = footer[19] == '*';
        }
    }
    if (!haveFooterKind) legacy = endsWithIgnoreCase(path, ".lgs");

    std::string guid, version;
    uint64_t tailLength = std::min<uint64_t>(TAIL_BYTES, fileLength);
    if (tailLength > 0)
    {
        std::vector<unsigned char> tail = readRange(in, fileLength - tailLength,
                                                     clampSize(tailLength), "the container tail");
        std::string tailText((const char*)&tail[0], tail.size());
        guid = findGuid(tailText);
        version = findVersion(tailText);
    }

    Document document;
    document.kind = legacy ? FileKind::LeicaLgs : FileKind::LeicaLgsx;
    document.filePath = path;
    document.fileSize = fileLength;
    if (!guid.empty()) document.metadata["ProjectGuid"] = guid;
    if (!version.empty()) document.metadata["SoftwareVersion"] = version;
    document.metadata["Format"] = legacy ? "Leica LGS" : "Leica LGSx";

    if (fileLength < 8 + 4)
        throw PclError(corrupt("table of contents offset is outside the file."));
    std::vector<unsigned char> tocOffsetBytes = readRange(in, fileLength - 8, 8, "the table of contents offset");
    uint64_t tocOffset = readU64(&tocOffsetBytes[0]);
    if (tocOffset == 0 || tocOffset > fileLength - 8 - 4)
        throw PclError(corrupt("table of contents offset is outside the file."));

    std::vector<unsigned char> countBytes = readRange(in, tocOffset, 4, "the table of contents");
    uint32_t entryCount = readU32(&countBytes[0]);
    if (entryCount > MAX_TOC_ENTRIES)
        throw PclError(corrupt("table of contents declares " + numberText(entryCount) +
                               " entries; at most 10000 are accepted."));
    if (entryCount == 0) return document;

    uint64_t tocTableEnd = tocOffset + 4 + (uint64_t)entryCount * 8;
    if (tocTableEnd > fileLength - 8) throw PclError(truncated("the complete table of contents"));
    std::vector<unsigned char> offsets = readRange(in, tocOffset + 4,
                                                    (size_t)entryCount * 8,
                                                    "the table of contents");

    std::vector<LgsxEntry> entries;
    std::vector<LgsxSetup> setups;
    std::vector<std::string> setupIds;
    size_t pointCloudIndex = entries.size();

    for (uint32_t i = 0; i < entryCount; ++i)
    {
        uint64_t entryOffset = readU64(&offsets[(size_t)i * 8]);
        if (entryOffset >= fileLength)
        {
            document.addWarning("Table of contents entry " + numberText(i) +
                                " points outside the file and was skipped.");
            continue;
        }
        std::vector<unsigned char> header(ENTRY_HEADER_BYTES, 0);
        in.clear();
        in.seekg((std::streamoff)entryOffset, std::ios::beg);
        if (!in) header.clear();
        else header.resize((size_t)in.read((char*)&header[0], (std::streamsize)ENTRY_HEADER_BYTES).gcount());
        in.clear();
        size_t headerBytes = header.size();
        if (headerBytes < 32)
        {
            document.addWarning("Table of contents entry " + numberText(i) +
                                " is truncated and was skipped.");
            continue;
        }

        uint16_t nameLength = readU16(&header[10]);
        std::string name;
        uint64_t payloadOffset = entryOffset, payloadLength = 0;
        bool layoutParsed = nameLength > 0 && nameLength <= 120 &&
                            (size_t)12 + nameLength + 17 <= headerBytes;
        if (layoutParsed)
        {
            name.assign((const char*)&header[12], nameLength);
            while (!name.empty() && name[name.size() - 1] == '\0') name.erase(name.size() - 1);
            size_t postName = 12 + nameLength;
            payloadOffset = readU64(&header[postName + 1]);
            payloadLength = readU64(&header[postName + 9]);
        }
        else
        {
            name = "Entry_" + numberText(i);
            document.addWarning("Table of contents entry " + numberText(i) +
                                " has an unrecognised layout; its payload location is unknown.");
        }

        bool isPointCloud = layoutParsed && equalsIgnoreCase(name, "PointCloud");
        if (layoutParsed && (payloadOffset >= fileLength ||
                             payloadLength > fileLength - payloadOffset))
        {
            if (isPointCloud)
                throw PclError(corrupt("point data entry declares a payload outside the file."));
            document.addWarning("Entry '" + name + "' declares a payload range outside the file.");
        }

        LgsxEntry entry;
        entry.name = name;
        entry.offset = payloadOffset;
        entry.length = payloadLength;
        entries.push_back(entry);
        if (isPointCloud) pointCloudIndex = entries.size() - 1;

        if (!layoutParsed || !startsWithIgnoreCase(name, "SETUP-")) continue;
        size_t lastDash = name.find_last_of('-');
        if (lastDash == std::string::npos || lastDash == 0) continue;
        std::string setupId = name.substr(lastDash + 1);
        bool known = false;
        for (size_t k = 0; k < setupIds.size(); ++k)
            if (lowerCase(setupIds[k]) == lowerCase(setupId)) known = true;
        if (!known) setupIds.push_back(setupId);

        LgsxSetup setup;
        setup.id = setupId;
        setup.name = name;
        setup.offset = payloadOffset;
        setup.length = payloadLength;
        if (!legacy) readSetupRecord(in, entry, setup);
        setups.push_back(setup);
    }

    bool hasEntry = pointCloudIndex < entries.size();
    LgsxEntry pointCloud;
    if (hasEntry) pointCloud = entries[pointCloudIndex];
    bool unsupportedLegacy = false;

    if (legacy && hasEntry && pointCloud.length >= 4)
    {
        bool readableHeader = false;
        if (pointCloud.offset <= fileLength && fileLength - pointCloud.offset >= 4)
        {
            std::vector<unsigned char> head = readRange(in, pointCloud.offset, 4, "the point data header");
            readableHeader = asciiMatch(&head[0], POINT_DATA_MAGIC, 4);
        }
        if (!readableHeader)
        {
            ScanPtr legacyScan;
            if (tryOpenLegacy(in, fileLength, path, pointCloud, legacyScan))
            {
                document.scans.push_back(legacyScan);
                return document;
            }
            unsupportedLegacy = true;
        }
    }

    std::vector<std::vector<uint64_t> > assignments;
    bool assigned = false;
    if (hasEntry && !unsupportedLegacy)
        assigned = assignBlocksToSetups(in, fileLength, pointCloud, setups, assignments);

    long long declaredCount = -1;
    if (hasEntry && !unsupportedLegacy) readDeclaredPointCount(in, pointCloud, declaredCount);

    if (assigned)
    {
        for (size_t i = 0; i < setups.size(); ++i)
        {
            if (assignments[i].empty()) continue;
            std::sort(assignments[i].begin(), assignments[i].end());
            Transform transform;
            if (setups[i].hasTranslation) transform.translation = setups[i].translation;
            ScanPtr scan(new LgsxScan(path, pointCloud, true, assignments[i], transform,
                                     setups[i].hasTranslation,
                                     setups[i].pointCount >= 0 ? setups[i].pointCount : -1,
                                     false));
            scan->id = setups[i].id;
            scan->name = setups[i].name;
            scan->pointCount = setups[i].pointCount >= 0 ? setups[i].pointCount :
                countLgsxPoints(path, pointCloud, assignments[i]);
            bool scanColors = false, scanIntensities = false, scanNormals = false;
            detectLgsxChannels(path, pointCloud, assignments[i], scanColors, scanIntensities, scanNormals);
            scan->hasColors = scanColors;
            scan->hasIntensities = scanIntensities;
            scan->hasNormals = scanNormals;
            scan->bounds = setups[i].bounds;
            ReadState scanState;
            collectLgsxIncompleteState(path, pointCloud, assignments[i], scanState);
            reportIncompleteData(scanState, false, &document);
            document.scans.push_back(scan);
        }
        document.addWarning("The container lists " + numberText((long long)setups.size()) +
                            " setups; its points are assigned to " +
                            numberText((long long)document.scans.size()) + " of them.");
        document.addWarning("The poses and the bounds of " +
                            numberText((long long)document.scans.size()) +
                            " setups are read and applied.");
    }
    else
    {
        if (!setupIds.empty() || hasEntry)
        {
            LgsxEntry emptyEntry;
            Transform identity;
            std::vector<uint64_t> noBlocks;
            ScanPtr scan(new LgsxScan(path, hasEntry ? pointCloud : emptyEntry, hasEntry,
                                     noBlocks, identity, false, declaredCount,
                                     unsupportedLegacy));
            scan->id = "unified-cloud";
            scan->name = stemName(path);
            scan->pointCount = unsupportedLegacy ? 0 :
                (declaredCount >= 0 ? declaredCount : countLgsxPoints(path, pointCloud, noBlocks));
            if (hasEntry && !unsupportedLegacy)
            {
                bool scanColors = false, scanIntensities = false, scanNormals = false;
                detectLgsxChannels(path, pointCloud, noBlocks, scanColors, scanIntensities, scanNormals);
                scan->hasColors = scanColors;
                scan->hasIntensities = scanIntensities;
                scan->hasNormals = scanNormals;
                ReadState scanState;
                collectLgsxIncompleteState(path, pointCloud, noBlocks, scanState);
                reportIncompleteData(scanState, false, &document);
            }
            document.scans.push_back(scan);
        }
        if (!setupIds.empty() && !unsupportedLegacy)
            document.addWarning("The container lists " + numberText((long long)setupIds.size()) +
                                " setup entries; points are not assigned to them and are returned as one scan.");
    }

    if (unsupportedLegacy) document.addWarning(LEGACY_UNSUPPORTED_MESSAGE);
    else if (!document.scans.empty())
    {
        if (!hasEntry)
            document.addWarning("No point data entry was found; scans have no readable points.");
        else if (!assigned)
            document.addWarning("Scan poses and bounds are not read; points are reported in container coordinates.");
    }
    return document;
}

// ---------------------------------------------------------------------------
// PTG (PtgDocument.cs / PtgHeader.cs / PtgScan.cs)
// ---------------------------------------------------------------------------

const unsigned char PTG_TAG[4] = { 'P', 'T', 'G', 0x00 };
const uint32_t PTG_MAGIC = 0x928FA3C7;
const size_t PTG_MAX_HEADER_BYTES = 1u << 20;
const size_t PTG_MAX_NAME_BYTES = 256;
const uint64_t PTG_MAX_DIMENSION = 100000;
const uint64_t PTG_MAX_GRID_CELLS = 1000000000ULL;

struct PtgHeader
{
    int rows, cols, properties;
    Transform transform;
    uint64_t columnOffset;
    std::string scanName, scannerName, scannerModel, softwareName, version, creationDate, creationTime;
    PtgHeader() : rows(0), cols(0), properties(0), columnOffset(0) {}

    bool hasFloat() const { return (properties & 0x01) != 0; }
    bool hasDouble() const { return (properties & 0x02) != 0; }
    bool hasIntensity() const { return (properties & 0x04) != 0; }
    bool hasColors() const { return (properties & 0x08) != 0; }
    int recordSize() const
    {
        return (hasFloat() ? 12 : 24) + (hasIntensity() ? 4 : 0) + (hasColors() ? 3 : 0);
    }
};

void readSequential(std::ifstream& in, unsigned char* destination, size_t count, const char* what)
{
    if (count == 0) return;
    in.read((char*)destination, (std::streamsize)count);
    if ((size_t)in.gcount() != count) throw PclError(truncated(what));
}

uint32_t readU32Sequential(std::ifstream& in, const char* what)
{
    unsigned char bytes[4];
    readSequential(in, bytes, sizeof(bytes), what);
    return readU32(bytes);
}

uint64_t currentOffset(std::ifstream& in)
{
    std::streamoff position = in.tellg();
    return position > 0 ? (uint64_t)position : 0;
}

std::string readPtgString(std::ifstream& in, const std::string& key)
{
    uint32_t length = readU32Sequential(in, "a PTG string length");
    if (length == 0 || length > PTG_MAX_HEADER_BYTES)
        throw PclError(corrupt("Invalid PTG " + key + " string length " + numberText(length) + "."));
    std::vector<unsigned char> bytes(length);
    readSequential(in, &bytes[0], length, ("PTG " + key + " string").c_str());
    size_t textLength = bytes[length - 1] == 0 ? length - 1 : length;
    return std::string((const char*)&bytes[0], textLength);
}

void readPtgTransform(std::ifstream& in, Transform& transform)
{
    unsigned char buffer[128];
    readSequential(in, buffer, sizeof(buffer), "PTG transform matrix");
    double raw[16];
    for (int i = 0; i < 16; ++i)
    {
        raw[i] = readF64(buffer + i * 8);
        if (!finite(raw[i])) throw PclError(corrupt("Non-finite numeric value in PTG transform."));
    }
    // The file stores row vectors with translation in the last row; Transform
    // applies column vectors with translation in the last column.
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            transform.matrix[(size_t)r * 4 + c] = raw[c * 4 + r];
    transform.hasMatrix = true;
}

PtgHeader parsePtgHeader(std::ifstream& in)
{
    unsigned char signature[8];
    readSequential(in, signature, sizeof(signature), "PTG 8-byte signature");
    if (!asciiMatch(signature, (const char*)PTG_TAG, 4))
        throw PclError(corrupt("Invalid PTG file tag."));
    if (readU32(signature + 4) != PTG_MAGIC)
        throw PclError(corrupt("Invalid PTG magic number."));

    PtgHeader header;
    uint64_t headerStart = currentOffset(in);
    bool haveRows = false, haveCols = false, haveProperties = false;
    unsigned char name[PTG_MAX_NAME_BYTES];
    bool ended = false;
    while (!ended)
    {
        if (currentOffset(in) - headerStart > PTG_MAX_HEADER_BYTES)
            throw PclError(corrupt("PTG header exceeds the 1 MiB limit."));
        uint32_t nameLength = readU32Sequential(in, "PTG header record name length");
        if (nameLength < 2 || nameLength > PTG_MAX_NAME_BYTES)
            throw PclError(corrupt("Invalid PTG header record name length " + numberText(nameLength) + "."));
        readSequential(in, name, nameLength, "PTG header record name");
        if (name[nameLength - 1] != 0)
            throw PclError(corrupt("PTG header record name is not NUL-terminated."));
        std::string key((const char*)name, nameLength - 1);

        if (key == "%%header_begin") continue;
        if (key == "%%header_end") { ended = true; continue; }
        if (key == "%%version")
        {
            uint32_t version = readU32Sequential(in, "PTG header version");
            if (version != 1)
                throw PclError(unsupported("PTG header version " + numberText(version) +
                                           "; only version 1 is described."));
            header.version = numberText(version);
        }
        else if (key == "%%cols")
        {
            uint32_t value = readU32Sequential(in, "PTG %%cols value");
            if (value > (uint32_t)std::numeric_limits<int>::max())
                throw PclError(corrupt("PTG %%cols value " + numberText(value) +
                                       " exceeds the supported range."));
            header.cols = (int)value;
            haveCols = true;
        }
        else if (key == "%%rows")
        {
            uint32_t value = readU32Sequential(in, "PTG %%rows value");
            if (value > (uint32_t)std::numeric_limits<int>::max())
                throw PclError(corrupt("PTG %%rows value " + numberText(value) +
                                       " exceeds the supported range."));
            header.rows = (int)value;
            haveRows = true;
        }
        else if (key == "%%properties")
        {
            header.properties = (int)readU32Sequential(in, "PTG %%properties value");
            haveProperties = true;
        }
        else if (key == "%%transform") readPtgTransform(in, header.transform);
        else if (key == "%%scan_name") header.scanName = readPtgString(in, key);
        else if (key == "%%scanner_name") header.scannerName = readPtgString(in, key);
        else if (key == "%%scanner_model") header.scannerModel = readPtgString(in, key);
        else if (key == "%%sw_name") header.softwareName = readPtgString(in, key);
        else if (key == "%%creation_date") header.creationDate = readPtgString(in, key);
        else if (key == "%%creation_time") header.creationTime = readPtgString(in, key);
        else throw PclError(unsupported("PTG header key '" + key + "'."));
    }

    if (!haveRows) throw PclError(corrupt("Missing %%rows in PTG header."));
    if (!haveCols) throw PclError(corrupt("Missing %%cols in PTG header."));
    if (!haveProperties) throw PclError(corrupt("Missing %%properties in PTG header."));
    if (header.rows <= 0 || header.cols <= 0)
        throw PclError(corrupt("PTG dimensions must be positive."));
    if ((uint64_t)header.rows > PTG_MAX_DIMENSION || (uint64_t)header.cols > PTG_MAX_DIMENSION ||
        (uint64_t)header.rows * (uint64_t)header.cols > PTG_MAX_GRID_CELLS)
        throw PclError(corrupt("PTG dimensions exceed supported limits."));
    if (header.hasFloat() == header.hasDouble())
        throw PclError(corrupt("PTG properties must specify exactly one of float (0x1) or double (0x2) coordinates."));
    if ((header.properties & ~0x0F) != 0)
        throw PclError(corrupt("Unsupported PTG property bits: " +
                               hexText((unsigned int)header.properties) + "."));
    header.columnOffset = currentOffset(in);
    return header;
}

class PtgScan : public Scan
{
public:
    PtgScan(const std::string& path, const PtgHeader& header,
            const std::vector<int64_t>& columnOffsets, long long validCount)
        : _path(path), _header(header), _columnOffsets(columnOffsets), _validCount(validCount) {}

    virtual void readPoints(std::vector<Point>& result, const ReadOptions& options) const
    {
        if (_validCount == 0 || options.maxPoints == 0) return;
        std::ifstream in(_path.c_str(), std::ios::in | std::ios::binary);
        if (!in) throw PclError("Cannot open point cloud file: " + _path);
        uint64_t fileLength = streamLength(in);

        size_t maskSize = (size_t)((_header.rows + 7) / 8);
        int recordSize = _header.recordSize();
        std::vector<unsigned char> mask(maskSize);
        std::vector<unsigned char> record((size_t)recordSize);
        unsigned int step = subsampleStep(options);
        long long limit = options.maxPoints < 0 ? std::numeric_limits<long long>::max() : options.maxPoints;
        uint64_t validIndex = 0, yielded = 0;

        for (size_t c = 0; c < _columnOffsets.size(); ++c)
        {
            uint64_t offset = (uint64_t)_columnOffsets[c];
            if (offset > fileLength || fileLength - offset < (uint64_t)maskSize)
                throw PclError(truncated("PTG column mask"));
            readRange(in, offset, &mask[0], maskSize, "a PTG column mask");
            uint64_t nextRecord = offset + (uint64_t)maskSize;
            for (int r = 0; r < _header.rows; ++r)
            {
                size_t byteIndex = (size_t)(r >> 3);
                int bit = 7 - (r & 7);
                if ((mask[byteIndex] & (1 << bit)) == 0) continue;
                uint64_t recordOffset = nextRecord;
                nextRecord += (uint64_t)recordSize;
                if ((validIndex++ % step) != 0) continue;
                if (recordOffset > fileLength || fileLength - recordOffset < (uint64_t)recordSize)
                    throw PclError(truncated("PTG point records"));
                readRange(in, recordOffset, &record[0], (size_t)recordSize,
                          "a PTG point record");

                size_t pos = 0;
                double x = 0.0, y = 0.0, z = 0.0;
                if (_header.hasDouble())
                {
                    x = readF64(&record[pos]); pos += 8;
                    y = readF64(&record[pos]); pos += 8;
                    z = readF64(&record[pos]); pos += 24;
                }
                else
                {
                    x = readF32(&record[pos]); pos += 4;
                    y = readF32(&record[pos]); pos += 4;
                    z = readF32(&record[pos]); pos += 12;
                }
                if (!finite(x) || !finite(y) || !finite(z)) continue;

                Point point;
                point.position = Vec3(x, y, z);
                if (_header.hasIntensity())
                {
                    point.intensity = readF32(&record[pos]);
                    point.hasIntensity = true;
                    pos += 4;
                }
                if (_header.hasColors())
                {
                    point.color = Color(record[pos], record[pos + 1], record[pos + 2]);
                    point.hasColor = true;
                }
                if (options.applyTransform && !transform.isIdentity())
                    point.position = transform.apply(point.position);
                point.index = yielded++;
                result.push_back(point);
                if ((long long)yielded >= limit) return;
            }
        }
    }

private:
    std::string _path;
    PtgHeader _header;
    std::vector<int64_t> _columnOffsets;
    long long _validCount;
};

void createPtgScan(const std::string& path, const std::string& id,
                   const std::string& defaultName, Document& document)
{
    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
    if (!in) throw PclError("Cannot open point cloud file: " + path);
    uint64_t fileLength = streamLength(in);
    if (fileLength < 8) throw PclError(truncated("PTG file signature"));

    PtgHeader header = parsePtgHeader(in);
    int cols = header.cols, rows = header.rows;
    uint64_t colTableSize = (uint64_t)cols * 8;
    if (header.columnOffset > fileLength || colTableSize > fileLength - header.columnOffset)
        throw PclError(truncated("PTG column offset table"));
    std::vector<unsigned char> table = readRange(in, header.columnOffset,
                                                  clampSize(colTableSize),
                                                  "PTG column offset table");
    size_t maskSize = (size_t)((rows + 7) / 8);
    int recordSize = header.recordSize();
    std::vector<unsigned char> mask(maskSize);
    std::vector<int64_t> offsets((size_t)cols, 0);
    long long totalValid = 0;

    for (int c = 0; c < cols; ++c)
    {
        int64_t offset = (int64_t)readU64(&table[(size_t)c * 8]);
        if (offset < (int64_t)(header.columnOffset + colTableSize) ||
            (uint64_t)offset > fileLength - maskSize)
            throw PclError(corrupt("PTG column " + numberText(c) + " offset " +
                                   numberText(offset) + " is invalid."));
        offsets[(size_t)c] = offset;
    }
    for (size_t c = 0; c < offsets.size(); ++c)
    {
        readRange(in, (uint64_t)offsets[c], &mask[0], maskSize, "a PTG row mask");
        int validInColumn = 0;
        for (int r = 0; r < rows; ++r)
            if ((mask[(size_t)(r >> 3)] & (1 << (7 - (r & 7)))) != 0) ++validInColumn;
        uint64_t dataSize = (uint64_t)validInColumn * (uint64_t)recordSize;
        if ((uint64_t)offsets[c] + maskSize + dataSize > fileLength)
            throw PclError(truncated("PTG column " + numberText((long long)c) + " data"));
        totalValid += validInColumn;
    }

    ScanPtr scan(new PtgScan(path, header, offsets, totalValid));
    scan->id = id;
    scan->name = !trim(header.scanName).empty() ? header.scanName :
        (!defaultName.empty() ? defaultName : stemName(path));
    scan->pointCount = totalValid;
    scan->hasColors = header.hasColors();
    scan->hasIntensities = header.hasIntensity();
    scan->transform = header.transform;
    scan->properties["Columns"] = numberText(header.cols);
    scan->properties["Rows"] = numberText(header.rows);
    scan->properties["GridSize"] = numberText((long long)header.rows * (long long)header.cols);
    scan->properties["ValidPoints"] = numberText(totalValid);
    scan->properties["CoordinateType"] = header.hasDouble() ? "double" : "float";
    scan->properties["HasIntensity"] = header.hasIntensity() ? "true" : "false";
    scan->properties["HasColors"] = header.hasColors() ? "true" : "false";
    if (!header.version.empty()) scan->properties["Version"] = header.version;
    if (!header.scannerName.empty()) scan->properties["ScannerName"] = header.scannerName;
    if (!header.scannerModel.empty()) scan->properties["ScannerModel"] = header.scannerModel;
    if (!header.softwareName.empty()) scan->properties["SoftwareName"] = header.softwareName;
    if (!header.creationDate.empty()) scan->properties["CreationDate"] = header.creationDate;
    if (!header.creationTime.empty()) scan->properties["CreationTime"] = header.creationTime;
    document.scans.push_back(scan);
}
} // namespace

Document openLeicaLgs(const std::string& path, const ReadOptions& options)
{
    (void)options;
    return openLgsContainer(path);
}

Document openLeicaLgsx(const std::string& path, const ReadOptions& options)
{
    (void)options;
    return openLgsContainer(path);
}

Document openLeicaPtg(const std::string& path, const ReadOptions& options)
{
    (void)options;
    if (!fileExists(path)) throw PclError("PTG file not found: " + path);

    Document document;
    document.kind = FileKind::LeicaPtg;
    document.filePath = path;
    document.fileSize = fileLength(path);

    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
    if (!in) throw PclError("Cannot open point cloud file: " + path);
    uint64_t headLength = streamLength(in);
    std::vector<unsigned char> head;
    if (headLength >= 8) head = readRange(in, 0, 8, "PTG 8-byte signature");
    if (head.size() >= 8 && asciiMatch(&head[0], (const char*)PTG_TAG, 4) &&
        readU32(&head[4]) == PTG_MAGIC)
    {
        createPtgScan(path, "scan-0", stemName(path), document);
        document.metadata["Format"] = "Leica Cyclone PTG";
        document.metadata["Scans"] = "1";
        document.metadata["TotalPoints"] = numberText(document.scans.empty() ? 0 :
                                                       document.scans[0]->pointCount);
        return document;
    }

    std::string text = readTextFile(path);
    std::istringstream lines(text);
    std::string line;
    std::vector<std::string> scanPaths;
    std::string directory = directoryOf(path);
    if (directory.empty()) directory = ".";
    while (std::getline(lines, line))
    {
        line = trim(line);
        if (line.empty()) continue;
        std::string lower = lowerCase(line);
        if (startsWith(lower, "ptg index") || startsWith(line, "---") ||
            startsWith(line, "#") || startsWith(line, "//")) continue;
        std::string combined;
        std::string error;
        if (!safePathCombine(directory, line, combined, &error))
            throw PclError(corrupt(error.empty() ? "invalid PTG index path." : error));
        scanPaths.push_back(combined);
    }
    if (scanPaths.empty())
        throw PclError(corrupt("PTG index file contains no scan references."));

    for (size_t i = 0; i < scanPaths.size(); ++i)
    {
        if (!fileExists(scanPaths[i]))
            throw PclError("Referenced PTG scan file not found: " + scanPaths[i]);
        createPtgScan(scanPaths[i], "scan-" + numberText((long long)i), stemName(scanPaths[i]), document);
    }
    document.metadata["Format"] = "Leica Cyclone PTG";
    document.metadata["Scans"] = numberText((long long)document.scans.size());
    document.metadata["TotalPoints"] = numberText(document.totalPointCount());
    return document;
}
}
