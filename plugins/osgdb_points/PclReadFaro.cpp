// FARO .fls reader, ported from PclIO (MIT) src/PclIO/Formats/Faro/FaroFlsDocument.cs
// and src/PclIO/Internal/Ole2Storage.cs. The OLE2 compound-file reader is a minimal
// read-only implementation of the parts those sources use (FAT/DIFAT/miniFAT,
// 128-byte directory entries, case-insensitive stream lookup). Points are streamed
// on demand; the colour grid is also exposed as an equirectangular panorama when a Color0 stream is present.
// This file is C++14/MSVC compatible and uses no C++17 facilities.

#include "PclRead.h"
#include "PclSupport.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace pclio
{
namespace
{
const uint64_t OLE2_MAGIC = 0xE11AB1A1E011CFD0ULL; // stored little-endian at offset 0
const uint32_t OLE2_END_OF_CHAIN = 0xFFFFFFFEu;
const uint32_t OLE2_FREE_SECTOR = 0xFFFFFFFFu;
const size_t OLE2_HEADER_SIZE = 512;
const size_t OLE2_DIR_ENTRY_SIZE = 128;
const size_t OLE2_MAX_DIRECTORY_ENTRIES = 1u << 16;
const int OLE2_MAX_DIRECTORY_DEPTH = 16;

const uint64_t MAX_METADATA_BYTES = 1ull << 20;
const uint64_t MAX_GRID_CELLS = 1ull << 27;
const int MAX_DEFLATE_RATIO = 1032;
const long long HEADER_SLACK = 64 * 1024;
const int HEADER_SEARCH_WINDOW = 256;
const int DEFAULT_RECORD_SIZE = 8;
const int MAX_RECORD_SIZE = 64;
const uint16_t MAX_TWELVE_BIT_INTENSITY = 4095;
const double TWELVE_BIT_SCALE = 2048.0;
const double SIXTEEN_BIT_SCALE = 65535.0;
const double MIN_RANGE = 0.1;
const double MAX_RANGE = 350.0;
const double PI_VALUE = 3.14159265358979323846;
const double TAU_VALUE = 2.0 * PI_VALUE;
const double ANGLE_TOLERANCE = 1e-6;
const size_t FOLDER_CHUNK_RECORDS = 8192;
const long long NO_MAX_POINTS = std::numeric_limits<long long>::max();

std::string corrupt(const std::string& message) { return "Malformed point cloud file: " + message; }
std::string truncated(const std::string& expected)
{
    return "Point cloud file is truncated; expected " + expected + ".";
}
std::string unsupported(const std::string& message) { return "Unsupported point cloud feature: " + message; }

bool isAsciiDigit(unsigned char c) { return c >= '0' && c <= '9'; }

bool regexSpace(unsigned char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

bool parseDigitsUnsigned(const std::string& text, unsigned long long& value)
{
    if (text.empty()) return false;
    for (size_t i = 0; i < text.size(); ++i)
        if (!isAsciiDigit((unsigned char)text[i])) return false;
    return parseUnsigned(text, value);
}

bool skipRegexSpace(const std::string& text, size_t& position)
{
    bool skipped = false;
    while (position < text.size() && regexSpace((unsigned char)text[position]))
    {
        ++position;
        skipped = true;
    }
    return skipped;
}

size_t byteLimit(uint64_t length)
{
    uint64_t limit = (uint64_t)std::numeric_limits<size_t>::max();
    return (size_t)(length > limit ? limit : length);
}

std::string lowerAscii(const std::string& value)
{
    std::string result(value);
    for (size_t i = 0; i < result.size(); ++i)
        result[i] = (char)std::tolower((unsigned char)result[i]);
    return result;
}

bool hasOle2Magic(const std::string& path)
{
    if (!fileExists(path)) return false;
    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
    if (!in) return false;
    unsigned char magic[8];
    in.read((char*)magic, sizeof(magic));
    return (size_t)in.gcount() == sizeof(magic) && readU64(magic) == OLE2_MAGIC;
}

void appendUtf8(std::string& result, uint32_t codePoint)
{
    if (codePoint < 0x80) result.push_back((char)codePoint);
    else if (codePoint < 0x800)
    {
        result.push_back((char)(0xc0 | (codePoint >> 6)));
        result.push_back((char)(0x80 | (codePoint & 0x3f)));
    }
    else
    {
        result.push_back((char)(0xe0 | (codePoint >> 12)));
        result.push_back((char)(0x80 | ((codePoint >> 6) & 0x3f)));
        result.push_back((char)(0x80 | (codePoint & 0x3f)));
    }
}

std::string decodeUtf16Name(const std::vector<unsigned char>& data, size_t offset, size_t chars)
{
    std::string result;
    for (size_t i = 0; i < chars; ++i)
    {
        uint16_t unit = readU16(&data[offset + i * 2]);
        if (unit >= 0xd800 && unit <= 0xdbff && i + 1 < chars)
        {
            uint16_t low = readU16(&data[offset + (i + 1) * 2]);
            if (low >= 0xdc00 && low <= 0xdfff)
            {
                uint32_t cp = 0x10000u + (((uint32_t)(unit - 0xd800)) << 10) + (uint32_t)(low - 0xdc00);
                appendUtf8(result, cp);
                ++i;
                continue;
            }
        }
        appendUtf8(result, unit);
    }
    return result;
}

std::string normalizeOlePath(const std::string& path)
{
    std::string value;
    value.reserve(path.size());
    for (size_t i = 0; i < path.size(); ++i)
        value.push_back(path[i] == '\\' ? '/' : path[i]);
    size_t begin = 0, end = value.size();
    while (begin < end && value[begin] == '/') ++begin;
    while (end > begin && value[end - 1] == '/') --end;
    return lowerAscii(value.substr(begin, end - begin));
}

struct Ole2DirEntry
{
    std::string name;
    uint8_t objectType;
    uint32_t startSector;
    uint64_t streamSize;
    int left, right, child;
    Ole2DirEntry() : objectType(0), startSector(0), streamSize(0), left(-1), right(-1), child(-1) {}
    Ole2DirEntry(const std::string& n, uint8_t type, uint32_t start, uint64_t size,
                 int l, int r, int c)
        : name(n), objectType(type), startSector(start), streamSize(size), left(l), right(r), child(c) {}
};

// Minimal read-only MS-CFB reader. Every sector id, chain and declared size is checked
// against the file length and the FAT before it is used.
class Ole2Storage
{
public:
    static Ole2Storage* open(const std::string& path)
    {
        uint64_t length = fileLength(path);
        std::vector<unsigned char> data = readAllBytes(path, byteLimit(length));
        return new Ole2Storage(data);
    }

    bool streamExists(const std::string& path) const
    {
        return _entryMap.find(normalizeOlePath(path)) != _entryMap.end();
    }

    uint64_t streamLength(const std::string& path) const { return _entries[findEntry(path)].streamSize; }

    std::vector<unsigned char> readStream(const std::string& path) const
    {
        const Ole2DirEntry& entry = _entries[findEntry(path)];
        if (entry.streamSize == 0) return std::vector<unsigned char>();
        size_t size = checkedSize(entry.streamSize);
        if (entry.streamSize < _miniStreamCutoff) return readMiniStream(entry.startSector, size);
        return readSectorChain(entry.startSector, entry.streamSize, true);
    }

private:
    std::vector<unsigned char> _data;
    size_t _sectorSize, _miniSectorSize;
    uint32_t _miniStreamCutoff;
    size_t _sectorCount;
    std::vector<uint32_t> _fat, _miniFat;
    std::vector<Ole2DirEntry> _entries;
    std::map<std::string, int> _entryMap;
    std::vector<unsigned char> _miniStream;

    explicit Ole2Storage(const std::vector<unsigned char>& data)
        : _data(data), _sectorSize(512), _miniSectorSize(64), _miniStreamCutoff(4096), _sectorCount(0)
    {
        if (_data.size() < OLE2_HEADER_SIZE) throw PclError(truncated("a 512-byte OLE2 header"));
        if (readU64(&_data[0]) != OLE2_MAGIC) throw PclError(corrupt("OLE2 signature mismatch."));

        uint16_t sectorShift = readU16(&_data[0x1e]);
        uint16_t miniSectorShift = readU16(&_data[0x20]);
        if (sectorShift != 9 && sectorShift != 12)
        {
            std::ostringstream out;
            out << "unsupported OLE2 sector shift " << sectorShift << ".";
            throw PclError(corrupt(out.str()));
        }
        if (miniSectorShift != 6)
        {
            std::ostringstream out;
            out << "unsupported OLE2 mini sector shift " << miniSectorShift << ".";
            throw PclError(corrupt(out.str()));
        }
        _sectorSize = (size_t)1 << sectorShift;
        _miniSectorSize = (size_t)1 << miniSectorShift;

        uint32_t numFatSectors = readU32(&_data[0x2c]);
        uint32_t firstDirSector = readU32(&_data[0x30]);
        _miniStreamCutoff = readU32(&_data[0x38]);
        uint32_t firstMiniFatSector = readU32(&_data[0x3c]);
        uint32_t numMiniFatSectors = readU32(&_data[0x40]);
        uint32_t firstDifSector = readU32(&_data[0x44]);
        uint32_t numDifSectors = readU32(&_data[0x48]);

        uint64_t sectors = 0;
        if (_data.size() > _sectorSize)
            sectors = ((uint64_t)_data.size() - _sectorSize + _sectorSize - 1) / _sectorSize;
        if (sectors > (uint64_t)std::numeric_limits<int>::max())
            throw PclError(unsupported("OLE2 file has too many sectors."));
        if (numFatSectors > sectors || numMiniFatSectors > sectors || numDifSectors > sectors)
            throw PclError(corrupt("OLE2 header declares more sectors than the file contains."));
        _sectorCount = (size_t)sectors;

        loadFat(numFatSectors, firstDifSector, numDifSectors);
        loadMiniFat(firstMiniFatSector, numMiniFatSectors);
        loadDirectory(firstDirSector);
    }

    static size_t checkedSize(uint64_t size)
    {
        if (size > (uint64_t)std::numeric_limits<size_t>::max())
            throw PclError(unsupported("OLE2 stream is larger than the supported maximum."));
        return (size_t)size;
    }

    static int toIndex(uint32_t value) { return value <= (uint32_t)std::numeric_limits<int>::max() ? (int)value : -1; }

    void readSectorInto(uint32_t sectorId, unsigned char* destination, size_t count) const
    {
        if (sectorId >= (uint32_t)_sectorCount)
        {
            std::ostringstream out;
            out << "sector id " << sectorId << " lies outside the file.";
            throw PclError(corrupt(out.str()));
        }
        uint64_t offset = ((uint64_t)1 + sectorId) * (uint64_t)_sectorSize;
        if (offset + count > (uint64_t)_data.size())
        {
            std::ostringstream out;
            out << "sector " << sectorId;
            throw PclError(truncated(out.str()));
        }
        if (count) std::memcpy(destination, &_data[(size_t)offset], count);
    }

    void loadFat(uint32_t numFatSectors, uint32_t firstDifSector, uint32_t numDifSectors)
    {
        std::vector<uint32_t> fatSectorIds;
        for (size_t i = 0; i < 109 && fatSectorIds.size() < numFatSectors; ++i)
        {
            uint32_t id = readU32(&_data[0x4c + i * 4]);
            if (id != OLE2_FREE_SECTOR && id != OLE2_END_OF_CHAIN) fatSectorIds.push_back(id);
        }
        if (fatSectorIds.size() < numFatSectors && numDifSectors > 0)
        {
            std::vector<bool> seen(_sectorCount, false);
            std::vector<unsigned char> buffer(_sectorSize);
            size_t entriesPerDif = (_sectorSize / 4) - 1;
            uint32_t current = firstDifSector;
            for (uint32_t d = 0; d < numDifSectors && current != OLE2_END_OF_CHAIN &&
                 current != OLE2_FREE_SECTOR && fatSectorIds.size() < numFatSectors; ++d)
            {
                readSectorInto(current, &buffer[0], _sectorSize);
                if (seen[current]) throw PclError(corrupt("OLE2 DIFAT chain contains a cycle."));
                seen[current] = true;
                for (size_t i = 0; i < entriesPerDif && fatSectorIds.size() < numFatSectors; ++i)
                {
                    uint32_t id = readU32(&buffer[i * 4]);
                    if (id != OLE2_FREE_SECTOR && id != OLE2_END_OF_CHAIN) fatSectorIds.push_back(id);
                }
                current = readU32(&buffer[entriesPerDif * 4]);
            }
        }
        if (fatSectorIds.size() < numFatSectors)
            throw PclError(corrupt("OLE2 FAT sector list is shorter than declared."));

        size_t intsPerSector = _sectorSize / 4;
        _fat.assign(fatSectorIds.size() * intsPerSector, 0);
        std::vector<unsigned char> buffer(_sectorSize);
        for (size_t s = 0; s < fatSectorIds.size(); ++s)
        {
            readSectorInto(fatSectorIds[s], &buffer[0], _sectorSize);
            for (size_t i = 0; i < intsPerSector; ++i)
                _fat[s * intsPerSector + i] = readU32(&buffer[i * 4]);
        }
    }

    std::vector<uint32_t> chain(uint32_t startSector) const
    {
        std::vector<bool> seen(_sectorCount, false);
        std::vector<uint32_t> result;
        uint32_t current = startSector;
        while (current != OLE2_END_OF_CHAIN)
        {
            if (current >= (uint32_t)_sectorCount)
            {
                std::ostringstream out;
                out << "sector id " << current << " lies outside the file.";
                throw PclError(corrupt(out.str()));
            }
            if (seen[current]) throw PclError(corrupt("OLE2 sector chain contains a cycle."));
            seen[current] = true;
            result.push_back(current);
            if (current >= (uint32_t)_fat.size())
            {
                std::ostringstream out;
                out << "sector " << current << " is not covered by the FAT.";
                throw PclError(corrupt(out.str()));
            }
            current = _fat[current];
        }
        return result;
    }

    // exact: read length bytes even if the chain is longer; otherwise read the
    // whole chain but never more than length bytes.
    std::vector<unsigned char> readSectorChain(uint32_t startSector, uint64_t length, bool exact) const
    {
        if (exact)
        {
            if (length > (uint64_t)_data.size())
                throw PclError(corrupt("OLE2 stream size exceeds the file size."));
            std::vector<unsigned char> result(checkedSize(length));
            size_t filled = 0;
            std::vector<uint32_t> sectors = chain(startSector);
            for (size_t i = 0; i < sectors.size() && filled < result.size(); ++i)
            {
                size_t chunk = std::min(_sectorSize, result.size() - filled);
                readSectorInto(sectors[i], &result[filled], chunk);
                filled += chunk;
            }
            if (filled < result.size())
            {
                std::ostringstream out;
                out << length << " bytes in an OLE2 sector chain";
                throw PclError(truncated(out.str()));
            }
            return result;
        }

        std::vector<unsigned char> result;
        std::vector<unsigned char> buffer(_sectorSize);
        std::vector<uint32_t> sectors = chain(startSector);
        for (size_t i = 0; i < sectors.size(); ++i)
        {
            if ((uint64_t)result.size() + _sectorSize > length)
                throw PclError(corrupt("OLE2 sector chain is longer than allowed."));
            readSectorInto(sectors[i], &buffer[0], _sectorSize);
            result.insert(result.end(), buffer.begin(), buffer.end());
        }
        return result;
    }

    void loadMiniFat(uint32_t firstMiniFatSector, uint32_t numMiniFatSectors)
    {
        if (numMiniFatSectors == 0) return;
        uint64_t length = (uint64_t)numMiniFatSectors * _sectorSize;
        std::vector<unsigned char> bytes = readSectorChain(firstMiniFatSector, length, true);
        _miniFat.resize(bytes.size() / 4);
        for (size_t i = 0; i < _miniFat.size(); ++i) _miniFat[i] = readU32(&bytes[i * 4]);
    }

    void loadDirectory(uint32_t firstDirSector)
    {
        uint64_t maxLength = (uint64_t)OLE2_MAX_DIRECTORY_ENTRIES * OLE2_DIR_ENTRY_SIZE;
        std::vector<unsigned char> bytes = readSectorChain(firstDirSector, maxLength, false);
        size_t entryCount = bytes.size() / OLE2_DIR_ENTRY_SIZE;
        for (size_t i = 0; i < entryCount; ++i)
        {
            const unsigned char* entry = &bytes[i * OLE2_DIR_ENTRY_SIZE];
            uint8_t objectType = entry[0x42];
            if (objectType == 0)
            {
                _entries.push_back(Ole2DirEntry());
                continue;
            }
            uint16_t nameLength = readU16(entry + 0x40);
            if (nameLength > 64) throw PclError(corrupt("OLE2 directory entry name is too long."));
            size_t chars = nameLength >= 2 ? (nameLength / 2) - 1 : 0;
            std::string name = decodeUtf16Name(bytes, i * OLE2_DIR_ENTRY_SIZE, chars);
            _entries.push_back(Ole2DirEntry(name, objectType, readU32(entry + 0x74),
                                            readU64(entry + 0x78), toIndex(readU32(entry + 0x44)),
                                            toIndex(readU32(entry + 0x48)), toIndex(readU32(entry + 0x4c))));
        }
        if (_entries.empty() || _entries[0].objectType != 5)
            throw PclError(corrupt("OLE2 directory has no root entry."));
        if (_entries[0].streamSize > 0)
            _miniStream = readSectorChain(_entries[0].startSector, _entries[0].streamSize, true);
        buildHierarchy(_entries[0].child);
    }

    void buildHierarchy(int rootChild)
    {
        struct Frame
        {
            int index;
            std::string path;
            int depth;
            bool emit;
            Frame(int i, const std::string& p, int d, bool e) : index(i), path(p), depth(d), emit(e) {}
        };
        std::vector<bool> visited(_entries.size(), false);
        std::vector<Frame> stack;
        stack.push_back(Frame(rootChild, std::string(), 0, false));
        while (!stack.empty())
        {
            Frame frame = stack.back();
            stack.pop_back();
            if (!frame.emit)
            {
                if (frame.index < 0 || frame.index >= (int)_entries.size()) continue;
                if (_entries[frame.index].objectType == 0 || visited[frame.index]) continue;
                visited[frame.index] = true;
                stack.push_back(Frame(frame.index, frame.path, frame.depth, true));
                stack.push_back(Frame(_entries[frame.index].left, frame.path, frame.depth, false));
                continue;
            }
            const Ole2DirEntry& node = _entries[frame.index];
            std::string fullPath = frame.path.empty() ? node.name : frame.path + "/" + node.name;
            if (!node.name.empty())
            {
                _entryMap[normalizeOlePath(fullPath)] = frame.index;
                if (_entryMap.find(normalizeOlePath(node.name)) == _entryMap.end())
                    _entryMap[normalizeOlePath(node.name)] = frame.index;
            }
            stack.push_back(Frame(node.right, frame.path, frame.depth, false));
            if (node.objectType == 1 && node.child >= 0)
            {
                if (frame.depth + 1 > OLE2_MAX_DIRECTORY_DEPTH)
                    throw PclError(corrupt("OLE2 directory is nested too deeply."));
                stack.push_back(Frame(node.child, fullPath, frame.depth + 1, false));
            }
        }
    }

    std::vector<unsigned char> readMiniStream(uint32_t startSector, size_t size) const
    {
        if (_miniStream.empty()) throw PclError(corrupt("OLE2 file has small streams but no mini stream."));
        if (size > _miniStream.size())
            throw PclError(corrupt("OLE2 small stream is larger than the mini stream."));
        size_t miniSectorCount = (_miniStream.size() + _miniSectorSize - 1) / _miniSectorSize;
        std::vector<bool> seen(miniSectorCount, false);
        std::vector<unsigned char> result(size);
        size_t filled = 0;
        uint32_t current = startSector;
        while (filled < size)
        {
            if (current >= (uint32_t)miniSectorCount)
            {
                std::ostringstream out;
                out << "mini sector id " << current << " lies outside the mini stream.";
                throw PclError(corrupt(out.str()));
            }
            if (seen[current]) throw PclError(corrupt("OLE2 mini sector chain contains a cycle."));
            seen[current] = true;
            uint64_t offset = (uint64_t)current * _miniSectorSize;
            size_t chunk = std::min(_miniSectorSize, size - filled);
            if (offset + chunk > _miniStream.size()) throw PclError(truncated("a mini stream sector"));
            std::memcpy(&result[filled], &_miniStream[(size_t)offset], chunk);
            filled += chunk;
            if (filled < size)
            {
                if (current >= (uint32_t)_miniFat.size())
                {
                    std::ostringstream out;
                    out << "mini sector " << current << " is not covered by the mini FAT.";
                    throw PclError(corrupt(out.str()));
                }
                current = _miniFat[current];
            }
        }
        return result;
    }

    int findEntry(const std::string& path) const
    {
        std::map<std::string, int>::const_iterator it = _entryMap.find(normalizeOlePath(path));
        if (it == _entryMap.end())
            throw PclError("Stream not found in OLE2 storage: " + path);
        return it->second;
    }
};

std::string firstExisting(Ole2Storage& storage, const std::vector<std::string>& names)
{
    for (size_t i = 0; i < names.size(); ++i)
        if (storage.streamExists(names[i])) return names[i];
    return std::string();
}

std::string findFolderFile(const std::string& root, const std::string& name)
{
    std::string direct = joinPath(joinPath(root, "Scans/1"), name);
    if (fileExists(direct)) return direct;
    std::vector<std::string> files = listFiles(root, std::string(), 8, 100000);
    std::string wanted = lowerAscii(name), first;
    for (size_t i = 0; i < files.size(); ++i)
    {
        if (lowerAscii(fileNameOf(files[i])) != wanted) continue;
        if (first.empty() || files[i].compare(first) < 0) first = files[i];
    }
    return first;
}

// Parameters use two spellings: 'Name "key" Value v' and 'key = v'. This implements
// the subset of the C# regular expressions used by PclIO without std::regex.
enum FieldKind { FieldQuoted, FieldToken, FieldDigits, FieldNumber, FieldNonSpaceBrace };

bool captureValue(const std::string& text, size_t& position, FieldKind kind, size_t limit, std::string& value)
{
    size_t begin = position;
    if (kind == FieldQuoted)
    {
        if (position >= text.size() || text[position] != '"') return false;
        ++position;
        begin = position;
        while (position < text.size() && text[position] != '"' && text[position] != '\r' &&
               text[position] != '\n') ++position;
        if (position >= text.size() || text[position] != '"') return false;
        size_t length = position - begin;
        ++position;
        if (length < 1 || length > limit) return false;
        value = text.substr(begin, length);
        return true;
    }
    if (kind == FieldToken)
    {
        if (position < text.size() && text[position] == '"') ++position;
        begin = position;
        while (position < text.size() && !regexSpace((unsigned char)text[position]) &&
               text[position] != '"' && text[position] != '\r' && text[position] != '\n') ++position;
        size_t length = position - begin;
        if (length < 1 || length > limit) return false;
        value = text.substr(begin, length);
        return true;
    }
    if (kind == FieldDigits)
    {
        while (position < text.size() && isAsciiDigit((unsigned char)text[position]) &&
               position - begin < limit) ++position;
        if (position == begin) return false;
        value = text.substr(begin, position - begin);
        return true;
    }
    if (kind == FieldNonSpaceBrace)
    {
        while (position < text.size() && !regexSpace((unsigned char)text[position]) &&
               text[position] != '}') ++position;
        if (position == begin) return false;
        value = text.substr(begin, position - begin);
        return true;
    }

    // FieldNumber: optional '-', digits with optional fraction, optional exponent.
    if (position < text.size() && text[position] == '-') ++position;
    size_t digitStart = position;
    while (position < text.size() && isAsciiDigit((unsigned char)text[position])) ++position;
    if (position < text.size() && text[position] == '.')
    {
        size_t dot = position;
        ++position;
        size_t fractionStart = position;
        while (position < text.size() && isAsciiDigit((unsigned char)text[position])) ++position;
        // A dot without any digit cannot satisfy the pattern; leave it unconsumed so
        // the integer part can satisfy [0-9]+ instead.
        if (position == fractionStart) position = dot;
    }
    if (position == digitStart) return false;
    if (position < text.size() && (text[position] == 'e' || text[position] == 'E'))
    {
        size_t exponent = position;
        ++position;
        if (position < text.size() && (text[position] == '+' || text[position] == '-')) ++position;
        size_t exponentDigits = position;
        while (position < text.size() && isAsciiDigit((unsigned char)text[position])) ++position;
        if (position == exponentDigits) position = exponent;
    }
    value = text.substr(begin, position - begin);
    return true;
}

bool matchNameValue(const std::string& text, size_t start, const std::string& key,
                    FieldKind kind, size_t limit, std::string& value)
{
    size_t p = start;
    if (text.compare(p, 4, "Name") != 0) return false;
    p += 4;
    skipRegexSpace(text, p);
    if (p >= text.size() || text[p] != '"') return false;
    ++p;
    if (text.compare(p, key.size(), key) != 0) return false;
    p += key.size();
    if (p >= text.size() || text[p] != '"') return false;
    ++p;
    skipRegexSpace(text, p);
    if (text.compare(p, 5, "Value") != 0) return false;
    p += 5;
    skipRegexSpace(text, p);
    return captureValue(text, p, kind, limit, value);
}

bool matchBareValue(const std::string& text, size_t start, const std::string& key,
                    FieldKind kind, size_t limit, std::string& value)
{
    size_t p = start;
    if (text.compare(p, key.size(), key) != 0) return false;
    p += key.size();
    skipRegexSpace(text, p);
    if (p < text.size() && text[p] == '=')
    {
        ++p;
        skipRegexSpace(text, p);
    }
    else skipRegexSpace(text, p);
    return captureValue(text, p, kind, limit, value);
}

bool findField(const std::string& text, const std::string& key, FieldKind kind,
               size_t limit, bool allowBare, std::string& value)
{
    for (size_t p = 0; p <= text.size(); ++p)
    {
        if (matchNameValue(text, p, key, kind, limit, value)) return true;
        if (allowBare && matchBareValue(text, p, key, kind, limit, value)) return true;
    }
    return false;
}

struct Geometry
{
    std::string model, serial;
    bool hasModel, hasSerial;
    int rows, cols;
    double rowStart, rowEnd, colEnd;
    bool hasFactor;
    double factor;
    Geometry() : hasModel(false), hasSerial(false), rows(0), cols(0), rowStart(0.0), rowEnd(0.0),
                 colEnd(0.0), hasFactor(false), factor(0.0) {}

    static Geometry parse(const std::string& text)
    {
        Geometry result;
        std::string value;
        if (findField(text, "ScannerModel", FieldQuoted, 128, false, value))
        {
            result.model = value;
            result.hasModel = true;
        }
        if (findField(text, "ScannerSerNo", FieldToken, 64, false, value))
        {
            result.serial = value;
            result.hasSerial = true;
        }

        if (!findField(text, "TotalNumRows", FieldDigits, 10, true, value) &&
            !findField(text, "NumRows", FieldDigits, 10, true, value))
            throw PclError(corrupt("row count is missing"));
        unsigned long long rowsValue = 0;
        if (!parseUnsigned(value, rowsValue) || rowsValue == 0 ||
            rowsValue > (unsigned long long)std::numeric_limits<int>::max())
            throw PclError(corrupt("row count is out of range"));
        result.rows = (int)rowsValue;

        if (!findField(text, "NumCols", FieldDigits, 10, true, value))
            throw PclError(corrupt("column count is missing"));
        unsigned long long colsValue = 0;
        if (!parseUnsigned(value, colsValue) || colsValue == 0 ||
            colsValue > (unsigned long long)std::numeric_limits<int>::max())
            throw PclError(corrupt("column count is out of range"));
        result.cols = (int)colsValue;

        if ((uint64_t)result.rows * (uint64_t)result.cols > MAX_GRID_CELLS)
            throw PclError(unsupported("scan grid is larger than the supported maximum"));

        result.rowStart = requireAngle(text, "RowStartAngle", "start elevation");
        result.rowEnd = requireAngle(text, "RowEndAngle", "end elevation");
        result.colEnd = requireAngle(text, "ColEndAngle", "end azimuth");
        if (std::abs(result.rowStart) > PI_VALUE + ANGLE_TOLERANCE ||
            std::abs(result.rowEnd) > PI_VALUE + ANGLE_TOLERANCE || result.rowStart == result.rowEnd)
            throw PclError(corrupt("elevation range is invalid"));
        if (result.colEnd == 0.0 || std::abs(result.colEnd) > TAU_VALUE + ANGLE_TOLERANCE)
            throw PclError(corrupt("azimuth range is invalid"));

        if (findField(text, "StorageDistFact", FieldNonSpaceBrace, 64, true, value))
        {
            double factor = 0.0;
            if (!parseDouble(value, factor) || !finite(factor) || factor <= 0.0)
                throw PclError(corrupt("storage distance factor is invalid"));
            result.hasFactor = true;
            result.factor = factor;
        }
        return result;
    }

private:
    static double requireAngle(const std::string& text, const std::string& key, const char* label)
    {
        std::string value;
        if (!findField(text, key, FieldNumber, 64, true, value))
            throw PclError(corrupt(std::string(label) + " is missing"));
        double result = 0.0;
        if (!parseDouble(value, result) || !finite(result))
            throw PclError(corrupt(std::string(label) + " is not a finite number"));
        return result;
    }
};

std::vector<std::string> splitHeaderFields(const std::string& header)
{
    std::vector<std::string> fields;
    size_t i = 0;
    while (i < header.size())
    {
        while (i < header.size() && regexSpace((unsigned char)header[i])) ++i;
        if (i >= header.size()) break;
        size_t begin = i;
        while (i < header.size() && !regexSpace((unsigned char)header[i])) ++i;
        fields.push_back(header.substr(begin, i - begin));
    }
    return fields;
}

// Forward-only view of one distance/colour/grey plane. The source bytes are held in
// memory (gzip streams are inflated once with a bounded output size); this mirrors
// PclIO's streaming behaviour while keeping the implementation self-contained.
class Plane
{
public:
    static Plane* open(Ole2Storage& storage, const std::string& name, size_t cellBytes,
                       long long cells, uint64_t fileLength)
    {
        std::string path;
        if (storage.streamExists("Scans/1/" + name)) path = "Scans/1/" + name;
        else if (storage.streamExists(name)) path = name;
        else return NULL;

        if (storage.streamLength(path) > fileLength)
            throw PclError(corrupt("stream length exceeds the file size"));
        std::vector<unsigned char> source = storage.readStream(path);

        long long initialLimit = cells * (long long)cellBytes + HEADER_SLACK;
        long long deltaLimit = cells * 5 / 2 + HEADER_SLACK;
        long long inflateLimit = std::max(initialLimit, deltaLimit);
        bool gzip = source.size() >= 3 && source[0] == 0x1f && source[1] == 0x8b && source[2] == 0x08;
        std::vector<unsigned char> bytes;
        if (gzip)
        {
            std::string error;
            if (!inflateGzip(&source[0], source.size(), (size_t)inflateLimit, bytes, &error))
                throw PclError(corrupt(error.empty() ? "invalid gzip sample plane" : error));
        }
        else
        {
            bytes = source;
        }

        Plane* plane = new Plane(bytes, cellBytes, initialLimit);
        try
        {
            plane->skipHeader(name, cells);
            if ((long long)plane->_data.size() > plane->_limit)
                throw PclError(corrupt(gzip ? "decompressed stream is larger than the declared scan grid allows"
                                            : "stream is larger than the declared scan grid allows"));
        }
        catch (...)
        {
            delete plane;
            throw;
        }
        return plane;
    }

    bool isDelta() const { return _isDelta; }

    bool tryRead(long long index, unsigned char* cell)
    {
        long long gap = (index - _position) * (long long)_cellBytes;
        while (gap > 0)
        {
            size_t want = (size_t)std::min<long long>(gap, (long long)sizeof(_skip));
            size_t read = readBytes(_skip, want);
            if (read == 0) return false;
            gap -= (long long)read;
        }
        if (readBytes(cell, _cellBytes) < _cellBytes) return false;
        _position = index + 1;
        return true;
    }

    int readDelta(int previous, int maximum)
    {
        if (!_isDelta) throw PclError(corrupt("inconsistent sample plane formats"));
        int first = readByte();
        if (first < 0) throw PclError(truncated("a delta sample"));
        long long magnitude = first & 63;
        int current = first;
        for (int shift = 6; (current & 128) != 0; shift += 7)
        {
            if (shift > 27) throw PclError(corrupt("delta sample is too large"));
            current = readByte();
            if (current < 0) throw PclError(truncated("a delta sample"));
            magnitude |= (long long)(current & 127) << shift;
        }
        long long value = (long long)previous + ((first & 64) == 0 ? magnitude : -magnitude);
        if (value < 0 || value > maximum) throw PclError(corrupt("decoded sample is out of range"));
        return (int)value;
    }

    void requireEnd()
    {
        if (readByte() != '\n' || readByte() != '}' || readByte() != -1)
            throw PclError(corrupt("sample plane does not end after the declared grid"));
    }

private:
    std::vector<unsigned char> _data;
    size_t _positionInData, _cellBytes;
    long long _position, _limit;
    bool _isDelta;
    unsigned char _skip[8192];

    Plane(const std::vector<unsigned char>& data, size_t cellBytes, long long limit)
        : _data(data), _positionInData(0), _cellBytes(cellBytes), _position(0), _limit(limit), _isDelta(false)
    {
    }

    size_t readBytes(unsigned char* destination, size_t count)
    {
        if (_positionInData >= _data.size()) return 0;
        size_t available = _data.size() - _positionInData;
        size_t result = std::min(count, available);
        if (result) std::memcpy(destination, &_data[_positionInData], result);
        _positionInData += result;
        return result;
    }

    int readByte()
    {
        unsigned char value = 0;
        return readBytes(&value, 1) == 1 ? (int)value : -1;
    }

    void skipHeader(const std::string& name, long long cells)
    {
        size_t window = std::min(_data.size(), (size_t)HEADER_SEARCH_WINDOW);
        size_t brace = std::string::npos;
        for (size_t i = 0; i < window; ++i)
            if (_data[i] == '{') { brace = i; break; }
        size_t position = (brace == std::string::npos) ? 0 : brace + 1;

        if (brace != std::string::npos)
        {
            std::string header((const char*)&_data[0], brace);
            std::vector<std::string> fields = splitHeaderFields(header);
            if (!fields.empty() && (fields[0] == "DataMode" || fields[0] == "DistDataFormat" ||
                                    fields[0] == "ColorDataFormat"))
            {
                bool distance = name.compare(0, 4, "Dist") == 0;
                bool supported = distance
                    ? (fields.size() == 6 && fields[0] == "DataMode" && fields[1] == "26" &&
                       fields[2] == "DistDataFormat" && fields[3] == "1" && fields[4] == "Scan2DataBase")
                    : (fields.size() == 4 && fields[0] == "ColorDataFormat" && fields[1] == "1" &&
                       fields[2] == "Scan2DataBase");
                if (!supported) throw PclError(unsupported("unknown sample plane encoding"));
                unsigned long long count = 0;
                if (!parseDigitsUnsigned(fields.back(), count) || count != (unsigned long long)cells ||
                    position >= _data.size() || _data[position++] != (unsigned char)' ')
                    throw PclError(corrupt("sample plane header does not match the declared grid"));
                _isDelta = true;
                _limit = cells * 5 / 2 + HEADER_SLACK;
                _positionInData = position;
                return;
            }
        }
        while (position < _data.size() && regexSpace((unsigned char)_data[position])) ++position;
        _positionInData = position;
    }
};

bool validDistance(const unsigned char* cell)
{
    uint16_t millimetres = readU16(cell);
    if (millimetres == 0 || millimetres == 0xffff) return false;
    double range = millimetres * 0.001;
    return range >= MIN_RANGE && range <= MAX_RANGE;
}

std::string commaNumber(long long value)
{
    std::string text = std::to_string(value);
    std::string result;
    for (size_t i = 0; i < text.size(); ++i)
    {
        if (i && (text.size() - i) % 3 == 0) result.push_back(',');
        result.push_back(text[i]);
    }
    return result;
}

std::string fixed3(double value)
{
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::fixed << std::setprecision(3) << value;
    return out.str();
}

uint8_t unpackChannel(int packed)
{
    uint8_t channel = 0;
    for (int bit = 0; bit < 8; ++bit)
        channel |= (uint8_t)(((packed >> (bit * 3)) & 1) << bit);
    return channel;
}

struct DeltaSample
{
    long long index;
    double range;
    Color color;
    float intensity;
    bool hasColor, hasIntensity;
    DeltaSample() : index(0), range(0.0), intensity(0.0f), hasColor(false), hasIntensity(false) {}
};

// Iterator-equivalent delta decoder: emit() returns false when the caller wants to
// stop early, in which case the trailing-brace checks are skipped just like a
// prematurely disposed C# iterator.
template <class Emit>
void readDeltaSamples(Ole2Storage& storage, Plane& first, uint64_t fileLength, const Geometry& geometry,
                      int step, bool includeAttributes, Emit emit)
{
    if (geometry.cols % 2 != 0 || !geometry.hasFactor)
        throw PclError(corrupt("delta planes require an even column count and storage distance factor"));
    long long cells = (long long)geometry.rows * geometry.cols;
    long long halfCells = cells / 2;
    for (int half = 0; half < 2; ++half)
    {
        std::unique_ptr<Plane> second;
        if (half == 1) second.reset(Plane::open(storage, "Dist1", 2, cells, fileLength));
        Plane* distance = (half == 0) ? &first : second.get();
        if (!distance) throw PclError(corrupt("second distance plane not found"));

        std::unique_ptr<Plane> color, grey;
        if (includeAttributes)
        {
            color.reset(Plane::open(storage, "Color" + std::to_string(half), 3, cells, fileLength));
            grey.reset(Plane::open(storage, "Grey" + std::to_string(half), 1, cells, fileLength));
        }
        int storedDistance = 0, storedColor = 0, storedGrey = 0;
        for (long long i = 0; i < halfCells; ++i)
        {
            if (i % geometry.rows == 0) storedDistance = storedColor = storedGrey = 0;
            storedDistance = distance->readDelta(storedDistance, std::numeric_limits<int>::max());
            if (color.get()) storedColor = color->readDelta(storedColor, 0x1ffffff);
            if (grey.get()) storedGrey = grey->readDelta(storedGrey, 2047);

            long long index = (long long)half * halfCells + i;
            double range = (double)storedDistance / geometry.factor;
            if (index % step != 0 || range < MIN_RANGE || range > MAX_RANGE) continue;

            DeltaSample sample;
            sample.index = index;
            sample.range = range;
            if (color.get())
            {
                sample.color = Color(unpackChannel(storedColor), unpackChannel(storedColor >> 1),
                                     unpackChannel(storedColor >> 2));
                sample.hasColor = true;
            }
            if (grey.get())
            {
                sample.intensity = (float)((double)storedGrey / 2047.0);
                sample.hasIntensity = true;
            }
            if (!emit(sample)) return;
        }
        distance->requireEnd();
        if (color.get()) color->requireEnd();
        if (grey.get()) grey->requireEnd();
    }
}

int determineRecordSize(long long streamLength, long long cells, bool& determined)
{
    determined = false;
    if (cells <= 0 || streamLength <= 0 || streamLength % cells != 0) return DEFAULT_RECORD_SIZE;
    long long size = streamLength / cells;
    if (size < 4 || size > MAX_RECORD_SIZE) return DEFAULT_RECORD_SIZE;
    determined = true;
    return (int)size;
}

} // namespace

// Declared after the helpers so it can use Plane, Geometry and readDeltaSamples.
namespace
{
class FaroScan : public Scan
{
public:
    FaroScan(const Geometry& geometry, long long gridSize, long long pointCount, bool isOle2,
             const std::string& ole2Path, const std::string& streamPath, bool hasColors,
             bool hasIntensities, int recordSize, double intensityScale)
        : _geometry(geometry), _gridSize(gridSize), _isOle2(isOle2), _ole2Path(ole2Path),
          _streamPath(streamPath), _recordSize(recordSize), _intensityScale(intensityScale)
    {
        this->pointCount = pointCount;
        this->hasColors = hasColors;
        this->hasIntensities = hasIntensities;
    }

    virtual void readPoints(std::vector<Point>& result, const ReadOptions& options) const
    {
        if (_isOle2) readContainerPoints(result, options);
        else readFolderPoints(result, options);
    }

private:
    Geometry _geometry;
    long long _gridSize;
    bool _isOle2;
    std::string _ole2Path, _streamPath;
    int _recordSize;
    double _intensityScale;

    Vec3 project(long long index, double range) const
    {
        int row = (int)(index % _geometry.rows);
        int col = (int)((index / _geometry.rows) % _geometry.cols);
        double elevation = _geometry.rowStart + ((double)row / _geometry.rows) *
                           (_geometry.rowEnd - _geometry.rowStart);
        double azimuth = ((double)col / _geometry.cols) * _geometry.colEnd;
        double cosElevation = std::cos(elevation);
        return Vec3(range * cosElevation * std::sin(azimuth),
                    range * cosElevation * std::cos(azimuth), range * std::sin(elevation));
    }

    void readContainerPoints(std::vector<Point>& result, const ReadOptions& options) const
    {
        std::unique_ptr<Ole2Storage> storage(Ole2Storage::open(_ole2Path));
        uint64_t containerLength = fileLengthOf(_ole2Path);
        std::unique_ptr<Plane> distance(Plane::open(*storage, "Dist0", 2, _gridSize, containerLength));
        if (!distance.get()) throw PclError(corrupt("distance stream not found"));

        long long target = options.maxPoints >= 0 ? options.maxPoints : NO_MAX_POINTS;
        int step = std::max(1, (int)options.subsampleStep);
        long long produced = 0;
        if (distance->isDelta())
        {
            if (target <= 0) return;
            readDeltaSamples(*storage, *distance, containerLength, _geometry, step, true,
                             [&](const DeltaSample& sample) -> bool
            {
                Point point;
                point.position = project(sample.index, sample.range);
                if (options.applyTransform) point.position = transform.apply(point.position);
                if (sample.hasColor) { point.color = sample.color; point.hasColor = true; }
                if (sample.hasIntensity) { point.intensity = sample.intensity; point.hasIntensity = true; }
                point.index = (uint64_t)produced;
                result.push_back(point);
                ++produced;
                return produced < target;
            });
            return;
        }

        std::unique_ptr<Plane> color(Plane::open(*storage, "Color0", 3, _gridSize, containerLength));
        std::unique_ptr<Plane> grey(Plane::open(*storage, "Grey0", 1, _gridSize, containerLength));
        unsigned char distCell[2], colorCell[3], greyCell[1];
        for (long long index = 0; index < _gridSize && produced < target; index += step)
        {
            if (!distance->tryRead(index, distCell)) break;
            if (!validDistance(distCell)) continue;
            double range = readU16(distCell) * 0.001;
            Point point;
            point.position = project(index, range);
            if (color.get() && color->tryRead(index, colorCell))
            {
                point.color = Color(colorCell[0], colorCell[1], colorCell[2]);
                point.hasColor = true;
            }
            if (grey.get() && grey->tryRead(index, greyCell))
            {
                point.intensity = (float)greyCell[0] / 255.0f;
                point.hasIntensity = true;
            }
            if (options.applyTransform) point.position = transform.apply(point.position);
            point.index = (uint64_t)produced;
            result.push_back(point);
            ++produced;
        }
    }

    void readFolderPoints(std::vector<Point>& result, const ReadOptions& options) const
    {
        if (_streamPath.empty()) throw PclError(corrupt("scan data stream not found"));
        uint64_t length = fileLengthOf(_streamPath);
        std::vector<unsigned char> data = readAllBytes(_streamPath, byteLimit(length));
        long long target = options.maxPoints >= 0 ? options.maxPoints : NO_MAX_POINTS;
        int step = std::max(1, (int)options.subsampleStep);
        long long produced = 0, baseIndex = 0;
        size_t offset = 0;
        while (produced < target && baseIndex < _gridSize)
        {
            size_t available = data.size() > offset ? data.size() - offset : 0;
            long long records = (long long)(available / (size_t)_recordSize);
            long long take = std::min(records, (long long)FOLDER_CHUNK_RECORDS);
            if (take <= 0) break;
            for (long long i = 0; i < take && baseIndex + i < _gridSize; ++i)
            {
                long long index = baseIndex + i;
                if (index % step != 0) continue;
                size_t recordOffset = offset + (size_t)i * (size_t)_recordSize;
                if (!validDistance(&data[recordOffset])) continue;
                uint16_t rawIntensity = readU16(&data[recordOffset + 2]);
                double range = readU16(&data[recordOffset]) * 0.001;
                Point point;
                point.position = project(index, range);
                point.intensity = (float)((double)rawIntensity / _intensityScale);
                point.hasIntensity = true;
                if (options.applyTransform) point.position = transform.apply(point.position);
                point.index = (uint64_t)produced;
                result.push_back(point);
                ++produced;
                if (produced >= target) break;
            }
            baseIndex += take;
            offset += (size_t)take * (size_t)_recordSize;
        }
    }

    static uint64_t fileLengthOf(const std::string& path) { return pclio::fileLength(path); }
};

void addColorPanorama(Document& document, const Geometry& geometry, const std::string& path,
                      uint64_t fileSize)
{
    const uint64_t maxPanoramaCells = 64ull << 20;
    uint64_t cells = (uint64_t)geometry.rows * (uint64_t)geometry.cols;
    if (!fileSize || cells > maxPanoramaCells) return;
    std::unique_ptr<Ole2Storage> storage(Ole2Storage::open(path));
    if (!storage->streamExists("Scans/1/Color0") && !storage->streamExists("Color0")) return;
    std::unique_ptr<Plane> color(Plane::open(*storage, "Color0", 3, (long long)cells, fileSize));
    if (!color.get()) return;

    int width = std::min(geometry.cols, 4096);
    int height = std::min(geometry.rows, 2048);
    if ((uint64_t)width * (uint64_t)height > maxPanoramaCells) return;
    Panorama panorama;
    panorama.id = geometry.hasSerial ? geometry.serial : "faro-panorama";
    panorama.name = stemName(path);
    panorama.projection = "equirectangular";
    panorama.imageType = "rgb8";
    panorama.width = width;
    panorama.height = height;
    panorama.imageData.assign((size_t)width * (size_t)height * 4, 0);
    unsigned char cell[3] = { 0, 0, 0 };
    for (uint64_t index = 0; index < cells; ++index)
    {
        if (!color->tryRead((long long)index, cell)) break;
        int row = (int)(index % (uint64_t)geometry.rows);
        int col = (int)(index / (uint64_t)geometry.rows);
        int outX = (int)((uint64_t)col * (uint64_t)width / (uint64_t)geometry.cols);
        int outY = (int)((uint64_t)row * (uint64_t)height / (uint64_t)geometry.rows);
        size_t offset = ((size_t)outY * (size_t)width + (size_t)outX) * 4;
        panorama.imageData[offset] = cell[0];
        panorama.imageData[offset + 1] = cell[1];
        panorama.imageData[offset + 2] = cell[2];
        panorama.imageData[offset + 3] = 255;
    }
    document.panoramas.push_back(panorama);
}

void fillDocument(Document& document, const Geometry& geometry, const std::string& path,
                  uint64_t fileSize, long long pointCount, bool hasColors, bool hasIntensities,
                  bool isOle2, int recordSize, bool layoutKnown, double intensityScale,
                  const std::string& streamPath)
{
    std::string model = geometry.hasModel ? geometry.model : "unknown";
    std::string serial = geometry.hasSerial ? geometry.serial : "unknown";
    long long cells = (long long)geometry.rows * geometry.cols;
    document.kind = FileKind::FaroFls;
    document.filePath = path;
    document.fileSize = fileSize;
    document.metadata["ScannerModel"] = model;
    document.metadata["ScannerSerial"] = serial;
    document.metadata["Resolution"] = std::to_string(geometry.cols) + " x " + std::to_string(geometry.rows) +
                                      " (" + commaNumber(cells) + " pts)";
    document.metadata["AngularRangeVertical"] = fixed3(geometry.rowStart) + " .. " +
                                                fixed3(geometry.rowEnd) + " rad";
    document.metadata["AngularRangeHorizontal"] = "0.000 .. " + fixed3(geometry.colEnd) + " rad";
    if (!geometry.hasModel) document.addWarning("Scanner model is not stored in the file.");
    if (!geometry.hasSerial) document.addWarning("Scanner serial number is not stored in the file.");
    if (!isOle2 && recordSize > 0)
    {
        if (layoutKnown)
        {
            std::ostringstream out;
            out << recordSize;
            document.metadata["RecordSize"] = out.str();
            document.addWarning("The record layout of the folder scan was derived from the size of its data "
                                "stream: " + out.str() + " bytes per sample.");
        }
        else document.addWarning("Folder scan samples are read with an assumed record layout and intensity scale.");
    }

    if (isOle2)
    {
        try { addColorPanorama(document, geometry, path, fileSize); }
        catch (const std::exception& e)
        {
            document.addWarning(std::string("Colour panorama was not read: ") + e.what());
        }
    }

    ScanPtr scan(new FaroScan(geometry, cells, pointCount, isOle2, isOle2 ? path : std::string(),
                              streamPath, hasColors, hasIntensities, recordSize, intensityScale));
    scan->id = serial;
    scan->name = stemName(path);
    scan->hasColors = hasColors;
    scan->hasIntensities = hasIntensities;
    document.scans.push_back(scan);
}

long long countContainerReturns(const std::string& path, const Geometry& geometry, long long cells)
{
    std::unique_ptr<Ole2Storage> storage(Ole2Storage::open(path));
    uint64_t length = fileLength(path);
    std::unique_ptr<Plane> distance(Plane::open(*storage, "Dist0", 2, cells, length));
    if (!distance.get()) throw PclError(corrupt("distance stream not found"));
    if (distance->isDelta())
    {
        long long count = 0;
        readDeltaSamples(*storage, *distance, length, geometry, 1, false,
                         [&](const DeltaSample&) -> bool { ++count; return true; });
        return count;
    }
    long long count = 0;
    unsigned char cell[2];
    for (long long index = 0; index < cells; ++index)
    {
        if (!distance->tryRead(index, cell)) break;
        if (validDistance(cell)) ++count;
    }
    return count;
}

void inspectFolderStream(const std::string& path, long long gridSize, int recordSize,
                         long long& count, double& intensityScale)
{
    if (path.empty()) throw PclError(corrupt("scan data stream not found"));
    uint64_t length = fileLength(path);
    std::vector<unsigned char> data = readAllBytes(path, byteLimit(length));
    size_t offset = 0;
    long long baseIndex = 0;
    uint16_t maxIntensity = 0;
    count = 0;
    while (baseIndex < gridSize)
    {
        size_t available = data.size() > offset ? data.size() - offset : 0;
        long long records = (long long)(available / (size_t)recordSize);
        long long take = std::min(records, (long long)FOLDER_CHUNK_RECORDS);
        if (take <= 0) break;
        for (long long i = 0; i < take && baseIndex + i < gridSize; ++i)
        {
            size_t recordOffset = offset + (size_t)i * (size_t)recordSize;
            uint16_t rawIntensity = readU16(&data[recordOffset + 2]);
            if (rawIntensity > maxIntensity) maxIntensity = rawIntensity;
            if (validDistance(&data[recordOffset])) ++count;
        }
        baseIndex += take;
        offset += (size_t)take * (size_t)recordSize;
    }
    intensityScale = maxIntensity > MAX_TWELVE_BIT_INTENSITY ? SIXTEEN_BIT_SCALE : TWELVE_BIT_SCALE;
}

Document openContainerFaro(const std::string& path)
{
    uint64_t fileSize = fileLength(path);
    std::unique_ptr<Ole2Storage> storage(Ole2Storage::open(path));
    std::string parameters = firstExisting(*storage, { "Main", "Params", "Scans/1/Params" });
    if (parameters.empty()) throw PclError(corrupt("scan parameter stream not found"));
    if (storage->streamLength(parameters) > MAX_METADATA_BYTES)
        throw PclError(corrupt("scan parameter stream is too large"));
    std::vector<unsigned char> rawParameters = storage->readStream(parameters);
    std::string text(rawParameters.empty() ? "" : (const char*)&rawParameters[0], rawParameters.size());
    Geometry geometry = Geometry::parse(text);
    long long cells = (long long)geometry.rows * geometry.cols;

    std::string distancePath = firstExisting(*storage, { "Scans/1/Dist0", "Dist0" });
    if (!distancePath.empty())
    {
        uint64_t streamLength = storage->streamLength(distancePath);
        long long minimumPlaneBytes = geometry.hasFactor ? cells / 2 : cells * 2;
        if (streamLength > fileSize ||
            (minimumPlaneBytes - HEADER_SLACK) / MAX_DEFLATE_RATIO > (long long)streamLength)
            throw PclError(corrupt("distance stream is too small for the declared scan grid"));
    }
    bool hasColors = !firstExisting(*storage, { "Scans/1/Color0", "Color0" }).empty() ||
                     (geometry.hasFactor && !firstExisting(*storage, { "Scans/1/Color1", "Color1" }).empty());
    bool hasIntensities = !firstExisting(*storage, { "Scans/1/Grey0", "Grey0" }).empty() ||
                          (geometry.hasFactor && !firstExisting(*storage, { "Scans/1/Grey1", "Grey1" }).empty());

    long long pointCount = countContainerReturns(path, geometry, cells);
    Document document;
    fillDocument(document, geometry, path, fileSize, pointCount, hasColors, hasIntensities,
                 true, DEFAULT_RECORD_SIZE, false, TWELVE_BIT_SCALE, std::string());
    return document;
}

Document openFolderFaro(const std::string& path)
{
    std::string root = directoryExists(path) ? path : directoryOf(path);
    std::string parameters = findFolderFile(root, "Params");
    if (parameters.empty()) throw PclError(corrupt("scan parameter file not found"));
    uint64_t parameterLength = fileLength(parameters);
    if (parameterLength > MAX_METADATA_BYTES) throw PclError(corrupt("scan parameter file is too large"));
    std::string text = readTextFile(parameters, (size_t)MAX_METADATA_BYTES);
    Geometry geometry = Geometry::parse(text);
    long long cells = (long long)geometry.rows * geometry.cols;

    std::string streamPath = findFolderFile(root, "ScanDataStream0");
    uint64_t streamLength = streamPath.empty() ? 0 : fileLength(streamPath);
    bool layoutKnown = false;
    int recordSize = determineRecordSize((long long)streamLength, cells, layoutKnown);

    long long pointCount = 0;
    double intensityScale = TWELVE_BIT_SCALE;
    if (!streamPath.empty()) inspectFolderStream(streamPath, cells, recordSize, pointCount, intensityScale);

    Document document;
    fillDocument(document, geometry, path, streamLength, pointCount, false, true,
                 false, recordSize, layoutKnown, intensityScale, streamPath);
    return document;
}
} // namespace

Document openFaro(const std::string& path, const ReadOptions& options)
{
    (void)options;
    if (fileExists(path) && (endsWithIgnoreCase(path, ".fls") || hasOle2Magic(path)))
        return openContainerFaro(path);
    return openFolderFaro(path);
}
}
