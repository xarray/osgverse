#ifndef MANA_READERWRITER_IOTPOINT_HPP
#define MANA_READERWRITER_IOTPOINT_HPP

#include <osg/Object>
#include <osg/Referenced>
#include "Export.h"
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace osgVerse
{
    /** Typed value of an IoT point, with a Unix timestamp (seconds) and quality flag */
    struct OSGVERSE_RW_EXPORT IotPointValue
    {
        enum Type { Invalid = 0, Bool, Int16, UInt16, Int32, UInt32, Int64, UInt64, Float, Double, String };
        enum Quality { Bad = 0, Uncertain, Good };

        Type type; Quality quality;
        bool boolValue; int64_t intValue; uint64_t uintValue;
        double doubleValue; std::string stringValue;
        double timestamp;

        IotPointValue() : type(Invalid), quality(Bad), boolValue(false), intValue(0),
                       uintValue(0), doubleValue(0.0), timestamp(0.0) {}

        static IotPointValue fromBool(bool value);
        static IotPointValue fromSigned(int64_t value, Type targetType = Int64);
        static IotPointValue fromUnsigned(uint64_t value, Type targetType = UInt64);
        static IotPointValue fromDouble(double value, Type targetType = Double);
        static IotPointValue fromString(const std::string& value);

        bool toBool() const;
        int64_t toInt() const;
        uint64_t toUInt() const;
        double toDouble() const;
        std::string toString() const;

        /** Parse a type name (e.g. "bool", "int16", "float", "string"), case-insensitive */
        static Type parseType(const std::string& name);
        static const char* getTypeName(Type type);
    };

    /** Description of one IoT point: address, data type, scaling and access rights.
        Protocol-specific settings (e.g. Modbus area/unit/byteOrder) go to attributes. */
    struct OSGVERSE_RW_EXPORT IotPointDescriptor
    {
        enum Access { ReadOnly = 0, WriteOnly, ReadWrite };

        std::string id, name, address;
        IotPointValue::Type type;
        double scale, offset;
        Access access;
        std::map<std::string, std::string> attributes;

        IotPointDescriptor() : type(IotPointValue::Double), scale(1.0), offset(0.0), access(ReadOnly) {}
        std::string getAttribute(const std::string& key, const std::string& defaultValue = "") const;
        bool isReadable() const { return access != WriteOnly; }
        bool isWritable() const { return access != ReadOnly; }
    };

    /** Parsed point source URL, e.g. modbus-tcp://192.168.1.10:502?unit=1 */
    struct OSGVERSE_RW_EXPORT IotPointUrl
    {
        std::string scheme, host, path;
        int port;
        std::map<std::string, std::string> query;

        IotPointUrl() : port(0) {}
    };

    /** Parse a point source URL into scheme, host, port, path and query parameters */
    OSGVERSE_RW_EXPORT bool parseIotPointUrl(const std::string& url, IotPointUrl& result);

    /** A point source configuration, usually loaded from a .iot JSON file:
        {
          "url": "modbus-tcp://127.0.0.1:502?unit=1",
          "options": { "timeout": "1000" },
          "points": [
            { "id": "temperature", "name": "Temperature", "address": "holding:0",
              "type": "float", "byteOrder": "ABCD", "scale": 1.0, "offset": 0.0,
              "access": "readwrite", "attributes": { "unit": "1" } }
          ]
        }
        Top-level point keys "byteOrder", "unit", "count" and "area" are also stored
        into attributes. */
    struct OSGVERSE_RW_EXPORT IotPointConfig
    {
        std::string url;
        std::map<std::string, std::string> options;
        std::vector<IotPointDescriptor> points;
    };
    OSGVERSE_RW_EXPORT bool loadIotPointConfig(const std::string& file, IotPointConfig& config,
                                            std::string* error = NULL);
    OSGVERSE_RW_EXPORT bool loadIotPointConfigString(const std::string& json, IotPointConfig& config,
                                                  std::string* error = NULL);

    /** osg::Object wrapper of IotPointConfig, returned by osgDB::readObjectFile("*.iot") */
    class OSGVERSE_RW_EXPORT IotPointConfigObject : public osg::Object
    {
    public:
        IotPointConfigObject() {}
        explicit IotPointConfigObject(const IotPointConfig& config) : _config(config) {}
        IotPointConfigObject(const IotPointConfigObject& obj,
                          const osg::CopyOp& copyop = osg::CopyOp::SHALLOW_COPY)
        : osg::Object(obj, copyop), _config(obj._config) {}
        META_Object(osgVerse, IotPointConfigObject)

        const IotPointConfig& getConfig() const { return _config; }
        IotPointConfig& getConfig() { return _config; }
        void setConfig(const IotPointConfig& config) { _config = config; }

    protected:
        IotPointConfig _config;
    };

    /** Abstract connection to a point source (PLC, meter, broker, database, ...) */
    class OSGVERSE_RW_EXPORT IotPointDataSource : public osg::Referenced
    {
    public:
        /** Open the underlying connection; returns false and fills error on failure */
        virtual bool connect(std::string* error = NULL) = 0;
        virtual void disconnect() = 0;
        virtual bool isConnected() const = 0;

        /** Read/write one point; implementations should connect on demand if needed */
        virtual bool readPoint(const IotPointDescriptor& descriptor, IotPointValue& value,
                               std::string* error = NULL) = 0;
        virtual bool writePoint(const IotPointDescriptor& descriptor, const IotPointValue& value,
                                std::string* error = NULL) = 0;

        /** Convenience batch helpers, default to calling readPoint/writePoint one by one */
        virtual bool readPoints(const std::vector<IotPointDescriptor>& descriptors,
                                std::vector<IotPointValue>& values, std::string* error = NULL);
        virtual bool writePoints(const std::vector<IotPointDescriptor>& descriptors,
                                 const std::vector<IotPointValue>& values, std::string* error = NULL);
    };

    /** Factory creating a point source from a parsed URL and merged options */
    typedef std::function<IotPointDataSource* (const IotPointUrl& url,
                                            const std::map<std::string, std::string>& options,
                                            std::string* error)> IotPointDriverFactory;

    /** Global registry of point source drivers, keyed by URL scheme (e.g. "modbus-tcp").
        Protocol plugins register their drivers here when loaded. */
    class OSGVERSE_RW_EXPORT IotPointDriverRegistry
    {
    public:
        static IotPointDriverRegistry* instance();

        void registerDriver(const std::string& scheme, IotPointDriverFactory factory);
        void unregisterDriver(const std::string& scheme);
        bool hasDriver(const std::string& scheme) const;
        std::vector<std::string> getDriverSchemes() const;

        /** Create a data source from a URL; query parameters are merged with options
            (explicit options take precedence). The caller owns the returned source. */
        IotPointDataSource* createDataSource(const std::string& url,
                                          const std::map<std::string, std::string>& options
                                              = std::map<std::string, std::string>(),
                                          std::string* error = NULL) const;

    protected:
        mutable std::mutex _mutex;
        std::map<std::string, IotPointDriverFactory> _drivers;
    };
}

#endif
