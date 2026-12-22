#ifndef OSGVERSE_CTL1_LAMPS_H
#define OSGVERSE_CTL1_LAMPS_H

#include <osg/Referenced>
#include <osg/Vec3>
#include <osg/ref_ptr>
#include <map>
#include <mutex>
#include <vector>

namespace osgVerse
{
    // One compiled street lamp (furniture kind 2 = cobra head, 3 = Bishop's crook)
    // from a CTL1 tile. The static pole/arm geometry stays in the tile; the
    // application adds the warm night glow sprite at the luminaire.
    struct Ctl1LampRecord
    {
        osg::Vec3 pos;      // world base position (x east, y north, z base height)
        float rot;
        unsigned char kind; // 2 = LAMP_COBRA, 3 = LAMP_CROOK
        Ctl1LampRecord() : pos(0.0f, 0.0f, 0.0f), rot(0.0f), kind(2) {}
    };

    class Ctl1LampManager : public osg::Referenced
    {
    public:
        static Ctl1LampManager* instance()
        {
            static osg::ref_ptr<Ctl1LampManager> s_instance = new Ctl1LampManager;
            return s_instance.get();
        }

        void addSegment(unsigned int tileId, const std::vector<Ctl1LampRecord>& records)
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

        void getAll(std::vector<Ctl1LampRecord>& out) const
        {
            std::lock_guard<std::mutex> lock(_mutex);
            out.clear();
            for (std::map<unsigned int, std::vector<Ctl1LampRecord> >::const_iterator it =
                     _byTile.begin(); it != _byTile.end(); ++it)
                out.insert(out.end(), it->second.begin(), it->second.end());
        }

    protected:
        Ctl1LampManager() : _revision(0) {}
        virtual ~Ctl1LampManager() {}

        mutable std::mutex _mutex;
        std::map<unsigned int, std::vector<Ctl1LampRecord> > _byTile;
        unsigned int _revision;
    };
}

#endif
