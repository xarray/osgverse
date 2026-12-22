#ifndef VALDRADA_ROADNAV_H
#define VALDRADA_ROADNAV_H

// Lightweight lane-level path helpers shared by the animated traffic, walkers
// and trains. The road graph comes from Ctl1RoadGraphManager; everything here
// is presentation-side kinematics (the real IDM simulation is a later stage).

#include "ctl1/Ctl1RoadGraph.h"
#include <osg/Math>
#include <osg/Vec2>
#include <osg/Vec3>
#include <algorithm>
#include <cmath>
#include <vector>

namespace valdrada
{
    struct RoadPath
    {
        std::vector<osg::Vec3> pts;
        std::vector<float> cum;
        float length;
        RoadPath() : length(0.0f) {}

        void rebuild()
        {
            cum.resize(pts.size());
            if (pts.empty()) { length = 0.0f; return; }
            cum[0] = 0.0f;
            for (size_t i = 1; i < pts.size(); ++i)
                cum[i] = cum[i - 1] + (float)(pts[i] - pts[i - 1]).length();
            length = cum.back();
        }

        bool sample(float s, osg::Vec3& pos, osg::Vec2& dir) const
        {
            if (pts.size() < 2) return false;
            s = osg::clampBetween(s, 0.0f, length);
            size_t lo = 0, hi = cum.size() - 1;
            while (hi - lo > 1)
            {
                size_t mid = (lo + hi) / 2;
                if (cum[mid] <= s) lo = mid; else hi = mid;
            }
            float segLen = cum[hi] - cum[lo];
            float t = segLen > 1e-5f ? (s - cum[lo]) / segLen : 0.0f;
            pos = pts[lo] + (pts[hi] - pts[lo]) * t;
            osg::Vec3 d = pts[hi] - pts[lo];
            float dl = (float)sqrt(d.x() * d.x() + d.y() * d.y());
            if (dl > 1e-5f) dir.set(d.x() / dl, d.y() / dl);
            else dir.set(0.0f, 1.0f);
            return true;
        }
    };

    inline int lanesForDir(const osgVerse::Ctl1RoadEdge& e)
    {
        return e.oneway != 0 ? osg::maximum(1, e.lanes)
                             : osg::maximum(1, e.lanes / 2);
    }

    inline float usableLaneWidth(const osgVerse::Ctl1RoadEdge& e)
    {
        float usable = osg::maximum(3.0f, e.width - (e.park >= 2 ? 4.6f : (e.park ? 2.3f : 0.0f)) - 0.6f);
        return osg::minimum(3.4f, usable / (float)osg::maximum(1, e.lanes));
    }

    // Lateral offset of a travel lane to the RIGHT of the travel direction
    // (same rule as the three.js client's traffic._laneOffsetAt).
    inline float laneOffsetAt(const osgVerse::Ctl1RoadEdge& e, int dir, int lane)
    {
        float laneW = usableLaneWidth(e);
        int n = lanesForDir(e);
        lane = osg::clampBetween(lane, 0, n - 1);
        float off = e.oneway != 0 ? (lane - (e.lanes - 1) * 0.5f) * laneW
                                  : (0.5f + lane) * laneW;
        (void)dir;
        return off;
    }

    inline bool edgeAllowsDir(const osgVerse::Ctl1RoadEdge& e, int dir)
    {
        if (e.oneway > 0) return dir > 0;
        if (e.oneway < 0) return dir < 0;
        return true;
    }

    inline bool edgeDrivable(const osgVerse::Ctl1RoadEdge& e)
    {
        return !e.pedestrian && e.rclass < 5 && e.pts.size() >= 2;
    }

    // Builds a world-space polyline for one edge travelled in `dir` (+1 = pts
    // order, -1 = reversed), offset laterally by `lateral` to the right of the
    // direction of travel (negative = left).
    inline void buildEdgeLeg(RoadPath& leg, const osgVerse::Ctl1RoadEdge& e,
                             int dir, float lateral)
    {
        leg.pts.clear();
        size_t n = e.pts.size();
        if (n < 2) { leg.rebuild(); return; }
        for (size_t k = 0; k < n; ++k)
        {
            size_t i = dir > 0 ? k : (n - 1 - k);
            size_t iPrev = (k > 0) ? (dir > 0 ? k - 1 : n - k) : i;
            size_t iNext = (k + 1 < n) ? (dir > 0 ? k + 1 : n - 2 - k) : i;
            osg::Vec3 d = e.pts[iNext] - e.pts[iPrev];
            float tx = (float)d.x(), ty = (float)d.y();
            float tl = (float)sqrt(tx * tx + ty * ty);
            if (tl > 1e-5f) { tx /= tl; ty /= tl; } else { tx = 0.0f; ty = 1.0f; }
            float rx = ty, ry = -tx;      // right of travel in (x east, y north)
            osg::Vec3 p = e.pts[i];
            p.x() += rx * lateral; p.y() += ry * lateral;
            leg.pts.push_back(p);
        }
        leg.rebuild();
    }

    // Appends a smooth cubic connector from (p0, tangent t0) to (p1, tangent t1).
    inline void appendCubic(std::vector<osg::Vec3>& pts, const osg::Vec3& p0, const osg::Vec2& t0,
                            const osg::Vec3& p1, const osg::Vec2& t1, int samples = 8)
    {
        float dx = (float)(p1.x() - p0.x()), dy = (float)(p1.y() - p0.y());
        float dist = (float)sqrt(dx * dx + dy * dy);
        if (dist < 0.05f) { pts.push_back(p1); return; }
        float d = osg::maximum(1.5f, osg::minimum(dist * 0.45f, 12.0f));
        osg::Vec3 c1(p0.x() + t0.x() * d, p0.y() + t0.y() * d, p0.z());
        osg::Vec3 c2(p1.x() - t1.x() * d, p1.y() - t1.y() * d, p1.z());
        for (int i = 1; i <= samples; ++i)
        {
            float t = (float)i / (float)samples, u = 1.0f - t;
            osg::Vec3 q = p0 * (u * u * u) + c1 * (3.0f * u * u * t)
                        + c2 * (3.0f * u * t * t) + p1 * (t * t * t);
            pts.push_back(q);
        }
    }
}

#endif
