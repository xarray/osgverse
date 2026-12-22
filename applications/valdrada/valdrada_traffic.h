#ifndef VALDRADA_TRAFFIC_H
#define VALDRADA_TRAFFIC_H

// Vehicle asset registry for the dynamic layers.
//
// Fleet models (models/fleet24/*.glb) are glTF 2.0 with three LOD nodes, an
// optional EXT_meshopt_compression / KHR_texture_basisu payload, per-vertex
// _WHEEL tags (0 body, 1..4 FL/FR/RL/RR) and node extras carrying wheel hubs,
// wheelbase and lamp anchors. Loading a model here splits every LOD's geometry
// into a shared body part and four wheel parts (all in the prototype frame:
// +Y forward, +X right, +Z up, origin at the ground centre) so instances can
// spin/steer their wheels while sharing all geometry.

#include <osg/Geode>
#include <osg/Group>
#include <osg/LOD>
#include <osg/MatrixTransform>
#include <osg/Vec3>
#include <osg/ref_ptr>
#include <string>
#include <vector>

struct ValdradaVehicleLOD
{
    osg::ref_ptr<osg::Geode> body;
    osg::ref_ptr<osg::Geode> wheel[4];   // FL, FR, RL, RR
};

struct ValdradaVehiclePrototype
{
    std::string kind;
    ValdradaVehicleLOD lod[3];           // LOD0 near, LOD1 mid, LOD2 far
    double length, width, height, wheelbase, wheelRadius;
    osg::Vec3 hubs[4];                   // prototype space, indexes FL/FR/RL/RR
    osg::Vec3 frontLamps[4], rearLamps[4];
    int frontLampCount, rearLampCount;
    bool hasWheelGeom[4];
    int triangles[3];
    ValdradaVehiclePrototype()
        : length(4.6), width(1.9), height(1.5), wheelbase(2.8), wheelRadius(0.34),
          frontLampCount(0), rearLampCount(0)
    {
        for (int i = 0; i < 4; ++i) { hubs[i].set(0.0f, 0.0f, 0.0f); hasWheelGeom[i] = false; }
        for (int i = 0; i < 3; ++i) triangles[i] = 0;
    }
};

struct ValdradaVehicleInstance
{
    int proto;
    osg::ref_ptr<osg::MatrixTransform> root;
    osg::ref_ptr<osg::LOD> lod;
    osg::ref_ptr<osg::MatrixTransform> wheels[3][4];
    bool hasWheel[4];
    ValdradaVehicleInstance() : proto(-1)
    { for (int i = 0; i < 4; ++i) hasWheel[i] = false; }
};

/** Load the fleet24 prototypes up front (GLB reading is not safe from inside a
    frame event handler). modelsDir is the client's public/models directory.
    `maxKinds` caps how many GLB kinds are loaded (0 = default 8). */
void preloadValdradaCarPrototypes(const std::string& modelsDir, int maxKinds = 8);

int valdradaFleetCount();
const ValdradaVehiclePrototype* valdradaFleetProto(int index);
int valdradaPickMovingKind(unsigned int hash);
int valdradaPickParkedKind(unsigned int hash);

/** Create one vehicle instance (root transform + LOD + per-car wheel pivots
    referencing the shared prototype geodes). Returns proto = -1 when no
    prototypes are loaded. */
ValdradaVehicleInstance createValdradaVehicleInstance(int protoIndex, bool withLights = true);

/** Pose a vehicle: root matrix (translation * heading) and, when moveWheels is
    true, the wheel spin/steer matrices for all LOD levels. */
void setValdradaVehiclePose(ValdradaVehicleInstance& inst, const osg::Matrix& world);
void updateValdradaVehicleWheels(ValdradaVehicleInstance& inst, double spin, double steer);

/** Static parked vehicles laid out along the compiled curbs using the road
    records' park flag (0 none, 1 one kerb, 2 both kerbs), the junction mouth
    keep-outs and the one-way direction. maxCars <= 0 disables the layer. */
osg::Group* createValdradaParkedTraffic(const std::string& tilesDir, const std::string& modelsDir,
                                        double centerX, double centerY, int maxCars = 420,
                                        double tileRadius = 700.0);

#endif
