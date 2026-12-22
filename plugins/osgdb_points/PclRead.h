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
Document openRecapScan(const std::string& path, const ReadOptions& options);
Document openRecapProject(const std::string& path, const ReadOptions& options);
Document openLeicaLgs(const std::string& path, const ReadOptions& options);
Document openLeicaLgsx(const std::string& path, const ReadOptions& options);
Document openLeicaPtg(const std::string& path, const ReadOptions& options);
Document openFaro(const std::string& path, const ReadOptions& options);
Document openPinPoint(const std::string& path, const ReadOptions& options);
Document openEdgeWise(const std::string& path, const ReadOptions& options);
Document openSbf(const std::string& path, const ReadOptions& options);
Document openCcBin(const std::string& path, const ReadOptions& options);
Document openE57(const std::string& path, const ReadOptions& options);
Document openPtx(const std::string& path, const ReadOptions& options);
Document openCopc(const std::string& path, const ReadOptions& options);
}

#endif
