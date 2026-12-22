#ifndef VALDRADA_PEDS_H
#define VALDRADA_PEDS_H

// Procedural articulated pedestrians for the dynamic layer. Each walker is a
// low-poly mannequin whose limbs are rotated on the CPU around hip / knee /
// shoulder / elbow joints from a phase-driven walk cycle. Walkers follow the
// compiled sidewalk offsets of the road graph, turn at junctions through a
// smooth cubic connector and are spawned/despawned around the camera.

#include "valdrada_roadnav.h"
#include "valdrada_crowd.h"
#include <osg/Geometry>
#include <osg/Group>
#include <osg/MatrixTransform>
#include <osg/Vec3>
#include <osg/ref_ptr>
#include <vector>

class ValdradaPedestrianSystem
{
public:
    ValdradaPedestrianSystem(int maxPeds, double spawnRadius, double despawnRadius,
                             bool useCrowd = false);
    ~ValdradaPedestrianSystem();

    void update(double dt, double centerX, double centerY);
    osg::Group* getRoot() { return _root.get(); }
    int getCount() const { return (int)_peds.size(); }

    struct PedVertex
    {
        osg::Vec3 basePos, baseNorm;
        unsigned char part;
        PedVertex() : part(0) {}
    };

private:
    struct Ped
    {
        osg::ref_ptr<osg::MatrixTransform> mt;
        osg::ref_ptr<osg::Geometry> geom;
        osg::ref_ptr<osg::Vec3Array> pos, norm;
        std::vector<PedVertex> verts;
        CrowdInstance crowd;
        bool crowdMode;
        valdrada::RoadPath path;
        float s, speed, phase, amp, scale, yaw;
        long long endNode;
        int endDir, side;
        unsigned int lastEdgeId;
        bool active;
        Ped() : crowdMode(false), s(0.0f), speed(1.3f), phase(0.0f), amp(1.0f), scale(1.0f),
                yaw(0.0f), endNode(-1), endDir(1), side(1), lastEdgeId(0), active(false) {}
    };

    void buildStateSet();
    bool createPed(Ped& ped, double cx, double cy);
    bool spawnPed(Ped& ped, double cx, double cy);
    bool extendPed(Ped& ped, const osgVerse::Ctl1RoadGraphManager* graph, double cx, double cy);
    void posePed(Ped& ped, double dt);
    double rand01();

    osg::ref_ptr<osg::Group> _root;
    osg::ref_ptr<osg::StateSet> _stateSet;
    std::vector<Ped> _peds;
    int _maxPeds;
    double _spawnRadius, _despawnRadius;
    bool _useCrowd;
    unsigned int _rng;
    int _activeCount;
};

#endif
