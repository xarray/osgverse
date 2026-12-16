#ifndef OSGVERSE_VALDRADA_CTL1_READER_H
#define OSGVERSE_VALDRADA_CTL1_READER_H

#include <osgDB/ReaderWriter>
#include <istream>

namespace osgVerseCtl1
{
    /** In-process osgDB reader for the valdrada CTL1 city tile format. The format is only used
        by the Valdrada viewer, so the reader is registered there (see valdrada_main.cpp) instead
        of shipping a general-purpose plugin. It accepts "*.ctl1" and "*.bin" files as well as the
        ".verse_ctl1" pseudo-extension that the pager stubs append to the real tile file name. */
    class ReaderWriterCtl1 : public osgDB::ReaderWriter
    {
    public:
        ReaderWriterCtl1();
        virtual const char* className() const { return "[osgVerse] valdrada CTL1 city tile reader"; }
        virtual ReadResult readNode(const std::string& path, const Options* options) const;
        virtual ReadResult readNode(std::istream& fin, const Options* options) const;
    };
}

#endif
