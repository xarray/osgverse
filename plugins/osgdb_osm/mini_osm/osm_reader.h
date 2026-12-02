#pragma once

#include "osm_types.h"

#include <memory>
#include <string>

namespace osgVerse
{
namespace MiniOSM
{
    // Self-contained OSM reader: .osm XML and .osm.pbf, no libosmium.
    // Handlers receive views into parser-owned scratch buffers; consume them in the
    // callback and copy anything that must be kept.
    class Reader
    {
    public:
        Reader();
        ~Reader();

        bool readFile(const std::string& path, Handler& handler,
                      const Options& options, std::string& error);
        bool readBuffer(const void* data, size_t size, Handler& handler,
                        const Options& options, std::string& error);

        // Coordinates of a node seen by the parser.  Valid when Options::indexNodes
        // is true; ways are normally emitted after their nodes in OSM files.
        bool nodeLocation(int64_t id, Location& location) const;
        void reserveNodes(size_t count);
        void clear();

        const Stats& stats() const;

    private:
        struct Impl;
        std::unique_ptr<Impl> _impl;
    };
}
}
