#ifndef VERSE_PLUGIN_POINTS_EXPORT_H
#define VERSE_PLUGIN_POINTS_EXPORT_H

#include "PclTypes.h"

namespace pclio
{
struct ExportOptions
{
    int version;
    int pointFormat;
    double scale;
    Vec3 offset;
    bool hasOffset;
    bool writeCoordinateSystem;
    bool pcdDoublePrecision, pcdIncludeAlpha, ptsSignedIntensity, e57ByteIntensity;
    std::string plyFormat, pcdFormat, wkt;
    ReadOptions readOptions;
    ExportOptions() : version(2), pointFormat(2), scale(0.001), hasOffset(false),
                      writeCoordinateSystem(false), pcdDoublePrecision(false),
                      pcdIncludeAlpha(false), ptsSignedIntensity(false),
                      e57ByteIntensity(false), plyFormat("binary_little_endian"),
                      pcdFormat("binary") {}
};

size_t exportLas(const Document& document, const std::string& path, bool compress,
                 const ExportOptions& options, size_t& skippedPoints);
size_t exportXyz(const Document& document, const std::string& path,
                 const ReadOptions& options, size_t& skippedPoints);
size_t exportPts(const Document& document, const std::string& path,
                 const ExportOptions& options, size_t& skippedPoints);
size_t exportJson(const Document& document, const std::string& path, long long maxSamplePoints,
                  const ReadOptions& options, size_t& skippedPoints);
size_t exportPly(const Document& document, const std::string& path,
                 const ExportOptions& options, size_t& skippedPoints);
size_t exportPcd(const Document& document, const std::string& path,
                 const ExportOptions& options, size_t& skippedPoints);
size_t exportEdgeWise(const Document& document, const std::string& path,
                      const ExportOptions& options, size_t& skippedPoints);
size_t exportSbf(const Document& document, const std::string& path,
                 const ExportOptions& options, size_t& skippedPoints);
size_t exportPinPoint(const Document& document, const std::string& path,
                      const ExportOptions& options, size_t& skippedPoints);
size_t exportE57(const Document& document, const std::string& path,
                 const ExportOptions& options, size_t& skippedPoints);
}

#endif
