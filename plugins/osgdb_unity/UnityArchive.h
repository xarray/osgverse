#ifndef OSGVERSE_UNITY_ARCHIVE_H
#define OSGVERSE_UNITY_ARCHIVE_H

#include "UnityYaml.h"
#include <map>
#include <string>
#include <vector>

namespace osgVerse
{
namespace Unity
{
    struct AssetEntry
    {
        std::string guid;
        std::string pathname;             // "Assets/..." with forward slashes
        bool hasAsset;
        bool hasMeta;
        std::vector<unsigned char> assetData;   // kept for .unitypackage entries
        mutable std::string metaText;
        std::string diskPath;             // set for extracted project entries

        mutable bool metaParsed;
        mutable Meta meta;

        AssetEntry() : hasAsset(false), hasMeta(false), metaParsed(false) {}
    };

    /** Unified asset store for .unitypackage archives and extracted Unity project folders. */
    class AssetStore
    {
    public:
        AssetStore() : _isPackage(false) {}

        bool loadPackage(const std::string& packageFile, std::string& error);
        bool loadProject(const std::string& assetFile, const std::string& projectRoot,
                         AssetEntry*& targetEntry, std::string& error);

        bool isPackage() const { return _isPackage; }
        const std::string& packagePath() const { return _packagePath; }
        const std::string& projectRoot() const { return _projectRoot; }

        const AssetEntry* findByGuid(const std::string& guid) const;
        const AssetEntry* findByPath(const std::string& path) const;
        const AssetEntry* findBestMatch(const std::string& pathOrGuid) const;
        std::vector<const AssetEntry*> findByExtension(const std::string& ext) const;
        const std::map<std::string, AssetEntry>& entries() const { return _entries; }

        bool readAssetBytes(const AssetEntry& entry, std::vector<unsigned char>& out) const;
        bool readAssetText(const AssetEntry& entry, std::string& out) const;
        const Meta* metaOf(const AssetEntry& entry) const;

        static std::string normalizePath(const std::string& p);

    protected:
        AssetEntry& entryForGuid(const std::string& guid);
        void registerPath(const AssetEntry& entry);
        bool parsePackageTar(const std::vector<unsigned char>& tar, std::string& error);

        std::map<std::string, AssetEntry> _entries;
        std::map<std::string, std::string> _pathToGuid;
        bool _isPackage;
        std::string _packagePath;
        std::string _projectRoot;
    };
}
}

#endif
