#include <osg/io_utils>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/ReadFile>
#include <osgDB/Registry>
#include <sqlite3.h>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <readerwriter/Utilities.h>

// GeoPackage (OGC 12-128r17) feature reader.
//
// A .gpkg file is an SQLite database with a few metadata tables. Instead of duplicating the
// feature drawing code, this reader converts the selected table into a GeoJSON FeatureCollection
// in memory and hands it to the "verse_geojson" plugin, which already builds points / polylines /
// polygons, applies the material symbols and stores the properties as user data.
//
// Usage:
//   osgviewer D:/data/Beijing.gpkg                       (extension alias, see globalInitialize())
//   osgviewer D:/data/Beijing.gpkg.verse_gpkg            (pseudo extension, works with osgconv)
//   osgviewer D:/data/Beijing.gpkg.verse_gpkg -O "Layer=points Limit=2000"
//
// Tables are discovered through "gpkg_contents" (data_type = 'features'); the geometry column
// comes from "gpkg_geometry_columns". Geometry blobs carry a "GP" header + optional envelope in
// front of a WKB geometry (ISO types, Z/M flags and the EWKB SRID flag are all handled). EPSG:4326
// and CRS84 pass through, EPSG:3857 is converted to degrees; other SRS ids are kept as-is with a
// warning (the GeoJSON plugin always treats coordinates as longitude/latitude).

namespace osgVerse
{
namespace
{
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
        for (size_t i = 0; i < s.size(); ++i) s[i] = (char)std::tolower((unsigned char)s[i]);
        return s;
    }

    bool toBool(const std::string& s, bool defValue = false)
    {
        std::string v = toLower(trim(s));
        if (v.empty()) return defValue;
        return !(v == "0" || v == "false" || v == "no" || v == "off");
    }

    std::string toNumber(double v)
    {
        if (!(v == v)) return "0";  // NaN: GeoJSON has no representation, use 0
        char buf[64]; std::snprintf(buf, sizeof(buf), "%.10g", v);
        return std::string(buf);
    }

    std::string escapeJson(const std::string& s)
    {
        std::string out; out.reserve(s.size() + 8);
        for (size_t i = 0; i < s.size(); ++i)
        {
            unsigned char c = (unsigned char)s[i];
            switch (c)
            {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20)
                {
                    char buf[8]; std::snprintf(buf, sizeof(buf), "\\u%04x", c); out += buf;
                }
                else out += (char)c;
                break;
            }
        }
        return out;
    }

    // ---------------------------------------------------------------- WKB -> GeoJSON
    static const double WEB_MERCATOR_RADIUS = 6378137.0;

    struct WkbReader
    {
        const unsigned char* data; size_t size, pos; bool little;

        WkbReader(const unsigned char* d, size_t s, bool le) : data(d), size(s), pos(0), little(le) {}

        bool readUInt32(unsigned int& v)
        {
            if (pos + 4 > size) return false;
            if (little)
                v = (unsigned int)data[pos] | ((unsigned int)data[pos + 1] << 8)
                  | ((unsigned int)data[pos + 2] << 16) | ((unsigned int)data[pos + 3] << 24);
            else
                v = ((unsigned int)data[pos] << 24) | ((unsigned int)data[pos + 1] << 16)
                  | ((unsigned int)data[pos + 2] << 8) | (unsigned int)data[pos + 3];
            pos += 4; return true;
        }

        bool readDouble(double& v)
        {
            if (pos + 8 > size) return false;
            unsigned char bytes[8];
            if (little) std::memcpy(bytes, data + pos, 8);
            else for (int i = 0; i < 8; ++i) bytes[i] = data[pos + 7 - i];
            std::memcpy(&v, bytes, 8); pos += 8; return true;
        }

        // One coordinate tuple, with optional Z / M values which GeoJSON does not need here
        bool readPoint(std::string& out, bool hasZ, bool hasM, bool convert3857)
        {
            double x = 0.0, y = 0.0, z = 0.0, m = 0.0;
            if (!readDouble(x) || !readDouble(y)) return false;
            if (hasZ && !readDouble(z)) return false;
            if (hasM && !readDouble(m)) return false;

            if (convert3857)
            {   // Spherical mercator metres -> longitude/latitude degrees
                double lon = x / WEB_MERCATOR_RADIUS;
                double lat = 2.0 * std::atan(std::exp(y / WEB_MERCATOR_RADIUS)) - 3.14159265358979323846 * 0.5;
                x = lon * 57.29577951308232; y = lat * 57.29577951308232;
            }
            out += "[" + toNumber(x) + "," + toNumber(y) + "]";
            return true;
        }
    };

    bool readWkbPoint(WkbReader& r, std::string& out, bool hasZ, bool hasM, bool mercator)
    { return r.readPoint(out, hasZ, hasM, mercator); }

    bool readWkbPointArray(WkbReader& r, unsigned int count, std::string& out,
                           bool hasZ, bool hasM, bool mercator)
    {
        out += "[";
        for (unsigned int i = 0; i < count; ++i)
        {
            if (i > 0) out += ",";
            if (!r.readPoint(out, hasZ, hasM, mercator)) return false;
        }
        out += "]"; return true;
    }

    bool readWkbRingList(WkbReader& r, unsigned int ringCount, std::string& out,
                         bool hasZ, bool hasM, bool mercator)
    {
        out += "[";
        for (unsigned int i = 0; i < ringCount; ++i)
        {
            unsigned int points = 0;
            if (!r.readUInt32(points)) return false;
            if (i > 0) out += ",";
            if (!readWkbPointArray(r, points, out, hasZ, hasM, mercator)) return false;
        }
        out += "]"; return true;
    }

    // Read one WKB geometry at the current position; appends a GeoJSON geometry object
    bool readWkbGeometry(WkbReader& r, std::string& out, bool mercator, std::string& error);

    bool readWkbMultiPart(WkbReader& r, unsigned int count, const char* itemType,
                          std::string& out, bool mercator, std::string& error)
    {
        out += "{\"type\":\"" + std::string(itemType) + "\",\"coordinates\":[";
        for (unsigned int i = 0; i < count; ++i)
        {
            std::string part;
            if (!readWkbGeometry(r, part, mercator, error)) return false;
            // Nested parts are full geometry objects: keep only their coordinates
            size_t begin = part.find("\"coordinates\":");
            if (begin == std::string::npos) { error = "nested WKB part has no coordinates"; return false; }
            begin = part.find('[', begin);
            size_t end = part.rfind(']');
            if (begin == std::string::npos || end == std::string::npos || end < begin)
            { error = "malformed nested WKB part"; return false; }
            if (i > 0) out += ",";
            out += part.substr(begin, end - begin + 1);
        }
        out += "]}"; return true;
    }

    bool readWkbGeometry(WkbReader& r, std::string& out, bool mercator, std::string& error)
    {
        unsigned char order = 0;
        if (r.pos + 1 > r.size) { error = "truncated WKB"; return false; }
        order = r.data[r.pos++]; r.little = (order == 1);

        unsigned int rawType = 0;
        if (!r.readUInt32(rawType)) { error = "truncated WKB type"; return false; }

        bool hasZ = (rawType & 0x80000000u) != 0, hasM = (rawType & 0x40000000u) != 0;
        bool hasSrid = (rawType & 0x20000000u) != 0;
        unsigned int type = rawType & 0x0FFFFFFFu;
        if (hasSrid) { unsigned int srid = 0; if (!r.readUInt32(srid)) { error = "truncated WKB SRID"; return false; } }
        if (type > 1000) { type -= 1000; hasZ = true; }  // old PostGIS style (1xxx = Z, 2xxx = M, 3xxx = ZM)

        switch (type)
        {
        case 1:  // Point
            out += "{\"type\":\"Point\",\"coordinates\":";
            if (!readWkbPoint(r, out, hasZ, hasM, mercator)) { error = "truncated WKB point"; return false; }
            out += "}"; return true;
        case 2:  // LineString
            {
                unsigned int count = 0;
                if (!r.readUInt32(count)) { error = "truncated WKB linestring"; return false; }
                out += "{\"type\":\"LineString\",\"coordinates\":";
                if (!readWkbPointArray(r, count, out, hasZ, hasM, mercator))
                { error = "truncated WKB linestring points"; return false; }
                out += "}"; return true;
            }
        case 3:  // Polygon
            {
                unsigned int count = 0;
                if (!r.readUInt32(count)) { error = "truncated WKB polygon"; return false; }
                out += "{\"type\":\"Polygon\",\"coordinates\":";
                if (!readWkbRingList(r, count, out, hasZ, hasM, mercator))
                { error = "truncated WKB polygon rings"; return false; }
                out += "}"; return true;
            }
        case 4:  // MultiPoint
            {
                unsigned int count = 0;
                if (!r.readUInt32(count)) { error = "truncated WKB multipoint"; return false; }
                return readWkbMultiPart(r, count, "MultiPoint", out, mercator, error);
            }
        case 5:  // MultiLineString
            {
                unsigned int count = 0;
                if (!r.readUInt32(count)) { error = "truncated WKB multilinestring"; return false; }
                return readWkbMultiPart(r, count, "MultiLineString", out, mercator, error);
            }
        case 6:  // MultiPolygon
            {
                unsigned int count = 0;
                if (!r.readUInt32(count)) { error = "truncated WKB multipolygon"; return false; }
                return readWkbMultiPart(r, count, "MultiPolygon", out, mercator, error);
            }
        default:
            error = "unsupported WKB geometry type " + std::to_string(type);
            return false;
        }
    }

    // GeoPackage geometry blob: "GP" + version + flags + srs_id [+ envelope] + WKB
    bool decodeGpkgGeometry(const unsigned char* blob, size_t size, int& srsId,
                            std::string& json, std::string& error)
    {
        json.clear();
        if (!blob || size < 8) { error = "empty geometry blob"; return false; }
        if (blob[0] != 'G' || blob[1] != 'P') { error = "missing GP header"; return false; }
        unsigned char flags = blob[3];
        bool little = (flags & 0x01) != 0, isEmpty = (flags & 0x10) != 0;
        int envelopeType = (flags >> 1) & 0x07;

        size_t headerSize = 8;  // magic(2) + version(1) + flags(1) + srs_id(4)
        switch (envelopeType)
        {
        case 0: break;
        case 1: headerSize += 32; break;  // XY
        case 2: case 3: headerSize += 48; break;  // XYZ / XYM
        case 4: headerSize += 64; break;  // XYZM
        default: error = "unknown envelope type"; return false;
        }
        if (size < headerSize) { error = "truncated geometry header"; return false; }

        const unsigned char* srsPtr = blob + 4;
        if (little)
            srsId = (int)((unsigned int)srsPtr[0] | ((unsigned int)srsPtr[1] << 8)
                        | ((unsigned int)srsPtr[2] << 16) | ((unsigned int)srsPtr[3] << 24));
        else
            srsId = (int)(((unsigned int)srsPtr[0] << 24) | ((unsigned int)srsPtr[1] << 16)
                        | ((unsigned int)srsPtr[2] << 8) | (unsigned int)srsPtr[3]);

        if (isEmpty) { json = "null"; return true; }  // a feature without geometry
        bool mercator = (srsId == 3857 || srsId == 900913 || srsId == 3785);
        WkbReader reader(blob + headerSize, size - headerSize, true);
        return readWkbGeometry(reader, json, mercator, error);
    }

    // ---------------------------------------------------------------- SQLite helpers
    struct Database
    {
        sqlite3* db;
        Database() : db(NULL) {}
        ~Database() { if (db) sqlite3_close(db); }

        bool open(const std::string& fileName)
        {
            int flags = SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX;
            return sqlite3_open_v2(fileName.c_str(), &db, flags, NULL) == SQLITE_OK && db != NULL;
        }

        sqlite3_stmt* prepare(const std::string& sql)
        {
            sqlite3_stmt* stmt = NULL;
            if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, NULL) != SQLITE_OK) return NULL;
            return stmt;
        }
    };

    std::vector<std::string> listFeatureTables(Database& db)
    {
        std::vector<std::string> tables;
        sqlite3_stmt* stmt = db.prepare(
            "SELECT table_name FROM gpkg_contents WHERE lower(data_type)='features' ORDER BY table_name");
        if (!stmt) return tables;
        while (sqlite3_step(stmt) == SQLITE_ROW)
        {
            const unsigned char* name = sqlite3_column_text(stmt, 0);
            if (name) tables.push_back((const char*)name);
        }
        sqlite3_finalize(stmt); return tables;
    }

    // Fallback when gpkg_geometry_columns is absent: the first BLOB column of the table
    std::string findBlobColumn(Database& db, const std::string& table)
    {
        sqlite3_stmt* stmt = db.prepare("PRAGMA table_info(\"" + table + "\")");
        if (!stmt) return std::string();
        std::string column;
        while (sqlite3_step(stmt) == SQLITE_ROW)
        {
            const unsigned char* name = sqlite3_column_text(stmt, 1);
            const unsigned char* type = sqlite3_column_text(stmt, 2);
            if (name && type && osgVerse::toLower((const char*)type) == "blob")
                { column = (const char*)name; break; }
        }
        sqlite3_finalize(stmt); return column;
    }

    std::string findGeometryColumn(Database& db, const std::string& table)
    {
        sqlite3_stmt* stmt = db.prepare(
            "SELECT column_name FROM gpkg_geometry_columns WHERE lower(table_name)=lower(?)");
        if (!stmt) return std::string();
        sqlite3_bind_text(stmt, 1, table.c_str(), -1, SQLITE_TRANSIENT);
        std::string column;
        if (sqlite3_step(stmt) == SQLITE_ROW)
        {
            const unsigned char* name = sqlite3_column_text(stmt, 0);
            if (name) column = (const char*)name;
        }
        sqlite3_finalize(stmt); return column;
    }
}
}

class ReaderWriterGPKG : public osgDB::ReaderWriter
{
public:
    ReaderWriterGPKG()
    {
        supportsExtension("gpkg", "OGC GeoPackage feature data (SQLite container)");
        supportsExtension("verse_gpkg", "osgVerse pseudo-loader for GeoPackage feature data");
        supportsOption("Layer", "Feature table name: default is the first table in gpkg_contents");
        supportsOption("Limit", "Maximum number of features to read: default 5000");
        supportsOption("Debug", "Print the selected table and the decoded feature count: default 0");
        supportsOption("DumpJson", "Write the generated GeoJSON to this file (useful for debugging)");
        supportsOption("ECEF", "Convert output geometry to ECEF (EPSG:4978) via the GeoJSON plugin, assuming WGS84 lon/lat. readNode only: default 0");
    }

    virtual const char* className() const
    { return "[osgVerse] GeoPackage feature reader"; }

    virtual ReadResult readNode(const std::string& path, const Options* options) const
    {
        std::string ext = osgDB::getLowerCaseFileExtension(path);
        if (!acceptsExtension(ext)) return ReadResult::FILE_NOT_HANDLED;

        std::string fileName = (ext == "verse_gpkg") ? osgDB::getNameLessExtension(path) : path;
        bool debug = osgVerse::toBool(options ? options->getPluginStringData("Debug") : "");
        std::string table = options ? osgVerse::trim(options->getPluginStringData("Layer")) : "";
        std::string limitStr = options ? options->getPluginStringData("Limit") : "";
        int limit = limitStr.empty() ? 5000 : atoi(limitStr.c_str());
        if (limit <= 0) limit = 5000;

        osgVerse::Database db;
        if (!db.open(fileName))
        {
            OSG_WARN << "[ReaderWriterGPKG] Cannot open \"" << fileName << "\" as an SQLite database"
                     << std::endl;
            return ReadResult::FILE_NOT_FOUND;
        }

        std::vector<std::string> tables = osgVerse::listFeatureTables(db);
        if (tables.empty())
        {
            OSG_WARN << "[ReaderWriterGPKG] \"" << fileName
                     << "\" has no feature table in gpkg_contents" << std::endl;
            return ReadResult::FILE_NOT_FOUND;
        }

        std::string selected = table;
        if (selected.empty())
        {
            for (size_t i = 0; i < tables.size(); ++i)
                if (osgVerse::toLower(tables[i]) == osgVerse::toLower(osgDB::getStrippedName(fileName)))
                    { selected = tables[i]; break; }
            if (selected.empty()) selected = tables.front();
        }
        else
        {
            bool found = false;
            for (size_t i = 0; i < tables.size(); ++i)
                if (osgVerse::toLower(tables[i]) == osgVerse::toLower(table)) { found = true; break; }
            if (!found)
            {
                std::string available;
                for (size_t i = 0; i < tables.size() && i < 20; ++i) available += " " + tables[i];
                OSG_WARN << "[ReaderWriterGPKG] Table \"" << table << "\" not found; available:"
                         << available << std::endl;
                return ReadResult::FILE_NOT_FOUND;
            }
        }

        std::string geomColumn = osgVerse::findGeometryColumn(db, selected);
        if (geomColumn.empty()) geomColumn = osgVerse::findBlobColumn(db, selected);

        // Read every row and convert it into a GeoJSON feature
        std::string sql = "SELECT * FROM \"" + selected + "\" LIMIT " + std::to_string(limit);
        sqlite3_stmt* stmt = db.prepare(sql);
        if (!stmt)
        {
            OSG_WARN << "[ReaderWriterGPKG] Failed to query table \"" << selected << "\"" << std::endl;
            return ReadResult::FILE_NOT_FOUND;
        }

        int geomIndex = -1, numColumns = sqlite3_column_count(stmt);
        for (int i = 0; i < numColumns; ++i)
        {
            const char* name = sqlite3_column_name(stmt, i);
            if (name && osgVerse::toLower(name) == osgVerse::toLower(geomColumn)) geomIndex = i;
        }

        std::ostringstream json;
        json << "{\"type\":\"FeatureCollection\",\"features\":[";
        int features = 0, skipped = 0, srsId = 0;
        std::string decodeError;

        while (sqlite3_step(stmt) == SQLITE_ROW)
        {
            std::string geometry;
            if (geomIndex >= 0 && sqlite3_column_type(stmt, geomIndex) == SQLITE_BLOB)
            {
                const unsigned char* blob =
                    (const unsigned char*)sqlite3_column_blob(stmt, geomIndex);
                int blobSize = sqlite3_column_bytes(stmt, geomIndex);
                if (!osgVerse::decodeGpkgGeometry(blob, (size_t)blobSize, srsId, geometry, decodeError))
                {
                    ++skipped; continue;
                }
            }
            if (geometry.empty()) geometry = "null";  // attribute row or empty geometry

            if (features > 0) json << ",";
            json << "{\"type\":\"Feature\",\"properties\":{";
            bool firstProperty = true;
            for (int i = 0; i < numColumns; ++i)
            {
                if (i == geomIndex) continue;
                const char* name = sqlite3_column_name(stmt, i);
                if (!name) continue;
                if (!firstProperty) json << ","; firstProperty = false;

                json << "\"" << osgVerse::escapeJson(name) << "\":";
                switch (sqlite3_column_type(stmt, i))
                {
                case SQLITE_INTEGER:
                    json << sqlite3_column_int64(stmt, i); break;
                case SQLITE_FLOAT:
                    json << osgVerse::toNumber(sqlite3_column_double(stmt, i)); break;
                case SQLITE_NULL:
                    json << "null"; break;
                case SQLITE_BLOB:
                    json << "\"<blob " << sqlite3_column_bytes(stmt, i) << " bytes>\""; break;
                default:
                    {
                        const unsigned char* text = sqlite3_column_text(stmt, i);
                        json << "\"" << osgVerse::escapeJson(text ? (const char*)text : "") << "\"";
                    }
                }
            }
            json << "},\"geometry\":" << geometry << "}";
            ++features;
        }
        sqlite3_finalize(stmt);
        json << "]}";

        if (features == 0)
        {
            OSG_WARN << "[ReaderWriterGPKG] Table \"" << selected << "\" has no readable feature"
                     << (skipped > 0 ? (" (" + std::to_string(skipped) + " skipped: " + decodeError + ")") : "")
                     << std::endl;
            return ReadResult::FILE_NOT_FOUND;
        }

        if (debug)
        {
            OSG_NOTICE << "[ReaderWriterGPKG] " << osgDB::getSimpleFileName(fileName)
                       << ": table=" << selected << " features=" << features
                       << " skipped=" << skipped << " srs=" << srsId
                       << (srsId != 4326 && srsId != 0 && srsId != 3857 ? " (coordinates not reprojected)" : "")
                       << std::endl;
        }
        if (srsId != 4326 && srsId != 0 && srsId != 3857)
            OSG_WARN << "[ReaderWriterGPKG] SRS " << srsId
                     << " is not supported yet, coordinates are treated as longitude/latitude"
                     << std::endl;

        std::string dumpFile = options ? options->getPluginStringData("DumpJson") : "";
        if (!dumpFile.empty())
        {
            std::ofstream fout(dumpFile.c_str(), std::ios::out | std::ios::binary);
            if (fout) fout << json.str();
            if (!fout) OSG_WARN << "[ReaderWriterGPKG] Failed to write " << dumpFile << std::endl;
        }

        // Hand the FeatureCollection to the GeoJSON plugin, which builds the actual geometry
        osg::ref_ptr<osgDB::ReaderWriter> rw =
            osgDB::Registry::instance()->getReaderWriterForExtension("verse_geojson");
        if (!rw.valid()) rw = osgDB::Registry::instance()->getReaderWriterForExtension("geojson");
        if (!rw.valid())
        {
            OSG_WARN << "[ReaderWriterGPKG] verse_geojson plugin is required to draw features" << std::endl;
            return ReadResult::FILE_NOT_HANDLED;
        }

        std::istringstream iss(json.str());
        osg::ref_ptr<osgDB::Options> lOptions =
            options ? options->cloneOptions() : new osgDB::Options;
        lOptions->setPluginStringData("Layer", selected);
        ReadResult result = rw->readNode(iss, lOptions.get());
        if (result.validNode()) result.getNode()->setName("GPKG:" + selected);
        return result;
    }
};

// Now register with Registry to instantiate the above reader/writer.
REGISTER_OSGPLUGIN(verse_gpkg, ReaderWriterGPKG)
