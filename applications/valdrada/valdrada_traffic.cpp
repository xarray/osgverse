#include "valdrada_traffic.h"
#include <readerwriter/Ctl1RoadGraph.h>
#include <pipeline/Pipeline.h>
#include <osg/ComputeBoundsVisitor>
#include <osg/Geode>
#include <osg/MatrixTransform>
#include <osg/Notify>
#include <osgDB/ReadFile>
#include <osg/io_utils>
#include <cmath>
#include <string>
#include <vector>

namespace
{
    // Raw prototype pointers (one leaked reference each): a namespace-scope
    // osg::ref_ptr would be destroyed after OSG's own static state at process
    // exit and corrupt the heap.
    // The fleet24 models all require KHR_texture_basisu (compressed KTX2
    // textures) and the runtime transcoder is not wired yet; these two are the
    // uncompressed models in the same dataset and load through the GLTF plugin
    // as-is. Swap them for the fleet24 set once the BasisU path is verified.
    static osg::Node* s_protos[3] = { NULL, NULL, NULL };
    static const char* FLEET_FILES[3] = { "/fleet24/taxi.glb", "/fleet24/suv.glb", "/fleet24/van.glb" };
    static const double FLEET_LENGTHS[3] = { 4.9, 4.8, 5.6 };

    // Loads a fleet24 model and returns a normalised prototype: metres, Z up,
    // facing +Y in its own frame. Returns NULL when the GLB is missing.
    osg::Node* loadPrototype(const std::string& path, double targetLength)
    {
        osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(path);
        if (!node.valid()) return NULL;

        osg::ComputeBoundsVisitor cbv; node->accept(cbv);
        osg::BoundingBox bb = cbv.getBoundingBox();
        if (!bb.valid()) return NULL;
        osg::Vec3 size = bb._max - bb._min;

        // The osgVerse glTF loader already converts the Y-up asset to the Z-up
        // world (the same model stands upright in the viewer), so only the
        // horizontal framing is normalised below.

        osg::ref_ptr<osg::ComputeBoundsVisitor> cbv2 = new osg::ComputeBoundsVisitor;
        node->accept(*cbv2);
        bb = cbv2->getBoundingBox(); size = bb._max - bb._min;
        double longest = osg::maximum(size.x(), size.y());
        double scale = (longest > 0.001f) ? targetLength / longest : 1.0;

        OSG_INFO << "[Valdrada] car prototype " << path << ": size = ("
                 << size.x() << ", " << size.y() << ", " << size.z() << ")" << std::endl;
        osg::ref_ptr<osg::MatrixTransform> norm = new osg::MatrixTransform;
        // centre on the ground under the model's centre
        osg::Vec3 c = bb.center();
        osg::Matrix m = osg::Matrix::scale(scale, scale, scale)
                      * osg::Matrix::translate(-c.x(), -c.y(), -bb.zMin());
        norm->setMatrix(m);
        norm->addChild(node.get());
        norm->setName("valdrada_car_proto");
        return norm.release();
    }

    static unsigned int hashU(unsigned int a, unsigned int b)
    {
        unsigned int h = a * 2654435761u ^ b * 2246822519u;
        h ^= h >> 13; h *= 3266489917u; h ^= h >> 16;
        return h;
    }
}

void preloadValdradaCarPrototypes(const std::string& modelsDir)
{
    for (int i = 0; i < 3; ++i)
    {
        s_protos[i] = loadPrototype(modelsDir + FLEET_FILES[i], FLEET_LENGTHS[i]);
        if (!s_protos[i])
            OSG_NOTICE << "[Valdrada] car prototype missing: " << FLEET_FILES[i] << std::endl;
    }
}

osg::Group* createValdradaParkedTraffic(const std::string& tilesDir, const std::string& modelsDir,
                                        double centerX, double centerY, int maxCars,
                                        double tileRadius)
{
    if (maxCars <= 0) return NULL;
    osgVerse::Ctl1RoadGraphManager* graph = osgVerse::Ctl1RoadGraphManager::instance();
    if (!graph || graph->getEdgeCount() == 0)
    {
        OSG_NOTICE << "[Valdrada] parked cars: road graph empty, skipped" << std::endl;
        return NULL;
    }

    // A small fleet: a taxi, a sedan/SUV and a van, so the street does not read
    // as one repeated box. The prototypes are loaded at startup (see
    // preloadValdradaCarPrototypes) and only shared here.
    osg::Node** protos = s_protos;
    if (!protos[0] && !protos[1] && !protos[2])
    {
        preloadValdradaCarPrototypes(modelsDir);
        if (!protos[0] && !protos[1] && !protos[2]) return NULL;
    }

    osg::ref_ptr<osg::Group> group = new osg::Group;
    group->setName("valdrada_parked_cars");
    const std::vector<osgVerse::Ctl1RoadEdge>& edges = graph->getEdges();
    int placed = 0;
    for (size_t e = 0; e < edges.size() && placed < maxCars; ++e)
    {
        const osgVerse::Ctl1RoadEdge& edge = edges[e];
        if (edge.rclass > 3 || edge.pedestrian || edge.pts.size() < 2) continue;

        for (size_t k = 0; k + 1 < edge.pts.size() && placed < maxCars; ++k)
        {
            const osg::Vec3& a = edge.pts[k]; const osg::Vec3& b = edge.pts[k + 1];
            double dx = b.x() - a.x(), dy = b.y() - a.y(), len = sqrt(dx * dx + dy * dy);
            if (len < 4.0) continue;
            if (sqrt(pow(a.x() - centerX, 2.0) + pow(a.y() - centerY, 2.0)) > tileRadius) continue;

            // Deterministic spacing along the segment: some spots get a car
            unsigned int h = hashU(edge.id, (unsigned int)k);
            if ((h % 100) > 45) continue;  // ~45% of the slots
            double t = 0.15 + 0.7 * ((h >> 8) % 100) / 100.0;
            osg::Vec3 pos(a + (b - a) * (float)t);
            double nx = -dy / len, ny = dx / len;

            // keep to the right-hand lane, and slightly inside the curb
            double side = (edge.oneway > 0) ? 1.0 : ((h & 1) ? 1.0 : -1.0);
            double off = osg::maximum(1.6, edge.width * 0.25) * side;
            pos.x() += (float)(nx * off); pos.y() += (float)(ny * off);

            int proto = (int)(h % 100 < 60 ? 0 : (h % 100 < 85 ? 1 : 2));  // taxis, SUVs, a few vans
            while (proto >= 0 && !protos[proto]) proto = (proto == 0) ? 1 : (proto == 1 ? 2 : -1);
            if (proto < 0) break;

            osg::MatrixTransform* mt = new osg::MatrixTransform;
            osg::Vec3 dir((float)dx, (float)dy, 0.0f); dir.normalize();
            double heading = atan2(dir.y(), dir.x()) - osg::PI_2;  // model forward is +Y
            mt->setMatrix(osg::Matrix::rotate(heading, osg::Z_AXIS)
                        * osg::Matrix::translate(pos.x(), pos.y(), pos.z() + 0.02f));
            mt->addChild(protos[proto]);
            mt->setName("valdrada_car");
            osgVerse::Pipeline::setPipelineMask(*mt, DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK,
                osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
            group->addChild(mt);
            if (placed < 3)
                OSG_INFO << "[Valdrada] car " << placed << " at " << pos
                         << " heading " << (heading * 180.0 / osg::PI) << " deg" << std::endl;
            ++placed;
        }
    }
    if (placed == 0) { group->unref(); return NULL; }
    OSG_NOTICE << "[Valdrada] parked cars: " << placed << " static vehicle meshes from "
               << edges.size() << " road edges (dynamic actors prepared as static transforms)"
               << std::endl;
    return group.release();
}
