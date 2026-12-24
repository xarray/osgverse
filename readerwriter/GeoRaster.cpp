#include "GeoRaster.h"
#include <osg/ValueObject>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/Options>
#include <ghc/filesystem.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>
#include <vector>

namespace fs = ghc::filesystem;

namespace osgVerse
{
    static std::string formatNumber(double value)
    {
        if (value == 0.0) return "0";  // avoid "-0"
        std::ostringstream oss; oss.imbue(std::locale::classic());
        oss.precision(17); oss << value;
        return oss.str();
    }

    static std::string trimCopy(const std::string& s)
    {
        size_t b = s.find_first_not_of(" \t\r\n");
        if (b == std::string::npos) return std::string();
        size_t e = s.find_last_not_of(" \t\r\n");
        return s.substr(b, e - b + 1);
    }

    static std::string lowerCopy(const std::string& s)
    {
        std::string r(s);
        std::transform(r.begin(), r.end(), r.begin(),
                       [](unsigned char c) { return (char)std::tolower(c); });
        return r;
    }

    GeoRasterInfo::GeoRasterInfo()
    {
        valid = false; pixelIsPoint = false; hasNoData = false; noData = 0.0;
    }

    void applyGeoRasterInfo(const GeoRasterInfo& info, osg::Object& obj, double width, double height)
    {
        if (!info.valid) return;
        obj.setUserValue("GeoTransform", info.transform.toString());

        double minX = 0.0, minY = 0.0, maxX = 0.0, maxY = 0.0;
        if (width > 0.0 && height > 0.0 &&
            info.transform.getExtent(width, height, minX, minY, maxX, maxY))
        {
            std::string extent = formatNumber(minX) + "," + formatNumber(minY) + "," +
                                 formatNumber(maxX) + "," + formatNumber(maxY);
            obj.setUserValue("GeoExtent", extent);
        }
        obj.setUserValue("GeoPixelIsPoint", info.pixelIsPoint ? 1 : 0);
        if (!info.crs.empty()) obj.setUserValue("CRS", info.crs);
        if (info.hasNoData) obj.setUserValue("NoData", formatNumber(info.noData));
    }

    bool readGeoRasterInfo(const osg::Object& obj, GeoRasterInfo& info)
    {
        info = GeoRasterInfo();
        std::string transformText;
        if (obj.getUserValue("GeoTransform", transformText))
            info.valid = info.transform.fromString(transformText);

        int pointFlag = 0;
        if (obj.getUserValue("GeoPixelIsPoint", pointFlag)) info.pixelIsPoint = (pointFlag != 0);
        std::string crs;
        if (obj.getUserValue("CRS", crs)) info.crs = crs;
        std::string noDataText;
        if (obj.getUserValue("NoData", noDataText))
        {
            std::istringstream iss(noDataText); iss.imbue(std::locale::classic());
            if (iss >> info.noData) info.hasNoData = true;
        }
        return info.valid;
    }

    std::string getRasterSourcePath(const osgDB::Options* options)
    {
        if (!options) return std::string();
        std::string name = options->getPluginStringData("STREAM_FILENAME");
        if (name.empty()) return std::string();
        const osgDB::FilePathList& paths = options->getDatabasePathList();
        if (!paths.empty() && !paths.front().empty())
            return osgDB::concatPaths(paths.front(), name);
        return name;
    }

    std::string findSiblingFile(const std::string& rasterPath, const std::string& extension)
    {
        if (rasterPath.empty() || extension.empty()) return std::string();
        std::string dir = osgDB::getFilePath(rasterPath);
        std::string base = osgDB::getStrippedName(rasterPath);
        if (base.empty()) return std::string();
        std::string target = base + "." + extension;
        std::string direct = dir.empty() ? target : osgDB::concatPaths(dir, target);
        if (osgDB::fileExists(direct)) return direct;

        // Case-insensitive directory scan for platforms with a case-sensitive filesystem
        std::string targetLower = lowerCopy(target);
        std::error_code ec;
        fs::path folder = dir.empty() ? fs::path(".") : fs::path(dir);
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        {
            std::string name = it->path().filename().string();
            if (lowerCopy(name) == targetLower) return it->path().string();
        }
        return std::string();
    }

    std::string findWorldFile(const std::string& rasterPath)
    {
        std::string ext = lowerCopy(osgDB::getLowerCaseFileExtension(rasterPath));
        if (ext == "verse_tiff" || ext == "verse_raster" || ext == "verse_image")
        {   // tolerate pseudo paths
            std::string inner = osgDB::getNameLessExtension(rasterPath);
            ext = lowerCopy(osgDB::getLowerCaseFileExtension(inner));
        }

        std::vector<std::string> candidates;
        if (ext.size() >= 2)
            candidates.push_back(std::string() + ext[0] + ext[ext.size() - 1] + "w");
        if (!ext.empty()) candidates.push_back(ext + "w");
        candidates.push_back("wld");
        for (size_t i = 0; i < candidates.size(); ++i)
        {
            std::string file = findSiblingFile(rasterPath, candidates[i]);
            if (!file.empty()) return file;
        }
        return std::string();
    }

    bool readWorldFile(const std::string& worldFilePath, GeoTransform& transform)
    {
        std::ifstream in(worldFilePath.c_str(), std::ios::in);
        if (!in) return false;
        double values[6]; int count = 0;
        std::string line;
        while (count < 6 && std::getline(in, line))
        {
            std::string text = trimCopy(line);
            if (text.empty()) continue;
            std::istringstream iss(text); iss.imbue(std::locale::classic());
            if (!(iss >> values[count])) return false;
            ++count;
        }
        if (count < 6) return false;

        // World file: A D B E C F for x = A*col + B*row + C, y = D*col + E*row + F,
        // where C/F is the center of the top-left cell (shift to the cell corner like GDAL)
        double a = values[0], d = values[1], b = values[2];
        double e = values[3], c = values[4], f = values[5];
        transform = GeoTransform(c - 0.5 * a - 0.5 * b, a, b,
                                 f - 0.5 * d - 0.5 * e, d, e);
        return transform.isInvertible();
    }

    std::string readPrjFile(const std::string& rasterPath)
    {
        std::string file = findSiblingFile(rasterPath, "prj");
        if (file.empty()) return std::string();
        std::ifstream in(file.c_str(), std::ios::in | std::ios::binary);
        if (!in) return std::string();
        std::ostringstream oss; oss << in.rdbuf();
        std::string text = oss.str();
        if (text.size() >= 3 && (unsigned char)text[0] == 0xEF &&
            (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF)
            text.erase(0, 3);
        while (!text.empty() && (text[text.size() - 1] == '\0' || text[text.size() - 1] == '\r' ||
                                 text[text.size() - 1] == '\n' || text[text.size() - 1] == ' '))
            text.erase(text.size() - 1);
        if (text.empty()) return std::string();
        std::string epsg = detectCRSFromWKT(text);
        return epsg.empty() ? text : epsg;
    }
}
