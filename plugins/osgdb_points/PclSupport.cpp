#include "PclSupport.h"

#include <osgDB/FileUtils>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>

#ifdef VERSE_POINTS_WITH_ZLIB
#include <zlib.h>
#endif
#include <zstd.h>

namespace pclio
{
namespace
{
const size_t InflateChunkSize = 64u << 10;

void setError(std::string* error, const std::string& message)
{
    if (error) *error = message;
}

std::string normalizedSeparators(const std::string& value)
{
    std::string result(value);
    for (size_t i = 0; i < result.size(); ++i)
        if (result[i] == '\\') result[i] = '/';
    return result;
}
}

void BufferReader::seek(size_t position)
{
    if (position > _length) throw PclError("Point cloud file is truncated; expected data.");
    _position = position;
}

void BufferReader::skip(size_t count, const char* what)
{
    require(count, what);
    _position += count;
}

void BufferReader::require(size_t count, const char* what) const
{
    if (count > remaining())
        throw PclError(std::string("Point cloud file is truncated; expected ") + what + ".");
}

uint8_t BufferReader::readU8(const char* what)
{
    require(1, what);
    return _data[_position++];
}

int8_t BufferReader::readI8(const char* what)
{
    return (int8_t)readU8(what);
}

uint16_t BufferReader::readU16(bool littleEndian, const char* what)
{
    require(2, what);
    uint16_t result = pclio::readU16(_data + _position, littleEndian);
    _position += 2;
    return result;
}

int16_t BufferReader::readI16(bool littleEndian, const char* what)
{
    return (int16_t)readU16(littleEndian, what);
}

uint32_t BufferReader::readU32(bool littleEndian, const char* what)
{
    require(4, what);
    uint32_t result = pclio::readU32(_data + _position, littleEndian);
    _position += 4;
    return result;
}

int32_t BufferReader::readI32(bool littleEndian, const char* what)
{
    return (int32_t)readU32(littleEndian, what);
}

uint64_t BufferReader::readU64(bool littleEndian, const char* what)
{
    require(8, what);
    uint64_t result = pclio::readU64(_data + _position, littleEndian);
    _position += 8;
    return result;
}

float BufferReader::readF32(bool littleEndian, const char* what)
{
    require(4, what);
    float result = pclio::readF32(_data + _position, littleEndian);
    _position += 4;
    return result;
}

double BufferReader::readF64(bool littleEndian, const char* what)
{
    require(8, what);
    double result = pclio::readF64(_data + _position, littleEndian);
    _position += 8;
    return result;
}

std::string BufferReader::readAscii(size_t count, const char* what)
{
    require(count, what);
    std::string result((const char*)_data + _position, count);
    _position += count;
    return result;
}

std::string BufferReader::readAsciiZ(size_t maxCount, const char* what)
{
    require(maxCount, what);
    std::string result;
    for (size_t i = 0; i < maxCount && _data[_position + i] != '\0'; ++i)
        result.push_back((char)_data[_position + i]);
    _position += maxCount;
    return result;
}

void BufferReader::readBytes(unsigned char* destination, size_t count, const char* what)
{
    require(count, what);
    if (destination && count) std::memcpy(destination, _data + _position, count);
    _position += count;
}

std::vector<unsigned char> BufferReader::readBytes(size_t count, const char* what)
{
    require(count, what);
    std::vector<unsigned char> result(_data + _position, _data + _position + count);
    _position += count;
    return result;
}

std::vector<unsigned char> readAllBytes(const std::string& path, size_t maxBytes)
{
    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary | std::ios::ate);
    if (!in) throw PclError("Cannot open point cloud file: " + path);
    std::streamoff size = in.tellg();
    if (size < 0) throw PclError("Cannot determine the size of point cloud file: " + path);
    if ((uint64_t)size > (uint64_t)maxBytes)
        throw PclError("Point cloud file is too large: " + path);
    std::vector<unsigned char> result((size_t)size);
    in.seekg(0, std::ios::beg);
    if (size && !in.read((char*)&result[0], (std::streamsize)size))
        throw PclError("Cannot read point cloud file: " + path);
    return result;
}

std::string readTextFile(const std::string& path, size_t maxBytes)
{
    std::vector<unsigned char> data = readAllBytes(path, maxBytes);
    return std::string(data.empty() ? "" : (const char*)&data[0], data.size());
}

bool pathExists(const std::string& path)
{
    return osgDB::fileType(path) != osgDB::FILE_NOT_FOUND;
}

bool directoryExists(const std::string& path)
{
    return osgDB::fileType(path) == osgDB::DIRECTORY;
}

std::string directoryOf(const std::string& path)
{
    std::string value = normalizedSeparators(path);
    size_t slash = value.find_last_of('/');
    if (slash == std::string::npos) return ".";
    if (slash == 0) return "/";
    return value.substr(0, slash);
}

std::string fileNameOf(const std::string& path)
{
    std::string value = normalizedSeparators(path);
    size_t slash = value.find_last_of('/');
    return (slash == std::string::npos) ? value : value.substr(slash + 1);
}

std::string changeExtension(const std::string& path, const std::string& extension)
{
    std::string name = fileNameOf(path);
    size_t dot = name.find_last_of('.');
    std::string root = name;
    if (dot != std::string::npos && dot > 0) root = name.substr(0, dot);
    if (!extension.empty() && extension[0] != '.') return root + "." + extension;
    return root + extension;
}

std::string joinPath(const std::string& directory, const std::string& name)
{
    if (name.empty()) return directory;
    if (isAbsolutePath(name)) return name;
    if (directory.empty()) return name;
    char last = directory[directory.size() - 1];
    if (last == '/' || last == '\\') return directory + name;
    return directory + "/" + name;
}

std::vector<std::string> listFiles(const std::string& directory, const std::string& extension,
                                   unsigned int maxDepth, size_t limit)
{
    std::vector<std::string> result;
    if (!directoryExists(directory)) return result;
    osgDB::DirectoryContents contents = osgDB::getDirectoryContents(directory);
    std::sort(contents.begin(), contents.end());
    for (size_t i = 0; i < contents.size() && result.size() < limit; ++i)
    {
        const std::string& name = contents[i];
        if (name == "." || name == "..") continue;
        std::string path = joinPath(directory, name);
        if (directoryExists(path))
        {
            if (maxDepth > 0)
            {
                std::vector<std::string> nested = listFiles(path, extension, maxDepth - 1,
                                                            limit - result.size());
                result.insert(result.end(), nested.begin(), nested.end());
            }
        }
        else if (extension.empty() || endsWithIgnoreCase(path, extension))
        {
            result.push_back(path);
        }
    }
    return result;
}

bool isAbsolutePath(const std::string& path)
{
    std::string value = normalizedSeparators(path);
    if (value.empty()) return false;
    if (value[0] == '/') return true;
    return value.size() >= 2 && std::isalpha((unsigned char)value[0]) && value[1] == ':';
}

std::string normalizeLexicalPath(const std::string& path)
{
    std::string value = normalizedSeparators(path);
    std::string prefix;
    size_t begin = 0;
    if (value.size() >= 2 && std::isalpha((unsigned char)value[0]) && value[1] == ':')
    {
        prefix = value.substr(0, 2);
        begin = 2;
        while (begin < value.size() && value[begin] == '/') ++begin;
        if (!prefix.empty()) prefix += "/";
    }
    else if (value.size() >= 2 && value[0] == '/' && value[1] == '/')
    {
        prefix = "//";
        begin = 2;
    }
    else if (!value.empty() && value[0] == '/')
    {
        prefix = "/";
        begin = 1;
    }

    std::vector<std::string> parts;
    size_t position = begin;
    while (position <= value.size())
    {
        size_t end = value.find('/', position);
        std::string part = value.substr(position, end == std::string::npos ? std::string::npos : end - position);
        if (part.empty() || part == ".") { if (end == std::string::npos) break; position = end + 1; continue; }
        if (part == "..")
        {
            if (!parts.empty() && parts.back() != "..") parts.pop_back();
            else if (prefix.empty()) parts.push_back(part);
        }
        else parts.push_back(part);
        if (end == std::string::npos) break;
        position = end + 1;
    }

    std::string result = prefix;
    for (size_t i = 0; i < parts.size(); ++i)
    {
        if (i) result += "/";
        result += parts[i];
    }
    if (result.empty()) result = ".";
    return result;
}

bool pathsEqual(const std::string& a, const std::string& b)
{
    std::string na = normalizeLexicalPath(a), nb = normalizeLexicalPath(b);
#ifdef _WIN32
    std::transform(na.begin(), na.end(), na.begin(), (int(*)(int))std::tolower);
    std::transform(nb.begin(), nb.end(), nb.begin(), (int(*)(int))std::tolower);
#endif
    return na == nb;
}

bool safePathCombine(const std::string& baseDirectory, const std::string& relativePath,
                     std::string& result, std::string* error)
{
    if (trim(baseDirectory).empty() || trim(relativePath).empty())
    {
        setError(error, "referenced path is empty.");
        return false;
    }
    for (size_t i = 0; i < relativePath.size(); ++i)
    {
        unsigned char ch = (unsigned char)relativePath[i];
        if (ch < 32 || ch == '<' || ch == '>' || ch == ':' || ch == '"' || ch == '|' ||
            ch == '?' || ch == '*')
        {
            setError(error, "referenced path contains invalid characters.");
            return false;
        }
    }
    std::string relative = normalizedSeparators(relativePath);
    if (relative[0] == '/' || isAbsolutePath(relative))
    {
        setError(error, "referenced path must be relative.");
        return false;
    }
    std::string base = normalizeLexicalPath(baseDirectory);
    std::string combined = normalizeLexicalPath(joinPath(base, relative));
    std::string prefix = base;
    if (prefix.empty() || prefix[prefix.size() - 1] != '/') prefix += "/";
#ifdef _WIN32
    std::string lowerCombined = lowerCase(combined), lowerPrefix = lowerCase(prefix);
    if (!startsWith(lowerCombined, lowerPrefix))
#else
    if (!startsWith(combined, prefix))
#endif
    {
        setError(error, "referenced path resolves outside the project directory.");
        return false;
    }
    result = combined;
    return true;
}

unsigned int popCount8(uint8_t value)
{
    unsigned int count = 0;
    while (value) { count += value & 1; value >>= 1; }
    return count;
}

unsigned int popCount64(uint64_t value)
{
    unsigned int count = 0;
    while (value) { value &= value - 1; ++count; }
    return count;
}

int trailingZeroCount64(uint64_t value)
{
    if (!value) return 0;
    int count = 0;
    while ((value & 1) == 0) { value >>= 1; ++count; }
    return count;
}

bool inflateRaw(const unsigned char* data, size_t length, size_t maxOutput,
                std::vector<unsigned char>& result, std::string* error)
{
    result.clear();
#ifdef VERSE_POINTS_WITH_ZLIB
    z_stream stream;
    std::memset(&stream, 0, sizeof(stream));
    if (inflateInit2(&stream, -15) != Z_OK)
    {
        setError(error, "cannot initialize the raw DEFLATE decoder.");
        return false;
    }
    stream.next_in = (Bytef*)data;
    stream.avail_in = (uInt)std::min(length, (size_t)std::numeric_limits<uInt>::max());
    int status = Z_OK;
    bool ok = true;
    while (status != Z_STREAM_END)
    {
        if (result.size() >= maxOutput)
        {
            unsigned char extra = 0;
            stream.next_out = &extra;
            stream.avail_out = 1;
            status = inflate(&stream, Z_NO_FLUSH);
            if (stream.avail_out == 0 || (status != Z_OK && status != Z_STREAM_END))
            {
                ok = false;
                break;
            }
            if (stream.avail_in == 0 && status != Z_STREAM_END) { ok = false; break; }
            continue;
        }
        size_t oldSize = result.size();
        size_t chunk = std::min(InflateChunkSize, maxOutput - oldSize);
        result.resize(oldSize + chunk);
        stream.next_out = (Bytef*)&result[oldSize];
        stream.avail_out = (uInt)chunk;
        status = inflate(&stream, Z_NO_FLUSH);
        result.resize(oldSize + chunk - stream.avail_out);
        if (status != Z_OK && status != Z_STREAM_END) { ok = false; break; }
        if (stream.avail_in == 0 && status != Z_STREAM_END) { ok = false; break; }
    }
    inflateEnd(&stream);
    if (!ok)
    {
        result.clear();
        setError(error, "raw DEFLATE stream is invalid or exceeds the accepted size.");
        return false;
    }
    return true;
#else
    (void)data; (void)length; (void)maxOutput;
    setError(error, "DEFLATE support is not available in this build.");
    return false;
#endif
}

bool inflateGzip(const unsigned char* data, size_t length, size_t maxOutput,
                 std::vector<unsigned char>& result, std::string* error)
{
    result.clear();
#ifdef VERSE_POINTS_WITH_ZLIB
    if (length < 18 || data[0] != 0x1f || data[1] != 0x8b || data[2] != 0x08)
    {
        setError(error, "gzip stream has an invalid header.");
        return false;
    }
    z_stream stream;
    std::memset(&stream, 0, sizeof(stream));
    if (inflateInit2(&stream, 15 + 16) != Z_OK)
    {
        setError(error, "cannot initialize the gzip decoder.");
        return false;
    }
    stream.next_in = (Bytef*)data;
    stream.avail_in = (uInt)std::min(length, (size_t)std::numeric_limits<uInt>::max());
    int status = Z_OK;
    bool ok = true;
    while (status != Z_STREAM_END)
    {
        if (result.size() >= maxOutput)
        {
            unsigned char extra = 0;
            stream.next_out = &extra;
            stream.avail_out = 1;
            status = inflate(&stream, Z_NO_FLUSH);
            if (stream.avail_out == 0 || (status != Z_OK && status != Z_STREAM_END))
            {
                ok = false;
                break;
            }
            if (stream.avail_in == 0 && status != Z_STREAM_END) { ok = false; break; }
            continue;
        }
        size_t oldSize = result.size();
        size_t chunk = std::min(InflateChunkSize, maxOutput - oldSize);
        result.resize(oldSize + chunk);
        stream.next_out = (Bytef*)&result[oldSize];
        stream.avail_out = (uInt)chunk;
        status = inflate(&stream, Z_NO_FLUSH);
        result.resize(oldSize + chunk - stream.avail_out);
        if (status != Z_OK && status != Z_STREAM_END) { ok = false; break; }
        if (stream.avail_in == 0 && status != Z_STREAM_END) { ok = false; break; }
    }
    inflateEnd(&stream);
    if (!ok)
    {
        result.clear();
        setError(error, "gzip stream is invalid or exceeds the accepted size.");
        return false;
    }
    return true;
#else
    (void)data; (void)length; (void)maxOutput;
    setError(error, "gzip support is not available in this build.");
    return false;
#endif
}

bool zstdDecompress(const unsigned char* data, size_t length, size_t maxOutput,
                    std::vector<unsigned char>& result, std::string* error)
{
    result.clear();
    if (!data || !length) return true;
    ZSTD_DStream* stream = ZSTD_createDStream();
    if (!stream)
    {
        setError(error, "cannot initialize the Zstandard decoder.");
        return false;
    }
    ZSTD_inBuffer input = { data, length, 0 };
    ZSTD_outBuffer output = { NULL, 0, 0 };
    std::vector<unsigned char> buffer;
    size_t status = ZSTD_initDStream(stream);
    bool ok = true;
    while (true)
    {
        if (!ZSTD_isError(status) && output.pos == output.size && buffer.size() >= maxOutput)
        {
            ok = false;
            break;
        }
        if (!ZSTD_isError(status) && output.pos == output.size)
        {
            size_t newSize = std::min(maxOutput, std::max(buffer.size() * 2, (size_t)1 << 16));
            if (newSize <= buffer.size()) newSize = std::min(maxOutput, buffer.size() + InflateChunkSize);
            if (newSize <= buffer.size()) { ok = false; break; }
            buffer.resize(newSize);
            output.dst = &buffer[0]; output.size = buffer.size(); output.pos = 0;
        }
        size_t previousInput = input.pos, previousOutput = output.pos;
        status = ZSTD_decompressStream(stream, &output, &input);
        if (ZSTD_isError(status))
        {
            setError(error, std::string("Zstandard stream is invalid: ") + ZSTD_getErrorName(status));
            ok = false;
            break;
        }
        if (status == 0 && input.pos == input.size) break;
        if (input.pos == previousInput && output.pos == previousOutput && status != 0)
        {
            // Let the decoder flush pending output once, then give up if it stalls.
            status = ZSTD_decompressStream(stream, &output, &input);
            if (ZSTD_isError(status) ||
                (input.pos == previousInput && output.pos == previousOutput))
            {
                setError(error, "Zstandard stream does not make progress.");
                ok = false;
                break;
            }
        }
    }
    ZSTD_freeDStream(stream);
    if (!ok) { result.clear(); return false; }
    result.assign(buffer.begin(), buffer.begin() + output.pos);
    return true;
}

bool readZipDirectory(const std::vector<unsigned char>& data, std::vector<ZipEntry>& entries,
                      std::string* error)
{
    entries.clear();
    const unsigned char* p = data.empty() ? NULL : &data[0];
    size_t eocd = std::string::npos;
    if (data.size() >= 22)
    {
        for (size_t i = data.size() - 22; ; --i)
        {
            if (p[i] == 0x50 && p[i + 1] == 0x4b && p[i + 2] == 0x05 && p[i + 3] == 0x06)
            {
                eocd = i;
                break;
            }
            if (i == 0) break;
        }
    }
    if (eocd == std::string::npos)
    {
        setError(error, "ZIP archive has no end-of-central-directory record.");
        return false;
    }
    BufferReader reader(p, data.size());
    reader.seek(eocd + 4);
    uint16_t disk = reader.readU16(), cdDisk = reader.readU16();
    uint16_t diskEntries = reader.readU16(), totalEntries = reader.readU16();
    uint64_t cdSize = reader.readU32(), cdOffset = reader.readU32();
    if (disk != 0 || cdDisk != 0)
    {
        setError(error, "multi-disk ZIP archives are not supported.");
        return false;
    }
    if (totalEntries == 0xffff || cdSize == 0xffffffff || cdOffset == 0xffffffff)
    {
        if (eocd < 20 || p[eocd - 20] != 0x50 || p[eocd - 19] != 0x4b ||
            p[eocd - 18] != 0x06 || p[eocd - 17] != 0x07)
        {
            setError(error, "ZIP64 archive has no locator record.");
            return false;
        }
        uint64_t zip64Offset = readU64(p + eocd - 12, true);
        if (zip64Offset + 56 > data.size() || p[zip64Offset] != 0x50 || p[zip64Offset + 1] != 0x4b ||
            p[zip64Offset + 2] != 0x06 || p[zip64Offset + 3] != 0x06)
        {
            setError(error, "ZIP64 end-of-central-directory record is invalid.");
            return false;
        }
        totalEntries = (uint16_t)std::min<uint64_t>(readU64(p + zip64Offset + 32, true), 0xffff);
        cdSize = readU64(p + zip64Offset + 40, true);
        cdOffset = readU64(p + zip64Offset + 48, true);
    }
    if (cdOffset + cdSize > data.size())
    {
        setError(error, "ZIP central directory points outside the archive.");
        return false;
    }
    if (totalEntries > 65535)
    {
        setError(error, "ZIP archive declares too many entries.");
        return false;
    }
    reader.seek((size_t)cdOffset);
    for (uint16_t i = 0; i < totalEntries; ++i)
    {
        if (reader.remaining() < 46 || reader.readU32() != 0x02014b50)
        {
            setError(error, "ZIP central directory entry is invalid.");
            return false;
        }
        reader.skip(2); // version made by
        reader.skip(2); // version needed
        uint16_t flags = reader.readU16();
        ZipEntry entry;
        entry.method = reader.readU16();
        reader.skip(4); // DOS time/date
        uint32_t crc = reader.readU32();
        entry.compressedSize = reader.readU32();
        entry.uncompressedSize = reader.readU32();
        uint16_t nameLength = reader.readU16(), extraLength = reader.readU16();
        uint16_t commentLength = reader.readU16();
        reader.skip(2); // disk number start
        reader.skip(2); // internal attributes
        reader.skip(4); // external attributes
        entry.localHeaderOffset = reader.readU32();
        entry.name = reader.readAscii(nameLength);
        std::vector<unsigned char> extra = reader.readBytes(extraLength);
        reader.skip(commentLength);
        BufferReader extraReader(extra);
        while (extraReader.remaining() >= 4)
        {
            uint16_t id = extraReader.readU16(), size = extraReader.readU16();
            if (extraReader.remaining() < size) break;
            if (id == 1)
            {
                size_t before = extraReader.position();
                if (entry.uncompressedSize == 0xffffffff && extraReader.remaining() >= 8)
                    entry.uncompressedSize = extraReader.readU64();
                if (entry.compressedSize == 0xffffffff && extraReader.remaining() >= 8)
                    entry.compressedSize = extraReader.readU64();
                if (entry.localHeaderOffset == 0xffffffff && extraReader.remaining() >= 8)
                    entry.localHeaderOffset = extraReader.readU64();
                extraReader.seek(before + size);
            }
            else extraReader.skip(size);
        }
        if ((flags & 1) == 0 && crc == 0 && entry.uncompressedSize == 0) { /* empty entry */ }
        entries.push_back(entry);
    }
    return true;
}

bool extractZipEntry(const std::vector<unsigned char>& data, const ZipEntry& entry,
                     std::vector<unsigned char>& result, std::string* error)
{
    result.clear();
    if (entry.localHeaderOffset + 30 > data.size())
    {
        setError(error, "ZIP local header points outside the archive.");
        return false;
    }
    BufferReader reader(&data[0], data.size());
    reader.seek((size_t)entry.localHeaderOffset);
    if (reader.readU32() != 0x04034b50)
    {
        setError(error, "ZIP local header signature is invalid.");
        return false;
    }
    reader.skip(4); // version and flags
    uint16_t method = reader.readU16();
    reader.skip(8); // time, date and CRC
    reader.skip(8); // compressed and uncompressed size from local header
    uint16_t nameLength = reader.readU16(), extraLength = reader.readU16();
    reader.seek((size_t)(entry.localHeaderOffset + 30 + nameLength + extraLength));
    if (method != entry.method || reader.remaining() < entry.compressedSize)
    {
        setError(error, "ZIP entry data is truncated.");
        return false;
    }
    const unsigned char* compressed = &data[reader.position()];
    if (method == 0)
    {
        result.assign(compressed, compressed + entry.compressedSize);
        return true;
    }
    if (method == 8)
        return inflateRaw(compressed, (size_t)entry.compressedSize,
                          std::max<size_t>(entry.uncompressedSize, 1), result, error);
    setError(error, "ZIP entry uses an unsupported compression method.");
    return false;
}
}
