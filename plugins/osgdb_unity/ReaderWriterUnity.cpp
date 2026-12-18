#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/Registry>

#include "UnitySceneLoader.h"

class ReaderWriterUnity : public osgDB::ReaderWriter
{
public:
    ReaderWriterUnity()
    {
        supportsExtension("verse_unity", "osgVerse Unity package/scene pseudo-loader");
        supportsExtension("unitypackage", "Unity package archive");
        supportsExtension("unity", "Unity scene YAML file");
        supportsExtension("prefab", "Unity prefab YAML file");
        supportsOption("UnityScene", "Scene path/GUID inside the package or project");
        supportsOption("UnityPrefab", "Prefab path/GUID inside the package or project");
        supportsOption("UnityAsset", "Asset path/GUID to load (scene, prefab or material)");
        supportsOption("Asset", "Alias of UnityAsset");
        supportsOption("UnityRoot", "Unity project root folder containing Assets/");
        supportsOption("ProjectRoot", "Alias of UnityRoot");
        supportsOption("Debug", "Print Unity loader diagnostics (0/1)");
    }

    virtual const char* className() const
    { return "[osgVerse] Unity package/scene reader"; }

    virtual ReadResult readNode(const std::string& path, const Options* options) const
    {
        std::string ext = osgDB::getLowerCaseFileExtension(path);
        if (!acceptsExtension(ext)) return ReadResult::FILE_NOT_HANDLED;

        std::string fileName = path;
        if (ext == "verse_unity")
        {
            fileName = osgDB::getNameLessExtension(path);
            ext = osgDB::getLowerCaseFileExtension(fileName);
        }
        if (ext != "unitypackage" && ext != "unity" && ext != "prefab")
            return ReadResult::FILE_NOT_HANDLED;

        osgVerse::Unity::LoadOptions loadOptions;
        if (options)
        {
            loadOptions.asset = options->getPluginStringData("UnityScene");
            if (loadOptions.asset.empty()) loadOptions.asset = options->getPluginStringData("UnityPrefab");
            if (loadOptions.asset.empty()) loadOptions.asset = options->getPluginStringData("UnityAsset");
            if (loadOptions.asset.empty()) loadOptions.asset = options->getPluginStringData("Asset");
            loadOptions.projectRoot = options->getPluginStringData("UnityRoot");
            if (loadOptions.projectRoot.empty()) loadOptions.projectRoot = options->getPluginStringData("ProjectRoot");
            std::string debug = options->getPluginStringData("Debug");
            loadOptions.debug = (debug == "1" || debug == "true" || debug == "on");
        }

        std::string error;
        osg::ref_ptr<osg::Node> node = osgVerse::Unity::loadUnityFile(fileName, loadOptions, error);
        if (!node.valid())
        {
            OSG_WARN << "[ReaderWriterUnity] " << (error.empty() ? "failed to load" : error)
                     << " (" << fileName << ")" << std::endl;
            if (!error.empty()) return ReadResult(error);
        }
        return node.get();
    }
};

REGISTER_OSGPLUGIN(verse_unity, ReaderWriterUnity)
