#ifndef OSGDB_IOT_MODBUSDATASOURCE_HPP
#define OSGDB_IOT_MODBUSDATASOURCE_HPP

#include "readerwriter/IotPoint.h"
#include <mutex>

/** Modbus TCP / RTU point source.

    URL forms:
      modbus-tcp://192.168.1.10:502?unit=1&timeout=1000
      modbus-rtu:///dev/ttyUSB0?baud=9600&databits=8&parity=N&stopbits=1&unit=1&timeout=1000

    Point address forms: "coil:12", "discrete:12", "input:12", "holding:12" (aliases:
    "co", "di", "ir", "hr" or area numbers 0/1/3/4), or a plain number using the
    point attribute "area" (default "holding").

    Supported point types and register counts:
      bool (coil/discrete bit, or 1 holding/input register != 0), int16/uint16 (1),
      int32/uint32/float (2), int64/uint64/double (4), string (attribute "count",
      default 1, 2 bytes per register).
    Point attribute "byteOrder" can be ABCD (default), BADC, CDAB or DCBA.
    Point attribute "unit" overrides the connection unit id for this point.
    When scale != 1 or offset != 0, numeric readings are converted to float/double. */
class ModbusDataSource : public osgVerse::IotPointDataSource
{
public:
    enum Mode { TCP = 0, RTU };

    struct Settings
    {
        Mode mode;
        std::string host; int port;          // TCP
        std::string device;                  // RTU serial device path
        int baudRate, dataBits, stopBits; char parity;
        int unitId, timeoutMs, retries;      // common

        Settings() : mode(TCP), port(502), baudRate(9600), dataBits(8), stopBits(1),
                     parity('N'), unitId(1), timeoutMs(1000), retries(1) {}
    };

    explicit ModbusDataSource(const Settings& settings);
    virtual ~ModbusDataSource();

    /** Create a Modbus source from a parsed IotPointUrl and merged options */
    static ModbusDataSource* create(const osgVerse::IotPointUrl& url,
                                    const std::map<std::string, std::string>& options,
                                    std::string* error);

    /** Register "modbus-tcp" and "modbus-rtu" drivers into the global registry */
    static void registerDrivers();

    virtual bool connect(std::string* error = NULL);
    virtual void disconnect();
    virtual bool isConnected() const;
    virtual bool readPoint(const osgVerse::IotPointDescriptor& descriptor,
                           osgVerse::IotPointValue& value, std::string* error = NULL);
    virtual bool writePoint(const osgVerse::IotPointDescriptor& descriptor,
                            const osgVerse::IotPointValue& value, std::string* error = NULL);

    const Settings& getSettings() const { return _settings; }

protected:
    enum Area { Coil = 0, DiscreteInput, InputRegister, HoldingRegister };

    Settings _settings;
    mutable std::mutex _mutex;
    int _socket;
    bool _connected;
    unsigned short _transactionId;

    bool connectLocked(std::string* error);
    void disconnectLocked();
    bool transactLocked(const std::vector<unsigned char>& pdu,
                        std::vector<unsigned char>& response, int unitId, std::string* error);
    bool transactTCPLocked(const std::vector<unsigned char>& pdu,
                           std::vector<unsigned char>& response, int unitId, std::string* error);
    bool transactRTULocked(const std::vector<unsigned char>& pdu,
                           std::vector<unsigned char>& response, int unitId, std::string* error);

    bool readExact(unsigned char* buffer, size_t size, int timeoutMs);
    bool writeAll(const unsigned char* buffer, size_t size, int timeoutMs);
    bool waitReady(bool forWrite, int timeoutMs);
    int readRaw(void* buffer, size_t size);
    int writeRaw(const void* buffer, size_t size);
};

#endif
