#include "osm_reader_impl.h"
#include "libdeflate.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace osgVerse
{
namespace MiniOSM
{
namespace
{
    class ByteSource
    {
    public:
        virtual ~ByteSource() {}
        virtual bool read(void* destination, size_t bytes) = 0;
    };

    class MemorySource : public ByteSource
    {
    public:
        MemorySource(const void* data, size_t size)
            : _data(static_cast<const uint8_t*>(data)), _size(size), _offset(0) {}

        bool read(void* destination, size_t bytes) override
        {
            if (_offset + bytes > _size) return false;
            std::memcpy(destination, _data + _offset, bytes);
            _offset += bytes;
            return true;
        }

    private:
        const uint8_t* _data;
        size_t _size;
        size_t _offset;
    };

    class FileSource : public ByteSource
    {
    public:
        explicit FileSource(const std::string& path) : _stream(path.c_str(), std::ios::binary) {}
        bool ok() const { return static_cast<bool>(_stream); }

        bool read(void* destination, size_t bytes) override
        {
            _stream.read(static_cast<char*>(destination), static_cast<std::streamsize>(bytes));
            return _stream.gcount() == static_cast<std::streamsize>(bytes);
        }

    private:
        std::ifstream _stream;
    };

    class PbReader
    {
    public:
        PbReader() : _current(NULL), _end(NULL) {}
        PbReader(const void* data, size_t size)
            : _current(static_cast<const uint8_t*>(data)),
              _end(static_cast<const uint8_t*>(data) + size) {}

        bool empty() const { return _current >= _end; }
        size_t remaining() const { return static_cast<size_t>(_end - _current); }

        bool varint(uint64_t& value)
        {
            if (_current >= _end) return false;

            // Most OSM deltas and string-table indexes are one or two bytes.
            uint8_t byte = *_current++;
            if (!(byte & 0x80))
            {
                value = byte;
                return true;
            }

            uint64_t result = byte & 0x7f;
            int shift = 7;
            while (_current < _end)
            {
                byte = *_current++;
                result |= static_cast<uint64_t>(byte & 0x7f) << shift;
                if (!(byte & 0x80))
                {
                    value = result;
                    return true;
                }
                shift += 7;
                if (shift >= 64) return false;
            }
            return false;
        }

        bool next(uint32_t& field, uint32_t& wire)
        {
            uint64_t key = 0;
            if (!varint(key)) return false;
            field = static_cast<uint32_t>(key >> 3);
            wire = static_cast<uint32_t>(key & 7);
            return true;
        }

        bool bytes(StringRef& value)
        {
            uint64_t length = 0;
            if (!varint(length)) return false;
            if (length > static_cast<uint64_t>(_end - _current)) return false;
            value = StringRef(reinterpret_cast<const char*>(_current), static_cast<size_t>(length));
            _current += length;
            return true;
        }

        bool sub(PbReader& reader)
        {
            StringRef payload;
            if (!bytes(payload)) return false;
            reader = PbReader(payload.data, payload.size);
            return true;
        }

        bool skip(uint32_t wire)
        {
            switch (wire)
            {
            case 0:
            {
                uint64_t ignored = 0;
                return varint(ignored);
            }
            case 1:
                if (remaining() < 8) return false;
                _current += 8;
                return true;
            case 2:
            {
                StringRef ignored;
                return bytes(ignored);
            }
            case 5:
                if (remaining() < 4) return false;
                _current += 4;
                return true;
            default:
                return false;
            }
        }

    private:
        const uint8_t* _current;
        const uint8_t* _end;
    };

    static int64_t unzigzag(uint64_t value)
    {
        return static_cast<int64_t>((value >> 1) ^ (~(value & 1) + 1));
    }

    static bool appendRepeatedUInt32(PbReader& reader, uint32_t wire, std::vector<uint32_t>& out)
    {
        if (wire == 2)
        {
            StringRef payload;
            if (!reader.bytes(payload)) return false;
            out.reserve(out.size() + payload.size);
            PbReader packed(payload.data, payload.size);
            while (!packed.empty())
            {
                uint64_t value = 0;
                if (!packed.varint(value)) return false;
                out.push_back(static_cast<uint32_t>(value));
            }
            return true;
        }
        if (wire == 0)
        {
            uint64_t value = 0;
            if (!reader.varint(value)) return false;
            out.push_back(static_cast<uint32_t>(value));
            return true;
        }
        return reader.skip(wire);
    }

    static bool appendRepeatedSInt64(PbReader& reader, uint32_t wire, std::vector<int64_t>& out)
    {
        if (wire == 2)
        {
            StringRef payload;
            if (!reader.bytes(payload)) return false;
            out.reserve(out.size() + payload.size);
            PbReader packed(payload.data, payload.size);
            while (!packed.empty())
            {
                uint64_t value = 0;
                if (!packed.varint(value)) return false;
                out.push_back(unzigzag(value));
            }
            return true;
        }
        if (wire == 0)
        {
            uint64_t value = 0;
            if (!reader.varint(value)) return false;
            out.push_back(unzigzag(value));
            return true;
        }
        return reader.skip(wire);
    }

    class PbfParser
    {
    public:
        explicit PbfParser(ParseContext& context)
            : _context(context), _decompressor(libdeflate_alloc_decompressor()),
              _granularity(100), _latOffset(0), _lonOffset(0), _headerSeen(false)
        {
            _strings.reserve(4096);
            _keys.reserve(16);
            _vals.reserve(16);
            _tags.reserve(16);
        }

        ~PbfParser()
        {
            if (_decompressor) libdeflate_free_decompressor(_decompressor);
        }

        bool parse(ByteSource& source, std::string& error)
        {
            if (!_decompressor)
            {
                error = "failed to allocate a zlib decompressor";
                return false;
            }

            uint8_t lengthBytes[4];
            while (true)
            {
                if (!source.read(lengthBytes, 1)) break;  // clean end of file
                if (!source.read(lengthBytes + 1, 3))
                {
                    error = "truncated PBF block length";
                    return false;
                }

                uint32_t headerLength = (static_cast<uint32_t>(lengthBytes[0]) << 24) |
                                        (static_cast<uint32_t>(lengthBytes[1]) << 16) |
                                        (static_cast<uint32_t>(lengthBytes[2]) << 8) |
                                        static_cast<uint32_t>(lengthBytes[3]);
                if (headerLength == 0) break;
                if (headerLength > 64 * 1024)
                {
                    error = "PBF blob header is larger than 64 KiB";
                    return false;
                }

                _header.resize(headerLength);
                if (!source.read(_header.data(), headerLength))
                {
                    error = "truncated PBF blob header";
                    return false;
                }

                StringRef type;
                uint32_t dataSize = 0;
                if (!parseBlobHeader(StringRef(reinterpret_cast<const char*>(_header.data()), _header.size()),
                                     type, dataSize, error))
                    return false;
                if (dataSize > 64 * 1024 * 1024)
                {
                    error = "PBF blob is larger than 64 MiB";
                    return false;
                }

                _blob.resize(dataSize);
                if (!source.read(_blob.data(), dataSize))
                {
                    error = "truncated PBF blob";
                    return false;
                }

                StringRef payload;
                if (!parseBlob(StringRef(reinterpret_cast<const char*>(_blob.data()), _blob.size()), payload, error))
                    return false;

                if (type == "OSMHeader")
                {
                    if (!parseHeaderBlock(payload, error)) return false;
                    _headerSeen = true;
                }
                else if (type == "OSMData")
                {
                    if (!parsePrimitiveBlock(payload, error)) return false;
                }
            }

            if (_context.options.validateHeader && !_headerSeen)
            {
                error = "no OSMHeader block in PBF file";
                return false;
            }
            return true;
        }

    private:
        bool parseBlobHeader(StringRef header, StringRef& type, uint32_t& dataSize, std::string& error)
        {
            PbReader reader(header.data, header.size);
            uint32_t field = 0, wire = 0;
            while (reader.next(field, wire))
            {
                if (field == 1 && wire == 2)
                {
                    if (!reader.bytes(type)) { error = "malformed BlobHeader type"; return false; }
                }
                else if (field == 3 && wire == 0)
                {
                    uint64_t value = 0;
                    if (!reader.varint(value)) { error = "malformed BlobHeader datasize"; return false; }
                    dataSize = static_cast<uint32_t>(value);
                }
                else if (!reader.skip(wire))
                {
                    error = "malformed BlobHeader field";
                    return false;
                }
            }
            if (type.size == 0 || dataSize == 0)
            {
                error = "incomplete BlobHeader";
                return false;
            }
            return true;
        }

        bool parseBlob(StringRef blob, StringRef& payload, std::string& error)
        {
            PbReader reader(blob.data, blob.size);
            StringRef raw;
            StringRef zlibData;
            uint64_t rawSize = 0;
            int compression = 0;
            uint32_t field = 0, wire = 0;

            while (reader.next(field, wire))
            {
                if (field == 1 && wire == 2)
                {
                    if (!reader.bytes(raw)) { error = "malformed Blob raw data"; return false; }
                }
                else if (field == 2 && wire == 0)
                {
                    if (!reader.varint(rawSize)) { error = "malformed Blob raw_size"; return false; }
                }
                else if (field == 3 && wire == 2)
                {
                    if (!reader.bytes(zlibData)) { error = "malformed Blob zlib data"; return false; }
                    compression = 1;
                }
                else if ((field == 4 || field == 5 || field == 6 || field == 7) && wire == 2)
                {
                    if (!reader.skip(wire)) { error = "malformed Blob compressed data"; return false; }
                    compression = static_cast<int>(field);
                }
                else if (!reader.skip(wire))
                {
                    error = "malformed Blob field";
                    return false;
                }
            }

            if (compression == 0)
            {
                payload = raw;
                return true;
            }
            if (compression != 1)
            {
                error = "unsupported PBF compression (only zlib is supported)";
                return false;
            }
            if (rawSize == 0 || rawSize > 64ull * 1024 * 1024)
            {
                error = "invalid PBF raw_size";
                return false;
            }

            // PBF zlib_data is a zlib stream.  libdeflate works on the raw
            // DEFLATE payload, so the 2-byte zlib header and 4-byte Adler-32
            // trailer are skipped.  This is several times faster than zlib's
            // streaming inflate for the block sizes used by OSM PBF.
            if (zlibData.size < 6)
            {
                error = "invalid PBF zlib blob";
                return false;
            }

            _inflated.resize(static_cast<size_t>(rawSize));
            size_t actualOut = 0;
            libdeflate_result result = libdeflate_deflate_decompress(
                _decompressor, zlibData.data + 2, zlibData.size - 6,
                _inflated.data(), _inflated.size(), &actualOut);
            if (result != LIBDEFLATE_SUCCESS || actualOut != rawSize)
            {
                error = "failed to decompress a PBF zlib blob";
                return false;
            }
            payload = StringRef(reinterpret_cast<const char*>(_inflated.data()), actualOut);
            return true;
        }

        bool validRequiredFeature(StringRef feature)
        {
            return feature == "OsmSchema-V0.6" || feature == "DenseNodes";
        }

        bool parseHeaderBlock(StringRef block, std::string& error)
        {
            PbReader reader(block.data, block.size);
            uint32_t field = 0, wire = 0;
            while (reader.next(field, wire))
            {
                if (field == 4 && wire == 2)
                {
                    StringRef feature;
                    if (!reader.bytes(feature)) { error = "malformed required feature"; return false; }
                    if (_context.options.validateHeader && !validRequiredFeature(feature))
                    {
                        error = "unsupported required PBF feature: " + feature.str();
                        return false;
                    }
                }
                else if (!reader.skip(wire))
                {
                    error = "malformed OSMHeader field";
                    return false;
                }
            }
            return true;
        }

        bool parseStringTable(StringRef table, std::string& error)
        {
            PbReader reader(table.data, table.size);
            uint32_t field = 0, wire = 0;
            while (reader.next(field, wire))
            {
                if (field == 1 && wire == 2)
                {
                    StringRef value;
                    if (!reader.bytes(value)) { error = "malformed StringTable entry"; return false; }
                    _strings.push_back(value);
                }
                else if (!reader.skip(wire))
                {
                    error = "malformed StringTable field";
                    return false;
                }
            }
            return true;
        }

        bool parsePrimitiveBlock(StringRef block, std::string& error)
        {
            _strings.clear();
            _granularity = 100;
            _latOffset = 0;
            _lonOffset = 0;

            PbReader firstPass(block.data, block.size);
            uint32_t field = 0, wire = 0;
            while (firstPass.next(field, wire))
            {
                if (field == 1 && wire == 2)
                {
                    StringRef table;
                    if (!firstPass.bytes(table)) { error = "malformed StringTable"; return false; }
                    if (!parseStringTable(table, error)) return false;
                }
                else if (field == 17 && wire == 0)
                {
                    uint64_t value = 0;
                    if (!firstPass.varint(value)) { error = "malformed granularity"; return false; }
                    _granularity = static_cast<int64_t>(value);
                }
                else if (field == 19 && wire == 0)
                {
                    uint64_t value = 0;
                    if (!firstPass.varint(value)) { error = "malformed lat_offset"; return false; }
                    _latOffset = static_cast<int64_t>(value);
                }
                else if (field == 20 && wire == 0)
                {
                    uint64_t value = 0;
                    if (!firstPass.varint(value)) { error = "malformed lon_offset"; return false; }
                    _lonOffset = static_cast<int64_t>(value);
                }
                else if (!firstPass.skip(wire))
                {
                    error = "malformed PrimitiveBlock field";
                    return false;
                }
            }

            if (_strings.empty()) _strings.push_back(StringRef());

            PbReader secondPass(block.data, block.size);
            while (secondPass.next(field, wire))
            {
                if (field == 2 && wire == 2)
                {
                    PbReader group;
                    if (!secondPass.sub(group)) { error = "malformed PrimitiveGroup"; return false; }
                    if (!parsePrimitiveGroup(group, error)) return false;
                }
                else if (!secondPass.skip(wire))
                {
                    error = "malformed PrimitiveBlock field";
                    return false;
                }
            }
            return true;
        }

        bool parsePrimitiveGroup(PbReader& group, std::string& error)
        {
            uint32_t field = 0, wire = 0;
            while (group.next(field, wire))
            {
                if (field == 1 && wire == 2)
                {
                    PbReader node;
                    if (!group.sub(node)) { error = "malformed Node"; return false; }
                    if (!parseNode(node, error)) return false;
                }
                else if (field == 2 && wire == 2)
                {
                    PbReader dense;
                    if (!group.sub(dense)) { error = "malformed DenseNodes"; return false; }
                    if (!parseDenseNodes(dense, error)) return false;
                }
                else if (field == 3 && wire == 2)
                {
                    PbReader way;
                    if (!group.sub(way)) { error = "malformed Way"; return false; }
                    if (!parseWay(way, error)) return false;
                }
                else if (field == 4 && wire == 2)
                {
                    PbReader relation;
                    if (!group.sub(relation)) { error = "malformed Relation"; return false; }
                    if (!parseRelation(relation, error)) return false;
                }
                else if (!group.skip(wire))
                {
                    error = "malformed PrimitiveGroup field";
                    return false;
                }
            }
            return true;
        }

        void buildTags()
        {
            _tags.clear();
            size_t count = std::min(_keys.size(), _vals.size());
            for (size_t i = 0; i < count; ++i)
            {
                uint32_t key = _keys[i];
                uint32_t value = _vals[i];
                if (key >= _strings.size() || value >= _strings.size()) continue;
                Tag tag;
                tag.key = _strings[key];
                tag.value = _strings[value];
                _tags.push_back(tag);
            }
        }

        void emitNode(int64_t id, int64_t rawLat, int64_t rawLon)
        {
            // Store 1e-7 degree units in the index; this is also the PBF
            // granularity unit for the usual granularity=100, so the common
            // path does no floating-point work at all.
            int64_t latE7 = (_latOffset + _granularity * rawLat) / 100;
            int64_t lonE7 = (_lonOffset + _granularity * rawLon) / 100;

            if (_context.options.indexNodes)
                _context.index.addPacked(id, static_cast<int32_t>(latE7), static_cast<int32_t>(lonE7));
            if (_context.options.readNodes)
            {
                Node node;
                node.id = id;
                node.location = Location(latE7 * 1e-7, lonE7 * 1e-7, true);
                node.tags = Span<const Tag>(_tags.data(), _tags.size());
                _context.handler.node(node);
            }
            _context.stats.nodes += 1;
            _context.stats.tags += _tags.size();
            _tags.clear();
        }

        bool parseNode(PbReader& node, std::string& error)
        {
            int64_t id = 0, lat = 0, lon = 0;
            _keys.clear();
            _vals.clear();

            uint32_t field = 0, wire = 0;
            while (node.next(field, wire))
            {
                if (field == 1 && wire == 0)
                {
                    uint64_t value = 0;
                    if (!node.varint(value)) { error = "malformed Node id"; return false; }
                    id = unzigzag(value);
                }
                else if (field == 2) { if (!appendRepeatedUInt32(node, wire, _keys)) { error = "malformed Node keys"; return false; } }
                else if (field == 3) { if (!appendRepeatedUInt32(node, wire, _vals)) { error = "malformed Node vals"; return false; } }
                else if (field == 8 && wire == 0)
                {
                    uint64_t value = 0;
                    if (!node.varint(value)) { error = "malformed Node lat"; return false; }
                    lat = unzigzag(value);
                }
                else if (field == 9 && wire == 0)
                {
                    uint64_t value = 0;
                    if (!node.varint(value)) { error = "malformed Node lon"; return false; }
                    lon = unzigzag(value);
                }
                else if (!node.skip(wire)) { error = "malformed Node field"; return false; }
            }

            if (_context.options.readNodes) buildTags();
            else _tags.clear();
            emitNode(id, lat, lon);
            return true;
        }

        bool parseDenseNodes(PbReader& dense, std::string& error)
        {
            _ids.clear();
            _lats.clear();
            _lons.clear();
            _keysVals.clear();

            // The packed representation is decoded in place, without temporary
            // per-node vectors: ids, lats and lons are delta-coded streams that
            // can be consumed in lockstep.
            StringRef idsPacked, latsPacked, lonsPacked, keysPacked;
            bool idsArePacked = false;

            uint32_t field = 0, wire = 0;
            while (dense.next(field, wire))
            {
                if (field == 1 && wire == 2)
                {
                    if (!dense.bytes(idsPacked)) { error = "malformed DenseNodes ids"; return false; }
                    idsArePacked = true;
                }
                else if (field == 8 && wire == 2)
                {
                    if (!dense.bytes(latsPacked)) { error = "malformed DenseNodes lats"; return false; }
                }
                else if (field == 9 && wire == 2)
                {
                    if (!dense.bytes(lonsPacked)) { error = "malformed DenseNodes lons"; return false; }
                }
                else if (field == 10 && wire == 2)
                {
                    if (_context.options.readNodes)
                    {
                        if (!dense.bytes(keysPacked)) { error = "malformed DenseNodes keys_vals"; return false; }
                    }
                    else if (!dense.skip(wire)) { error = "malformed DenseNodes keys_vals"; return false; }
                }
                else if (field == 1) { if (!appendRepeatedSInt64(dense, wire, _ids)) { error = "malformed DenseNodes ids"; return false; } }
                else if (field == 8) { if (!appendRepeatedSInt64(dense, wire, _lats)) { error = "malformed DenseNodes lats"; return false; } }
                else if (field == 9) { if (!appendRepeatedSInt64(dense, wire, _lons)) { error = "malformed DenseNodes lons"; return false; } }
                else if (field == 10) { if (!appendRepeatedUInt32(dense, wire, _keysVals)) { error = "malformed DenseNodes keys_vals"; return false; } }
                else if (!dense.skip(wire)) { error = "malformed DenseNodes field"; return false; }
            }

            if (idsArePacked)
            {
                if (_context.options.indexNodes && !idsPacked.empty())
                    _context.index.reserveAdditional(idsPacked.size);

                PbReader ids(idsPacked.data, idsPacked.size);
                PbReader lats(latsPacked.data, latsPacked.size);
                PbReader lons(lonsPacked.data, lonsPacked.size);
                PbReader keys(keysPacked.data, keysPacked.size);
                int64_t id = 0, lat = 0, lon = 0;

                while (!ids.empty())
                {
                    uint64_t delta = 0;
                    if (!ids.varint(delta)) { error = "malformed DenseNodes id stream"; return false; }
                    id += unzigzag(delta);
                    if (!lats.empty()) { if (!lats.varint(delta)) { error = "malformed DenseNodes lat stream"; return false; } lat += unzigzag(delta); }
                    if (!lons.empty()) { if (!lons.varint(delta)) { error = "malformed DenseNodes lon stream"; return false; } lon += unzigzag(delta); }

                    _tags.clear();
                    if (_context.options.readNodes)
                    {
                        while (!keys.empty())
                        {
                            uint64_t key = 0, value = 0;
                            if (!keys.varint(key)) break;
                            if (key == 0) break;
                            if (!keys.varint(value)) break;
                            if (key >= _strings.size() || value >= _strings.size()) continue;
                            Tag tag;
                            tag.key = _strings[static_cast<size_t>(key)];
                            tag.value = _strings[static_cast<size_t>(value)];
                            _tags.push_back(tag);
                        }
                    }
                    emitNode(id, lat, lon);
                }
                return true;
            }

            if (_context.options.indexNodes && !_ids.empty())
                _context.index.reserveAdditional(_ids.size());

            int64_t id = 0, lat = 0, lon = 0;
            size_t keyValue = 0;
            for (size_t i = 0; i < _ids.size(); ++i)
            {
                id += _ids[i];
                if (i < _lats.size()) lat += _lats[i];
                if (i < _lons.size()) lon += _lons[i];

                _tags.clear();
                while (keyValue < _keysVals.size())
                {
                    uint32_t key = _keysVals[keyValue++];
                    if (key == 0) break;
                    if (keyValue >= _keysVals.size()) break;
                    uint32_t value = _keysVals[keyValue++];
                    if (key >= _strings.size() || value >= _strings.size()) continue;
                    Tag tag;
                    tag.key = _strings[key];
                    tag.value = _strings[value];
                    _tags.push_back(tag);
                }
                emitNode(id, lat, lon);
            }
            return true;
        }

        bool parseWay(PbReader& way, std::string& error)
        {
            int64_t id = 0;
            _keys.clear();
            _vals.clear();
            _refs.clear();

            uint32_t field = 0, wire = 0;
            while (way.next(field, wire))
            {
                if (field == 1 && wire == 0)
                {
                    uint64_t value = 0;
                    if (!way.varint(value)) { error = "malformed Way id"; return false; }
                    id = static_cast<int64_t>(value);
                }
                else if (field == 2) { if (!appendRepeatedUInt32(way, wire, _keys)) { error = "malformed Way keys"; return false; } }
                else if (field == 3) { if (!appendRepeatedUInt32(way, wire, _vals)) { error = "malformed Way vals"; return false; } }
                else if (field == 8) { if (!appendRepeatedSInt64(way, wire, _refs)) { error = "malformed Way refs"; return false; } }
                else if (!way.skip(wire)) { error = "malformed Way field"; return false; }
            }

            int64_t ref = 0;
            for (size_t i = 0; i < _refs.size(); ++i)
            {
                ref += _refs[i];
                _refs[i] = ref;
            }
            buildTags();

            if (_context.options.readWays)
            {
                Way result;
                result.id = id;
                result.nodes = Span<const int64_t>(_refs.data(), _refs.size());
                result.tags = Span<const Tag>(_tags.data(), _tags.size());
                _context.handler.way(result);
            }
            _context.stats.ways += 1;
            _context.stats.tags += _tags.size();
            _tags.clear();
            _refs.clear();
            return true;
        }

        bool parseRelation(PbReader& relation, std::string& error)
        {
            int64_t id = 0;
            _keys.clear();
            _vals.clear();
            _roles.clear();
            _memids.clear();
            _types.clear();

            uint32_t field = 0, wire = 0;
            while (relation.next(field, wire))
            {
                if (field == 1 && wire == 0)
                {
                    uint64_t value = 0;
                    if (!relation.varint(value)) { error = "malformed Relation id"; return false; }
                    id = static_cast<int64_t>(value);
                }
                else if (field == 2) { if (!appendRepeatedUInt32(relation, wire, _keys)) { error = "malformed Relation keys"; return false; } }
                else if (field == 3) { if (!appendRepeatedUInt32(relation, wire, _vals)) { error = "malformed Relation vals"; return false; } }
                else if (field == 8) { if (!appendRepeatedUInt32(relation, wire, _roles)) { error = "malformed Relation roles"; return false; } }
                else if (field == 9) { if (!appendRepeatedSInt64(relation, wire, _memids)) { error = "malformed Relation memids"; return false; } }
                else if (field == 10) { if (!appendRepeatedUInt32(relation, wire, _types)) { error = "malformed Relation types"; return false; } }
                else if (!relation.skip(wire)) { error = "malformed Relation field"; return false; }
            }

            buildTags();
            _members.clear();
            int64_t ref = 0;
            size_t count = std::min(_memids.size(), _types.size());
            for (size_t i = 0; i < count; ++i)
            {
                ref += _memids[i];
                RelationMember member;
                member.ref = ref;
                member.type = _types[i] == 0 ? MemberType::Node :
                              (_types[i] == 1 ? MemberType::Way : MemberType::Relation);
                if (i < _roles.size() && _roles[i] < _strings.size())
                    member.role = _strings[_roles[i]];
                _members.push_back(member);
            }

            if (_context.options.readRelations)
            {
                Relation result;
                result.id = id;
                result.members = Span<const RelationMember>(_members.data(), _members.size());
                result.tags = Span<const Tag>(_tags.data(), _tags.size());
                _context.handler.relation(result);
            }
            _context.stats.relations += 1;
            _context.stats.tags += _tags.size();
            _tags.clear();
            _members.clear();
            return true;
        }

        ParseContext& _context;
        libdeflate_decompressor* _decompressor;
        std::vector<uint8_t> _header;
        std::vector<uint8_t> _blob;
        std::vector<uint8_t> _inflated;

        std::vector<StringRef> _strings;
        std::vector<uint32_t> _keys, _vals, _keysVals, _roles, _types;
        std::vector<int64_t> _ids, _lats, _lons, _refs, _memids;
        std::vector<Tag> _tags;
        std::vector<RelationMember> _members;

        int64_t _granularity, _latOffset, _lonOffset;
        bool _headerSeen;
    };
}

bool parsePbf(const void* data, size_t size, ParseContext& context, std::string& error)
{
    if (!data || size == 0)
    {
        error = "empty PBF input";
        return false;
    }
    MemorySource source(data, size);
    PbfParser parser(context);
    return parser.parse(source, error);
}

bool parsePbfFile(const std::string& path, ParseContext& context, std::string& error)
{
    FileSource source(path);
    if (!source.ok())
    {
        error = "cannot open PBF file: " + path;
        return false;
    }
    PbfParser parser(context);
    return parser.parse(source, error);
}
}
}

