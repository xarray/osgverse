#include "PclTypes.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>

namespace pclio
{
long long Document::totalPointCount() const
{
    long long total = 0;
    for (size_t i = 0; i < scans.size(); ++i)
    {
        long long count = scans[i]->pointCount;
        if (count <= 0) continue;
        if (total > std::numeric_limits<long long>::max() - count)
            return std::numeric_limits<long long>::max();
        total += count;
    }
    return total;
}

Bounds Document::overallBounds() const
{
    Bounds result;
    for (size_t i = 0; i < scans.size(); ++i) result.merge(scans[i]->bounds);
    return result;
}

void Document::readAllPoints(std::vector<Point>& result, const ReadOptions& options) const
{
    const bool filtered = options.hasBounds || options.hasClassification;
    ReadOptions local(options);
    if (filtered) local.maxPoints = -1;
    long long outCount = (long long)result.size();
    for (size_t i = 0; i < scans.size(); ++i)
    {
        if (local.maxPoints >= 0)
        {
            long long remaining = local.maxPoints - outCount;
            if (remaining <= 0) break;
            local.maxPoints = remaining;
        }
        size_t before = result.size();
        scans[i]->readPoints(result, local);
        if (!filtered)
        {
            outCount = (long long)result.size();
            continue;
        }
        size_t write = before;
        for (size_t j = before; j < result.size(); ++j)
        {
            Point point = result[j];
            if (options.hasBounds && !options.boundsFilter.contains(point.position)) continue;
            if (options.hasClassification &&
                (!point.hasClassification || point.classification != options.classificationFilter)) continue;
            point.index = (uint64_t)outCount;
            result[write++] = point;
            ++outCount;
            if (options.maxPoints >= 0 && outCount >= options.maxPoints) break;
        }
        result.resize(write);
        if (options.maxPoints >= 0 && outCount >= options.maxPoints) break;
    }
}

void Document::addWarning(const std::string& text)
{
    if (std::find(warnings.begin(), warnings.end(), text) == warnings.end())
        warnings.push_back(text);
}

bool fileExists(const std::string& path)
{
    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
    return in.good();
}

uint64_t fileLength(const std::string& path)
{
    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary | std::ios::ate);
    if (!in) return 0;
    std::streamoff size = in.tellg();
    return size > 0 ? (uint64_t)size : 0;
}

std::string lowerCase(const std::string& value)
{
    std::string result(value);
    for (size_t i = 0; i < result.size(); ++i)
        result[i] = (char)std::tolower((unsigned char)result[i]);
    return result;
}

std::string trim(const std::string& value)
{
    size_t begin = 0, end = value.size();
    while (begin < end && std::isspace((unsigned char)value[begin])) ++begin;
    while (end > begin && std::isspace((unsigned char)value[end - 1])) --end;
    return value.substr(begin, end - begin);
}

bool startsWith(const std::string& value, const std::string& prefix)
{
    return value.size() >= prefix.size() && value.compare(0, prefix.size(), prefix) == 0;
}

bool endsWithIgnoreCase(const std::string& value, const std::string& suffix)
{
    if (value.size() < suffix.size()) return false;
    return lowerCase(value.substr(value.size() - suffix.size())) == lowerCase(suffix);
}

std::string stemName(const std::string& path)
{
    size_t slash = path.find_last_of("/\\");
    std::string name = (slash == std::string::npos) ? path : path.substr(slash + 1);
    size_t dot = name.find_last_of('.');
    if (dot != std::string::npos && dot > 0) name = name.substr(0, dot);
    return name;
}

std::string asciiZ(const char* data, size_t maxLength)
{
    std::string result;
    for (size_t i = 0; i < maxLength && data[i] != '\0'; ++i) result.push_back(data[i]);
    return trim(result);
}

uint8_t clampByte(double value)
{
    if (!finite(value) || value <= 0.0) return 0;
    if (value >= 255.0) return 255;
    long long rounded = (long long)roundToEven(value);
    if (rounded < 0) return 0;
    if (rounded > 255) return 255;
    return (uint8_t)rounded;
}

double roundToEven(double value) { return std::nearbyint(value); }

bool parseDouble(const std::string& text, double& value)
{
    if (text.empty()) return false;
    char* end = NULL;
    errno = 0;
    value = std::strtod(text.c_str(), &end);
    if (end != text.c_str() + text.size() || errno == ERANGE) return false;
    return true;
}

bool parseFloat(const std::string& text, float& value)
{
    double temp = 0.0;
    if (!parseDouble(text, temp)) return false;
    value = (float)temp;
    return true;
}

bool parseInteger(const std::string& text, long long& value)
{
    if (text.empty()) return false;
    char* end = NULL;
    errno = 0;
    value = std::strtoll(text.c_str(), &end, 10);
    if (end != text.c_str() + text.size() || errno == ERANGE) return false;
    return true;
}

bool parseUnsigned(const std::string& text, unsigned long long& value)
{
    if (text.empty() || text[0] == '-') return false;
    char* end = NULL;
    errno = 0;
    value = std::strtoull(text.c_str(), &end, 10);
    if (end != text.c_str() + text.size() || errno == ERANGE) return false;
    return true;
}

bool readAsciiLine(std::istream& in, std::string& line, size_t maxLength)
{
    line.clear();
    int ch = in.get();
    if (ch == std::char_traits<char>::eof()) return false;
    while (ch != std::char_traits<char>::eof() && ch != '\n')
    {
        if (line.size() >= maxLength) throw PclError("line exceeds the supported length");
        if (ch != '\r') line.push_back((char)ch);
        ch = in.get();
    }
    return true;
}

std::vector<std::string> splitWhitespace(const std::string& line)
{
    std::vector<std::string> result;
    size_t i = 0;
    while (i < line.size())
    {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
        if (i >= line.size()) break;
        size_t begin = i;
        while (i < line.size() && line[i] != ' ' && line[i] != '\t') ++i;
        result.push_back(line.substr(begin, i - begin));
    }
    return result;
}

std::vector<std::string> splitDelimited(const std::string& line, char delimiter)
{
    if (delimiter == ' ' || delimiter == '\t') return splitWhitespace(line);
    std::vector<std::string> result;
    size_t begin = 0;
    for (size_t i = 0; i <= line.size(); ++i)
    {
        if (i == line.size() || line[i] == delimiter)
        {
            result.push_back(trim(line.substr(begin, i - begin)));
            begin = i + 1;
        }
    }
    return result;
}

std::string detectDelimiter(const std::string& line)
{
    size_t commas = std::count(line.begin(), line.end(), ',');
    size_t semicolons = std::count(line.begin(), line.end(), ';');
    size_t tabs = std::count(line.begin(), line.end(), '\t');
    if (commas >= 2 && commas >= semicolons && commas >= tabs) return ",";
    if (semicolons >= 2 && semicolons >= commas && semicolons >= tabs) return ";";
    if (tabs >= 2 && tabs >= commas && tabs >= semicolons) return "\t";
    if (commas == 1 && semicolons == 0 && tabs == 0) return ",";
    if (semicolons == 1 && commas == 0 && tabs == 0) return ";";
    if (tabs == 1 && commas == 0 && semicolons == 0) return "\t";
    return " ";
}

uint16_t readU16(const unsigned char* p, bool littleEndian)
{
    if (littleEndian) return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

uint32_t readU32(const unsigned char* p, bool littleEndian)
{
    if (littleEndian)
        return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

uint64_t readU64(const unsigned char* p, bool littleEndian)
{
    if (littleEndian)
        return (uint64_t)readU32(p, true) | ((uint64_t)readU32(p + 4, true) << 32);
    return ((uint64_t)readU32(p, false) << 32) | (uint64_t)readU32(p + 4, false);
}

int32_t readI32(const unsigned char* p, bool littleEndian)
{
    return (int32_t)readU32(p, littleEndian);
}

float readF32(const unsigned char* p, bool littleEndian)
{
    uint32_t bits = readU32(p, littleEndian);
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(float));
    return value;
}

double readF64(const unsigned char* p, bool littleEndian)
{
    uint64_t bits = readU64(p, littleEndian);
    double value = 0.0;
    std::memcpy(&value, &bits, sizeof(double));
    return value;
}
}
