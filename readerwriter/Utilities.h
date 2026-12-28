#ifndef MANA_READERWRITER_UTILITIES_HPP
#define MANA_READERWRITER_UTILITIES_HPP

#include <osg/Transform>
#include <osg/Geometry>
#include <osg/Camera>
#include <osg/ArgumentParser>
#include <osgDB/ReaderWriter>
#ifdef __EMSCRIPTEN__
#   include <emscripten/fetch.h>
#   include <emscripten.h>
extern void emscripten_advance();
#endif
#include "Export.h"
#include "TextureSizeAdvisor.h"
#include <functional>
#include <map>
#include <queue>
#include <set>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#ifndef GL_ARB_texture_rg
#define GL_RG                             0x8227
#define GL_R8                             0x8229
#define GL_R16                            0x822A
#define GL_RG8                            0x822B
#define GL_RG16                           0x822C
#define GL_R16F                           0x822D
#define GL_R32F                           0x822E
#define GL_RG16F                          0x822F
#define GL_RG32F                          0x8230
#endif

struct ma_device;
struct ma_decoder;
struct AudioPlayingMixer;

namespace osgVerse
{
    class OSGVERSE_RW_EXPORT EncodedFrameObject : public osg::Object
    {
    public:
        enum ImageType { FRAME_CUSTOMIZED = 0, FRAME_H264, FRAME_H265 };

        EncodedFrameObject();
        EncodedFrameObject(ImageType t, int w, int h, unsigned long long dts);
        EncodedFrameObject(const EncodedFrameObject& obj, const osg::CopyOp& op = osg::CopyOp::SHALLOW_COPY);
        META_Object(osgVerse, EncodedFrameObject)

        void setImageType(ImageType t) { _type = t; }
        ImageType getImageType() const { return _type; }

        void setData(const std::vector<unsigned char>& d) { _data = d; }
        const std::vector<unsigned char>& getData() const { return _data; }
        std::vector<unsigned char>& getData() { return _data; }

        void setFrameWidth(unsigned int w) { _width = w; }
        void setFrameHeight(unsigned int h) { _height = h; }
        unsigned int getFrameWidth() const { return _width; }
        unsigned int getFrameHeight() const { return _height; }

        void setFrameStamp(unsigned long long s) { _framestamp = s; }
        void setDuration(unsigned long long s) { _duration = s; }
        unsigned long long getFrameStamp() const { return _framestamp; }
        unsigned long long getDuration() const { return _duration; }

    protected:
        std::vector<unsigned char> _data;
        unsigned long long _framestamp, _duration;
        unsigned int _width, _height;
        ImageType _type;
    };

    /** Shared 3D Tiles batch table: one JSON object per feature, indexed by batch id.
        Attach it once to a tile root node and keep only "BatchId" on each Drawable /
        Geode; per-feature properties are then materialized into the object's own user
        values on demand (see resolveBatchMetadata()). */
    class OSGVERSE_RW_EXPORT BatchTable : public osg::Object
    {
    public:
        BatchTable();
        BatchTable(const BatchTable& obj, const osg::CopyOp& op = osg::CopyOp::SHALLOW_COPY);
        META_Object(osgVerse, BatchTable)

        void setEntries(const std::vector<std::string>& jsonEntries) { _entries = jsonEntries; }
        const std::vector<std::string>& getEntries() const { return _entries; }
        size_t size() const { return _entries.size(); }
        bool empty() const { return _entries.empty(); }

        /** Materialize one feature's properties into the target object's user values:
            "MetadataJSON", flattened scalar fields and "Pset.Property" strings.
            Existing values are kept unless overwrite=true. */
        bool applyTo(osg::Object& target, int batchId, bool overwrite = false) const;

        /** Short human-readable summary (name + guid) for node descriptions */
        std::string summary(int batchId) const;

    protected:
        virtual ~BatchTable() {}
        std::vector<std::string> _entries;
    };

    /** Find the nearest ancestor node carrying a BatchTable (walks the parent chain) */
    OSGVERSE_RW_EXPORT BatchTable* findBatchTable(osg::Node* node);

    /** Resolve "BatchId" -> nearest ancestor BatchTable into the object's user values.
        'owner' is used to locate the table (may be the target itself when it is a Node).
        Returns true when metadata is already present or was applied successfully. */
    OSGVERSE_RW_EXPORT bool resolveBatchMetadata(osg::Node* owner, osg::Object& target);

    /** Create a directory (recursively) from a UTF-8 encoded path. Safe for
        non-ASCII file names on Windows, where osgDB::makeDirectory goes through
        the ANSI API and fails for UTF-8 strings unless OSG_USE_UTF8_FILENAME
        is enabled. Returns true when the directory exists or was created. */
    OSGVERSE_RW_EXPORT bool makeDirectoryUtf8(const std::string& path);

    /** Write one scene node to a file from a UTF-8 encoded path (osgb/osgt/...).
        Opens the file through the wide-char API and delegates serialization to
        the matching osgDB reader-writer, so non-ASCII paths work even when
        osgDB::ofstream (ANSI) and the CRT cannot create the target file. */
    OSGVERSE_RW_EXPORT bool writeNodeFileUtf8(const osg::Node& node, const std::string& file,
                                              const osgDB::Options* options = NULL);

    class OSGVERSE_RW_EXPORT FixedFunctionOptimizer : public osg::NodeVisitor
    {
    public:
        FixedFunctionOptimizer()
            : osg::NodeVisitor(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN), _toRemoveShaders(false) {}
        virtual ~FixedFunctionOptimizer();
        void setRemovingOriginalShaders(bool b) { _toRemoveShaders = b; }

        virtual void apply(osg::Geometry& geom);
        virtual void apply(osg::Geode& geode);
        virtual void apply(osg::Node& node);

    protected:
        bool removeUnusedStateAttributes(osg::StateSet* ssPtr);
        std::vector<osg::ref_ptr<osg::StateAttribute>> _materialStack;
        std::set<osg::ref_ptr<osg::StateSet>> _materialSets;
        bool _toRemoveShaders;
    };

    class OSGVERSE_RW_EXPORT TextureOptimizer : public osg::NodeVisitor
    {
    public:
        TextureOptimizer(bool saveAsInlineFile = false,
                         const std::string& newTexFolder = "optimized_tex");
        virtual ~TextureOptimizer();
        void deleteSavedTextures();

        void setOptions(osgDB::Options* op) { _ktxOptions = op; }
        osgDB::Options* getOptions() { return _ktxOptions.get(); }

        void setGeneratingMipmaps(bool b) { _generateMipmaps = b; }
        bool getGeneratingMipmaps() const { return _generateMipmaps; }

        /** Enable automatic texture resizing: before compressing each texture the
            TextureSizeAdvisor is asked whether its current size is really needed,
            and the image is shrunk when the reduction cannot be seen. */
        void setAutoResizingTextures(bool b) { _autoResizeTextures = b; }
        bool getAutoResizingTextures() const { return _autoResizeTextures; }

        /** Get the parameters used by the automatic texture resizing */
        TextureSizeAdvisor::Options& getSizeAdvisorOptions() { return _sizeAdvisorOptions; }
        const TextureSizeAdvisor::Options& getSizeAdvisorOptions() const { return _sizeAdvisorOptions; }

        virtual void apply(osg::Drawable& drawable);
        virtual void apply(osg::Geode& geode);
        virtual void apply(osg::Node& node);
        void applyTextureAttributes(osg::StateSet* ssPtr);

    protected:
        virtual void applyTexture(osg::Texture* tex, unsigned int unit);
        osg::Image* compressImage(osg::Texture* tex, osg::Image* img, bool toLoad);

        osg::ref_ptr<osgDB::Options> _ktxOptions;
        std::vector<std::string> _savedTextures;
        std::string _textureFolder;
        TextureSizeAdvisor::Options _sizeAdvisorOptions;
        bool _saveAsInlineFile, _generateMipmaps, _autoResizeTextures;
    };

#ifdef __EMSCRIPTEN__
    struct OSGVERSE_RW_EXPORT WebFetcher : public osg::Referenced
    {
        WebFetcher() : status(0), done(false) {}
        std::vector<std::string> resHeaders;
        std::vector<char> buffer;
        int status; bool done;

        bool httpGet(const std::string& uri, const char* userName = NULL, const char* password = NULL,
                     const char* mimeType = NULL, const std::vector<std::string> requestHeaders = std::vector<std::string>())
        {
            // https://emscripten.org/docs/api_reference/fetch.html
            emscripten_fetch_attr_t attr;
            emscripten_fetch_attr_init(&attr); strcpy(attr.requestMethod, "GET");
            if (userName != NULL) attr.userName = userName;
            if (password != NULL) attr.password = password;
            if (mimeType != NULL) attr.overriddenMimeType = mimeType;
            std::vector<const char*> cRequestHeaders;
            if (!requestHeaders.empty())
            {
                cRequestHeaders.reserve(requestHeaders.size() + 1);
                for (size_t i = 0; i < requestHeaders.size(); ++i)
                    cRequestHeaders.push_back(requestHeaders[i].c_str());
                cRequestHeaders.push_back(NULL);  // Emscripten expects a NULL-terminated array
                attr.requestHeaders = cRequestHeaders.data();
            }

            attr.userData = this;
            attr.attributes = EMSCRIPTEN_FETCH_LOAD_TO_MEMORY;
            attr.onreadystatechange = WebFetcher::stateChanged;
            attr.onsuccess = WebFetcher::downloadSuccess;
            attr.onerror = WebFetcher::downloadFailure;
            attr.onprogress = WebFetcher::emptyCallback;

            emscripten_fetch_t* f = emscripten_fetch(&attr, uri.c_str());
            while (!done) emscripten_advance();
            emscripten_fetch_close(f);
            return !buffer.empty();
        }

        static std::vector<std::string> getResponseHeaders(emscripten_fetch_t* f)
        {
            int headerSize = (int)emscripten_fetch_get_response_headers_length(f);
            std::string headerData; headerData.resize(headerSize + 1);
            if (headerSize <= 0) return std::vector<std::string>();
            emscripten_fetch_get_response_headers(f, (char*)headerData.data(), headerData.size());

            char** cHeaders = emscripten_fetch_unpack_response_headers(headerData.data());
            std::vector<std::string> headers; int ptr = 0; char* hValue = cHeaders[ptr];
            while (hValue != NULL) { headers.push_back(hValue); hValue = cHeaders[++ptr]; }
            emscripten_fetch_free_unpacked_response_headers(cHeaders); return headers;
        }

        static void downloadSuccess(emscripten_fetch_t* f)
        {
            WebFetcher* fr = (WebFetcher*)f->userData;
            char* ptr = (char*)&f->data[0]; fr->buffer.assign(ptr, ptr + f->numBytes);
            fr->status = f->status; fr->done = true;
        }

        static void downloadFailure(emscripten_fetch_t* f)
        {
            WebFetcher* fr = (WebFetcher*)f->userData;
            fr->status = f->status; fr->done = true; fr->buffer.clear();
        }

        static void stateChanged(emscripten_fetch_t* f)
        {
            WebFetcher* fr = (WebFetcher*)f->userData;
            if (f->readyState == /*HEADERS_RECEIVED*/2) fr->resHeaders = getResponseHeaders(f);
        }

        static void emptyCallback(emscripten_fetch_t* f) {}
    };
#endif

    /** Copy certain channel of an image to another image */
    OSGVERSE_RW_EXPORT bool copyImageChannel(osg::Image& src, int srcChannel, osg::Image& dst, int dstChannel);

    /** Handle ORM (Occlusion-Roughness-Metallic) texture creation */
    OSGVERSE_RW_EXPORT osg::Texture* constructOcclusionRoughnessMetallic(osg::Texture* origin, osg::Texture* input,
                                                                         int chO, int chR, int chM, bool reverseO = false);

    /** Convert image to compressed texture format */
    OSGVERSE_RW_EXPORT osg::Image* compressImage(osg::Image& img, osgDB::ReaderWriter* rw = NULL, bool forceDXT1 = false);

    /** Resize image using AVIR resizing algorithm */
    OSGVERSE_RW_EXPORT bool resizeImage(osg::Image& img, int rWidth, int rHeight, bool autoCompress = true);

    /** Generate mipmaps of given image */
    OSGVERSE_RW_EXPORT bool generateMipmaps(osg::Image& image, bool useKaiser);

    /** Convert RGB image to YUV */
    enum YUVFormat { YU12 = 0/*IYUV*/, YV12, NV12, NV21 };
    OSGVERSE_RW_EXPORT std::vector<std::vector<unsigned char>> convertRGBtoYUV(osg::Image* image, YUVFormat f = YV12);

    /** Some web-related helper functions and algorithms */
    struct OSGVERSE_RW_EXPORT WebAuxiliary
    {
        /** Encode data to base64 */
        static std::string encodeBase64(const std::vector<unsigned char>& buffer);

        /** Decode base64 to data */
        static std::vector<unsigned char> decodeBase64(const std::string& data);

        /** Encode string to URL style (e.g., '+' to %2B) */
        static std::string urlEncode(const std::string& str);

        /** Decode string from URL style */
        static std::string urlDecode(const std::string& str);

        /** Normalize input URL to replace ./ and ../ substrings to absolute paths */
        static std::string normalizeUrl(const std::string& url, const std::string& sep = "/");

        /* HTTP related enum and typedefs */
        enum HttpMethod { HTTP_DELETE = 0, HTTP_GET = 1, HTTP_HEAD = 2, HTTP_POST = 3, HTTP_PUT = 4 };
        typedef std::map<std::string, std::string> HttpRequestParams;
        typedef std::map<std::string, std::string> HttpRequestHeaders;

        struct HttpResponseData
        {
            int code; std::string body; HttpRequestHeaders headers;
            HttpResponseData(int c = 0, const std::string& b = "") : code(c), body(b) {}
            HttpResponseData(int c, const std::string& b, const HttpRequestHeaders& h) : code(c), body(b) { headers = h; }
        };
        typedef std::function<void (const std::string& /*url*/, const HttpRequestParams& /*paramsOrBody*/,
                                    const HttpRequestHeaders&, HttpResponseData&)> HttpCallback;

        /* TCP/UDP related enum and typedefs */
        enum SocketMethod { UDP_CLIENT = 0, UDP_SERVER, TCP_CLIENT, TCP_SERVER, WEBSOCKET_CLIENT };
        enum SocketState { UNCONNECTED = 0, CONNECTED, RECEIVED, WS_CONTINUE, WS_TEXT, WS_BINARY };
        typedef std::function<void (const std::string& /*ip*/, SocketState /*state*/,
                                    const std::vector<unsigned char>&)> SocketCallback;

        /** Set an HTTP client request (e.g., GET / POST) */
        static HttpResponseData httpRequest(const std::string& url, HttpMethod m, const std::string& body,
                                            const HttpRequestHeaders& headers = HttpRequestHeaders(), int timeout = 0);
        static osg::Referenced* httpRequestAsync(HttpCallback cb, const std::string& url, HttpMethod m, const std::string& body,
                                                 const HttpRequestHeaders& headers = HttpRequestHeaders(), int timeout = 0);

        /** Set an HTTP server */
        static osg::Referenced* httpServer(const std::map<std::string, HttpCallback>& getEntries,
                                           const std::map<std::string, HttpCallback>& postEntries,
                                           int port, const std::string& rootDir = "./", bool allowCORS = true);
        
        /** Set an HTTP + websocket server */
        static osg::Referenced* httpServerEx(const std::map<std::string, HttpCallback>& getEntries,
                                             const std::map<std::string, HttpCallback>& postEntries,
                                             int port, const std::string& rootDir, bool allowCORS, bool withWebsockets,
                                             SocketCallback readCB, SocketCallback joinCB);

        /** Default GET entry (*) for HTTP server which read and display common web files */
        static void defaultGetEntry(osg::Referenced* server, const std::string& path, const HttpRequestParams& params,
                                    const HttpRequestHeaders& req, HttpResponseData& response);

        /** Set a TCP/UDP/WS socket to listen to messages */
        static osg::Referenced* socketListener(const std::string& host, int port, SocketMethod method,
                                               SocketCallback readCB, SocketCallback joinCB,
                                               const HttpRequestHeaders& wsHeaders = HttpRequestHeaders());

        /** Set a TCP/UDP/WS socket or websocket server for sending out messages */
        static int socketWriter(osg::Referenced* socketListenerOrWsServer, const std::string& target,
                                const std::vector<unsigned char>& data);

        /* MQTT related enum and typedefs */
        enum MqttState { MQTT_UNCONNECTED = 0, MQTT_CONNECTED, MQTT_RECEIVED };

        struct MqttMessage
        {
            std::string topic, payload;
            int qos; bool retain;
            MqttMessage() : qos(0), retain(false) {}
        };

        struct MqttOptions
        {
            std::string clientId, username, password;
            std::string caFile, certFile, keyFile;      // TLS: CA / client cert / client key
            std::string willTopic, willPayload;
            bool useSsl, verifyPeer, cleanSession, willRetain;
            int willQos, keepalive, connectTimeout;     // keepalive in seconds, timeouts in ms
            int reconnectMinDelay, reconnectMaxDelay;   // ms
            MqttOptions();
        };

        /** Callback invoked on the MQTT I/O thread. For connection state changes the topic
            is empty; for MQTT_RECEIVED the message carries topic, payload, qos and retain. */
        typedef std::function<void (const std::string& /*topic*/, MqttState /*state*/,
                                    const MqttMessage&)> MqttCallback;

        /** Create an MQTT client, connect to host:port and run its event loop in a background
            thread. Active subscriptions are restored automatically after reconnecting. */
        static osg::Referenced* mqttClient(const std::string& host, int port, const MqttOptions& options,
                                           MqttCallback cb);

        /** Publish a message; returns packet id (>= 0) or negative error code */
        static int mqttPublish(osg::Referenced* client, const std::string& topic, const std::string& payload,
                               int qos = 0, bool retain = false);

        /** Subscribe or unsubscribe a topic; returns packet id (>= 0) or negative error code.
            Subscriptions are remembered and replayed after a reconnect. */
        static int mqttSubscribe(osg::Referenced* client, const std::string& topic, int qos = 0);
        static int mqttUnsubscribe(osg::Referenced* client, const std::string& topic);

        /** True when the MQTT connection is ready */
        static bool mqttConnected(osg::Referenced* client);
    };

    /** Process and filesystem helper functions */
    struct OSGVERSE_RW_EXPORT ProcessAuxiliary
    {
        /** Return the directory containing the running executable, or "." if it cannot be resolved */
        static std::string executableDir();

        /** True when the given path exists and is a non-empty regular file */
        static bool isFileNonEmpty(const std::string& path);

        /** Run an external process to completion and return its exit code. notFound is set to true
            when argv[0] could not be located (so the caller can try another candidate). */
        static int runProcess(const std::vector<std::string>& args, bool& notFound);

        /** Run a Python 3 script with scriptArgs, using pythonEnvVar (if set) as an optional
            environment variable naming the preferred interpreter path. Returns the script's exit
            code, or -1 with pythonNotFound=true when no interpreter could be launched. */
        static int runPythonScript(const std::string& script, const std::vector<std::string>& scriptArgs,
                                   const char* pythonEnvVar = NULL, bool* pythonNotFound = NULL);
    };

    /** Compression helper functions and algorithms */
    struct OSGVERSE_RW_EXPORT CompressAuxiliary
    {
        // ZIP: zip archive; GZ: gzip stream (16 + MAX_WBITS); ZLIB: zlib/DEFLATE stream (RFC1950)
        enum CompressorType { ZIP, GZ, ZLIB };

        /** Create the archive handle */
        static osg::Referenced* createHandle(CompressorType type, std::istream& fin);
        static osg::Referenced* createHandle(CompressorType type, unsigned char* buf, size_t size);

        /** Create a handle for compression only (no input data needed) */
        static osg::Referenced* createHandle(CompressorType type);

        /** Destroy the archive handle */
        static void destroyHandle(osg::Referenced* handle);

        /** List all files in the archive */
        static std::vector<std::string> listContents(osg::Referenced* handle);

        /** Extract specified file data from the archive */
        static std::vector<unsigned char> extract(osg::Referenced* handle, const std::string& fileName);

        /** Compress a memory buffer using the given handle's backend;
            returns an empty buffer (and prints a notice) if the type does not support compression */
        static std::vector<unsigned char> compress(osg::Referenced* handle,
                                                   const std::vector<unsigned char>& raw);
    };

    /** Decompress an .xz stream composed of LZMA2-filtered blocks */
    OSGVERSE_RW_EXPORT bool decompressXz(const unsigned char* data, size_t size,
                                         std::vector<unsigned char>& output);

    /** Decompress gzip (RFC1952) or xz data based on magic bytes. Uncompressed
        input is copied to output unchanged. Returns false on corrupt data. */
    OSGVERSE_RW_EXPORT bool decompressData(const void* data, size_t size,
                                           std::vector<unsigned char>& output);

    /** Client wrapper working with osgVerse Python server (multimodel_server.py) */
    class OSGVERSE_RW_EXPORT MultiModelClient : public osg::Referenced
    {
    public:
        struct ShmHeader  // HEADER_SIZE = 64
        {
            uint32_t magic;        // 0x53484D45 "SHME"
            uint32_t version, status;
            uint32_t data_size;    // real data size
            uint64_t buffer_size;  // total buffer size
            uint32_t data_type;    // 0=binary, 1=text, 2=image, 3=json
            uint32_t checksum;
            double timestamp;
            uint64_t flags;
            uint64_t reserved1, reserved2;
        };

        enum ShmStatus
        {
            IDLE = 0, CLIENT_WRITING = 1,
            SERVER_READING = 2, PROCESSING = 3,
            SERVER_WRITING = 4, CLIENT_READING = 5,
            READY = 6, INVALID = 7
        };

        MultiModelClient(const std::string& url = "http://127.0.0.1:5000");
        bool registerFunction(const std::string& name, const std::string& code);
        bool sendText(const std::string& text, bool asJson);
        bool sendImage(const osg::Image& image, bool asPng);
        bool sendBinary(const void* data, size_t size);

        bool sendData(const std::string& command, const std::string& type, const void* data, size_t size,
                      const std::string& mineType = "text/plain");
        bool sendShm(const std::string& shm_name, const void* data, size_t size, bool bidirectional);
        std::vector<unsigned char> receiveShm(const std::string& shm_name);
        void cleanupShm(const std::string& shm_name);

    protected:
        bool notifyShmServer(const std::string& shm_name, bool bidirectional);

        std::map<std::string, osg::ref_ptr<osg::Referenced>> _handlers;
        std::string _serverUrl;
    };

    /** Audio playback interface */
    class OSGVERSE_RW_EXPORT AudioPlayer : public osg::Referenced
    {
    public:
        struct OSGVERSE_RW_EXPORT PcmFrame
        { int samples = 0, channels = 0; std::vector<float> data; };

        class OSGVERSE_RW_EXPORT PcmQueue : public osg::Referenced
        {
        public:
            void push(PcmFrame item)
            {
                std::unique_lock<std::mutex> lock(_mutex);
                _queuedFloats += item.data.size();
                _queue.push(item);
            }

            bool pop(PcmFrame& item, size_t maxDataSize)
            {
                std::unique_lock<std::mutex> lock(_mutex);
                item.data.clear(); item.samples = 0; item.channels = 0;
                if (_queue.empty()) return false;

                size_t sizeToFill = maxDataSize;
                while (sizeToFill > 0 && !_queue.empty())
                {
                    PcmFrame& last = _queue.front();
                    item.samples = last.samples; item.channels = last.channels;

                    std::vector<float>::iterator it = last.data.begin();
                    if (sizeToFill < last.data.size())
                    {   // get part of current queue data
                        item.data.insert(item.data.end(), it, it + sizeToFill);
                        last.data.erase(it, it + sizeToFill);
                        _queuedFloats -= sizeToFill; sizeToFill = 0;
                    }
                    else
                    {
                        item.data.insert(item.data.end(), it, last.data.end());
                        sizeToFill -= last.data.size(); _queuedFloats -= last.data.size();
                        _queue.pop();
                    }
                }
                return !item.data.empty();
            }

            size_t queuedFloats() const
            {
                std::unique_lock<std::mutex> lock(_mutex);
                return _queuedFloats;
            }

        private:
            std::queue<PcmFrame> _queue;
            size_t _queuedFloats = 0;
            mutable std::mutex _mutex;
        };

        struct OSGVERSE_RW_EXPORT Clip : public osg::Referenced
        {
            enum State { STOPPED = 0, PLAYING, PAUSED } state;
            float volume; bool looping; struct ma_decoder* decoder;
            osg::ref_ptr<osg::Referenced> decodeData;
            size_t prebufferFloats;
            Clip() : state(STOPPED), volume(1.0f), looping(false), decoder(NULL), prebufferFloats(0) {}
        };

        static AudioPlayer* instance();
        static int defaultSampleRate();

        bool addQueue(const std::string& file, bool autoPlay, bool looping);
        bool addFile(const std::string& file, bool autoPlay, bool looping);

        bool removeFile(const std::string& file);
        Clip* getClip(const std::string& file);
        const Clip* getClip(const std::string& file) const;

        std::map<std::string, osg::ref_ptr<Clip>>& getClips() { return _clips; }
        const std::map<std::string, osg::ref_ptr<Clip>>& getClips() const { return _clips; }

    protected:
        AudioPlayer();
        virtual ~AudioPlayer();

        std::map<std::string, osg::ref_ptr<Clip>> _clips;
        struct ma_device* _device;
        struct AudioPlayingMixer* _mixer;
    };

    enum InitParameterFlag
    {
        NoParameters = 0, FixedFunctionRemoval = 0x1, TangentCreation = 0x2,
        GeodeMerging = 0x4, GaussianSorting = 0x8, DontVertifySSL = 0x10,
        ClassicOptimizing = 0x20, SharingTextures = 0x40,
#if defined(OSG_GLES2_AVAILABLE) || defined(OSG_GLES3_AVAILABLE) || defined(OSG_GL3_AVAILABLE)
        DefaultParameters = FixedFunctionRemoval | TangentCreation | GaussianSorting | SharingTextures
#else
        DefaultParameters = TangentCreation | GaussianSorting | SharingTextures
#endif
    };
    enum ReadingKtxFlag { ReadKtx_ToRGBA, ReadKtx_NoDXT, ReadKtx_PassThrough };

    /** GPU instancing flags stored in InstancingData (bitwise OR). Higher bits are reserved
        for future instancing backends */
    enum GlobalInstancingFlag
    {
        Instancing_None = 0,
        Instancing_Pipeline = 0x1,
        Instancing_All = Instancing_Pipeline
    };

    typedef std::map<std::string, osg::ref_ptr<osg::Object>> InitResourceMap;
    struct InitParameters;

    /** Create default initializing parameters */
    OSGVERSE_RW_EXPORT InitParameters defaultInitParameters(
        int flags = DefaultParameters, const InitResourceMap& resMap = InitResourceMap());

    /** Load content from local file or network protocol */
    OSGVERSE_RW_EXPORT std::vector<unsigned char> loadFileData(
            const std::string& url, std::string& mimeType, std::string& encodingType,
            const std::vector<std::string>& reqHeaders = std::vector<std::string>());
    inline std::vector<unsigned char> loadFileData(const std::string& url)
    { std::string mimeType, encodingType; return loadFileData(url, mimeType, encodingType); }

    /** Get [mimetype, extension] map data, or reversed [extension, mimetype] */
    OSGVERSE_RW_EXPORT std::map<std::string, std::string> createMimeTypeMapper(bool reversed = false);

    /** Get OpenGL enum name and corresponding group/value pairs */
    OSGVERSE_RW_EXPORT std::map<std::string, std::pair<std::string, GLenum>> createGLEnumMapper();

    /** Get property-name to GL enum group aliases (for properties whose name differs
        from the semantic group name returned by createGLEnumMapper) */
    OSGVERSE_RW_EXPORT std::map<std::string, std::string> createGLEnumPropertyAliases();

    /** Setup KTX trancoding flags */
    OSGVERSE_RW_EXPORT void setReadingKtxFlag(ReadingKtxFlag flag, int value);

    /** Process-wide instancing state: lazy singleton, not created by default. It lives in the
        shared readerwriter library so the host application, model readers and plugins all
        observe the same instance, regardless of how many static copies of osgVersePipeline a
        build links. Hosts that support GPU instancing call instance() once at startup and
        configure flag/slots; readers and plugins call get() (which never allocates) and query
        the slots. */
    class OSGVERSE_RW_EXPORT InstancingData
    {
    public:
        /** Create (if needed) and return the process-wide singleton. Hosts call this once
            when enabling instancing; readers should prefer get() */
        static InstancingData* instance();
        /** Return the singleton only when some host has already created it, else NULL */
        static InstancingData* get();

        void setFlag(unsigned int flag);
        unsigned int getFlag() const;
        bool isEnabled() const;
        void setSlots(int slot0, int slot1, int slot2);
        int getSlot(int index) const;  // 0=translation, 1=rotation, 2=scale; -1 if disabled

    private:
        InstancingData();
        unsigned int _flag;
        int _slots[3];
    };

    /** Small helpers shared by the headless CTest programs. They are kept in the
        readerwriter library so test sources do not need a private test-header. */
    namespace Test
    {
        static const int kSkipReturnCode = 77;

        OSGVERSE_RW_EXPORT std::string envString(const char* name);
        OSGVERSE_RW_EXPORT bool makeDirectories(const std::string& path);
        OSGVERSE_RW_EXPORT bool readFile(const std::string& file, std::string& content);

        /** Per-test context: fixture/output paths, assertions and the RESULT line. */
        class OSGVERSE_RW_EXPORT Context
        {
        public:
            explicit Context(const std::string& testName);

            /** Consume --out/--data/--verbose after globalInitialize(). */
            void parse(osg::ArgumentParser& arguments);
            const std::string& name() const { return _name; }
            const std::string& outputDir() const { return _outDir; }
            const std::string& dataDir() const { return _dataDir; }

            std::string fixture(const std::string& relative, bool required = true);
            std::string output(const std::string& file);

            void check(bool ok, const std::string& what);
            void checkEqual(int actual, int expected, const std::string& what);

            template<typename T>
            void checkEqual(const T& actual, const T& expected, const std::string& what)
            {
                bool ok = (actual == expected);
                if (!_verbose && ok) { check(true, what); return; }
                std::ostringstream oss;
                oss << what << " (expected '" << expected << "', got '" << actual << "')";
                check(ok, oss.str());
            }

            void note(const std::string& text);
            int failures() const { return _failures; }
            int finish();
            int skip(const std::string& reason);

        protected:
            std::string _name, _outDir, _dataDir;
            int _checks, _failures;
            bool _verbose, _finished;
        };
    }
}

#endif
