#include "UnityYaml.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace osgVerse
{
namespace Unity
{
namespace
{
    std::string trim(const std::string& s)
    {
        size_t b = 0, e = s.size();
        while (b < e && std::isspace((unsigned char)s[b])) ++b;
        while (e > b && std::isspace((unsigned char)s[e - 1])) --e;
        return s.substr(b, e - b);
    }

    bool startsWith(const std::string& s, const std::string& p)
    { return s.size() >= p.size() && s.compare(0, p.size(), p) == 0; }

    bool endsWith(const std::string& s, const std::string& p)
    { return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0; }

    bool isDashLine(const std::string& s)
    { return !s.empty() && s[0] == '-' && (s.size() == 1 || std::isspace((unsigned char)s[1])); }

    struct Line
    {
        int indent;
        std::string text;
    };

    bool isBlankOrComment(const std::string& raw)
    {
        size_t i = 0;
        while (i < raw.size() && std::isspace((unsigned char)raw[i])) ++i;
        return i >= raw.size() || raw[i] == '#';
    }

    int lineIndent(const std::string& raw)
    {
        int i = 0;
        while (i < (int)raw.size() && raw[i] == ' ') ++i;
        return i;
    }

    std::vector<Line> makeLines(const std::string& text)
    {
        std::vector<Line> out;
        std::istringstream iss(text);
        std::string raw;
        bool first = true;
        while (std::getline(iss, raw))
        {
            if (!raw.empty() && raw.back() == '\r') raw.pop_back();
            if (first)
            {
                if (raw.size() >= 3 && (unsigned char)raw[0] == 0xEF &&
                    (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF)
                    raw = raw.substr(3);
                first = false;
            }
            // Tabs are invalid in YAML indentation; treat each as 4 spaces like most parsers
            if (raw.find('\t') != std::string::npos)
            {
                std::string expanded;
                for (size_t i = 0; i < raw.size(); ++i)
                {
                    if (raw[i] == '\t') expanded += "    ";
                    else expanded += raw[i];
                }
                raw.swap(expanded);
            }
            if (isBlankOrComment(raw)) continue;

            int indent = lineIndent(raw);
            size_t start = (size_t)indent;
            while (start < raw.size() && raw[start] == ' ') ++start;
            Line ln; ln.indent = indent; ln.text = raw.substr(start);
            // Strip a line marker if it somehow reached block content
            if (startsWith(ln.text, "---")) continue;
            if (ln.text[0] == '%' || ln.text[0] == '#' || ln.text == "...") continue;
            out.push_back(ln);
        }
        return out;
    }

    size_t findTopLevelColon(const std::string& s)
    {
        char quote = 0; int depth = 0;
        for (size_t i = 0; i < s.size(); ++i)
        {
            char c = s[i];
            if (quote)
            {
                if (quote == '"' && c == '\\' && i + 1 < s.size()) { ++i; continue; }
                if (c == quote)
                {
                    if (quote == '\'' && i + 1 < s.size() && s[i + 1] == '\'') { ++i; continue; }
                    quote = 0;
                }
                continue;
            }
            if (c == '"' || c == '\'') { quote = c; continue; }
            if (c == '{' || c == '[') { ++depth; continue; }
            if (c == '}' || c == ']') { if (depth > 0) --depth; continue; }
            if (c == ':' && depth == 0)
            {
                if (i + 1 == s.size() || std::isspace((unsigned char)s[i + 1])) return i;
            }
        }
        return std::string::npos;
    }

    bool isMapEntryLine(const std::string& s)
    {
        size_t c = findTopLevelColon(s);
        return c != std::string::npos;
    }

    std::string unquoteScalar(const std::string& in)
    {
        std::string s = trim(in);
        if (s.size() >= 2 && s.front() == '\'' && s.back() == '\'')
        {
            std::string r;
            for (size_t i = 1; i + 1 < s.size(); ++i)
            {
                if (s[i] == '\'' && i + 2 < s.size() && s[i + 1] == '\'') { r += '\''; ++i; }
                else r += s[i];
            }
            return r;
        }
        if (s.size() >= 2 && s.front() == '"' && s.back() == '"')
        {
            std::string r;
            for (size_t i = 1; i + 1 < s.size(); ++i)
            {
                char c = s[i];
                if (c == '\\' && i + 2 < s.size())
                {
                    char n = s[++i];
                    switch (n)
                    {
                    case 'n': r += '\n'; break;
                    case 'r': r += '\r'; break;
                    case 't': r += '\t'; break;
                    case '"': r += '"'; break;
                    case '\\': r += '\\'; break;
                    case '/': r += '/'; break;
                    default: r += n; break;
                    }
                }
                else r += c;
            }
            return r;
        }
        return s;
    }

    std::vector<std::string> splitTopLevel(const std::string& s, char sep)
    {
        std::vector<std::string> out;
        char quote = 0; int depth = 0;
        size_t start = 0;
        for (size_t i = 0; i < s.size(); ++i)
        {
            char c = s[i];
            if (quote)
            {
                if (quote == '"' && c == '\\' && i + 1 < s.size()) { ++i; continue; }
                if (c == quote)
                {
                    if (quote == '\'' && i + 1 < s.size() && s[i + 1] == '\'') { ++i; continue; }
                    quote = 0;
                }
                continue;
            }
            if (c == '"' || c == '\'') { quote = c; continue; }
            if (c == '{' || c == '[') { ++depth; continue; }
            if (c == '}' || c == ']') { if (depth > 0) --depth; continue; }
            if (c == sep && depth == 0)
            {
                out.push_back(s.substr(start, i - start));
                start = i + 1;
            }
        }
        out.push_back(s.substr(start));
        return out;
    }

    Value parseInlineValue(const std::string& raw);

    Value parseFlowMap(const std::string& body)
    {
        Value v; v.type = Value::Map;
        std::string inner = trim(body);
        if (inner.empty()) return v;
        std::vector<std::string> entries = splitTopLevel(inner, ',');
        for (size_t i = 0; i < entries.size(); ++i)
        {
            std::string entry = trim(entries[i]);
            if (entry.empty()) continue;
            size_t colon = findTopLevelColon(entry);
            if (colon == std::string::npos)
            {
                // YAML allows a key without value inside flow maps
                v.fields[unquoteScalar(entry)] = Value();
                continue;
            }
            std::string key = unquoteScalar(trim(entry.substr(0, colon)));
            std::string val = trim(entry.substr(colon + 1));
            v.fields[key] = val.empty() ? Value() : parseInlineValue(val);
        }
        return v;
    }

    Value parseFlowSeq(const std::string& body)
    {
        Value v; v.type = Value::Seq;
        std::string inner = trim(body);
        if (inner.empty()) return v;
        std::vector<std::string> entries = splitTopLevel(inner, ',');
        for (size_t i = 0; i < entries.size(); ++i)
        {
            std::string entry = trim(entries[i]);
            if (entry.empty()) continue;
            v.items.push_back(parseInlineValue(entry));
        }
        return v;
    }

    Value parseInlineValue(const std::string& raw)
    {
        std::string s = trim(raw);
        if (s.empty()) return Value();
        if (s[0] == '{' && s.back() == '}')
            return parseFlowMap(s.substr(1, s.size() - 2));
        if (s[0] == '[' && s.back() == ']')
            return parseFlowSeq(s.substr(1, s.size() - 2));
        return Value::makeScalar(unquoteScalar(s));
    }

    class BlockParser
    {
    public:
        BlockParser(const std::vector<Line>& lines) : _lines(lines), _index(0) {}

        Value parseBlockAt(int indent)
        {
            if (_index >= _lines.size() || _lines[_index].indent < indent) return Value();
            if (isDashLine(_lines[_index].text))
                return parseSequence(indent);
            return parseMap(indent);
        }

        size_t index() const { return _index; }
        bool done() const { return _index >= _lines.size(); }

    protected:
        // Unity wraps long flow maps/sequences over multiple lines, e.g.
        // m_CorrespondingSourceObject: {fileID: 1, guid: abc,
        //   type: 3}
        static int flowBalance(const std::string& s)
        {
            int depth = 0; char quote = 0;
            for (size_t i = 0; i < s.size(); ++i)
            {
                char c = s[i];
                if (quote)
                {
                    if (quote == '"' && c == '\\' && i + 1 < s.size()) { ++i; continue; }
                    if (c == quote) quote = 0;
                    continue;
                }
                if (c == '"' || c == '\'') { quote = c; continue; }
                if (c == '{' || c == '[') ++depth;
                else if (c == '}' || c == ']') --depth;
            }
            return depth;
        }

        std::string collectFlowValue(const std::string& first)
        {
            std::string text = first;
            while (flowBalance(text) > 0 && _index < _lines.size())
            {
                text += " ";
                text += trim(_lines[_index].text);
                ++_index;
            }
            return text;
        }

        void parseMapEntry(Value& map, const std::string& firstText, int firstIndent, bool hasFirst)
        {
            bool first = hasFirst;
            // A sequence item parsed via hasFirst is valid even when it is the last line of a document
            while (first || _index < _lines.size())
            {
                std::string text; int indent = 0;
                if (first)
                {
                    text = firstText; indent = firstIndent; first = false;
                }
                else
                {
                    if (_lines[_index].indent < firstIndent) break;
                    if (_lines[_index].indent > firstIndent) break;
                    if (isDashLine(_lines[_index].text)) break;
                    text = _lines[_index].text; indent = _lines[_index].indent;
                    ++_index;
                }

                size_t colon = findTopLevelColon(text);
                if (colon == std::string::npos) continue;
                std::string key = unquoteScalar(trim(text.substr(0, colon)));
                std::string rest = trim(text.substr(colon + 1));
                if (key.empty()) continue;

                if (rest.empty())
                {
                    if (_index < _lines.size())
                    {
                        int ni = _lines[_index].indent;
                        if (ni > indent)
                            map.fields[key] = parseBlockAt(ni);
                        else if (ni == indent && isDashLine(_lines[_index].text))
                            map.fields[key] = parseSequence(indent);
                        else
                            map.fields[key] = Value();
                    }
                    else map.fields[key] = Value();
                }
                else if (rest == "|" || rest == ">" || rest == "|-" || rest == ">-")
                {
                    // Block scalar: collect lines deeper than the key
                    bool folded = rest[0] == '>';
                    std::string joined; int base = -1;
                    while (_index < _lines.size() && _lines[_index].indent > indent)
                    {
                        if (base < 0) base = _lines[_index].indent;
                        int extra = _lines[_index].indent - base;
                        if (!joined.empty()) joined += folded ? " " : "\n";
                        joined += std::string((size_t)std::max(0, extra), ' ') + _lines[_index].text;
                        ++_index;
                    }
                    map.fields[key] = Value::makeScalar(joined);
                }
                else
                {
                    std::string valueText = rest;
                    if (valueText[0] == '{' || valueText[0] == '[')
                        valueText = collectFlowValue(valueText);
                    map.fields[key] = parseInlineValue(valueText);
                }
            }
        }

        Value parseMap(int indent)
        {
            Value map; map.type = Value::Map;
            parseMapEntry(map, std::string(), indent, false);
            return map;
        }

        Value parseSequence(int indent)
        {
            Value seq; seq.type = Value::Seq;
            while (_index < _lines.size() && _lines[_index].indent == indent &&
                   isDashLine(_lines[_index].text))
            {
                const Line& ln = _lines[_index];
                std::string text = ln.text;
                size_t pos = 1;
                while (pos < text.size() && text[pos] == ' ') ++pos;
                if (pos >= text.size())
                {
                    ++_index;
                    if (_index < _lines.size() && _lines[_index].indent > indent)
                        seq.items.push_back(parseBlockAt(_lines[_index].indent));
                    else seq.items.push_back(Value());
                    continue;
                }

                std::string rest = text.substr(pos);
                int contentIndent = ln.indent + (int)pos;
                ++_index;
                if (isMapEntryLine(rest))
                {
                    Value item; item.type = Value::Map;
                    parseMapEntry(item, rest, contentIndent, true);
                    seq.items.push_back(item);
                }
                else if (rest[0] == '{' || rest[0] == '[')
                    seq.items.push_back(parseInlineValue(collectFlowValue(rest)));
                else if (rest == "|" || rest == ">" || rest == "|-" || rest == ">-")
                {
                    bool folded = rest[0] == '>';
                    std::string joined;
                    while (_index < _lines.size() && _lines[_index].indent > indent)
                    {
                        if (!joined.empty()) joined += folded ? " " : "\n";
                        joined += _lines[_index].text;
                        ++_index;
                    }
                    seq.items.push_back(Value::makeScalar(joined));
                }
                else
                    seq.items.push_back(parseInlineValue(rest));
            }
            return seq;
        }

        const std::vector<Line>& _lines;
        size_t _index;
    };

    Value parseYamlLines(const std::vector<Line>& lines)
    {
        if (lines.empty()) return Value();
        BlockParser parser(lines);
        return parser.parseBlockAt(lines[0].indent);
    }

    struct DocSplit
    {
        std::string classID, fileID; bool stripped;
        std::vector<Line> lines;
        DocSplit() : stripped(false) {}
    };

    void parseDocHeader(const std::string& raw, std::string& classID, std::string& fileID, bool& stripped)
    {
        classID.clear(); fileID.clear(); stripped = false;
        std::istringstream iss(raw);
        std::string tok;
        while (iss >> tok)
        {
            if (startsWith(tok, "!u!")) classID = tok.substr(3);
            else if (startsWith(tok, "&")) fileID = tok.substr(1);
            else if (tok == "stripped") stripped = true;
        }
        // fileID may be followed by a comment token; trim to numeric range
        size_t end = 0;
        while (end < fileID.size() && (std::isdigit((unsigned char)fileID[end]) || fileID[end] == '-')) ++end;
        fileID = fileID.substr(0, end);
    }

    std::vector<DocSplit> splitDocuments(const std::string& text)
    {
        std::vector<DocSplit> docs;
        std::istringstream iss(text);
        std::string raw;
        bool inDoc = false, firstLine = true;
        DocSplit current;
        std::ostringstream body;
        std::string header;

        auto flush = [&]()
        {
            if (!inDoc) return;
            std::vector<Line> lines = makeLines(body.str());
            if (!lines.empty() || !header.empty())
            {
                current.lines.swap(lines);
                docs.push_back(current);
            }
            current = DocSplit(); body.str(""); body.clear(); header.clear(); inDoc = false;
        };

        while (std::getline(iss, raw))
        {
            if (!raw.empty() && raw.back() == '\r') raw.pop_back();
            if (firstLine)
            {
                if (raw.size() >= 3 && (unsigned char)raw[0] == 0xEF &&
                    (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF)
                    raw = raw.substr(3);
                firstLine = false;
            }
            std::string trimmed = trim(raw);
            if (startsWith(raw, "---"))
            {
                flush();
                inDoc = true;
                header = raw.substr(3);
                parseDocHeader(header, current.classID, current.fileID, current.stripped);
                continue;
            }
            if (!inDoc)
            {
                if (trimmed.empty() || trimmed[0] == '%' || trimmed[0] == '#') continue;
                // Plain YAML file without a --- marker
                inDoc = true;
            }
            body << raw << '\n';
        }
        flush();
        return docs;
    }

    Value documentContentRoot(const std::vector<Line>& lines, std::string& type)
    {
        type.clear();
        Value root = parseYamlLines(lines);
        if (root.isMap() && root.fields.size() == 1)
        {
            type = root.fields.begin()->first;
            return root.fields.begin()->second;
        }
        return root;
    }
}

    float Value::asFloat(float def) const
    {
        if (type != Scalar || scalar.empty()) return def;
        char* end = NULL;
        float v = std::strtof(scalar.c_str(), &end);
        return (end && end != scalar.c_str()) ? v : def;
    }

    int Value::asInt(int def) const
    {
        if (type != Scalar || scalar.empty()) return def;
        char* end = NULL;
        long v = std::strtol(scalar.c_str(), &end, 10);
        return (end && end != scalar.c_str()) ? (int)v : def;
    }

    bool Value::asBool(bool def) const
    {
        if (type != Scalar || scalar.empty()) return def;
        std::string v = scalar;
        std::transform(v.begin(), v.end(), v.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        if (v == "1" || v == "true" || v == "yes" || v == "on") return true;
        if (v == "0" || v == "false" || v == "no" || v == "off") return false;
        return def;
    }

    Value parseYaml(const std::string& text)
    {
        std::vector<Line> lines = makeLines(text);
        return parseYamlLines(lines);
    }

    std::vector<Document> parseDocuments(const std::string& text)
    {
        std::vector<Document> out;
        std::vector<DocSplit> splits = splitDocuments(text);
        for (size_t i = 0; i < splits.size(); ++i)
        {
            Document doc;
            doc.classID = splits[i].classID;
            doc.fileID = splits[i].fileID;
            doc.stripped = splits[i].stripped;
            doc.content = documentContentRoot(splits[i].lines, doc.type);
            if (doc.type.empty() && !doc.fileID.empty())
            {
                // Try common Unity class IDs when the root key is absent
                static const struct { const char* id; const char* name; } classNames[] = {
                    {"1", "GameObject"}, {"4", "Transform"}, {"20", "Camera"}, {"21", "Material"},
                    {"23", "MeshRenderer"}, {"33", "MeshFilter"}, {"43", "Mesh"}, {"95", "Animator"},
                    {"108", "Light"}, {"114", "MonoBehaviour"}, {"137", "SkinnedMeshRenderer"},
                    {"1001", "Prefab"}, {"100100000", "PrefabInstance"}
                };
                for (size_t k = 0; k < sizeof(classNames) / sizeof(classNames[0]); ++k)
                    if (doc.classID == classNames[k].id) { doc.type = classNames[k].name; break; }
            }
            out.push_back(doc);
        }
        return out;
    }

    Meta parseMeta(const std::string& text)
    {
        Meta meta;
        Value root = parseYaml(text);
        if (!root.isMap()) return meta;

        meta.guid = root.get("guid").asString();
        meta.folderAsset = root.get("folderAsset").asBool(false);

        const Value* importer = NULL;
        std::string importerName;
        for (std::map<std::string, Value>::const_iterator it = root.fields.begin();
             it != root.fields.end(); ++it)
        {
            if (it->first == "guid" || it->first == "fileFormatVersion" || it->first == "folderAsset" ||
                it->first == "timeCreated" || it->first == "serializedVersion")
                continue;
            if (endsWith(it->first, "Importer") && it->second.isMap())
            {
                importer = &it->second; importerName = it->first; break;
            }
        }
        if (!importer)
        {
            // Some generated .meta files store the importer fields at the top level
            const Value* c = root.find("content");
            if (c && c->isMap())
            {
                meta.content = *c;
                meta.type = root.get("type").asString();
            }
            else meta.content = root;
        }
        else
        {
            meta.type = importerName;
            meta.content = *importer;
        }

        meta.mainObjectFileID = meta.content.get("mainObjectFileID").asString();
        if (meta.mainObjectFileID.empty()) meta.mainObjectFileID = root.get("mainObjectFileID").asString();

        const Value* recycle = meta.content.find("fileIDToRecycleName");
        if (recycle && recycle->isMap())
        {
            for (std::map<std::string, Value>::const_iterator it = recycle->fields.begin();
                 it != recycle->fields.end(); ++it)
                meta.fileIDToName[it->first] = it->second.asString();
        }

        const Value* table = meta.content.find("internalIDToNameTable");
        if (table && table->isSeq())
        {
            for (size_t i = 0; i < table->items.size(); ++i)
            {
                const Value& item = table->items[i];
                if (!item.isMap()) continue;
                const Value* first = item.find("first");
                const Value* second = item.find("second");
                if (!first || !second) continue;
                std::string id;
                if (first->isMap() && !first->fields.empty())
                    id = first->fields.begin()->second.asString();
                else if (first->isScalar())
                    id = first->scalar;
                if (!id.empty()) meta.fileIDToName[id] = second->asString();
            }
        }

        // Textures and other importers may expose a flat mainObjectFileID on content only;
        // material .mat.meta is the common case and is covered above.
        return meta;
    }
}
}
