#ifndef VALDRADA_TRAFFIC_H
#define VALDRADA_TRAFFIC_H

#include <osg/Group>
#include <string>

/** Static traffic: the fleet24 vehicle meshes placed along the compiled road
    centre-lines, as parked/standing meshes. This is the mesh side of the
    dynamic actors only (no animation yet): the instances are ordinary
    transforms over a handful of shared prototypes, so a later update can move
    them (or replace them with instanced/ATRK-driven actors) without changing
    the scene structure.

    tilesDir is the compiled tile directory, modelsDir the client's
    public/models (fleet24). maxCars <= 0 disables the layer. */
osg::Group* createValdradaParkedTraffic(const std::string& tilesDir, const std::string& modelsDir,
                                        double centerX, double centerY, int maxCars = 160,
                                        double tileRadius = 1024.0);

/** Load the fleet24 prototypes up front (at startup, next to the other GLB
    layers). Reading a GLB from inside a frame event handler is not safe: the
    loader's image/cache paths assume the startup context. */
void preloadValdradaCarPrototypes(const std::string& modelsDir);

#endif
