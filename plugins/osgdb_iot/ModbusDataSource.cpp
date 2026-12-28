#include "ModbusDataSource.h"
#include "libhv/all/hsocket.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sstream>

#ifndef _WIN32
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#endif

using namespace osgVerse;

namespace
{
    void setError(std::string* error, const std::string& message)
    {
        if (error) *error = message;
    }

    std::string toLowerCopy(const std::string& str)
    {
        std::string result = str;
        for (size_t i = 0; i < result.size(); ++i)
            result[i] = (char)std::tolower((unsigned char)result[i]);
        return result;
    }

    std::string trimCopy(const std::string& str)
    {
        size_t begin = 0, end = str.size();
        while (begin < end && std::isspace((unsigned char)str[begin])) ++begin;
        while (end > begin && std::isspace((unsigned char)str[end - 1])) --end;
        return str.substr(begin, end - begin);
    }

    bool parseIntValue(const std::string& text, int& value)
    {
        if (text.empty()) return false;
        char* end = NULL; errno = 0;
        long parsed = std::strtol(text.c_str(), &end, 0);
        if (errno != 0 || !end || *end != '\0') return false;
        value = (int)parsed; return true;
    }

    bool readOptionInt(const std::map<std::string, std::string>& options, const std::string& key,
                       int& value, int minValue, int maxValue, std::string* error)
    {
        std::map<std::string, std::string>::const_iterator it = options.find(key);
        if (it == options.end() || it->second.empty()) return true;
        int parsed = 0;
        if (!parseIntValue(it->second, parsed) || parsed < minValue || parsed > maxValue)
        {
            setError(error, "Invalid option " + key + "=" + it->second); return false;
        }
        value = parsed; return true;
    }

    void appendU16(std::vector<unsigned char>& buffer, unsigned short value)
    {
        buffer.push_back((unsigned char)((value >> 8) & 0xFF));
        buffer.push_back((unsigned char)(value & 0xFF));
    }

    unsigned short readU16BE(const unsigned char* p)
    { return (unsigned short)(((unsigned short)p[0] << 8) | p[1]); }

    uint32_t readU32BE(const unsigned char* p)
    {
        return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
    }

    uint64_t readU64BE(const unsigned char* p)
    {
        return ((uint64_t)readU32BE(p) << 32) | readU32BE(p + 4);
    }

    unsigned short calculateCRC16(const unsigned char* data, size_t size)
    {
        unsigned short crc = 0xFFFF;
        for (size_t i = 0; i < size; ++i)
        {
            crc ^= data[i];
            for (int bit = 0; bit < 8; ++bit)
                crc = (crc & 1) ? (unsigned short)((crc >> 1) ^ 0xA001) : (unsigned short)(crc >> 1);
        }
        return crc;
    }

    bool parseAddress(const IotPointDescriptor& descriptor, int& area, unsigned short& offset,
                      std::string* error)
    {
        std::string address = trimCopy(descriptor.address);
        std::string areaName, numberText;
        size_t colon = address.find(':');
        if (colon != std::string::npos)
        {
            areaName = toLowerCopy(trimCopy(address.substr(0, colon)));
            numberText = trimCopy(address.substr(colon + 1));
        }
        else
        {
            areaName = toLowerCopy(trimCopy(descriptor.getAttribute("area", "holding")));
            numberText = address;
        }

        int number = 0;
        if (!parseIntValue(numberText, number) || number < 0 || number > 65535)
        {
            setError(error, "Invalid Modbus point address: " + descriptor.address); return false;
        }
        offset = (unsigned short)number;

        if (areaName == "coil" || areaName == "co" || areaName == "0") area = 0;
        else if (areaName == "discrete" || areaName == "discreteinput" || areaName == "di"
                 || areaName == "1") area = 1;
        else if (areaName == "input" || areaName == "inputregister" || areaName == "ir"
                 || areaName == "3") area = 2;
        else if (areaName == "holding" || areaName == "holdingregister" || areaName == "hr"
                 || areaName == "4") area = 3;
        else
        {
            setError(error, "Unknown Modbus area: " + areaName); return false;
        }
        return true;
    }

    int getRegisterCount(const IotPointDescriptor& descriptor, std::string* error)
    {
        switch (descriptor.type)
        {
        case IotPointValue::Bool: case IotPointValue::Int16: case IotPointValue::UInt16: return 1;
        case IotPointValue::Int32: case IotPointValue::UInt32: case IotPointValue::Float: return 2;
        case IotPointValue::Int64: case IotPointValue::UInt64: case IotPointValue::Double: return 4;
        case IotPointValue::String:
        {
            int count = 1;
            if (!parseIntValue(descriptor.getAttribute("count", "1"), count)
                || count <= 0 || count > 123)
            {
                setError(error, "Invalid string register count for point: " + descriptor.id);
                return -1;
            }
            return count;
        }
        default:
            setError(error, "Unsupported Modbus point type for: " + descriptor.id);
            return -1;
        }
    }

    bool reorderBytes(const std::vector<unsigned char>& input, const std::string& order,
                      std::vector<unsigned char>& output)
    {
        output = input;
        std::string key = order.empty() ? "ABCD" : order;
        for (size_t i = 0; i < key.size(); ++i)
            key[i] = (char)std::toupper((unsigned char)key[i]);
        size_t n = output.size();
        if (key == "ABCD") return true;
        if (key == "DCBA")
        {
            std::reverse(output.begin(), output.end()); return true;
        }
        if (n % 2 != 0) return false;
        if (key == "BADC")
        {
            for (size_t i = 0; i + 1 < n; i += 2)
                std::swap(output[i], output[i + 1]);
            return true;
        }
        if (key == "CDAB")
        {
            size_t words = n / 2;
            for (size_t i = 0; i < words / 2; ++i)
            {
                size_t j = words - 1 - i;
                std::swap(output[i * 2], output[j * 2]);
                std::swap(output[i * 2 + 1], output[j * 2 + 1]);
            }
            return true;
        }
        return false;
    }

    bool hasScaling(const IotPointDescriptor& descriptor)
    { return descriptor.scale != 1.0 || descriptor.offset != 0.0; }

    bool decodeRegisters(const IotPointDescriptor& descriptor,
                         const std::vector<unsigned char>& ordered, IotPointValue& value,
                         std::string* error)
    {
        switch (descriptor.type)
        {
        case IotPointValue::Bool:
            if (ordered.size() < 2) { setError(error, "Short Modbus register data"); return false; }
            value = IotPointValue::fromBool(readU16BE(&ordered[0]) != 0); return true;
        case IotPointValue::Int16:
        {
            if (ordered.size() < 2) { setError(error, "Short Modbus register data"); return false; }
            int16_t raw = (int16_t)readU16BE(&ordered[0]);
            if (hasScaling(descriptor))
                value = IotPointValue::fromDouble(raw * descriptor.scale + descriptor.offset, IotPointValue::Double);
            else value = IotPointValue::fromSigned(raw, IotPointValue::Int16);
            return true;
        }
        case IotPointValue::UInt16:
        {
            if (ordered.size() < 2) { setError(error, "Short Modbus register data"); return false; }
            uint16_t raw = readU16BE(&ordered[0]);
            if (hasScaling(descriptor))
                value = IotPointValue::fromDouble(raw * descriptor.scale + descriptor.offset, IotPointValue::Double);
            else value = IotPointValue::fromUnsigned(raw, IotPointValue::UInt16);
            return true;
        }
        case IotPointValue::Int32:
        {
            if (ordered.size() < 4) { setError(error, "Short Modbus register data"); return false; }
            int32_t raw = (int32_t)readU32BE(&ordered[0]);
            if (hasScaling(descriptor))
                value = IotPointValue::fromDouble(raw * descriptor.scale + descriptor.offset, IotPointValue::Double);
            else value = IotPointValue::fromSigned(raw, IotPointValue::Int32);
            return true;
        }
        case IotPointValue::UInt32:
        {
            if (ordered.size() < 4) { setError(error, "Short Modbus register data"); return false; }
            uint32_t raw = readU32BE(&ordered[0]);
            if (hasScaling(descriptor))
                value = IotPointValue::fromDouble(raw * descriptor.scale + descriptor.offset, IotPointValue::Double);
            else value = IotPointValue::fromUnsigned(raw, IotPointValue::UInt32);
            return true;
        }
        case IotPointValue::Int64:
        {
            if (ordered.size() < 8) { setError(error, "Short Modbus register data"); return false; }
            int64_t raw = (int64_t)readU64BE(&ordered[0]);
            if (hasScaling(descriptor))
                value = IotPointValue::fromDouble(raw * descriptor.scale + descriptor.offset, IotPointValue::Double);
            else value = IotPointValue::fromSigned(raw, IotPointValue::Int64);
            return true;
        }
        case IotPointValue::UInt64:
        {
            if (ordered.size() < 8) { setError(error, "Short Modbus register data"); return false; }
            uint64_t raw = readU64BE(&ordered[0]);
            if (hasScaling(descriptor))
                value = IotPointValue::fromDouble(raw * descriptor.scale + descriptor.offset, IotPointValue::Double);
            else value = IotPointValue::fromUnsigned(raw, IotPointValue::UInt64);
            return true;
        }
        case IotPointValue::Float:
        {
            if (ordered.size() < 4) { setError(error, "Short Modbus register data"); return false; }
            uint32_t bits = readU32BE(&ordered[0]); float raw = 0.0f;
            std::memcpy(&raw, &bits, sizeof(raw));
            if (hasScaling(descriptor)) raw = (float)(raw * descriptor.scale + descriptor.offset);
            value = IotPointValue::fromDouble((double)raw, IotPointValue::Float); return true;
        }
        case IotPointValue::Double:
        {
            if (ordered.size() < 8) { setError(error, "Short Modbus register data"); return false; }
            uint64_t bits = readU64BE(&ordered[0]); double raw = 0.0;
            std::memcpy(&raw, &bits, sizeof(raw));
            if (hasScaling(descriptor)) raw = raw * descriptor.scale + descriptor.offset;
            value = IotPointValue::fromDouble(raw, IotPointValue::Double); return true;
        }
        default:
            setError(error, "Unsupported Modbus point type for: " + descriptor.id); return false;
        }
    }

    void appendSignedBytes(std::vector<unsigned char>& bytes, int64_t value, int byteCount)
    {
        uint64_t bits = (uint64_t)value;
        for (int i = byteCount - 1; i >= 0; --i)
            bytes.push_back((unsigned char)((bits >> (i * 8)) & 0xFF));
    }

    void appendUnsignedBytes(std::vector<unsigned char>& bytes, uint64_t value, int byteCount)
    {
        for (int i = byteCount - 1; i >= 0; --i)
            bytes.push_back((unsigned char)((value >> (i * 8)) & 0xFF));
    }

    bool encodeRegisters(const IotPointDescriptor& descriptor, const IotPointValue& value,
                         int regCount, std::vector<unsigned short>& registers, std::string* error)
    {
        registers.assign(regCount, 0);
        if (descriptor.type == IotPointValue::String)
        {
            std::string text = value.toString(); size_t need = (size_t)regCount * 2;
            if (text.size() > need) text.resize(need);
            text.resize(need, '\0');
            for (int i = 0; i < regCount; ++i)
            {
                unsigned char hi = (unsigned char)text[i * 2];
                unsigned char lo = (unsigned char)text[i * 2 + 1];
                registers[i] = (unsigned short)(((unsigned short)hi << 8) | lo);
            }
            return true;
        }
        if (descriptor.type == IotPointValue::Bool)
        {
            registers[0] = value.toBool() ? 1 : 0; return true;
        }
        if (descriptor.scale == 0.0)
        {
            setError(error, "Point scale cannot be zero: " + descriptor.id); return false;
        }

        double raw = (value.toDouble() - descriptor.offset) / descriptor.scale;
        std::vector<unsigned char> bytes;
        switch (descriptor.type)
        {
        case IotPointValue::Int16:
        {
            long long iv = (long long)std::llround(raw);
            if (iv < -32768 || iv > 32767)
            { setError(error, "Value out of int16 range for point: " + descriptor.id); return false; }
            appendSignedBytes(bytes, (int64_t)iv, 2); break;
        }
        case IotPointValue::UInt16:
        {
            long long iv = (long long)std::llround(raw);
            if (iv < 0 || iv > 65535)
            { setError(error, "Value out of uint16 range for point: " + descriptor.id); return false; }
            appendUnsignedBytes(bytes, (uint64_t)iv, 2); break;
        }
        case IotPointValue::Int32:
        {
            long long iv = (long long)std::llround(raw);
            if (iv < -2147483648LL || iv > 2147483647LL)
            { setError(error, "Value out of int32 range for point: " + descriptor.id); return false; }
            appendSignedBytes(bytes, (int64_t)iv, 4); break;
        }
        case IotPointValue::UInt32:
        {
            long long iv = (long long)std::llround(raw);
            if (iv < 0 || iv > 4294967295LL)
            { setError(error, "Value out of uint32 range for point: " + descriptor.id); return false; }
            appendUnsignedBytes(bytes, (uint64_t)iv, 4); break;
        }
        case IotPointValue::Int64:
            appendSignedBytes(bytes, (int64_t)std::llround(raw), 8); break;
        case IotPointValue::UInt64:
        {
            if (raw < 0.0 || raw > 18446744073709551615.0)
            { setError(error, "Value out of uint64 range for point: " + descriptor.id); return false; }
            appendUnsignedBytes(bytes, (uint64_t)std::floor(raw + 0.5), 8); break;
        }
        case IotPointValue::Float:
        {
            float f = (float)raw; uint32_t bits = 0;
            std::memcpy(&bits, &f, sizeof(bits));
            appendUnsignedBytes(bytes, bits, 4); break;
        }
        case IotPointValue::Double:
        {
            double d = raw; uint64_t bits = 0;
            std::memcpy(&bits, &d, sizeof(bits));
            appendUnsignedBytes(bytes, bits, 8); break;
        }
        default:
            setError(error, "Unsupported Modbus point type for: " + descriptor.id); return false;
        }

        std::vector<unsigned char> wire;
        if (!reorderBytes(bytes, descriptor.getAttribute("byteOrder", "ABCD"), wire)
            || wire.size() != bytes.size())
        {
            setError(error, "Unsupported Modbus byteOrder for point: " + descriptor.id); return false;
        }
        for (int i = 0; i < regCount && (size_t)(i * 2 + 1) < wire.size(); ++i)
            registers[i] = (unsigned short)(((unsigned short)wire[i * 2] << 8) | wire[i * 2 + 1]);
        return true;
    }

    bool isRetryableIoError()
    {
#ifdef _WIN32
        int code = WSAGetLastError();
        return code == WSAEWOULDBLOCK || code == WSAEINTR;
#else
        return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
#endif
    }

#ifndef _WIN32
    bool configureSerial(int fd, const ModbusDataSource::Settings& settings, std::string* error)
    {
        struct termios tio; std::memset(&tio, 0, sizeof(tio));
        if (tcgetattr(fd, &tio) != 0)
        {
            setError(error, std::string("tcgetattr failed: ") + std::strerror(errno));
            return false;
        }
        cfmakeraw(&tio);
        tio.c_cflag |= (CLOCAL | CREAD);
        tio.c_cflag &= ~CSIZE;
        if (settings.dataBits == 5) tio.c_cflag |= CS5;
        else if (settings.dataBits == 6) tio.c_cflag |= CS6;
        else if (settings.dataBits == 7) tio.c_cflag |= CS7;
        else tio.c_cflag |= CS8;

        if (settings.stopBits == 2) tio.c_cflag |= CSTOPB;
        else tio.c_cflag &= ~CSTOPB;

        tio.c_cflag &= ~(PARENB | PARODD);
        if (settings.parity == 'E') tio.c_cflag |= PARENB;
        else if (settings.parity == 'O') tio.c_cflag |= (PARENB | PARODD);
        tio.c_iflag &= ~(IXON | IXOFF | IXANY);
        tio.c_cc[VMIN] = 0; tio.c_cc[VTIME] = 0;

        speed_t speed = B9600;
        switch (settings.baudRate)
        {
        case 1200: speed = B1200; break;
        case 2400: speed = B2400; break;
        case 4800: speed = B4800; break;
        case 9600: speed = B9600; break;
        case 19200: speed = B19200; break;
        case 38400: speed = B38400; break;
        case 57600: speed = B57600; break;
        case 115200: speed = B115200; break;
        default:
            setError(error, "Unsupported Modbus RTU baud rate: " + std::to_string(settings.baudRate));
            return false;
        }
        cfsetispeed(&tio, speed); cfsetospeed(&tio, speed);
        if (tcsetattr(fd, TCSANOW, &tio) != 0)
        {
            setError(error, std::string("tcsetattr failed: ") + std::strerror(errno));
            return false;
        }
        tcflush(fd, TCIOFLUSH);
        return true;
    }
#endif
}

ModbusDataSource::ModbusDataSource(const Settings& settings)
    : _settings(settings), _socket(-1), _connected(false), _transactionId(0)
{
}

ModbusDataSource::~ModbusDataSource()
{
    disconnect();
}

void ModbusDataSource::registerDrivers()
{
    IotPointDriverRegistry* registry = IotPointDriverRegistry::instance();
    registry->registerDriver("modbus-tcp", [](const IotPointUrl& url,
        const std::map<std::string, std::string>& options,
        std::string* error) -> IotPointDataSource*
    { return ModbusDataSource::create(url, options, error); });
    registry->registerDriver("modbus-rtu", [](const IotPointUrl& url,
        const std::map<std::string, std::string>& options,
        std::string* error) -> IotPointDataSource*
    { return ModbusDataSource::create(url, options, error); });
}

ModbusDataSource* ModbusDataSource::create(const IotPointUrl& url,
                                           const std::map<std::string, std::string>& options,
                                           std::string* error)
{
    if (error) error->clear();
    Settings settings;
    if (url.scheme == "modbus-tcp") settings.mode = TCP;
    else if (url.scheme == "modbus-rtu") settings.mode = RTU;
    else
    {
        setError(error, "Unsupported Modbus scheme: " + url.scheme); return NULL;
    }

    settings.unitId = 1; settings.timeoutMs = 1000; settings.retries = 1;
    if (!readOptionInt(options, "unit", settings.unitId, 0, 255, error)) return NULL;
    if (!readOptionInt(options, "timeout", settings.timeoutMs, 1, 60000, error)) return NULL;
    if (!readOptionInt(options, "retries", settings.retries, 0, 10, error)) return NULL;

    if (settings.mode == TCP)
    {
        settings.host = url.host;
        if (settings.host.empty())
        {
            setError(error, "Modbus TCP URL requires a host (modbus-tcp://host:port)");
            return NULL;
        }
        settings.port = (url.port > 0) ? url.port : 502;
        if (!readOptionInt(options, "port", settings.port, 1, 65535, error)) return NULL;
    }
    else
    {
#ifdef _WIN32
        setError(error, "Modbus RTU is not supported on Windows in this build");
        return NULL;
#else
        settings.device = !url.path.empty() ? url.path : url.host;
        if (settings.device.empty())
        {
            setError(error, "Modbus RTU URL requires a serial device (modbus-rtu:///dev/ttyUSB0)");
            return NULL;
        }
        if (!readOptionInt(options, "baud", settings.baudRate, 300, 1000000, error)) return NULL;
        if (!readOptionInt(options, "databits", settings.dataBits, 5, 8, error)) return NULL;
        if (!readOptionInt(options, "stopbits", settings.stopBits, 1, 2, error)) return NULL;
        std::map<std::string, std::string>::const_iterator pit = options.find("parity");
        if (pit != options.end() && !pit->second.empty())
        {
            char p = (char)std::toupper((unsigned char)pit->second[0]);
            if (p != 'N' && p != 'E' && p != 'O')
            {
                setError(error, "Invalid option parity=" + pit->second); return NULL;
            }
            settings.parity = p;
        }
#endif
    }
    return new ModbusDataSource(settings);
}

bool ModbusDataSource::connect(std::string* error)
{
    if (error) error->clear();
    std::lock_guard<std::mutex> lock(_mutex);
    return connectLocked(error);
}

void ModbusDataSource::disconnect()
{
    std::lock_guard<std::mutex> lock(_mutex);
    disconnectLocked();
}

bool ModbusDataSource::isConnected() const
{
    std::lock_guard<std::mutex> lock(_mutex);
    return _connected;
}

bool ModbusDataSource::connectLocked(std::string* error)
{
    if (_connected && _socket >= 0) return true;
    disconnectLocked();
    if (_settings.mode == TCP)
    {
        int fd = ConnectTimeout(_settings.host.c_str(), _settings.port, _settings.timeoutMs);
        if (fd < 0)
        {
            setError(error, "Failed to connect " + _settings.host + ":"
                           + std::to_string(_settings.port) + ": "
                           + socket_strerror(socket_errno()));
            return false;
        }
        tcp_nodelay(fd, 1);
        _socket = fd; _connected = true; _transactionId = 0; return true;
    }
    else
    {
#ifdef _WIN32
        setError(error, "Modbus RTU is not supported on Windows in this build");
        return false;
#else
        int fd = ::open(_settings.device.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
        if (fd < 0)
        {
            setError(error, "Failed to open serial device " + _settings.device + ": "
                           + std::strerror(errno));
            return false;
        }
        if (!configureSerial(fd, _settings, error))
        {
            ::close(fd); return false;
        }
        _socket = fd; _connected = true; _transactionId = 0; return true;
#endif
    }
}

void ModbusDataSource::disconnectLocked()
{
    if (_socket >= 0)
    {
        if (_settings.mode == TCP) closesocket(_socket);
#ifndef _WIN32
        else ::close(_socket);
#endif
    }
    _socket = -1; _connected = false;
}

bool ModbusDataSource::waitReady(bool forWrite, int timeoutMs)
{
    if (_socket < 0) return false;
    struct pollfd pfd;
    pfd.fd = _socket;
    pfd.events = forWrite ? POLLOUT : POLLIN;
    pfd.revents = 0;
    int result = poll(&pfd, 1, timeoutMs < 0 ? 0 : timeoutMs);
    if (result <= 0) return false;
    if (pfd.revents & (POLLERR | POLLNVAL)) return false;
    return (pfd.revents & pfd.events) != 0;
}

int ModbusDataSource::readRaw(void* buffer, size_t size)
{
#ifdef _WIN32
    return recv(_socket, (char*)buffer, (int)size, 0);
#else
    if (_settings.mode == TCP) return (int)recv(_socket, buffer, size, 0);
    return (int)::read(_socket, buffer, size);
#endif
}

int ModbusDataSource::writeRaw(const void* buffer, size_t size)
{
#ifdef _WIN32
    return send(_socket, (const char*)buffer, (int)size, 0);
#else
    if (_settings.mode == TCP)
    {
#ifdef MSG_NOSIGNAL
        return (int)send(_socket, buffer, size, MSG_NOSIGNAL);
#else
        return (int)send(_socket, buffer, size, 0);
#endif
    }
    return (int)::write(_socket, buffer, size);
#endif
}

bool ModbusDataSource::readExact(unsigned char* buffer, size_t size, int timeoutMs)
{
    typedef std::chrono::steady_clock Clock;
    Clock::time_point deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
    size_t received = 0;
    while (received < size)
    {
        Clock::time_point now = Clock::now();
        long long remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - now).count();
        if (remaining <= 0) return false;
        if (!waitReady(false, (int)remaining)) return false;
        int count = readRaw(buffer + received, size - received);
        if (count <= 0)
        {
            if (count < 0 && isRetryableIoError()) continue;
            return false;
        }
        received += (size_t)count;
    }
    return true;
}

bool ModbusDataSource::writeAll(const unsigned char* buffer, size_t size, int timeoutMs)
{
    typedef std::chrono::steady_clock Clock;
    Clock::time_point deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
    size_t written = 0;
    while (written < size)
    {
        Clock::time_point now = Clock::now();
        long long remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - now).count();
        if (remaining <= 0) return false;
        if (!waitReady(true, (int)remaining)) return false;
        int count = writeRaw(buffer + written, size - written);
        if (count <= 0)
        {
            if (count < 0 && isRetryableIoError()) continue;
            return false;
        }
        written += (size_t)count;
    }
    return true;
}

bool ModbusDataSource::transactTCPLocked(const std::vector<unsigned char>& pdu,
                                         std::vector<unsigned char>& response, int unitId,
                                         std::string* error)
{
    unsigned short tid = ++_transactionId;
    unsigned short length = (unsigned short)(pdu.size() + 1);
    std::vector<unsigned char> frame;
    frame.reserve(7 + pdu.size());
    frame.push_back((unsigned char)((tid >> 8) & 0xFF));
    frame.push_back((unsigned char)(tid & 0xFF));
    frame.push_back(0); frame.push_back(0);
    frame.push_back((unsigned char)((length >> 8) & 0xFF));
    frame.push_back((unsigned char)(length & 0xFF));
    frame.push_back((unsigned char)unitId);
    frame.insert(frame.end(), pdu.begin(), pdu.end());
    if (!writeAll(&frame[0], frame.size(), _settings.timeoutMs))
    {
        setError(error, "Failed to send Modbus TCP request"); return false;
    }

    unsigned char header[7] = { 0 };
    if (!readExact(header, 7, _settings.timeoutMs))
    {
        setError(error, "Timed out waiting for Modbus TCP response"); return false;
    }
    unsigned short rTid = readU16BE(header);
    unsigned short protocol = readU16BE(header + 2);
    unsigned short rLength = readU16BE(header + 4);
    if (protocol != 0 || rLength < 2 || rLength > 260 || rTid != tid)
    {
        setError(error, "Malformed Modbus TCP response header"); return false;
    }
    std::vector<unsigned char> body(rLength - 1);
    if (!readExact(&body[0], body.size(), _settings.timeoutMs))
    {
        setError(error, "Timed out reading Modbus TCP response body"); return false;
    }
    response.swap(body); return true;
}

bool ModbusDataSource::transactRTULocked(const std::vector<unsigned char>& pdu,
                                         std::vector<unsigned char>& response, int unitId,
                                         std::string* error)
{
    std::vector<unsigned char> frame;
    frame.reserve(pdu.size() + 3);
    frame.push_back((unsigned char)unitId);
    frame.insert(frame.end(), pdu.begin(), pdu.end());
    unsigned short crc = calculateCRC16(&frame[0], frame.size());
    frame.push_back((unsigned char)(crc & 0xFF));
    frame.push_back((unsigned char)((crc >> 8) & 0xFF));
    if (!writeAll(&frame[0], frame.size(), _settings.timeoutMs))
    {
        setError(error, "Failed to send Modbus RTU request"); return false;
    }

    unsigned char head[2] = { 0 };
    if (!readExact(head, 2, _settings.timeoutMs))
    {
        setError(error, "Timed out waiting for Modbus RTU response"); return false;
    }
    unsigned char rUnit = head[0], rFunc = head[1];
    if ((rFunc & 0x7F) != pdu[0])
    {
        setError(error, "Unexpected Modbus RTU function code in response"); return false;
    }

    std::vector<unsigned char> full;
    full.push_back(rUnit); full.push_back(rFunc);
    if (rFunc & 0x80)
    {
        unsigned char rest[3] = { 0 };  // exception code + CRC16
        if (!readExact(rest, 3, _settings.timeoutMs))
        { setError(error, "Timed out reading Modbus RTU exception"); return false; }
        full.insert(full.end(), rest, rest + 3);
    }
    else if (rFunc == 1 || rFunc == 2 || rFunc == 3 || rFunc == 4)
    {
        unsigned char countByte = 0;
        if (!readExact(&countByte, 1, _settings.timeoutMs))
        { setError(error, "Timed out reading Modbus RTU byte count"); return false; }
        full.push_back(countByte);
        std::vector<unsigned char> data((size_t)countByte + 2);
        if (!readExact(&data[0], data.size(), _settings.timeoutMs))
        { setError(error, "Timed out reading Modbus RTU register data"); return false; }
        full.insert(full.end(), data.begin(), data.end());
    }
    else if (rFunc == 5 || rFunc == 6 || rFunc == 15 || rFunc == 16)
    {
        unsigned char rest[6] = { 0 };  // address(2) + value/quantity(2) + CRC16
        if (!readExact(rest, 6, _settings.timeoutMs))
        { setError(error, "Timed out reading Modbus RTU write response"); return false; }
        full.insert(full.end(), rest, rest + 6);
    }
    else
    {
        setError(error, "Unsupported Modbus RTU function code in response"); return false;
    }

    size_t frameSize = full.size();
    if (frameSize < 4)
    {
        setError(error, "Malformed Modbus RTU response"); return false;
    }
    unsigned short expectedCRC = calculateCRC16(&full[0], frameSize - 2);
    unsigned short receivedCRC = (unsigned short)(full[frameSize - 2]
                                                  | ((unsigned short)full[frameSize - 1] << 8));
    if (expectedCRC != receivedCRC)
    {
        setError(error, "Modbus RTU CRC mismatch"); return false;
    }
    response.assign(full.begin() + 1, full.end() - 2);
    return true;
}

bool ModbusDataSource::transactLocked(const std::vector<unsigned char>& pdu,
                                      std::vector<unsigned char>& response, int unitId,
                                      std::string* error)
{
    int attempts = (_settings.retries < 0) ? 1 : (_settings.retries + 1);
    for (int i = 0; i < attempts; ++i)
    {
        if (!connectLocked(error)) return false;
        std::string ioError;
        bool ok = (_settings.mode == TCP)
            ? transactTCPLocked(pdu, response, unitId, &ioError)
            : transactRTULocked(pdu, response, unitId, &ioError);
        if (ok)
        {
            if (!response.empty() && (response[0] & 0x80))
            {
                int code = (response.size() > 1) ? response[1] : 0;
                setError(error, "Modbus exception response, code " + std::to_string(code));
                return false;
            }
            return true;
        }
        disconnectLocked();
        setError(error, ioError);
        if (i + 1 >= attempts) break;
    }
    return false;
}

bool ModbusDataSource::readPoint(const IotPointDescriptor& descriptor, IotPointValue& value,
                                 std::string* error)
{
    if (error) error->clear();
    if (!descriptor.isReadable())
    {
        setError(error, "Point is not readable: " + descriptor.id); return false;
    }
    int area = 0; unsigned short offset = 0;
    if (!parseAddress(descriptor, area, offset, error)) return false;

    int unitId = _settings.unitId;
    std::string unitText = descriptor.getAttribute("unit");
    if (!unitText.empty())
    {
        if (!parseIntValue(unitText, unitId) || unitId < 0 || unitId > 255)
        {
            setError(error, "Invalid unit attribute for point: " + descriptor.id); return false;
        }
    }

    std::lock_guard<std::mutex> lock(_mutex);
    if (area == 0 || area == 1)
    {
        if (descriptor.type != IotPointValue::Bool)
        {
            setError(error, "Coil/discrete points must use bool type: " + descriptor.id);
            return false;
        }
        unsigned char fc = (area == 0) ? 1 : 2;
        std::vector<unsigned char> pdu;
        pdu.push_back(fc); appendU16(pdu, offset); appendU16(pdu, 1);
        std::vector<unsigned char> response;
        if (!transactLocked(pdu, response, unitId, error)) return false;
        if (response.size() < 3 || response[0] != fc || response[1] < 1)
        {
            setError(error, "Malformed Modbus bit read response"); return false;
        }
        value = IotPointValue::fromBool((response[2] & 1) != 0); return true;
    }

    int regCount = getRegisterCount(descriptor, error);
    if (regCount <= 0) return false;
    if ((int)offset + regCount > 65536)
    {
        setError(error, "Modbus register range out of bounds: " + descriptor.id); return false;
    }
    unsigned char fc = (area == 2) ? 4 : 3;
    std::vector<unsigned char> pdu;
    pdu.push_back(fc); appendU16(pdu, offset); appendU16(pdu, (unsigned short)regCount);
    std::vector<unsigned char> response;
    if (!transactLocked(pdu, response, unitId, error)) return false;
    if (response.size() < 3 || response[0] != fc)
    {
        setError(error, "Malformed Modbus register read response"); return false;
    }
    int byteCount = response[1];
    if (byteCount != regCount * 2 || response.size() < (size_t)(2 + byteCount))
    {
        setError(error, "Unexpected Modbus register byte count"); return false;
    }
    std::vector<unsigned char> raw(response.begin() + 2, response.begin() + 2 + byteCount);
    if (descriptor.type == IotPointValue::String)
    {
        std::string text(raw.begin(), raw.end());
        while (!text.empty() && text[text.size() - 1] == '\0') text.erase(text.size() - 1);
        value = IotPointValue::fromString(text); return true;
    }
    std::vector<unsigned char> ordered;
    if (!reorderBytes(raw, descriptor.getAttribute("byteOrder", "ABCD"), ordered))
    {
        setError(error, "Unsupported Modbus byteOrder for point: " + descriptor.id);
        return false;
    }
    if (!decodeRegisters(descriptor, ordered, value, error)) return false;
    return true;
}

bool ModbusDataSource::writePoint(const IotPointDescriptor& descriptor, const IotPointValue& value,
                                  std::string* error)
{
    if (error) error->clear();
    if (!descriptor.isWritable())
    {
        setError(error, "Point is not writable: " + descriptor.id); return false;
    }
    int area = 0; unsigned short offset = 0;
    if (!parseAddress(descriptor, area, offset, error)) return false;
    if (area == 1 || area == 2)
    {
        setError(error, "Modbus discrete/input areas are read-only: " + descriptor.id);
        return false;
    }

    int unitId = _settings.unitId;
    std::string unitText = descriptor.getAttribute("unit");
    if (!unitText.empty())
    {
        if (!parseIntValue(unitText, unitId) || unitId < 0 || unitId > 255)
        {
            setError(error, "Invalid unit attribute for point: " + descriptor.id); return false;
        }
    }

    std::lock_guard<std::mutex> lock(_mutex);
    if (area == 0)
    {
        if (descriptor.type != IotPointValue::Bool)
        {
            setError(error, "Coil points must use bool type: " + descriptor.id); return false;
        }
        bool on = value.toBool();
        std::vector<unsigned char> pdu;
        pdu.push_back(5); appendU16(pdu, offset); appendU16(pdu, on ? 0xFF00 : 0x0000);
        std::vector<unsigned char> response;
        if (!transactLocked(pdu, response, unitId, error)) return false;
        if (response.size() < 5 || std::memcmp(&response[0], &pdu[0], 5) != 0)
        {
            setError(error, "Modbus coil write response mismatch"); return false;
        }
        return true;
    }

    int regCount = getRegisterCount(descriptor, error);
    if (regCount <= 0) return false;
    std::vector<unsigned short> registers;
    if (!encodeRegisters(descriptor, value, regCount, registers, error)) return false;

    std::vector<unsigned char> pdu, response;
    if (regCount == 1)
    {
        pdu.push_back(6); appendU16(pdu, offset); appendU16(pdu, registers[0]);
        if (!transactLocked(pdu, response, unitId, error)) return false;
        if (response.size() < 5 || std::memcmp(&response[0], &pdu[0], 5) != 0)
        {
            setError(error, "Modbus register write response mismatch"); return false;
        }
        return true;
    }

    pdu.push_back(16); appendU16(pdu, offset); appendU16(pdu, (unsigned short)regCount);
    pdu.push_back((unsigned char)(regCount * 2));
    for (int i = 0; i < regCount; ++i) appendU16(pdu, registers[i]);
    if (!transactLocked(pdu, response, unitId, error)) return false;
    if (response.size() < 5 || response[0] != 16
        || std::memcmp(&response[1], &pdu[1], 4) != 0)
    {
        setError(error, "Modbus multiple register write response mismatch"); return false;
    }
    return true;
}
