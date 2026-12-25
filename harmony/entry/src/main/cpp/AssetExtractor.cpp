#include "AssetExtractor.h"

#include <hilog/log.h>

#include <rawfile/raw_dir.h>
#include <rawfile/raw_file.h>
#include <rawfile/raw_file_manager.h>

#include <sys/stat.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>

#undef LOG_DOMAIN
#undef LOG_TAG
#define LOG_DOMAIN 0x0A11
#define LOG_TAG "osgVerseAsset"
#define LOGI(...) ((void)OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG, __VA_ARGS__))
#define LOGW(...) ((void)OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG, __VA_ARGS__))
#define LOGE(...) ((void)OH_LOG_Print(LOG_APP, LOG_ERROR, LOG_DOMAIN, LOG_TAG, __VA_ARGS__))

namespace
{
    const char* const RAW_ASSETS_DIR = "assets";       // rawfile/assets
    const char* const EXTRACT_FOLDER = "assets";       // <filesDir>/assets
    const char* const VERSION_FILE = ".version";
    const int ASSET_VERSION = 5;                       // bump when rawfile assets change

    bool pathExists(const std::string& path)
    {
        struct stat st;
        return stat(path.c_str(), &st) == 0;
    }

    bool makeDir(const std::string& path)
    {
        if (pathExists(path)) return true;
        // mkdir -p behaviour: create parents first
        size_t slash = path.find_last_of('/');
        if (slash != std::string::npos && slash > 0)
        {
            std::string parent = path.substr(0, slash);
            if (!makeDir(parent)) return false;
        }
        return mkdir(path.c_str(), 0777) == 0 || pathExists(path);
    }

    std::string joinPath(const std::string& a, const std::string& b)
    {
        if (a.empty()) return b;
        if (b.empty()) return a;
        return a.back() == '/' ? a + b : a + "/" + b;
    }

    int readVersion(const std::string& file)
    {
        std::ifstream in(file.c_str());
        if (!in.good()) return -1;
        int v = -1;
        in >> v;
        return v;
    }

    void writeVersion(const std::string& file)
    {
        std::ofstream out(file.c_str());
        if (out.good()) out << ASSET_VERSION;
    }

    /** Copy a single rawfile to a real file in the sandbox. Uses the 64-bit
        APIs so the 19 MB IBL file and any future large assets are safe. */
    bool copyFile(NativeResourceManager* mgr, const std::string& rawPath,
                  const std::string& destPath)
    {
        RawFile64* file = OH_ResourceManager_OpenRawFile64(mgr, rawPath.c_str());
        if (!file)
        {
            LOGW("OpenRawFile64 failed: %{public}s", rawPath.c_str());
            return false;
        }

        int64_t size = OH_ResourceManager_GetRawFileSize64(file);
        if (size < 0)
        {
            OH_ResourceManager_CloseRawFile64(file);
            return false;
        }

        FILE* out = fopen(destPath.c_str(), "wb");
        if (!out)
        {
            LOGE("fopen failed: %{public}s", destPath.c_str());
            OH_ResourceManager_CloseRawFile64(file);
            return false;
        }

        OH_ResourceManager_SeekRawFile64(file, 0, 0);
        const int64_t chunk = 256 * 1024;
        std::vector<char> buffer(static_cast<size_t>(chunk));
        int64_t total = 0;
        while (total < size)
        {
            int64_t want = size - total < chunk ? size - total : chunk;
            int64_t got = OH_ResourceManager_ReadRawFile64(file, &buffer[0], want);
            if (got <= 0) break;
            if (fwrite(&buffer[0], 1, static_cast<size_t>(got), out) !=
                static_cast<size_t>(got))
            {
                fclose(out);
                OH_ResourceManager_CloseRawFile64(file);
                return false;
            }
            total += got;
        }

        fclose(out);
        OH_ResourceManager_CloseRawFile64(file);
        if (total != size)
            LOGW("short copy %{public}s: %{public}lld/%{public}lld",
                 rawPath.c_str(), (long long)total, (long long)size);
        return total == size;
    }

    /** Recursively walk rawfile/assets and mirror it under <filesDir>/assets.
        OH_ResourceManager_IsRawDir (API 12+) tells directories from files. */
    bool copyTree(NativeResourceManager* mgr, const std::string& rawDir,
                  const std::string& destDir)
    {
        RawDir* dir = OH_ResourceManager_OpenRawDir(mgr, rawDir.c_str());
        if (!dir)
        {
            LOGE("OpenRawDir failed: %{public}s", rawDir.c_str());
            return false;
        }
        if (!makeDir(destDir))
        {
            LOGE("makeDir failed: %{public}s", destDir.c_str());
            OH_ResourceManager_CloseRawDir(dir);
            return false;
        }

        int count = OH_ResourceManager_GetRawFileCount(dir);
        bool ok = true;
        for (int i = 0; i < count; ++i)
        {
            const char* namePtr = OH_ResourceManager_GetRawFileName(dir, i);
            if (!namePtr) continue;
            std::string name(namePtr);
            std::string rawPath = joinPath(rawDir, name);
            std::string destPath = joinPath(destDir, name);

            // GetRawFileName's pointer becomes invalid after the next call, so
            // decide is-dir on the copied string path, not the raw pointer.
            if (OH_ResourceManager_IsRawDir(mgr, rawPath.c_str()))
            {
                if (!copyTree(mgr, rawPath, destPath)) ok = false;
            }
            else
            {
                if (!copyFile(mgr, rawPath, destPath)) ok = false;
            }
        }

        OH_ResourceManager_CloseRawDir(dir);
        return ok;
    }
}

std::string AssetExtractor::extract(napi_env env, napi_value jsResourceManager,
                                    const std::string& filesDir)
{
    std::string targetDir = joinPath(filesDir, EXTRACT_FOLDER);
    std::string versionPath = joinPath(targetDir, VERSION_FILE);

    if (pathExists(versionPath) && readVersion(versionPath) == ASSET_VERSION)
    {
        LOGI("assets already extracted at %{public}s", targetDir.c_str());
        return targetDir;
    }

    NativeResourceManager* mgr =
        OH_ResourceManager_InitNativeResourceManager(env, jsResourceManager);
    if (!mgr)
    {
        LOGE("InitNativeResourceManager failed");
        return std::string();
    }

    LOGI("extracting rawfile assets to %{public}s (version %d)",
         targetDir.c_str(), ASSET_VERSION);
    bool ok = copyTree(mgr, RAW_ASSETS_DIR, targetDir);
    OH_ResourceManager_ReleaseNativeResourceManager(mgr);

    if (!ok)
    {
        LOGW("asset extraction reported errors; demo resources may be incomplete");
        return std::string();
    }

    makeDir(targetDir);
    writeVersion(versionPath);
    LOGI("asset extraction done");
    return targetDir;
}
