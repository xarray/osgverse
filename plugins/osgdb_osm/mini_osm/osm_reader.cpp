#include "osm_reader.h"
#include "osm_reader_impl.h"

#include <chrono>
#include <cctype>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace osgVerse
{
namespace MiniOSM
{
namespace
{
    static bool hasSuffix(const std::string& text, const char* suffix)
    {
        size_t length = std::strlen(suffix);
        if (text.size() < length) return false;
        for (size_t i = 0; i < length; ++i)
        {
            char a = text[text.size() - length + i];
            char b = suffix[i];
            if (std::tolower(static_cast<unsigned char>(a)) != std::tolower(static_cast<unsigned char>(b)))
                return false;
        }
        return true;
    }

    static bool looksLikeXml(const char* data, size_t size)
    {
        size_t i = 0;
        if (size >= 3 && static_cast<unsigned char>(data[0]) == 0xef &&
            static_cast<unsigned char>(data[1]) == 0xbb && static_cast<unsigned char>(data[2]) == 0xbf)
            i = 3;
        while (i < size && std::isspace(static_cast<unsigned char>(data[i]))) ++i;
        return i < size && data[i] == '<';
    }

    static bool readAll(const std::string& path, std::vector<char>& data, std::string& error)
    {
        std::ifstream stream(path.c_str(), std::ios::binary);
        if (!stream)
        {
            error = "cannot open OSM file: " + path;
            return false;
        }

        stream.seekg(0, std::ios::end);
        std::streamoff length = stream.tellg();
        if (length < 0)
        {
            error = "cannot determine the size of: " + path;
            return false;
        }
        stream.seekg(0, std::ios::beg);
        data.resize(static_cast<size_t>(length));
        if (length > 0)
            stream.read(data.data(), static_cast<std::streamsize>(length));
        if (!stream && !stream.eof())
        {
            error = "failed to read OSM file: " + path;
            return false;
        }
        return true;
    }

    static double elapsedSeconds(const std::chrono::steady_clock::time_point& start)
    {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    }
}

struct Reader::Impl
{
    NodeIndex index;
    Stats stats;
};

Reader::Reader() : _impl(new Impl) {}
Reader::~Reader() {}

void Reader::clear()
{
    _impl->index.clear();
    _impl->stats = Stats();
}

const Stats& Reader::stats() const
{
    return _impl->stats;
}

bool Reader::nodeLocation(int64_t id, Location& location) const
{
    return _impl->index.get(id, location);
}

void Reader::reserveNodes(size_t count)
{
    _impl->index.reserve(count);
}

bool Reader::readFile(const std::string& path, Handler& handler,
                      const Options& options, std::string& error)
{
    clear();
    error.clear();

    // Avoid an extra open/probe pass for the usual extensions.
    bool isPbf = hasSuffix(path, ".pbf");
    bool isXml = !isPbf && hasSuffix(path, ".osm");

    if (!isPbf && !isXml)
    {
        std::ifstream probe(path.c_str(), std::ios::binary);
        if (!probe)
        {
            error = "cannot open OSM file: " + path;
            return false;
        }

        char magic[64];
        probe.read(magic, sizeof(magic));
        std::streamsize magicSize = probe.gcount();
        probe.close();

        isXml = looksLikeXml(magic, static_cast<size_t>(magicSize));
        isPbf = !isXml;
        if (magicSize >= 2 && static_cast<unsigned char>(magic[0]) == 0x1f &&
            static_cast<unsigned char>(magic[1]) == 0x8b)
        {
            error = "gzip-compressed OSM files are not supported; decompress to .osm first";
            return false;
        }
        if (magicSize >= 3 && magic[0] == 'B' && magic[1] == 'Z' && magic[2] == 'h')
        {
            error = "bzip2-compressed OSM files are not supported; decompress to .osm first";
            return false;
        }
    }

    if (isXml)
    {
        std::vector<char> data;
        if (!readAll(path, data, error)) return false;

        std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
        ParseContext context(handler, options, _impl->stats, _impl->index);
        bool ok = parseXml(data.data(), data.size(), context, error);
        _impl->stats.seconds = elapsedSeconds(start);
        return ok;
    }

    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    ParseContext context(handler, options, _impl->stats, _impl->index);
    bool ok = parsePbfFile(path, context, error);
    _impl->stats.seconds = elapsedSeconds(start);
    return ok;
}

bool Reader::readBuffer(const void* data, size_t size, Handler& handler,
                        const Options& options, std::string& error)
{
    clear();
    error.clear();
    if (!data || size == 0)
    {
        error = "empty input";
        return false;
    }

    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    ParseContext context(handler, options, _impl->stats, _impl->index);
    bool ok = false;
    if (looksLikeXml(static_cast<const char*>(data), size))
        ok = parseXml(static_cast<const char*>(data), size, context, error);
    else
        ok = parsePbf(data, size, context, error);
    _impl->stats.seconds = elapsedSeconds(start);
    return ok;
}
}
}
