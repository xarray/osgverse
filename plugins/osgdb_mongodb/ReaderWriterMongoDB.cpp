#include <osg/io_utils>
#include <osg/ComputeBoundsVisitor>
#include <osg/Geometry>
#include <osg/MatrixTransform>
#include <osg/PagedLOD>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/Registry>
#include <osgDB/Archive>
#include <mongoc/mongoc.h>
#include <bson/bson.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <vector>
#include "readerwriter/Utilities.h"

/* MongoDB plugin: stores scene files in a GridFS bucket so that large tiles are
   split into chunks and looked up through indexed file names instead of a single
   BSON document (the 16 MB document limit would otherwise be fatal for osgb
   tiles). Besides the GridFS filename index, a 2d index on metadata.center is
   created so external tools can select tiles spatially:

     db.createIndex({"filename": 1}, {name: "verse_filename"})
     db.createIndex({"metadata.center": "2d"}, {name: "verse_spatial"})

   URL forms (the file name after the database is the GridFS filename):

     mongodb://host:27017/database/Tile_root.osgb.verse_mongodb
     mongodb://host:27017/database/Tile_root.osgb.verse
     mongodb://database/Tile_root.osgb            (short form, localhost:27017)
     mongodb://host:27017/database/               (osgDB::Archive base)

   Plugin options:
     Database=<name>  default database when the URL does not carry one
     Bucket=<name>    GridFS bucket name, default "fs"
     ChunkSize=<n>    GridFS chunk size in bytes, default 261120
     Uri=<uri>        server URI used by the short "mongodb://database/..." form
     SpatialIndex=0   do not create the 2d spatial index
     SpatialMetadata=0  do not compute/store bounds metadata on writes
*/

namespace
{

enum MongoObjectType { OBJECT, ARCHIVE, IMAGE, HEIGHTFIELD, NODE, SHADER };

/* PagingStats=1 (or VERSE_PAGING_STATS=1) prints per-file download/decode timings.
   ImageCache=0 disables the cross-tile decoded image cache. */
bool pagingStatsEnabled(const osgDB::Options* options)
{
    const char* env = getenv("VERSE_PAGING_STATS");
    if (env && atoi(env) > 0) return true;
    if (!options) return false;
    std::string value = options->getPluginStringData("PagingStats");
    return !value.empty() && atoi(value.c_str()) > 0;
}

bool imageCacheEnabled(const osgDB::Options* options)
{
    const char* env = getenv("VERSE_IMAGE_CACHE");
    if (env && atoi(env) == 0) return false;
    if (!options) return true;
    std::string value = options->getPluginStringData("ImageCache");
    return value.empty() || atoi(value.c_str()) != 0;
}

double elapsedMs(const std::chrono::steady_clock::time_point& a,
                 const std::chrono::steady_clock::time_point& b)
{
    return std::chrono::duration<double, std::milli>(b - a).count();
}

struct ParsedUri
{
    std::string driverUri;   // mongodb://host:port
    std::string database;    // database name
    std::string key;         // GridFS filename
    std::string baseUrl;     // mongodb://host:port/database (no trailing slash)
    bool valid;
    std::string error;
    ParsedUri() : valid(false) {}
};

std::string toLower(const std::string& s)
{
    std::string r(s);
    std::transform(r.begin(), r.end(), r.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return r;
}

bool authorityLooksLikeHost(const std::string& authority)
{
    if (authority.empty()) return true;  // empty means localhost
    if (authority.find('@') != std::string::npos) return true;  // user:password@host
    if (authority.find(':') != std::string::npos) return true;  // host:port
    if (authority == "localhost" || authority == "127.0.0.1" || authority == "[::1]") return true;
    if (authority.find('.') != std::string::npos) return true;  // domain name
    return false;
}

std::string trimTrailingSlash(const std::string& s)
{
    size_t end = s.size();
    while (end > 0 && (s[end - 1] == '/' || s[end - 1] == '\\')) --end;
    return s.substr(0, end);
}

/* Parse a mongodb:// URL. OSG treats everything before the first '/' as the
   server address, which cannot express "host/database", so the URL is parsed
   here instead of using osgDB::getServerAddress()/getServerFileName(). */
ParsedUri parseUri(const std::string& url, const osgDB::Options* options, bool archiveBase)
{
    ParsedUri result;
    std::string lower = toLower(url);
    size_t protocolEnd = lower.find("://");
    if (protocolEnd == std::string::npos)
    { result.error = "missing mongodb:// prefix"; return result; }
    std::string protocol = lower.substr(0, protocolEnd);
    if (protocol != "mongodb" && protocol != "mongo")
    { result.error = "unsupported protocol: " + protocol; return result; }

    // Collapse ./ and ../ in the URL path (e.g. a tile reading ../textures/foo.ktx)
    std::string rest = osgVerse::WebAuxiliary::normalizeUrl(url).substr(protocolEnd + 3);
    size_t slash = rest.find('/');
    std::string authority = (slash == std::string::npos) ? rest : rest.substr(0, slash);
    std::string path = (slash == std::string::npos) ? "" : rest.substr(slash + 1);

    std::string overrideDb = options ? options->getPluginStringData("Database") : "";
    std::string overrideUri = options ? options->getPluginStringData("Uri") : "";
    if (!overrideUri.empty() && toLower(overrideUri).find("://") == std::string::npos)
        overrideUri = "mongodb://" + overrideUri;

    bool authorityIsHost = !overrideDb.empty() || authorityLooksLikeHost(authority);
    if (authorityIsHost)
    {
        result.driverUri = !overrideUri.empty() ? overrideUri
                                                : ((authority.empty() ? "mongodb://127.0.0.1:27017"
                                                                      : "mongodb://" + authority));
    }
    else
    {
        result.driverUri = overrideUri.empty() ? "mongodb://127.0.0.1:27017" : overrideUri;
    }

    std::string database = authorityIsHost ? overrideDb : authority;
    std::string key;
    if (authorityIsHost)
    {
        if (!overrideDb.empty())
        {
            database = overrideDb;
            key = path;
        }
        else
        {
            size_t slash2 = path.find('/');
            if (slash2 == std::string::npos)
            {
                if (archiveBase) { database = path; key.clear(); }
                else { database = "osgverse"; key = path; }
            }
            else
            {
                database = path.substr(0, slash2);
                key = path.substr(slash2 + 1);
            }
        }
    }
    else
    {
        database = authority;
        key = path;
    }

    key = trimTrailingSlash(key);
    if (database.empty()) { result.error = "empty database name"; return result; }
    result.database = database;
    result.key = key;
    result.baseUrl = result.driverUri + "/" + database;
    result.valid = true;
    return result;
}

/* Database options (Bucket / Database / Uri / ...) must also reach the
   DatabasePager when it later loads a child PagedLOD. */
struct SetDatabaseOptionsVisitor : public osg::NodeVisitor
{
    osg::ref_ptr<osg::Referenced> options;
    SetDatabaseOptionsVisitor(osg::Referenced* opt)
        : osg::NodeVisitor(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN), options(opt) {}
    virtual void apply(osg::PagedLOD& plod)
    { plod.setDatabaseOptions(options.get()); traverse(plod); }
};

std::string guessMimeType(const std::string& ext)
{
    std::string e = toLower(ext);
    if (e == "osgb" || e == "osgt" || e == "osg" || e == "osgx") return "model/osgb";
    if (e == "ktx" || e == "ktx2" || e == "verse_ktx") return "image/ktx2";
    if (e == "png") return "image/png";
    if (e == "jpg" || e == "jpeg") return "image/jpeg";
    if (e == "glb") return "model/gltf-binary";
    if (e == "gltf") return "model/gltf+json";
    return "application/octet-stream";
}

struct MongoConnection
{
    mongoc_client_t* client;
    mongoc_database_t* db;
    mongoc_gridfs_bucket_t* bucket;
    std::string bucketName;
    std::string database;
    bool indexesReady;

    MongoConnection() : client(NULL), db(NULL), bucket(NULL), indexesReady(false) {}
    ~MongoConnection()
    {
        if (bucket) mongoc_gridfs_bucket_destroy(bucket);
        if (db) mongoc_database_destroy(db);
        if (client) mongoc_client_destroy(client);
    }
};

void ensureIndexes(MongoConnection& conn)
{
    if (conn.indexesReady) return;
    conn.indexesReady = true;

    mongoc_collection_t* files = mongoc_database_get_collection(
        conn.db, (conn.bucketName + ".files").c_str());
    if (!files) return;

    bson_t keyName, keySpatial, opts, nameOpts, spatialOpts;
    bson_init(&keyName); BSON_APPEND_INT32(&keyName, "filename", 1);
    bson_init(&nameOpts); BSON_APPEND_UTF8(&nameOpts, "name", "verse_filename");
    bson_init(&keySpatial); BSON_APPEND_UTF8(&keySpatial, "metadata.center", "2d");
    // Tile centres are local metres, not lon/lat: widen the legacy 2d index range
    bson_init(&spatialOpts);
    BSON_APPEND_UTF8(&spatialOpts, "name", "verse_spatial");
    BSON_APPEND_DOUBLE(&spatialOpts, "min", -1.0e9);
    BSON_APPEND_DOUBLE(&spatialOpts, "max", 1.0e9);
    bson_init(&opts);

    mongoc_index_model_t* models[2];
    models[0] = mongoc_index_model_new(&keyName, &nameOpts);
    models[1] = mongoc_index_model_new(&keySpatial, &spatialOpts);
    bson_error_t error;
    if (!mongoc_collection_create_indexes_with_opts(files, models, 2, &opts, NULL, &error))
    {
        // A missing "metadata.center" only affects the optional spatial index.
        OSG_INFO << "[ReaderWriterMongoDB] Index creation: " << error.message << "\n";
    }
    mongoc_index_model_destroy(models[0]); mongoc_index_model_destroy(models[1]);
    bson_destroy(&spatialOpts); bson_destroy(&nameOpts);
    bson_destroy(&opts); bson_destroy(&keySpatial); bson_destroy(&keyName);
    mongoc_collection_destroy(files);
}

} // namespace

class MongoDBArchive : public osgDB::Archive
{
public:
    MongoDBArchive(const osgDB::ReaderWriter* rw, ArchiveStatus status, const std::string& baseUrl,
                   const std::string& database);
    virtual ~MongoDBArchive() { close(); }

    virtual const char* libraryName() const { return "osgVerse"; }
    virtual const char* className() const { return "MongoDBArchive"; }
    virtual bool acceptsExtension(const std::string& /*ext*/) const { return true; }

    virtual void close();
    virtual bool fileExists(const std::string& filename) const;
    virtual std::string getArchiveFileName() const { return _baseUrl; }
    virtual std::string getMasterFileName() const { return _baseUrl + "/"; }

    virtual osgDB::FileType getFileType(const std::string& filename) const
    {
        if (fileExists(filename)) return osgDB::REGULAR_FILE;
        else return osgDB::FILE_NOT_FOUND;
    }

    virtual bool getFileNames(osgDB::DirectoryContents&) const { return false; }

    osgDB::ReaderWriter::ReadResult readFile(
        MongoObjectType type, const std::string& f, const osgDB::Options* o) const;
    osgDB::ReaderWriter::WriteResult writeFile(const osg::Object& obj,
        MongoObjectType type, const std::string& f, const osgDB::Options* o) const;

    virtual ReadResult readObject(const std::string& f, const osgDB::Options* o = NULL) const
    { return readFile(OBJECT, f, o); }
    virtual ReadResult readImage(const std::string& f, const osgDB::Options* o = NULL) const
    { return readFile(IMAGE, f, o); }
    virtual ReadResult readHeightField(const std::string& f, const osgDB::Options* o = NULL) const
    { return readFile(HEIGHTFIELD, f, o); }
    virtual ReadResult readNode(const std::string& f, const osgDB::Options* o = NULL) const
    { return readFile(NODE, f, o); }
    virtual ReadResult readShader(const std::string& f, const osgDB::Options* o = NULL) const
    { return readFile(SHADER, f, o); }
    virtual WriteResult writeObject(const osg::Object& obj,
        const std::string& f, const osgDB::Options* o = NULL) const { return writeFile(obj, OBJECT, f, o); }
    virtual WriteResult writeImage(const osg::Image& obj,
        const std::string& f, const osgDB::Options* o = NULL) const { return writeFile(obj, IMAGE, f, o); }
    virtual WriteResult writeHeightField(const osg::HeightField& obj,
        const std::string& f, const osgDB::Options* o = NULL) const { return writeFile(obj, HEIGHTFIELD, f, o); }
    virtual WriteResult writeNode(const osg::Node& obj,
        const std::string& f, const osgDB::Options* o = NULL) const { return writeFile(obj, NODE, f, o); }
    virtual WriteResult writeShader(const osg::Shader& obj,
        const std::string& f, const osgDB::Options* o = NULL) const { return writeFile(obj, SHADER, f, o); }

protected:
    osg::observer_ptr<osgDB::ReaderWriter> _readerWriter;
    std::string _baseUrl, _database;
};

class ReaderWriterMongoDB : public osgDB::ReaderWriter
{
    friend class MongoDBArchive;
public:
    ReaderWriterMongoDB() : _initialized(false)
    {
        static std::once_flag initFlag;
        std::call_once(initFlag, []() { mongoc_init(); });
        _initialized = true;

        supportsProtocol("mongodb", "Read from MongoDB GridFS.");
        supportsOption("Database=<name>", "Database name when the URL does not contain one");
        supportsOption("Bucket=<name>", "GridFS bucket name (default: fs)");
        supportsOption("ChunkSize=<n>", "GridFS chunk size in bytes (default: 261120)");
        supportsOption("Uri=<uri>", "Server URI for the short mongodb://database/... form");
        supportsOption("SpatialIndex=0", "Do not create the 2d index on metadata.center");
        supportsOption("SpatialMetadata=0", "Do not store tile bounds metadata on writes");

        // Examples:
        // - Writing: osgconv cessna.osg mongodb://127.0.0.1:27017/osgverse/cessna.osg.verse_mongodb
        // - Reading: osgviewer mongodb://127.0.0.1:27017/osgverse/Tile_root.osgb.verse_mongodb
        // - Archive: osgviewer mongodb://127.0.0.1:27017/osgverse/
        supportsExtension("verse_mongodb", "Pseudo file extension, used to select MongoDB plugin.");
        supportsExtension("verse_mongo", "Pseudo file extension, used to select MongoDB plugin.");
        supportsExtension("*", "Passes all read files to other plugins to handle actual model loading.");
    }

    virtual ~ReaderWriterMongoDB()
    {
        _connections.clear();
        if (_initialized) mongoc_cleanup();
    }

    bool acceptsProtocol(const std::string& protocol) const
    {
        return _supportedProtocols.count(toLower(protocol)) != 0;
    }

    virtual const char* className() const
    { return "[osgVerse] Scene reader/writer from MongoDB GridFS"; }

    virtual ReadResult openArchive(const std::string& fullFileName, ArchiveStatus status,
                                   unsigned int, const Options* options) const
    {
        ParsedUri uri = parseUri(fullFileName, options, true);
        if (!uri.valid)
        {
            OSG_WARN << "[ReaderWriterMongoDB] Invalid archive URL " << fullFileName
                     << ": " << uri.error << "\n";
            return ReadResult::ERROR_IN_READING_FILE;
        }
        if (!getOrCreateConnection(uri, options))
            return ReadResult::ERROR_IN_READING_FILE;
        return new MongoDBArchive(this, status, uri.baseUrl, uri.database);
    }

    virtual ReadResult readObject(const std::string& fileName, const Options* options) const
    { return readFile(OBJECT, fileName, options); }
    virtual ReadResult readImage(const std::string& fileName, const Options* options) const
    { return readFile(IMAGE, fileName, options); }
    virtual ReadResult readHeightField(const std::string& fileName, const Options* options) const
    { return readFile(HEIGHTFIELD, fileName, options); }
    virtual ReadResult readNode(const std::string& fileName, const Options* options) const
    { return readFile(NODE, fileName, options); }
    virtual ReadResult readShader(const std::string& fileName, const Options* options) const
    { return readFile(SHADER, fileName, options); }
    virtual WriteResult writeObject(const osg::Object& obj, const std::string& fileName,
                                    const Options* options) const
    { return writeFile(obj, fileName, options); }
    virtual WriteResult writeImage(const osg::Image& image, const std::string& fileName,
                                   const Options* options) const
    { return writeFile(image, fileName, options); }
    virtual WriteResult writeHeightField(const osg::HeightField& hf, const std::string& fileName,
                                         const Options* options) const
    { return writeFile(hf, fileName, options); }
    virtual WriteResult writeNode(const osg::Node& node, const std::string& fileName,
                                  const Options* options) const
    { return writeFile(node, fileName, options); }
    virtual WriteResult writeShader(const osg::Shader& s, const std::string& fileName,
                                    const Options* options) const
    { return writeFile(s, fileName, options); }

    static ReadResult readFile(MongoObjectType objectType, osgDB::ReaderWriter* rw,
                               std::istream& fin, const Options* options)
    {
        switch (objectType)
        {
        case (OBJECT): return rw->readObject(fin, options);
        case (ARCHIVE): return rw->openArchive(fin, options);
        case (IMAGE): return rw->readImage(fin, options);
        case (HEIGHTFIELD): return rw->readHeightField(fin, options);
        case (SHADER): return rw->readShader(fin, options);
        case (NODE): return rw->readNode(fin, options);
        default: break;
        }
        return ReadResult::FILE_NOT_HANDLED;
    }

    static WriteResult writeFile(const osg::Object& obj, osgDB::ReaderWriter* rw,
                                 std::ostream& fout, const Options* options)
    {
        const osg::HeightField* heightField = dynamic_cast<const osg::HeightField*>(&obj);
        if (heightField) return rw->writeHeightField(*heightField, fout, options);

        const osg::Node* node = dynamic_cast<const osg::Node*>(&obj);
        if (node) return rw->writeNode(*node, fout, options);

        const osg::Image* image = dynamic_cast<const osg::Image*>(&obj);
        if (image) return rw->writeImage(*image, fout, options);

        const osg::Shader* shader = dynamic_cast<const osg::Shader*>(&obj);
        if (shader) return rw->writeShader(*shader, fout, options);

        return rw->writeObject(obj, fout, options);
    }

    /* Resolve a file name against the URL of the file currently being read so
       that nested PagedLODs and external textures stored in the same database
       can be addressed with relative names. */
    bool resolveFileName(const std::string& fileName, const osgDB::Options* options,
                         std::string& resolved) const
    {
        std::string scheme = osgDB::getServerProtocol(fileName);
        if (acceptsProtocol(scheme)) { resolved = fileName; return true; }
        if (options && !options->getDatabasePathList().empty())
        {
            const std::string& front = options->getDatabasePathList().front();
            if (osgDB::containsServerAddress(front) &&
                acceptsProtocol(osgDB::getServerProtocol(front)))
            { resolved = front + "/" + fileName; return true; }
        }
        return false;
    }

    virtual bool fileExists(const std::string& fullFileName, const osgDB::Options* options) const
    {
        std::string ext; std::string fileName = getRealFileName(fullFileName, ext);
        std::string resolved;
        if (!resolveFileName(fileName, options, resolved))
            return ReaderWriter::fileExists(fullFileName, options);

        ParsedUri uri = parseUri(resolved, options, false);
        if (!uri.valid || uri.key.empty()) return false;
        MongoConnection* conn = getOrCreateConnection(uri, options);
        if (!conn) return false;
        return existingFileCount(*conn, uri.key) > 0;
    }

    ReadResult readFile(MongoObjectType objectType, const std::string& fullFileName,
                        const osgDB::Options* options) const
    {
        std::string ext; std::string fileName = getRealFileName(fullFileName, ext);
        std::string resolved;
        if (!resolveFileName(fileName, options, resolved)) return ReadResult::FILE_NOT_HANDLED;

        ParsedUri uri = parseUri(resolved, options, false);
        if (!uri.valid) return ReadResult::FILE_NOT_HANDLED;

        osgDB::ReaderWriter* reader = getReaderWriter(ext);
        if (!reader)
        {
            OSG_WARN << "[ReaderWriterMongoDB] No reader/writer plugin for " << fileName << std::endl;
            return ReadResult::FILE_NOT_HANDLED;
        }

        MongoConnection* conn = getOrCreateConnection(uri, options);
        if (!conn || uri.key.empty()) return ReadResult::ERROR_IN_READING_FILE;
        return read(*conn, uri, objectType, reader, options);
    }

    ReadResult read(MongoConnection& conn, const ParsedUri& uri, MongoObjectType type,
                    osgDB::ReaderWriter* rw, const osgDB::Options* options) const
    {
        bool stats = pagingStatsEnabled(options);
        std::string cacheKey = uri.baseUrl + "|" + conn.bucketName + "/" + uri.key;

        /* Shared textures are referenced by hundreds of tiles: reuse the decoded image
           instead of downloading and transcoding it again for every tile. */
        if (type == IMAGE && imageCacheEnabled(options))
        {
            osg::ref_ptr<osg::Image> cached = getCachedImage(cacheKey);
            if (cached.valid())
            {
                if (stats) OSG_NOTICE << "[ReaderWriterMongoDB] " << uri.key
                                      << " image cache hit\n";
                return ReadResult(cached.get());
            }
        }

        std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
        bson_value_t fileId;
        if (!findNewestFile(conn, uri.key, fileId)) return ReadResult::FILE_NOT_FOUND;

        bson_error_t error;
        mongoc_stream_t* stream = mongoc_gridfs_bucket_open_download_stream(
            conn.bucket, &fileId, &error);
        bson_value_destroy(&fileId);
        if (!stream)
        {
            OSG_WARN << "[ReaderWriterMongoDB] Cannot open " << uri.key << ": "
                     << error.message << "\n";
            return ReadResult::ERROR_IN_READING_FILE;
        }

        std::stringstream buffer(std::ios::in | std::ios::out | std::ios::binary);
        char chunk[64 * 1024]; bool failed = false;
        while (true)
        {
            ssize_t n = mongoc_stream_read(stream, chunk, sizeof(chunk), 1, -1);
            if (n > 0) buffer.write(chunk, n);
            else if (n == 0) break;
            else { failed = true; break; }
        }
        if (mongoc_stream_close(stream) != 0) failed = true;
        mongoc_stream_destroy(stream);
        if (failed)
        {
            OSG_WARN << "[ReaderWriterMongoDB] Cannot download " << uri.key << "\n";
            return ReadResult::ERROR_IN_READING_FILE;
        }
        std::chrono::steady_clock::time_point t1 = std::chrono::steady_clock::now();

        // Nested PagedLODs and external textures are resolved against this URL
        osg::ref_ptr<Options> lOptions = options ?
            static_cast<Options*>(options->clone(osg::CopyOp::SHALLOW_COPY)) : new Options;
        lOptions->getDatabasePathList().push_front(uri.baseUrl +
            (uri.key.find('/') == std::string::npos ? "" : "/" + osgDB::getFilePath(uri.key)));
        lOptions->setPluginStringData("STREAM_FILENAME", osgDB::getSimpleFileName(uri.key));
        lOptions->setPluginStringData("filename", uri.key);

        ReadResult readResult = readFile(type, rw, buffer, lOptions.get());
        if (readResult.getNode())
        {
            SetDatabaseOptionsVisitor visitor(lOptions.get());
            readResult.getNode()->accept(visitor);
        }
        lOptions->getDatabasePathList().pop_front();
        std::chrono::steady_clock::time_point t2 = std::chrono::steady_clock::now();

        if (type == IMAGE && imageCacheEnabled(options) && readResult.getImage())
            cacheImage(cacheKey, readResult.getImage());
        if (stats)
            OSG_NOTICE << "[ReaderWriterMongoDB] " << uri.key
                       << " download=" << elapsedMs(t0, t1) << "ms decode="
                       << elapsedMs(t1, t2) << "ms\n";
        return readResult;
    }

    virtual WriteResult writeFile(const osg::Object& obj, const std::string& fullFileName,
                                  const osgDB::Options* options) const
    {
        std::string ext; std::string fileName = getRealFileName(fullFileName, ext);
        std::string resolved;
        if (!resolveFileName(fileName, options, resolved)) return WriteResult::FILE_NOT_HANDLED;

        ParsedUri uri = parseUri(resolved, options, false);
        if (!uri.valid || uri.key.empty()) return WriteResult::FILE_NOT_HANDLED;

        osgDB::ReaderWriter* writer = getReaderWriter(ext);
        if (!writer) return WriteResult::FILE_NOT_HANDLED;

        MongoConnection* conn = getOrCreateConnection(uri, options);
        if (!conn) return WriteResult::ERROR_IN_WRITING_FILE;
        return write(*conn, obj, uri, writer, ext, options);
    }

    WriteResult write(MongoConnection& conn, const osg::Object& obj, const ParsedUri& uri,
                      osgDB::ReaderWriter* rw, const std::string& ext,
                      const osgDB::Options* options) const
    {
        std::stringstream requestBuffer(std::ios::in | std::ios::out | std::ios::binary);
        WriteResult result = writeFile(obj, rw, requestBuffer, options);
        if (!result.success()) return result;

        std::string payload = requestBuffer.str();
        if (payload.empty()) return WriteResult::ERROR_IN_WRITING_FILE;

        // GridFS has no replace-by-name: drop previous documents first
        removeFiles(conn, uri.key);

        bson_t opts;
        bson_init(&opts);
        if (options)
        {
            int chunkSize = 261120;
            std::string chunkText = options->getPluginStringData("ChunkSize");
            if (!chunkText.empty()) chunkSize = std::max(4096, atoi(chunkText.c_str()));
            BSON_APPEND_INT32(&opts, "chunkSizeBytes", chunkSize);
        }

        const osg::Node* node = dynamic_cast<const osg::Node*>(&obj);
        bool withSpatial = true;
        if (options && !options->getPluginStringData("SpatialMetadata").empty())
            withSpatial = (atoi(options->getPluginStringData("SpatialMetadata").c_str()) != 0);
        if (node && withSpatial)
        {
            osg::ComputeBoundsVisitor cbv;
            const_cast<osg::Node*>(node)->accept(cbv);
            osg::BoundingBox bb = cbv.getBoundingBox();
            if (!bb.valid())
            {
                osg::BoundingSphere bs = node->getBound();
                if (bs.valid()) bb.expandBy(bs);
            }
            if (bb.valid())
            {
                bson_t metadata, center, bounds;
                BSON_APPEND_DOCUMENT_BEGIN(&opts, "metadata", &metadata);
                BSON_APPEND_UTF8(&metadata, "contentType", guessMimeType(ext).c_str());
                BSON_APPEND_UTF8(&metadata, "key", uri.key.c_str());
                BSON_APPEND_ARRAY_BEGIN(&metadata, "center", &center);
                BSON_APPEND_DOUBLE(&center, "0", bb.center().x());
                BSON_APPEND_DOUBLE(&center, "1", bb.center().y());
                bson_append_array_end(&metadata, &center);
                BSON_APPEND_ARRAY_BEGIN(&metadata, "bounds", &bounds);
                BSON_APPEND_DOUBLE(&bounds, "0", bb.xMin());
                BSON_APPEND_DOUBLE(&bounds, "1", bb.yMin());
                BSON_APPEND_DOUBLE(&bounds, "2", bb.zMin());
                BSON_APPEND_DOUBLE(&bounds, "3", bb.xMax());
                BSON_APPEND_DOUBLE(&bounds, "4", bb.yMax());
                BSON_APPEND_DOUBLE(&bounds, "5", bb.zMax());
                bson_append_array_end(&metadata, &bounds);
                bson_append_document_end(&opts, &metadata);
            }
        }
        if (!node)
        {
            bson_t metadata;
            BSON_APPEND_DOCUMENT_BEGIN(&opts, "metadata", &metadata);
            BSON_APPEND_UTF8(&metadata, "contentType", guessMimeType(ext).c_str());
            BSON_APPEND_UTF8(&metadata, "key", uri.key.c_str());
            bson_append_document_end(&opts, &metadata);
        }

        bson_value_t fileId; bson_error_t error;
        mongoc_stream_t* stream = mongoc_gridfs_bucket_open_upload_stream(
            conn.bucket, uri.key.c_str(), &opts, &fileId, &error);
        bson_destroy(&opts);
        if (!stream)
        {
            OSG_WARN << "[ReaderWriterMongoDB] Cannot create " << uri.key << ": "
                     << error.message << "\n";
            return WriteResult::ERROR_IN_WRITING_FILE;
        }

        size_t offset = 0; bool failed = false;
        while (offset < payload.size())
        {
            size_t remain = payload.size() - offset;
            ssize_t n = mongoc_stream_write(stream, (void*)(payload.data() + offset),
                                            remain, -1);
            if (n <= 0) { failed = true; break; }
            offset += (size_t)n;
        }
        if (!failed && mongoc_stream_close(stream) != 0)
        {
            mongoc_gridfs_bucket_stream_error(stream, &error); failed = true;
        }
        mongoc_stream_destroy(stream);
        bson_value_destroy(&fileId);
        if (failed)
        {
            OSG_WARN << "[ReaderWriterMongoDB] Cannot upload " << uri.key << ": "
                     << error.message << "\n";
            return WriteResult::ERROR_IN_WRITING_FILE;
        }
        return WriteResult::FILE_SAVED;
    }

    MongoConnection* getOrCreateConnection(const ParsedUri& uri,
                                           const osgDB::Options* options) const
    {
        std::string bucketName = options ? options->getPluginStringData("Bucket") : "";
        if (bucketName.empty()) bucketName = "fs";
        std::string cacheKey = uri.driverUri + "|" + uri.database + "|" + bucketName;

        std::lock_guard<std::mutex> lock(_connectionMutex);
        ConnectionMap::iterator it = _connections.find(cacheKey);
        if (it != _connections.end()) return it->second.get();

        bson_error_t error;
        bson_t opts; bson_init(&opts);
        BSON_APPEND_UTF8(&opts, "bucketName", bucketName.c_str());

        std::shared_ptr<MongoConnection> conn(new MongoConnection);
        conn->bucketName = bucketName; conn->database = uri.database;
        conn->client = mongoc_client_new(uri.driverUri.c_str());
        if (conn->client) mongoc_client_set_appname(conn->client, "osgVerse");
        if (!conn->client)
        {
            bson_destroy(&opts);
            OSG_WARN << "[ReaderWriterMongoDB] Invalid server URI: " << uri.driverUri << "\n";
            return NULL;
        }
        conn->db = mongoc_client_get_database(conn->client, uri.database.c_str());
        conn->bucket = mongoc_gridfs_bucket_new(conn->db, &opts, NULL, &error);
        bson_destroy(&opts);
        if (!conn->bucket)
        {
            OSG_WARN << "[ReaderWriterMongoDB] Cannot open GridFS bucket " << uri.database
                     << "/" << bucketName << ": " << error.message << "\n";
            return NULL;
        }

        bool withSpatial = true;
        if (options && !options->getPluginStringData("SpatialIndex").empty())
            withSpatial = (atoi(options->getPluginStringData("SpatialIndex").c_str()) != 0);
        if (withSpatial) ensureIndexes(*conn);

        MongoConnection* raw = conn.get();
        _connections[cacheKey] = conn;
        return raw;
    }

    bool findNewestFile(MongoConnection& conn, const std::string& key, bson_value_t& fileId) const
    {
        bson_t filter; bson_init(&filter);
        BSON_APPEND_UTF8(&filter, "filename", key.c_str());
        bson_t opts; bson_init(&opts);
        bson_t sortDoc; BSON_APPEND_DOCUMENT_BEGIN(&opts, "sort", &sortDoc);
        BSON_APPEND_INT32(&sortDoc, "uploadDate", -1); bson_append_document_end(&opts, &sortDoc);
        BSON_APPEND_INT64(&opts, "limit", 1);

        mongoc_cursor_t* cursor = mongoc_gridfs_bucket_find(conn.bucket, &filter, &opts);
        const bson_t* doc; bool found = false;
        if (cursor && mongoc_cursor_next(cursor, &doc))
        {
            bson_iter_t iter;
            if (bson_iter_init_find(&iter, doc, "_id"))
            { bson_value_copy(bson_iter_value(&iter), &fileId); found = true; }
        }
        if (cursor) mongoc_cursor_destroy(cursor);
        bson_destroy(&opts); bson_destroy(&filter);
        return found;
    }

    int existingFileCount(MongoConnection& conn, const std::string& key) const
    {
        bson_t filter; bson_init(&filter);
        BSON_APPEND_UTF8(&filter, "filename", key.c_str());
        mongoc_cursor_t* cursor = mongoc_gridfs_bucket_find(conn.bucket, &filter, NULL);
        int count = 0; const bson_t* doc;
        while (cursor && mongoc_cursor_next(cursor, &doc)) ++count;
        if (cursor) mongoc_cursor_destroy(cursor);
        bson_destroy(&filter);
        return count;
    }

    void removeFiles(MongoConnection& conn, const std::string& key) const
    {
        bson_t filter; bson_init(&filter);
        BSON_APPEND_UTF8(&filter, "filename", key.c_str());
        mongoc_cursor_t* cursor = mongoc_gridfs_bucket_find(conn.bucket, &filter, NULL);
        std::vector<bson_value_t> ids; const bson_t* doc;
        while (cursor && mongoc_cursor_next(cursor, &doc))
        {
            bson_iter_t iter;
            if (bson_iter_init_find(&iter, doc, "_id"))
            {
                bson_value_t id; bson_value_copy(bson_iter_value(&iter), &id);
                ids.push_back(id);
            }
        }
        if (cursor) mongoc_cursor_destroy(cursor);
        bson_destroy(&filter);

        bson_error_t error;
        for (size_t i = 0; i < ids.size(); ++i)
        {
            if (!mongoc_gridfs_bucket_delete_by_id(conn.bucket, &ids[i], &error))
                OSG_INFO << "[ReaderWriterMongoDB] Delete " << key << ": " << error.message << "\n";
            bson_value_destroy(&ids[i]);
        }
    }

    /* Keep pooled connections when an archive is closed: a DatabasePager thread
       may still be reading a tile from the same database. They live until the
       plugin itself is destroyed. */
    void closeDatabase(const std::string& /*baseUrl*/) const {}

protected:
    /* Weak cache of decoded images. An image stays cached while some loaded tile
       still references it; once all textures are applied/pruned it expires and the
       next request decodes it again. */
    typedef std::map<std::string, osg::observer_ptr<osg::Image>> ImageCache;
    osg::ref_ptr<osg::Image> getCachedImage(const std::string& key) const
    {
        std::lock_guard<std::mutex> lock(_imageCacheMutex);
        ImageCache::iterator it = _imageCache.find(key);
        if (it == _imageCache.end()) return NULL;
        osg::ref_ptr<osg::Image> image;
        if (!it->second.lock(image)) { _imageCache.erase(it); return NULL; }
        return image;
    }

    void cacheImage(const std::string& key, osg::Image* image) const
    {
        if (!image) return;
        std::lock_guard<std::mutex> lock(_imageCacheMutex);
        if (_imageCache.size() > 20000)
        {
            for (ImageCache::iterator it = _imageCache.begin(); it != _imageCache.end(); )
            {
                osg::ref_ptr<osg::Image> alive;
                if (!it->second.lock(alive)) it = _imageCache.erase(it);
                else ++it;
            }
        }
        _imageCache[key] = image;
    }

    std::string getRealFileName(const std::string& path, std::string& ext) const
    {
        std::string fileName(path); ext = osgDB::getLowerCaseFileExtension(path);
        if (!acceptsExtension(ext)) return fileName;
        if (ext == "verse_mongodb" || ext == "verse_mongo")
        {
            fileName = osgDB::getNameLessExtension(path);
            ext = osgDB::getLowerCaseFileExtension(fileName);
        }
        return fileName;
    }

    osgDB::ReaderWriter* getReaderWriter(const std::string& ext) const
    {
        if (ext.empty()) return NULL;
        std::map<std::string, osg::observer_ptr<osgDB::ReaderWriter>>::const_iterator
            it = _cachedReaderWriters.find(ext);
        if (it != _cachedReaderWriters.end()) return const_cast<osgDB::ReaderWriter*>(it->second.get());

        osgDB::ReaderWriter* rw = osgDB::Registry::instance()->getReaderWriterForExtension(ext);
        if (rw) const_cast<ReaderWriterMongoDB*>(this)->_cachedReaderWriters[ext] = rw;
        return rw;
    }

    typedef std::map<std::string, std::shared_ptr<MongoConnection>> ConnectionMap;
    mutable ConnectionMap _connections;
    mutable std::mutex _connectionMutex;
    mutable ImageCache _imageCache;
    mutable std::mutex _imageCacheMutex;
    mutable std::map<std::string, osg::observer_ptr<osgDB::ReaderWriter>> _cachedReaderWriters;
    bool _initialized;
};

MongoDBArchive::MongoDBArchive(const osgDB::ReaderWriter* rw, ArchiveStatus, const std::string& baseUrl,
                               const std::string& database)
    : _baseUrl(baseUrl), _database(database)
{
    ReaderWriterMongoDB* rwdb = static_cast<ReaderWriterMongoDB*>(const_cast<ReaderWriter*>(rw));
    if (rwdb) _readerWriter = rwdb;
}

void MongoDBArchive::close()
{
    ReaderWriterMongoDB* rwdb = static_cast<ReaderWriterMongoDB*>(_readerWriter.get());
    if (rwdb) rwdb->closeDatabase(_baseUrl);
    _readerWriter = NULL;
}

bool MongoDBArchive::fileExists(const std::string& filename) const
{
    ReaderWriterMongoDB* rwdb = static_cast<ReaderWriterMongoDB*>(_readerWriter.get());
    if (!rwdb) return false;
    return rwdb->fileExists(_baseUrl + "/" + filename, NULL);
}

osgDB::ReaderWriter::ReadResult MongoDBArchive::readFile(
    MongoObjectType type, const std::string& fileName, const osgDB::Options* op) const
{
    ReaderWriterMongoDB* rwdb = static_cast<ReaderWriterMongoDB*>(_readerWriter.get());
    if (!rwdb) return ReadResult::FILE_NOT_HANDLED;

    std::string ext = osgDB::getFileExtension(fileName);
    osgDB::ReaderWriter* reader = rwdb->getReaderWriter(ext);
    if (!reader) return ReadResult::FILE_NOT_HANDLED;

    ParsedUri uri = parseUri(getMasterFileName() + fileName, op, false);
    if (!uri.valid) return ReadResult::FILE_NOT_HANDLED;
    MongoConnection* conn = const_cast<ReaderWriterMongoDB*>(rwdb)->getOrCreateConnection(uri, op);
    if (!conn) return ReadResult::FILE_NOT_HANDLED;
    return rwdb->read(*conn, uri, type, reader, op);
}

osgDB::ReaderWriter::WriteResult MongoDBArchive::writeFile(const osg::Object& obj,
    MongoObjectType type, const std::string& fileName, const osgDB::Options* op) const
{
    ReaderWriterMongoDB* rwdb = static_cast<ReaderWriterMongoDB*>(_readerWriter.get());
    if (!rwdb) return WriteResult::FILE_NOT_HANDLED;

    std::string ext = osgDB::getFileExtension(fileName);
    osgDB::ReaderWriter* writer = rwdb->getReaderWriter(ext);
    if (!writer) return WriteResult::FILE_NOT_HANDLED;

    ParsedUri uri = parseUri(getMasterFileName() + fileName, op, false);
    if (!uri.valid) return WriteResult::FILE_NOT_HANDLED;
    MongoConnection* conn = const_cast<ReaderWriterMongoDB*>(rwdb)->getOrCreateConnection(uri, op);
    if (!conn) return WriteResult::FILE_NOT_HANDLED;
    return rwdb->write(*conn, obj, uri, writer, ext, op);
}

// Now register with Registry to instantiate the above reader/writer.
REGISTER_OSGPLUGIN(verse_mongodb, ReaderWriterMongoDB)
