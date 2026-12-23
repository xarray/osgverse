#ifndef OSGDV_3DTILES_METADATA_XML_H
#define OSGDV_3DTILES_METADATA_XML_H

#include <osg/Math>
#include <osg/Matrixd>
#include <osg/Vec3d>
#include <modeling/Math.h>
#include "3rdparty/rapidxml/rapidxml.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

namespace osgVerse
{
namespace TilesMetadata
{
    struct Metadata
    {
        std::string srs;
        std::string originText;
        osg::Vec3d origin;
        bool hasSRS;
        bool hasOrigin;

        Metadata() : origin(0.0, 0.0, 0.0), hasSRS(false), hasOrigin(false) {}
    };

    struct CoordinateResult
    {
        bool ok;
        osg::Vec3d lla;            // WGS84 geodetic: latitude/longitude in radians, altitude in metres
        osg::Matrixd localToECEF;  // Local ENU (X east, Y north, Z up) to Earth ECEF
        std::string message;

        CoordinateResult() : ok(false), lla(0.0, 0.0, 0.0) {}
    };

    inline std::string trim(const std::string& s)
    {
        size_t begin = 0, end = s.size();
        while (begin < end && std::isspace((unsigned char)s[begin])) ++begin;
        while (end > begin && std::isspace((unsigned char)s[end - 1])) --end;
        return s.substr(begin, end - begin);
    }

    inline bool parseOrigin(const std::string& text, osg::Vec3d& origin)
    {
        std::string input = text;
        for (size_t i = 0; i < input.size(); ++i)
            if (input[i] == ',') input[i] = ' ';
        std::istringstream iss(input);
        double values[3] = { 0.0, 0.0, 0.0 };
        if (!(iss >> values[0] >> values[1] >> values[2])) return false;
        std::string extra;
        if (iss >> extra) return false;
        if (!std::isfinite(values[0]) || !std::isfinite(values[1]) || !std::isfinite(values[2]))
            return false;
        origin.set(values[0], values[1], values[2]);
        return true;
    }

    /** Parse the parts of a ContextCapture metadata.xml that describe the spatial reference. */
    inline bool parseMetadata(const std::string& xmlText, Metadata& metadata)
    {
        metadata = Metadata();
        std::string text = xmlText;
        if (text.size() >= 3 && (unsigned char)text[0] == 0xEF &&
            (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF)
            text.erase(0, 3);  // strip UTF-8 BOM, rapidxml does not skip it
        if (text.empty()) return false;

        std::vector<char> buffer(text.begin(), text.end());
        buffer.push_back('\0');
        try
        {
            rapidxml::xml_document<> doc;
            doc.parse<rapidxml::parse_default>(&buffer[0]);
            rapidxml::xml_node<>* root = NULL;
            for (rapidxml::xml_node<>* n = doc.first_node(); n != NULL; n = n->next_sibling())
            {
                if (n->type() == rapidxml::node_element && std::string(n->name()) == "ModelMetadata")
                { root = n; break; }
            }
            if (root == NULL) return false;

            for (rapidxml::xml_node<>* n = root->first_node(); n != NULL; n = n->next_sibling())
            {
                if (n->type() != rapidxml::node_element) continue;
                std::string name(n->name());
                std::string value = trim(std::string(n->value(), n->value_size()));
                if (name == "SRS")
                {
                    metadata.srs = value;
                    metadata.hasSRS = !value.empty();
                }
                else if (name == "SRSOrigin")
                {
                    metadata.originText = value;
                    metadata.hasOrigin = parseOrigin(value, metadata.origin);
                }
            }
            return true;
        }
        catch (...)
        {
            return false;
        }
    }

    inline int parseEpsgCode(const std::string& srs)
    {
        std::string upper = trim(srs);
        for (size_t i = 0; i < upper.size(); ++i)
            upper[i] = (char)std::toupper((unsigned char)upper[i]);

        if (upper == "CRS:84" || upper == "CRS84" || upper == "OGC:CRS84") return 4326;
        size_t pos = upper.find("EPSG:");
        if (pos == std::string::npos) return -1;
        pos += 5;
        while (pos < upper.size() && !std::isdigit((unsigned char)upper[pos])) ++pos;
        if (pos >= upper.size()) return -1;
        int code = 0;
        while (pos < upper.size() && std::isdigit((unsigned char)upper[pos]))
        {
            code = code * 10 + (upper[pos] - '0');
            if (code > 10000000) return -1;
            ++pos;
        }
        return code;
    }

    inline Coordinate::WGS84 cgcs2000Ellipsoid()
    {
        // CGCS2000: a = 6378137 m, 1/f = 298.257222101
        const double a = 6378137.0, invF = 298.257222101;
        return Coordinate::WGS84(a, a * (1.0 - 1.0 / invF));
    }

    inline void geographicLongitudeLatitude(const osg::Vec3d& origin, double& lonDeg, double& latDeg)
    {
        // Most GIS tools write (longitude, latitude, height). If only one value can be a
        // latitude, use the other as longitude; inside China also disambiguate small values.
        const double x = origin.x(), y = origin.y();
        bool swap = false;
        if (std::fabs(x) <= 90.0 && std::fabs(y) > 90.0) swap = true;
        else if (std::fabs(x) <= 90.0 && std::fabs(y) <= 90.0)
        {
            bool xLooksLon = (x >= 73.0 && x <= 136.0 && y >= 3.0 && y <= 54.0);
            bool yLooksLon = (y >= 73.0 && y <= 136.0 && x >= 3.0 && x <= 54.0);
            if (yLooksLon && !xLooksLon) swap = true;
        }
        lonDeg = swap ? y : x;
        latDeg = swap ? x : y;
    }

    /** Parse an ENU:<latitude>,<longitude> SRS anchor (e.g. "ENU:48.21221,124.61605"). */
    inline bool parseEnuSRS(const std::string& srs, double& latDeg, double& lonDeg)
    {
        std::string text = trim(srs);
        std::string upper = text;
        for (size_t i = 0; i < upper.size(); ++i)
            upper[i] = (char)std::toupper((unsigned char)upper[i]);
        if (upper.compare(0, 4, "ENU:") != 0) return false;

        std::string values = text.substr(text.find(':') + 1);
        for (size_t i = 0; i < values.size(); ++i)
            if (values[i] == ',') values[i] = ' ';
        std::istringstream iss(values);
        double v[3] = { 0.0, 0.0, 0.0 };
        if (!(iss >> v[0] >> v[1])) return false;
        iss >> v[2];  // optional altitude, ignored for the anchor
        std::string extra;
        if (iss >> extra) return false;
        if (!std::isfinite(v[0]) || !std::isfinite(v[1]) ||
            std::fabs(v[0]) > 90.0 || std::fabs(v[1]) > 180.0) return false;
        latDeg = v[0]; lonDeg = v[1];
        return true;
    }

    /** Resolve metadata <SRS> and <SRSOrigin> into a local-ENU to ECEF transform.
        Returns ok=false with "Not implemented..." for unsupported coordinate systems. */
    inline bool convertOrigin(const std::string& srs, const osg::Vec3d& origin,
                              CoordinateResult& result)
    {
        result = CoordinateResult();
        const int code = parseEpsgCode(srs);

        // Local ENU anchor (ContextCapture writes "ENU:lat,lon"): SRSOrigin holds the
        // model origin's east/north/up offset from that anchor.
        std::string srsTrimmed = trim(srs);
        std::string srsUpper = srsTrimmed;
        for (size_t i = 0; i < srsUpper.size(); ++i)
            srsUpper[i] = (char)std::toupper((unsigned char)srsUpper[i]);
        if (srsUpper.compare(0, 4, "ENU:") == 0)
        {
            double latDeg = 0.0, lonDeg = 0.0;
            if (!parseEnuSRS(srsTrimmed, latDeg, lonDeg))
            {
                result.message = "Invalid ENU coordinate system: " + srs;
                return false;
            }
            result.lla.set(osg::inDegrees(latDeg), osg::inDegrees(lonDeg), origin.z());
            result.localToECEF = Coordinate::convertLLAtoENU(result.lla, Coordinate::WGS84());
            if (origin.x() != 0.0 || origin.y() != 0.0)
                result.localToECEF.preMultTranslate(osg::Vec3d(origin.x(), origin.y(), 0.0));
            result.ok = true;
            return true;
        }

        if (code < 0)
        {
            result.message = "Not implemented coordinate system: " + srs;
            return false;
        }

        const Coordinate::WGS84 wgs84;
        const Coordinate::WGS84 cgcs2000 = cgcs2000Ellipsoid();
        bool useCGCS2000Ellipsoid = false, isTransverseMercator = false;
        osg::Vec3d lla(0.0, 0.0, 0.0);

        if (code == 4326 || code == 4490)
        {
            double lonDeg = 0.0, latDeg = 0.0;
            geographicLongitudeLatitude(origin, lonDeg, latDeg);
            if (code == 4490) useCGCS2000Ellipsoid = true;
            lla.set(osg::inDegrees(latDeg), osg::inDegrees(lonDeg), origin.z());
        }
        else if (code == 3857)
        {
            // EPSG:3857 projected coordinates are (easting, northing, height) in metres.
            // Coordinate expects Web Mercator input as (northing, easting, height).
            lla = Coordinate::convertWebMercatorToLLA(
                osg::Vec3d(origin.y(), origin.x(), origin.z()), wgs84);
        }
        else if ((code >= 32601 && code <= 32660) || (code >= 32701 && code <= 32760))
        {
            isTransverseMercator = true;
            try
            {
                Coordinate::UTM utm(code);
                lla = Coordinate::convertUTMtoLLA(origin, utm, wgs84);
            }
            catch (const std::exception&)
            {
                result.message = "Not implemented coordinate system: " + srs;
                return false;
            }
        }
        else if ((code >= 4491 && code <= 4554))
        {
            isTransverseMercator = true;
            double lon0Deg = 0.0, falseEasting = 500000.0, falseNorthing = 0.0;
            if (code >= 4491 && code <= 4501)  // CGCS2000 / Gauss-Kruger zone 13..23
            {
                int zone = code - 4491 + 13;
                lon0Deg = zone * 6.0 - 3.0;
                falseEasting = zone * 1000000.0 + 500000.0;
            }
            else if (code >= 4502 && code <= 4512)  // CGCS2000 / Gauss-Kruger CM 75E..135E
                lon0Deg = 75.0 + (code - 4502) * 6.0;
            else if (code >= 4513 && code <= 4533)  // CGCS2000 / 3-degree Gauss-Kruger zone 25..45
            {
                int zone = code - 4513 + 25;
                lon0Deg = zone * 3.0;
                falseEasting = zone * 1000000.0 + 500000.0;
            }
            else  // CGCS2000 / 3-degree Gauss-Kruger CM 75E..135E (4534..4554)
                lon0Deg = 75.0 + (code - 4534) * 3.0;

            useCGCS2000Ellipsoid = true;
            Coordinate::UTM tm(osg::inDegrees(lon0Deg), 1.0, true,
                               falseEasting, falseNorthing, cgcs2000);
            lla = Coordinate::convertUTMtoLLA(origin, tm, cgcs2000);
        }
        else
        {
            result.message = "Not implemented coordinate system: " + srs;
            return false;
        }

        bool invalidTM = isTransverseMercator && lla[0] == 0.0 && lla[1] == 0.0 && lla[2] == 0.0;
        if (!std::isfinite(lla[0]) || !std::isfinite(lla[1]) || !std::isfinite(lla[2]) ||
            std::fabs(lla[0]) > osg::PI_2 + 1e-6 || std::fabs(lla[1]) > osg::PI + 1e-6 || invalidTM)
        {
            result.message = "Invalid SRSOrigin for coordinate system: " + srs;
            return false;
        }

        result.lla = lla;
        result.localToECEF = Coordinate::convertLLAtoENU(
            lla, useCGCS2000Ellipsoid ? cgcs2000 : wgs84);
        result.ok = true;
        return true;
    }
}
}

#endif
