#ifndef VALDRADA_DYNAMIC_H
#define VALDRADA_DYNAMIC_H

// Dynamic presentation layer: moving traffic (kinematic lane following with
// spinning/steering wheels and per-vehicle LODs) and the animated traffic /
// pedestrian signal lamps driven by the shared 40 s phase clock. Real IDM
// simulation / routing / collision avoidance is deliberately a later stage:
// this layer only replaces the static parked traffic with live actors and
// animates the compiled signal masts.

#include "valdrada_traffic.h"
#include "valdrada_roadnav.h"
#include "ctl1/Ctl1Signals.h"
#include <osg/Geode>
#include <osg/Group>
#include <osg/MatrixTransform>
#include <osg/ref_ptr>
#include <vector>

class ValdradaTrafficSystem
{
public:
    ValdradaTrafficSystem(int maxCars, double spawnRadius, double despawnRadius,
                          bool movingEnabled, bool signalsEnabled, bool idmEnabled = true);
    ~ValdradaTrafficSystem();

    /** Advance by dt seconds for a camera/streaming centre (world x east, y north). */
    void update(double dt, double centerX, double centerY);

    osg::Group* getRoot() { return _root.get(); }
    int getCarCount() const { return (int)_cars.size(); }
    int getSignalMastCount() const { return _signalCount; }
    size_t getActiveCars() const;

private:
    struct Car
    {
        ValdradaVehicleInstance inst;
        valdrada::RoadPath path;
        float s, speed, targetSpeed, spin, steer, yaw, wheelRadius, length;
        long long endNode;
        int endDir;
        unsigned int lastEdgeId;
        int lane;
        bool atSignalStop, atLeaderStop;
        osg::Vec3 pos;
        osg::Vec2 dir;
        Car() : s(0.0f), speed(8.0f), targetSpeed(8.0f), spin(0.0f), steer(0.0f),
                yaw(0.0f), wheelRadius(0.34f), length(4.6f), endNode(-1), endDir(1),
                lastEdgeId(0), lane(0), atSignalStop(false), atLeaderStop(false),
                pos(0.0f, 0.0f, 0.0f), dir(0.0f, 1.0f) {}
    };

    bool spawnCar(Car& car, double cx, double cy);
    bool extendCar(Car& car, const osgVerse::Ctl1RoadGraphManager* graph);
    double rand01();
    void rebuildSignals();
    void rebuildLamps();
    void updateSignals(double simTime);

    osg::ref_ptr<osg::Group> _root;
    osg::ref_ptr<osg::Group> _carRoot;
    osg::ref_ptr<osg::Group> _signalRoot;
    osg::ref_ptr<osg::Group> _lampRoot;
    unsigned int _builtLampRevision;
    std::vector<Car> _cars;
    std::vector<osgVerse::Ctl1SignalRecord> _signalRecords;
    int _maxCars;
    double _spawnRadius, _despawnRadius;
    bool _movingEnabled, _signalsEnabled, _idmEnabled;
    double _time, _lastSimLogTime;
    int _stoppedAtSignal, _stoppedByLeader;
    unsigned int _rng;
    unsigned int _builtSignalRevision;
    int _signalCount;
    osg::ref_ptr<osg::Geode> _vehGeode[2][3];
    osg::ref_ptr<osg::Geode> _pedGeode[2][2];
};

#endif
