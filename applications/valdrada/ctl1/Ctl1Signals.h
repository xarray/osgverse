#ifndef OSGVERSE_CTL1_SIGNALS_H
#define OSGVERSE_CTL1_SIGNALS_H

#include <osg/Referenced>
#include <osg/Vec3>
#include <osg/ref_ptr>
#include <map>
#include <mutex>
#include <vector>

namespace osgVerse
{
    // One compiled signal mast / pedestrian signal from a CTL1 tile's furniture
    // section (kind 5 = SIGNAL_MAST, kind 6 = SIGNAL_PED). The tile draws the
    // pole, arm and dark housing only; the application draws the animated lens
    // faces from these records.
    struct Ctl1SignalRecord
    {
        osg::Vec3 pos;      // world base position of the mast (x east, y north, z base height)
        float rot;          // world CCW rotation of the furniture instance (radians)
        unsigned char kind; // 5 = vehicle signal, 6 = pedestrian signal
        unsigned char p0;   // compiled style byte (crossed street width for masts)
        Ctl1SignalRecord() : pos(0.0f, 0.0f, 0.0f), rot(0.0f), kind(5), p0(0) {}
    };

    // Accumulates signal records per tile so paging can add and expire them with
    // the tile that owns them (same lifecycle as Ctl1RoadGraphManager segments).
    class Ctl1SignalManager : public osg::Referenced
    {
    public:
        static Ctl1SignalManager* instance()
        {
            static osg::ref_ptr<Ctl1SignalManager> s_instance = new Ctl1SignalManager;
            return s_instance.get();
        }

        void addSegment(unsigned int tileId, const std::vector<Ctl1SignalRecord>& records)
        {
            std::lock_guard<std::mutex> lock(_mutex);
            if (records.empty()) _byTile.erase(tileId);
            else _byTile[tileId] = records;
            ++_revision;
        }

        void removeSegment(unsigned int tileId)
        {
            std::lock_guard<std::mutex> lock(_mutex);
            if (_byTile.erase(tileId) > 0) ++_revision;
        }

        void clear()
        { std::lock_guard<std::mutex> lock(_mutex); _byTile.clear(); ++_revision; }

        unsigned int getRevision() const
        { std::lock_guard<std::mutex> lock(_mutex); return _revision; }

        void getAll(std::vector<Ctl1SignalRecord>& out) const
        {
            std::lock_guard<std::mutex> lock(_mutex);
            out.clear();
            for (std::map<unsigned int, std::vector<Ctl1SignalRecord> >::const_iterator it =
                     _byTile.begin(); it != _byTile.end(); ++it)
                out.insert(out.end(), it->second.begin(), it->second.end());
        }

        size_t getCount() const
        {
            std::lock_guard<std::mutex> lock(_mutex);
            size_t n = 0;
            for (std::map<unsigned int, std::vector<Ctl1SignalRecord> >::const_iterator it =
                     _byTile.begin(); it != _byTile.end(); ++it)
                n += it->second.size();
            return n;
        }

        std::map<unsigned int, std::vector<Ctl1SignalRecord> > getTileMap() const
        { std::lock_guard<std::mutex> lock(_mutex); return _byTile; }

    protected:
        Ctl1SignalManager() : _revision(0) {}
        virtual ~Ctl1SignalManager() {}

        mutable std::mutex _mutex;
        std::map<unsigned int, std::vector<Ctl1SignalRecord> > _byTile;
        unsigned int _revision;
    };
}

#endif
