#include <readerwriter/Ctl1BuildingFilter.h>
#include <osg/Math>
#include <vector>

namespace osgVerse
{
    namespace
    {
        struct SkipCircle { float x, y, radius, maxHeight, maxArea; };
        std::vector<SkipCircle>& skipCircles()
        {
            static std::vector<SkipCircle> s_circles;
            return s_circles;
        }
    }

    void Ctl1BuildingFilter::addSkip(float x, float y, float radius, float maxHeight, float maxArea)
    {
        SkipCircle c; c.x = x; c.y = y; c.radius = radius;
        c.maxHeight = maxHeight; c.maxArea = maxArea;
        skipCircles().push_back(c);
    }

    void Ctl1BuildingFilter::clear()
    {
        skipCircles().clear();
    }

    bool Ctl1BuildingFilter::shouldSkip(float x, float y, float height, float area)
    {
        const std::vector<SkipCircle>& circles = skipCircles();
        for (size_t i = 0; i < circles.size(); ++i)
        {
            const SkipCircle& c = circles[i];
            if (height > c.maxHeight || area > c.maxArea) continue;
            float dx = x - c.x, dy = y - c.y;
            if (dx * dx + dy * dy <= c.radius * c.radius) return true;
        }
        return false;
    }

    // ---------------------------------------------------------------- collector
    namespace
    {
        struct Region { float x0, y0, x1, y1; };

        struct CollectorData
        {
            std::vector<Region> regions;
            std::vector<Ctl1BuildingInfo> buildings;
            std::vector<unsigned long long> keys;
            unsigned int revision;
            CollectorData() : revision(0) {}
        };

        CollectorData& collectorData()
        {
            static CollectorData s_data;
            return s_data;
        }

        // 2 m quantisation: a re-read tile adds the same record once
        unsigned long long buildingKey(const Ctl1BuildingInfo& b)
        {
            osg::Vec2 c(0.0f, 0.0f);
            for (size_t i = 0; i < b.ring.size(); ++i) c += b.ring[i];
            if (!b.ring.empty()) c /= (float)b.ring.size();
            long long ix = (long long)osg::round(c.x() * 0.5f);
            long long iy = (long long)osg::round(c.y() * 0.5f);
            long long ih = (long long)osg::round(b.height * 0.5f);
            return ((unsigned long long)(ix + 1000000) << 42) |
                   ((unsigned long long)(iy + 1000000) << 21) |
                   (unsigned long long)(ih + 1000000);
        }
    }

    void Ctl1BuildingCollector::addRegion(float x0, float y0, float x1, float y1)
    {
        Region r; r.x0 = x0; r.y0 = y0; r.x1 = x1; r.y1 = y1;
        collectorData().regions.push_back(r);
    }

    void Ctl1BuildingCollector::clear()
    {
        CollectorData& d = collectorData();
        d.regions.clear(); d.buildings.clear(); d.keys.clear(); ++d.revision;
    }

    void Ctl1BuildingCollector::collect(const std::vector<osg::Vec2>& ring, float baseY,
                                        float height, unsigned char style, float colorVar)
    {
        if (ring.size() < 3) return;
        CollectorData& d = collectorData();
        if (d.regions.empty()) return;

        osg::Vec2 c(0.0f, 0.0f);
        float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
        for (size_t i = 0; i < ring.size(); ++i)
        {
            c += ring[i];
            x0 = osg::minimum(x0, ring[i].x()); x1 = osg::maximum(x1, ring[i].x());
            y0 = osg::minimum(y0, ring[i].y()); y1 = osg::maximum(y1, ring[i].y());
        }
        c /= (float)ring.size();

        bool inside = false;
        for (size_t i = 0; i < d.regions.size() && !inside; ++i)
        {
            const Region& r = d.regions[i];
            inside = (c.x() >= r.x0 && c.x() <= r.x1 && c.y() >= r.y0 && c.y() <= r.y1);
        }
        if (!inside) return;

        Ctl1BuildingInfo info;
        info.ring = ring; info.baseY = baseY; info.height = height;
        info.style = style; info.colorVar = colorVar;
        unsigned long long key = buildingKey(info);
        for (size_t i = 0; i < d.keys.size(); ++i)
            if (d.keys[i] == key) return;   // already known

        d.keys.push_back(key);
        d.buildings.push_back(info);
        ++d.revision;
    }

    const std::vector<Ctl1BuildingInfo>& Ctl1BuildingCollector::getBuildings()
    { return collectorData().buildings; }

    unsigned int Ctl1BuildingCollector::getRevision()
    { return collectorData().revision; }
}
