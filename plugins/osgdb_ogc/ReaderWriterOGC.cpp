#include <osg/io_utils>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/MatrixTransform>
#include <osg/PagedLOD>
#include <osg/Texture2D>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/ReadFile>
#include <osgDB/Registry>
#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include <picojson.h>
#include <rapidxml/rapidxml.hpp>
#include <pipeline/Utilities.h>
#include <readerwriter/TileCallback.h>
#include <readerwriter/Utilities.h>

// Reader for OGC web map services. Compared with osgdb_tms (which only expands a
// "{z}/{x}/{y}" URL template), this plugin first queries the service metadata
// (GetCapabilities / OGC API JSON) and then builds one request URL per tile:
//
//   WMS 1.1.1 / 1.3.0        GetMap with a per-tile BBOX (axis order by version + CRS)
//   WMTS 1.0.0               GetTile (KVP) or a RESTful ResourceURL template
//   OGC API - Tiles          /collections/{id}/tiles/{tileMatrixSet}/{z}/{y}/{x}
//   OGC API - Maps           /collections/{id}/map?bbox=...&width=...&height=...
//   OGC API - Features       /collections/{id}/items?bbox=... (delegated to verse_geojson)
//
// Usage:
//   osgviewer 0-0-0.verse_ogc -O "URL=https://demo.mapserver.org/cgi-bin/wms Service=WMS \
//                                 Layer=bluemarble UseEarth3D=1"
//   osgviewer 0-0-0.verse_ogc -O "URL=https://gibs.earthdata.nasa.gov/wmts/epsg3857/\
//                                 best/1.0.0/WMTSCapabilities.xml Service=WMTS \
//                                 Layer=BlueMarble_ShadedRelief_Bathymetry"
//   osgviewer 0-0-0.verse_ogc -O "URL=https://demo.pygeoapi.io/master Service=OGCAPI \
//                                 Layer=lakes UseEarth3D=0"
//
// Tile pyramid:
//   The paging tree follows the tile matrices declared by the service instead of assuming
//   a 2^z grid, so tile matrix sets whose levels are not a power of two (e.g. the GIBS
//   "EPSG4326" 2km set: 2x1, 3x2, 5x3, ...) still line up exactly with the server tiles.
//   Every tile node is a PagedLOD whose inline child is the tile quad and whose paged
//   child ("m<level>-<col>-<row>.verse_ogc") returns the sub-tiles of that tile.

enum OgcServiceType
{
    SERVICE_UNKNOWN = 0, SERVICE_WMS, SERVICE_WMTS,
    SERVICE_OGCAPI_TILES, SERVICE_OGCAPI_MAPS, SERVICE_OGCAPI_FEATURES
};

static const double PI_D = 3.14159265358979323846;
static const double DEG_TO_RAD = PI_D / 180.0, RAD_TO_DEG = 180.0 / PI_D;
static const double MERCATOR_RADIUS = 6378137.0;
static const double METRES_PER_DEGREE = 111319.49079327358;  // at the equator
static const double WMTS_PIXEL_SIZE = 0.00028;               // standardised rendering pixel
static const double MERCATOR_MAX_LATITUDE = 85.05112877980659;

namespace osgVerse
{
namespace
{
    template<typename T> T clampValue(T v, T lo, T hi)
    { return (v < lo) ? lo : ((v > hi) ? hi : v); }

    // ---------------------------------------------------------------- text helpers
    std::string trim(const std::string& s)
    {
        size_t b = s.find_first_not_of(" \t\r\n");
        if (b == std::string::npos) return std::string();
        size_t e = s.find_last_not_of(" \t\r\n");
        return s.substr(b, e - b + 1);
    }

    std::string toLower(std::string s)
    {
        std::transform(s.begin(), s.end(), s.begin(),
                       [](unsigned char c) { return (char)std::tolower(c); });
        return s;
    }

    bool hasToken(const std::string& s, const std::string& t)
    { return toLower(s).find(toLower(t)) != std::string::npos; }

    bool isTrue(const std::string& s, bool defValue = false)
    {
        if (s.empty()) return defValue;
        std::string v = toLower(trim(s));
        if (v == "false" || v == "0" || v == "no" || v == "off") return false;
        if (v == "true" || v == "1" || v == "yes" || v == "on") return true;
        return atoi(trim(s).c_str()) > 0;
    }

    std::string numToString(double v, int prec = 9)
    {
        std::ostringstream oss; oss.setf(std::ios::fixed); oss.precision(prec); oss << v;
        std::string s = oss.str();
        if (s.find('.') != std::string::npos)
        {
            size_t p = s.find_last_not_of('0'); if (s[p] == '.') --p;
            s = s.substr(0, p + 1);
        }
        return s.empty() ? std::string("0") : s;
    }

    std::string appendQuery(std::string url, const std::string& query)
    {
        if (query.empty()) return url;
        if (url.find('?') == std::string::npos) return url + "?" + query;
        if (url[url.size() - 1] == '?' || url[url.size() - 1] == '&') return url + query;
        return url + "&" + query;
    }

    std::string replaceAll(std::string s, const std::string& from, const std::string& to)
    {
        if (from.empty()) return s;
        size_t pos = 0;
        while ((pos = s.find(from, pos)) != std::string::npos)
        { s.replace(pos, from.size(), to); pos += to.size(); }
        return s;
    }

    std::string stripQuery(const std::string& url)
    { size_t p = url.find('?'); return (p == std::string::npos) ? url : url.substr(0, p); }

    // ---------------------------------------------------------------- extent space
    // Longitude is always in degrees. For a web-mercator pyramid the latitude axis is
    // expressed in "half mercator degrees", where the value range -90..90 maps to the whole
    // mercator square: yMetres = R * radians(2 * value). This is the same convention used by
    // TileCallback::adjustLatitudeLongitudeAltitude() when setUseWebMercator(true) is set.
    double extentXToCrs(double x, bool mercator)
    { return mercator ? DEG_TO_RAD * x * MERCATOR_RADIUS : x; }

    double extentYToCrs(double y, bool mercator)
    { return mercator ? DEG_TO_RAD * (2.0 * y) * MERCATOR_RADIUS : y; }

    double crsXToExtent(double x, bool mercator)
    { return mercator ? RAD_TO_DEG * (x / MERCATOR_RADIUS) : x; }

    double crsYToExtent(double y, bool mercator)
    { return mercator ? 0.5 * RAD_TO_DEG * (y / MERCATOR_RADIUS) : y; }

    // Latitude to the "half mercator degree" value used by the extent space
    double latitudeToExtentY(double latitude)
    {
        double rad = DEG_TO_RAD * clampValue(latitude, -MERCATOR_MAX_LATITUDE, MERCATOR_MAX_LATITUDE);
        return 0.5 * RAD_TO_DEG * std::log(std::tan(PI_D * 0.25 + rad * 0.5));
    }

    bool isGeographicCrs(const std::string& crs)
    { return hasToken(crs, "crs84") || hasToken(crs, ":84") || hasToken(crs, "4326"); }

    bool isWebMercatorCrs(const std::string& crs)
    { return hasToken(crs, "3857") || hasToken(crs, "900913") || hasToken(crs, "3785") || hasToken(crs, "102100"); }

    // ---------------------------------------------------------------- XML helpers
    const char* localName(const char* n)
    {
        if (!n) return "";
        const char* c = std::strchr(n, ':'); return c ? c + 1 : n;
    }

    bool isNode(rapidxml::xml_node<>* n, const char* name)
    { return n && n->type() == rapidxml::node_element && std::strcmp(localName(n->name()), name) == 0; }

    rapidxml::xml_node<>* firstChild(rapidxml::xml_node<>* n, const char* name)
    {
        if (!n) return NULL;
        for (rapidxml::xml_node<>* c = n->first_node(); c; c = c->next_sibling())
            if (isNode(c, name)) return c;
        return NULL;
    }

    std::string childText(rapidxml::xml_node<>* n, const char* name)
    {
        rapidxml::xml_node<>* c = firstChild(n, name);
        return c ? trim(std::string(c->value(), c->value_size())) : std::string();
    }

    std::string attrValue(rapidxml::xml_node<>* n, const char* name)
    {
        if (!n) return std::string();
        for (rapidxml::xml_attribute<>* a = n->first_attribute(); a; a = a->next_attribute())
            if (std::strcmp(localName(a->name()), name) == 0) return std::string(a->value(), a->value_size());
        return std::string();
    }

    void childValues(rapidxml::xml_node<>* n, const char* name, std::vector<std::string>& out)
    {
        if (!n) return;
        for (rapidxml::xml_node<>* c = n->first_node(); c; c = c->next_sibling())
            if (isNode(c, name)) out.push_back(trim(std::string(c->value(), c->value_size())));
    }

    struct XmlDocument
    {
        std::vector<char> buffer;
        rapidxml::xml_document<> doc;

        bool parse(const std::string& text, std::string& error)
        {
            buffer.assign(text.begin(), text.end()); buffer.push_back('\0');
            // Parse destructively on our own copy: node names/values then get string terminators,
            // which parse_non_destructive would not add (making name() unsafe to compare)
            try { doc.parse<0>(&buffer[0]); }
            catch (const rapidxml::parse_error& e) { error = e.what(); return false; }
            catch (...) { error = "unknown XML parse error"; return false; }
            return doc.first_node() != NULL;
        }

        rapidxml::xml_node<>* root() { return doc.first_node(); }
    };

    // ---------------------------------------------------------------- JSON helpers
    bool parseJson(const std::string& text, picojson::value& v, std::string& error)
    {
        std::string e = picojson::parse(v, text);
        if (!e.empty()) { error = e; return false; }
        return true;
    }

    const picojson::object* asObject(const picojson::value& v)
    { return v.is<picojson::object>() ? &v.get<picojson::object>() : NULL; }

    const picojson::array* asArray(const picojson::value& v)
    { return v.is<picojson::array>() ? &v.get<picojson::array>() : NULL; }

    const picojson::value* getMember(const picojson::value& v, const char* key)
    {
        const picojson::object* o = asObject(v); if (!o) return NULL;
        picojson::object::const_iterator it = o->find(key);
        return (it == o->end()) ? NULL : &it->second;
    }

    std::string jsonString(const picojson::value& v, const char* key)
    {
        const picojson::value* m = getMember(v, key);
        return (m && m->is<std::string>()) ? m->get<std::string>() : std::string();
    }

    double jsonNumber(const picojson::value& v, const char* key, double defValue = 0.0)
    {
        const picojson::value* m = getMember(v, key);
        return (m && m->is<double>()) ? m->get<double>() : defValue;
    }

    // ---------------------------------------------------------------- HTTP / files
    bool readFileToString(const std::string& fileName, std::string& out)
    {
        std::ifstream fin(fileName.c_str(), std::ios::in | std::ios::binary);
        if (!fin) return false;
        std::ostringstream oss; oss << fin.rdbuf(); out = oss.str(); return !out.empty();
    }

    bool fetchText(const std::string& url, const std::string& headersData,
                   std::string& out, std::string& error)
    {
        if (osgDB::getServerProtocol(url).empty())
        {
            if (readFileToString(url, out)) return true;
            error = "cannot read local file: " + url; return false;
        }

        WebAuxiliary::HttpRequestHeaders headers;
        if (!headersData.empty())
        {
            std::vector<std::string> parts; osgDB::split(headersData, parts, ';');
            for (size_t i = 0; i + 1 < parts.size(); i += 2) headers[trim(parts[i])] = trim(parts[i + 1]);
        }
        headers["Accept"] = "*/*";

        WebAuxiliary::HttpResponseData res =
            WebAuxiliary::httpRequest(url, WebAuxiliary::HTTP_GET, "", headers, 40);
        if (res.code < 200 || res.code >= 300)
        {
            std::ostringstream oss; oss << "HTTP " << res.code << " for " << url;
            if (res.body.size() < 512) oss << " (" << trim(res.body) << ")";
            error = oss.str(); return false;
        }
        out = res.body;
        if (out.size() > 2 && (unsigned char)out[0] == 0x1f && (unsigned char)out[1] == 0x8b)
        {   // gzip body: decompress to keep the XML/JSON parser happy
            std::vector<unsigned char> raw;
            if (!decompressData(out.data(), out.size(), raw))
            { error = "cannot decompress gzip response"; return false; }
            out.assign((const char*)raw.data(), raw.size());
        }
        return true;
    }

    // A tile matrix in "extent space" (see the comment above extentXToCrs())
    struct TileMatrix
    {
        std::string id;
        double originX = 0.0, originY = 0.0;  // top-left corner
        double cellX = 0.0, cellY = 0.0;      // extent-space size of one pixel
        int tileWidth = 256, tileHeight = 256;
        int matrixWidth = 1, matrixHeight = 1;

        double spanX() const { return cellX * (double)tileWidth; }
        double spanY() const { return cellY * (double)tileHeight; }
    };

    // Everything needed to build a tile request, resolved once per option set
    struct OgcConfig : public osg::Referenced
    {
        int type = SERVICE_UNKNOWN;
        std::string version, title, layer, style, format, crs, tileMatrixSet;
        std::string requestUrl, resourceTemplate, apiRoot, dimensions, headers, axisOrder;
        bool mercator = true, flatten = false, withGlobeAttr = true, debug = false;
        std::string apiHint;  // "features", "tiles" or "maps": forces the OGC API resource type
        float skirt = 0.02f, elevationScale = 1.0f;
        int tileSize = 256, maxLevel = -1, startLevel = 0;
        osg::Vec4d extent;  // full extent in extent space: minX, minY, maxX, maxY
        std::vector<TileMatrix> matrices;

        bool valid() const
        {
            if (type == SERVICE_UNKNOWN) return false;
            if (type == SERVICE_OGCAPI_FEATURES) return !requestUrl.empty();
            return !matrices.empty();
        }

        void tileBounds(int level, int col, int row, double& x0, double& y0,
                        double& x1, double& y1) const
        {
            const TileMatrix& m = matrices[level];
            x0 = m.originX + col * m.spanX(); x1 = x0 + m.spanX();
            y1 = m.originY - row * m.spanY(); y0 = y1 - m.spanY();
        }
    };

    struct OgcConfigCache
    {
        std::mutex mutex;
        std::map<std::string, osg::ref_ptr<OgcConfig>> items;
        std::map<std::string, std::string> errors;
    };

    OgcConfigCache& configCache()
    {
        static OgcConfigCache c; return c;
    }

    std::string getOption(const osgDB::Options* opt, const char* name)
    { return opt ? opt->getPluginStringData(name) : std::string(); }
}
}

using namespace osgVerse;

class ReaderWriterOGC : public osgDB::ReaderWriter
{
public:
    ReaderWriterOGC()
    {
        supportsExtension("verse_ogc", "osgVerse pseudo-loader for OGC web services");

        supportsOption("URL", "Service landing page, GetCapabilities URL or capabilities document path");
        supportsOption("Service", "OGC service type: WMS, WMTS or OGCAPI (auto-detected if not set)");
        supportsOption("Capabilities", "Load the capabilities document from this URL/file instead of URL");
        supportsOption("Layer", "Layer / collection identifier (comma separated for WMS)");
        supportsOption("Style", "Style identifier, empty means the default style");
        supportsOption("Format", "Tile image format, e.g. image/png or image/jpeg");
        supportsOption("Version", "Protocol version, e.g. 1.1.1 / 1.3.0 for WMS, 1.0.0 for WMTS");
        supportsOption("CRS", "Request CRS, e.g. EPSG:4326 or EPSG:3857 (default: EPSG:3857 if supported)");
        supportsOption("TileMatrixSet", "WMTS / OGC API tile matrix set identifier");
        supportsOption("Dimension", "WMTS dimension values as name:value;name:value (e.g. Time:default)");
        supportsOption("AxisOrder", "BBOX axis order: auto (default), xy or yx");
        supportsOption("TileSize", "Pixel size of a WMS GetMap / OGC API Maps request: default 256");
        supportsOption("StartLevel", "First tile matrix level to display: default is auto-detected");
        supportsOption("MaximumLevel", "Last tile matrix level to display: default = last matrix");
        supportsOption("TileSkirtRatio", "Create skirts for every tile: default 0.02");
        supportsOption("TileElevationScale", "Set elevation scale for every tile: default 1.0");
        supportsOption("UseEarth3D", "Display tiles as a real earth: default 1");
        supportsOption("NoGlobeAttribute", "Donot use extra vertex-attribute for ocean-related data: default 0");
        supportsOption("RequestHeaders", "Request header list for all requests (key1;value1;key2;value2;...)");
        supportsOption("BBox", "Feature services only: bounding box filter as minx,miny,maxx,maxy");
        supportsOption("Limit", "Feature services only: maximum number of returned features: default 1000");
        supportsOption("Debug", "Print the resolved service information and a sample request URL: default 0");
        supportsOption("ECEF", "Feature services only: convert output geometry to ECEF (EPSG:4978) via the GeoJSON plugin, assuming WGS84 lon/lat: default 0");
    }

    virtual const char* className() const
    { return "[osgVerse] OGC web service reader (WMS / WMTS / OGC API)"; }

    virtual ReadResult readNode(const std::string& path, const Options* options) const
    {
        std::string ext = osgDB::getLowerCaseFileExtension(path);
        if (!acceptsExtension(ext)) return ReadResult::FILE_NOT_HANDLED;
        if (!options)
        {
            OSG_WARN << "[ReaderWriterOGC] Database options are required to describe the service" << std::endl;
            return ReadResult::FILE_NOT_FOUND;
        }

        std::string name = osgDB::getNameLessExtension(osgDB::getSimpleFileName(path));
        std::string error;
        osg::ref_ptr<osgVerse::OgcConfig> config = resolveConfig(options, error);
        if (!config.valid())
        {
            OSG_WARN << "[ReaderWriterOGC] Failed to resolve service: " << error << std::endl;
            return ReadResult::FILE_NOT_FOUND;
        }
        if (config->debug) printConfig(*config);

        // Root of the pyramid: TMS-compatible "0-0-0" / "0-0-x" names, or "root"
        if (name == "0-0-0" || name == "0-0-x" || name == "root" || name.empty())
            return createWorld(*config, options);

        // "t<level>-<col>-<row>" = one tile, "m<level>-<col>-<row>" = its sub-tiles
        if (name[0] == 't' || name[0] == 'm')
        {
            std::vector<std::string> values; osgDB::split(name.substr(1), values, '-');
            if (values.size() != 3) return ReadResult::FILE_NOT_FOUND;

            int level = atoi(values[0].c_str()), col = atoi(values[1].c_str()),
                row = atoi(values[2].c_str());
            if (level < 0 || level >= (int)config->matrices.size()) return ReadResult::FILE_LOADED;

            const osgVerse::TileMatrix& m = config->matrices[level];
            if (col < 0 || row < 0 || col >= m.matrixWidth || row >= m.matrixHeight)
                return ReadResult::FILE_LOADED;

            if (name[0] == 't')
            {
                osg::ref_ptr<osg::Node> node = createTileNode(*config, options, level, col, row);
                return node.valid() ? ReadResult(node.get()) : ReadResult::FILE_LOADED;
            }

            osg::ref_ptr<osg::Group> group = new osg::Group;
            group->setName("OGCSubtiles:" + name);
            addSubTiles(*config, options, group.get(), level, col, row);
            return ReadResult(group.get());
        }

        OSG_WARN << "[ReaderWriterOGC] Unsupported tile path \"" << name
                 << "\", expected 0-0-0, t<level>-<col>-<row> or m<level>-<col>-<row>" << std::endl;
        return ReadResult::FILE_NOT_FOUND;
    }

protected:
    // ------------------------------------------------------------------ resolution
    osg::ref_ptr<osgVerse::OgcConfig> resolveConfig(const osgDB::Options* options, std::string& error) const
    {
        std::string url = osgVerse::getOption(options, "URL");
        std::string service = osgVerse::getOption(options, "Service");
        std::string caps = osgVerse::getOption(options, "Capabilities");
        std::string layer = osgVerse::getOption(options, "Layer");
        std::string format = osgVerse::getOption(options, "Format");
        std::string version = osgVerse::getOption(options, "Version");
        std::string crs = osgVerse::getOption(options, "CRS");
        std::string tms = osgVerse::getOption(options, "TileMatrixSet");
        std::string axisOrder = osgVerse::getOption(options, "AxisOrder");
        std::string dimensions = osgVerse::getOption(options, "Dimension");
        std::string headers = osgVerse::getOption(options, "RequestHeaders");
        std::string maxLevelStr = osgVerse::getOption(options, "MaximumLevel");
        std::string startLevelStr = osgVerse::getOption(options, "StartLevel");
        std::string tileSizeStr = osgVerse::getOption(options, "TileSize");

        std::string key = url + "|" + caps + "|" + service + "|" + layer + "|" + format + "|" + version
                        + "|" + crs + "|" + tms + "|" + axisOrder + "|" + dimensions + "|" + headers
                        + "|" + maxLevelStr + "|" + startLevelStr + "|" + tileSizeStr;
        {
            std::lock_guard<std::mutex> lock(osgVerse::configCache().mutex);
            std::map<std::string, osg::ref_ptr<osgVerse::OgcConfig>>::iterator it =
                osgVerse::configCache().items.find(key);
            if (it != osgVerse::configCache().items.end()) return it->second;
            std::map<std::string, std::string>::iterator eit = osgVerse::configCache().errors.find(key);
            if (eit != osgVerse::configCache().errors.end()) { error = eit->second; return NULL; }
        }

        osg::ref_ptr<osgVerse::OgcConfig> config = new osgVerse::OgcConfig;
        config->headers = headers;
        config->layer = trim(layer); config->format = trim(format); config->version = trim(version);
        config->tileMatrixSet = trim(tms); config->dimensions = dimensions;
        config->crs = trim(crs);
        config->axisOrder = osgVerse::toLower(trim(axisOrder));
        std::string serviceHint = osgVerse::toLower(trim(service));
        if (serviceHint.find("feature") != std::string::npos) config->apiHint = "features";
        else if (serviceHint.find("tile") != std::string::npos) config->apiHint = "tiles";
        else if (serviceHint.find("map") != std::string::npos) config->apiHint = "maps";
        config->debug = osgVerse::isTrue(osgVerse::getOption(options, "Debug"));
        config->flatten = !osgVerse::isTrue(osgVerse::getOption(options, "UseEarth3D"), true);
        config->withGlobeAttr = !osgVerse::isTrue(osgVerse::getOption(options, "NoGlobeAttribute"));
        config->startLevel = startLevelStr.empty() ? -1 : atoi(startLevelStr.c_str());
        config->maxLevel = maxLevelStr.empty() ? -1 : atoi(maxLevelStr.c_str());
        if (!tileSizeStr.empty())
            config->tileSize = osgVerse::clampValue(atoi(tileSizeStr.c_str()), 32, 4096);

        std::string skirt = osgVerse::getOption(options, "TileSkirtRatio");
        if (!skirt.empty()) config->skirt = (float)atof(skirt.c_str());
        std::string elevScale = osgVerse::getOption(options, "TileElevationScale");
        if (!elevScale.empty()) config->elevationScale = (float)atof(elevScale.c_str());

        bool ok = false;
        if (!caps.empty())
            ok = resolveFromCapabilities(*config, caps, error);
        else if (!url.empty())
            ok = resolveFromUrl(*config, url, service, error);
        else
            error = "URL or Capabilities option is required";

        if (ok) finalizeConfig(*config);

        std::lock_guard<std::mutex> lock(osgVerse::configCache().mutex);
        if (ok) osgVerse::configCache().items[key] = config;
        else osgVerse::configCache().errors[key] = error;
        return ok ? config.get() : NULL;
    }

    bool resolveFromUrl(osgVerse::OgcConfig& config, const std::string& url,
                        const std::string& service, std::string& error) const
    {
        std::string serviceName = osgVerse::toLower(trim(service)), capsUrl = url;
        if (capsUrl.find("GetCapabilities") == std::string::npos && !osgVerse::hasToken(capsUrl, ".xml"))
        {
            if (serviceName == "wmts")
                capsUrl = osgVerse::appendQuery(url, "service=WMTS&request=GetCapabilities&version="
                                    + (config.version.empty() ? std::string("1.0.0") : config.version));
            else if (serviceName == "wms")
                capsUrl = osgVerse::appendQuery(url, "service=WMS&request=GetCapabilities&version="
                                    + (config.version.empty() ? std::string("1.3.0") : config.version));
            else if (serviceName == "ogcapi")
                capsUrl = osgVerse::appendQuery(url, "f=json");
            // Otherwise (no explicit service) the URL is used as it is, the content decides
        }
        return resolveFromCapabilities(config, capsUrl, error);
    }

    bool resolveFromCapabilities(osgVerse::OgcConfig& config, const std::string& capsUrl,
                                 std::string& error) const
    {
        std::string text;
        if (!osgVerse::fetchText(capsUrl, config.headers, text, error)) return false;

        size_t begin = text.find_first_not_of(" \t\r\n");
        if (begin == std::string::npos) { error = "empty capabilities document: " + capsUrl; return false; }
        if (text[begin] == '{')
            return parseOgcApiJson(config, capsUrl, text, error);

        osgVerse::XmlDocument xml;
        if (!xml.parse(text, error)) { error = capsUrl + ": " + error; return false; }
        rapidxml::xml_node<>* root = xml.root();
        if (!root) { error = "no XML root element in " + capsUrl; return false; }

        std::string rootName = osgVerse::localName(root->name());
        if (rootName == "WMT_MS_Capabilities" || rootName == "WMS_Capabilities")
            return parseWms(config, root, capsUrl, error);
        if (rootName == "Capabilities")
        {
            std::string serviceType = osgVerse::toLower(
                osgVerse::childText(osgVerse::firstChild(root, "ServiceIdentification"), "ServiceType"));
            if (serviceType.find("wmts") != std::string::npos
                || osgVerse::firstChild(osgVerse::firstChild(root, "Contents"), "TileMatrixSet"))
                return parseWmts(config, root, capsUrl, error);
            error = "Capabilities document is not WMTS (ServiceType=\"" + serviceType + "\")";
            return false;
        }
        if (rootName == "ExceptionReport" || rootName == "ServiceExceptionReport")
        {
            std::string msg = osgVerse::childText(osgVerse::firstChild(root, "Exception"), "ExceptionText");
            if (msg.empty()) msg = osgVerse::trim(std::string(root->value(), root->value_size()));
            error = capsUrl + " returned an exception: " + msg; return false;
        }
        error = "unsupported capabilities root element: " + rootName;
        return false;
    }

    // -------------------------------------------------------------------- WMS
    struct WmsLayerInfo
    {
        std::string name, title;
        std::vector<std::string> crsList;
        bool hasBbox = false; osg::Vec4d bbox;  // lon/lat degrees
    };

    static void collectWmsSrs(rapidxml::xml_node<>* node, std::vector<std::string>& list)
    {
        for (rapidxml::xml_node<>* c = node->first_node(); c; c = c->next_sibling())
        {
            if (!osgVerse::isNode(c, "SRS") && !osgVerse::isNode(c, "CRS")) continue;
            std::string v = osgVerse::trim(std::string(c->value(), c->value_size()));
            if (!v.empty() && std::find(list.begin(), list.end(), v) == list.end()) list.push_back(v);
        }
    }

    // WMS 1.3.0 expresses a geographic BoundingBox in CRS axis order, i.e. EPSG:4326 is
    // lat/lon, while LatLonBoundingBox (1.1.1) and EX_GeographicBoundingBox are lon/lat
    static void parseWmsLayerNode(rapidxml::xml_node<>* node, std::vector<std::string> inheritedCrs,
                                  osg::Vec4d inheritedBbox, bool inheritedHasBbox, bool swapAxes,
                                  std::vector<WmsLayerInfo>& out)
    {
        collectWmsSrs(node, inheritedCrs);
        for (rapidxml::xml_node<>* c = node->first_node(); c; c = c->next_sibling())
        {
            if (osgVerse::isNode(c, "LatLonBoundingBox"))
            {
                double v[4] = { atof(osgVerse::attrValue(c, "minx").c_str()),
                                atof(osgVerse::attrValue(c, "miny").c_str()),
                                atof(osgVerse::attrValue(c, "maxx").c_str()),
                                atof(osgVerse::attrValue(c, "maxy").c_str()) };
                if (v[2] > v[0] && v[3] > v[1])
                { inheritedBbox.set(v[0], v[1], v[2], v[3]); inheritedHasBbox = true; }
            }
            else if (osgVerse::isNode(c, "BoundingBox"))
            {
                std::string srs = osgVerse::attrValue(c, "SRS");
                if (srs.empty()) srs = osgVerse::attrValue(c, "CRS");
                if (!srs.empty() && !osgVerse::isGeographicCrs(srs)) continue;  // only lon/lat apply

                double a = atof(osgVerse::attrValue(c, "minx").c_str());
                double b = atof(osgVerse::attrValue(c, "miny").c_str());
                double e = atof(osgVerse::attrValue(c, "maxx").c_str());
                double f = atof(osgVerse::attrValue(c, "maxy").c_str());
                bool lonLat = !swapAxes || osgVerse::hasToken(srs, "crs84");
                double minx = lonLat ? a : b, miny = lonLat ? b : a;
                double maxx = lonLat ? e : f, maxy = lonLat ? f : e;
                if (maxx > minx && maxy > miny)
                { inheritedBbox.set(minx, miny, maxx, maxy); inheritedHasBbox = true; }
            }
            else if (osgVerse::isNode(c, "EX_GeographicBoundingBox"))
            {   // Highest priority: explicit west/east/south/north, independent of axis order
                double west = atof(osgVerse::childText(c, "westBoundLongitude").c_str());
                double east = atof(osgVerse::childText(c, "eastBoundLongitude").c_str());
                double south = atof(osgVerse::childText(c, "southBoundLatitude").c_str());
                double north = atof(osgVerse::childText(c, "northBoundLatitude").c_str());
                if (east > west && north > south)
                { inheritedBbox.set(west, south, east, north); inheritedHasBbox = true; }
            }
        }

        WmsLayerInfo info;
        info.name = osgVerse::childText(node, "Name");
        info.title = osgVerse::childText(node, "Title");
        if (!info.name.empty())
        {
            info.crsList = inheritedCrs; info.hasBbox = inheritedHasBbox; info.bbox = inheritedBbox;
            out.push_back(info);
        }

        for (rapidxml::xml_node<>* c = node->first_node(); c; c = c->next_sibling())
            if (osgVerse::isNode(c, "Layer"))
                parseWmsLayerNode(c, inheritedCrs, inheritedBbox, inheritedHasBbox, swapAxes, out);
    }

    // HTTP GET OnlineResource of a request operation (e.g. GetMap / GetTile)
    static std::string findGetUrl(rapidxml::xml_node<>* requestNode)
    {
        rapidxml::xml_node<>* dcp = osgVerse::firstChild(requestNode, "DCPType");
        rapidxml::xml_node<>* http = dcp ? osgVerse::firstChild(dcp, "HTTP") : NULL;
        rapidxml::xml_node<>* get = http ? osgVerse::firstChild(http, "Get") : NULL;
        return osgVerse::attrValue(osgVerse::firstChild(get, "OnlineResource"), "href");
    }

    bool parseWms(osgVerse::OgcConfig& config, rapidxml::xml_node<>* root,
                  const std::string& capsUrl, std::string& error) const
    {
        config.type = SERVICE_WMS;
        if (config.version.empty()) config.version = osgVerse::attrValue(root, "version");
        if (config.version.empty()) config.version = "1.3.0";
        config.title = osgVerse::childText(osgVerse::firstChild(root, "Service"), "Title");

        rapidxml::xml_node<>* capability = osgVerse::firstChild(root, "Capability");
        rapidxml::xml_node<>* getMap = osgVerse::firstChild(osgVerse::firstChild(capability, "Request"), "GetMap");
        std::vector<std::string> formats; osgVerse::childValues(getMap, "Format", formats);
        if (formats.empty()) { error = "WMS capabilities declares no GetMap format"; return false; }

        if (config.format.empty())
        {
            for (size_t i = 0; i < formats.size(); ++i)
                if (formats[i] == "image/png") { config.format = "image/png"; break; }
            if (config.format.empty()) config.format = formats.front();
        }

        std::string requestUrl = findGetUrl(getMap);
        config.requestUrl = requestUrl.empty() ? osgVerse::stripQuery(capsUrl) : requestUrl;

        std::vector<WmsLayerInfo> layers;
        bool swapAxes = config.version.find("1.3") == 0;
        parseWmsLayerNode(osgVerse::firstChild(capability, "Layer"), std::vector<std::string>(),
                          osg::Vec4d(-180.0, -90.0, 180.0, 90.0), false, swapAxes, layers);
        if (layers.empty()) { error = "WMS capabilities declares no named layer"; return false; }

        const WmsLayerInfo* selected = NULL;
        if (!config.layer.empty())
        {
            std::vector<std::string> names; osgDB::split(config.layer, names, ',');
            std::string first = osgVerse::trim(names.front());
            for (size_t i = 0; i < layers.size(); ++i)
                if (layers[i].name == first) { selected = &layers[i]; break; }
            if (!selected)
            {
                error = "layer \"" + first + "\" not found; available:";
                for (size_t i = 0; i < layers.size() && i < 20; ++i) error += " " + layers[i].name;
                return false;
            }
        }
        else { selected = &layers.front(); config.layer = selected->name; }

        // Prefer web-mercator so that the pyramid is square in projected metres
        bool supports3857 = false, supports4326 = false;
        for (size_t i = 0; i < selected->crsList.size(); ++i)
        {
            if (osgVerse::isWebMercatorCrs(selected->crsList[i])) supports3857 = true;
            if (osgVerse::isGeographicCrs(selected->crsList[i])) supports4326 = true;
        }
        if (config.crs.empty())
            config.crs = supports3857 ? "EPSG:3857" : "EPSG:4326";
        config.mercator = osgVerse::isWebMercatorCrs(config.crs);

        osg::Vec4d bbox = selected->hasBbox ? selected->bbox : osg::Vec4d(-180.0, -90.0, 180.0, 90.0);
        bbox[1] = osgVerse::clampValue(bbox[1], -90.0, MERCATOR_MAX_LATITUDE);
        bbox[3] = osgVerse::clampValue(bbox[3], -MERCATOR_MAX_LATITUDE, 90.0);
        if (bbox[3] <= bbox[1]) { error = "WMS layer has a degenerate latitude extent"; return false; }

        if (config.mercator)
            config.extent.set(bbox[0], osgVerse::latitudeToExtentY(bbox[1]),
                              bbox[2], osgVerse::latitudeToExtentY(bbox[3]));
        else
            config.extent = bbox;

        // Implicit TMS-like pyramid over the layer extent
        int maxLevel = (config.maxLevel < 0) ? (config.mercator ? 18 : 17) : config.maxLevel;
        double width = config.extent[2] - config.extent[0];
        double height = config.extent[3] - config.extent[1];
        for (int l = 0; l <= maxLevel; ++l)
        {
            osgVerse::TileMatrix m;
            m.id = std::to_string(l);
            m.matrixWidth = 1 << (l + 1);
            m.matrixHeight = config.mercator ? (1 << (l + 1)) : (1 << l);
            m.tileWidth = m.tileHeight = config.tileSize;
            m.originX = config.extent[0]; m.originY = config.extent[3];
            m.cellX = width / (m.matrixWidth * (double)m.tileWidth);
            m.cellY = height / (m.matrixHeight * (double)m.tileHeight);
            config.matrices.push_back(m);
        }
        return true;
    }

    // -------------------------------------------------------------------- WMTS
    struct WmtsLayerInfo
    {
        std::string id, title, format, style, tileMatrixSet, resourceTemplate;
        std::map<std::string, std::string> dimensions;
    };

    // Fill matrices of one WMTS TileMatrixSet and return its SupportedCRS
    static std::string parseWmtsTileMatrixSet(rapidxml::xml_node<>* node,
                                              std::vector<osgVerse::TileMatrix>& matrices)
    {
        std::string crs = osgVerse::childText(node, "SupportedCRS");
        bool geographic = osgVerse::isGeographicCrs(crs);
        for (rapidxml::xml_node<>* c = node->first_node(); c; c = c->next_sibling())
        {
            if (!osgVerse::isNode(c, "TileMatrix")) continue;

            osgVerse::TileMatrix m;
            m.id = osgVerse::childText(c, "Identifier");
            double scale = atof(osgVerse::childText(c, "ScaleDenominator").c_str());
            std::istringstream iss(osgVerse::childText(c, "TopLeftCorner"));
            double ox = 0.0, oy = 0.0; iss >> ox >> oy;
            m.tileWidth = atoi(osgVerse::childText(c, "TileWidth").c_str());
            m.tileHeight = atoi(osgVerse::childText(c, "TileHeight").c_str());
            m.matrixWidth = atoi(osgVerse::childText(c, "MatrixWidth").c_str());
            m.matrixHeight = atoi(osgVerse::childText(c, "MatrixHeight").c_str());
            if (m.tileWidth <= 0) m.tileWidth = 256;
            if (m.tileHeight <= 0) m.tileHeight = 256;
            if (m.matrixWidth <= 0) m.matrixWidth = 1;
            if (m.matrixHeight <= 0) m.matrixHeight = 1;

            double cellCrs = scale * WMTS_PIXEL_SIZE;  // scale denominator -> CRS units per pixel
            if (geographic) cellCrs /= METRES_PER_DEGREE;

            if (geographic)
            { m.originX = ox; m.originY = oy; m.cellX = cellCrs; m.cellY = cellCrs; }
            else
            {
                m.originX = osgVerse::crsXToExtent(ox, true);
                m.originY = osgVerse::crsYToExtent(oy, true);
                m.cellX = osgVerse::crsXToExtent(cellCrs, true);
                m.cellY = osgVerse::crsYToExtent(cellCrs, true);
            }
            matrices.push_back(m);
        }
        return crs;
    }

    // "GetEncoding" constraint of a Get operation (RESTful / KVP)
    static std::string getEncodingOf(rapidxml::xml_node<>* getNode)
    {
        rapidxml::xml_node<>* constraint = osgVerse::firstChild(getNode, "Constraint");
        if (osgVerse::attrValue(constraint, "name") != "GetEncoding") return std::string();
        std::vector<std::string> values;
        osgVerse::childValues(osgVerse::firstChild(constraint, "AllowedValues"), "Value", values);
        return values.empty() ? std::string() : osgVerse::trim(values.front());
    }

    bool parseWmts(osgVerse::OgcConfig& config, rapidxml::xml_node<>* root,
                   const std::string& capsUrl, std::string& error) const
    {
        config.type = SERVICE_WMTS;
        if (config.version.empty()) config.version = "1.0.0";
        config.title = osgVerse::childText(osgVerse::firstChild(root, "ServiceIdentification"), "Title");

        rapidxml::xml_node<>* contents = osgVerse::firstChild(root, "Contents");
        if (!contents) { error = "WMTS capabilities has no Contents element"; return false; }

        std::map<std::string, std::vector<osgVerse::TileMatrix>> matrixSets;
        std::map<std::string, std::string> matrixSetCrs;
        std::vector<std::string> matrixSetOrder;
        for (rapidxml::xml_node<>* c = contents->first_node(); c; c = c->next_sibling())
        {
            if (!osgVerse::isNode(c, "TileMatrixSet")) continue;
            std::string id = osgVerse::childText(c, "Identifier");
            std::vector<osgVerse::TileMatrix> matrices;
            std::string crs = parseWmtsTileMatrixSet(c, matrices);
            if (matrices.empty()) continue;
            matrixSets[id] = matrices; matrixSetCrs[id] = crs; matrixSetOrder.push_back(id);
        }
        if (matrixSets.empty()) { error = "WMTS capabilities declares no tile matrix set"; return false; }

        std::vector<WmtsLayerInfo> layers;
        for (rapidxml::xml_node<>* c = contents->first_node(); c; c = c->next_sibling())
        {
            if (!osgVerse::isNode(c, "Layer")) continue;
            WmtsLayerInfo info;
            info.id = osgVerse::childText(c, "Identifier");
            info.title = osgVerse::childText(c, "Title");
            if (info.id.empty()) continue;

            std::vector<std::string> formats; osgVerse::childValues(c, "Format", formats);
            if (!formats.empty()) info.format = formats.front();

            for (rapidxml::xml_node<>* s = c->first_node(); s; s = s->next_sibling())
            {
                if (osgVerse::isNode(s, "Style"))
                {
                    std::string style = osgVerse::childText(s, "Identifier");
                    if (info.style.empty() || osgVerse::isTrue(osgVerse::attrValue(s, "isDefault")))
                        info.style = style;
                }
                else if (osgVerse::isNode(s, "TileMatrixSetLink") && info.tileMatrixSet.empty())
                    info.tileMatrixSet = osgVerse::childText(s, "TileMatrixSet");
                else if (osgVerse::isNode(s, "ResourceURL")
                         && osgVerse::attrValue(s, "resourceType") == "tile" && info.resourceTemplate.empty())
                {
                    info.resourceTemplate = osgVerse::attrValue(s, "template");
                    info.format = osgVerse::attrValue(s, "format");
                }
                else if (osgVerse::isNode(s, "Dimension"))
                {
                    std::string id = osgVerse::childText(s, "Identifier");
                    if (!id.empty()) info.dimensions[id] = osgVerse::childText(s, "Default");
                }
            }
            layers.push_back(info);
        }
        if (layers.empty()) { error = "WMTS capabilities declares no layer"; return false; }

        const WmtsLayerInfo* selected = NULL;
        if (!config.layer.empty())
        {
            for (size_t i = 0; i < layers.size(); ++i)
                if (layers[i].id == osgVerse::trim(config.layer)) { selected = &layers[i]; break; }
            if (!selected)
            {
                error = "layer \"" + config.layer + "\" not found; available:";
                for (size_t i = 0; i < layers.size() && i < 20; ++i) error += " " + layers[i].id;
                return false;
            }
        }
        else { selected = &layers.front(); config.layer = selected->id; }

        if (config.tileMatrixSet.empty()) config.tileMatrixSet = selected->tileMatrixSet;
        if (config.tileMatrixSet.empty() && !matrixSetOrder.empty()) config.tileMatrixSet = matrixSetOrder.front();
        std::map<std::string, std::vector<osgVerse::TileMatrix>>::iterator mit =
            matrixSets.find(config.tileMatrixSet);
        if (mit == matrixSets.end())
        {
            error = "tile matrix set \"" + config.tileMatrixSet + "\" not found; available:";
            for (size_t i = 0; i < matrixSetOrder.size() && i < 20; ++i) error += " " + matrixSetOrder[i];
            return false;
        }

        if (config.format.empty()) config.format = selected->format.empty() ? "image/png" : selected->format;
        if (config.style.empty()) config.style = selected->style;
        config.resourceTemplate = selected->resourceTemplate;
        config.crs = matrixSetCrs[config.tileMatrixSet];
        config.mercator = !osgVerse::isGeographicCrs(config.crs);
        if (!config.mercator && !osgVerse::isWebMercatorCrs(config.crs) && !osgVerse::isGeographicCrs(config.crs))
        {
            error = "unsupported tile matrix set CRS \"" + config.crs
                  + "\" (only CRS84/EPSG:4326 and EPSG:3857 are supported)";
            return false;
        }

        // KVP GetTile endpoint, taken from the operation that advertises "GetEncoding=KVP"
        rapidxml::xml_node<>* operations = osgVerse::firstChild(root, "OperationsMetadata");
        std::string kvpUrl, restUrl;
        for (rapidxml::xml_node<>* op = operations ? operations->first_node() : NULL;
             op; op = op->next_sibling())
        {
            if (!osgVerse::isNode(op, "Operation") || osgVerse::attrValue(op, "name") != "GetTile") continue;
            rapidxml::xml_node<>* http = osgVerse::firstChild(osgVerse::firstChild(op, "DCP"), "HTTP");
            for (rapidxml::xml_node<>* g = http ? http->first_node() : NULL; g; g = g->next_sibling())
            {
                if (!osgVerse::isNode(g, "Get")) continue;
                std::string href = osgVerse::attrValue(g, "href");
                if (href.empty()) continue;
                std::string encoding = osgVerse::toLower(getEncodingOf(g));
                if (encoding.find("kvp") != std::string::npos) { if (kvpUrl.empty()) kvpUrl = href; }
                else if (encoding.find("restful") != std::string::npos)
                    { if (restUrl.empty()) restUrl = href; }
                else if (kvpUrl.empty()) kvpUrl = href;
            }
        }
        if (kvpUrl.empty() && config.resourceTemplate.empty())
        {
            error = "WMTS layer has no RESTful tile template and the service advertises no KVP"
                    " GetTile endpoint (GetEncoding=KVP)";
            return false;
        }
        config.requestUrl = kvpUrl.empty() ? restUrl : kvpUrl;
        if (config.requestUrl.empty()) config.requestUrl = osgVerse::stripQuery(capsUrl);

        config.matrices = mit->second;
        for (size_t i = 0; i < config.matrices.size(); ++i)
        {
            const osgVerse::TileMatrix& m = config.matrices[i];
            if (m.cellX <= 0.0 || m.cellY <= 0.0)
            {
                error = "tile matrix \"" + m.id + "\" has no usable ScaleDenominator";
                return false;
            }
        }
        const osgVerse::TileMatrix& last = config.matrices.back();
        config.extent.set(last.originX, last.originY - last.matrixHeight * last.spanY(),
                          last.originX + last.matrixWidth * last.spanX(), last.originY);
        return true;
    }

    // --------------------------------------------------------------- OGC API JSON
    static std::string findLink(const picojson::value& v, const std::string& rel)
    {
        const picojson::value* links = osgVerse::getMember(v, "links");
        const picojson::array* array = links ? osgVerse::asArray(*links) : NULL;
        if (!array) return std::string();
        for (size_t i = 0; i < array->size(); ++i)
            if (osgVerse::jsonString((*array)[i], "rel") == rel)
                return osgVerse::jsonString((*array)[i], "href");
        return std::string();
    }

    bool fetchJson(const osgVerse::OgcConfig& config, const std::string& url,
                   picojson::value& v, std::string& error) const
    {
        std::string text;
        if (!osgVerse::fetchText(url, config.headers, text, error)) return false;
        if (!osgVerse::parseJson(text, v, error)) { error = url + ": " + error; return false; }
        return true;
    }

    bool parseOgcApiJson(osgVerse::OgcConfig& config, const std::string& rootUrl,
                         const std::string& text, std::string& error) const
    {
        picojson::value landing;
        if (!osgVerse::parseJson(text, landing, error)) return false;

        std::string self = findLink(landing, "self");
        config.apiRoot = config.requestUrl = osgVerse::stripQuery(self.empty() ? rootUrl : self);
        config.title = osgVerse::jsonString(landing, "title");

        std::string collection = config.layer, collectionInfoUrl;
        if (collection.empty())
        {
            picojson::value collections;
            std::string url = osgVerse::appendQuery(config.apiRoot + "/collections", "f=json");
            if (!fetchJson(config, url, collections, error)) return false;

            const picojson::value* items = osgVerse::getMember(collections, "collections");
            const picojson::array* array = items ? osgVerse::asArray(*items) : NULL;
            if (!array || array->empty()) { error = "OGC API has no collection"; return false; }
            collection = osgVerse::jsonString(array->front(), "id");
            config.layer = collection;
        }

        picojson::value collectionInfo;
        std::string infoUrl = config.apiRoot + "/collections/" + collection;
        if (!fetchJson(config, osgVerse::appendQuery(infoUrl, "f=json"), collectionInfo, error))
            return false;

        std::string itemType = osgVerse::toLower(osgVerse::jsonString(collectionInfo, "itemType"));
        bool hasTiles = !findLink(collectionInfo,
                "http://www.opengis.net/def/rel/ogc/1.0/tilesets-vector").empty()
                     || !findLink(collectionInfo,
                "http://www.opengis.net/def/rel/ogc/1.0/tilesets-raster").empty();
        std::string mapLink = findLink(collectionInfo, "http://www.opengis.net/def/rel/ogc/1.0/map");

        // OGC API - Maps: a rendered image of a collection, queried by bbox like WMS
        if (!mapLink.empty() && (config.apiHint == "maps" || (config.apiHint.empty() && !hasTiles)))
        {
            config.type = SERVICE_OGCAPI_MAPS;
            config.requestUrl = osgVerse::stripQuery(mapLink);
            config.mercator = false; config.crs = "CRS84";
            if (config.format.empty()) config.format = "image/png";

            osg::Vec4d bbox(-180.0, -90.0, 180.0, 90.0);
            const picojson::value* extent = osgVerse::getMember(collectionInfo, "extent");
            const picojson::value* spatial = extent ? osgVerse::getMember(*extent, "spatial") : NULL;
            const picojson::value* boxes = spatial ? osgVerse::getMember(*spatial, "bbox") : NULL;
            const picojson::array* array = boxes ? osgVerse::asArray(*boxes) : NULL;
            if (array && !array->empty() && (*array)[0].is<picojson::array>())
            {
                const picojson::array& box = (*array)[0].get<picojson::array>();
                if (box.size() >= 4)
                    bbox.set(box[0].get<double>(), box[1].get<double>(),
                             box[2].get<double>(), box[3].get<double>());
            }
            bbox[1] = osgVerse::clampValue(bbox[1], -90.0, MERCATOR_MAX_LATITUDE);
            bbox[3] = osgVerse::clampValue(bbox[3], -MERCATOR_MAX_LATITUDE, 90.0);
            config.extent = bbox;

            int maxLevel = (config.maxLevel < 0) ? 17 : config.maxLevel;
            double width = bbox[2] - bbox[0], height = bbox[3] - bbox[1];
            for (int l = 0; l <= maxLevel; ++l)
            {
                osgVerse::TileMatrix m;
                m.id = std::to_string(l);
                m.matrixWidth = 1 << (l + 1); m.matrixHeight = 1 << l;
                m.tileWidth = m.tileHeight = config.tileSize;
                m.originX = bbox[0]; m.originY = bbox[3];
                m.cellX = width / (m.matrixWidth * (double)m.tileWidth);
                m.cellY = height / (m.matrixHeight * (double)m.tileHeight);
                config.matrices.push_back(m);
            }
            return true;
        }

        // OGC API - Features: items are fetched as GeoJSON and handed to verse_geojson
        bool wantFeatures = (config.apiHint == "features")
                         || (config.apiHint.empty() && !hasTiles && itemType == "feature");
        if (wantFeatures)
        {
            config.type = SERVICE_OGCAPI_FEATURES;
            config.requestUrl = infoUrl + "/items";
            return true;
        }
        if (!hasTiles || config.apiHint == "maps")
        { error = "collection \"" + collection + "\" provides no usable resource for the requested type"; return false; }

        // OGC API - Tiles
        config.type = SERVICE_OGCAPI_TILES;
        std::string tms = config.tileMatrixSet.empty() ? "WebMercatorQuad" : config.tileMatrixSet;
        config.tileMatrixSet = tms;

        picojson::value matrixSet;
        std::string matrixSetUrl = osgVerse::appendQuery(config.apiRoot + "/TileMatrixSets/" + tms, "f=json");
        if (!fetchJson(config, matrixSetUrl, matrixSet, error)) return false;

        config.crs = osgVerse::jsonString(matrixSet, "crs");
        config.mercator = osgVerse::isWebMercatorCrs(config.crs);
        if (!config.mercator && !osgVerse::isGeographicCrs(config.crs))
        { error = "unsupported tile matrix set CRS \"" + config.crs + "\""; return false; }

        const picojson::value* matrices = osgVerse::getMember(matrixSet, "tileMatrices");
        const picojson::array* array = matrices ? osgVerse::asArray(*matrices) : NULL;
        if (!array) { error = "tile matrix set \"" + tms + "\" has no tileMatrices"; return false; }

        for (size_t i = 0; i < array->size(); ++i)
        {
            const picojson::value& v = (*array)[i];
            osgVerse::TileMatrix m;
            m.id = osgVerse::jsonString(v, "id");
            double cell = osgVerse::jsonNumber(v, "cellSize");
            const picojson::value* origin = osgVerse::getMember(v, "pointOfOrigin");
            const picojson::array* point = origin ? osgVerse::asArray(*origin) : NULL;
            if (!point || point->size() < 2 || cell <= 0.0) continue;

            m.originX = (*point)[0].get<double>(); m.originY = (*point)[1].get<double>();
            m.tileWidth = (int)osgVerse::jsonNumber(v, "tileWidth", 256.0);
            m.tileHeight = (int)osgVerse::jsonNumber(v, "tileHeight", 256.0);
            m.matrixWidth = (int)osgVerse::jsonNumber(v, "matrixWidth", 1.0);
            m.matrixHeight = (int)osgVerse::jsonNumber(v, "matrixHeight", 1.0);
            if (config.mercator)
            {
                m.originX = osgVerse::crsXToExtent(m.originX, true);
                m.originY = osgVerse::crsYToExtent(m.originY, true);
                m.cellX = osgVerse::crsXToExtent(cell, true);
                m.cellY = osgVerse::crsYToExtent(cell, true);
            }
            else { m.cellX = cell; m.cellY = cell; }
            config.matrices.push_back(m);
        }
        if (config.matrices.empty()) { error = "no usable tile matrix in \"" + tms + "\""; return false; }
        if (config.format.empty())
        {   // Vector tilesets are rasterised by the verse_mvt plugin (see createTileNode)
            bool vectorTiles = !findLink(collectionInfo,
                "http://www.opengis.net/def/rel/ogc/1.0/tilesets-vector").empty();
            config.format = vectorTiles ? "application/vnd.mapbox-vector-tile" : "image/png";
        }
        return true;
    }

    // Shared post-processing for all service types
    void finalizeConfig(osgVerse::OgcConfig& config) const
    {
        if (config.type == SERVICE_OGCAPI_FEATURES) return;  // no tile pyramid
        if (config.maxLevel < 0 || config.maxLevel >= (int)config.matrices.size())
            config.maxLevel = (int)config.matrices.size() - 1;

        if (config.startLevel < 0)
        {   // Start from the first level that splits the world into several tiles and whose grid
            // matches the covered extent exactly. Some servers (e.g. the GIBS "EPSG4326" sets)
            // declare coarse matrices larger than the world, whose tiles would be cut/squeezed.
            const double tolX = (config.extent[2] - config.extent[0]) * 1e-4;
            const double tolY = (config.extent[3] - config.extent[1]) * 1e-4;
            int exact = -1, fallback = 0;
            for (size_t i = 0; i < config.matrices.size(); ++i)
            {
                const osgVerse::TileMatrix& m = config.matrices[i];
                if (m.matrixWidth < 2 || m.matrixHeight < 2) continue;
                if (fallback == 0) fallback = (int)i;

                bool match = std::fabs(m.originX - config.extent[0]) <= tolX
                          && std::fabs(m.originY - config.extent[3]) <= tolY
                          && std::fabs(m.originX + m.matrixWidth * m.spanX() - config.extent[2]) <= tolX
                          && std::fabs(m.originY - m.matrixHeight * m.spanY() - config.extent[1]) <= tolY;
                if (match) { exact = (int)i; break; }
            }
            config.startLevel = (exact >= 0) ? exact : fallback;
        }
        config.startLevel = osgVerse::clampValue(config.startLevel, 0, config.maxLevel);
        if (config.extent[2] <= config.extent[0] || config.extent[3] <= config.extent[1])
        {   // No layer extent was declared: use the coverage implied by the coarsest matrix
            const osgVerse::TileMatrix& m = config.matrices.front();
            config.extent.set(m.originX, m.originY - m.matrixHeight * m.spanY(),
                              m.originX + m.matrixWidth * m.spanX(), m.originY);
        }
    }

    // ------------------------------------------------------------------ paging tree
    ReadResult createWorld(osgVerse::OgcConfig& config, const Options* options) const
    {
        if (config.type == SERVICE_OGCAPI_FEATURES) return createFeatures(config, options);

        osg::ref_ptr<osg::Group> group = new osg::Group;
        group->setName("OGCWorld:" + config.layer);

        // Root: every tile of the start matrix (matrices are not necessarily 2^z grids)
        const osgVerse::TileMatrix& startMatrix = config.matrices[config.startLevel];
        for (int row = 0; row < startMatrix.matrixHeight; ++row)
            for (int col = 0; col < startMatrix.matrixWidth; ++col)
            {
                osg::ref_ptr<osg::Node> node = createTileNode(
                    config, options, config.startLevel, col, row);
                if (node.valid()) group->addChild(node.get());
            }
        if (group->getNumChildren() == 0)
        {
            OSG_WARN << "[ReaderWriterOGC] No tile could be created for layer " << config.layer << std::endl;
            return ReadResult::FILE_NOT_FOUND;
        }
        return ReadResult(group.get());
    }

    // Add the tiles of "parentLevel + 1" intersecting tile (parentLevel, parentCol, parentRow);
    // a negative parentLevel means "the whole world"
    void addSubTiles(osgVerse::OgcConfig& config, const Options* options, osg::Group* group,
                     int parentLevel, int parentCol, int parentRow) const
    {
        int level = parentLevel + 1;
        if (level > config.maxLevel || level >= (int)config.matrices.size()) return;

        const osgVerse::TileMatrix& m = config.matrices[level];
        int colBegin = 0, colEnd = m.matrixWidth - 1, rowBegin = 0, rowEnd = m.matrixHeight - 1;
        if (parentLevel >= 0 && parentLevel < (int)config.matrices.size())
        {
            double px0, py0, px1, py1;
            config.tileBounds(parentLevel, parentCol, parentRow, px0, py0, px1, py1);
            const double eps = 1e-9;
            colBegin = (int)std::floor((px0 - m.originX) / m.spanX());
            colEnd = (int)std::ceil((px1 - m.originX) / m.spanX() - eps) - 1;
            rowBegin = (int)std::floor((m.originY - py1) / m.spanY());
            rowEnd = (int)std::ceil((m.originY - py0) / m.spanY() - eps) - 1;
            colBegin = osgVerse::clampValue(colBegin, 0, m.matrixWidth - 1);
            colEnd = osgVerse::clampValue(colEnd, colBegin, m.matrixWidth - 1);
            rowBegin = osgVerse::clampValue(rowBegin, 0, m.matrixHeight - 1);
            rowEnd = osgVerse::clampValue(rowEnd, rowBegin, m.matrixHeight - 1);
        }

        int count = (colEnd - colBegin + 1) * (rowEnd - rowBegin + 1);
        if (count > 32)
        {   // Refuse pathological matrix ratios instead of generating a request storm
            OSG_WARN << "[ReaderWriterOGC] Level " << level << " needs " << count
                     << " sub-tiles for one parent, skipped" << std::endl;
            return;
        }

        for (int row = rowBegin; row <= rowEnd; ++row)
            for (int col = colBegin; col <= colEnd; ++col)
            {
                osg::ref_ptr<osg::Node> node = createTileNode(config, options, level, col, row);
                if (node.valid()) group->addChild(node.get());
            }
    }

    osg::Node* createTileNode(osgVerse::OgcConfig& config, const Options* options,
                              int level, int col, int row) const
    {
        double x0, y0, x1, y1; config.tileBounds(level, col, row, x0, y0, x1, y1);
        if (!config.mercator)
        {   // Equirectangular pyramids may overshoot the poles in coarse matrices
            y0 = osgVerse::clampValue(y0, -90.0, 90.0);
            y1 = osgVerse::clampValue(y1, -90.0, 90.0);
        }
        // Coarse matrices may be larger than the covered area (e.g. the GIBS "EPSG4326" sets
        // declare 144 degree tiles at level 1): cut the quad instead of wrapping around the globe
        x0 = osgVerse::clampValue(x0, config.extent[0], config.extent[2]);
        x1 = osgVerse::clampValue(x1, config.extent[0], config.extent[2]);
        y0 = osgVerse::clampValue(y0, config.extent[1], config.extent[3]);
        y1 = osgVerse::clampValue(y1, config.extent[1], config.extent[3]);
        if (y1 <= y0 || x1 <= x0) return NULL;

        std::string url = buildTileUrl(config, level, col, row);
        if (url.empty())
        {
            OSG_WARN << "[ReaderWriterOGC] Cannot build a request URL for level " << level
                     << " tile " << col << "/" << row << std::endl;
            return NULL;
        }

        std::string name = "OGC_" + std::to_string(level) + "_" + std::to_string(col) + "_" + std::to_string(row);
        osg::ref_ptr<TileCallback> tileCB = new TileCallback(config.withGlobeAttr);
        tileCB->setLayerPath(TileCallback::ORTHOPHOTO, url);
        tileCB->setTotalExtent(osg::Vec3d(config.extent[0], config.extent[1], 0.0),
                               osg::Vec3d(config.extent[2], config.extent[3], 1.0));
        tileCB->setTileNumber(col, row, level);
        tileCB->setUseWebMercator(config.mercator);
        tileCB->setFlatten(config.flatten);
        tileCB->setSkirtRatio(config.skirt);
        tileCB->setElevationScale(config.elevationScale);
        tileCB->setBottomLeft(false);
        tileCB->setName(name + "_Callback");

        bool emptyPath = false;
        osg::ref_ptr<osg::Texture> image = tileCB->createLayerImage(
            TileCallback::ORTHOPHOTO, emptyPath, options);
        if (!image.valid() && !emptyPath)
            tileCB->setLayerPathState(TileCallback::ORTHOPHOTO, TileCallback::FAILED);
        tileCB->setLayersDone(true);  // images are requested here (pager thread), not while culling

        osg::Matrix localMatrix;
        osg::Vec3d tileMin(x0, y0, 0.0), tileMax(x1, y1, 1.0);
        osg::ref_ptr<osg::Geometry> geom = tileCB->createTileGeometry(
            localMatrix, (osg::Texture*)NULL, tileMin, tileMax, x1 - x0, y1 - y0);
        if (!geom.valid())
        {
            OSG_WARN << "[ReaderWriterOGC] Failed to create geometry for tile " << name << std::endl;
            return NULL;
        }
        geom->setUseDisplayList(false); geom->setUseVertexBufferObjects(true);
        geom->setName(name + "_Geom");

        if (image.valid())
        {
            image->setClientStorageHint(false);
            image->setUnRefImageDataAfterApply(true);
#if defined(OSG_GLES2_AVAILABLE) || defined(OSG_GLES3_AVAILABLE) || defined(OSG_GL3_AVAILABLE)
            geom->getOrCreateStateSet()->setTextureAttribute(0, image.get());
#else
            geom->getOrCreateStateSet()->setTextureAttributeAndModes(0, image.get());
#endif
            geom->getOrCreateStateSet()->getOrCreateUniform("UvOffset1", osg::Uniform::FLOAT_VEC4)
                ->set(osg::Vec4(0.0f, 0.0f, 1.0f, 1.0f));
        }
        else if (!emptyPath)
            OSG_NOTICE << "[ReaderWriterOGC] No imagery for tile " << name << " (" << url << ")" << std::endl;

        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->addDrawable(geom.get()); geode->setName(name + "_Geode");

        osg::ref_ptr<osg::MatrixTransform> mt = new osg::MatrixTransform;
        mt->setUpdateCallback(tileCB.get()); mt->setName(name);
        mt->addChild(geode.get()); mt->setMatrix(localMatrix);

        osg::ref_ptr<osg::PagedLOD> plod = new osg::PagedLOD;
        plod->setDatabaseOptions(options->cloneOptions());
        plod->addChild(mt.get()); plod->setName(name + "_Lod");
        plod->setFileName(1, "m" + std::to_string(level) + "-" + std::to_string(col)
                            + "-" + std::to_string(row) + ".verse_ogc");
        plod->setRangeMode(osg::LOD::PIXEL_SIZE_ON_SCREEN);
        // Keep the inline tile visible as a fallback while sub-tiles are loading or
        // unavailable, matching osgEarth's parent-tile retention behavior.
        plod->setRange(0, 0.0f, FLT_MAX);
        if (config.flatten)
            plod->setRange(1, 500.0f, FLT_MAX);
        else
            plod->setRange(1, 1000.0f, FLT_MAX);
        return plod.release();
    }

    // ---------------------------------------------------------------- request URLs
    std::string buildTileUrl(const osgVerse::OgcConfig& config, int level, int col, int row) const
    {
        const osgVerse::TileMatrix& m = config.matrices[level];
        double x0, y0, x1, y1; config.tileBounds(level, col, row, x0, y0, x1, y1);

        switch (config.type)
        {
        case SERVICE_WMS:
            {
                double minx = osgVerse::extentXToCrs(x0, config.mercator);
                double maxx = osgVerse::extentXToCrs(x1, config.mercator);
                double miny = osgVerse::extentYToCrs(y0, config.mercator);
                double maxy = osgVerse::extentYToCrs(y1, config.mercator);

                // WMS 1.3.0 with a geographic CRS uses lat/lon axis order, 1.1.1 always lon/lat
                bool latLon = (config.version.find("1.3") == 0) && !config.mercator;
                if (config.axisOrder == "yx") latLon = true;
                else if (config.axisOrder == "xy") latLon = false;

                std::string bbox = latLon
                    ? (osgVerse::numToString(miny) + "," + osgVerse::numToString(minx) + ","
                     + osgVerse::numToString(maxy) + "," + osgVerse::numToString(maxx))
                    : (osgVerse::numToString(minx) + "," + osgVerse::numToString(miny) + ","
                     + osgVerse::numToString(maxx) + "," + osgVerse::numToString(maxy));
                std::string query = "SERVICE=WMS&VERSION=" + config.version + "&REQUEST=GetMap"
                                  + "&LAYERS=" + config.layer + "&STYLES=" + config.style
                                  + "&FORMAT=" + config.format
                                  + "&WIDTH=" + std::to_string(config.tileSize)
                                  + "&HEIGHT=" + std::to_string(config.tileSize)
                                  + "&BBOX=" + bbox;
                query += (config.version.find("1.3") == 0) ? ("&CRS=" + config.crs)
                                                           : ("&SRS=" + config.crs);
                return osgVerse::appendQuery(config.requestUrl, query);
            }
        case SERVICE_WMTS:
            {
                if (!config.resourceTemplate.empty())
                {
                    std::string url = config.resourceTemplate;
                    url = osgVerse::replaceAll(url, "{TileMatrixSet}", config.tileMatrixSet);
                    url = osgVerse::replaceAll(url, "{TileMatrix}", m.id);
                    url = osgVerse::replaceAll(url, "{TileRow}", std::to_string(row));
                    url = osgVerse::replaceAll(url, "{TileCol}", std::to_string(col));
                    url = osgVerse::replaceAll(url, "{Style}", config.style);
                    return substituteDimensions(url, config.dimensions);
                }
                std::string query = "SERVICE=WMTS&REQUEST=GetTile&VERSION=" + config.version
                                  + "&LAYER=" + config.layer + "&STYLE=" + config.style
                                  + "&TILEMATRIXSET=" + config.tileMatrixSet + "&TILEMATRIX=" + m.id
                                  + "&TILEROW=" + std::to_string(row) + "&TILECOL=" + std::to_string(col)
                                  + "&FORMAT=" + config.format;
                std::string dims = dimensionQuery(config.dimensions);
                if (!dims.empty()) query += "&" + dims;
                return osgVerse::appendQuery(config.requestUrl, query);
            }
        case SERVICE_OGCAPI_TILES:
            {
                std::string url = config.apiRoot + "/collections/" + config.layer + "/tiles/"
                                + config.tileMatrixSet + "/" + m.id + "/" + std::to_string(row)
                                + "/" + std::to_string(col);
                return osgVerse::appendQuery(url, "f=" + formatSuffix(config.format));
            }
        case SERVICE_OGCAPI_MAPS:
            {
                std::string bbox = osgVerse::numToString(x0) + "," + osgVerse::numToString(y0) + ","
                                 + osgVerse::numToString(x1) + "," + osgVerse::numToString(y1);
                std::string query = "bbox=" + bbox + "&width=" + std::to_string(config.tileSize)
                                  + "&height=" + std::to_string(config.tileSize)
                                  + "&f=" + formatSuffix(config.format);
                return osgVerse::appendQuery(config.requestUrl, query);
            }
        default: break;
        }
        return std::string();
    }

    static void parseDimensionValues(const std::string& dimensions,
                                     std::map<std::string, std::string>& values)
    {
        if (dimensions.empty()) return;
        std::vector<std::string> parts; osgDB::split(dimensions, parts, ';');
        for (size_t i = 0; i < parts.size(); ++i)
        {
            size_t p = parts[i].find(':');
            if (p == std::string::npos) p = parts[i].find('=');
            if (p == std::string::npos) continue;
            values[osgVerse::trim(parts[i].substr(0, p))] = osgVerse::trim(parts[i].substr(p + 1));
        }
    }

    // Replace {Dimension} / {Dimension?} placeholders of a RESTful WMTS template
    static std::string substituteDimensions(std::string url, const std::string& dimensions)
    {
        std::map<std::string, std::string> values; parseDimensionValues(dimensions, values);
        size_t pos = 0;
        while ((pos = url.find('{', pos)) != std::string::npos)
        {
            size_t end = url.find('}', pos);
            if (end == std::string::npos) break;
            std::string key = url.substr(pos + 1, end - pos - 1);
            if (!key.empty() && key[key.size() - 1] == '?') key = key.substr(0, key.size() - 1);

            std::map<std::string, std::string>::iterator it = values.find(key);
            std::string value = (it != values.end()) ? it->second : std::string("default");
            url.replace(pos, end - pos + 1, value);
            pos += value.size();
        }
        return url;
    }

    static std::string dimensionQuery(const std::string& dimensions)
    {
        std::map<std::string, std::string> values; parseDimensionValues(dimensions, values);
        std::string query;
        for (std::map<std::string, std::string>::iterator it = values.begin(); it != values.end(); ++it)
            query += (query.empty() ? "" : "&") + it->first + "=" + it->second;
        return query;
    }

    static std::string formatSuffix(const std::string& format)
    {
        std::string f = osgVerse::toLower(format);
        if (f.find("jpeg") != std::string::npos || f.find("jpg") != std::string::npos) return "jpeg";
        if (f.find("png") != std::string::npos) return "png";
        if (f.find("tiff") != std::string::npos || f.find("geotiff") != std::string::npos) return "tiff";
        if (f.find("webp") != std::string::npos) return "webp";
        if (f.find("svg") != std::string::npos) return "svg";
        if (f.find("mvt") != std::string::npos || f.find("pbf") != std::string::npos
            || f.find("protobuf") != std::string::npos
            || f.find("mapbox-vector-tile") != std::string::npos) return "mvt";
        return "png";
    }

    // ---------------------------------------------------------------- feature data
    ReadResult createFeatures(osgVerse::OgcConfig& config, const Options* options) const
    {
        std::string bbox = osgVerse::getOption(options, "BBox");
        std::string limit = osgVerse::getOption(options, "Limit");
        if (limit.empty()) limit = "1000";

        std::string query = "f=json&limit=" + limit;
        if (!bbox.empty()) query += "&bbox=" + bbox;
        std::string url = osgVerse::appendQuery(config.requestUrl, query);

        std::string text, error;
        if (!osgVerse::fetchText(url, config.headers, text, error))
        {
            OSG_WARN << "[ReaderWriterOGC] Failed to read features: " << error << std::endl;
            return ReadResult::FILE_NOT_FOUND;
        }
        if (config.debug) OSG_NOTICE << "[ReaderWriterOGC] Features: " << url << std::endl;

        osg::ref_ptr<osgDB::ReaderWriter> rw =
            osgDB::Registry::instance()->getReaderWriterForExtension("verse_geojson");
        if (!rw.valid()) rw = osgDB::Registry::instance()->getReaderWriterForExtension("geojson");
        if (!rw.valid())
        {
            OSG_WARN << "[ReaderWriterOGC] verse_geojson plugin is required for feature services" << std::endl;
            return ReadResult::FILE_NOT_HANDLED;
        }

        std::istringstream iss(text);
        osg::ref_ptr<osgDB::Options> lOptions = options->cloneOptions();
        ReadResult result = rw->readNode(iss, lOptions.get());
        if (result.validNode()) result.getNode()->setName("OGCCollection:" + config.layer);
        return result;
    }

    void printConfig(const osgVerse::OgcConfig& config) const
    {
        static const char* types[] = { "unknown", "WMS", "WMTS", "OGC API Tiles",
                                       "OGC API Maps", "OGC API Features" };
        OSG_NOTICE << "[ReaderWriterOGC] Service: " << types[config.type]
                   << (config.version.empty() ? "" : (" v" + config.version))
                   << " (\"" << config.title << "\")" << std::endl
                   << "  layer=" << config.layer << " crs=" << config.crs << std::endl;
        if (config.type == SERVICE_OGCAPI_FEATURES)
        { OSG_NOTICE << "  items URL: " << config.requestUrl << std::endl; return; }

        OSG_NOTICE << "  mercator=" << (config.mercator ? 1 : 0) << " format=" << config.format
                   << " matrices=" << config.matrices.size() << " levels=" << config.startLevel
                   << ".." << config.maxLevel << " extent=(" << config.extent[0] << ", "
                   << config.extent[1] << ") - (" << config.extent[2] << ", " << config.extent[3] << ")"
                   << std::endl;
        if (config.matrices.empty()) return;

        const osgVerse::TileMatrix& m = config.matrices[config.startLevel];
        OSG_NOTICE << "  start matrix \"" << m.id << "\": " << m.matrixWidth << "x" << m.matrixHeight
                   << " tiles of " << m.tileWidth << "x" << m.tileHeight << " px, origin=("
                   << m.originX << ", " << m.originY << ")" << std::endl
                   << "  sample URL: " << buildTileUrl(config, config.startLevel, 0, 0) << std::endl;
    }
};

// Now register with Registry to instantiate the above reader/writer.
REGISTER_OSGPLUGIN(verse_ogc, ReaderWriterOGC)
