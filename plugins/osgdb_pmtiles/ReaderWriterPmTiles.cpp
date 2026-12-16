#include <osg/io_utils>
#include <osg/ValueObject>
#include <osg/Geometry>
#include <osg/MatrixTransform>
#include <osg/PagedLOD>
#include <osg/Texture2D>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/Registry>
#include <osgDB/Archive>
#include <cmath>
#include <functional>
#include <mutex>
#include <pmtiles.hpp>
#include <picojson.h>
#include <readerwriter/Utilities.h>
#include <readerwriter/FeatureDefinition.h>

// Reader/writer for the PMTiles v3 single-file tile archive format
// (https://github.com/protomaps/PMTiles), supporting raster tiles
// (PNG/JPEG/WEBP/AVIF), vector tiles (MVT, MLT) and any other tile type
// that an existing plugin can handle.
//
// Reading:
//   osgviewer pmtiles://D:/data/x.pmtiles/0-0-x            # full pyramid via DatabasePager
//   osgviewer D:/data/x.pmtiles/0-0-x.verse_pmtiles        # the same, using a pseudo-extension
//   osgconv pmtiles://D:/data/x.pmtiles/3-5-2.png out.png  # read one raster tile
//   TileCallback layer path: pmtiles://D:/data/x.pmtiles/{z}-{x}-{y}.png
//
//   Key format: <z>-<x>-<y> (zoom first, the same as mbtiles), or <a>-<b>-x meaning
//   "the root tile (0-0-0)"; a numeric key passed to readNode() returns a group of
//   PagedLODs covering all 4 sub-tiles of that tile, so the pyramid pages in lazily.
//   Sparse vector pyramids (missing parents) are handled by keeping an empty
//   placeholder tile and still paging its children.
//
// Writing:
//   osgDB::Registry::openArchive("pmtiles://D:/out.pmtiles", CREATE) then
//   archive->writeImage(img, "0-0-0.png") ...; archive->close() finalizes the archive.
//   Individual tiles may also be written directly (state is buffered until close,
//   or until an options with plugin data "CommitPmTiles=1" is seen).

enum PmObjectType { OBJECT, ARCHIVE, IMAGE, HEIGHTFIELD, NODE, SHADER };

static const double MERCATOR_R = 6378137.0;

static double tileYToLat(double y, double z)
{
    double n = std::pow(2.0, z);
    double lat = std::atan(std::sinh(3.14159265358979323 * (1.0 - 2.0 * y / n)));
    return lat * 180.0 / 3.14159265358979323;
}

static double latToMercatorY(double lat)
{
    return MERCATOR_R * std::log(std::tan(0.7853981633974483 + lat * 0.008726646259971647));
}

static double lonToMercatorX(double lon)
{
    return MERCATOR_R * lon * 0.017453292519943295;
}

// GZIP helpers on top of CompressAuxiliary (which provides gzip inflate only;
// gzip deflate was added to CompressAuxiliary::compress for writing archives)
static std::string gzipDecompress(const std::string& in)
{
    if (in.empty()) return in;
    osg::ref_ptr<osg::Referenced> handle = osgVerse::CompressAuxiliary::createHandle(
        osgVerse::CompressAuxiliary::GZ, (unsigned char*)const_cast<char*>(in.data()), in.size());
    if (!handle) { OSG_WARN << "[pmtiles] gzip handle failed (in=" << in.size() << ")" << std::endl; return std::string(); }
    std::vector<unsigned char> out = osgVerse::CompressAuxiliary::extract(handle.get(), "");
    osgVerse::CompressAuxiliary::destroyHandle(handle.get());
    OSG_DEBUG << "[pmtiles] gzip: " << in.size() << " -> " << out.size() << " bytes" << std::endl;
    return out.empty() ? std::string() : std::string((const char*)out.data(), out.size());
}

static std::string gzipCompress(const std::string& in)
{
    if (in.empty()) return in;
    osg::ref_ptr<osg::Referenced> handle =
        osgVerse::CompressAuxiliary::createHandle(osgVerse::CompressAuxiliary::GZ);
    if (!handle) return in;
    std::vector<unsigned char> raw(in.begin(), in.end());
    std::vector<unsigned char> out = osgVerse::CompressAuxiliary::compress(handle.get(), raw);
    osgVerse::CompressAuxiliary::destroyHandle(handle.get());
    return out.empty() ? in : std::string((const char*)out.data(), out.size());
}

static std::string tileTypeToExt(uint8_t type)
{
    switch (type)
    {
    case pmtiles::TILETYPE_MVT: return "mvt";
    case pmtiles::TILETYPE_PNG: return "png";
    case pmtiles::TILETYPE_JPEG: return "jpg";
    case pmtiles::TILETYPE_WEBP: return "webp";
    case pmtiles::TILETYPE_AVIF: return "avif";
    case pmtiles::TILETYPE_MLT: return "mlt";
    default: return "";
    }
}

static uint8_t extToTileType(const std::string& ext)
{
    std::string e = osgDB::convertToLowerCase(ext);
    if (e == "png") return pmtiles::TILETYPE_PNG;
    if (e == "jpg" || e == "jpeg") return pmtiles::TILETYPE_JPEG;
    if (e == "webp") return pmtiles::TILETYPE_WEBP;
    if (e == "avif") return pmtiles::TILETYPE_AVIF;
    if (e == "mlt") return pmtiles::TILETYPE_MLT;
    if (e == "mvt" || e == "pbf") return pmtiles::TILETYPE_MVT;
    return pmtiles::TILETYPE_UNKNOWN;  // osgb/ive/... custom containers handled by delegation
}

///////////////////////////////////////////////////////////////////////////////

// A streamed PMTiles archive: only the header and directories are kept in
// memory, tile data is read on demand, so multi-GB archives are supported
struct PmTilesFile : public osg::Referenced
{
    std::ifstream fin;
    pmtiles::headerv3 header;
    std::vector<pmtiles::entryv3> rootEntries;
    bool rootLoaded;
    std::mutex mtx;

    PmTilesFile() : rootLoaded(false) { memset(&header, 0, sizeof(header)); }

    bool open(const std::string& path)
    {
        fin.open(path, std::ios::in | std::ios::binary);
        if (!fin) { OSG_WARN << "[pmtiles] Unable to open archive: " << path << std::endl; return false; }
        std::string head; head.resize(127);
        fin.read(&head[0], 127);
        if (fin.gcount() != 127) { OSG_WARN << "[pmtiles] Archive too small: " << path << std::endl; return false; }
        try { header = pmtiles::deserialize_header(head); }
        catch (const std::exception& e)
        { OSG_WARN << "[pmtiles] Bad header of " << path << ": " << e.what() << std::endl; return false; }
        rootLoaded = false; return true;
    }

    bool readAt(uint64_t offset, uint64_t length, std::string& data)
    {
        if (length == 0 || length > 512u * 1024u * 1024u) return false;
        fin.clear(); fin.seekg((std::streamoff)offset, std::ios::beg);
        data.resize((size_t)length);
        fin.read(&data[0], (std::streamsize)length);
        return fin.gcount() == (std::streamsize)length;
    }

    std::string decompressInternal(const std::string& s, uint8_t comp)
    {
        if (comp == pmtiles::COMPRESSION_NONE || s.empty()) return s;
        if (comp == pmtiles::COMPRESSION_GZIP) return gzipDecompress(s);
        OSG_WARN << "[pmtiles] Unsupported internal compression " << (int)comp << std::endl;
        return std::string();
    }

    bool loadRootEntries()
    {
        if (rootLoaded) return true;
        std::string dir;
        if (!readAt(header.root_dir_offset, header.root_dir_bytes, dir))
        { OSG_WARN << "[pmtiles] Failed to read root dir @" << (unsigned long long)header.root_dir_offset
                   << "+" << (unsigned long long)header.root_dir_bytes << std::endl; return false; }
        try
        {
            std::string raw = decompressInternal(dir, header.internal_compression);
            rootEntries = pmtiles::deserialize_directory(raw);
            OSG_DEBUG << "[pmtiles] Root dir: " << rootEntries.size() << " entries, "
                      << "tile_data@" << (unsigned long long)header.tile_data_offset
                      << ", tile_compression=" << (int)header.tile_compression << std::endl;
        }
        catch (const std::exception& e)
        { OSG_WARN << "[pmtiles] Root dir parse failed: " << e.what() << std::endl; return false; }
        rootLoaded = true; return true;
    }

    // Same semantics as pmtiles::find_tile(), which is hidden in an anonymous
    // namespace upstream: a zero-length entry is null; run_length > 1 means the
    // tile is missing but an ancestor covers consecutive tile ids
    static pmtiles::entryv3 findEntry(const std::vector<pmtiles::entryv3>& entries, uint64_t tileId)
    {
        if (entries.empty()) return pmtiles::entryv3(0, 0, 0, 0);
        int m = 0, n = (int)entries.size() - 1;
        while (m <= n)
        {
            int k = (n + m) >> 1;
            if (tileId > entries[k].tile_id) m = k + 1;
            else if (tileId < entries[k].tile_id) n = k - 1;
            else return entries[k];
        }
        if (n >= 0)
        {
            const pmtiles::entryv3& e = entries[n];
            if (e.run_length == 0) return e;
            if (tileId - e.tile_id < e.run_length) return e;
        }
        return pmtiles::entryv3(0, 0, 0, 0);
    }

    bool lookupDirectory(uint64_t dirOffset, uint64_t dirLen, std::vector<pmtiles::entryv3>& entries)
    {
        std::string dir;
        if (!readAt(dirOffset, dirLen, dir)) return false;
        try
        {
            entries = pmtiles::deserialize_directory(decompressInternal(dir, header.internal_compression));
        }
        catch (...) { return false; }
        return true;
    }

    // Find the directory entry of an existing tile (exact match only)
    bool findEntryFor(uint8_t z, uint32_t x, uint32_t y, pmtiles::entryv3& result)
    {
        std::lock_guard<std::mutex> lock(mtx);
        if (!loadRootEntries()) return false;
        uint64_t tileId = pmtiles::zxy_to_tileid(z, x, y);
        uint64_t dirOffset = header.root_dir_offset, dirLen = header.root_dir_bytes;
        for (int depth = 0; depth < 4; ++depth)
        {
            std::vector<pmtiles::entryv3> entries;
            if (depth == 0) entries = rootEntries;
            else if (!lookupDirectory(dirOffset, dirLen, entries)) return false;
            pmtiles::entryv3 e = findEntry(entries, tileId);
            if (e.length == 0) return false;
            if (e.run_length > 0)
            {
                if (e.tile_id != tileId) return false;  // overzoom data, exact match only
                result = e; return true;
            }
            dirOffset = header.leaf_dirs_offset + e.offset; dirLen = e.length;
        }
        return false;
    }

    bool findEntryAncestor(uint8_t z, uint32_t x, uint32_t y, pmtiles::entryv3& result, uint8_t& az)
    {
        for (int level = z - 1; level >= 0; --level)
        {
            if (findEntryFor((uint8_t)level, x >> (z - level), y >> (z - level), result))
            { az = (uint8_t)level; return true; }
        }
        return false;
    }

    bool readBlob(const pmtiles::entryv3& e, std::string& blob)
    {
        std::lock_guard<std::mutex> lock(mtx);
        return readAt(header.tile_data_offset + e.offset, e.length, blob);
    }

    bool tileExists(uint8_t z, uint32_t x, uint32_t y)
    {
        pmtiles::entryv3 e; return findEntryFor(z, x, y, e);
    }

    bool readJsonMetadata(std::string& json)
    {
        std::lock_guard<std::mutex> lock(mtx);
        std::string raw;
        if (!readAt(header.json_metadata_offset, header.json_metadata_bytes, raw)) return false;
        // PMTiles v3 stores metadata compressed with internal_compression;
        // tolerate uncompressed metadata written by some producers as well
        if (raw.size() > 2 && (unsigned char)raw[0] == 0x1f && (unsigned char)raw[1] == 0x8b)
            json = gzipDecompress(raw);
        else
            json = raw;
        return !json.empty();
    }

    // Collect all addressed tiles (TMS column-major order, like entries_tms())
    void collectEntries(uint64_t dirOffset, uint64_t dirLen, std::vector<pmtiles::entry_zxy>& out)
    {
        std::vector<pmtiles::entryv3> entries;
        if (!lookupDirectory(dirOffset, dirLen, entries)) return;
        for (size_t i = 0; i < entries.size(); ++i)
        {
            const pmtiles::entryv3& e = entries[i];
            if (e.run_length == 0)
                collectEntries(header.leaf_dirs_offset + e.offset, e.length, out);
            else
                for (uint64_t id = e.tile_id; id < e.tile_id + e.run_length; ++id)
                {
                    pmtiles::zxy t = pmtiles::tileid_to_zxy(id);
                    out.push_back(pmtiles::entry_zxy(t.z, t.x, t.y,
                                                     header.tile_data_offset + e.offset, e.length));
                }
        }
    }

    std::vector<pmtiles::entry_zxy> entriesTms()
    {
        std::lock_guard<std::mutex> lock(mtx);
        std::vector<pmtiles::entry_zxy> out;
        collectEntries(header.root_dir_offset, header.root_dir_bytes, out);
        return out;
    }
};

///////////////////////////////////////////////////////////////////////////////

struct TileKey
{
    std::string db, key, ext;  // db = archive path, key = tile key, ext = inner extension
    bool root, valid;
    int z, x, y;

    TileKey() : root(false), valid(false), z(-1), x(-1), y(-1) {}
};

static TileKey parsePath(const std::string& path)
{
    TileKey k;
    std::string fileName = path;
    std::string ext = osgDB::getLowerCaseFileExtension(path);
    if (ext == "verse_pmtiles") fileName = osgDB::getNameLessExtension(path);

    std::string scheme = osgDB::getServerProtocol(path);
    if (scheme == "pmtiles")
    {
        size_t protoEnd = fileName.find("//");
        if (protoEnd == std::string::npos) return k;
        fileName = fileName.substr(protoEnd + 2);
    }
    else if (!scheme.empty())
    { return k; }

    // The database part always ends with ".pmtiles"; the rest (if any) is the tile key
    size_t dot = fileName.find(".pmtiles");
    if (dot == std::string::npos) return k;
    k.db = fileName.substr(0, dot + 8);
    std::string rest = fileName.substr(dot + 8);
    if (!rest.empty() && (rest[0] == '/' || rest[0] == '\\')) rest = rest.substr(1);

    k.ext = osgDB::getLowerCaseFileExtension(rest);
    if (!k.ext.empty()) rest = osgDB::getNameLessExtension(rest);
    k.key = rest.empty() ? "0-0-x" : rest;

    std::vector<std::string> values; osgDB::split(k.key, values, '-');
    if (values.size() != 3) return k;
    if (values[2] == "x")
    {
        k.root = true; k.z = 0; k.x = 0; k.y = 0;  // root = the single level-0 tile
    }
    else
    {
        k.z = atoi(values[0].c_str()); k.x = atoi(values[1].c_str()); k.y = atoi(values[2].c_str());
    }
    k.valid = true; return k;
}

///////////////////////////////////////////////////////////////////////////////

static std::mutex s_writerMtx;

struct PmTilesWriterState : public osg::Referenced
{
    std::map<uint64_t, std::string> tiles;
    std::string ext, name, desc, format;
    bool gzipTiles;
    PmTilesWriterState() : gzipTiles(false) {}
};

static std::map<std::string, osg::ref_ptr<PmTilesWriterState>> s_pendingWriters;
static std::mutex s_fileMtx;
static std::map<std::string, osg::ref_ptr<PmTilesFile>> s_fileCache;

static PmTilesFile* getPmTilesFile(const std::string& db)
{
    std::lock_guard<std::mutex> lock(s_fileMtx);
    std::map<std::string, osg::ref_ptr<PmTilesFile>>::iterator itr = s_fileCache.find(db);
    if (itr != s_fileCache.end()) return itr->second.get();
    osg::ref_ptr<PmTilesFile> f = new PmTilesFile;
    if (!f->open(db)) return NULL;
    s_fileCache[db] = f; return f.get();
}

static PmTilesWriterState* getOrCreateWriter(const std::string& db, const osgDB::Options* options)
{
    std::map<std::string, osg::ref_ptr<PmTilesWriterState>>::iterator itr = s_pendingWriters.find(db);
    if (itr != s_pendingWriters.end()) return itr->second.get();

    osg::ref_ptr<PmTilesWriterState> st = new PmTilesWriterState;
    if (options)
    {
        st->name = options->getPluginStringData("TileSetName");
        st->desc = options->getPluginStringData("TileSetDescription");
        st->format = options->getPluginStringData("TileDataFormat");
        std::string comp = osgDB::convertToLowerCase(options->getPluginStringData("TileCompression"));
        st->gzipTiles = (comp == "gzip" || comp == "gz");
    }
    s_pendingWriters[db] = st; return st.get();
}

static std::string buildMetadataJson(PmTilesWriterState* st, const std::vector<pmtiles::entryv3>& entries)
{
    uint8_t minZ = 32, maxZ = 0;
    double minLon = 180.0, minLat = 90.0, maxLon = -180.0, maxLat = -90.0;
    for (size_t i = 0; i < entries.size(); ++i)
    {
        pmtiles::zxy t = pmtiles::tileid_to_zxy(entries[i].tile_id);
        double n = std::pow(2.0, (double)t.z);
        double lon0 = t.x / n * 360.0 - 180.0, lon1 = (t.x + 1) / n * 360.0 - 180.0;
        double latT = tileYToLat(t.y, t.z), latB = tileYToLat(t.y + 1, t.z);
        if (t.z < minZ) minZ = t.z;
        if (t.z > maxZ) maxZ = t.z;
        minLon = osg::minimum(minLon, lon0); maxLon = osg::maximum(maxLon, lon1);
        minLat = osg::minimum(minLat, latB); maxLat = osg::maximum(maxLat, latT);
    }
    if (minZ > maxZ) { minZ = 0; maxZ = 0; minLon = minLat = maxLon = maxLat = 0.0; }

    picojson::object o;
    o["name"] = picojson::value(st->name.empty() ? "osgverse-tiles" : st->name);
    o["format"] = picojson::value(st->format.empty() ? st->ext : st->format);
    o["type"] = picojson::value(std::string("overlay"));
    o["minzoom"] = picojson::value((double)minZ);
    o["maxzoom"] = picojson::value((double)maxZ);
    picojson::array bounds;
    bounds.push_back(picojson::value(minLon)); bounds.push_back(picojson::value(minLat));
    bounds.push_back(picojson::value(maxLon)); bounds.push_back(picojson::value(maxLat));
    o["bounds"] = picojson::value(bounds);
    picojson::array center;
    center.push_back(picojson::value((minLon + maxLon) * 0.5));
    center.push_back(picojson::value((minLat + maxLat) * 0.5));
    center.push_back(picojson::value((double)((minZ + maxZ) / 2)));
    o["center"] = picojson::value(center);
    return picojson::value(o).serialize();
}

// Serialize the buffered tiles into a valid PMTiles v3 file
static bool commitPmTiles(const std::string& db, PmTilesWriterState* st)
{
    if (st->tiles.empty()) { OSG_WARN << "[pmtiles] No tile to commit for " << db << std::endl; return false; }
    if (st->ext.empty()) { OSG_WARN << "[pmtiles] Unknown tile format for " << db << std::endl; return false; }

    std::vector<uint64_t> ids; ids.reserve(st->tiles.size());
    for (std::map<uint64_t, std::string>::iterator itr = st->tiles.begin();
         itr != st->tiles.end(); ++itr) ids.push_back(itr->first);
    std::sort(ids.begin(), ids.end());

    // Build directory entries; merge consecutive ids sharing the same content into
    // runs, and let non-consecutive duplicates point to the same byte range
    std::vector<pmtiles::entryv3> entries;
    std::string tileData;
    std::map<std::pair<uint64_t, size_t>, uint64_t> dedupe;
    std::string lastBlob;
    size_t contents = 0;
    for (size_t i = 0; i < ids.size(); ++i)
    {
        std::string blob = st->tiles[ids[i]];
        if (st->gzipTiles) blob = gzipCompress(blob);

        uint64_t off = 0;
        std::pair<uint64_t, size_t> hashKey = std::make_pair(std::hash<std::string>()(blob), blob.size());
        std::map<std::pair<uint64_t, size_t>, uint64_t>::iterator itr = dedupe.find(hashKey);
        if (itr != dedupe.end()) off = itr->second;
        else
        {
            off = (uint64_t)tileData.size();
            tileData += blob; dedupe[hashKey] = off; contents++;
        }

        if (!entries.empty() && blob == lastBlob &&
            ids[i] == entries.back().tile_id + entries.back().run_length)
            entries.back().run_length++;
        else
        {
            entries.push_back(pmtiles::entryv3(ids[i], off, (uint32_t)blob.size(), 1));
            lastBlob = blob;
        }
    }

    try
    {
        std::string root, leaves; int numLeaves = 0;
        std::function<std::string(const std::string&, uint8_t)> mycompress =
            [](const std::string& s, uint8_t c) -> std::string
            {
                if (c == pmtiles::COMPRESSION_NONE) return s;
                else if (c == pmtiles::COMPRESSION_GZIP) return gzipCompress(s);
                throw std::runtime_error("unsupported compression");
            };
        std::tie(root, leaves, numLeaves) =
            pmtiles::make_root_leaves(mycompress, pmtiles::COMPRESSION_GZIP, entries);

        pmtiles::headerv3 h; memset(&h, 0, sizeof(h));
        // v3 spec: the JSON metadata section is compressed with internal_compression
        std::string json = gzipCompress(buildMetadataJson(st, entries));
        h.json_metadata_offset = 127;
        h.json_metadata_bytes = json.size();
        h.root_dir_offset = h.json_metadata_offset + h.json_metadata_bytes;
        h.root_dir_bytes = root.size();
        h.leaf_dirs_offset = h.root_dir_offset + h.root_dir_bytes;
        h.leaf_dirs_bytes = leaves.size();
        h.tile_data_offset = h.leaf_dirs_offset + h.leaf_dirs_bytes;
        h.tile_data_bytes = tileData.size();
        h.addressed_tiles_count = ids.size();
        h.tile_entries_count = entries.size();
        h.tile_contents_count = contents;
        h.clustered = false;
        h.internal_compression = pmtiles::COMPRESSION_GZIP;
        h.tile_compression = st->gzipTiles ? pmtiles::COMPRESSION_GZIP : pmtiles::COMPRESSION_NONE;
        h.tile_type = extToTileType(st->ext);
        h.min_zoom = 32; h.max_zoom = 0;
        double minLon = 180.0, minLat = 90.0, maxLon = -180.0, maxLat = -90.0;
        for (size_t i = 0; i < entries.size(); ++i)
        {
            pmtiles::zxy t = pmtiles::tileid_to_zxy(entries[i].tile_id);
            if (t.z < h.min_zoom) h.min_zoom = t.z;
            if (t.z > h.max_zoom) h.max_zoom = t.z;
            double n = std::pow(2.0, (double)t.z);
            double lon0 = t.x / n * 360.0 - 180.0, lon1 = (t.x + 1) / n * 360.0 - 180.0;
            double latT = tileYToLat(t.y, t.z), latB = tileYToLat(t.y + 1, t.z);
            minLon = osg::minimum(minLon, lon0); maxLon = osg::maximum(maxLon, lon1);
            minLat = osg::minimum(minLat, latB); maxLat = osg::maximum(maxLat, latT);
        }
        if (h.min_zoom > h.max_zoom) { h.min_zoom = 0; h.max_zoom = 0; }
        h.min_lon_e7 = (int32_t)(minLon * 1e7); h.min_lat_e7 = (int32_t)(minLat * 1e7);
        h.max_lon_e7 = (int32_t)(maxLon * 1e7); h.max_lat_e7 = (int32_t)(maxLat * 1e7);
        h.center_zoom = (h.min_zoom + h.max_zoom) / 2;
        h.center_lon_e7 = (int32_t)((minLon + maxLon) * 0.5 * 1e7);
        h.center_lat_e7 = (int32_t)((minLat + maxLat) * 0.5 * 1e7);

        std::ofstream fout(db, std::ios::out | std::ios::binary | std::ios::trunc);
        if (!fout) { OSG_WARN << "[pmtiles] Unable to create " << db << std::endl; return false; }
        fout << h.serialize() << json << root << leaves << tileData;
        fout.close();
        OSG_NOTICE << "[pmtiles] Saved " << ids.size() << " tiles (" << contents << " contents, "
                   << numLeaves << " leaves) to " << db << std::endl;
        return true;
    }
    catch (const std::exception& e)
    {
        OSG_WARN << "[pmtiles] Commit failed: " << e.what() << std::endl;
        return false;
    }
}

///////////////////////////////////////////////////////////////////////////////

static osg::Geode* createImageQuad(osg::Image* img, double z, double x, double y,
                                   const osg::Vec4& uvWindow, bool mercator)
{
    double n = std::pow(2.0, z);
    double lon0 = x / n * 360.0 - 180.0, lon1 = (x + 1) / n * 360.0 - 180.0;
    double latT = tileYToLat(y, z), latB = tileYToLat(y + 1, z);
    double px0 = lon0, py0 = latB, px1 = lon1, py1 = latT;
    if (mercator)
    {
        px0 = lonToMercatorX(lon0); px1 = lonToMercatorX(lon1);
        py0 = latToMercatorY(latB); py1 = latToMercatorY(latT);
    }

    osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array(4);
    (*va)[0].set(px0, py0, 0.0f); (*va)[1].set(px1, py0, 0.0f);
    (*va)[2].set(px0, py1, 0.0f); (*va)[3].set(px1, py1, 0.0f);
    float u0 = uvWindow[0], v0 = uvWindow[1], u1 = uvWindow[2], v1 = uvWindow[3];
    osg::ref_ptr<osg::Vec2Array> uv = new osg::Vec2Array(4);
    (*uv)[0].set(u0, v0); (*uv)[1].set(u1, v0); (*uv)[2].set(u0, v1); (*uv)[3].set(u1, v1);

    osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
    geom->setUseDisplayList(false); geom->setUseVertexBufferObjects(true);
    geom->setVertexArray(va.get()); geom->setTexCoordArray(0, uv.get());
    geom->addPrimitiveSet(new osg::DrawArrays(GL_TRIANGLE_STRIP, 0, 4));

    osg::StateSet* ss = geom->getOrCreateStateSet();
    osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D(img);
    tex->setResizeNonPowerOfTwoHint(false);
    tex->setUnRefImageDataAfterApply(true);
#if defined(OSG_GLES2_AVAILABLE) || defined(OSG_GLES3_AVAILABLE) || defined(OSG_GL3_AVAILABLE)
    ss->setTextureAttribute(0, tex.get());
#else
    ss->setTextureAttributeAndModes(0, tex.get(), osg::StateAttribute::ON);
#endif
    ss->setMode(GL_LIGHTING, osg::StateAttribute::OFF | osg::StateAttribute::PROTECTED);
    ss->addUniform(new osg::Uniform("UvOffset1", osg::Vec4(0.0f, 0.0f, 1.0f, 1.0f)));

    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->addDrawable(geom.get()); return geode.release();
}

// Transform tile-space points (x, -y, with y down in [0, 4096]) of a vector tile
// into geographic coordinates of that tile
static void transformCollection(osgVerse::FeatureCollection* coll,
                                double z, double x, double y, bool mercator)
{
    if (!coll) return;
    coll->setUserValue("CRS", std::string(mercator ? "EPSG:3857" : "EPSG:4326"));
    const double EXTENT = 4096.0;
    double n = std::pow(2.0, z);
    double lon0 = x / n * 360.0 - 180.0, lon1 = (x + 1) / n * 360.0 - 180.0;
    double latT = tileYToLat(y, z), latB = tileYToLat(y + 1, z);
    double mx0 = lonToMercatorX(lon0), mx1 = lonToMercatorX(lon1);
    double myT = latToMercatorY(latT), myB = latToMercatorY(latB);

    for (size_t i = 0; i < coll->features.size(); ++i)
    {
        osgVerse::Feature* f = coll->features[i];
        for (size_t j = 0; j < f->getPointList().size(); ++j)
        {
            osg::Vec3Array* va = f->getPointList()[j].get();
            if (!va) continue;
            for (size_t p = 0; p < va->size(); ++p)
            {
                const osg::Vec3& pt = (*va)[p];
                double u = pt.x() / EXTENT, v = -pt.y() / EXTENT;
                if (mercator)
                    va->at(p).set(mx0 + u * (mx1 - mx0), myT - v * (myT - myB), 0.0f);
                else
                    va->at(p).set(lon0 + u * (lon1 - lon0), latT - v * (latT - latB), 0.0f);
            }
        }
    }
}

static osg::Geode* createVectorGeode(osgVerse::FeatureCollection* coll)
{
    if (!coll || coll->features.empty()) return NULL;
    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    osg::ref_ptr<osg::Geometry> geom;
    for (size_t i = 0; i < coll->features.size(); ++i)
    {
        if (!geom)
        {
            geom = new osg::Geometry; geode->addDrawable(geom.get());
            geom->setUseDisplayList(false); geom->setUseVertexBufferObjects(true);
        }
        osgVerse::addFeatureToGeometry(*coll->features[i], geom.get(), true);
        if (geom->getNumPrimitiveSets() > 1024) geom = NULL;
    }
    return geode.release();
}

///////////////////////////////////////////////////////////////////////////////

class PmTilesArchive : public osgDB::Archive
{
public:
    PmTilesArchive(osgDB::ReaderWriter* rw, ArchiveStatus status,
                   const std::string& dbName, const Options* options)
        : _readerWriter(rw), _dbName(dbName), _status(status)
    {
        if (_status == CREATE || _status == WRITE)
        {
            std::lock_guard<std::mutex> lock(s_writerMtx);
            s_pendingWriters.erase(_dbName);  // start a fresh archive
        }
    }

    virtual ~PmTilesArchive() { close(); }

    virtual const char* libraryName() const { return "osgVerse"; }
    virtual const char* className() const { return "PmTilesArchive"; }
    virtual bool acceptsExtension(const std::string& /*ext*/) const { return true; }

    virtual void close()
    {
        if (_status == CREATE || _status == WRITE)
        {
            std::lock_guard<std::mutex> lock(s_writerMtx);
            std::map<std::string, osg::ref_ptr<PmTilesWriterState>>::iterator itr =
                s_pendingWriters.find(_dbName);
            if (itr != s_pendingWriters.end())
            {
                commitPmTiles(_dbName, itr->second.get());
                s_pendingWriters.erase(itr);
            }
            _status = READ;
        }
    }

    virtual bool fileExists(const std::string& filename) const
    {
        TileKey k = parsePath("pmtiles://" + _dbName + "/" + filename);
        if (!k.valid || k.root) return true;
        PmTilesFile* f = getPmTilesFile(k.db);
        if (!f) return false;
        return f->tileExists((uint8_t)k.z, (uint32_t)k.x, (uint32_t)k.y);
    }

    virtual std::string getArchiveFileName() const { return _dbName; }
    virtual std::string getMasterFileName() const { return "pmtiles://" + _dbName + "/"; }

    virtual osgDB::FileType getFileType(const std::string& filename) const
    { return fileExists(filename) ? osgDB::REGULAR_FILE : osgDB::FILE_NOT_FOUND; }

    virtual bool getFileNames(osgDB::DirectoryContents& fileNames) const
    {
        PmTilesFile* f = getPmTilesFile(_dbName);
        if (!f) return false;
        std::vector<pmtiles::entry_zxy> list = f->entriesTms();
        std::string ext = tileTypeToExt(f->header.tile_type);
        for (size_t i = 0; i < list.size(); ++i)
        {
            std::string name = std::to_string(list[i].z) + "-" + std::to_string(list[i].x) +
                               "-" + std::to_string(list[i].y);
            fileNames.push_back(ext.empty() ? name : name + "." + ext);
        }
        return true;
    }

    osgDB::ReaderWriter::ReadResult readFile(PmObjectType type, const std::string& f,
                                             const osgDB::Options* o) const
    {
        osgDB::ReaderWriter* rw = const_cast<osgDB::ReaderWriter*>(_readerWriter.get());
        if (!rw) return ReadResult::FILE_NOT_HANDLED;
        std::string name = "pmtiles://" + _dbName + "/" + f;
        switch (type)
        {
        case OBJECT: return rw->readObject(name, o);
        case IMAGE: return rw->readImage(name, o);
        case HEIGHTFIELD: return rw->readHeightField(name, o);
        case NODE: return rw->readNode(name, o);
        case SHADER: return rw->readShader(name, o);
        default: break;
        }
        return ReadResult::FILE_NOT_HANDLED;
    }

    osgDB::ReaderWriter::WriteResult writeFile(const osg::Object& obj, PmObjectType type,
                                               const std::string& f, const osgDB::Options* o) const
    {
        osgDB::ReaderWriter* rw = const_cast<osgDB::ReaderWriter*>(_readerWriter.get());
        if (!rw) return WriteResult::FILE_NOT_HANDLED;
        return rw->writeObject(obj, "pmtiles://" + _dbName + "/" + f, o);
    }

    virtual ReadResult readObject(const std::string& f, const Options* o = NULL) const
    { return readFile(OBJECT, f, o); }
    virtual ReadResult readImage(const std::string& f, const Options* o = NULL) const
    { return readFile(IMAGE, f, o); }
    virtual ReadResult readHeightField(const std::string& f, const Options* o = NULL) const
    { return readFile(HEIGHTFIELD, f, o); }
    virtual ReadResult readNode(const std::string& f, const Options* o = NULL) const
    { return readFile(NODE, f, o); }
    virtual ReadResult readShader(const std::string& f, const Options* o = NULL) const
    { return readFile(SHADER, f, o); }

    virtual WriteResult writeObject(const osg::Object& obj, const std::string& f,
                                    const Options* o = NULL) const
    { return writeFile(obj, OBJECT, f, o); }
    virtual WriteResult writeImage(const osg::Image& obj, const std::string& f,
                                   const Options* o = NULL) const
    { return writeFile(obj, IMAGE, f, o); }
    virtual WriteResult writeHeightField(const osg::HeightField& obj, const std::string& f,
                                         const Options* o = NULL) const
    { return writeFile(obj, HEIGHTFIELD, f, o); }
    virtual WriteResult writeNode(const osg::Node& obj, const std::string& f,
                                  const Options* o = NULL) const
    { return writeFile(obj, NODE, f, o); }
    virtual WriteResult writeShader(const osg::Shader& obj, const std::string& f,
                                    const Options* o = NULL) const
    { return writeFile(obj, SHADER, f, o); }

protected:
    osg::observer_ptr<osgDB::ReaderWriter> _readerWriter;
    std::string _dbName;
    ArchiveStatus _status;
};

///////////////////////////////////////////////////////////////////////////////

class ReaderWriterPmTiles : public osgDB::ReaderWriter
{
public:
    ReaderWriterPmTiles()
    {
        supportsProtocol("pmtiles", "Read/write tiles from a single-file PMTiles archive.");
        supportsExtension("verse_pmtiles", "Pseudo file extension, used to select the PMTiles plugin.");
        supportsExtension("pmtiles", "PMTiles single-file tile archive");
        supportsOption("Overzoom", "When a tile is missing, use an ancestor tile's data with cropped UVs: default 0");
        supportsOption("Mercator", "Output Web-Mercator (EPSG:3857) metre coordinates instead of WGS84 degrees: default 0");
        supportsOption("ECEF", "Convert output vector geometry to ECEF (EPSG:4978); respects Mercator CRS if enabled. readNode only, ignored by readImage: default 0");
        supportsOption("IncludeFeatures", "Attach FeatureCollection as UserData of vector results, passed to the MVT/MLT plugin: default 0");
        supportsOption("ImageWidth", "Rasterization width of vector tiles, passed to the MVT/MLT plugin: default 512");
        supportsOption("ImageHeight", "Rasterization height of vector tiles, passed to the MVT/MLT plugin: default 512");
        supportsOption("SplitPixelSize", "Pixel-size threshold of the PagedLOD pyramid: default 256");
        supportsOption("MaximumLevel", "Maximum zoom level to load: default 0 (use max_zoom in header)");
        supportsOption("TileSetName", "Metadata name when writing");
        supportsOption("TileSetDescription", "Metadata description when writing");
        supportsOption("TileDataFormat", "Metadata format string when writing");
        supportsOption("TileCompression", "Tile compression when writing: none (default) or gzip");
        supportsOption("CommitPmTiles", "Flush all buffered tiles of this archive to disk when writing: default 0");
        supportsOption("PrintMetaData", "Print header and JSON metadata when reading: default 0");
        supportsOption("PrintTileList", "Print all addressed tiles when reading: default 0");

        // Tile paths use z-x-y with XYZ (slippy-map) rows, e.g. 14-13506-6191.
        // Examples:
        // - Reading: osgviewer pmtiles://D:/x.pmtiles/0-0-x   (or D:/x.pmtiles/0-0-x.verse_pmtiles)
        // - Reading one tile: osgconv pmtiles://D:/x.pmtiles/3-5-2.png out.png
        // - Writing: osgDB::Registry::instance()->openArchive("pmtiles://D:/out.pmtiles", CREATE)
        //            then archive->writeImage(img, "0-0-0.png"); ...; archive->close()
        supportsExtension("*", "Passes all read files to other plugins to handle actual tile loading.");
    }

    virtual ~ReaderWriterPmTiles()
    {
        s_fileCache.clear();
        std::lock_guard<std::mutex> lock(s_writerMtx);
        s_pendingWriters.clear();
    }

    bool acceptsProtocol(const std::string& protocol) const
    {
        std::string p = osgDB::convertToLowerCase(protocol);
        return (_supportedProtocols.count(p) != 0);
    }

    virtual const char* className() const
    { return "[osgVerse] PMTiles single-file tile archive reader/writer"; }

    virtual ReadResult openArchive(const std::string& fileName, ArchiveStatus status,
                                   unsigned int, const Options* options) const
    {
        std::string dbName = fileName;
        if (osgDB::getServerProtocol(fileName) == "pmtiles")
        {
            TileKey k = parsePath(fileName);
            dbName = k.valid ? k.db : fileName;
        }
        if (osgDB::getLowerCaseFileExtension(dbName) != "pmtiles") return ReadResult::FILE_NOT_HANDLED;
        return new PmTilesArchive(const_cast<ReaderWriterPmTiles*>(this), status, dbName, options);
    }

    virtual ReadResult readObject(const std::string& fileName, const Options* options) const
    { return readFile(OBJECT, fileName, options); }
    virtual ReadResult readImage(const std::string& fileName, const Options* options) const
    { return readFile(IMAGE, fileName, options); }
    virtual ReadResult readNode(const std::string& fileName, const Options* options) const
    { return readFile(NODE, fileName, options); }
    virtual ReadResult readShader(const std::string& fileName, const Options* options) const
    { return readFile(SHADER, fileName, options); }

    virtual WriteResult writeObject(const osg::Object& obj, const std::string& fileName, const Options* options) const
    { return writeFile(obj, OBJECT, fileName, options); }
    virtual WriteResult writeImage(const osg::Image& image, const std::string& fileName, const Options* options) const
    { return writeFile(image, IMAGE, fileName, options); }
    virtual WriteResult writeNode(const osg::Node& node, const std::string& fileName, const Options* options) const
    { return writeFile(node, NODE, fileName, options); }
    virtual WriteResult writeShader(const osg::Shader& shader, const std::string& fileName, const Options* options) const
    { return writeFile(shader, SHADER, fileName, options); }

protected:
    ReadResult readFile(PmObjectType type, const std::string& fullFileName, const Options* options) const
    {
        if (type == SHADER || type == HEIGHTFIELD) return ReadResult::FILE_NOT_HANDLED;
        TileKey k = parsePath(fullFileName);
        if (!k.valid)
        { OSG_DEBUG << "[pmtiles] Path not handled: " << fullFileName << std::endl; return ReadResult::FILE_NOT_HANDLED; }

        PmTilesFile* f = getPmTilesFile(k.db);
        if (!f) return ReadResult::FILE_NOT_FOUND;
        OSG_DEBUG << "[pmtiles] Reading db=" << k.db << " key=" << k.key << " ext=" << k.ext
                  << " z=" << k.z << "," << k.x << "," << k.y << " root=" << k.root << std::endl;

        if (options)
        {
            std::string printedStr1 = options->getPluginStringData("PrintMetaData");
            if (printedStr1 == "true" || atoi(printedStr1.c_str()) > 0) printMetaData(f);
            std::string printedStr2 = options->getPluginStringData("PrintTileList");
            if (printedStr2 == "true" || atoi(printedStr2.c_str()) > 0)
            {
                std::vector<pmtiles::entry_zxy> list = f->entriesTms();
                for (size_t i = 0; i < list.size(); ++i)
                    OSG_NOTICE << "PmTiles tile " << (i + 1) << "/" << list.size() << ": "
                               << (int)list[i].z << "-" << list[i].x << "-" << list[i].y << "\n";
            }
        }

        if (k.key == "metadata")
        {
            if (type != OBJECT) return ReadResult::FILE_NOT_HANDLED;
            std::string json;
            if (!f->readJsonMetadata(json) || json.empty()) return ReadResult::FILE_NOT_FOUND;
            return new osg::StringValueObject("PmTilesMetadata", json);
        }

        if (type == NODE)
        {
            std::string fmt0 = !k.ext.empty() ? k.ext : tileTypeToExt(f->header.tile_type);
            bool isRaster = (fmt0 == "png" || fmt0 == "jpg" || fmt0 == "jpeg" ||
                             fmt0 == "webp" || fmt0 == "avif");
            bool isVector = (fmt0 == "mvt" || fmt0 == "pbf" || fmt0 == "mlt");
            if (isRaster || isVector) return readPyramidNode(f, k, options);

            // Arbitrary container tile (osgb, ive, ...): return the node stored in
            // the tile itself, delegating to the corresponding plugin
            pmtiles::entryv3 e;
            if (!f->findEntryFor((uint8_t)k.z, (uint32_t)k.x, (uint32_t)k.y, e))
                return ReadResult::FILE_NOT_FOUND;
            std::string blob;
            if (!f->readBlob(e, blob) || blob.empty()) return ReadResult::FILE_NOT_FOUND;
            if (f->header.tile_compression == pmtiles::COMPRESSION_GZIP)
            {
                std::string raw = gzipDecompress(blob);
                if (raw.empty()) return ReadResult::ERROR_IN_READING_FILE;
                blob = raw;
            }
            osgDB::ReaderWriter* rw = getReaderWriter("verse_" + fmt0, fmt0);
            if (!rw)
            {
                OSG_WARN << "[pmtiles] No node plugin for extension " << fmt0 << std::endl;
                return ReadResult::FILE_NOT_HANDLED;
            }
            osg::ref_ptr<osgDB::Options> lOptions = cloneOptions(options);
            lOptions->setPluginStringData("STREAM_FILENAME", "tile." + fmt0);
            std::stringstream ss; ss.write(blob.data(), blob.size());
            return rw->readNode(ss, lOptions.get());
        }

        // Find the tile blob, falling back to an ancestor tile when Overzoom is set
        pmtiles::entryv3 e; uint8_t az = (uint8_t)k.z;
        bool found = f->findEntryFor((uint8_t)k.z, (uint32_t)k.x, (uint32_t)k.y, e);
        bool overzoom = false;
        if (!found && options)
        {
            std::string oz = options->getPluginStringData("Overzoom");
            if (oz == "true" || atoi(oz.c_str()) > 0)
            {
                if (f->findEntryAncestor((uint8_t)k.z, (uint32_t)k.x, (uint32_t)k.y, e, az))
                { found = true; overzoom = true; }
            }
        }
        if (!found) return ReadResult::FILE_NOT_FOUND;

        std::string blob;
        if (!f->readBlob(e, blob) || blob.empty()) return ReadResult::FILE_NOT_FOUND;
        if (f->header.tile_compression == pmtiles::COMPRESSION_GZIP)
        {
            std::string raw = gzipDecompress(blob);
            if (raw.empty()) return ReadResult::ERROR_IN_READING_FILE;
            blob = raw;
        }

        std::string fmt = !k.ext.empty() ? k.ext : tileTypeToExt(f->header.tile_type);
        if (fmt == "mvt" || fmt == "pbf" || fmt == "mlt")
        {
            int tz = overzoom ? (int)az : k.z;
            uint32_t tx = overzoom ? (uint32_t)(k.x >> (k.z - (int)az)) : (uint32_t)k.x;
            uint32_t ty = overzoom ? (uint32_t)(k.y >> (k.z - (int)az)) : (uint32_t)k.y;
            return readVectorTile(type, blob, fmt, tz, tx, ty, options);
        }
        return readRasterTile(type, blob, fmt, k.z, k.x, k.y, overzoom ? az : (uint8_t)k.z, options);
    }

    osg::ref_ptr<osgDB::Options> cloneOptions(const osgDB::Options* options) const
    {
        osg::ref_ptr<osgDB::Options> lOptions = options ?
            static_cast<osgDB::Options*>(options->clone(osg::CopyOp::SHALLOW_COPY)) : new osgDB::Options;
        lOptions->setPluginStringData("STREAM_FILENAME", "tile.dat");
        return lOptions;
    }

    void printMetaData(PmTilesFile* f) const
    {
        const pmtiles::headerv3& h = f->header;
        OSG_NOTICE << "PmTiles header: tile_type=" << tileTypeToExt(h.tile_type)
                   << ", zoom=" << (int)h.min_zoom << ".." << (int)h.max_zoom
                   << ", internal_compression=" << (int)h.internal_compression
                   << ", tile_compression=" << (int)h.tile_compression
                   << ", addressed=" << (unsigned long long)h.addressed_tiles_count
                   << ", entries=" << (unsigned long long)h.tile_entries_count
                   << ", contents=" << (unsigned long long)h.tile_contents_count << "\n";
        std::string json;
        if (f->readJsonMetadata(json) && !json.empty())
            OSG_NOTICE << "PmTiles metadata: " << json << "\n";
    }

    // ---- tile content helpers --------------------------------------------

    ReadResult readVectorTile(PmObjectType type, const std::string& blob, const std::string& fmt,
                              int z, uint32_t x, uint32_t y, const Options* options) const
    {
        osgDB::ReaderWriter* rw = getReaderWriter(
            fmt == "mlt" ? "verse_mlt" : "verse_mvt", fmt == "mlt" ? "mlt" : "pbf");
        if (!rw)
        {
            OSG_WARN << "[pmtiles] No vector tile plugin for format " << fmt << std::endl;
            return ReadResult::FILE_NOT_HANDLED;
        }

        osg::ref_ptr<osgDB::Options> lOptions = cloneOptions(options);
        lOptions->setPluginStringData("STREAM_FILENAME", "tile." + fmt);
        std::stringstream ss; ss.write(blob.data(), blob.size());

        if (type == IMAGE)  // rasterize the vector tile
        {
            ReadResult rr = rw->readImage(ss, lOptions.get());
            return rr.validImage() ? rr : ReadResult::FILE_NOT_HANDLED;
        }

        ReadResult rr = rw->readObject(ss, lOptions.get());
        osg::ref_ptr<osg::Object> obj = rr.getObject();
        osgVerse::FeatureCollection* coll = dynamic_cast<osgVerse::FeatureCollection*>(obj.get());
        if (!coll) return rr.validObject() ? rr : ReadResult::FILE_NOT_HANDLED;

        if (type == OBJECT) return coll;

        // Build a georeferenced geometry node from the features
        transformCollection(coll, (double)z, (double)x, (double)y, isMercator(options));
        osg::ref_ptr<osg::Geode> geode = createVectorGeode(coll);
        if (!geode) return ReadResult::FILE_NOT_HANDLED;
        if (osgVerse::isFeatureECEFOption(options))
        {
            std::string crs; coll->getUserValue("CRS", crs);
            osgVerse::convertNodeToECEF(*geode, crs);
        }
        if (options)
        {
            int toInc = atoi(options->getPluginStringData("IncludeFeatures").c_str());
            if (toInc > 0) geode->setUserData(coll);
        }
        return ReadResult(geode.get());
    }

    ReadResult readRasterTile(PmObjectType type, const std::string& blob, const std::string& fmt,
                              int z, int x, int y, uint8_t blobZ, const Options* options) const
    {
        osgDB::ReaderWriter* rw = (fmt == "webp") ?
            getReaderWriter("verse_webp", "webp") : getReaderWriter("verse_image", fmt);
        if (!rw)
        {
            OSG_WARN << "[pmtiles] No image plugin for format " << fmt << std::endl;
            return ReadResult::FILE_NOT_HANDLED;
        }

        osg::ref_ptr<osgDB::Options> lOptions = cloneOptions(options);
        lOptions->setPluginStringData("STREAM_FILENAME", "tile." + fmt);
        std::stringstream ss; ss.write(blob.data(), blob.size());
        ReadResult rr = rw->readImage(ss, lOptions.get());
        if (!rr.validImage()) return rr.validObject() ? rr : ReadResult::FILE_NOT_HANDLED;

        osg::Image* img = rr.getImage();
        if (blobZ < (uint8_t)z)
        {
            // Overzoom: record the sub-UV window of the ancestor image on the result
            int d = z - (int)blobZ, scale = 1 << d;
            double u0 = (double)(x - ((x >> d) << d)) / scale;
            double vN = 1.0 - (double)(y - ((y >> d) << d)) / scale;
            img->setUserValue("VerseOverzoomUV", osg::Vec4(
                (float)u0, (float)(vN - 1.0 / scale), (float)(u0 + 1.0 / scale), (float)vN));
        }

        if (type == IMAGE || type == OBJECT) return img;

        // NODE: a georeferenced textured quad of this tile
        osg::Vec4 uvWindow(0.0f, 0.0f, 1.0f, 1.0f);
        img->getUserValue("VerseOverzoomUV", uvWindow);
        osg::ref_ptr<osg::Geode> geode =
            createImageQuad(img, (double)z, (double)x, (double)y, uvWindow, isMercator(options));
        return geode.valid() ? ReadResult(geode.get()) : ReadResult::ERROR_IN_READING_FILE;
    }

    // ---- pyramid paging ---------------------------------------------------

    ReadResult readPyramidNode(PmTilesFile* f, const TileKey& k, const Options* options) const
    {
        bool mercator = isMercator(options);
        int split = 256, maxLevel = 0;
        bool overzoom = false;
        if (options)
        {
            std::string s = options->getPluginStringData("SplitPixelSize");
            if (!s.empty()) split = atoi(s.c_str());
            s = options->getPluginStringData("MaximumLevel");
            if (!s.empty()) maxLevel = atoi(s.c_str());
            s = options->getPluginStringData("Overzoom");
            overzoom = (s == "true" || atoi(s.c_str()) > 0);
        }
        if (split < 32) split = 32;

        // A numeric key (a-b-c) means "all sub-tiles of tile (a, b, c)"; the root
        // key (a-b-x) means the level-0 tile itself
        int cz = k.root ? 0 : k.z + 1;
        osg::ref_ptr<osg::Group> group = new osg::Group;
        group->setName("PmTiles:" + k.db);

        int numX = k.root ? 1 : 2, numY = k.root ? 1 : 2;
        for (int j = 0; j < numY; ++j) for (int i = 0; i < numX; ++i)
        {
            int tx = k.root ? 0 : k.x * 2 + i, ty = k.root ? 0 : k.y * 2 + j;
            if (cz > (int)f->header.max_zoom || cz > 31) continue;
            if (maxLevel > 0 && cz > maxLevel) continue;
            if (tx >= (1 << cz) || ty >= (1 << cz)) continue;

            std::string blob; uint8_t blobZ = (uint8_t)cz;
            std::string fmt = tileTypeToExt(f->header.tile_type);
            pmtiles::entryv3 e;
            bool hasEntry = f->findEntryFor((uint8_t)cz, (uint32_t)tx, (uint32_t)ty, e);
            if (!hasEntry && overzoom && fmt != "mvt" && fmt != "pbf" && fmt != "mlt")
            {
                // Only raster tiles use ancestor data for display; vector tiles are
                // allowed to have missing parents (sparse pyramids)
                if (f->findEntryAncestor((uint8_t)cz, (uint32_t)tx, (uint32_t)ty, e, blobZ))
                    hasEntry = true;
            }
            if (hasEntry && f->readBlob(e, blob) && !blob.empty() &&
                f->header.tile_compression == pmtiles::COMPRESSION_GZIP)
                blob = gzipDecompress(blob);

            osg::ref_ptr<osg::Node> content;
            if (!blob.empty() && !fmt.empty())
            {
                if (fmt == "mvt" || fmt == "pbf" || fmt == "mlt")
                {
                    // Vector tiles: features are re-referenced to the tile extent; an
                    // ancestor blob (never expected here) would use the ancestor extent
                    ReadResult rr = readVectorTile(NODE, blob, fmt, cz, (uint32_t)tx, (uint32_t)ty, options);
                    if (rr.validNode()) content = rr.getNode();
                }
                else
                {
                    ReadResult rr = readRasterTile(NODE, blob, fmt, cz, tx, ty, blobZ, options);
                    if (rr.validNode()) content = rr.getNode();
                }
            }

            // A sparse vector pyramid may miss this tile but still contain sub-tiles,
            // so keep an empty placeholder to continue paging; drop fully dead branches
            if (!content.valid())
            {
                if (!hasChildEntry(f, cz, (uint32_t)tx, (uint32_t)ty)) continue;
                content = new osg::Group;
            }

            osg::ref_ptr<osg::PagedLOD> plod = new osg::PagedLOD;
            plod->setDatabaseOptions(options ? options->cloneOptions() : NULL);
            plod->addChild(content.get());
            plod->setName("PmTilesLod:" + std::to_string(cz) + "-" + std::to_string(tx) + "-" + std::to_string(ty));
            std::string childKey = std::to_string(cz) + "-" + std::to_string(tx) + "-" + std::to_string(ty);
            plod->setFileName(1, k.db + "/" + childKey + ".verse_pmtiles");
            plod->setRangeMode(osg::LOD::PIXEL_SIZE_ON_SCREEN);
            plod->setRange(0, 0.0f, (float)split);
            plod->setRange(1, (float)split, FLT_MAX);
            group->addChild(plod.get());
        }
        if (group->getNumChildren() == 0)
        {
            // No sub-tiles at all: fall back to the tile content itself, so that a
            // single-level or leaf tile can still be opened directly
            pmtiles::entryv3 e;
            if (!f->findEntryFor((uint8_t)k.z, (uint32_t)k.x, (uint32_t)k.y, e))
                return ReadResult::FILE_NOT_FOUND;
            std::string blob;
            if (!f->readBlob(e, blob) || blob.empty()) return ReadResult::FILE_NOT_FOUND;
            if (f->header.tile_compression == pmtiles::COMPRESSION_GZIP) blob = gzipDecompress(blob);
            std::string fmt = !k.ext.empty() ? k.ext : tileTypeToExt(f->header.tile_type);
            if (fmt == "mvt" || fmt == "pbf" || fmt == "mlt")
                return readVectorTile(NODE, blob, fmt, k.z, (uint32_t)k.x, (uint32_t)k.y, options);
            return readRasterTile(NODE, blob, fmt, k.z, k.x, k.y, (uint8_t)k.z, options);
        }
        return ReadResult(group.get());
    }

    bool hasChildEntry(PmTilesFile* f, int z, uint32_t x, uint32_t y) const
    {
        for (int j = 0; j < 2; ++j) for (int i = 0; i < 2; ++i)
            if (f->tileExists((uint8_t)(z + 1), x * 2 + i, y * 2 + j)) return true;
        return false;
    }

    bool isMercator(const Options* options) const
    {
        if (!options) return false;
        std::string m = osgDB::convertToLowerCase(options->getPluginStringData("Mercator"));
        return (m == "true" || atoi(m.c_str()) > 0);
    }

    osgDB::ReaderWriter* getReaderWriter(const std::string& verseExt, const std::string& plainExt) const
    {
        osgDB::Registry* reg = osgDB::Registry::instance();
        osgDB::ReaderWriter* rw = reg->getReaderWriterForExtension(verseExt);
        if (!rw) rw = reg->getReaderWriterForExtension(plainExt);
        return rw;
    }

    // ---- writing ----------------------------------------------------------

    WriteResult writeFile(const osg::Object& obj, PmObjectType type,
                          const std::string& fullFileName, const Options* options) const
    {
        TileKey k = parsePath(fullFileName);
        if (!k.valid) return WriteResult::FILE_NOT_HANDLED;
        std::string scheme = osgDB::getServerProtocol(fullFileName);
        bool pseudo = (osgDB::getLowerCaseFileExtension(fullFileName) == "verse_pmtiles");
        if (scheme != "pmtiles" && !pseudo) return WriteResult::FILE_NOT_HANDLED;
        if (k.root || k.key.empty())
        {
            OSG_WARN << "[pmtiles] Writing requires a concrete tile key, e.g. 0-0-0.png" << std::endl;
            return WriteResult::ERROR_IN_WRITING_FILE;
        }

        std::string ext = !k.ext.empty() ? k.ext : "mvt";
        osg::ref_ptr<osgDB::Options> lOptions = cloneOptions(options);
        lOptions->setPluginStringData("STREAM_FILENAME", "tile." + ext);
        osgDB::ReaderWriter* rw = getReaderWriter("verse_" + ext, ext);
        if (!rw)
        {
            OSG_WARN << "[pmtiles] No writer plugin for extension " << ext << std::endl;
            return WriteResult::FILE_NOT_HANDLED;
        }

        std::stringstream buffer;
        WriteResult result = serializeObject(obj, type, rw, buffer, lOptions.get());
        if (!result.success()) return result;

        PmTilesWriterState* st = NULL;
        {
            std::lock_guard<std::mutex> lock(s_writerMtx);
            st = getOrCreateWriter(k.db, options);
            st->tiles[pmtiles::zxy_to_tileid((uint8_t)k.z, (uint32_t)k.x, (uint32_t)k.y)] = buffer.str();
            if (st->ext.empty()) st->ext = ext;
            else if (st->ext != ext)
                OSG_WARN << "[pmtiles] Mixed tile formats (" << st->ext << " and " << ext
                         << "); the first format wins" << std::endl;
        }

        if (options)
        {
            std::string commit = options->getPluginStringData("CommitPmTiles");
            if (commit == "true" || atoi(commit.c_str()) > 0)
            {
                std::lock_guard<std::mutex> lock(s_writerMtx);
                commitPmTiles(k.db, st);
                s_pendingWriters.erase(k.db);
            }
        }
        return WriteResult::FILE_SAVED;
    }

    WriteResult serializeObject(const osg::Object& obj, PmObjectType type, osgDB::ReaderWriter* rw,
                                std::ostream& fout, const Options* options) const
    {
        const osg::HeightField* hf = dynamic_cast<const osg::HeightField*>(&obj);
        if (hf && (type == HEIGHTFIELD || type == OBJECT))
            return rw->writeHeightField(*hf, fout, options);
        const osg::Node* node = dynamic_cast<const osg::Node*>(&obj);
        if (node && (type == NODE || type == OBJECT)) return rw->writeNode(*node, fout, options);
        const osg::Image* image = dynamic_cast<const osg::Image*>(&obj);
        if (image && (type == IMAGE || type == OBJECT)) return rw->writeImage(*image, fout, options);
        const osg::Shader* shader = dynamic_cast<const osg::Shader*>(&obj);
        if (shader && type == SHADER) return rw->writeShader(*shader, fout, options);
        return rw->writeObject(obj, fout, options);
    }
};

// Now register with Registry to instantiate the above reader/writer.
REGISTER_OSGPLUGIN(verse_pmtiles, ReaderWriterPmTiles)
