#include "ReaderWriterCtl1.h"
#include "Ctl1Tile.h"
#include <osg/Notify>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <fstream>

namespace osgVerseCtl1
{
    ReaderWriterCtl1::ReaderWriterCtl1()
    {
        supportsExtension("ctl1", "valdrada CTL1 city tile format");
        supportsExtension("verse_ctl1", "osgVerse pseudo-loader for CTL1 city tiles");
    }

    osgDB::ReaderWriter::ReadResult ReaderWriterCtl1::readNode(const std::string& path, const Options* options) const
    {
        std::string fileName = path;
        std::string ext = osgDB::getLowerCaseFileExtension(path);
        if (ext == "verse_ctl1")
        {
            fileName = osgDB::getNameLessExtension(path);
            ext = osgDB::getLowerCaseFileExtension(fileName);
        }
        if (ext != "ctl1" && ext != "bin") return ReadResult::FILE_NOT_HANDLED;

        std::ifstream in(fileName.c_str(), std::ios::in | std::ios::binary);
        if (!in) return ReadResult::FILE_NOT_FOUND;
        return readNode(in, options);
    }

    osgDB::ReaderWriter::ReadResult ReaderWriterCtl1::readNode(std::istream& fin, const Options*) const
    {
        Tile tile;
        if (!load(fin, tile)) return ReadResult::ERROR_IN_READING_FILE;
        size_t meta = 0;
        if (tile.isMacro)
        {
            tile.data<short>("pos", meta);
            OSG_INFO << "[ReaderWriterCtl1] CTL1 macro tile far_" << tile.mx << "_" << tile.mz
                     << " origin=(" << tile.origin[0] << ", " << tile.origin[1] << ")"
                     << " scale=" << tile.scale << " sections=" << tile.sections.size()
                     << " farVerts=" << (meta / 3) << std::endl;
        }
        else
        {
            tile.data<unsigned char>("bldg", meta);
            OSG_INFO << "[ReaderWriterCtl1] CTL1 tile t_" << tile.tx << "_" << tile.tz
                     << " origin=(" << tile.origin[0] << ", " << tile.origin[1] << ")"
                     << " res=" << tile.res << " sections=" << tile.sections.size()
                     << " buildings=" << (meta / 44) << std::endl;
        }
        return buildGeode(tile);
    }
}
