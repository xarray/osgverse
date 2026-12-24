#ifndef VERSE_OSGDB_RASTER_DATA_H
#define VERSE_OSGDB_RASTER_DATA_H

#include <readerwriter/GeoRaster.h>
#include <string>
#include <vector>

// Common in-memory representation of the elevation / imagery formats handled by osgdb_raster
// (SRTM .hgt, ESRI .hdr BIL/BIP/BSQ/.flt, Esri ASCII grid .asc, XYZ grids).
// The parsers follow the GDAL conventions implemented by RasterNet.Core (Apache-2.0).
namespace verse_raster
{
    enum SampleType
    {
        SAMPLE_UINT8 = 0, SAMPLE_INT8, SAMPLE_UINT16, SAMPLE_INT16,
        SAMPLE_UINT32, SAMPLE_INT32, SAMPLE_FLOAT32, SAMPLE_FLOAT64
    };

    int sampleSizeOf(SampleType type);

    struct RasterData
    {
        int width, height, bands;
        SampleType type;
        std::vector<unsigned char> pixels;   // interleaved samples per pixel, rows from TOP to BOTTOM
        std::vector<unsigned char> palette;  // optional RGBA palette (4 bytes per entry)
        osgVerse::GeoRasterInfo geo;

        RasterData() : width(0), height(0), bands(0), type(SAMPLE_UINT8) {}

        /** Value of one sample as double; row runs from the top edge like GeoTransform */
        double readSample(int col, int row, int band = 0) const;
    };

    /** Load a raster file. 'extension' is the real (inner) extension, e.g. "hgt" or "bil" */
    bool loadRasterFile(const std::string& path, const std::string& extension,
                        RasterData& data, std::string& error);
}

#endif
