#include "mini_osm/osm_reader.h"

#define MINIZ_HEADER_FILE_ONLY
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include "miniz.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace osgVerse::MiniOSM;

namespace
{
    int failures = 0;

#define CHECK(condition) \
    do { if (!(condition)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); ++failures; } } while (0)

    struct NodeRecord
    {
        int64_t id;
        double lat;
        double lon;
        std::vector<std::pair<std::string, std::string> > tags;
    };

    struct WayRecord
    {
        int64_t id;
        std::vector<int64_t> nodes;
        std::vector<std::pair<std::string, std::string> > tags;
    };

    struct MemberRecord
    {
        int64_t ref;
        MemberType type;
        std::string role;
    };

    struct RelationRecord
    {
        int64_t id;
        std::vector<MemberRecord> members;
        std::vector<std::pair<std::string, std::string> > tags;
    };

    class CollectHandler : public Handler
    {
    public:
        std::vector<NodeRecord> nodes;
        std::vector<WayRecord> ways;
        std::vector<RelationRecord> relations;

        virtual void node(const Node& value)
        {
            NodeRecord record;
            record.id = value.id;
            record.lat = value.location.lat;
            record.lon = value.location.lon;
            copyTags(value.tags, record.tags);
            nodes.push_back(record);
        }

        virtual void way(const Way& value)
        {
            WayRecord record;
            record.id = value.id;
            record.nodes.assign(value.nodes.begin(), value.nodes.end());
            copyTags(value.tags, record.tags);
            ways.push_back(record);
        }

        virtual void relation(const Relation& value)
        {
            RelationRecord record;
            record.id = value.id;
            for (size_t i = 0; i < value.members.size; ++i)
            {
                MemberRecord member;
                member.ref = value.members[i].ref;
                member.type = value.members[i].type;
                member.role = value.members[i].role.str();
                record.members.push_back(member);
            }
            copyTags(value.tags, record.tags);
            relations.push_back(record);
        }

    private:
        static void copyTags(const Span<const Tag>& input,
                             std::vector<std::pair<std::string, std::string> >& output)
        {
            for (size_t i = 0; i < input.size; ++i)
                output.push_back(std::make_pair(input[i].key.str(), input[i].value.str()));
        }
    };

    static std::string tagValue(const std::vector<std::pair<std::string, std::string> >& tags,
                                const std::string& key)
    {
        for (size_t i = 0; i < tags.size(); ++i)
            if (tags[i].first == key) return tags[i].second;
        return std::string();
    }

    typedef std::vector<unsigned char> Bytes;

    static void putVarint(Bytes& out, uint64_t value)
    {
        while (value >= 0x80)
        {
            out.push_back(static_cast<unsigned char>(value) | 0x80);
            value >>= 7;
        }
        out.push_back(static_cast<unsigned char>(value));
    }

    static void putKey(Bytes& out, uint32_t field, uint32_t wire)
    {
        putVarint(out, (static_cast<uint64_t>(field) << 3) | wire);
    }

    static void putUInt64(Bytes& out, uint32_t field, uint64_t value)
    {
        putKey(out, field, 0);
        putVarint(out, value);
    }

    static void putBytes(Bytes& out, uint32_t field, const void* data, size_t size)
    {
        putKey(out, field, 2);
        putVarint(out, size);
        const unsigned char* bytes = static_cast<const unsigned char*>(data);
        out.insert(out.end(), bytes, bytes + size);
    }

    static void putString(Bytes& out, uint32_t field, const std::string& value)
    {
        putBytes(out, field, value.data(), value.size());
    }

    static void putMessage(Bytes& out, uint32_t field, const Bytes& value)
    {
        putBytes(out, field, value.data(), value.size());
    }

    static void putPacked(Bytes& out, uint32_t field, const std::vector<uint64_t>& values)
    {
        Bytes payload;
        for (size_t i = 0; i < values.size(); ++i) putVarint(payload, values[i]);
        putBytes(out, field, payload.data(), payload.size());
    }

    static uint64_t zigzag(int64_t value)
    {
        return (static_cast<uint64_t>(value) << 1) ^ static_cast<uint64_t>(value < 0 ? -1 : 0);
    }

    static Bytes makeStringTable()
    {
        const char* strings[] = { "", "name", "A & B", "highway", "residential", "type", "outer", "multipolygon" };
        Bytes table;
        for (size_t i = 0; i < sizeof(strings) / sizeof(strings[0]); ++i)
            putString(table, 1, strings[i]);
        return table;
    }

    static Bytes makeDenseNodes()
    {
        std::vector<uint64_t> ids, lats, lons, keysVals;
        ids.push_back(zigzag(1)); ids.push_back(zigzag(1)); ids.push_back(zigzag(1));
        lats.push_back(zigzag(350000000)); lats.push_back(zigzag(1000000)); lats.push_back(zigzag(1000000));
        lons.push_back(zigzag(1390000000)); lons.push_back(zigzag(1000000)); lons.push_back(zigzag(1000000));
        keysVals.push_back(1); keysVals.push_back(2); keysVals.push_back(0);
        keysVals.push_back(1); keysVals.push_back(2); keysVals.push_back(0);
        keysVals.push_back(0);

        Bytes dense;
        putPacked(dense, 1, ids);
        putPacked(dense, 8, lats);
        putPacked(dense, 9, lons);
        putPacked(dense, 10, keysVals);
        return dense;
    }

    static Bytes makeWay()
    {
        std::vector<uint64_t> keys, vals, refs;
        keys.push_back(3);
        vals.push_back(4);
        refs.push_back(zigzag(1)); refs.push_back(zigzag(1)); refs.push_back(zigzag(1));

        Bytes way;
        putUInt64(way, 1, 10);
        putPacked(way, 2, keys);
        putPacked(way, 3, vals);
        putPacked(way, 8, refs);
        return way;
    }

    static Bytes makeRelation()
    {
        std::vector<uint64_t> keys, vals, roles, members, types;
        keys.push_back(5);
        vals.push_back(7);
        roles.push_back(6);
        members.push_back(zigzag(10));
        types.push_back(1);

        Bytes relation;
        putUInt64(relation, 1, 20);
        putPacked(relation, 2, keys);
        putPacked(relation, 3, vals);
        putPacked(relation, 8, roles);
        putPacked(relation, 9, members);
        putPacked(relation, 10, types);
        return relation;
    }

    static Bytes makePrimitiveBlock()
    {
        Bytes group;
        putMessage(group, 2, makeDenseNodes());
        putMessage(group, 3, makeWay());
        putMessage(group, 4, makeRelation());

        Bytes block;
        putMessage(block, 1, makeStringTable());
        putMessage(block, 2, group);
        putUInt64(block, 17, 100);
        return block;
    }

    static Bytes makeHeaderBlock()
    {
        Bytes header;
        putString(header, 4, "OsmSchema-V0.6");
        putString(header, 4, "DenseNodes");
        return header;
    }

    static Bytes compressZlib(const Bytes& input)
    {
        mz_ulong bound = mz_compressBound(static_cast<mz_ulong>(input.size()));
        Bytes output(static_cast<size_t>(bound));
        mz_ulong size = bound;
        int result = mz_compress(output.data(), &size, input.data(),
                                 static_cast<mz_ulong>(input.size()));
        if (result != MZ_OK) return Bytes();
        output.resize(static_cast<size_t>(size));
        return output;
    }

    static Bytes makeBlob(const Bytes& raw, bool compressed)
    {
        Bytes blob;
        if (!compressed)
        {
            putBytes(blob, 1, raw.data(), raw.size());
            putUInt64(blob, 2, raw.size());
        }
        else
        {
            Bytes zlib = compressZlib(raw);
            putBytes(blob, 3, zlib.data(), zlib.size());
            putUInt64(blob, 2, raw.size());
        }
        return blob;
    }

    static void appendBlock(Bytes& file, const std::string& type, const Bytes& blob)
    {
        Bytes header;
        putString(header, 1, type);
        putUInt64(header, 3, blob.size());

        uint32_t size = static_cast<uint32_t>(header.size());
        file.push_back(static_cast<unsigned char>((size >> 24) & 0xff));
        file.push_back(static_cast<unsigned char>((size >> 16) & 0xff));
        file.push_back(static_cast<unsigned char>((size >> 8) & 0xff));
        file.push_back(static_cast<unsigned char>(size & 0xff));
        file.insert(file.end(), header.begin(), header.end());
        file.insert(file.end(), blob.begin(), blob.end());
    }

    static Bytes makePbf(bool compressed)
    {
        Bytes file;
        appendBlock(file, "OSMHeader", makeBlob(makeHeaderBlock(), compressed));
        appendBlock(file, "OSMData", makeBlob(makePrimitiveBlock(), compressed));
        return file;
    }

    static void testXml()
    {
        const char* xml =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<!-- fixture -->\n"
            "<osm version=\"0.6\">\n"
            "  <bounds minlat=\"34.9\" minlon=\"138.9\" maxlat=\"35.3\" maxlon=\"139.3\"/>\n"
            "  <node id=\"1\" lat=\"35.0\" lon=\"139.0\">\n"
            "    <tag k=\"name\" v=\"A &amp; B\"/>\n"
            "    <tag k=\"note\" v=\"A&#66;C\"/>\n"
            "  </node>\n"
            "  <node id=\"2\" lat=\"35.1\" lon=\"139.1\"/>\n"
            "  <node id=\"3\" lat=\"35.2\" lon=\"139.2\"></node>\n"
            "  <way id=\"10\">\n"
            "    <nd ref=\"1\"/><nd ref=\"2\"/><nd ref=\"3\"/>\n"
            "    <tag k=\"highway\" v=\"residential\"/>\n"
            "  </way>\n"
            "  <relation id=\"20\">\n"
            "    <member type=\"way\" ref=\"10\" role=\"outer\"/>\n"
            "    <tag k=\"type\" v=\"multipolygon\"/>\n"
            "  </relation>\n"
            "</osm>\n";

        CollectHandler handler;
        Reader reader;
        Options options;
        std::string error;
        CHECK(reader.readBuffer(xml, std::strlen(xml), handler, options, error));

        const Stats& stats = reader.stats();
        CHECK(stats.nodes == 3);
        CHECK(stats.ways == 1);
        CHECK(stats.relations == 1);
        CHECK(handler.nodes.size() == 3);
        CHECK(handler.ways.size() == 1);
        CHECK(handler.relations.size() == 1);

        CHECK(handler.nodes[0].id == 1);
        CHECK(handler.nodes[0].tags.size() == 2);
        CHECK(tagValue(handler.nodes[0].tags, "name") == "A & B");
        CHECK(tagValue(handler.nodes[0].tags, "note") == "ABC");
        CHECK(handler.ways[0].nodes.size() == 3);
        CHECK(handler.ways[0].nodes[2] == 3);
        CHECK(tagValue(handler.ways[0].tags, "highway") == "residential");
        CHECK(handler.relations[0].members.size() == 1);
        CHECK(handler.relations[0].members[0].ref == 10);
        CHECK(handler.relations[0].members[0].type == MemberType::Way);
        CHECK(handler.relations[0].members[0].role == "outer");

        Location location;
        CHECK(reader.nodeLocation(2, location));
        CHECK(std::fabs(location.lat - 35.1) < 1e-9);
        CHECK(std::fabs(location.lon - 139.1) < 1e-9);

        // Nodes can be skipped while the index is still available for ways.
        CollectHandler noNodes;
        Reader noNodeReader;
        Options noNodeOptions;
        noNodeOptions.readNodes = false;
        CHECK(noNodeReader.readBuffer(xml, std::strlen(xml), noNodes, noNodeOptions, error));
        CHECK(noNodes.nodes.empty());
        CHECK(noNodes.ways.size() == 1);
        CHECK(noNodeReader.nodeLocation(1, location));

        CHECK(!reader.readBuffer("<osm><node id=\"1\" lat=\"1\" lon=\"1\"></osm>",
                                 std::strlen("<osm><node id=\"1\" lat=\"1\" lon=\"1\"></osm>"),
                                 handler, options, error));

        // Out-of-order node ids must still be resolvable (hash fallback).
        const char* unsorted =
            "<osm><node id=\"5\" lat=\"1.0\" lon=\"1.0\"/>"
            "<node id=\"2\" lat=\"2.0\" lon=\"2.0\"/>"
            "<way id=\"1\"><nd ref=\"5\"/><nd ref=\"2\"/></way></osm>";
        CollectHandler unsortedHandler;
        Reader unsortedReader;
        CHECK(unsortedReader.readBuffer(unsorted, std::strlen(unsorted), unsortedHandler, options, error));
        CHECK(unsortedHandler.ways.size() == 1);
        CHECK(unsortedHandler.ways[0].nodes.size() == 2);
        CHECK(unsortedReader.nodeLocation(5, location));
        CHECK(std::fabs(location.lat - 1.0) < 1e-7);
        CHECK(unsortedReader.nodeLocation(2, location));
        CHECK(std::fabs(location.lat - 2.0) < 1e-7);
    }

    static void testPbf(bool compressed)
    {
        Bytes pbf = makePbf(compressed);
        CollectHandler handler;
        Reader reader;
        Options options;
        std::string error;
        CHECK(reader.readBuffer(pbf.data(), pbf.size(), handler, options, error));

        const Stats& stats = reader.stats();
        CHECK(stats.nodes == 3);
        CHECK(stats.ways == 1);
        CHECK(stats.relations == 1);
        CHECK(handler.nodes.size() == 3);
        CHECK(handler.ways.size() == 1);
        CHECK(handler.relations.size() == 1);

        CHECK(handler.nodes[1].id == 2);
        CHECK(std::fabs(handler.nodes[1].lat - 35.1) < 1e-6);
        CHECK(std::fabs(handler.nodes[1].lon - 139.1) < 1e-6);
        CHECK(tagValue(handler.nodes[0].tags, "name") == "A & B");

        CHECK(handler.ways[0].id == 10);
        CHECK(handler.ways[0].nodes.size() == 3);
        CHECK(handler.ways[0].nodes[0] == 1);
        CHECK(handler.ways[0].nodes[2] == 3);
        CHECK(tagValue(handler.ways[0].tags, "highway") == "residential");

        CHECK(handler.relations[0].id == 20);
        CHECK(handler.relations[0].members.size() == 1);
        CHECK(handler.relations[0].members[0].ref == 10);
        CHECK(handler.relations[0].members[0].type == MemberType::Way);
        CHECK(handler.relations[0].members[0].role == "outer");

        Location location;
        CHECK(reader.nodeLocation(3, location));
        CHECK(std::fabs(location.lat - 35.2) < 1e-6);

        // Plugin mode: node handlers are not needed, but ways still resolve refs.
        CollectHandler noNodes;
        Reader noNodeReader;
        Options noNodeOptions;
        noNodeOptions.readNodes = false;
        CHECK(noNodeReader.readBuffer(pbf.data(), pbf.size(), noNodes, noNodeOptions, error));
        CHECK(noNodes.nodes.empty());
        CHECK(noNodes.ways.size() == 1);
        CHECK(noNodeReader.nodeLocation(1, location));

        Bytes broken = pbf;
        broken.resize(broken.size() / 2);
        std::string error2;
        CHECK(!reader.readBuffer(broken.data(), broken.size(), handler, options, error2));
    }

    struct CountingHandler : public Handler
    {
        unsigned long long nodes = 0, ways = 0, relations = 0;

        virtual void node(const Node&) { ++nodes; }
        virtual void way(const Way&) { ++ways; }
        virtual void relation(const Relation&) { ++relations; }
    };

    static void benchmarkXml(int nodeCount, int wayCount)
    {
        std::string xml;
        xml.reserve(static_cast<size_t>(nodeCount) * 80 + static_cast<size_t>(wayCount) * 80);
        xml += "<?xml version=\"1.0\"?><osm version=\"0.6\">";
        char buffer[160];
        for (int i = 0; i < nodeCount; ++i)
        {
            std::snprintf(buffer, sizeof(buffer),
                          "<node id=\"%d\" lat=\"35.%07d\" lon=\"139.%07d\"/>",
                          i + 1, i % 10000000, i % 10000000);
            xml += buffer;
        }
        for (int i = 0; i < wayCount; ++i)
        {
            std::snprintf(buffer, sizeof(buffer),
                          "<way id=\"%d\"><nd ref=\"1\"/><nd ref=\"2\"/><tag k=\"highway\" v=\"residential\"/></way>",
                          1000000 + i);
            xml += buffer;
        }
        xml += "</osm>";

        CountingHandler handler;
        Reader reader;
        Options options;
        std::string error;
        bool ok = reader.readBuffer(xml.data(), xml.size(), handler, options, error);
        const Stats& stats = reader.stats();
        CHECK(ok);
        if (ok)
        {
            std::printf("XML benchmark: %.1f MB, %llu nodes, %llu ways, %.3f s, %.1f MB/s, %.1f M nodes/s\n",
                        static_cast<double>(xml.size()) / (1024.0 * 1024.0),
                        static_cast<unsigned long long>(stats.nodes),
                        static_cast<unsigned long long>(stats.ways),
                        stats.seconds,
                        (static_cast<double>(xml.size()) / (1024.0 * 1024.0)) / stats.seconds,
                        static_cast<double>(stats.nodes) / stats.seconds / 1e6);
        }
    }

    static Bytes makeLargeDenseNodes(int count)
    {
        std::vector<uint64_t> ids, lats, lons, keysVals;
        ids.reserve(count);
        lats.reserve(count);
        lons.reserve(count);
        keysVals.reserve(static_cast<size_t>(count) * 3);
        for (int i = 0; i < count; ++i)
        {
            ids.push_back(zigzag(i == 0 ? 1 : 1));
            lats.push_back(zigzag(i == 0 ? 350000000 : 1));
            lons.push_back(zigzag(i == 0 ? 1390000000 : 1));
            keysVals.push_back(1);
            keysVals.push_back(2);
            keysVals.push_back(0);
        }

        Bytes dense;
        putPacked(dense, 1, ids);
        putPacked(dense, 8, lats);
        putPacked(dense, 9, lons);
        putPacked(dense, 10, keysVals);
        return dense;
    }

    static void benchmarkPbf(int nodeCount, bool compressed, bool indexNodes)
    {
        Bytes table = makeStringTable();
        Bytes group;
        putMessage(group, 2, makeLargeDenseNodes(nodeCount));
        putMessage(group, 3, makeWay());

        Bytes block;
        putMessage(block, 1, table);
        putMessage(block, 2, group);
        putUInt64(block, 17, 100);

        Bytes file;
        appendBlock(file, "OSMHeader", makeBlob(makeHeaderBlock(), compressed));
        appendBlock(file, "OSMData", makeBlob(block, compressed));

        CountingHandler handler;
        Reader reader;
        Options options;
        options.indexNodes = indexNodes;
        std::string error;
        bool ok = reader.readBuffer(file.data(), file.size(), handler, options, error);
        const Stats& stats = reader.stats();
        CHECK(ok);
        if (ok)
        {
            std::printf("PBF benchmark (%s, index=%d): %.1f MB, %llu nodes, %.3f s, %.1f MB/s, %.1f M nodes/s\n",
                        compressed ? "zlib" : "raw", indexNodes ? 1 : 0,
                        static_cast<double>(file.size()) / (1024.0 * 1024.0),
                        static_cast<unsigned long long>(stats.nodes),
                        stats.seconds,
                        (static_cast<double>(file.size()) / (1024.0 * 1024.0)) / stats.seconds,
                        static_cast<double>(stats.nodes) / stats.seconds / 1e6);
        }
    }
}

int main()
{
    testXml();
    testPbf(false);
    testPbf(true);
    benchmarkXml(100000, 10000);
    benchmarkPbf(100000, false, true);
    benchmarkPbf(100000, false, false);
    benchmarkPbf(100000, true, true);
    benchmarkPbf(100000, true, false);

    if (failures == 0)
    {
        std::printf("All OSM parser tests passed.\n");
        return 0;
    }
    std::printf("%d OSM parser test(s) failed.\n", failures);
    return 1;
}
