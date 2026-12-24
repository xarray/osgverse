#include "RacingTrack.h"
#include <osg/BoundingBox>
#include <osg/Matrix>
#include <cmath>
#include <algorithm>
#include <limits>

namespace racing
{
#include "TrackData.inc"

    const char* kTrackDisplayName = "Spa-Francorchamps";

    // Original constants from index.html (converted to OSG XY: x stays, y = -three.z)
    const float kTrackLengthMeters = 6940.0f;
    const osg::Vec2 kStartPosition(1908.6024632831025f, -1844.1873402258923f);
    const osg::Vec2 kFinishStart(1909.4692459009184f, -1835.2055302532408f);
    const osg::Vec2 kFinishEnd(1909.621491001581f, -1868.2498139538054f);
    const osg::Vec2 kSplit1Point(-2449.531559541525f, -1734.8179596580999f);
    const osg::Vec2 kSplit1Normal(-1.0f, 0.0f);
    const osg::Vec2 kSplit2Point(-1348.5439309560843f, 1411.0272020081534f);
    const osg::Vec2 kSplit2Normal(0.0f, 1.0f);
    const float kSplitNearRadius = 150.0f;
    const float kSplitCooldown = 1.0f;
    const int kFinalIndex_ = 0;

    TrackLine::TrackLine() : _length(0.0f)
    {
        _points.resize(kTrackPointCount);
        for (int i = 0; i < kTrackPointCount; ++i)
        {
            Point& p = _points[i];
            p.pos.set(kTrackPath[i][0], kTrackPath[i][1], kTrackPath[i][2]);
            p.left = kTrackPath[i][3]; p.right = kTrackPath[i][4];
        }
        _dist.resize(_points.size() + 1); _dist[0] = 0.0f;
        for (int i = 0; i < (int)_points.size(); ++i)
        {
            const Point& a = _points[i]; const Point& b = _points[(i + 1) % _points.size()];
            float dx = b.pos.x() - a.pos.x(), dy = b.pos.y() - a.pos.y();
            _dist[i + 1] = _dist[i] + std::sqrt(dx * dx + dy * dy);
        }
        _length = _dist[_points.size()];
    }

    float TrackLine::wrap(float s) const
    {
        if (_length <= 0.0f) return 0.0f;
        s = std::fmod(s, _length); if (s < 0.0f) s += _length; return s;
    }

    int TrackLine::indexAt(float s) const
    {
        int n = (int)_points.size(); float w = wrap(s);
        int lo = 0, hi = n - 1;
        while (lo < hi)
        {
            int mid = (lo + hi + 1) >> 1;
            if (_dist[mid] <= w) lo = mid; else hi = mid - 1;
        }
        return lo;
    }

    TrackPose TrackLine::sample(float s, float lateral) const
    {
        TrackPose out; int n = (int)_points.size(); if (n == 0) return out;
        s = wrap(s);
        int i = indexAt(s);
        const Point& a = _points[i];
        const Point& b = _points[(i + 1) % n];
        const Point& c = _points[(i + 2) % n];
        const Point& z = _points[(i - 1 + n) % n];
        float den = _dist[i + 1] - _dist[i]; if (den < 1e-6f) den = 1e-6f;
        float f = (s - _dist[i]) / den;
        float dx = (b.pos.x() - z.pos.x()) * (1.0f - f) + (c.pos.x() - a.pos.x()) * f;
        float dy = (b.pos.y() - z.pos.y()) * (1.0f - f) + (c.pos.y() - a.pos.y()) * f;
        float len = std::sqrt(dx * dx + dy * dy); if (len < 1e-6f) len = 1e-6f;
        dx /= len; dy /= len;
        float rx = dy, ry = -dx;  // right vector (clockwise from forward)
        out.pos.set(a.pos.x() + (b.pos.x() - a.pos.x()) * f + rx * lateral,
                    a.pos.y() + (b.pos.y() - a.pos.y()) * f + ry * lateral,
                    a.pos.z() + (b.pos.z() - a.pos.z()) * f);
        out.heading = std::atan2(dy, dx);
        out.slope = ((b.pos.z() - z.pos.z()) * (1.0f - f) + (c.pos.z() - a.pos.z()) * f) / len;
        out.left = a.left; out.right = a.right;
        return out;
    }

    TrackLine::Location TrackLine::locate(float x, float y, int hint) const
    {
        int n = (int)_points.size(); Location result; result.index = 0; result.s = 0.0f; result.lateral = 0.0f;
        if (n == 0) return result;
        float best = std::numeric_limits<float>::max(); int index = 0;
        int begin = (hint < 0) ? 0 : (hint - 25), end = (hint < 0) ? n : (hint + 25);
        for (int k = begin; k < end; ++k)
        {
            int i = ((k % n) + n) % n;
            float dx = _points[i].pos.x() - x, dy = _points[i].pos.y() - y;
            float d = dx * dx + dy * dy;
            if (d < best) { best = d; index = i; }
        }
        if (hint >= 0 && best > 200.0f * 200.0f)
            return locate(x, y, -1);

        const Point& a = _points[index]; const Point& b = _points[(index + 1) % n];
        float len = _dist[index + 1] - _dist[index]; if (len < 1e-6f) len = 1e-6f;
        float dx = (b.pos.x() - a.pos.x()) / len, dy = (b.pos.y() - a.pos.y()) / len;
        float along = (x - a.pos.x()) * dx + (y - a.pos.y()) * dy;
        float rx = dy, ry = -dx;
        result.index = index;
        result.s = wrap(_dist[index] + along);
        result.lateral = (x - a.pos.x()) * rx + (y - a.pos.y()) * ry;
        return result;
    }

    std::vector<float> TrackLine::speedProfile(float top, float corner, float brake) const
    {
        int n = (int)_points.size(); std::vector<float> v(n, top);
        for (int i = 0; i < n; ++i)
        {
            const osg::Vec3& a = _points[(i - 3 + n) % n].pos;
            const osg::Vec3& b = _points[i].pos;
            const osg::Vec3& c = _points[(i + 3) % n].pos;
            float ab = std::sqrt((b.x()-a.x())*(b.x()-a.x()) + (b.y()-a.y())*(b.y()-a.y()));
            float bc = std::sqrt((c.x()-b.x())*(c.x()-b.x()) + (c.y()-b.y())*(c.y()-b.y()));
            float ca = std::sqrt((a.x()-c.x())*(a.x()-c.x()) + (a.y()-c.y())*(a.y()-c.y()));
            float area = std::fabs((b.x()-a.x())*(c.y()-a.y()) - (b.y()-a.y())*(c.x()-a.x())) * 0.5f;
            float radius = (area > 1e-3f) ? (ab * bc * ca) / (4.0f * area) : 1e6f;
            v[i] = std::min(top, (2.688f * radius * corner) / (1.0f + 0.0098f * radius * corner));
        }
        for (int k = 2 * n - 1; k >= 0; --k)
        {
            int i = k % n, next = (i + 1) % n;
            float ds = _dist[i + 1] - _dist[i];
            v[i] = std::min(v[i], std::sqrt(v[next] * v[next] + 2.0f * brake * ds));
        }
        return v;
    }

    float TrackLine::corneringFromProfile(float top, float corner) const
    {
        return corner;
    }

    TrackLine& getTrackLine()
    {
        static TrackLine s_line; return s_line;
    }

    osg::Vec3 threeToOsg(const osg::Vec3& p)
    { return osg::Vec3(p.x(), -p.z(), p.y()); }

    osg::Matrix computeTrackWorldMatrix(const osg::BoundingBox& bb)
    {
        // Raw gltf Y-up bounds after the loader's Y->Z conversion (OSG coords: x, -z_three, y_three):
        // recover the original Three.js bounds first.
        float xmin = bb.xMin(), xmax = bb.xMax();
        float ymin3 = bb.zMin(), ymax3 = bb.zMax();
        float zmin3 = -bb.yMax(), zmax3 = -bb.yMin();
        osg::Vec3 center3((xmin + xmax) * 0.5f, (ymin3 + ymax3) * 0.5f, (zmin3 + zmax3) * 0.5f);
        float modelHoriz = std::max(xmax - xmin, zmax3 - zmin3);
        float scale = kTrackLengthMeters / modelHoriz;

        // Three.js setup: root.position = -center; rotation.y = -PI/2; scale = 6940 / horizontalSize;
        // then position.y -= box.max.y. Three.js composes column-vector transforms as T * R * S, so the
        // center is subtracted AFTER scaling/rotation: p_world = R * S * p - center, and the final
        // vertical offset is -scale * ymax (the center y cancels out).
        osg::Matrix cv(1,0,0,0, 0,0,1,0, 0,-1,0,0, 0,0,0,1);      // Three -> OSG
        osg::Matrix cvInv(1,0,0,0, 0,0,-1,0, 0,1,0,0, 0,0,0,1);   // OSG -> Three
        osg::Matrix rotY(0,0,1,0, 0,1,0,0, -1,0,0,0, 0,0,0,1);   // Three row-vector rotateY(-90 deg)
        osg::Matrix a = osg::Matrix::scale(scale, scale, scale) * rotY *
                        osg::Matrix::translate(-center3.x(), -scale * ymax3, -center3.z());
        return cvInv * a * cv;
    }

    void RaceTiming::reset()
    {
        nextSplit = 1; hasLeftFinishLine = false;
        lastFinishTime = lastS1Time = lastS2Time = 0.0;
        bestLap = bestS1 = bestS2 = bestS3 = -1.0;
        sessionBestS1 = sessionBestS2 = sessionBestS3 = -1.0;
        lastLapTime = lastSplitTime = 0.0;
        lastSplitIndex = -1; lastSplitPurple = lastSplitGreen = false;
        lastCrossS1 = lastCrossS2 = lastCrossFinish = -1e9;
        lapCount = 1;
    }

    static bool checkSplitCross(const osg::Vec2& prev, const osg::Vec2& curr,
                                const osg::Vec2& point, const osg::Vec2& normal, double time, double lastTime)
    {
        float dPrev = (prev.x() - point.x()) * normal.x() + (prev.y() - point.y()) * normal.y();
        float dCurr = (curr.x() - point.x()) * normal.x() + (curr.y() - point.y()) * normal.y();
        if (dPrev * dCurr >= 0.0f || dCurr <= 0.0f) return false;
        if ((time - lastTime) < (double)kSplitCooldown) return false;
        float dx = curr.x() - point.x(), dy = curr.y() - point.y();
        if (std::sqrt(dx * dx + dy * dy) > kSplitNearRadius) return false;
        return true;
    }

    static bool checkSegmentCross(const osg::Vec2& prev, const osg::Vec2& curr,
                                  const osg::Vec2& segA, const osg::Vec2& segB)
    {
        float v1x = segB.x() - segA.x(), v1y = segB.y() - segA.y();
        float v2x = curr.x() - prev.x(), v2y = curr.y() - prev.y();
        float denom = v1x * v2y - v1y * v2x;
        if (std::fabs(denom) < 1e-10f) return false;
        float t = ((prev.x() - segA.x()) * v2y - (prev.y() - segA.y()) * v2x) / denom;
        float s = ((prev.x() - segA.x()) * v1y - (prev.y() - segA.y()) * v1x) / denom;
        return t >= 0.0f && t <= 1.0f && s > 0.0f && s < 1.0f;
    }

    int RaceTiming::update(double time, const osg::Vec2& prev, const osg::Vec2& curr)
    {
        int events = 0;
        if (hasLeftFinishLine && nextSplit == 1 &&
            checkSplitCross(prev, curr, kSplit1Point, kSplit1Normal, time, lastCrossS1))
        {
            nextSplit = 2; lastCrossS1 = time;
            double s1 = time - lastFinishTime;
            lastSplitTime = s1; lastSplitIndex = 0;
            lastSplitPurple = (sessionBestS1 < 0.0 || s1 < sessionBestS1);
            lastSplitGreen = !lastSplitPurple && (bestS1 < 0.0 || s1 < bestS1);
            if (sessionBestS1 < 0.0 || s1 < sessionBestS1) sessionBestS1 = s1;
            if (bestS1 < 0.0 || s1 < bestS1) bestS1 = s1;
            lastS1Time = time; events |= 1;
        }
        if (nextSplit == 2 &&
            checkSplitCross(prev, curr, kSplit2Point, kSplit2Normal, time, lastCrossS2))
        {
            nextSplit = 3; lastCrossS2 = time;
            double s2 = time - lastS1Time;
            lastSplitTime = s2; lastSplitIndex = 1;
            lastSplitPurple = (sessionBestS2 < 0.0 || s2 < sessionBestS2);
            lastSplitGreen = !lastSplitPurple && (bestS2 < 0.0 || s2 < bestS2);
            if (sessionBestS2 < 0.0 || s2 < sessionBestS2) sessionBestS2 = s2;
            if (bestS2 < 0.0 || s2 < bestS2) bestS2 = s2;
            lastS2Time = time; events |= 2;
        }
        if (checkSegmentCross(prev, curr, kFinishStart, kFinishEnd))
        {
            if (!hasLeftFinishLine)
            {
                lastCrossFinish = time;
                lastFinishTime = lastS1Time = lastS2Time = time;
                hasLeftFinishLine = true; events |= 8;
            }
            else if (nextSplit == 3)
            {
                nextSplit = 1; lastCrossFinish = time;
                double s3 = time - lastS2Time;
                double lap = time - lastFinishTime;
                lastSplitTime = s3; lastSplitIndex = 2;
                lastSplitPurple = (sessionBestS3 < 0.0 || s3 < sessionBestS3);
                lastSplitGreen = !lastSplitPurple && (bestS3 < 0.0 || s3 < bestS3);
                if (sessionBestS3 < 0.0 || s3 < sessionBestS3) sessionBestS3 = s3;
                if (bestS3 < 0.0 || s3 < bestS3) bestS3 = s3;
                if (bestLap < 0.0 || lap < bestLap) bestLap = lap;
                lastLapTime = lap;
                lapCount++;
                lastFinishTime = lastS1Time = lastS2Time = time;
                events |= 4;
            }
        }
        return events;
    }
}
