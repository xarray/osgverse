// Cloud Optimized Point Cloud (COPC) reader.
// Ported from PclIO (MIT) src/PclIO/Formats/Copc/CopcDocument.cs,
// CopcHierarchy.cs and CopcScan.cs. The octree hierarchy pages are resolved
// lazily and each node chunk is decompressed independently with the in-tree
// LASzip point reader, without reading the whole file sequentially.

#include "PclRead.h"
#include "PclSupport.h"

#include "3rdparty/laszip/bytestreamin_array.hpp"
#include "3rdparty/laszip/lasreadpoint.hpp"
#include "3rdparty/laszip/laszip.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <queue>
#include <set>
#include <string>
#include <vector>

namespace pclio
{
namespace
{
const size_t CopcMaxHierarchyPages = 10000;
const size_t CopcMaxPageBytes = 16u * 1024u * 1024u;
const size_t CopcEntrySize = 32;

struct CopcInfo
{
    Vec3 center;
    double halfSize, spacing;
    uint64_t rootHierarchyOffset, rootHierarchySize;
    CopcInfo() : halfSize(0.0), spacing(0.0), rootHierarchyOffset(0), rootHierarchySize(0) {}
};

struct CopcNode
{
    int level, x, y, z;
    Bounds bounds;
    uint64_t offset;
    int byteSize, pointCount;
    CopcNode() : level(0), x(0), y(0), z(0), offset(0), byteSize(0), pointCount(0) {}
};

std::string copcCorrupt(const std::string& message) { return "Malformed point cloud file: " + message; }
std::string copcTruncated(const std::string& what) { return "Point cloud file is truncated; expected " + what + "."; }

bool readFileRange(std::ifstream& in, uint64_t offset, size_t length, std::vector<unsigned char>& out)
{
    out.resize(length);
    in.clear();
    in.seekg((std::streamoff)offset, std::ios::beg);
    if (!in) return false;
    if (length == 0) return true;
    in.read((char*)&out[0], (std::streamsize)length);
    return (size_t)in.gcount() == length;
}

Bounds copcNodeBounds(const CopcInfo& info, int level, int x, int y, int z)
{
    double side = (2.0 * info.halfSize) / std::pow(2.0, (double)level);
    Vec3 mn(info.center.x - info.halfSize + x * side,
            info.center.y - info.halfSize + y * side,
            info.center.z - info.halfSize + z * side);
    return Bounds(mn, Vec3(mn.x + side, mn.y + side, mn.z + side));
}

std::string copcEpsgFromGeoTiff(const unsigned char* data, size_t length)
{
    if (!data || length < 14) return std::string();
    unsigned short keyCount = readU16(data + 6);
    if (keyCount == 0 || keyCount > 1024 || 8u + keyCount * 8u > length) return std::string();
    for (int pass = 0; pass < 2; ++pass)
    {
        unsigned short wanted = (pass == 0) ? 3072u : 2048u;
        for (unsigned short k = 0; k < keyCount; ++k)
        {
            const unsigned char* entry = data + 8u + k * 8u;
            if (readU16(entry) != wanted) continue;
            unsigned short code = readU16(entry + 6);
            if (code == 0 || code == 32767) continue;
            return "EPSG:" + std::to_string((int)code);
        }
    }
    return std::string();
}

std::string copcWktFromEvlr(std::ifstream& in, uint64_t start, uint32_t count)
{
    if (!count || !start) return std::string();
    uint64_t position = start;
    for (uint32_t i = 0; i < count; ++i)
    {
        std::vector<unsigned char> header;
        if (!readFileRange(in, position, 60, header)) break;
        std::string userId = asciiZ((const char*)&header[0], 16);
        unsigned short recordId = readU16(&header[16]);
        uint64_t length = readU64(&header[20]);
        position += 60;
        if (length > (64ull << 20)) break;
        if (userId == "LASF_Projection" && recordId == 2112 && length > 0)
        {
            std::vector<unsigned char> data;
            if (readFileRange(in, position, (size_t)length, data))
                return asciiZ((const char*)&data[0], data.size());
        }
        position += length;
    }
    return std::string();
}

class CopcScan : public Scan
{
public:
    CopcScan(const std::string& path, int pointFormat, int recordLength, Vec3 scale, Vec3 offset,
             const std::vector<CopcNode>& nodes, const std::vector<unsigned char>& laszipVlr,
             const Bounds& bounds, uint64_t filePointCount)
        : _path(path), _pointFormat(pointFormat), _recordLength(recordLength), _scale(scale),
          _offset(offset), _nodes(nodes), _laszipVlr(laszipVlr)
    {
        this->id = "copc_root";
        this->name = "COPC Octree";
        this->pointCount = (long long)filePointCount;
        this->bounds = bounds;
        this->hasColors = (pointFormat == 2 || pointFormat == 3 || pointFormat == 5 ||
                           pointFormat == 7 || pointFormat == 8 || pointFormat == 10);
        this->hasIntensities = true;
        this->properties["Format"] = "Cloud Optimized Point Cloud (COPC)";
        this->properties["PointFormat"] = std::to_string((long long)pointFormat);
        this->properties["NodeCount"] = std::to_string((long long)nodes.size());
    }

    virtual void readPoints(std::vector<Point>& result, const ReadOptions& options) const
    {
        if (pointCount <= 0 || _nodes.empty() || options.maxPoints == 0) return;
        long long limit = options.maxPoints < 0 ? std::numeric_limits<long long>::max() : options.maxPoints;
        int step = std::max(1, (int)options.subsampleStep);
        std::ifstream in(_path.c_str(), std::ios::in | std::ios::binary);
        if (!in) throw PclError("Cannot open point cloud file: " + _path);

        Bounds query;
        bool canSkipNodes = options.hasBounds && step == 1 && options.applyTransform && transform.isIdentity();
        if (canSkipNodes)
        {
            const double margin = std::max(std::fabs(_scale.x), std::max(std::fabs(_scale.y),
                                           std::fabs(_scale.z))) * 2.0 + 1e-9;
            query = Bounds(Vec3(options.boundsFilter.min.x - margin, options.boundsFilter.min.y - margin,
                                options.boundsFilter.min.z - margin),
                           Vec3(options.boundsFilter.max.x + margin, options.boundsFilter.max.y + margin,
                                options.boundsFilter.max.z + margin));
        }

        long long globalIndex = 0, yielded = 0;
        for (size_t n = 0; n < _nodes.size() && yielded < limit; ++n)
        {
            const CopcNode& node = _nodes[n];
            if (node.pointCount <= 0) continue;
            if (canSkipNodes && !node.bounds.intersects(query)) continue;
            if (node.byteSize <= 0 || node.byteSize > (64 << 20))
                throw PclError(copcCorrupt("COPC chunk byte size is outside the supported range."));
            if (node.offset + (uint64_t)node.byteSize > fileLength(_path))
                throw PclError(copcTruncated("COPC point chunk data"));

            std::vector<unsigned char> chunk;
            if (!readFileRange(in, node.offset, (size_t)node.byteSize, chunk))
                throw PclError(copcTruncated("COPC point chunk data"));

            // Each COPC chunk is an independent LAZ chunk. Prefix an 8-byte chunk
            // table pointer of zero so LASreadPoint treats it as an interrupted
            // writer and decodes the chunk directly without seeking a table.
            std::vector<unsigned char> buffer(8 + chunk.size(), 0);
            if (!chunk.empty()) std::memcpy(&buffer[8], &chunk[0], chunk.size());

            LASzip laszip;
            bool haveItems = false;
            if (!_laszipVlr.empty() && _laszipVlr.size() < 65536 &&
                laszip.unpack(&_laszipVlr[0], (int)_laszipVlr.size()))
            {
                haveItems = (laszip.num_items > 0 && laszip.items != 0 && laszip.compressor != 0);
            }
            if (!haveItems)
            {
                laszip.setup((unsigned char)_pointFormat, (unsigned short)_recordLength,
                             _pointFormat >= 6 ? LASZIP_COMPRESSOR_LAYERED_CHUNKED :
                                                 LASZIP_COMPRESSOR_POINTWISE_CHUNKED);
            }
            if (laszip.num_items == 0 || !laszip.items)
                throw PclError("Unsupported point cloud feature: COPC has no usable LASzip items.");
            laszip.chunk_size = (unsigned int)std::max(1, node.pointCount);

            LASreadPoint reader(LASZIP_DECOMPRESS_SELECTIVE_ALL);
            if (!reader.setup(laszip.num_items, laszip.items, &laszip))
                throw PclError("Unsupported point cloud feature: cannot configure COPC chunk decoder.");
            ByteStreamInArrayLE stream(&buffer[0], (I64)buffer.size());
            if (!reader.init(&stream))
                throw PclError(copcCorrupt("cannot initialize COPC chunk decoder."));

            std::vector<size_t> itemOffsets((size_t)laszip.num_items, 0);
            size_t offset = 0;
            int pointItem = -1, colorItem = -1;
            for (int i = 0; i < laszip.num_items; ++i)
            {
                itemOffsets[(size_t)i] = offset;
                offset += laszip.items[i].size;
                if (laszip.items[i].type == LASitem::POINT10 || laszip.items[i].type == LASitem::POINT14)
                    if (pointItem < 0) pointItem = i;
                if (laszip.items[i].type == LASitem::RGB12 || laszip.items[i].type == LASitem::RGB14 ||
                    laszip.items[i].type == LASitem::RGBNIR14)
                    if (colorItem < 0) colorItem = i;
            }
            if (pointItem < 0 || offset > (size_t)_recordLength + 16)
                throw PclError("Unsupported point cloud feature: COPC point item layout is not supported.");
            const bool classic = (laszip.items[pointItem].type == LASitem::POINT10);

            std::vector<unsigned char> record(std::max<size_t>(offset, 64), 0);
            std::vector<U8*> pointers((size_t)laszip.num_items, NULL);
            for (int i = 0; i < laszip.num_items; ++i)
                pointers[(size_t)i] = &record[itemOffsets[(size_t)i]];

            for (int p = 0; p < node.pointCount; ++p)
            {
                if (!reader.read(&pointers[0]))
                    throw PclError(copcCorrupt("COPC point chunk is corrupt."));
                long long rawIndex = globalIndex++;
                if (rawIndex % step != 0) continue;
                const unsigned char* pt = &record[itemOffsets[(size_t)pointItem]];
                int32_t ix = readI32(pt + 0), iy = readI32(pt + 4), iz = readI32(pt + 8);
                Point point;
                point.position = Vec3(_offset.x + ix * _scale.x, _offset.y + iy * _scale.y,
                                      _offset.z + iz * _scale.z);
                if (!finite(point.position)) continue;
                point.hasIntensity = true;
                point.intensity = (float)readU16(pt + 12) / 65535.0f;
                if (classic)
                {
                    point.hasClassification = true;
                    point.hasClassificationFlags = true;
                    point.classification = (uint8_t)(pt[15] & 0x1F);
                    point.classificationFlags = (uint8_t)((pt[15] >> 5) & 0x07);
                }
                else
                {
                    point.hasClassification = true;
                    point.hasClassificationFlags = true;
                    point.classification = pt[16];
                    point.classificationFlags = (uint8_t)(pt[15] & 0x0F);
                }
                if (colorItem >= 0)
                {
                    const unsigned char* color = &record[itemOffsets[(size_t)colorItem]];
                    point.hasColor = true;
                    point.color = Color(clampByte(readU16(color + 0) / 257.0),
                                        clampByte(readU16(color + 2) / 257.0),
                                        clampByte(readU16(color + 4) / 257.0));
                }
                if (options.applyTransform && !transform.isIdentity())
                    point.position = transform.apply(point.position);
                point.index = (uint64_t)yielded;
                result.push_back(point);
                ++yielded;
                if (yielded >= limit) break;
            }
            reader.done();
        }
    }

private:
    std::string _path;
    int _pointFormat, _recordLength;
    Vec3 _scale, _offset;
    std::vector<CopcNode> _nodes;
    std::vector<unsigned char> _laszipVlr;
};
}

Document openCopc(const std::string& path, const ReadOptions& options)
{
    (void)options;
    if (!fileExists(path)) throw PclError("COPC file not found: " + path);
    uint64_t fileSize = fileLength(path);
    if (fileSize < 375) throw PclError(copcTruncated("COPC LAS 1.4 header"));
    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
    if (!in) throw PclError("Cannot open point cloud file: " + path);
    std::vector<unsigned char> header;
    if (!readFileRange(in, 0, 375, header)) throw PclError(copcTruncated("COPC LAS 1.4 header"));
    if (std::memcmp(&header[0], "LASF", 4) != 0)
        throw PclError(copcCorrupt("not a LAS/COPC file, signature mismatch."));
    if (header[24] != 1 || header[25] < 4)
        throw PclError("Unsupported point cloud feature: COPC requires LAS version 1.4 or higher.");
    unsigned short headerSize = readU16(&header[94]);
    uint32_t pointDataOffset = readU32(&header[96]);
    uint32_t vlrCount = readU32(&header[100]);
    int pointFormat = header[104] & 0x3F;
    int recordLength = (int)readU16(&header[105]);
    if (headerSize < 375 || headerSize > fileSize || pointDataOffset < headerSize ||
        pointDataOffset > fileSize)
        throw PclError(copcCorrupt("COPC header offsets are outside the file."));
    if (vlrCount > 4096) throw PclError(copcCorrupt("COPC declares too many variable length records."));
    if (recordLength < 20) throw PclError(copcCorrupt("COPC point record length is smaller than 20 bytes."));

    uint64_t legacyCount = readU32(&header[107]);
    uint64_t extendedCount = readU64(&header[247]);
    uint64_t pointCount = extendedCount != 0 ? extendedCount : legacyCount;
    Vec3 scale(readF64(&header[131]), readF64(&header[139]), readF64(&header[147]));
    Vec3 offset(readF64(&header[155]), readF64(&header[163]), readF64(&header[171]));
    if (!finite(scale) || scale.x == 0.0 || scale.y == 0.0 || scale.z == 0.0)
        throw PclError(copcCorrupt("COPC scale factors must be non-zero and finite."));
    if (!finite(offset)) throw PclError(copcCorrupt("COPC coordinate offsets must be finite."));

    double maxX = readF64(&header[179]), minX = readF64(&header[187]);
    double maxY = readF64(&header[195]), minY = readF64(&header[203]);
    double maxZ = readF64(&header[211]), minZ = readF64(&header[219]);
    Bounds bounds;
    if (finite(maxX) && finite(minX) && finite(maxY) && finite(minY) &&
        finite(maxZ) && finite(minZ))
        bounds = Bounds(Vec3(minX, minY, minZ), Vec3(maxX, maxY, maxZ));

    CopcInfo info;
    bool haveInfo = false;
    std::string wkt, epsg;
    std::vector<unsigned char> laszipVlr;
    uint64_t position = headerSize;
    for (uint32_t i = 0; i < vlrCount; ++i)
    {
        if (position + 54 > pointDataOffset)
            throw PclError(copcCorrupt("COPC variable length record reaches past the point data."));
        std::vector<unsigned char> vlrHeader;
        if (!readFileRange(in, position, 54, vlrHeader))
            throw PclError(copcTruncated("COPC variable length record"));
        std::string userId = asciiZ((const char*)&vlrHeader[2], 16);
        unsigned short recordId = readU16(&vlrHeader[18]);
        unsigned short length = readU16(&vlrHeader[20]);
        position += 54;
        if (position + length > pointDataOffset)
            throw PclError(copcCorrupt("COPC variable length record reaches past the point data."));
        std::vector<unsigned char> data;
        if (length > 0 && !readFileRange(in, position, length, data))
            throw PclError(copcTruncated("COPC variable length record data"));
        if (userId == "copc" && recordId == 1)
        {
            if (length != 160)
                throw PclError(copcCorrupt("COPC info record has an invalid length."));
            info.center = Vec3(readF64(&data[0]), readF64(&data[8]), readF64(&data[16]));
            info.halfSize = readF64(&data[24]);
            info.spacing = readF64(&data[32]);
            info.rootHierarchyOffset = readU64(&data[40]);
            info.rootHierarchySize = readU64(&data[48]);
            haveInfo = true;
        }
        else if (userId == "laszip encoded" && (recordId == 22204 || recordId == 22205))
        {
            laszipVlr = data;
        }
        else if (userId == "LASF_Projection" && recordId == 2112)
        {
            wkt = asciiZ((const char*)&data[0], data.size());
        }
        else if (userId == "LASF_Projection" && recordId == 34735 && wkt.empty() && epsg.empty())
        {
            epsg = copcEpsgFromGeoTiff(&data[0], data.size());
        }
        position += length;
    }
    if (!haveInfo)
        throw PclError(copcCorrupt("COPC file is missing the required COPC info VLR (user 'copc', record 1)."));
    if (!(info.halfSize > 0.0) || !finite(info.halfSize))
        throw PclError(copcCorrupt("COPC halfSize must be positive and finite."));
    if (wkt.empty())
    {
        uint64_t evlrStart = readU64(&header[235]);
        uint32_t evlrCount = readU32(&header[243]);
        wkt = copcWktFromEvlr(in, evlrStart, evlrCount);
    }

    if (info.rootHierarchySize < CopcEntrySize && info.rootHierarchySize != 0)
        throw PclError(copcCorrupt("Invalid root hierarchy page size."));
    if (info.rootHierarchyOffset + info.rootHierarchySize > fileSize)
        throw PclError(copcTruncated("COPC root hierarchy page"));

    std::vector<CopcNode> nodes;
    struct PageRef { uint64_t offset; size_t size; };
    std::queue<PageRef> pages;
    std::set<uint64_t> visited;
    if (info.rootHierarchySize > 0) pages.push(PageRef{ info.rootHierarchyOffset, (size_t)info.rootHierarchySize });
    while (!pages.empty())
    {
        PageRef page = pages.front(); pages.pop();
        if (!visited.insert(page.offset).second)
            throw PclError(copcCorrupt("Cyclic COPC hierarchy page reference detected."));
        if (visited.size() > CopcMaxHierarchyPages)
            throw PclError(copcCorrupt("COPC hierarchy exceeds the page safety limit."));
        if (page.size < CopcEntrySize || page.size % CopcEntrySize != 0 || page.size > CopcMaxPageBytes)
            throw PclError(copcCorrupt("COPC child hierarchy page byte size is invalid."));
        if (page.offset + page.size > fileSize)
            throw PclError(copcTruncated("COPC hierarchy page"));
        std::vector<unsigned char> pageData;
        if (!readFileRange(in, page.offset, page.size, pageData))
            throw PclError(copcTruncated("COPC hierarchy page"));
        size_t entries = page.size / CopcEntrySize;
        for (size_t e = 0; e < entries; ++e)
        {
            const unsigned char* p = &pageData[e * CopcEntrySize];
            int level = readI32(p + 0), x = readI32(p + 4), y = readI32(p + 8), z = readI32(p + 12);
            uint64_t entryOffset = readU64(p + 16);
            int byteSize = readI32(p + 24), nodePoints = readI32(p + 28);
            if (level < 0) continue;
            if (nodePoints > 0)
            {
                if (byteSize <= 0) throw PclError(copcCorrupt("COPC chunk byte size is invalid."));
                if (entryOffset + (uint64_t)byteSize > fileSize)
                    throw PclError(copcTruncated("COPC point chunk data"));
                CopcNode node;
                node.level = level; node.x = x; node.y = y; node.z = z;
                node.bounds = copcNodeBounds(info, level, x, y, z);
                node.offset = entryOffset; node.byteSize = byteSize; node.pointCount = nodePoints;
                nodes.push_back(node);
            }
            else if (nodePoints == -1)
            {
                if (byteSize < (int)CopcEntrySize || byteSize % (int)CopcEntrySize != 0 ||
                    (size_t)byteSize > CopcMaxPageBytes)
                    throw PclError(copcCorrupt("COPC child hierarchy page byte size is invalid."));
                if (entryOffset + (uint64_t)byteSize > fileSize)
                    throw PclError(copcTruncated("COPC child hierarchy page data"));
                pages.push(PageRef{ entryOffset, (size_t)byteSize });
            }
            else if (nodePoints != 0)
                throw PclError(copcCorrupt("Unexpected point count in COPC hierarchy entry."));
        }
    }

    Document document;
    document.kind = FileKind::Copc;
    document.filePath = path;
    document.fileSize = fileSize;
    std::shared_ptr<CopcScan> scan(new CopcScan(path, pointFormat, recordLength, scale, offset,
                                                nodes, laszipVlr, bounds, pointCount));
    scan->bounds = bounds;
    document.scans.push_back(scan);
    std::string crs = !wkt.empty() ? wkt : epsg;
    if (!crs.empty())
    {
        document.coordinateSystem = crs;
        document.metadata["CoordinateSystem"] = crs;
    }
    document.metadata["Format"] = "Cloud Optimized Point Cloud (COPC)";
    document.metadata["Version"] = std::to_string((int)header[24]) + "." + std::to_string((int)header[25]);
    document.metadata["PointFormat"] = std::to_string((long long)pointFormat);
    document.metadata["NodeCount"] = std::to_string((long long)nodes.size());
    document.metadata["TotalPoints"] = std::to_string(pointCount);
    return document;
}
}
