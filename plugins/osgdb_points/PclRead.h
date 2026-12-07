#ifndef VERSE_PLUGIN_POINTS_READ_H
#define VERSE_PLUGIN_POINTS_READ_H

#include "PclTypes.h"

namespace pclio
{
FileKind detectKind(const std::string& path);
FileKind detectKind(std::istream& stream, const std::string& extension);
Document open(const std::string& path, const ReadOptions& options = ReadOptions());

Document openLas(const std::string& path, const ReadOptions& options);
Document openLaz(const std::string& path, const ReadOptions& options);
Document openXyz(const std::string& path, const ReadOptions& options);
Document openPts(const std::string& path, const ReadOptions& options);
Document openPly(const std::string& path, const ReadOptions& options);
Document openPcd(const std::string& path, const ReadOptions& options);
}

#endif
