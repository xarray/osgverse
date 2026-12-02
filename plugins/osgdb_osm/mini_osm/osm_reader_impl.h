#pragma once

#include "osm_types.h"

#include <parallel_hashmap/phmap.h>

#include <cmath>
#include <string>
#include <vector>

namespace osgVerse
{
namespace MiniOSM
{
    // OSM files usually list nodes in ascending id order.  Keeping them in a
    // sorted vector makes the fill pass allocation-free and much faster than a
    // hash insertion per node; lookups use binary search.  If an out-of-order
    // id is seen, the index falls back to a hash map.
    //
    // Coordinates are stored as int32 in 1e-7 degree units (about 1 cm), which
    // keeps an entry at 16 bytes and halves the memory traffic of the fill pass.
    class NodeIndex
    {
    public:
        struct Packed
        {
            int32_t lat;
            int32_t lon;

            Packed() : lat(0), lon(0) {}
            Packed(int32_t y, int32_t x) : lat(y), lon(x) {}
        };

        struct Entry
        {
            int64_t id;
            Packed location;

            Entry() : id(0) {}
            Entry(int64_t i, const Packed& l) : id(i), location(l) {}
        };

        static Packed pack(const Location& location)
        {
            return Packed(static_cast<int32_t>(std::llround(location.lat * 1e7)),
                          static_cast<int32_t>(std::llround(location.lon * 1e7)));
        }

        static Location unpack(const Packed& packed)
        {
            return Location(packed.lat * 1e-7, packed.lon * 1e-7, true);
        }

        void addPacked(int64_t id, int32_t latE7, int32_t lonE7)
        {
            Packed packed(latE7, lonE7);
            if (!_hash.empty() || _useHash)
            {
                _hash[id] = packed;
                return;
            }

            if (_chunks.empty() || _chunks.back().entries.empty() ||
                id > _chunks.back().entries.back().id)
            {
                append(id, packed);
                return;
            }
            if (id == _chunks.back().entries.back().id)
            {
                _chunks.back().entries.back().location = packed;
                return;
            }

            // Out of order: switch to a hash map for the rest of the file.
            _useHash = true;
            _hash.reserve(size() * 2 + 16);
            for (size_t i = 0; i < _chunks.size(); ++i)
                for (size_t j = 0; j < _chunks[i].entries.size(); ++j)
                    _hash[_chunks[i].entries[j].id] = _chunks[i].entries[j].location;
            _chunks.clear();
            _hash[id] = packed;
        }

        void add(int64_t id, const Location& location)
        {
            Packed packed = pack(location);
            addPacked(id, packed.lat, packed.lon);
        }

        bool get(int64_t id, Location& location) const
        {
            if (_useHash || !_hash.empty())
            {
                phmap::flat_hash_map<int64_t, Packed>::const_iterator it = _hash.find(id);
                if (it == _hash.end()) return false;
                location = unpack(it->second);
                return true;
            }
            if (_chunks.empty()) return false;

            // First find the chunk whose last id is >= id, then search inside it.
            size_t low = 0, high = _chunks.size();
            while (low < high)
            {
                size_t middle = low + (high - low) / 2;
                if (_chunks[middle].entries.back().id < id) low = middle + 1;
                else high = middle;
            }
            if (low >= _chunks.size()) return false;

            const std::vector<Entry>& entries = _chunks[low].entries;
            size_t first = 0, last = entries.size();
            while (first < last)
            {
                size_t middle = first + (last - first) / 2;
                if (entries[middle].id < id) first = middle + 1;
                else last = middle;
            }
            if (first >= entries.size() || entries[first].id != id) return false;
            location = unpack(entries[first].location);
            return true;
        }

        void reserve(size_t count)
        {
            size_t chunks = (count + CHUNK_SIZE - 1) / CHUNK_SIZE;
            if (chunks > _chunks.capacity()) _chunks.reserve(chunks);
            if (_useHash) _hash.reserve(count);
        }

        void reserveAdditional(size_t count)
        {
            if (_useHash || !_hash.empty())
            {
                if (_hash.size() + count > _hash.bucket_count())
                    _hash.reserve(_hash.size() + count);
                return;
            }

            size_t chunks = (size() + count + CHUNK_SIZE - 1) / CHUNK_SIZE;
            if (chunks > _chunks.capacity()) _chunks.reserve(chunks);
        }

        void clear()
        {
            _chunks.clear();
            _hash.clear();
            _useHash = false;
        }

    private:
        enum { CHUNK_SIZE = 16384 };

        struct Chunk
        {
            std::vector<Entry> entries;
            Chunk() { entries.reserve(CHUNK_SIZE); }
        };

        size_t size() const
        {
            size_t count = 0;
            for (size_t i = 0; i < _chunks.size(); ++i) count += _chunks[i].entries.size();
            return count;
        }

        void append(int64_t id, const Packed& packed)
        {
            if (_chunks.empty() || _chunks.back().entries.size() == CHUNK_SIZE)
                _chunks.emplace_back();
            _chunks.back().entries.push_back(Entry(id, packed));
        }

        std::vector<Chunk> _chunks;
        phmap::flat_hash_map<int64_t, Packed> _hash;
        bool _useHash = false;
    };

    struct ParseContext
    {
        Handler& handler;
        const Options& options;
        Stats& stats;
        NodeIndex& index;

        ParseContext(Handler& h, const Options& o, Stats& s, NodeIndex& i)
            : handler(h), options(o), stats(s), index(i) {}
    };

    bool parseXml(const char* data, size_t size, ParseContext& context, std::string& error);
    bool parsePbf(const void* data, size_t size, ParseContext& context, std::string& error);
    bool parsePbfFile(const std::string& path, ParseContext& context, std::string& error);
}
}
