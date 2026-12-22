#include "valdrada_trains.h"
#include "valdrada_kit.h"
#include <pipeline/Pipeline.h>
#include <picojson.h>
#include <osg/Geometry>
#include <osg/Notify>
#include <osg/StateSet>
#include <cmath>
#include <fstream>
#include <iterator>

namespace
{
    static double jnum(const picojson::value& v, const char* key, double def = 0.0)
    {
        if (!v.is<picojson::object>() || !v.contains(key)) return def;
        const picojson::value& x = v.get(key);
        return x.is<double>() ? x.get<double>() : def;
    }
    static std::string jstr(const picojson::value& v, const char* key)
    {
        if (!v.is<picojson::object>() || !v.contains(key)) return std::string();
        const picojson::value& x = v.get(key);
        return x.is<std::string>() ? x.get<std::string>() : std::string();
    }

    static void addBox(valdrada::Batch& b, const osg::Vec3& c, const osg::Vec3& size,
                       const osg::Vec4& col)
    {
        osg::Vec3 h = size * 0.5f;
        osg::Vec3 p[8] = {
            osg::Vec3(c.x()-h.x(), c.y()-h.y(), c.z()-h.z()), osg::Vec3(c.x()+h.x(), c.y()-h.y(), c.z()-h.z()),
            osg::Vec3(c.x()+h.x(), c.y()+h.y(), c.z()-h.z()), osg::Vec3(c.x()-h.x(), c.y()+h.y(), c.z()-h.z()),
            osg::Vec3(c.x()-h.x(), c.y()-h.y(), c.z()+h.z()), osg::Vec3(c.x()+h.x(), c.y()-h.y(), c.z()+h.z()),
            osg::Vec3(c.x()+h.x(), c.y()+h.y(), c.z()+h.z()), osg::Vec3(c.x()-h.x(), c.y()+h.y(), c.z()+h.z())
        };
        static const int f[6][4] = { {0,1,2,3}, {4,5,6,7}, {0,1,5,4}, {1,2,6,5}, {2,3,7,6}, {3,0,4,7} };
        static const osg::Vec3 n[6] = {
            osg::Vec3(0,0,-1), osg::Vec3(0,0,1), osg::Vec3(0,-1,0),
            osg::Vec3(1,0,0), osg::Vec3(0,1,0), osg::Vec3(-1,0,0)
        };
        for (int k = 0; k < 6; ++k)
        {
            const osg::Vec3& a = p[f[k][0]], &bb = p[f[k][1]], &cc = p[f[k][2]], &d = p[f[k][3]];
            b.tri(a, bb, cc, n[k], col);
            b.tri(a, cc, d, n[k], col);
        }
    }

    static std::vector<osg::Vec3> smoothPolyline(const std::vector<osg::Vec3>& in, float step)
    {
        if (in.size() < 2) return in;
        std::vector<osg::Vec3> out;
        for (size_t i = 0; i + 1 < in.size(); ++i)
        {
            const osg::Vec3& p0 = in[i > 0 ? i - 1 : i];
            const osg::Vec3& p1 = in[i];
            const osg::Vec3& p2 = in[i + 1];
            const osg::Vec3& p3 = in[(i + 2 < in.size()) ? i + 2 : i + 1];
            float len = (float)(p2 - p1).length();
            int n = osg::maximum(1, (int)ceilf(len / step));
            for (int k = 0; k < n; ++k)
            {
                float t = (float)k / (float)n, t2 = t * t, t3 = t2 * t;
                auto f = [&](const osg::Vec3& a, const osg::Vec3& b, const osg::Vec3& c, const osg::Vec3& d)
                {
                    return (b * 2.0f + (c - a) * t + (a * 2.0f - b * 5.0f + c * 4.0f - d) * t2
                            + (b * 3.0f - a - c * 3.0f + d) * t3) * 0.5f;
                };
                osg::Vec3 q = f(p0, p1, p2, p3);
                q.z() = p1.z() + (p2.z() - p1.z()) * t;
                out.push_back(q);
            }
        }
        out.push_back(in.back());
        return out;
    }
}

void ValdradaTrainSystem::Path::rebuild()
{
    cum.resize(pts.size());
    if (pts.empty()) { length = 0.0f; return; }
    cum[0] = 0.0f;
    for (size_t i = 1; i < pts.size(); ++i)
        cum[i] = cum[i - 1] + (float)(pts[i] - pts[i - 1]).length();
    length = cum.back();
}

bool ValdradaTrainSystem::Path::sample(float s, osg::Vec3& pos, osg::Vec2& dir) const
{
    if (pts.size() < 2) return false;
    s = osg::clampBetween(s, 0.0f, length);
    size_t lo = 0, hi = cum.size() - 1;
    while (hi - lo > 1)
    {
        size_t mid = (lo + hi) / 2;
        if (cum[mid] <= s) lo = mid; else hi = mid;
    }
    float seg = cum[hi] - cum[lo];
    float t = seg > 1e-5f ? (s - cum[lo]) / seg : 0.0f;
    pos = pts[lo] + (pts[hi] - pts[lo]) * t;
    osg::Vec3 d = pts[hi] - pts[lo];
    float dl = (float)sqrt(d.x() * d.x() + d.y() * d.y());
    if (dl > 1e-5f) dir.set(d.x() / dl, d.y() / dl);
    else dir.set(0.0f, 1.0f);
    return true;
}

ValdradaTrainSystem::ValdradaTrainSystem(const std::string& elevatedFile)
{
    _root = new osg::Group;
    _root->setName("valdrada_trains");
    osgVerse::Pipeline::setPipelineMask(*_root, DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK,
        osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
    _carGeom = buildCarGeometry();
    if (_carGeom.valid()) loadTracks(elevatedFile);
}

ValdradaTrainSystem::~ValdradaTrainSystem() {}

osg::Geometry* ValdradaTrainSystem::buildCarGeometry()
{
    // R62A dimensions: 15.56 m long, 2.62 m wide, 3.62 m high, rail-top origin.
    const float L = 15.56f, W = 2.62f, H = 3.62f;
    valdrada::Batch b;
    osg::Vec4 body = valdrada::col(0.64f, 0.66f, 0.69f);
    osg::Vec4 bodyDark = valdrada::col(0.50f, 0.52f, 0.55f);
    osg::Vec4 roof = valdrada::col(0.44f, 0.46f, 0.48f);
    osg::Vec4 glass = valdrada::col(0.07f, 0.09f, 0.12f);
    osg::Vec4 doors = valdrada::col(0.40f, 0.42f, 0.45f);
    osg::Vec4 dark = valdrada::col(0.10f, 0.10f, 0.11f);
    osg::Vec4 stripe = valdrada::col(0.82f, 0.68f, 0.10f);
    osg::Vec4 red = valdrada::col(0.62f, 0.10f, 0.08f);

    // car body shell
    addBox(b, osg::Vec3(0, 0, 2.26f), osg::Vec3(W, L - 0.30f, H - 1.11f - 0.10f), body);
    addBox(b, osg::Vec3(0, 0, 3.44f), osg::Vec3(W - 0.22f, L - 0.55f, 0.28f), roof);
    addBox(b, osg::Vec3(0, 0, 1.10f), osg::Vec3(W - 0.05f, L - 0.15f, 0.22f), bodyDark);
    // window band on both sides
    for (int s = -1; s <= 1; s += 2)
    {
        addBox(b, osg::Vec3(s * (W * 0.5f + 0.005f), 0, 2.36f),
               osg::Vec3(0.027f, L - 1.2f, 0.78f), glass);
        // thin belt stripe above the windows
        addBox(b, osg::Vec3(s * (W * 0.5f + 0.008f), 0, 2.82f),
               osg::Vec3(0.030f, L - 0.7f, 0.07f), stripe);
        // doors: three per side (R62A has three 50 in double doors)
        const float doorY[3] = { -5.1f, 0.0f, 5.1f };
        for (int di = 0; di < 3; ++di)
        {
            addBox(b, osg::Vec3(s * (W * 0.5f + 0.018f), doorY[di], 2.20f),
                   osg::Vec3(0.034f, 1.25f, 2.00f), doors);
            addBox(b, osg::Vec3(s * (W * 0.5f + 0.036f), doorY[di], 2.48f),
                   osg::Vec3(0.036f, 1.05f, 0.62f), glass);
        }
    }
    // end faces: windscreen + small marker lights
    for (int e = -1; e <= 1; e += 2)
    {
        float ey = e * (L * 0.5f - 0.16f);
        addBox(b, osg::Vec3(0, ey, 2.50f), osg::Vec3(W - 0.55f, 0.03f, 0.72f), glass);
        addBox(b, osg::Vec3(-0.75f, ey + e * 0.01f, 1.55f), osg::Vec3(0.22f, 0.04f, 0.14f), red);
        addBox(b, osg::Vec3(0.75f, ey + e * 0.01f, 1.55f), osg::Vec3(0.22f, 0.04f, 0.14f), red);
    }
    // underframe, bogies and roof AC
    addBox(b, osg::Vec3(0, 0, 0.72f), osg::Vec3(W - 0.45f, L - 0.9f, 0.42f), dark);
    for (int by = -1; by <= 1; by += 2)
    {
        addBox(b, osg::Vec3(0, by * 5.35f, 0.42f), osg::Vec3(W - 0.25f, 2.25f, 0.55f), dark);
        addBox(b, osg::Vec3(0, by * 5.35f, 3.68f), osg::Vec3(W - 0.85f, 1.9f, 0.12f), bodyDark);
    }
    osg::Geometry* geom = b.finish();
    if (geom) geom->setName("valdrada_train_car");
    return geom;
}

bool ValdradaTrainSystem::loadTracks(const std::string& elevatedFile)
{
    std::ifstream in(elevatedFile.c_str());
    if (!in) return false;
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (content.empty()) return false;
    picojson::value root; std::string err;
    picojson::parse(root, content.begin(), content.end(), &err);
    if (!err.empty() || !root.is<picojson::object>() || !root.contains("tracks")) return false;
    const picojson::array& tracks = root.get("tracks").get<picojson::array>();
    struct TrackCand { std::string name; std::vector<osg::Vec3> pts; float length; };
    std::vector<TrackCand> cands;
    for (size_t i = 0; i < tracks.size(); ++i)
    {
        const picojson::value& t = tracks[i];
        if (!t.is<picojson::object>()) continue;
        std::string name = jstr(t, "name");
        if (name.find("IRT Broadway") == std::string::npos) continue;
        if (!t.contains("pts") || !t.get("pts").is<picojson::array>()) continue;
        const picojson::array& pa = t.get("pts").get<picojson::array>();
        if (pa.size() < 2) continue;
        TrackCand tc; tc.name = name; tc.length = 0.0f;
        for (size_t k = 0; k < pa.size(); ++k)
        {
            if (!pa[k].is<picojson::array>()) continue;
            const picojson::array& p = pa[k].get<picojson::array>();
            if (p.size() < 3 || !p[0].is<double>() || !p[1].is<double>() || !p[2].is<double>()) continue;
            // elevated.json: [x, up, south] -> world (x, -south, up)
            tc.pts.push_back(osg::Vec3((float)p[0].get<double>(), (float)(-p[2].get<double>()),
                                       (float)p[1].get<double>()));
        }
        if (tc.pts.size() < 2) continue;
        for (size_t k = 1; k < tc.pts.size(); ++k)
            tc.length += (float)(tc.pts[k] - tc.pts[k - 1]).length();
        cands.push_back(tc);
    }
    if (cands.empty())
    {
        OSG_NOTICE << "[Valdrada] trains: no IRT Broadway elevated tracks in " << elevatedFile << std::endl;
        return false;
    }
    // Build two consists on the two separate viaduct tracks (longest first);
    // if fewer tracks exist, reuse the longest in the opposite direction.
    const float carLen = 15.56f, gap = 0.35f;
    const int carsPerTrain = 6;
    osg::StateSet* ss = _carGeom->getOrCreateStateSet();
    ss->setTextureAttributeAndModes(3, valdrada::makeMaterialTexture(0.45f, 0.45f), osg::StateAttribute::ON);
    // Add a dedicated geode template per car (shared geometry, per-car transform).
    int numTrains = osg::minimum(2, (int)cands.size());
    for (int ti = 0; ti < numTrains; ++ti)
    {
        const TrackCand& tc = cands[ti];
        std::vector<osg::Vec3> raw = tc.pts;
        if (ti == 1) std::reverse(raw.begin(), raw.end());
        Train tr;
        tr.path.pts = smoothPolyline(raw, 4.0f);
        tr.path.rebuild();
        if (tr.path.length < 40.0f) continue;
        tr.firstCar = (int)_cars.size();
        tr.carCount = carsPerTrain;
        tr.carLength = carLen; tr.gap = gap;
        tr.speed = 11.0f;
        // Start with the consist straddling the middle of the modelled viaduct.
        tr.s = tr.path.length * 0.5f + carsPerTrain * (carLen + gap) * 0.5f;
        if (ti == 1) tr.s = tr.path.length * 0.42f + carsPerTrain * (carLen + gap) * 0.5f;
        for (int c = 0; c < carsPerTrain; ++c)
        {
            osg::ref_ptr<osg::MatrixTransform> mt = new osg::MatrixTransform;
            mt->setName("valdrada_train_car_mt");
            osg::Geode* g = new osg::Geode;
            g->setName("valdrada_train_car_geode");
            g->addDrawable(_carGeom.get());
            g->setStateSet(ss);
            mt->addChild(g);
            mt->setNodeMask(0);
            _cars.push_back(mt);
            _root->addChild(mt.get());
        }
        _trains.push_back(tr);
    }
    for (size_t i = 0; i < _trains.size(); ++i)
        for (int c = 0; c < _trains[i].carCount; ++c)
            placeCar(_trains[i].firstCar + c, _trains[i], _trains[i].s - c * (_trains[i].carLength + _trains[i].gap));
    OSG_NOTICE << "[Valdrada] trains: " << _trains.size() << " consists, " << _cars.size()
               << " cars" << std::endl;
    return !_trains.empty();
}

void ValdradaTrainSystem::placeCar(int carIndex, const Train& tr, float s)
{
    if (carIndex < 0 || carIndex >= (int)_cars.size()) return;
    osg::MatrixTransform* mt = _cars[carIndex].get();
    if (!mt) return;
    if (s < 0.0f || s > tr.path.length)
    {
        mt->setNodeMask(0);
        return;
    }
    osg::Vec3 pos; osg::Vec2 dir;
    if (!tr.path.sample(s, pos, dir)) { mt->setNodeMask(0); return; }
    float yaw = atan2f(-dir.x(), dir.y());
    osg::Matrix world = osg::Matrix::rotate(yaw, osg::Z_AXIS)
                      * osg::Matrix::translate(pos.x(), pos.y(), pos.z());
    mt->setMatrix(world);
    mt->setNodeMask(0xffffffffu);
}

void ValdradaTrainSystem::update(double dt)
{
    dt = osg::clampBetween(dt, 0.0, 0.1);
    for (size_t ti = 0; ti < _trains.size(); ++ti)
    {
        Train& tr = _trains[ti];
        tr.s += tr.speed * (float)dt;
        float trainSpan = tr.carCount * (tr.carLength + tr.gap);
        if (tr.s - trainSpan > tr.path.length + 40.0f)
            tr.s = -40.0f;   // loop back off the far end of the modelled viaduct
        for (int c = 0; c < tr.carCount; ++c)
            placeCar(tr.firstCar + c, tr, tr.s - c * (tr.carLength + tr.gap));
    }
}
