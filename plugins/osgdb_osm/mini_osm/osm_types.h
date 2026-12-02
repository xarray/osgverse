#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace osgVerse
{
namespace MiniOSM
{
    // Non-owning string view.  The parser keeps the underlying buffer alive while a
    // handler callback runs; copy the bytes if they have to outlive the callback.
    struct StringRef
    {
        static const size_t npos = static_cast<size_t>(-1);

        const char* data;
        size_t size;

        StringRef() : data(NULL), size(0) {}
        StringRef(const char* s) : data(s), size(s ? std::strlen(s) : 0) {}
        StringRef(const char* s, size_t n) : data(s), size(n) {}
        StringRef(const std::string& s) : data(s.data()), size(s.size()) {}

        bool empty() const { return size == 0; }
        char operator[](size_t i) const { return data[i]; }
        const char* begin() const { return data; }
        const char* end() const { return data + size; }

        size_t find(char c, size_t from = 0) const
        {
            if (!data || from >= size) return npos;
            const void* p = std::memchr(data + from, c, size - from);
            return p ? static_cast<const char*>(p) - data : npos;
        }

        StringRef substr(size_t from, size_t count = npos) const
        {
            if (from >= size) return StringRef();
            size_t n = (count == npos || count > size - from) ? size - from : count;
            return StringRef(data + from, n);
        }

        std::string str() const { return data ? std::string(data, size) : std::string(); }

        bool operator==(const StringRef& rhs) const
        {
            return size == rhs.size && (size == 0 || std::memcmp(data, rhs.data, size) == 0);
        }
        bool operator!=(const StringRef& rhs) const { return !(*this == rhs); }
        bool operator==(const char* rhs) const
        {
            size_t n = rhs ? std::strlen(rhs) : 0;
            return size == n && (size == 0 || std::memcmp(data, rhs, size) == 0);
        }
        bool operator!=(const char* rhs) const { return !(*this == rhs); }
    };

    template <typename T>
    struct Span
    {
        const T* data;
        size_t size;

        Span() : data(NULL), size(0) {}
        Span(const T* d, size_t n) : data(d), size(n) {}

        bool empty() const { return size == 0; }
        const T& operator[](size_t i) const { return data[i]; }
        const T* begin() const { return data; }
        const T* end() const { return data + size; }
    };

    struct Tag
    {
        StringRef key;
        StringRef value;
    };

    struct Location
    {
        double lat;
        double lon;
        bool valid;

        Location() : lat(0.0), lon(0.0), valid(false) {}
        Location(double y, double x, bool v) : lat(y), lon(x), valid(v) {}
    };

    struct Node
    {
        int64_t id;
        Location location;
        Span<const Tag> tags;

        Node() : id(0) {}
    };

    struct Way
    {
        int64_t id;
        Span<const int64_t> nodes;
        Span<const Tag> tags;

        Way() : id(0) {}
    };

    enum class MemberType : uint8_t
    {
        Node = 0,
        Way = 1,
        Relation = 2
    };

    struct RelationMember
    {
        int64_t ref;
        MemberType type;
        StringRef role;

        RelationMember() : ref(0), type(MemberType::Node) {}
    };

    struct Relation
    {
        int64_t id;
        Span<const RelationMember> members;
        Span<const Tag> tags;

        Relation() : id(0) {}
    };

    class Handler
    {
    public:
        virtual ~Handler() {}
        virtual void node(const Node&) {}
        virtual void way(const Way&) {}
        virtual void relation(const Relation&) {}
    };

    struct Options
    {
        bool readNodes;
        bool readWays;
        bool readRelations;
        bool indexNodes;
        bool validateHeader;

        Options()
            : readNodes(true), readWays(true), readRelations(true),
              indexNodes(true), validateHeader(true)
        {}
    };

    struct Stats
    {
        uint64_t nodes;
        uint64_t ways;
        uint64_t relations;
        uint64_t tags;
        uint64_t bytes;
        double seconds;

        Stats() : nodes(0), ways(0), relations(0), tags(0), bytes(0), seconds(0.0) {}
    };
}
}
