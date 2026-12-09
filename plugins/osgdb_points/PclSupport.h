#ifndef VERSE_PLUGIN_POINTS_SUPPORT_H
#define VERSE_PLUGIN_POINTS_SUPPORT_H

#include "PclTypes.h"

#include <cstddef>
#include <string>
#include <vector>

namespace pclio
{
class BufferReader
{
public:
    BufferReader() : _data(NULL), _position(0), _length(0) {}
    BufferReader(const unsigned char* data, size_t length) : _data(data), _position(0), _length(length) {}
    BufferReader(const std::vector<unsigned char>& data) : _data(data.empty() ? NULL : &data[0]),
        _position(0), _length(data.size()) {}

    void reset(const unsigned char* data, size_t length) { _data = data; _position = 0; _length = length; }
    void reset(const std::vector<unsigned char>& data)
    {
        _data = data.empty() ? NULL : &data[0]; _position = 0; _length = data.size();
    }
    bool empty() const { return _length == 0; }
    size_t position() const { return _position; }
    size_t length() const { return _length; }
    size_t remaining() const { return _length - _position; }
    bool eof() const { return _position >= _length; }
    void seek(size_t position);
    void skip(size_t count, const char* what = "data");
    void require(size_t count, const char* what = "data") const;

    uint8_t readU8(const char* what = "data");
    int8_t readI8(const char* what = "data");
    uint16_t readU16(bool littleEndian = true, const char* what = "data");
    int16_t readI16(bool littleEndian = true, const char* what = "data");
    uint32_t readU32(bool littleEndian = true, const char* what = "data");
    int32_t readI32(bool littleEndian = true, const char* what = "data");
    uint64_t readU64(bool littleEndian = true, const char* what = "data");
    float readF32(bool littleEndian = true, const char* what = "data");
    double readF64(bool littleEndian = true, const char* what = "data");
    std::string readAscii(size_t count, const char* what = "data");
    std::string readAsciiZ(size_t maxCount, const char* what = "data");
    void readBytes(unsigned char* destination, size_t count, const char* what = "data");
    std::vector<unsigned char> readBytes(size_t count, const char* what = "data");

private:
    const unsigned char* _data;
    size_t _position, _length;
};

std::vector<unsigned char> readAllBytes(const std::string& path,
                                        size_t maxBytes = (size_t)1 << 30);
std::string readTextFile(const std::string& path, size_t maxBytes = 64u << 20);
bool pathExists(const std::string& path);
bool directoryExists(const std::string& path);
std::string directoryOf(const std::string& path);
std::string fileNameOf(const std::string& path);
std::string changeExtension(const std::string& path, const std::string& extension);
std::string joinPath(const std::string& directory, const std::string& name);
std::vector<std::string> listFiles(const std::string& directory, const std::string& extension,
                                   unsigned int maxDepth = 8, size_t limit = 100000);

// Lexical containment check: it does not resolve symlinks or junctions.
bool safePathCombine(const std::string& baseDirectory, const std::string& relativePath,
                     std::string& result, std::string* error = NULL);
std::string normalizeLexicalPath(const std::string& path);
bool isAbsolutePath(const std::string& path);
bool pathsEqual(const std::string& a, const std::string& b);

unsigned int popCount8(uint8_t value);
unsigned int popCount64(uint64_t value);
int trailingZeroCount64(uint64_t value);

bool inflateRaw(const unsigned char* data, size_t length, size_t maxOutput,
                std::vector<unsigned char>& result, std::string* error = NULL);
bool inflateGzip(const unsigned char* data, size_t length, size_t maxOutput,
                 std::vector<unsigned char>& result, std::string* error = NULL);
bool zstdDecompress(const unsigned char* data, size_t length, size_t maxOutput,
                    std::vector<unsigned char>& result, std::string* error = NULL);

struct ZipEntry
{
    std::string name;
    uint16_t method;
    uint64_t compressedSize, uncompressedSize;
    uint64_t localHeaderOffset;
    ZipEntry() : method(0), compressedSize(0), uncompressedSize(0), localHeaderOffset(0) {}
};

bool readZipDirectory(const std::vector<unsigned char>& data, std::vector<ZipEntry>& entries,
                      std::string* error = NULL);
bool extractZipEntry(const std::vector<unsigned char>& data, const ZipEntry& entry,
                     std::vector<unsigned char>& result, std::string* error = NULL);
}

#endif
