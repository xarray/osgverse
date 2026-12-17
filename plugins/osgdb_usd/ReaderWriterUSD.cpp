#include <osg/io_utils>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/MatrixTransform>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/Options>
#include <osgDB/Registry>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>

#include "USDLoader.h"
#include "USDWriter.h"

class ReaderWriterUSD : public osgDB::ReaderWriter
{
public:
    ReaderWriterUSD()
    {
        supportsExtension("verse_usd", "osgVerse pseudo-loader");
        supportsExtension("usd", "Universal Scene Description (auto-detected)");
        supportsExtension("usda", "Universal Scene Description ASCII");
        supportsExtension("usdc", "Universal Scene Description binary crate");
        supportsExtension("usdz", "Universal Scene Description package");
        supportsOption("UpAxis", "Override source up axis: 0 = Y-up (converted to OSG Z-up), "
                       "1 = Z-up. Default: stage upAxis metadata.");
        supportsOption("ApplyMetersPerUnit", "Apply stage metersPerUnit as root scale "
                       "(default 1; set 0 to disable).");
        supportsOption("Time", "Time code used to evaluate xformOps (default: default value)");
        supportsOption("Mode", "Write format for .usd: 'ascii' (default) or 'binary'");
    }

    virtual const char* className() const override
    { return "[osgVerse] USD scene reader / writer (nanousd)"; }

    virtual ReadResult readObject(const std::string& path,
                                  const osgDB::Options* options) const override
    { return readNode(path, options); }

    virtual ReadResult readNode(const std::string& path, const osgDB::Options* options) const override
    {
        std::string ext; std::string fileName = getRealFileName(path, ext);
        if (fileName.empty()) return ReadResult::FILE_NOT_HANDLED;

        osg::ref_ptr<osg::Node> node = osgVerse::loadUSD(fileName, options);
        if (!node.valid()) return ReadResult::ERROR_IN_READING_FILE;
        return node.get();
    }

    virtual ReadResult readNode(std::istream& fin, const osgDB::Options* options) const override
    {
        // nanousd opens stages by path (also supporting file composition / USDZ packages).
        return ReadResult::FILE_NOT_HANDLED;
    }

    virtual WriteResult writeNode(const osg::Node& node, const std::string& path,
                                  const osgDB::Options* options) const override
    {
        std::string ext; std::string fileName = getRealFileName(path, ext);
        if (fileName.empty()) return WriteResult::FILE_NOT_HANDLED;
        bool ok = osgVerse::saveUSD(node, fileName, options);
        return ok ? WriteResult::FILE_SAVED : WriteResult::ERROR_IN_WRITING_FILE;
    }

    virtual WriteResult writeNode(const osg::Node& node, std::ostream& fout,
                                  const osgDB::Options* options) const override
    {
        std::string fileName = "output.usda", ext;
        if (options)
        {
            std::string name = options->getPluginStringData("simple_name");
            std::string filename = options->getPluginStringData("filename");
            if (filename.empty()) filename = name;
            ext = osgDB::getLowerCaseFileExtension(filename);
            if (ext.empty()) ext = osgDB::getLowerCaseFileExtension(
                options->getPluginStringData("extension"));
            if (!name.empty()) fileName = name + (ext.empty() ? "" : ("." + ext));
        }
        if (ext == "usdc" || ext == "usdz") return WriteResult::NOT_IMPLEMENTED;

        bool ok = osgVerse::saveUSD(fout, node, fileName, options);
        return ok ? WriteResult::FILE_SAVED : WriteResult::ERROR_IN_WRITING_FILE;
    }

protected:
    std::string getRealFileName(const std::string& path, std::string& ext) const
    {
        std::string fileName(path); ext = osgDB::getLowerCaseFileExtension(path);
        if (!acceptsExtension(ext)) return "";

        if (ext == "verse_usd")
        {
            fileName = osgDB::getNameLessExtension(path);
            ext = osgDB::getLowerCaseFileExtension(fileName);
            if (!acceptsExtension(ext)) return "";
        }
        return fileName;
    }
};

REGISTER_OSGPLUGIN(verse_usd, ReaderWriterUSD)
