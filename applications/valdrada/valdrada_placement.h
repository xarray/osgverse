#ifndef VALDRADA_PLACEMENT_H
#define VALDRADA_PLACEMENT_H

// Exclusion polygons for the hand-built layers: a block that re-levels or cuts
// the ground (Bethesda Terrace digs a 5.8 m pit) must also keep the pieces other
// layers place by data out of it - the park's trees are planted from the client's
// 16k tree list with no idea that the lawn has been opened up underneath.

#include <osg/Vec2>
#include <algorithm>
#include <vector>

namespace valdrada
{
    struct Exclusion
    {
        std::vector<osg::Vec2> polygon;   // world (x east, y north), closed
        float x0, y0, x1, y1;
    };

    inline std::vector<Exclusion>& exclusions()
    {
        static std::vector<Exclusion> s_list;
        return s_list;
    }

    inline void addExclusion(const std::vector<osg::Vec2>& polygon)
    {
        if (polygon.size() < 3) return;
        Exclusion e;
        e.polygon = polygon;
        e.x0 = e.y0 = 1e30f; e.x1 = e.y1 = -1e30f;
        for (size_t i = 0; i < polygon.size(); ++i)
        {
            e.x0 = std::min(e.x0, polygon[i].x()); e.x1 = std::max(e.x1, polygon[i].x());
            e.y0 = std::min(e.y0, polygon[i].y()); e.y1 = std::max(e.y1, polygon[i].y());
        }
        exclusions().push_back(e);
    }

    inline void clearExclusions()
    { exclusions().clear(); }

    // Inside a convex polygon (wound either way).
    inline bool excluded(const osg::Vec2& p)
    {
        const std::vector<Exclusion>& list = exclusions();
        for (size_t i = 0; i < list.size(); ++i)
        {
            const Exclusion& e = list[i];
            if (p.x() < e.x0 || p.x() > e.x1 || p.y() < e.y0 || p.y() > e.y1) continue;
            bool inside = true;
            float sign = 0.0f;
            for (size_t k = 0; k < e.polygon.size() && inside; ++k)
            {
                const osg::Vec2& a = e.polygon[k];
                const osg::Vec2& b = e.polygon[(k + 1) % e.polygon.size()];
                float c = (b.x() - a.x()) * (p.y() - a.y()) - (b.y() - a.y()) * (p.x() - a.x());
                if (c > 1e-6f) { if (sign < 0.0f) inside = false; sign = 1.0f; }
                else if (c < -1e-6f) { if (sign > 0.0f) inside = false; sign = -1.0f; }
            }
            if (inside) return true;
        }
        return false;
    }

    inline bool excluded(float x, float y)
    { return excluded(osg::Vec2(x, y)); }
}

#endif
