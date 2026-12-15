#ifndef VALDRADA_DATA_H
#define VALDRADA_DATA_H

#include <osg/Notify>
#include <string>

/** Print the canonical Valdrada source/data download instructions once when a
    runtime asset is missing. Does not attempt network access. */
inline void printValdradaDataHint(const std::string& missing)
{
    OSG_WARN << "[Valdrada] missing data: " << missing << std::endl
             << "[Valdrada] source code: https://github.com/mkturkcan/valdrada" << std::endl
             << "[Valdrada] compiled city / models / textures: "
                "https://huggingface.co/datasets/mehmetkeremturkcan/valdrada" << std::endl
             << "[Valdrada] download (from the Valdrada source tree):" << std::endl
             << "  hf download mehmetkeremturkcan/valdrada --repo-type dataset --revision v0.7.1"
                " --include \"Content/tiles/*\" --include \"Content/models/*\""
                " --include \"Content/textures/*\" --local-dir .cache/hf" << std::endl
             << "  mv .cache/hf/Content/tiles .cache/hf/Content/models"
                " .cache/hf/Content/textures client/public/" << std::endl
             << "  PowerShell: Move-Item .cache\\hf\\Content\\tiles,.cache\\hf\\Content\\models,"
                ".cache\\hf\\Content\\textures client\\public\\" << std::endl
             << "[Valdrada] Windows binary releases (server + tiles): "
                "https://github.com/mkturkcan/valdrada/releases" << std::endl
             << "[Valdrada] default runtime asset root: <exe_dir>/../valdrada "
                "(tiles/, data/, models/, src/city/); first launch can fetch it with "
                "download_valdrada_assets.py" << std::endl;
}

#endif
