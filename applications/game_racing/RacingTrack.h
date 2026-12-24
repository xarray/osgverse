#ifndef GAME_RACING_TRACK_H
#define GAME_RACING_TRACK_H

#include <osg/Vec3>
#include <osg/Vec2>
#include <osg/BoundingBox>
#include <osg/Matrix>
#include <vector>
#include <string>

namespace racing
{
    struct TrackPose
    {
        osg::Vec3 pos;
        float heading;   // yaw in OSG XY plane: forward = (cos(heading), sin(heading), 0)
        float slope;     // dz / ds
        float left, right;
        TrackPose() : heading(0.0f), slope(0.0f), left(10.0f), right(10.0f) {}
    };

    class TrackLine
    {
    public:
        struct Point { osg::Vec3 pos; float left, right; };
        struct Location { int index; float s; float lateral; };

        TrackLine();
        int count() const { return (int)_points.size(); }
        float length() const { return _length; }
        float wrap(float s) const;
        int indexAt(float s) const;
        TrackPose sample(float s, float lateral = 0.0f) const;
        Location locate(float x, float y, int hint = -1) const;
        std::vector<float> speedProfile(float top, float corner, float brake) const;
        float corneringFromProfile(float top, float corner) const;

        const std::vector<Point>& points() const { return _points; }
        const std::vector<float>& distances() const { return _dist; }

    protected:
        std::vector<Point> _points;
        std::vector<float> _dist;
        float _length;
    };

    TrackLine& getTrackLine();

    // Track transform helpers (original F1 game coordinates are Three.js Y-up; our game is OSG Z-up)
    osg::Vec3 threeToOsg(const osg::Vec3& p);
    osg::Matrix computeTrackWorldMatrix(const osg::BoundingBox& rawOsgBounds);

    struct RaceTiming
    {
        int nextSplit; bool hasLeftFinishLine;
        double lastFinishTime, lastS1Time, lastS2Time;
        double bestLap, bestS1, bestS2, bestS3;
        double sessionBestS1, sessionBestS2, sessionBestS3;
        double lastLapTime, lastSplitTime;
        int lastSplitIndex; bool lastSplitPurple, lastSplitGreen;
        double lastCrossS1, lastCrossS2, lastCrossFinish;
        int lapCount;
        RaceTiming() { reset(); }
        void reset();
        // Returns bitmask: 1=S1, 2=S2, 4=lap complete, 8=first finish crossing
        int update(double time, const osg::Vec2& prev, const osg::Vec2& curr);
    };

    struct SplitEvent { int index; double time; bool purple; bool green; };
    extern const char* kTrackDisplayName;
}

#endif
