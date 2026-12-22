#ifndef OSGVERSE_HARMONY_ASSET_EXTRACTOR_H
#define OSGVERSE_HARMONY_ASSET_EXTRACTOR_H

#include <napi/native_api.h>

#include <string>

/** Extracts the PBR resources (shaders, Sponza model, skybox) from the HAP's
    rawfile/ into a real directory inside the application sandbox, so that the
    normal OSG/osgVerse file readers can open them.

    OHOS rawfile entries are not guaranteed to be real files on disk, and OSG
    only uses std::ifstream/osgDB, which cannot look inside the HAP. The extract
    is performed once per app data directory and guarded by a .version marker. */
class AssetExtractor
{
public:
    /** Initialize from the JS ResourceManager passed through NAPI and the
        application's filesDir (sandbox path). Returns the absolute path of the
        extracted assets directory (filesDir + "/assets"), or an empty string on
        failure. Safe to call more than once; extraction is skipped when the
        version marker matches. */
    static std::string extract(napi_env env, napi_value jsResourceManager,
                               const std::string& filesDir);

private:
    AssetExtractor();
};

#endif
