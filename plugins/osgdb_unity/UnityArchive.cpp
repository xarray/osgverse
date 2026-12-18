#include "UnityArchive.h"
#include <ghc/filesystem.hpp>
#include <zlib.h>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace osgVerse
{
namespace Unity
{
namespace
{
    namespace fs = ghc::filesystem;

    std::string trimAll(const std::string& s)
    {
        size_t b = 0, e = s.size();
        while (b < e && (std::isspace((unsigned char)s[b]) || s[b] == '\0')) ++b;
        while (e > b && (std::isspace((unsigned char)s[e - 1]) || s[e - 1] == '\0')) --e;
        return s.substr(b, e - b);
    }

    bool endsWithNoCase(const std::string& s, const std::string& p)
    {
        if (s.size() < p.size()) return false;
        for (size_t i = 0; i < p.size(); ++i)
            if (std::tolower((unsigned char)s[s.size() - p.size() + i]) !=
                std::tolower((unsigned char)p[i])) return false;
        return true;
    }

    std::string lower(std::string s)
    {
        std::transform(s.begin(), s.end(), s.begin(),
                       [](unsigned char c) { return (char)std::tolower(c); });
        return s;
    }

    std::string bytesToString(const std::vector<unsigned char>& bytes)
    {
        if (bytes.empty()) return std::string();
        return std::string((const char*)&bytes[0], bytes.size());
    }

    bool readFileBytes(const std::string& file, std::vector<unsigned char>& out)
    {
        std::ifstream fin(file.c_str(), std::ios::binary);
        if (!fin.good()) return false;
        fin.seekg(0, std::ios::end);
        std::streamoff size = fin.tellg();
        if (size < 0) return false;
        fin.seekg(0, std::ios::beg);
        out.resize((size_t)size);
        if (size > 0) fin.read((char*)&out[0], size);
        return true;
    }

    bool readGzipToMemory(const std::string& file, std::vector<unsigned char>& out, bool& isGzip)
    {
        std::vector<unsigned char> raw;
        if (!readFileBytes(file, raw)) return false;
        isGzip = (raw.size() >= 2 && raw[0] == 0x1f && raw[1] == 0x8b);
        if (!isGzip)
        {
            out.swap(raw); return true;
        }

        gzFile gz = gzopen(file.c_str(), "rb");
        if (!gz) return false;
        out.clear();
        unsigned char buffer[65536];
        int n = 0;
        while ((n = gzread(gz, buffer, sizeof(buffer))) > 0)
            out.insert(out.end(), buffer, buffer + n);
        gzclose(gz);
        return true;
    }

    uint64_t parseTarNumber(const unsigned char* p, size_t len)
    {
        // Standard tar stores octal ASCII, NUL/space terminated
        uint64_t value = 0; size_t i = 0;
        while (i < len && (p[i] == ' ' || p[i] == '\0')) ++i;
        if (i < len && (p[i] & 0x80))
        {   // GNU base-256 numeric extension
            value = (uint64_t)(p[i] & 0x7F);
            for (size_t j = i + 1; j < len; ++j) value = (value << 8) | p[j];
            return value;
        }
        for (; i < len && p[i] >= '0' && p[i] <= '7'; ++i)
            value = (value << 3) | (uint64_t)(p[i] - '0');
        return value;
    }

    std::string tarField(const unsigned char* p, size_t len)
    {
        size_t n = 0;
        while (n < len && p[n] != '\0') ++n;
        return std::string((const char*)p, n);
    }

    std::string paxPathValue(const unsigned char* p, size_t len)
    {
        // PAX records: "<length> path=<value>\n"
        size_t pos = 0;
        while (pos < len)
        {
            size_t lineEnd = pos;
            while (lineEnd < len && p[lineEnd] != '\n') ++lineEnd;
            std::string line((const char*)p + pos, lineEnd - pos);
            size_t sp = line.find(' ');
            if (sp != std::string::npos)
            {
                std::string kv = line.substr(sp + 1);
                if (kv.compare(0, 5, "path=") == 0) return kv.substr(5);
            }
            pos = lineEnd + 1;
        }
        return std::string();
    }

    std::string getExtensionLower(const std::string& p)
    {
        size_t dot = p.find_last_of('.');
        if (dot == std::string::npos) return std::string();
        return lower(p.substr(dot + 1));
    }
}

    std::string AssetStore::normalizePath(const std::string& p)
    {
        std::string s = p;
        std::replace(s.begin(), s.end(), '\\', '/');
        while (s.compare(0, 2, "./") == 0) s = s.substr(2);
        while (!s.empty() && s[0] == '/') s = s.substr(1);
        // collapse duplicate slashes
        std::string out;
        for (size_t i = 0; i < s.size(); ++i)
        {
            if (s[i] == '/' && !out.empty() && out.back() == '/') continue;
            out += s[i];
        }
        return out;
    }

    AssetEntry& AssetStore::entryForGuid(const std::string& guid)
    {
        std::map<std::string, AssetEntry>::iterator it = _entries.find(guid);
        if (it == _entries.end())
        {
            AssetEntry e; e.guid = guid;
            it = _entries.insert(std::make_pair(guid, e)).first;
        }
        return it->second;
    }

    void AssetStore::registerPath(const AssetEntry& entry)
    {
        if (!entry.guid.empty() && !entry.pathname.empty())
            _pathToGuid[normalizePath(entry.pathname)] = entry.guid;
    }

    bool AssetStore::parsePackageTar(const std::vector<unsigned char>& tar, std::string& error)
    {
        size_t pos = 0, size = tar.size();
        std::string longName;
        while (pos + 512 <= size)
        {
            const unsigned char* hdr = &tar[pos];
            bool zero = true;
            for (size_t i = 0; i < 512; ++i) if (hdr[i] != 0) { zero = false; break; }
            if (zero) break;

            std::string name = tarField(hdr, 100);
            std::string prefix = tarField(hdr + 345, 155);
            if (!prefix.empty()) name = prefix + "/" + name;
            uint64_t fileSize = parseTarNumber(hdr + 124, 12);
            char type = (char)hdr[156];
            size_t dataPos = pos + 512;
            if (dataPos + fileSize > size)
            {
                error = "truncated tar entry: " + name;
                return false;
            }

            if (type == 'L')
            {
                longName.assign((const char*)&tar[dataPos], (size_t)fileSize);
                while (!longName.empty() && longName.back() == '\0') longName.pop_back();
            }
            else if (type == 'x')
            {
                std::string paxName = paxPathValue(&tar[dataPos], (size_t)fileSize);
                if (!paxName.empty()) longName = paxName;
            }
            else if (type == '0' || type == '\0')
            {
                if (!longName.empty()) { name = longName; longName.clear(); }
                std::string norm = normalizePath(name);
                std::vector<std::string> parts;
                std::string part;
                for (size_t i = 0; i <= norm.size(); ++i)
                {
                    if (i == norm.size() || norm[i] == '/')
                    { if (!part.empty()) parts.push_back(part); part.clear(); }
                    else part += norm[i];
                }
                if (parts.size() >= 2)
                {
                    const std::string& guid = parts[0];
                    const std::string& kind = parts[1];
                    if (kind == "pathname")
                    {
                        std::string path((const char*)&tar[dataPos], (size_t)fileSize);
                        // Unity stores one path per file; tolerate trailing newline/NUL padding
                        // and exporters that append junk after the first line.
                        size_t cut = path.size();
                        for (size_t i = 0; i < path.size(); ++i)
                        {
                            if (path[i] == '\n' || path[i] == '\r' || path[i] == '\0')
                            { cut = i; break; }
                        }
                        path = normalizePath(trimAll(path.substr(0, cut)));
                        AssetEntry& e = entryForGuid(guid);
                        e.pathname = path;
                        registerPath(e);
                    }
                    else if (kind == "asset")
                    {
                        AssetEntry& e = entryForGuid(guid);
                        e.assetData.assign(tar.begin() + dataPos, tar.begin() + dataPos + fileSize);
                        e.hasAsset = true;
                    }
                    else if (kind == "asset.meta")
                    {
                        AssetEntry& e = entryForGuid(guid);
                        e.metaText.assign((const char*)&tar[dataPos], (size_t)fileSize);
                        e.hasMeta = true;
                    }
                }
            }
            pos = dataPos + (size_t)((fileSize + 511) / 512 * 512);
        }
        for (std::map<std::string, AssetEntry>::const_iterator it = _entries.begin();
             it != _entries.end(); ++it)
        {
            if (!it->second.pathname.empty()) registerPath(it->second);
        }
        return true;
    }

    bool AssetStore::loadPackage(const std::string& packageFile, std::string& error)
    {
        _entries.clear(); _pathToGuid.clear();
        _isPackage = true; _packagePath = packageFile;
        std::vector<unsigned char> tar; bool isGzip = false;
        if (!readGzipToMemory(packageFile, tar, isGzip))
        {
            error = "failed to read unitypackage: " + packageFile;
            return false;
        }
        if (!parsePackageTar(tar, error)) return false;
        if (_entries.empty())
        {
            error = "unitypackage contains no GUID assets: " + packageFile;
            return false;
        }
        return true;
    }

    bool AssetStore::loadProject(const std::string& assetFile, const std::string& projectRootOption,
                                 AssetEntry*& targetEntry, std::string& error)
    {
        _entries.clear(); _pathToGuid.clear();
        _isPackage = false; _packagePath.clear();
        targetEntry = NULL;

        fs::path filePath = fs::absolute(fs::path(assetFile)).lexically_normal();
        if (!fs::exists(filePath))
        {
            error = "asset file not found: " + assetFile;
            return false;
        }

        fs::path root;
        if (!projectRootOption.empty())
            root = fs::absolute(fs::path(projectRootOption)).lexically_normal();
        else
        {
            fs::path p = filePath.parent_path();
            bool found = false;
            std::vector<fs::path> parts;
            for (fs::path::iterator it = filePath.begin(); it != filePath.end(); ++it)
                parts.push_back(*it);
            size_t assetsIndex = std::string::npos;
            for (size_t i = 0; i < parts.size(); ++i)
            {
                if (parts[i] == "Assets") { assetsIndex = i; break; }
            }
            if (assetsIndex != std::string::npos)
            {
                root.clear();
                for (size_t i = 0; i < assetsIndex; ++i) root /= parts[i];
                found = true;
            }
            if (!found)
            {
                // Maybe the selected file is next to an Assets folder
                fs::path probe = p;
                while (!probe.empty())
                {
                    if (fs::exists(probe / "Assets") && fs::is_directory(probe / "Assets"))
                    { root = probe; found = true; break; }
                    fs::path parent = probe.parent_path();
                    if (parent == probe) break;
                    probe = parent;
                }
            }
            if (!found) root = p;
        }
        _projectRoot = root.generic_string();

        auto relativeGeneric = [&](const fs::path& p) -> std::string
        {
            std::error_code ec;
            fs::path rel = fs::relative(p, root, ec);
            if (ec || rel.empty()) return normalizePath(p.generic_string());
            return normalizePath(rel.generic_string());
        };

        // Scan Assets recursively for .meta files to build the GUID catalog
        fs::path assetsDir = root / "Assets";
        if (fs::exists(assetsDir) && fs::is_directory(assetsDir))
        {
            std::error_code ec;
            for (fs::recursive_directory_iterator it(assetsDir, fs::directory_options::skip_permission_denied, ec), end;
                 it != end; it.increment(ec))
            {
                if (ec) { ec.clear(); continue; }
                if (!it->is_regular_file(ec)) continue;
                std::string full = it->path().generic_string();
                if (!endsWithNoCase(full, ".meta")) continue;
                std::string assetFull = full.substr(0, full.size() - 5);
                std::error_code ec2;
                if (!fs::exists(assetFull, ec2)) continue;

                std::vector<unsigned char> bytes;
                if (!readFileBytes(full, bytes)) continue;
                std::string metaText = bytesToString(bytes);
                Meta meta = parseMeta(metaText);
                if (meta.guid.empty()) continue;

                AssetEntry& e = entryForGuid(meta.guid);
                e.pathname = relativeGeneric(fs::path(assetFull));
                e.diskPath = assetFull;
                e.hasAsset = true;
                e.metaText = metaText;
                e.hasMeta = true;
                e.metaParsed = true;
                e.meta = meta;
                registerPath(e);
            }
        }

        // Add the explicitly selected file (even when it sits outside Assets or has no .meta)
        {
            std::string full = filePath.generic_string();
            std::string metaFile = full + ".meta";
            std::string metaText;
            std::vector<unsigned char> metaBytes;
            if (fs::exists(metaFile) && readFileBytes(metaFile, metaBytes))
                metaText = bytesToString(metaBytes);
            Meta meta = parseMeta(metaText);
            std::string guid = meta.guid;
            if (guid.empty()) guid = "__local__";
            AssetEntry& e = entryForGuid(guid);
            if (e.diskPath.empty()) e.diskPath = full;
            if (e.pathname.empty()) e.pathname = relativeGeneric(filePath);
            e.hasAsset = true;
            if (!metaText.empty())
            {
                e.metaText = metaText; e.hasMeta = true;
                e.metaParsed = true; e.meta = meta;
            }
            registerPath(e);
            targetEntry = &e;
        }
        return true;
    }

    const AssetEntry* AssetStore::findByGuid(const std::string& guid) const
    {
        std::map<std::string, AssetEntry>::const_iterator it = _entries.find(guid);
        return (it == _entries.end()) ? NULL : &it->second;
    }

    const AssetEntry* AssetStore::findByPath(const std::string& path) const
    {
        std::string norm = normalizePath(path);
        std::map<std::string, std::string>::const_iterator it = _pathToGuid.find(norm);
        if (it == _pathToGuid.end()) return NULL;
        return findByGuid(it->second);
    }

    const AssetEntry* AssetStore::findBestMatch(const std::string& pathOrGuid) const
    {
        if (pathOrGuid.empty()) return NULL;
        if (const AssetEntry* e = findByGuid(pathOrGuid)) return e;
        std::string norm = normalizePath(pathOrGuid);
        if (const AssetEntry* e = findByPath(norm)) return e;
        // Suffix match: allow options like "Scenes/Main.unity" or just "Main.unity"
        std::string needle = "/" + norm;
        for (std::map<std::string, AssetEntry>::const_iterator it = _entries.begin();
             it != _entries.end(); ++it)
        {
            std::string p = "/" + normalizePath(it->second.pathname);
            if (p == needle || p.size() >= needle.size() &&
                p.compare(p.size() - needle.size(), needle.size(), needle) == 0)
                return &it->second;
        }
        return NULL;
    }

    std::vector<const AssetEntry*> AssetStore::findByExtension(const std::string& ext) const
    {
        std::vector<const AssetEntry*> out;
        std::string wanted = lower(ext);
        for (std::map<std::string, AssetEntry>::const_iterator it = _entries.begin();
             it != _entries.end(); ++it)
        {
            if (it->second.pathname.empty()) continue;
            if (getExtensionLower(it->second.pathname) == wanted) out.push_back(&it->second);
        }
        std::sort(out.begin(), out.end(), [](const AssetEntry* a, const AssetEntry* b)
        { return a->pathname < b->pathname; });
        return out;
    }

    bool AssetStore::readAssetBytes(const AssetEntry& entry, std::vector<unsigned char>& out) const
    {
        if (_isPackage)
        {
            if (!entry.hasAsset) return false;
            out = entry.assetData; return true;
        }
        if (entry.diskPath.empty()) return false;
        return readFileBytes(entry.diskPath, out);
    }

    bool AssetStore::readAssetText(const AssetEntry& entry, std::string& out) const
    {
        std::vector<unsigned char> bytes;
        if (!readAssetBytes(entry, bytes)) return false;
        out = bytesToString(bytes);
        return true;
    }

    const Meta* AssetStore::metaOf(const AssetEntry& entry) const
    {
        if (entry.metaParsed) return &entry.meta;
        entry.metaParsed = true;
        if (!entry.metaText.empty())
            entry.meta = parseMeta(entry.metaText);
        else if (!entry.diskPath.empty())
        {
            std::vector<unsigned char> bytes;
            if (readFileBytes(entry.diskPath + ".meta", bytes))
            {
                entry.metaText = bytesToString(bytes);
                entry.meta = parseMeta(entry.metaText);
            }
        }
        if (entry.meta.guid.empty()) entry.meta.guid = entry.guid;
        return &entry.meta;
    }
}
}
