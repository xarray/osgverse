#ifndef MANA_READERWRITER_GEORASTER_HPP
#define MANA_READERWRITER_GEORASTER_HPP

#include <osg/Object>
#include <osg/Vec2d>
#include <modeling/GeoReference.h>
#include <string>
#include "Export.h"

namespace osgDB { class Options; }

namespace osgVerse
{
    /** Georeferencing of a raster image (GeoTIFF, ESRI .hdr, SRTM .hgt, ASCII grid, XYZ...).
        The pure affine math lives in modeling/GeoReference.h (GeoTransform, next to the
        Coordinate projection functions); the raster metadata and file conventions stay here.
        applyGeoRasterInfo() writes these user values to the osg::Image / osg::Object:
          GeoTransform    - GDAL order "x0,dxCol,dxRow,y0,dyCol,dyRow":
                            x = x0 + col * dxCol + row * dxRow
                            y = y0 + col * dyCol + row * dyRow
                            col runs from the left edge, row from the TOP edge (GDAL / GeoTIFF
                            convention). Consumer code must convert an osg::Image row t (stored
                            bottom-up, OSG BOTTOM_LEFT origin) with rowFromTop = height - 1 - t.
          GeoExtent       - "minX,minY,maxX,maxY" of the four raster corners
          GeoPixelIsPoint - "0" or "1"; the transform origin is always the cell corner
                            (a PixelIsPoint origin is shifted by half a cell like GDAL)
          CRS             - canonical "EPSG:xxxx", or a citation / .prj WKT when unknown
          NoData          - numeric NoData value of the data (when available) */
    struct OSGVERSE_RW_EXPORT GeoRasterInfo
    {
        bool valid;          // a usable affine transform was found
        GeoTransform transform;
        bool pixelIsPoint;
        bool hasNoData;
        double noData;
        std::string crs;

        GeoRasterInfo();

        /** Map (col, row) with row measured from the top edge to world coordinates */
        osg::Vec2d pixelToWorld(double col, double row) const
        { return transform.pixelToWorld(col, row); }
        bool worldToPixel(double x, double y, double& col, double& row) const
        { return transform.worldToPixel(x, y, col, row); }
        bool getExtent(double width, double height, double& minX, double& minY,
                       double& maxX, double& maxY) const
        { return transform.getExtent(width, height, minX, minY, maxX, maxY); }
    };

    /** Write the georeferencing user values to obj (they are skipped when !info.valid) */
    OSGVERSE_RW_EXPORT void applyGeoRasterInfo(const GeoRasterInfo& info, osg::Object& obj,
                                               double width = 0.0, double height = 0.0);

    /** Read back the georeferencing user values written by applyGeoRasterInfo() */
    OSGVERSE_RW_EXPORT bool readGeoRasterInfo(const osg::Object& obj, GeoRasterInfo& info);

    /** Resolve the raster being read from "STREAM_FILENAME" + database path list
        (the osgdb_image / osgdb_terrain convention); empty when there is no file name */
    OSGVERSE_RW_EXPORT std::string getRasterSourcePath(const osgDB::Options* options);

    /** Case-insensitive lookup of a sibling file: "area" + "." + extension next to
        rasterPath (e.g. findSiblingFile("/data/area.bil", "hdr") -> "/data/area.hdr") */
    OSGVERSE_RW_EXPORT std::string findSiblingFile(const std::string& rasterPath,
                                                   const std::string& extension);

    /** Locate the ESRI world file next to a raster (.tfw/.tifw/.wld, derived from the
        raster extension as first+last character+"w"); empty when none exists */
    OSGVERSE_RW_EXPORT std::string findWorldFile(const std::string& rasterPath);

    /** Read an ESRI world file. C/F address the center of the top-left cell, so the
        result is shifted by half a cell to the cell corner like GDAL does */
    OSGVERSE_RW_EXPORT bool readWorldFile(const std::string& worldFilePath,
                                          GeoTransform& transform);

    /** Read the sibling .prj of a raster: the canonical EPSG code when the WKT can be
        recognized, otherwise the trimmed WKT text itself; empty when there is no .prj */
    OSGVERSE_RW_EXPORT std::string readPrjFile(const std::string& rasterPath);
}

#endif
