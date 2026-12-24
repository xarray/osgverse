#ifndef MANA_MODELING_GEOREFERENCE_HPP
#define MANA_MODELING_GEOREFERENCE_HPP

#include <osg/Vec2d>
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>

namespace osgVerse
{
    /** 2D affine georeferencing transform in GDAL's GeoTransform order:
          x = x0 + column * dxCol + row * dxRow
          y = y0 + column * dyCol + row * dyRow
        where (0, 0) is the outer corner of the top-left cell, column runs from the
        left edge and row from the TOP edge. Serialized as "x0,dxCol,dxRow,y0,dyCol,dyRow". */
    struct GeoTransform
    {
        double x0, dxCol, dxRow, y0, dyCol, dyRow;

        GeoTransform(double X0 = 0.0, double dXC = 1.0, double dXR = 0.0,
                     double Y0 = 0.0, double dYC = 0.0, double dYR = 1.0)
        : x0(X0), dxCol(dXC), dxRow(dXR), y0(Y0), dyCol(dYC), dyRow(dYR) {}

        double& operator[](int index)
        {
            switch (index)
            {
            case 0: return x0;
            case 1: return dxCol;
            case 2: return dxRow;
            case 3: return y0;
            case 4: return dyCol;
            default: return dyRow;
            }
        }

        double operator[](int index) const
        {
            switch (index)
            {
            case 0: return x0;
            case 1: return dxCol;
            case 2: return dxRow;
            case 3: return y0;
            case 4: return dyCol;
            default: return dyRow;
            }
        }

        void toArray(double values[6]) const
        { values[0] = x0; values[1] = dxCol; values[2] = dxRow;
          values[3] = y0; values[4] = dyCol; values[5] = dyRow; }

        void fromArray(const double values[6])
        { x0 = values[0]; dxCol = values[1]; dxRow = values[2];
          y0 = values[3]; dyCol = values[4]; dyRow = values[5]; }

        bool isInvertible() const
        {
            double det = dxCol * dyRow - dxRow * dyCol;
            return std::isfinite(det) && std::fabs(det) > 1e-30;
        }

        osg::Vec2d pixelToWorld(double column, double row) const
        { return osg::Vec2d(x0 + column * dxCol + row * dxRow,
                            y0 + column * dyCol + row * dyRow); }

        bool worldToPixel(double x, double y, double& column, double& row) const
        {
            double det = dxCol * dyRow - dxRow * dyCol;
            if (!std::isfinite(det) || std::fabs(det) < 1e-30) return false;
            double dx = x - x0, dy = y - y0;
            column = (dx * dyRow - dy * dxRow) / det;
            row = (dy * dxCol - dx * dyCol) / det;
            return true;
        }

        /** Axis-aligned extent of the raster corners, also correct for rotated transforms */
        bool getExtent(double width, double height, double& minX, double& minY,
                       double& maxX, double& maxY) const
        {
            if (!isInvertible()) return false;
            osg::Vec2d c0 = pixelToWorld(0.0, 0.0), c1 = pixelToWorld(width, 0.0);
            osg::Vec2d c2 = pixelToWorld(0.0, height), c3 = pixelToWorld(width, height);
            minX = std::min(std::min(c0.x(), c1.x()), std::min(c2.x(), c3.x()));
            maxX = std::max(std::max(c0.x(), c1.x()), std::max(c2.x(), c3.x()));
            minY = std::min(std::min(c0.y(), c1.y()), std::min(c2.y(), c3.y()));
            maxY = std::max(std::max(c0.y(), c1.y()), std::max(c2.y(), c3.y()));
            return true;
        }

        std::string toString() const
        {
            std::string text;
            for (int i = 0; i < 6; ++i)
            {
                if (i > 0) text += ",";
                text += formatNumber((*this)[i]);
            }
            return text;
        }

        bool fromString(const std::string& text)
        {
            std::string normalized(text);
            std::replace(normalized.begin(), normalized.end(), ',', ' ');
            std::istringstream iss(normalized); iss.imbue(std::locale::classic());
            double values[6];
            for (int i = 0; i < 6; ++i)
            {
                if (!(iss >> values[i])) return false;
                if (!std::isfinite(values[i])) return false;
            }
            fromArray(values);
            return true;
        }

    protected:
        static std::string formatNumber(double value)
        {
            if (value == 0.0) return "0";  // avoid "-0"
            std::ostringstream oss; oss.imbue(std::locale::classic());
            oss.precision(17); oss << value;
            return oss.str();
        }
    };

    /** Extract the EPSG code from a CRS text such as "EPSG:4326" or a WKT; 0 when none is found */
    extern int parseEPSGCode(const std::string& text);

    /** Detect a canonical CRS string (EPSG:xxxx) from WKT: WGS84/CGCS2000, Web Mercator,
        UTM (EPSG:326xx/327xx); returns an empty string when the CRS is not recognized */
    extern std::string detectCRSFromWKT(const std::string& wkt);
}

#endif
