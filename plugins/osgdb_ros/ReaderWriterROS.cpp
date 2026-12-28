#include <osg/io_utils>
#include <osg/ValueObject>
#include <osg/Image>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Texture2D>
#include <osgDB/Archive>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/Options>
#include <osgDB/ReadFile>
#include <osgDB/Registry>

#include "RosBagInput.h"

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

// ROS bag archive plugin (ROS1 .bag v2.0, ROS2 .db3 and .mcap), modelled after osgdb_zip:
//   - osgDB::openArchive("sample.bag", READ) returns a ROSArchive
//   - archive->getFileNames(list) lists topics as entries (e.g. "/camera/image_raw")
//   - archive->readImage(entry) decodes sensor_msgs/Image or CompressedImage to osg::Image
//   - archive->readNode(entry) wraps decoded image topics in a textured quad node
//   - archive->readObject(entry) returns a ROSMessageObject carrying raw message bytes and
//     metadata through user values: "Topic", "MessageType", "Serialization", "TimestampNs",
//     "TimestampSec", "MessageIndex", "MessageCount", "RawSize", "RawData"
//   - Option "MessageIndex=<n>" selects which message of the topic to read (default 0)
//   - Entry selection also works through OSG archive syntax: "sample.bag/camera/image_raw"

namespace
{
    enum ROSObjectType { ROS_OBJECT, ROS_IMAGE, ROS_HEIGHTFIELD, ROS_NODE, ROS_SHADER };

    static uint32_t readU32LE(const unsigned char* p)
    {
        return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16)
            | ((uint32_t)p[3] << 24);
    }

    static uint32_t readU32BE(const unsigned char* p)
    {
        return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8)
            | (uint32_t)p[3];
    }

    static std::string normalizeEntryName(const std::string& name)
    {
        std::string key = name;
        for (size_t i = 0; i < key.size(); ++i)
            if (key[i] == '\\') key[i] = '/';
        while (key.size() > 1 && key[key.size() - 1] == '/') key.erase(key.size() - 1);
        if (!key.empty() && key[0] != '/') key.insert(key.begin(), '/');
        return key;
    }

    static std::string normalizeRosType(const std::string& type)
    {
        size_t pos = type.find("/msg/");
        if (pos == std::string::npos) return type;
        return type.substr(0, pos) + "/" + type.substr(pos + 5);
    }

    class ROSMessageObject : public osg::Object
    {
    public:
        ROSMessageObject() : _timestampNs(0), _messageIndex(0), _messageCount(0) {}
        ROSMessageObject(const ROSMessageObject& obj,
                         const osg::CopyOp& copyop = osg::CopyOp::SHALLOW_COPY)
        : osg::Object(obj, copyop), _topic(obj._topic), _type(obj._type),
          _rawType(obj._rawType), _serializationFormat(obj._serializationFormat),
          _timestampNs(obj._timestampNs), _messageIndex(obj._messageIndex),
          _messageCount(obj._messageCount), _data(obj._data) {}
        META_Object(osgVerse, ROSMessageObject)

        void setMessage(const osgVerse::ROSMessageData& message)
        {
            _topic = message.topic; _type = message.type; _rawType = message.rawType;
            _serializationFormat = message.serializationFormat;
            _timestampNs = message.timestampNs;
            _messageIndex = message.index; _messageCount = message.count;
            _data = message.data;
        }

        const std::string& getTopic() const { return _topic; }
        const std::string& getMessageType() const { return _type; }
        const std::string& getSerializationFormat() const { return _serializationFormat; }
        unsigned long long getTimestampNs() const { return _timestampNs; }
        unsigned long long getMessageIndex() const { return _messageIndex; }
        unsigned long long getMessageCount() const { return _messageCount; }
        const std::vector<unsigned char>& getRawData() const { return _data; }

    protected:
        std::string _topic, _type, _rawType, _serializationFormat;
        unsigned long long _timestampNs, _messageIndex, _messageCount;
        std::vector<unsigned char> _data;
    };

    // --------------------------------------------------------------------- //

    class Ros1Reader
    {
    public:
        explicit Ros1Reader(const std::vector<unsigned char>& data)
        : _data(data.empty() ? NULL : &data[0]), _size(data.size()), _offset(0) {}

        bool readU8(unsigned char& value)
        {
            if (_offset >= _size) return false;
            value = _data[_offset++]; return true;
        }

        bool readU32(uint32_t& value)
        {
            if (_size - _offset < 4) return false;
            value = readU32LE(_data + _offset); _offset += 4; return true;
        }

        bool readString(std::string& value)
        {
            uint32_t len = 0;
            if (!readU32(len) || (size_t)len > _size - _offset) return false;
            value.assign((const char*)_data + _offset, (size_t)len);
            _offset += (size_t)len; return true;
        }

        bool readBytes(const unsigned char*& ptr, size_t& len)
        {
            uint32_t size = 0;
            if (!readU32(size) || (size_t)size > _size - _offset) return false;
            ptr = _data + _offset; len = (size_t)size; _offset += (size_t)size; return true;
        }

    private:
        const unsigned char* _data;
        size_t _size, _offset;
    };

    class CdrReader
    {
    public:
        explicit CdrReader(const std::vector<unsigned char>& data)
        : _data(data.empty() ? NULL : &data[0]), _size(data.size()), _offset(4),
          _littleEndian(true)
        {
            if (_size >= 4) _littleEndian = (_data[1] & 0x01) != 0;
        }

        bool valid() const { return _size >= 4; }

        bool alignTo(size_t alignment)
        {
            if (_offset < 4) return false;
            size_t relative = (_offset - 4) % alignment;
            if (relative != 0) _offset += alignment - relative;
            return _offset <= _size;
        }

        bool readU8(unsigned char& value)
        {
            if (_offset >= _size) return false;
            value = _data[_offset++]; return true;
        }

        bool readI32(int32_t& value)
        {
            uint32_t raw = 0;
            if (!readU32(raw)) return false;
            value = (int32_t)raw; return true;
        }

        bool readU32(uint32_t& value)
        {
            if (!alignTo(4) || _size - _offset < 4) return false;
            value = _littleEndian ? readU32LE(_data + _offset) : readU32BE(_data + _offset);
            _offset += 4; return true;
        }

        bool readString(std::string& value)
        {
            uint32_t len = 0;
            if (!readU32(len) || (size_t)len > _size - _offset) return false;
            if (len <= 1) value.clear();
            else value.assign((const char*)_data + _offset, (size_t)len - 1);
            _offset += (size_t)len; return true;
        }

        bool readBytes(const unsigned char*& ptr, size_t& len)
        {
            uint32_t size = 0;
            if (!readU32(size) || (size_t)size > _size - _offset) return false;
            ptr = _data + _offset; len = (size_t)size; _offset += (size_t)size; return true;
        }

    private:
        const unsigned char* _data;
        size_t _size, _offset;
        bool _littleEndian;
    };

    // --------------------------------------------------------------------- //

    static osg::ref_ptr<osg::Image> createRawImage(
        const unsigned char* src, size_t srcLen, uint32_t width, uint32_t height,
        const std::string& encoding, uint32_t step, unsigned char isBigEndian)
    {
        if (!src || srcLen == 0 || width == 0 || height == 0) return NULL;
        if ((uint64_t)width * height > (uint64_t)1 << 28) return NULL;

        std::string enc = osgDB::convertToLowerCase(encoding);
        int components = 0; GLenum pixelFormat = GL_RGB; bool swapRB = false;
        if (enc == "rgb8") { components = 3; pixelFormat = GL_RGB; }
        else if (enc == "bgr8") { components = 3; pixelFormat = GL_RGB; swapRB = true; }
        else if (enc == "rgba8") { components = 4; pixelFormat = GL_RGBA; }
        else if (enc == "bgra8") { components = 4; pixelFormat = GL_RGBA; swapRB = true; }
        else if (enc == "mono8" || enc == "8uc1") { components = 1; pixelFormat = GL_LUMINANCE; }
        else
        {
            osg::notify(osg::WARN) << "[osgdb_verse_ros] Unsupported image encoding: "
                                   << encoding << std::endl;
            return NULL;
        }
        (void)isBigEndian;

        uint64_t rowBytes = (uint64_t)width * (uint64_t)components;
        if ((uint64_t)step < rowBytes) return NULL;
        if ((uint64_t)step * height > srcLen) return NULL;

        osg::ref_ptr<osg::Image> image = new osg::Image;
        image->allocateImage(width, height, 1, pixelFormat, GL_UNSIGNED_BYTE, 1);
        if (!image->data()) return NULL;
        size_t dstStride = image->getRowSizeInBytes();
        unsigned char* dst = image->data();
        for (uint32_t y = 0; y < height; ++y)
        {
            const unsigned char* srcRow =
                src + (size_t)(height - 1 - y) * (size_t)step;  // ROS rows are top-down
            unsigned char* dstRow = dst + (size_t)y * dstStride;
            if (!swapRB)
                memcpy(dstRow, srcRow, (size_t)rowBytes);
            else if (components == 3)
            {
                for (uint32_t x = 0; x < width; ++x)
                {
                    dstRow[x * 3 + 0] = srcRow[x * 3 + 2];
                    dstRow[x * 3 + 1] = srcRow[x * 3 + 1];
                    dstRow[x * 3 + 2] = srcRow[x * 3 + 0];
                }
            }
            else
            {
                for (uint32_t x = 0; x < width; ++x)
                {
                    dstRow[x * 4 + 0] = srcRow[x * 4 + 2];
                    dstRow[x * 4 + 1] = srcRow[x * 4 + 1];
                    dstRow[x * 4 + 2] = srcRow[x * 4 + 0];
                    dstRow[x * 4 + 3] = srcRow[x * 4 + 3];
                }
            }
        }
        return image;
    }

    static osg::ref_ptr<osg::Image> decodeCompressedBytes(
        const std::vector<unsigned char>& bytes, const std::string& format,
        const osgDB::Options* options)
    {
        if (bytes.empty()) return NULL;
        const unsigned char* data = &bytes[0];
        std::string fmt = osgDB::convertToLowerCase(format), ext;
        if (fmt.find("jpeg") != std::string::npos || fmt.find("jpg") != std::string::npos)
            ext = "jpg";
        else if (fmt.find("png") != std::string::npos) ext = "png";
        else if (fmt.find("webp") != std::string::npos) ext = "webp";
        else if (fmt.find("bmp") != std::string::npos) ext = "bmp";
        if (ext.empty())
        {
            if (bytes.size() >= 3 && data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF)
                ext = "jpg";
            else if (bytes.size() >= 8 && data[0] == 0x89 && data[1] == 0x50 &&
                     data[2] == 0x4E && data[3] == 0x47)
                ext = "png";
        }
        if (ext.empty()) return NULL;

        osgDB::ReaderWriter* rw =
            osgDB::Registry::instance()->getReaderWriterForExtension(ext);
        if (!rw) return NULL;
        std::string content((const char*)data, bytes.size());
        std::istringstream stream(content, std::ios::in | std::ios::binary);
        osgDB::ReaderWriter::ReadResult result = rw->readImage(stream, options);
        if (!result.validImage()) return NULL;
        return result.takeImage();
    }

    static osg::ref_ptr<osg::Image> decodeImageMessage(
        const osgVerse::ROSMessageData& message, const osgDB::Options* options,
        std::string& frameId, uint64_t& headerStampNs)
    {
        frameId.clear(); headerStampNs = 0;
        std::string type = normalizeRosType(message.type.empty() ? message.rawType
                                                                 : message.type);
        bool ros1 = (message.serializationFormat == "ros1");

        if (type == "sensor_msgs/Image")
        {
            uint32_t width = 0, height = 0, step = 0;
            std::string encoding; unsigned char bigEndian = 0;
            const unsigned char* ptr = NULL; size_t len = 0;
            if (ros1)
            {
                Ros1Reader reader(message.data);
                uint32_t seq = 0, sec = 0, nsec = 0;
                if (!reader.readU32(seq) || !reader.readU32(sec) || !reader.readU32(nsec) ||
                    !reader.readString(frameId) || !reader.readU32(height) ||
                    !reader.readU32(width) || !reader.readString(encoding) ||
                    !reader.readU8(bigEndian) || !reader.readU32(step) ||
                    !reader.readBytes(ptr, len))
                    return NULL;
                headerStampNs = (uint64_t)sec * 1000000000ULL + nsec;
            }
            else
            {
                CdrReader reader(message.data);
                if (!reader.valid()) return NULL;
                int32_t sec = 0; uint32_t nsec = 0;
                if (!reader.readI32(sec) || !reader.readU32(nsec) ||
                    !reader.readString(frameId) || !reader.readU32(height) ||
                    !reader.readU32(width) || !reader.readString(encoding) ||
                    !reader.readU8(bigEndian) || !reader.readU32(step) ||
                    !reader.readBytes(ptr, len))
                    return NULL;
                if (sec >= 0) headerStampNs = (uint64_t)sec * 1000000000ULL + nsec;
            }
            return createRawImage(ptr, len, width, height, encoding, step, bigEndian);
        }
        if (type == "sensor_msgs/CompressedImage")
        {
            std::string format;
            const unsigned char* ptr = NULL; size_t len = 0;
            if (ros1)
            {
                Ros1Reader reader(message.data);
                uint32_t seq = 0, sec = 0, nsec = 0;
                if (!reader.readU32(seq) || !reader.readU32(sec) || !reader.readU32(nsec) ||
                    !reader.readString(frameId) || !reader.readString(format) ||
                    !reader.readBytes(ptr, len))
                    return NULL;
                headerStampNs = (uint64_t)sec * 1000000000ULL + nsec;
            }
            else
            {
                CdrReader reader(message.data);
                if (!reader.valid()) return NULL;
                int32_t sec = 0; uint32_t nsec = 0;
                if (!reader.readI32(sec) || !reader.readU32(nsec) ||
                    !reader.readString(frameId) || !reader.readString(format) ||
                    !reader.readBytes(ptr, len))
                    return NULL;
                if (sec >= 0) headerStampNs = (uint64_t)sec * 1000000000ULL + nsec;
            }
            if (!ptr || len == 0) return NULL;
            std::vector<unsigned char> bytes(ptr, ptr + len);
            return decodeCompressedBytes(bytes, format, options);
        }
        return NULL;
    }

    static void decorateImage(osg::Image& image, const osgVerse::ROSMessageData& message,
                              const std::string& frameId, uint64_t headerStampNs)
    {
        image.setName(normalizeEntryName(message.topic));
        image.setUserValue("Topic", message.topic);
        image.setUserValue("MessageType", message.type);
        image.setUserValue("Serialization", message.serializationFormat);
        image.setUserValue("TimestampNs", std::to_string(message.timestampNs));
        image.setUserValue("TimestampSec", (double)message.timestampNs * 1e-9);
        image.setUserValue("MessageIndex", (int)message.index);
        image.setUserValue("MessageCount", (int)message.count);
        if (!frameId.empty()) image.setUserValue("FrameId", frameId);
        if (headerStampNs != 0)
            image.setUserValue("HeaderStampSec", (double)headerStampNs * 1e-9);
    }

    static osg::ref_ptr<osg::Node> createImageNode(osg::Image* image,
                                                   const std::string& name)
    {
        float aspect = (image && image->t() > 0) ? (float)image->s() / (float)image->t()
                                                 : 1.0f;
        float w = 2.0f * aspect, h = 2.0f;
        osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array;
        vertices->push_back(osg::Vec3(-w * 0.5f, -h * 0.5f, 0.0f));
        vertices->push_back(osg::Vec3(w * 0.5f, -h * 0.5f, 0.0f));
        vertices->push_back(osg::Vec3(w * 0.5f, h * 0.5f, 0.0f));
        vertices->push_back(osg::Vec3(-w * 0.5f, h * 0.5f, 0.0f));

        osg::ref_ptr<osg::Vec2Array> texCoords = new osg::Vec2Array;
        texCoords->push_back(osg::Vec2(0.0f, 0.0f));
        texCoords->push_back(osg::Vec2(1.0f, 0.0f));
        texCoords->push_back(osg::Vec2(1.0f, 1.0f));
        texCoords->push_back(osg::Vec2(0.0f, 1.0f));

        osg::ref_ptr<osg::Vec3Array> normals = new osg::Vec3Array;
        normals->push_back(osg::Vec3(0.0f, 0.0f, 1.0f));
        osg::ref_ptr<osg::DrawElementsUInt> quad = new osg::DrawElementsUInt(GL_QUADS);
        quad->push_back(0); quad->push_back(1); quad->push_back(2); quad->push_back(3);

        osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
        geom->setVertexArray(vertices.get());
        geom->setTexCoordArray(0, texCoords.get(), osg::Array::BIND_PER_VERTEX);
        geom->setNormalArray(normals.get(), osg::Array::BIND_OVERALL);
        geom->addPrimitiveSet(quad.get());

        osg::ref_ptr<osg::Texture2D> texture = new osg::Texture2D;
        texture->setImage(image);
        texture->setResizeNonPowerOfTwoHint(false);

        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->setName(name);
        geode->addDrawable(geom.get());
        osg::StateSet* stateset = geode->getOrCreateStateSet();
        stateset->setTextureAttributeAndModes(0, texture.get(), osg::StateAttribute::ON);
        stateset->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
        return geode;
    }

    static osg::ref_ptr<osg::Object> createMessageObject(
        const osgVerse::ROSMessageData& message)
    {
        osg::ref_ptr<ROSMessageObject> object = new ROSMessageObject;
        object->setMessage(message);
        object->setName(normalizeEntryName(message.topic));
        object->setUserValue("Topic", message.topic);
        object->setUserValue("MessageType", message.type);
        object->setUserValue("RawMessageType", message.rawType);
        object->setUserValue("Serialization", message.serializationFormat);
        object->setUserValue("TimestampNs", std::to_string(message.timestampNs));
        object->setUserValue("TimestampSec", (double)message.timestampNs * 1e-9);
        object->setUserValue("MessageIndex", (int)message.index);
        object->setUserValue("MessageCount", (int)message.count);
        object->setUserValue("RawSize", (int)message.data.size());
        if (!message.data.empty())
            object->setUserValue(
                "RawData", std::string((const char*)&message.data[0], message.data.size()));
        return object;
    }

    // --------------------------------------------------------------------- //

    class ROSArchive : public osgDB::Archive
    {
    public:
        ROSArchive() {}
        virtual ~ROSArchive() { close(); }

        virtual const char* libraryName() const { return "osgVerse"; }
        virtual const char* className() const { return "ROSArchive"; }
        virtual bool acceptsExtension(const std::string& /*ext*/) const { return true; }

        bool open(const std::string& fileName, const osgDB::Options* options)
        {
            close();
            _fileName = fileName;
            _input = osgVerse::createROSInput(fileName, options);
            if (!_input.valid()) return false;
            std::vector<osgVerse::ROSTopicInfo> topics;
            if (!_input->getTopics(topics)) return false;
            _topics.swap(topics);
            for (size_t i = 0; i < _topics.size(); ++i)
                _entryLookup[normalizeEntryName(_topics[i].name)] = i;
            return true;
        }

        virtual void close()
        {
            _input = NULL; _topics.clear(); _entryLookup.clear(); _fileName.clear();
        }

        virtual std::string getArchiveFileName() const { return _fileName; }
        virtual std::string getMasterFileName() const { return std::string(); }

        virtual bool fileExists(const std::string& filename) const
        {
            return _entryLookup.find(normalizeEntryName(filename)) != _entryLookup.end();
        }

        virtual osgDB::FileType getFileType(const std::string& filename) const
        {
            return fileExists(filename) ? osgDB::REGULAR_FILE : osgDB::FILE_NOT_FOUND;
        }

        virtual bool getFileNames(osgDB::DirectoryContents& fileNames) const
        {
            if (!_input.valid()) return false;
            osgDB::DirectoryContents result;
            for (size_t i = 0; i < _topics.size(); ++i)
                result.push_back(normalizeEntryName(_topics[i].name));
            fileNames.swap(result);
            return true;
        }

        osgDB::ReaderWriter::ReadResult readFile(ROSObjectType type, const std::string& name,
                                                 const osgDB::Options* options) const
        {
            if (!_input.valid()) return ReadResult::FILE_NOT_HANDLED;
            if (type != ROS_OBJECT && type != ROS_IMAGE && type != ROS_NODE)
                return ReadResult::FILE_NOT_HANDLED;
            std::map<std::string, size_t>::const_iterator itr =
                _entryLookup.find(normalizeEntryName(name));
            if (itr == _entryLookup.end()) return ReadResult::FILE_NOT_FOUND;

            const osgVerse::ROSTopicInfo& info = _topics[itr->second];
            unsigned long long index = 0;
            if (options)
            {
                std::string value = options->getPluginStringData("MessageIndex");
                if (!value.empty()) index = strtoull(value.c_str(), NULL, 10);
            }

            osgVerse::ROSMessageData message;
            if (!_input->readMessage(info.name, index, message))
                return ReadResult("Failed to read message " + std::to_string(index) +
                                  " of topic \"" + info.name + "\"");

            if (type == ROS_OBJECT) return ReadResult(createMessageObject(message));
            if (type == ROS_IMAGE || type == ROS_NODE)
            {
                std::string frameId; uint64_t headerStampNs = 0;
                osg::ref_ptr<osg::Image> image =
                    decodeImageMessage(message, options, frameId, headerStampNs);
                if (!image.valid())
                    return ReadResult("Topic \"" + info.name + "\" (" + info.type +
                                      ") is not a decodable ROS image");
                decorateImage(*image, message, frameId, headerStampNs);
                if (type == ROS_IMAGE) return ReadResult(image);
                return ReadResult(createImageNode(image.get(), normalizeEntryName(info.name)));
            }
            return ReadResult::FILE_NOT_HANDLED;
        }

        virtual ReadResult readObject(const std::string& f, const Options* o = NULL) const
        { return readFile(ROS_OBJECT, f, o); }
        virtual ReadResult readImage(const std::string& f, const Options* o = NULL) const
        { return readFile(ROS_IMAGE, f, o); }
        virtual ReadResult readHeightField(const std::string& f, const Options* o = NULL) const
        { return readFile(ROS_HEIGHTFIELD, f, o); }
        virtual ReadResult readNode(const std::string& f, const Options* o = NULL) const
        { return readFile(ROS_NODE, f, o); }
        virtual ReadResult readShader(const std::string& f, const Options* o = NULL) const
        { return readFile(ROS_SHADER, f, o); }

        virtual WriteResult writeObject(const osg::Object&, const std::string&,
                                        const Options* = NULL) const
        { return WriteResult::FILE_NOT_HANDLED; }
        virtual WriteResult writeImage(const osg::Image&, const std::string&,
                                       const Options* = NULL) const
        { return WriteResult::FILE_NOT_HANDLED; }
        virtual WriteResult writeHeightField(const osg::HeightField&, const std::string&,
                                             const Options* = NULL) const
        { return WriteResult::FILE_NOT_HANDLED; }
        virtual WriteResult writeNode(const osg::Node&, const std::string&,
                                      const Options* = NULL) const
        { return WriteResult::FILE_NOT_HANDLED; }
        virtual WriteResult writeShader(const osg::Shader&, const std::string&,
                                        const Options* = NULL) const
        { return WriteResult::FILE_NOT_HANDLED; }

    private:
        osg::ref_ptr<osgVerse::ROSBagInput> _input;
        std::string _fileName;
        std::vector<osgVerse::ROSTopicInfo> _topics;
        std::map<std::string, size_t> _entryLookup;
    };

    // --------------------------------------------------------------------- //

    class ReaderWriterROS : public osgDB::ReaderWriter
    {
    public:
        ReaderWriterROS()
        {
            supportsExtension("verse_ros", "Pseudo file extension, used to select the ROS bag plugin.");
            supportsExtension("bag", "ROS1 bag archive (v2.0)");
            supportsExtension("rosbag", "ROS1 bag archive (v2.0)");
            supportsExtension("db3", "ROS2 sqlite3 bag archive");
            supportsExtension("mcap", "MCAP archive (ROS2 bag)");
            supportsOption("MessageIndex=<n>",
                           "Index of the message to read within a topic, default is 0");

            osgDB::Registry* registry = osgDB::Registry::instance();
            registry->addArchiveExtension("bag");
            registry->addArchiveExtension("rosbag");
            registry->addArchiveExtension("db3");
            registry->addArchiveExtension("mcap");
        }

        virtual const char* className() const
        { return "[osgVerse] ROS1 bag / ROS2 db3 archive reader"; }

        virtual ReadResult openArchive(const std::string& file, ArchiveStatus status,
                                       unsigned int /*indexBlockSize*/,
                                       const Options* options) const
        {
            if (status != osgDB::ReaderWriter::READ) return ReadResult::FILE_NOT_HANDLED;
            std::string ext = osgDB::getLowerCaseFileExtension(file);
            if (!acceptsExtension(ext)) return ReadResult::FILE_NOT_HANDLED;

            std::string fileName = (ext == "verse_ros") ? osgDB::getNameLessExtension(file)
                                                         : file;
            std::string realFileName = osgDB::findDataFile(fileName, options);
            if (realFileName.empty())
            {
                std::ifstream check(fileName.c_str(), std::ios::in | std::ios::binary);
                if (!check.good()) return ReadResult::FILE_NOT_FOUND;
                realFileName = fileName;
            }
            osg::ref_ptr<ROSArchive> archive = new ROSArchive;
            if (!archive->open(realFileName, options))
                return ReadResult("Failed to open ROS bag \"" + realFileName + "\"");
            return ReadResult(archive);
        }

        virtual ReadResult readObject(const std::string& file, const Options* options) const
        { return readFile(ROS_OBJECT, file, options); }
        virtual ReadResult readImage(const std::string& file, const Options* options) const
        { return readFile(ROS_IMAGE, file, options); }
        virtual ReadResult readHeightField(const std::string& file, const Options* options) const
        { return readFile(ROS_HEIGHTFIELD, file, options); }
        virtual ReadResult readNode(const std::string& file, const Options* options) const
        { return readFile(ROS_NODE, file, options); }
        virtual ReadResult readShader(const std::string& file, const Options* options) const
        { return readFile(ROS_SHADER, file, options); }

        virtual WriteResult writeObject(const osg::Object&, const std::string& file,
                                        const Options* options) const
        { return writeFile(ROS_OBJECT, file, options); }
        virtual WriteResult writeImage(const osg::Image&, const std::string& file,
                                       const Options* options) const
        { return writeFile(ROS_IMAGE, file, options); }
        virtual WriteResult writeHeightField(const osg::HeightField&, const std::string& file,
                                             const Options* options) const
        { return writeFile(ROS_HEIGHTFIELD, file, options); }
        virtual WriteResult writeNode(const osg::Node&, const std::string& file,
                                      const Options* options) const
        { return writeFile(ROS_NODE, file, options); }
        virtual WriteResult writeShader(const osg::Shader&, const std::string& file,
                                        const Options* options) const
        { return writeFile(ROS_SHADER, file, options); }

    private:
        ReadResult readFile(ROSObjectType type, const std::string& file,
                            const Options* options) const
        {
            std::string ext = osgDB::getLowerCaseFileExtension(file);
            if (!acceptsExtension(ext)) return ReadResult::FILE_NOT_HANDLED;
            std::string fileName = (ext == "verse_ros") ? osgDB::getNameLessExtension(file)
                                                         : file;
            ReadResult result = openArchive(fileName, osgDB::Archive::READ, 4096, options);
            if (!result.validArchive()) return result;

            osg::ref_ptr<osgDB::Archive> archive = result.getArchive();
            if (!options || (options->getObjectCacheHint() & Options::CACHE_ARCHIVES))
                osgDB::Registry::instance()->addToArchiveCache(fileName, archive.get());

            osg::ref_ptr<Options> localOptions =
                options ? options->cloneOptions() : new Options;
            localOptions->setDatabasePath(fileName);

            osgDB::Archive::FileNameList names;
            if (!archive->getFileNames(names)) return ReadResult::FILE_NOT_FOUND;
            for (size_t i = 0; i < names.size(); ++i)
            {
                ReadResult rr;
                switch (type)
                {
                case ROS_OBJECT: rr = archive->readObject(names[i], localOptions.get()); break;
                case ROS_IMAGE: rr = archive->readImage(names[i], localOptions.get()); break;
                case ROS_HEIGHTFIELD:
                    rr = archive->readHeightField(names[i], localOptions.get()); break;
                case ROS_NODE: rr = archive->readNode(names[i], localOptions.get()); break;
                case ROS_SHADER: rr = archive->readShader(names[i], localOptions.get()); break;
                }
                if (rr.success()) return rr;
            }
            return ReadResult::FILE_NOT_FOUND;
        }

        WriteResult writeFile(ROSObjectType /*type*/, const std::string& file,
                              const Options* options) const
        {
            std::string ext = osgDB::getLowerCaseFileExtension(file);
            if (!acceptsExtension(ext)) return WriteResult::FILE_NOT_HANDLED;
            (void)options;
            return WriteResult::FILE_NOT_HANDLED;
        }
    };
}

REGISTER_OSGPLUGIN(verse_ros, ReaderWriterROS)
