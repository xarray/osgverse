#include "valdrada_dynamic.h"
#include "valdrada_kit.h"
#include "valdrada_glow.h"
#include "ctl1/Ctl1RoadGraph.h"
#include "ctl1/Ctl1Signals.h"
#include "ctl1/Ctl1Lamps.h"
#include <pipeline/Pipeline.h>
#include <osg/Geode>
#include <osg/Notify>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace
{
    static float edgeSample(const osgVerse::Ctl1RoadEdge& e, float d, osg::Vec3& pos, osg::Vec2& dir)
    {
        if (e.pts.size() < 2) return 0.0f;
        float total = e.length;
        if (e.cum.size() == e.pts.size()) total = e.cum.back();
        else
        {
            total = 0.0f;
            for (size_t i = 1; i < e.pts.size(); ++i) total += (float)(e.pts[i] - e.pts[i - 1]).length();
        }
        d = osg::clampBetween(d, 0.0f, total);
        float cum = 0.0f;
        for (size_t i = 1; i < e.pts.size(); ++i)
        {
            osg::Vec3 dd = e.pts[i] - e.pts[i - 1];
            float seg = (float)sqrt(dd.x() * dd.x() + dd.y() * dd.y());
            if (seg < 1e-5f) continue;
            if (d <= cum + seg || i + 1 == e.pts.size())
            {
                float t = osg::clampBetween((d - cum) / seg, 0.0f, 1.0f);
                pos = e.pts[i - 1] + dd * t;
                dir.set((float)dd.x() / seg, (float)dd.y() / seg);
                return total;
            }
            cum += seg;
        }
        pos = e.pts.back();
        osg::Vec3 dd = e.pts.back() - e.pts[e.pts.size() - 2];
        float seg = (float)sqrt(dd.x() * dd.x() + dd.y() * dd.y());
        if (seg > 1e-5f) dir.set((float)dd.x() / seg, (float)dd.y() / seg);
        else dir.set(0.0f, 1.0f);
        return total;
    }

    static osg::Geode* makeGeodeFromBatch(const std::string& name, valdrada::Batch& batch)
    {
        osg::Geometry* geom = batch.finish();
        if (!geom) return NULL;
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->setName(name);
        geode->addDrawable(geom);
        geode->getOrCreateStateSet()->setTextureAttributeAndModes(
            3, valdrada::makeMaterialTexture(0.35f, 0.0f), osg::StateAttribute::ON);
        osgVerse::Pipeline::setPipelineMask(*geode, DEFERRED_SCENE_MASK,
            osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
        geode->setNodeMask(0);
        return geode.release();
    }

    static osg::Vec3 mastToWorld(const osg::Vec3& base, float rot, float lx, float ly, float lz)
    {
        float cs = cosf(rot), sn = sinf(rot);
        return osg::Vec3(base.x() + lx * cs - ly * sn, base.y() + lx * sn + ly * cs, base.z() + lz);
    }

    static void addLensFan(valdrada::Batch& b, const osg::Vec3& base, float rot,
                           float zLocal, float yLocal, float radius,
                           const osg::Vec4& color, int segments = 8)
    {
        const float cx = 1.0f;
        osg::Vec3 normal(-sinf(rot) * (yLocal > 0 ? 1.0f : -1.0f),
                         cosf(rot) * (yLocal > 0 ? 1.0f : -1.0f), 0.0f);
        osg::Vec3 center = mastToWorld(base, rot, cx, yLocal, zLocal);
        osg::Vec3 prev;
        bool hasPrev = false;
        for (int i = 0; i <= segments; ++i)
        {
            float a = 2.0f * (float)osg::PI * (float)(i % segments) / (float)segments;
            osg::Vec3 p = mastToWorld(base, rot, cx + cosf(a) * radius,
                                      yLocal, zLocal + sinf(a) * radius);
            if (hasPrev) b.tri(center, prev, p, normal, color);
            prev = p; hasPrev = true;
        }
    }
}

ValdradaTrafficSystem::ValdradaTrafficSystem(int maxCars, double spawnRadius, double despawnRadius,
                                             bool movingEnabled, bool signalsEnabled, bool idmEnabled)
    : _maxCars(maxCars), _spawnRadius(spawnRadius), _despawnRadius(despawnRadius),
      _movingEnabled(movingEnabled), _signalsEnabled(signalsEnabled), _idmEnabled(idmEnabled),
      _time(0.0), _lastSimLogTime(-10.0), _stoppedAtSignal(0), _stoppedByLeader(0),
      _rng(0x9E3779B9u), _builtSignalRevision(0xffffffffu), _signalCount(0),
      _builtLampRevision(0xffffffffu)
{
    _root = new osg::Group;
    _root->setName("ValdradaDynamicTraffic");
    _carRoot = new osg::Group;
    _carRoot->setName("valdrada_moving_cars");
    _signalRoot = new osg::Group;
    _signalRoot->setName("valdrada_signal_lamps");
    _lampRoot = new osg::Group;
    _lampRoot->setName("valdrada_lamp_glow");
    osgVerse::Pipeline::setPipelineMask(*_lampRoot, FORWARD_SCENE_MASK,
        osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
    _root->addChild(_carRoot.get());
    _root->addChild(_signalRoot.get());
    _root->addChild(_lampRoot.get());
}

ValdradaTrafficSystem::~ValdradaTrafficSystem() {}

double ValdradaTrafficSystem::rand01()
{
    _rng = _rng * 1664525u + 1013904223u;
    return (double)((_rng >> 8) & 0xffffffu) / 16777216.0;
}

size_t ValdradaTrafficSystem::getActiveCars() const
{
    size_t n = 0;
    for (size_t i = 0; i < _cars.size(); ++i)
        if (_cars[i].inst.proto >= 0 && _cars[i].path.pts.size() >= 2) ++n;
    return n;
}

bool ValdradaTrafficSystem::spawnCar(Car& car, double cx, double cy)
{
    osgVerse::Ctl1RoadGraphManager* graph = osgVerse::Ctl1RoadGraphManager::instance();
    if (!graph) return false;
    const std::vector<osgVerse::Ctl1RoadEdge>& edges = graph->getEdges();
    if (edges.size() < 20) return false;
    for (int attempt = 0; attempt < 500; ++attempt)
    {
        size_t ei = (size_t)(rand01() * edges.size());
        if (ei >= edges.size()) ei = edges.size() - 1;
        const osgVerse::Ctl1RoadEdge& e = edges[ei];
        if (!valdrada::edgeDrivable(e) || e.rclass > 4 || e.length < 10.0f) continue;
        float d = (float)(0.08 + 0.84 * rand01()) * e.length;
        osg::Vec3 sp; osg::Vec2 sd;
        edgeSample(e, d, sp, sd);
        double dx = sp.x() - cx, dy = sp.y() - cy, dist2 = dx * dx + dy * dy;
        double r0 = osg::maximum(35.0, _spawnRadius * 0.25);
        if (dist2 < r0 * r0 || dist2 > _spawnRadius * _spawnRadius) continue;
        int dir = e.oneway > 0 ? 1 : (e.oneway < 0 ? -1 : (rand01() < 0.5 ? 1 : -1));
        int nLanes = valdrada::lanesForDir(e);
        int lane = osg::minimum((int)(rand01() * nLanes), nLanes - 1);
        float off = valdrada::laneOffsetAt(e, dir, lane);
        valdrada::RoadPath leg;
        valdrada::buildEdgeLeg(leg, e, dir, off);
        if (leg.pts.size() < 2 || leg.length < 2.0f) continue;
        car.path = leg;
        car.s = osg::clampBetween(d, 0.5f, leg.length - 0.5f);
        car.endNode = dir > 0 ? e.nodeB : e.nodeA;
        car.endDir = dir;
        car.lastEdgeId = e.id;
        car.lane = lane;
        car.targetSpeed = osg::clampBetween(e.speed * (float)(0.72f + 0.35f * rand01()), 6.0f, 17.0f);
        car.speed = car.targetSpeed;
        car.path.sample(car.s, car.pos, car.dir);
        // keep spawns from stacking on top of an existing car
        bool tooClose = false;
        for (size_t ci = 0; ci < _cars.size(); ++ci)
        {
            const Car& o = _cars[ci];
            if (&o == &car) continue;
            if (o.inst.proto < 0 || o.path.pts.empty()) continue;
            osg::Vec3 op; osg::Vec2 od;
            o.path.sample(o.s, op, od);
            double ox = op.x() - car.pos.x(), oy = op.y() - car.pos.y();
            if (ox * ox + oy * oy < 49.0) { tooClose = true; break; }
        }
        if (tooClose) continue;
        if (car.inst.proto < 0)
        {
            int proto = valdradaPickMovingKind((unsigned int)(rand01() * 1.0e9));
            car.inst = createValdradaVehicleInstance(proto);
            if (car.inst.proto < 0) return false;
            const ValdradaVehiclePrototype* p = valdradaFleetProto(proto);
            car.wheelRadius = p ? (float)p->wheelRadius : 0.34f;
            car.length = p ? (float)p->length : 4.6f;
            _carRoot->addChild(car.inst.root.get());
        }
        car.yaw = atan2f(-car.dir.x(), car.dir.y());
        car.steer = 0.0f;
        osg::Matrix world = osg::Matrix::rotate(car.yaw, osg::Z_AXIS)
                          * osg::Matrix::translate(car.pos.x(), car.pos.y(), car.pos.z() + 0.02f);
        setValdradaVehiclePose(car.inst, world);
        updateValdradaVehicleWheels(car.inst, car.spin, car.steer);
        return true;
    }
    return false;
}

bool ValdradaTrafficSystem::extendCar(Car& car, const osgVerse::Ctl1RoadGraphManager* graph)
{
    if (!graph || car.path.pts.size() < 2) return false;
    osg::Vec3 endPos; osg::Vec2 endDir;
    car.path.sample(car.path.length, endPos, endDir);
    const osgVerse::Ctl1RoadNode* node = graph->findNode(car.endNode);
    if (!node || node->out.empty()) return false;
    const std::vector<osgVerse::Ctl1RoadEdge>& edges = graph->getEdges();
    struct Cand { unsigned int id; int dir; float align; };
    std::vector<Cand> cands;
    for (size_t i = 0; i < node->out.size(); ++i)
    {
        unsigned int id = node->out[i].first; int dir = node->out[i].second;
        if (id >= edges.size()) continue;
        const osgVerse::Ctl1RoadEdge& e = edges[id];
        if (!valdrada::edgeDrivable(e) || e.rclass > 4 || e.pts.size() < 2) continue;
        if (id == car.lastEdgeId && node->out.size() > 1) continue;
        osg::Vec3 dd = (dir > 0) ? (e.pts[1] - e.pts[0]) : (e.pts[e.pts.size() - 2] - e.pts[e.pts.size() - 1]);
        float dl = (float)sqrt(dd.x() * dd.x() + dd.y() * dd.y());
        osg::Vec2 sd = dl > 1e-5f ? osg::Vec2(dd.x() / dl, dd.y() / dl) : osg::Vec2(0.0f, 1.0f);
        Cand c; c.id = id; c.dir = dir; c.align = sd.x() * endDir.x() + sd.y() * endDir.y();
        cands.push_back(c);
    }
    if (cands.empty()) return false;
    // Prefer going straight / turning, only fall back to a U-turn when it is the only option.
    std::vector<Cand> good;
    for (size_t i = 0; i < cands.size(); ++i)
        if (cands[i].align > -0.25f) good.push_back(cands[i]);
    const Cand& pick = (good.empty() ? cands[(size_t)(rand01() * cands.size()) % cands.size()]
                                     : good[(size_t)(rand01() * good.size()) % good.size()]);
    const osgVerse::Ctl1RoadEdge& ne = edges[pick.id];
    float oldLen = car.path.length;
    float overshoot = osg::maximum(0.0f, car.s - oldLen);
    int nLanes = valdrada::lanesForDir(ne);
    int lane = osg::minimum((int)(rand01() * nLanes), nLanes - 1);
    float off = valdrada::laneOffsetAt(ne, pick.dir, lane);
    valdrada::RoadPath leg;
    valdrada::buildEdgeLeg(leg, ne, pick.dir, off);
    if (leg.pts.size() < 2) return false;
    osg::Vec2 legDir;
    osg::Vec3 l0 = leg.pts[0], l1 = leg.pts[1];
    osg::Vec3 ld3 = l1 - l0;
    float ldl = (float)sqrt(ld3.x() * ld3.x() + ld3.y() * ld3.y());
    legDir = ldl > 1e-5f ? osg::Vec2(ld3.x() / ldl, ld3.y() / ldl) : endDir;

    valdrada::RoadPath np;
    np.pts.push_back(endPos);
    valdrada::appendCubic(np.pts, endPos, endDir, l0, legDir, 8);
    for (size_t i = 1; i < leg.pts.size(); ++i) np.pts.push_back(leg.pts[i]);
    np.rebuild();
    if (np.pts.size() < 2) return false;
    car.path = np;
    car.s = osg::clampBetween(overshoot, 0.0f, car.path.length - 0.01f);
    car.endNode = pick.dir > 0 ? ne.nodeB : ne.nodeA;
    car.endDir = pick.dir;
    car.lastEdgeId = ne.id;
    car.lane = lane;
    car.targetSpeed = osg::clampBetween(ne.speed * (float)(0.72f + 0.35f * rand01()), 6.0f, 17.0f);
    return true;
}

void ValdradaTrafficSystem::update(double dt, double centerX, double centerY)
{
    dt = osg::clampBetween(dt, 0.0, 0.1);
    _time += dt;
    osgVerse::Ctl1RoadGraphManager* graph = osgVerse::Ctl1RoadGraphManager::instance();
    if (_signalsEnabled)
    {
        unsigned int rev = osgVerse::Ctl1SignalManager::instance()->getRevision();
        if (rev != _builtSignalRevision) rebuildSignals();
        updateSignals(_time);
    }

    if (_movingEnabled && _maxCars > 0)
    {
        // Fill the pool gradually so tile streaming and GLB allocation stay smooth.
        int budget = 8;
        while ((int)_cars.size() < _maxCars && budget-- > 0 && graph && graph->getEdgeCount() >= 20)
        {
            Car c;
            if (!spawnCar(c, centerX, centerY)) break;
            _cars.push_back(c);
        }
        for (size_t i = 0; i < _cars.size(); ++i)
        {
            Car& car = _cars[i];
            if (car.inst.proto < 0 || car.path.pts.size() < 2)
            {
                if (!car.path.pts.empty() || !spawnCar(car, centerX, centerY))
                { car.path.pts.clear(); continue; }
            }
            if (car.s >= car.path.length)
            {
                if (!extendCar(car, graph))
                { spawnCar(car, centerX, centerY); continue; }
            }
            // ---- IDM longitudinal control: car-following + signal stop line ----
            float ds = 0.0f;
            bool mustStopAtLine = false; float stopCenterMax = 0.0f;
            if (_idmEnabled)
            {
                const float A = 1.8f, B = 2.2f, T = 1.1f, s0 = 2.2f;
                float v0 = osg::maximum(car.targetSpeed, 0.1f);
                float v = car.speed;
                float accel = A * (1.0f - powf(v / v0, 4.0f));   // free-road term
                car.atSignalStop = false; car.atLeaderStop = false;
                // Leader on the same lane: nearest vehicle ahead in the heading cone.
                float bestGap = 1e9f, leadV = 0.0f;
                for (size_t j = 0; j < _cars.size(); ++j)
                {
                    if (j == i) continue;
                    const Car& o = _cars[j];
                    if (o.inst.proto < 0 || o.path.pts.size() < 2) continue;
                    float rx = o.pos.x() - car.pos.x(), ry = o.pos.y() - car.pos.y();
                    float ahead = rx * car.dir.x() + ry * car.dir.y();
                    if (ahead <= 0.0f || ahead > 60.0f) continue;
                    float lat = fabsf(rx * car.dir.y() - ry * car.dir.x());
                    if (lat > 2.1f) continue;
                    float align = o.dir.x() * car.dir.x() + o.dir.y() * car.dir.y();
                    if (align < 0.35f) continue;
                    float gap = ahead - 0.5f * (car.length + o.length);
                    if (gap < bestGap) { bestGap = gap; leadV = o.speed; }
                }
                if (bestGap < 1e8f)
                {
                    float dv = v - leadV;
                    float sStar = s0 + osg::maximum(0.0f, v * T + v * dv / (2.0f * sqrtf(A * B)));
                    float g = osg::maximum(bestGap, 0.35f);
                    accel -= A * (sStar / g) * (sStar / g);
                    if (g < 10.0f && v < 1.0f) car.atLeaderStop = true;
                }
                // Signal stop line: red always stops, amber stops when feasible.
                if (_signalsEnabled && !_signalRecords.empty())
                {
                    // The compiled graph's node signal flags are largely detached from
                    // the edge endpoints, so a signalized approach is one whose edge end
                    // lies next to a placed vehicle signal mast (kind 5).
                    osg::Vec3 endPos = car.path.pts.back();
                    bool nearSig = false;
                    for (size_t k = 0; k < _signalRecords.size(); ++k)
                    {
                        const osgVerse::Ctl1SignalRecord& sr = _signalRecords[k];
                        if (sr.kind != 5) continue;
                        float ex = sr.pos.x() - endPos.x(), ey = sr.pos.y() - endPos.y();
                        if (ex * ex + ey * ey < 24.0f * 24.0f) { nearSig = true; break; }
                    }
                    if (nearSig)
                    {
                        bool ew = fabsf(car.dir.x()) > fabsf(car.dir.y());
                        double c = fmod(_time, 40.0); if (c < 0.0) c += 40.0;
                        int st = ew ? ((c >= 20.0 && c < 35.0) ? 2 : ((c >= 35.0 && c < 38.0) ? 1 : 0))
                                    : ((c < 15.0) ? 2 : ((c < 18.0) ? 1 : 0));
                        float stopS = car.path.length - 1.5f;
                        float stopCenter = stopS - 0.5f * car.length;
                        float gap = stopCenter - car.s;
                        if (st != 2 && gap > -0.3f && gap < 70.0f)
                        {
                            bool canStop = (st == 0) || (gap > v * v / (2.0f * 3.0f) + 1.0f);
                            if (canStop)
                            {
                                mustStopAtLine = true; stopCenterMax = stopCenter;
                                float sStar = s0 + v * T + v * v / (2.0f * sqrtf(A * B));
                                float g = osg::maximum(gap, 0.35f);
                                accel -= A * (sStar / g) * (sStar / g);
                                if (gap < 1.5f && v < 1.0f) car.atSignalStop = true;
                            }
                        }
                    }
                }
                accel = osg::clampBetween(accel, -6.0f, 2.2f);
                car.speed = osg::clampBetween(car.speed + accel * (float)dt, 0.0f, car.targetSpeed * 1.05f);
            }
            else
                car.speed += (car.targetSpeed - car.speed) * (float)osg::minimum(1.0, dt * 1.3);
            ds = car.speed * (float)dt;
            if (mustStopAtLine)
            {
                if (car.s < stopCenterMax + 0.05f && car.s + ds > stopCenterMax)
                { ds = osg::maximum(0.0f, stopCenterMax - car.s); car.speed = 0.0f; }
                if (fabsf(car.s - stopCenterMax) <= 0.15f) { ds = 0.0f; car.speed = 0.0f; }
            }
            car.s += ds;
            if (car.s >= car.path.length)
            {
                if (!extendCar(car, graph))
                { spawnCar(car, centerX, centerY); continue; }
            }
            osg::Vec3 prevPos = car.pos;
            float prevYaw = car.yaw;
            car.path.sample(car.s, car.pos, car.dir);
            double dx = car.pos.x() - centerX, dy = car.pos.y() - centerY;
            if (dx * dx + dy * dy > _despawnRadius * _despawnRadius)
            {
                if (!spawnCar(car, centerX, centerY)) car.path.pts.clear();
                continue;
            }
            float yaw = atan2f(-car.dir.x(), car.dir.y());
            float dyaw = yaw - prevYaw;
            while (dyaw > (float)osg::PI) dyaw -= 2.0f * (float)osg::PI;
            while (dyaw < -(float)osg::PI) dyaw += 2.0f * (float)osg::PI;
            float dist = (float)(car.pos - prevPos).length();
            float steerTarget = 0.0f;
            if (dt > 1e-3f && dist < 3.0f && fabsf(dyaw) < 0.8f && car.speed > 1.0f)
            {
                const ValdradaVehiclePrototype* p = valdradaFleetProto(car.inst.proto);
                float wb = p ? (float)p->wheelbase : 2.8f;
                float yawRate = dyaw / (float)dt;
                steerTarget = atan2f(wb * yawRate, car.speed);
                steerTarget = osg::clampBetween(steerTarget, -0.55f, 0.55f);
            }
            car.steer += (steerTarget - car.steer) * (float)osg::minimum(1.0, dt * 7.0);
            car.spin -= dist / osg::maximum(0.1f, car.wheelRadius);
            if (car.spin > 2.0f * (float)osg::PI) car.spin -= 2.0f * (float)osg::PI;
            if (car.spin < -2.0f * (float)osg::PI) car.spin += 2.0f * (float)osg::PI;
            car.yaw = yaw;
            osg::Matrix world = osg::Matrix::rotate(yaw, osg::Z_AXIS)
                              * osg::Matrix::translate(car.pos.x(), car.pos.y(), car.pos.z() + 0.02f);
            setValdradaVehiclePose(car.inst, world);
            updateValdradaVehicleWheels(car.inst, car.spin, car.steer);
        }
    }

    if (_movingEnabled && _idmEnabled && _time - _lastSimLogTime >= 2.0)
    {
        _lastSimLogTime = _time;
        _stoppedAtSignal = 0; _stoppedByLeader = 0; double vsum = 0.0; int vn = 0;
        for (size_t i = 0; i < _cars.size(); ++i)
        {
            const Car& c = _cars[i];
            if (c.inst.proto < 0 || c.path.pts.size() < 2) continue;
            if (c.atSignalStop) ++_stoppedAtSignal;
            if (c.atLeaderStop) ++_stoppedByLeader;
            vsum += c.speed; ++vn;
        }
        OSG_NOTICE << "[Valdrada][Sim] t=" << _time << "s cars=" << vn
                   << " stopped(signal=" << _stoppedAtSignal << ", leader=" << _stoppedByLeader
                   << ") avgSpeed=" << (vn > 0 ? vsum / vn : 0.0) << std::endl;
    }
    unsigned int lampRev = osgVerse::Ctl1LampManager::instance()->getRevision();
    if (lampRev != _builtLampRevision) rebuildLamps();
}

void ValdradaTrafficSystem::rebuildLamps()
{
    _builtLampRevision = osgVerse::Ctl1LampManager::instance()->getRevision();
    if (_lampRoot->getNumChildren() > 0)
        _lampRoot->removeChildren(0, _lampRoot->getNumChildren());
    if (!valdradaGlowReady()) return;
    std::vector<osgVerse::Ctl1LampRecord> recs;
    osgVerse::Ctl1LampManager::instance()->getAll(recs);
    if (recs.empty()) return;
    std::vector<osg::Vec3> corePts, haloPts;
    std::vector<osg::Vec4> coreCols, haloCols;
    corePts.reserve(recs.size()); haloPts.reserve(recs.size());
    for (size_t i = 0; i < recs.size(); ++i)
    {
        const osgVerse::Ctl1LampRecord& r = recs[i];
        // prototype: cobra/crook arm along local +X, head ~(1.25, 0, 7.4)
        osg::Vec3 head = mastToWorld(r.pos, r.rot, 1.25f, 0.0f, 7.42f);
        corePts.push_back(head); coreCols.push_back(osg::Vec4(3.4f, 2.75f, 1.85f, 1.0f));
        haloPts.push_back(head); haloCols.push_back(osg::Vec4(0.60f, 0.46f, 0.28f, 1.0f));
    }
    osg::Geometry* core = makeValdradaGlowGeometry(corePts, coreCols, 0.36f, 3);
    osg::Geometry* halo = makeValdradaGlowGeometry(haloPts, haloCols, 2.60f, 3);
    if (core || halo)
    {
        osg::ref_ptr<osg::Geode> g = new osg::Geode;
        g->setName("valdrada_lamp_glow_geode");
        if (core) g->addDrawable(core);
        if (halo) g->addDrawable(halo);
        g->setStateSet(getValdradaGlowStateSet());
        _lampRoot->addChild(g.get());
    }
    OSG_NOTICE << "[Valdrada] lamp glow: " << recs.size() << " luminaires" << std::endl;
}

void ValdradaTrafficSystem::rebuildSignals()
{
    _builtSignalRevision = osgVerse::Ctl1SignalManager::instance()->getRevision();
    if (_signalRoot->getNumChildren() > 0)
        _signalRoot->removeChildren(0, _signalRoot->getNumChildren());
    for (int a = 0; a < 2; ++a)
    {
        for (int s = 0; s < 3; ++s) _vehGeode[a][s] = NULL;
        for (int s = 0; s < 2; ++s) _pedGeode[a][s] = NULL;
    }
    std::vector<osgVerse::Ctl1SignalRecord> recs;
    osgVerse::Ctl1SignalManager::instance()->getAll(recs);
    _signalRecords = recs;
    _signalCount = (int)recs.size();
    if (recs.empty()) return;

    // One batch per (kind, axis, state) so the whole city toggles by node mask.
    valdrada::Batch vehBatch[2][3];
    valdrada::Batch pedBatch[2][2];
    for (int side = 0; side < 2; ++side)   // front and back lens faces
    {
        float ly = side == 0 ? 0.165f : -0.165f;
        for (int i = 0; i < (int)recs.size(); ++i)
        {
            const osgVerse::Ctl1SignalRecord& r = recs[i];
            // Axis: the signal phase follows the axis of the nearest approach street.
            bool servesEW = fabsf(cosf(r.rot)) > fabsf(sinf(r.rot));
            osgVerse::Ctl1RoadGraphManager* graph = osgVerse::Ctl1RoadGraphManager::instance();
            if (graph)
            {
                const std::vector<osgVerse::Ctl1RoadEdge>& edges = graph->getEdges();
                float best = 60.0f * 60.0f;
                for (size_t ei = 0; ei < edges.size(); ++ei)
                {
                    const osgVerse::Ctl1RoadEdge& e = edges[ei];
                    if (!valdrada::edgeDrivable(e) || e.rclass > 4) continue;
                    for (size_t k = 0; k + 1 < e.pts.size(); k += 2)
                    {
                        osg::Vec3 a = e.pts[k], b = e.pts[k + 1];
                        float dx = b.x() - a.x(), dy = b.y() - a.y();
                        float l2 = dx * dx + dy * dy;
                        float t = l2 > 1e-4f ? osg::clampBetween(((r.pos.x() - a.x()) * dx + (r.pos.y() - a.y()) * dy) / l2, 0.0f, 1.0f) : 0.0f;
                        float qx = a.x() + dx * t - r.pos.x(), qy = a.y() + dy * t - r.pos.y();
                        float d2 = qx * qx + qy * qy;
                        if (d2 < best && l2 > 1e-4f) { best = d2; servesEW = fabsf(dx) > fabsf(dy); }
                    }
                }
            }
            int axis = servesEW ? 1 : 0;
            if (r.kind == 5)
            {
                addLensFan(vehBatch[axis][0], r.pos, r.rot, 5.05f, ly, 0.095f,
                           osg::Vec4(0.95f, 0.10f, 0.06f, 1.0f));
                addLensFan(vehBatch[axis][1], r.pos, r.rot, 4.70f, ly, 0.095f,
                           osg::Vec4(1.0f, 0.60f, 0.06f, 1.0f));
                addLensFan(vehBatch[axis][2], r.pos, r.rot, 4.35f, ly, 0.095f,
                           osg::Vec4(0.08f, 0.85f, 0.20f, 1.0f));
            }
            else
            {
                // Pedestrian signal: top hand (don't walk), bottom walking figure.
                addLensFan(pedBatch[axis][0], r.pos, r.rot, 4.88f, ly, 0.085f,
                           osg::Vec4(1.0f, 0.32f, 0.05f, 1.0f));
                addLensFan(pedBatch[axis][1], r.pos, r.rot, 4.48f, ly, 0.085f,
                           osg::Vec4(0.92f, 0.94f, 0.90f, 1.0f));
            }
        }
    }
    static const char* stateName[3] = { "red", "amber", "green" };
    for (int a = 0; a < 2; ++a)
    {
        const char* axisName = a == 0 ? "ns" : "ew";
        for (int s = 0; s < 3; ++s)
        {
            _vehGeode[a][s] = makeGeodeFromBatch(std::string("valdrada_signal_veh_") + axisName + "_" + stateName[s],
                                                 vehBatch[a][s]);
            if (_vehGeode[a][s].valid()) _signalRoot->addChild(_vehGeode[a][s].get());
        }
        _pedGeode[a][0] = makeGeodeFromBatch(std::string("valdrada_signal_ped_") + axisName + "_hand",
                                             pedBatch[a][0]);
        _pedGeode[a][1] = makeGeodeFromBatch(std::string("valdrada_signal_ped_") + axisName + "_walk",
                                             pedBatch[a][1]);
        if (_pedGeode[a][0].valid()) _signalRoot->addChild(_pedGeode[a][0].get());
        if (_pedGeode[a][1].valid()) _signalRoot->addChild(_pedGeode[a][1].get());
    }
    OSG_NOTICE << "[Valdrada] signals: " << _signalCount << " masts -> animated lens batches" << std::endl;
}

void ValdradaTrafficSystem::updateSignals(double simTime)
{
    if (!_signalCount) return;
    double c = fmod(simTime, 40.0); if (c < 0.0) c += 40.0;
    // Cycle: NS green 0-15, amber 15-18, all-red 18-20, EW green 20-35, amber 35-38, all-red 38-40.
    int ns = c < 15.0 ? 2 : (c < 18.0 ? 1 : 0);
    int ew = (c >= 20.0 && c < 35.0) ? 2 : ((c >= 35.0 && c < 38.0) ? 1 : 0);
    static int s_lastNS = -1, s_lastEW = -1;
    if (ns != s_lastNS || ew != s_lastEW)
    {
        s_lastNS = ns; s_lastEW = ew;
        static const char* nm[3] = { "red", "amber", "green" };
        OSG_NOTICE << "[Valdrada] signals t=" << c << "s: NS=" << nm[ns] << " EW=" << nm[ew]
                   << std::endl;
    }
    for (int s = 0; s < 3; ++s)
    {
        if (_vehGeode[0][s].valid()) _vehGeode[0][s]->setNodeMask(s == ns ? 0xffffffffu : 0u);
        if (_vehGeode[1][s].valid()) _vehGeode[1][s]->setNodeMask(s == ew ? 0xffffffffu : 0u);
    }
    // Pedestrian walk parallels a green street (the crossed street is red).
    if (_pedGeode[0][0].valid()) _pedGeode[0][0]->setNodeMask(ns == 2 ? 0u : 0xffffffffu);
    if (_pedGeode[0][1].valid()) _pedGeode[0][1]->setNodeMask(ns == 2 ? 0xffffffffu : 0u);
    if (_pedGeode[1][0].valid()) _pedGeode[1][0]->setNodeMask(ew == 2 ? 0u : 0xffffffffu);
    if (_pedGeode[1][1].valid()) _pedGeode[1][1]->setNodeMask(ew == 2 ? 0xffffffffu : 0u);
}
