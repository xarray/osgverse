#ifndef OSGVERSE_UNITY_YAML_H
#define OSGVERSE_UNITY_YAML_H

#include <map>
#include <string>
#include <vector>

namespace osgVerse
{
namespace Unity
{
    /** Minimal YAML value tree for Unity's YAML assets (.meta/.unity/.prefab/.mat).
        Unity emits a restricted YAML subset: block maps/sequences, flow maps/sequences,
        plain/quoted scalars and multi-document markers with !u!<class> &<fileID>. */
    struct Value
    {
        enum Type { NullType, Scalar, Map, Seq };
        Type type;
        std::string scalar;
        std::vector<Value> items;
        std::map<std::string, Value> fields;

        Value() : type(NullType) {}
        static Value makeScalar(const std::string& s)
        { Value v; v.type = Scalar; v.scalar = s; return v; }

        bool isValid() const { return type != NullType; }
        bool isMap() const { return type == Map; }
        bool isSeq() const { return type == Seq; }
        bool isScalar() const { return type == Scalar; }

        const Value* find(const std::string& key) const
        {
            if (type != Map) return NULL;
            std::map<std::string, Value>::const_iterator it = fields.find(key);
            return (it == fields.end()) ? NULL : &it->second;
        }
        const Value& get(const std::string& key) const
        {
            static const Value s_null;
            const Value* v = find(key);
            return v ? *v : s_null;
        }

        std::string asString(const std::string& def = std::string()) const
        { return type == Scalar ? scalar : def; }
        float asFloat(float def = 0.0f) const;
        int asInt(int def = 0) const;
        bool asBool(bool def = false) const;
    };

    struct Document
    {
        std::string classID;   // !u!<classID>
        std::string fileID;    // &<fileID>
        std::string type;      // root key, e.g. Transform / GameObject / Material
        bool stripped;
        Value content;         // value under the root key

        Document() : stripped(false) {}
    };

    /** Parsed asset.meta */
    struct Meta
    {
        std::string guid;
        std::string type;      // importer type, e.g. ModelImporter / TextureImporter
        bool folderAsset;
        Value content;         // importer block
        std::string mainObjectFileID;
        std::map<std::string, std::string> fileIDToName;

        Meta() : folderAsset(false) {}
        std::string findNameByFileID(const std::string& fileID) const
        {
            std::map<std::string, std::string>::const_iterator it = fileIDToName.find(fileID);
            return (it == fileIDToName.end()) ? std::string() : it->second;
        }
    };

    /** Parse a single YAML document (or the first mapping if there is no document marker). */
    Value parseYaml(const std::string& text);

    /** Parse a Unity multi-document YAML asset (scene/prefab/material/etc). */
    std::vector<Document> parseDocuments(const std::string& text);

    /** Parse a Unity .meta file into guid/importer/content/name-table. */
    Meta parseMeta(const std::string& text);
}
}

#endif
