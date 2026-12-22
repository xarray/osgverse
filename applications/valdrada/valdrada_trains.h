#ifndef VALDRADA_TRAINS_H
#define VALDRADA_TRAINS_H

// Elevation-layer trains: procedural R62A-style cars running on the IRT
// Broadway-Seventh Avenue elevated tracks (Manhattan Valley Viaduct over
// W 125th St) read from elevated.json. Each car is a shared low-poly mesh
// placed along the track polyline; the consist moves continuously and wraps at
// the end of the modelled track.

#include <osg/Geode>
#include <osg/Group>
#include <osg/MatrixTransform>
#include <osg/Vec3>
#include <osg/ref_ptr>
#include <string>
#include <vector>

class ValdradaTrainSystem
{
public:
    explicit ValdradaTrainSystem(const std::string& elevatedFile);
    ~ValdradaTrainSystem();

    void update(double dt);

    osg::Group* getRoot() { return _root.get(); }
    int getTrainCount() const { return (int)_trains.size(); }
    int getCarCount() const { return (int)_cars.size(); }

private:
    struct Path
    {
        std::vector<osg::Vec3> pts;
        std::vector<float> cum;
        float length;
        Path() : length(0.0f) {}
        void rebuild();
        bool sample(float s, osg::Vec3& pos, osg::Vec2& dir) const;
    };
    struct Train
    {
        Path path;
        int firstCar;
        int carCount;
        float s;
        float speed;
        float carLength, gap;
    };

    bool loadTracks(const std::string& heldFile);
    osg::Geometry* buildCarGeometry();
    void placeCar(int carIndex, const Train& train, float s);

    osg::ref_ptr<osg::Group> _root;
    osg::ref_ptr<osg::Geometry> _carGeom;
    std::vector<osg::ref_ptr<osg::MatrixTransform> > _cars;
    std::vector<Train> _trains;
};

#endif
