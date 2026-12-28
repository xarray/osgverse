#include "IotPoint.h"
#include <osgDB/Options>
#include "Utilities.h"
#include "3rdparty/picojson.h"

#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace osgVerse
{
    static void setIotPointError(std::string* error, const std::string& message)
    {
        if (error) *error = message;
    }

    static double currentTimestamp()
    {
        return std::chrono::duration_cast<std::chrono::duration<double> >(
            std::chrono::system_clock::now().time_since_epoch()).count();
    }

    static std::string toLowerString(const std::string& str)
    {
        std::string result = str;
        for (size_t i = 0; i < result.size(); ++i)
            result[i] = (char)std::tolower((unsigned char)result[i]);
        return result;
    }

    static std::string formatNumber(double value)
    {
        if (std::isfinite(value) && value == (double)(int64_t)value
            && std::fabs(value) < 9.0e15)
            return std::to_string((int64_t)value);
        std::ostringstream oss; oss << std::setprecision(17) << value; return oss.str();
    }

    // IotPointValue //////////////////////////////////////////////////////////
    IotPointValue IotPointValue::fromBool(bool value)
    {
        IotPointValue v; v.type = Bool; v.quality = Good; v.boolValue = value;
        v.intValue = value ? 1 : 0; v.timestamp = currentTimestamp(); return v;
    }

    IotPointValue IotPointValue::fromSigned(int64_t value, Type targetType)
    {
        IotPointValue v; v.type = targetType; v.quality = Good; v.intValue = value;
        v.boolValue = value != 0; v.timestamp = currentTimestamp(); return v;
    }

    IotPointValue IotPointValue::fromUnsigned(uint64_t value, Type targetType)
    {
        IotPointValue v; v.type = targetType; v.quality = Good; v.uintValue = value;
        v.boolValue = value != 0; v.timestamp = currentTimestamp(); return v;
    }

    IotPointValue IotPointValue::fromDouble(double value, Type targetType)
    {
        IotPointValue v; v.type = targetType; v.quality = Good; v.doubleValue = value;
        v.boolValue = value != 0.0; v.timestamp = currentTimestamp(); return v;
    }

    IotPointValue IotPointValue::fromString(const std::string& value)
    {
        IotPointValue v; v.type = String; v.quality = Good; v.stringValue = value;
        v.timestamp = currentTimestamp(); return v;
    }

    bool IotPointValue::toBool() const
    {
        switch (type)
        {
        case Bool: return boolValue;
        case Int16: case Int32: case Int64: return intValue != 0;
        case UInt16: case UInt32: case UInt64: return uintValue != 0;
        case Float: case Double: return doubleValue != 0.0;
        case String: return !stringValue.empty();
        default: return false;
        }
    }

    int64_t IotPointValue::toInt() const
    {
        switch (type)
        {
        case Bool: return boolValue ? 1 : 0;
        case Int16: case Int32: case Int64: return intValue;
        case UInt16: case UInt32: case UInt64: return (int64_t)uintValue;
        case Float: case Double: return (int64_t)doubleValue;
        case String: return (int64_t)std::strtoll(stringValue.c_str(), NULL, 0);
        default: return 0;
        }
    }

    uint64_t IotPointValue::toUInt() const
    {
        switch (type)
        {
        case Bool: return boolValue ? 1 : 0;
        case Int16: case Int32: case Int64: return (uint64_t)intValue;
        case UInt16: case UInt32: case UInt64: return uintValue;
        case Float: case Double: return (uint64_t)doubleValue;
        case String: return (uint64_t)std::strtoull(stringValue.c_str(), NULL, 0);
        default: return 0;
        }
    }

    double IotPointValue::toDouble() const
    {
        switch (type)
        {
        case Bool: return boolValue ? 1.0 : 0.0;
        case Int16: case Int32: case Int64: return (double)intValue;
        case UInt16: case UInt32: case UInt64: return (double)uintValue;
        case Float: case Double: return doubleValue;
        case String: return std::strtod(stringValue.c_str(), NULL);
        default: return 0.0;
        }
    }

    std::string IotPointValue::toString() const
    {
        switch (type)
        {
        case Bool: return boolValue ? "true" : "false";
        case Int16: case Int32: case Int64: return std::to_string(intValue);
        case UInt16: case UInt32: case UInt64: return std::to_string(uintValue);
        case Float: case Double: return formatNumber(doubleValue);
        case String: return stringValue;
        default: return std::string();
        }
    }

    IotPointValue::Type IotPointValue::parseType(const std::string& name)
    {
        std::string key = toLowerString(name);
        if (key == "bool" || key == "boolean" || key == "bit") return Bool;
        if (key == "int16" || key == "short") return Int16;
        if (key == "uint16" || key == "ushort" || key == "word") return UInt16;
        if (key == "int32" || key == "int" || key == "dint") return Int32;
        if (key == "uint32" || key == "uint" || key == "udint" || key == "dword") return UInt32;
        if (key == "int64" || key == "long" || key == "lint") return Int64;
        if (key == "uint64" || key == "ulong" || key == "ulint" || key == "qword") return UInt64;
        if (key == "float" || key == "real") return Float;
        if (key == "double" || key == "lreal") return Double;
        if (key == "string" || key == "str") return String;
        return Invalid;
    }

    const char* IotPointValue::getTypeName(Type type)
    {
        switch (type)
        {
        case Bool: return "bool";
        case Int16: return "int16";
        case UInt16: return "uint16";
        case Int32: return "int32";
        case UInt32: return "uint32";
        case Int64: return "int64";
        case UInt64: return "uint64";
        case Float: return "float";
        case Double: return "double";
        case String: return "string";
        default: return "invalid";
        }
    }

    // IotPointDescriptor /////////////////////////////////////////////////////
    std::string IotPointDescriptor::getAttribute(const std::string& key,
                                              const std::string& defaultValue) const
    {
        std::map<std::string, std::string>::const_iterator it = attributes.find(key);
        return (it == attributes.end()) ? defaultValue : it->second;
    }

    // IotPointUrl ////////////////////////////////////////////////////////////
    bool parseIotPointUrl(const std::string& url, IotPointUrl& result)
    {
        result = IotPointUrl();
        size_t schemeEnd = url.find("://");
        if (schemeEnd == std::string::npos || schemeEnd == 0) return false;
        result.scheme = toLowerString(url.substr(0, schemeEnd));
        std::string rest = url.substr(schemeEnd + 3);

        size_t queryStart = rest.find('?');
        std::string queryString;
        if (queryStart != std::string::npos)
        {
            queryString = rest.substr(queryStart + 1);
            rest = rest.substr(0, queryStart);
        }

        std::string hostPart;
        if (rest.empty()) { /* no host or path */ }
        else if (rest[0] == '/') result.path = rest;
        else
        {
            size_t slash = rest.find('/');
            hostPart = (slash == std::string::npos) ? rest : rest.substr(0, slash);
            if (slash != std::string::npos) result.path = rest.substr(slash + 1);
        }

        if (!hostPart.empty())
        {
            std::string portStr;
            if (hostPart[0] == '[')
            {
                size_t close = hostPart.find(']');
                if (close == std::string::npos) return false;
                result.host = hostPart.substr(1, close - 1);
                if (close + 2 <= hostPart.size() && hostPart[close + 1] == ':')
                    portStr = hostPart.substr(close + 2);
            }
            else
            {
                size_t colon = hostPart.rfind(':');
                if (colon == std::string::npos) result.host = hostPart;
                else
                {
                    result.host = hostPart.substr(0, colon);
                    portStr = hostPart.substr(colon + 1);
                }
            }
            if (!portStr.empty())
            {
                char* end = NULL;
                long port = std::strtol(portStr.c_str(), &end, 10);
                if (!end || *end != '\0' || port <= 0 || port > 65535) return false;
                result.port = (int)port;
            }
        }

        size_t pos = 0;
        while (pos < queryString.size())
        {
            size_t amp = queryString.find('&', pos);
            std::string pair = (amp == std::string::npos) ? queryString.substr(pos)
                                                          : queryString.substr(pos, amp - pos);
            if (!pair.empty())
            {
                size_t eq = pair.find('=');
                std::string key = WebAuxiliary::urlDecode(pair.substr(0, eq));
                std::string value = (eq == std::string::npos) ? std::string()
                                                              : WebAuxiliary::urlDecode(pair.substr(eq + 1));
                if (!key.empty()) result.query[key] = value;
            }
            if (amp == std::string::npos) break;
            pos = amp + 1;
        }
        return true;
    }

    // IotPointConfig /////////////////////////////////////////////////////////
    static std::string valueToString(const picojson::value& value)
    {
        if (value.is<std::string>()) return value.get<std::string>();
        if (value.is<bool>()) return value.get<bool>() ? "true" : "false";
        if (value.is<double>()) return formatNumber(value.get<double>());
        return value.to_str();
    }

    static bool parseStringMap(const picojson::object& object,
                               std::map<std::string, std::string>& result,
                               const std::string& context, std::string* error)
    {
        for (picojson::object::const_iterator it = object.begin(); it != object.end(); ++it)
        {
            if (!it->second.is<std::string>() && !it->second.is<double>()
                && !it->second.is<bool>())
            {
                setIotPointError(error, context + "." + it->first + " must be a scalar");
                return false;
            }
            result[it->first] = valueToString(it->second);
        }
        return true;
    }

    bool loadIotPointConfigString(const std::string& json, IotPointConfig& config, std::string* error)
    {
        config = IotPointConfig();
        picojson::value root; std::string err = picojson::parse(root, json);
        if (!err.empty())
        {
            setIotPointError(error, "JSON parse error: " + err); return false;
        }
        if (!root.is<picojson::object>())
        {
            setIotPointError(error, "Point configuration root must be a JSON object"); return false;
        }

        const picojson::object& obj = root.get<picojson::object>();
        picojson::object::const_iterator urlIt = obj.find("url");
        if (urlIt == obj.end() || !urlIt->second.is<std::string>())
        {
            setIotPointError(error, "Point configuration requires a string \"url\""); return false;
        }
        config.url = urlIt->second.get<std::string>();

        picojson::object::const_iterator optIt = obj.find("options");
        if (optIt != obj.end())
        {
            if (!optIt->second.is<picojson::object>())
            {
                setIotPointError(error, "\"options\" must be a JSON object"); return false;
            }
            if (!parseStringMap(optIt->second.get<picojson::object>(), config.options,
                                "options", error)) return false;
        }

        picojson::object::const_iterator pointsIt = obj.find("points");
        if (pointsIt != obj.end())
        {
            if (!pointsIt->second.is<picojson::array>())
            {
                setIotPointError(error, "\"points\" must be a JSON array"); return false;
            }
            const picojson::array& points = pointsIt->second.get<picojson::array>();
            for (size_t i = 0; i < points.size(); ++i)
            {
                const std::string context = "points[" + std::to_string(i) + "]";
                if (!points[i].is<picojson::object>())
                {
                    setIotPointError(error, context + " must be a JSON object"); return false;
                }
                const picojson::object& po = points[i].get<picojson::object>();
                IotPointDescriptor descriptor;
                for (picojson::object::const_iterator it = po.begin(); it != po.end(); ++it)
                {
                    const std::string& key = it->first;
                    const picojson::value& val = it->second;
                    if (key == "id") descriptor.id = valueToString(val);
                    else if (key == "name") descriptor.name = valueToString(val);
                    else if (key == "address") descriptor.address = valueToString(val);
                    else if (key == "type")
                    {
                        descriptor.type = IotPointValue::parseType(valueToString(val));
                        if (descriptor.type == IotPointValue::Invalid)
                        {
                            setIotPointError(error, context + ".type is unknown: " + valueToString(val));
                            return false;
                        }
                    }
                    else if (key == "scale" && val.is<double>())
                        descriptor.scale = val.get<double>();
                    else if (key == "offset" && val.is<double>())
                        descriptor.offset = val.get<double>();
                    else if (key == "access")
                    {
                        std::string access = toLowerString(valueToString(val));
                        if (access == "readonly" || access == "read" || access == "r" || access == "ro")
                            descriptor.access = IotPointDescriptor::ReadOnly;
                        else if (access == "writeonly" || access == "write" || access == "w"
                                 || access == "wo")
                            descriptor.access = IotPointDescriptor::WriteOnly;
                        else if (access == "readwrite" || access == "rw")
                            descriptor.access = IotPointDescriptor::ReadWrite;
                        else
                        {
                            setIotPointError(error, context + ".access is unknown: " + access);
                            return false;
                        }
                    }
                    else if (key == "attributes")
                    {
                        if (!val.is<picojson::object>())
                        {
                            setIotPointError(error, context + ".attributes must be a JSON object");
                            return false;
                        }
                        if (!parseStringMap(val.get<picojson::object>(), descriptor.attributes,
                                            context + ".attributes", error)) return false;
                    }
                    else if (key == "byteOrder" || key == "unit" || key == "count" || key == "area")
                        descriptor.attributes[key] = valueToString(val);
                }
                if (descriptor.id.empty()) descriptor.id = descriptor.address;
                if (descriptor.id.empty())
                {
                    setIotPointError(error, context + " requires an \"id\" or \"address\"");
                    return false;
                }
                config.points.push_back(descriptor);
            }
        }
        return true;
    }

    bool loadIotPointConfig(const std::string& file, IotPointConfig& config, std::string* error)
    {
        std::ifstream fin(file.c_str(), std::ios::in | std::ios::binary);
        if (!fin)
        {
            setIotPointError(error, "Failed to open point configuration: " + file); return false;
        }
        std::ostringstream oss; oss << fin.rdbuf();
        return loadIotPointConfigString(oss.str(), config, error);
    }

    // IotPointDataSource /////////////////////////////////////////////////////
    bool IotPointDataSource::readPoints(const std::vector<IotPointDescriptor>& descriptors,
                                     std::vector<IotPointValue>& values, std::string* error)
    {
        values.clear(); values.reserve(descriptors.size());
        for (size_t i = 0; i < descriptors.size(); ++i)
        {
            IotPointValue value;
            if (!readPoint(descriptors[i], value, error)) return false;
            values.push_back(value);
        }
        return true;
    }

    bool IotPointDataSource::writePoints(const std::vector<IotPointDescriptor>& descriptors,
                                      const std::vector<IotPointValue>& values, std::string* error)
    {
        if (descriptors.size() != values.size())
        {
            setIotPointError(error, "Descriptor and value counts do not match"); return false;
        }
        for (size_t i = 0; i < descriptors.size(); ++i)
        {
            if (!writePoint(descriptors[i], values[i], error)) return false;
        }
        return true;
    }

    // IotPointDriverRegistry /////////////////////////////////////////////////
    IotPointDriverRegistry* IotPointDriverRegistry::instance()
    {
        static IotPointDriverRegistry s_instance; return &s_instance;
    }

    void IotPointDriverRegistry::registerDriver(const std::string& scheme, IotPointDriverFactory factory)
    {
        if (scheme.empty() || !factory) return;
        std::lock_guard<std::mutex> lock(_mutex);
        _drivers[toLowerString(scheme)] = factory;
    }

    void IotPointDriverRegistry::unregisterDriver(const std::string& scheme)
    {
        std::lock_guard<std::mutex> lock(_mutex);
        _drivers.erase(toLowerString(scheme));
    }

    bool IotPointDriverRegistry::hasDriver(const std::string& scheme) const
    {
        std::lock_guard<std::mutex> lock(_mutex);
        return _drivers.find(toLowerString(scheme)) != _drivers.end();
    }

    std::vector<std::string> IotPointDriverRegistry::getDriverSchemes() const
    {
        std::lock_guard<std::mutex> lock(_mutex);
        std::vector<std::string> names;
        for (std::map<std::string, IotPointDriverFactory>::const_iterator it = _drivers.begin();
             it != _drivers.end(); ++it)
            names.push_back(it->first);
        return names;
    }

    IotPointDataSource* IotPointDriverRegistry::createDataSource(
        const std::string& url, const std::map<std::string, std::string>& options,
        std::string* error) const
    {
        if (error) error->clear();
        IotPointUrl parsed;
        if (!parseIotPointUrl(url, parsed))
        {
            setIotPointError(error, "Invalid point source URL: " + url); return NULL;
        }
        IotPointDriverFactory factory;
        {
            std::lock_guard<std::mutex> lock(_mutex);
            std::map<std::string, IotPointDriverFactory>::const_iterator it = _drivers.find(parsed.scheme);
            if (it == _drivers.end())
            {
                setIotPointError(error, "No point driver registered for scheme: " + parsed.scheme);
                return NULL;
            }
            factory = it->second;
        }
        std::map<std::string, std::string> merged = parsed.query;
        for (std::map<std::string, std::string>::const_iterator it = options.begin();
             it != options.end(); ++it)
            merged[it->first] = it->second;
        if (!factory) { setIotPointError(error, "Invalid driver factory for: " + parsed.scheme); return NULL; }
        return factory(parsed, merged, error);
    }
}
