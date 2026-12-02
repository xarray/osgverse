#include "osm_reader_impl.h"

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

namespace osgVerse
{
namespace MiniOSM
{
namespace
{
    // Decoded attribute strings are kept here.  std::deque never invalidates
    // references to existing elements when new strings are appended.
    struct StringArena
    {
        std::deque<std::string> chunks;
        StringRef keep(std::string&& value)
        {
            chunks.push_back(std::move(value));
            return StringRef(chunks.back());
        }
    };

    struct Scratch
    {
        std::vector<Tag> tags;
        std::vector<int64_t> refs;
        std::vector<RelationMember> members;

        Scratch()
        {
            tags.reserve(8);
            refs.reserve(32);
            members.reserve(4);
        }

        void clearElement()
        {
            tags.clear();
            refs.clear();
            members.clear();
        }
    };

    static void appendUtf8(std::string& out, unsigned int cp)
    {
        if (cp <= 0x7f) out.push_back(static_cast<char>(cp));
        else if (cp <= 0x7ff)
        {
            out.push_back(static_cast<char>(0xc0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
        }
        else if (cp <= 0xffff)
        {
            out.push_back(static_cast<char>(0xe0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
        }
        else
        {
            out.push_back(static_cast<char>(0xf0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
        }
    }

    static StringRef decodeEntities(StringRef input, StringArena& arena)
    {
        size_t amp = input.find('&');
        if (amp == StringRef::npos) return input;

        std::string out;
        out.reserve(input.size + 8);
        size_t i = 0;
        while (i < input.size)
        {
            char c = input[i];
            if (c != '&')
            {
                out.push_back(c);
                ++i;
                continue;
            }

            size_t semi = input.find(';', i + 1);
            if (semi == StringRef::npos)
            {
                out.append(input.data + i, input.size - i);
                break;
            }

            StringRef entity(input.data + i + 1, semi - i - 1);
            if (entity == "amp") out.push_back('&');
            else if (entity == "lt") out.push_back('<');
            else if (entity == "gt") out.push_back('>');
            else if (entity == "quot") out.push_back('"');
            else if (entity == "apos") out.push_back('\'');
            else if (!entity.empty() && entity[0] == '#')
            {
                std::string number = entity.str();
                const char* begin = number.c_str();
                int base = 10;
                if (number.size() > 1 && (number[1] == 'x' || number[1] == 'X'))
                {
                    begin += 2;
                    base = 16;
                }
                else begin += 1;

                char* endp = NULL;
                unsigned long cp = std::strtoul(begin, &endp, base);
                if (endp && endp != begin && *endp == '\0') appendUtf8(out, static_cast<unsigned int>(cp));
                else out.append(input.data + i, semi - i + 1);
            }
            else out.append(input.data + i, semi - i + 1);
            i = semi + 1;
        }
        return arena.keep(std::move(out));
    }

    static bool parseDouble(StringRef text, double& value)
    {
        if (text.empty() || text.size >= 64) return false;
        char buffer[64];
        std::memcpy(buffer, text.data, text.size);
        buffer[text.size] = '\0';
        char* endp = NULL;
        value = std::strtod(buffer, &endp);
        return endp != buffer && *endp == '\0';
    }

    static bool parseInt64(StringRef text, int64_t& value)
    {
        if (text.empty()) return false;
        size_t i = 0;
        bool negative = false;
        if (text[i] == '-' || text[i] == '+')
        {
            negative = text[i] == '-';
            ++i;
        }
        if (i >= text.size) return false;

        uint64_t result = 0;
        for (; i < text.size; ++i)
        {
            char c = text[i];
            if (c < '0' || c > '9') return false;
            result = result * 10 + static_cast<uint64_t>(c - '0');
        }
        value = negative ? -static_cast<int64_t>(result) : static_cast<int64_t>(result);
        return true;
    }

    // Find the closing '>' while respecting quoted attribute values.
    static const char* findTagEnd(const char* begin, const char* end)
    {
        bool single = false, doubleQuote = false;
        for (const char* p = begin; p < end; ++p)
        {
            char c = *p;
            if (single) { if (c == '\'') single = false; }
            else if (doubleQuote) { if (c == '"') doubleQuote = false; }
            else if (c == '\'') single = true;
            else if (c == '"') doubleQuote = true;
            else if (c == '>') return p;
        }
        return end;
    }

    static const char* findSequence(const char* begin, const char* end, const char* what)
    {
        size_t n = std::strlen(what);
        if (n == 0) return begin;
        for (const char* p = begin; p + n <= end; ++p)
            if (std::memcmp(p, what, n) == 0) return p;
        return end;
    }

    template <typename Callback>
    static void forEachAttribute(const char* begin, const char* end, Callback callback)
    {
        const char* p = begin;
        while (p < end)
        {
            while (p < end && std::isspace(static_cast<unsigned char>(*p))) ++p;
            if (p >= end || *p == '/' || *p == '>') break;

            const char* nameBegin = p;
            while (p < end && !std::isspace(static_cast<unsigned char>(*p)) &&
                   *p != '=' && *p != '/' && *p != '>') ++p;
            StringRef name(nameBegin, static_cast<size_t>(p - nameBegin));

            while (p < end && std::isspace(static_cast<unsigned char>(*p))) ++p;
            if (p >= end || *p != '=')
            {
                if (p < end) ++p;
                continue;
            }
            ++p;
            while (p < end && std::isspace(static_cast<unsigned char>(*p))) ++p;
            if (p >= end) break;

            char quote = *p;
            if (quote != '"' && quote != '\'') break;
            ++p;
            const char* valueBegin = p;
            while (p < end && *p != quote) ++p;
            StringRef value(valueBegin, static_cast<size_t>(p - valueBegin));
            if (p < end) ++p;
            callback(name, value);
        }
    }

    static MemberType memberType(StringRef text, bool& ok)
    {
        ok = true;
        if (text == "node") return MemberType::Node;
        if (text == "way") return MemberType::Way;
        if (text == "relation") return MemberType::Relation;
        ok = false;
        return MemberType::Node;
    }
}

bool parseXml(const char* data, size_t size, ParseContext& context, std::string& error)
{
    if (!data || size == 0)
    {
        error = "empty XML input";
        return false;
    }

    StringArena arena;
    Scratch scratch;

    enum Current { NONE, NODE, WAY, RELATION };
    Current current = NONE;
    int64_t currentId = 0;
    double currentLat = 0.0, currentLon = 0.0;
    bool currentHasLocation = false;

    auto emitTag = [&](StringRef key, StringRef value)
    {
        Tag tag;
        tag.key = decodeEntities(key, arena);
        tag.value = decodeEntities(value, arena);
        scratch.tags.push_back(tag);
    };

    auto emitNode = [&]()
    {
        Node node;
        node.id = currentId;
        node.location = Location(currentLat, currentLon, currentHasLocation);
        node.tags = Span<const Tag>(scratch.tags.data(), scratch.tags.size());
        if (context.options.indexNodes && currentHasLocation)
            context.index.add(node.id, node.location);
        if (context.options.readNodes) context.handler.node(node);
        context.stats.nodes += 1;
        context.stats.tags += scratch.tags.size();
        scratch.clearElement();
        current = NONE;
    };

    auto emitWay = [&]()
    {
        Way way;
        way.id = currentId;
        way.nodes = Span<const int64_t>(scratch.refs.data(), scratch.refs.size());
        way.tags = Span<const Tag>(scratch.tags.data(), scratch.tags.size());
        if (context.options.readWays) context.handler.way(way);
        context.stats.ways += 1;
        context.stats.tags += scratch.tags.size();
        scratch.clearElement();
        current = NONE;
    };

    auto emitRelation = [&]()
    {
        Relation relation;
        relation.id = currentId;
        relation.members = Span<const RelationMember>(scratch.members.data(), scratch.members.size());
        relation.tags = Span<const Tag>(scratch.tags.data(), scratch.tags.size());
        if (context.options.readRelations) context.handler.relation(relation);
        context.stats.relations += 1;
        context.stats.tags += scratch.tags.size();
        scratch.clearElement();
        current = NONE;
    };

    const char* p = data;
    const char* end = data + size;

    // Skip a UTF-8 BOM if present.
    if (size >= 3 && static_cast<unsigned char>(p[0]) == 0xef &&
        static_cast<unsigned char>(p[1]) == 0xbb && static_cast<unsigned char>(p[2]) == 0xbf)
        p += 3;

    while (p < end)
    {
        const char* lt = static_cast<const char*>(std::memchr(p, '<', static_cast<size_t>(end - p)));
        if (!lt) break;
        p = lt;

        if (p + 4 <= end && p[1] == '!' && p[2] == '-' && p[3] == '-')
        {
            const char* close = findSequence(p + 4, end, "-->");
            if (close == end) { error = "unterminated XML comment"; return false; }
            p = close + 3;
            continue;
        }

        if (p + 9 <= end && p[1] == '!' && std::memcmp(p + 2, "[CDATA[", 7) == 0)
        {
            const char* close = findSequence(p + 9, end, "]]>");
            if (close == end) { error = "unterminated CDATA block"; return false; }
            p = close + 3;
            continue;
        }

        if (p + 2 <= end && p[1] == '?')
        {
            const char* close = findSequence(p + 2, end, "?>");
            if (close == end) { error = "unterminated XML processing instruction"; return false; }
            p = close + 2;
            continue;
        }

        if (p + 2 <= end && p[1] == '!')
        {
            const char* close = findTagEnd(p + 2, end);
            if (close == end) { error = "unterminated XML declaration"; return false; }
            p = close + 1;
            continue;
        }

        const char* tagEnd = findTagEnd(p + 1, end);
        if (tagEnd == end) { error = "unterminated XML element"; return false; }

        bool closing = p[1] == '/';
        const char* nameBegin = p + (closing ? 2 : 1);
        const char* nameEnd = nameBegin;
        while (nameEnd < tagEnd && !std::isspace(static_cast<unsigned char>(*nameEnd)) &&
               *nameEnd != '/' && *nameEnd != '>') ++nameEnd;
        StringRef name(nameBegin, static_cast<size_t>(nameEnd - nameBegin));
        bool selfClosing = tagEnd > p && tagEnd[-1] == '/';
        const char* attrsBegin = nameEnd;
        const char* attrsEnd = tagEnd;

        if (closing)
        {
            if (name == "node")
            {
                if (current != NODE) { error = "unexpected </node>"; return false; }
                emitNode();
            }
            else if (name == "way")
            {
                if (current != WAY) { error = "unexpected </way>"; return false; }
                emitWay();
            }
            else if (name == "relation")
            {
                if (current != RELATION) { error = "unexpected </relation>"; return false; }
                emitRelation();
            }
        }
        else if (name == "node")
        {
            if (current != NONE) { error = "nested <node>"; return false; }
            current = NODE;
            currentId = 0;
            currentLat = currentLon = 0.0;
            currentHasLocation = false;
            forEachAttribute(attrsBegin, attrsEnd, [&](StringRef key, StringRef value)
            {
                if (key == "id") parseInt64(value, currentId);
                else if (key == "lat") currentHasLocation = parseDouble(value, currentLat);
                else if (key == "lon") currentHasLocation = parseDouble(value, currentLon) && currentHasLocation;
            });
            if (selfClosing) emitNode();
        }
        else if (name == "way")
        {
            if (current != NONE) { error = "nested <way>"; return false; }
            current = WAY;
            currentId = 0;
            scratch.clearElement();
            forEachAttribute(attrsBegin, attrsEnd, [&](StringRef key, StringRef value)
            {
                if (key == "id") parseInt64(value, currentId);
            });
            if (selfClosing) emitWay();
        }
        else if (name == "relation")
        {
            if (current != NONE) { error = "nested <relation>"; return false; }
            current = RELATION;
            currentId = 0;
            scratch.clearElement();
            forEachAttribute(attrsBegin, attrsEnd, [&](StringRef key, StringRef value)
            {
                if (key == "id") parseInt64(value, currentId);
            });
            if (selfClosing) emitRelation();
        }
        else if (name == "tag")
        {
            if (current == NODE && !context.options.readNodes) { p = tagEnd + 1; continue; }
            if (current != NODE && current != WAY && current != RELATION) { p = tagEnd + 1; continue; }
            StringRef key, value;
            forEachAttribute(attrsBegin, attrsEnd, [&](StringRef attr, StringRef attrValue)
            {
                if (attr == "k") key = attrValue;
                else if (attr == "v") value = attrValue;
            });
            if (!key.empty()) emitTag(key, value);
        }
        else if (name == "nd")
        {
            if (current == WAY)
            {
                int64_t ref = 0;
                forEachAttribute(attrsBegin, attrsEnd, [&](StringRef attr, StringRef attrValue)
                {
                    if (attr == "ref") parseInt64(attrValue, ref);
                });
                scratch.refs.push_back(ref);
            }
        }
        else if (name == "member")
        {
            if (current == RELATION)
            {
                RelationMember member;
                StringRef type, role;
                forEachAttribute(attrsBegin, attrsEnd, [&](StringRef attr, StringRef attrValue)
                {
                    if (attr == "ref") parseInt64(attrValue, member.ref);
                    else if (attr == "type") type = attrValue;
                    else if (attr == "role") role = attrValue;
                });
                bool ok = false;
                member.type = memberType(type, ok);
                member.role = decodeEntities(role, arena);
                if (ok) scratch.members.push_back(member);
            }
        }

        p = tagEnd + 1;
    }

    if (current != NONE)
    {
        error = "unterminated OSM element at end of file";
        return false;
    }

    context.stats.bytes += size;
    return true;
}
}
}

