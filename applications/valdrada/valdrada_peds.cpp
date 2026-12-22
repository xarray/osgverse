#include "valdrada_peds.h"
#include "valdrada_kit.h"
#include "ctl1/Ctl1RoadGraph.h"
#include <pipeline/Pipeline.h>
#include <osg/Notify>
#include <osg/io_utils>
#include <osg/PrimitiveSet>
#include <osg/Texture2D>
#include <cmath>

namespace
{
    enum
    {
        P_STATIC = 0,
        P_THIGH_L, P_THIGH_R,
        P_SHIN_L, P_SHIN_R,
        P_UARM_L, P_UARM_R,
        P_FARM_L, P_FARM_R
    };

    struct Pal
    {
        osg::Vec4 shirt, pants, skin, hair, shoes, bag;
    };

    static unsigned int nextRnd(unsigned int& x)
    { x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }
    static float randF(unsigned int& x)
    { nextRnd(x); return (float)((x >> 8) & 0xffffffu) / 16777216.0f; }

    static osg::Vec4 scaled(float r, float g, float b)
    { const float k = 0.82f; return osg::Vec4(r * k, g * k, b * k, 1.0f); }

    static Pal makePalette(unsigned int& rng)
    {
        static const float shirts[][3] = {
            {0.15f, 0.21f, 0.34f}, {0.12f, 0.12f, 0.13f}, {0.55f, 0.15f, 0.13f},
            {0.42f, 0.44f, 0.46f}, {0.70f, 0.70f, 0.66f}, {0.18f, 0.32f, 0.24f},
            {0.55f, 0.45f, 0.32f}, {0.62f, 0.50f, 0.15f}, {0.35f, 0.22f, 0.36f},
            {0.23f, 0.43f, 0.50f}
        };
        static const float pants[][3] = {
            {0.15f, 0.18f, 0.25f}, {0.14f, 0.14f, 0.15f}, {0.42f, 0.36f, 0.26f},
            {0.20f, 0.28f, 0.40f}, {0.32f, 0.30f, 0.28f}
        };
        static const float skins[][3] = {
            {0.78f, 0.60f, 0.48f}, {0.62f, 0.44f, 0.32f}, {0.36f, 0.24f, 0.17f}
        };
        static const float hairs[][3] = {
            {0.07f, 0.06f, 0.06f}, {0.23f, 0.15f, 0.10f}, {0.42f, 0.40f, 0.38f},
            {0.58f, 0.46f, 0.28f}
        };
        Pal p;
        int si = (int)(randF(rng) * 10.0f) % 10;
        int pi = (int)(randF(rng) * 5.0f) % 5;
        int ki = (int)(randF(rng) * 3.0f) % 3;
        int hi = (int)(randF(rng) * 4.0f) % 4;
        p.shirt = scaled(shirts[si][0], shirts[si][1], shirts[si][2]);
        p.pants = scaled(pants[pi][0], pants[pi][1], pants[pi][2]);
        p.skin = scaled(skins[ki][0], skins[ki][1], skins[ki][2]);
        p.hair = scaled(hairs[hi][0], hairs[hi][1], hairs[hi][2]);
        p.shoes = scaled(0.10f, 0.10f, 0.11f);
        p.bag = scaled(0.16f, 0.13f, 0.11f);
        return p;
    }

    struct Builder
    {
        std::vector<ValdradaPedestrianSystem::PedVertex>& v;
        explicit Builder(std::vector<ValdradaPedestrianSystem::PedVertex>& o) : v(o) {}
        void tri(const osg::Vec3& a, const osg::Vec3& b, const osg::Vec3& c, const osg::Vec3& n,
                 int part)
        {
            osg::Vec3 cr = (b - a) ^ (c - a);
            if (cr.length2() < 1e-12f) return;
            osg::Vec3 bb = b, cc = c;
            if (cr * n < 0.0f) { bb = c; cc = b; }
            ValdradaPedestrianSystem::PedVertex p;
            p.basePos = a; p.baseNorm = n; p.part = (unsigned char)part; v.push_back(p);
            p.basePos = bb; v.push_back(p);
            p.basePos = cc; v.push_back(p);
        }
        void box(const osg::Vec3& c, const osg::Vec3& size, const osg::Vec4& col, int part,
                 std::vector<osg::Vec4>& colors)
        {
            osg::Vec3 h = size * 0.5f;
            osg::Vec3 P[8] = {
                osg::Vec3(-1,-1,-1), osg::Vec3(1,-1,-1), osg::Vec3(1,1,-1), osg::Vec3(-1,1,-1),
                osg::Vec3(-1,-1,1), osg::Vec3(1,-1,1), osg::Vec3(1,1,1), osg::Vec3(-1,1,1)
            };
            for (int i = 0; i < 8; ++i) P[i] = c + osg::Vec3(P[i].x() * h.x(), P[i].y() * h.y(), P[i].z() * h.z());
            static const int faces[6][4] = {
                {0,1,5,4}, // -y
                {2,3,7,6}, // +y
                {0,4,7,3}, // -x
                {1,2,6,5}, // +x
                {3,7,6,2}, // +z
                {0,1,2,3}  // -z
            };
            static const osg::Vec3 norms[6] = {
                osg::Vec3(0,-1,0), osg::Vec3(0,1,0), osg::Vec3(-1,0,0),
                osg::Vec3(1,0,0), osg::Vec3(0,0,1), osg::Vec3(0,0,-1)
            };
            size_t before = v.size();
            for (int f = 0; f < 6; ++f)
            {
                osg::Vec3 a = P[faces[f][0]], b = P[faces[f][1]], cc = P[faces[f][2]], d = P[faces[f][3]];
                tri(a, b, cc, norms[f], part);
                tri(a, cc, d, norms[f], part);
            }
            for (size_t i = before; i < v.size(); ++i) colors.push_back(col);
        }
        void sphere(const osg::Vec3& c, const osg::Vec3& radii, const osg::Vec4& col, int part,
                    std::vector<osg::Vec4>& colors)
        {
            const int stacks = 4, slices = 6;
            size_t before = v.size();
            for (int i = 0; i < stacks; ++i)
            {
                float t0 = (float)osg::PI * (float)i / stacks, t1 = (float)osg::PI * (float)(i + 1) / stacks;
                for (int j = 0; j < slices; ++j)
                {
                    float p0 = 2.0f * (float)osg::PI * (float)j / slices;
                    float p1 = 2.0f * (float)osg::PI * (float)(j + 1) / slices;
                    auto pt = [&](float th, float ph)
                    {
                        osg::Vec3 d(sinf(th) * cosf(ph), sinf(th) * sinf(ph), cosf(th));
                        return osg::Vec3(c.x() + d.x() * radii.x(), c.y() + d.y() * radii.y(), c.z() + d.z() * radii.z());
                    };
                    osg::Vec3 a = pt(t0, p0), b = pt(t1, p0), cc = pt(t1, p1), d = pt(t0, p1);
                    osg::Vec3 n = ((a + b + cc + d) * 0.25f - c);
                    osg::Vec3 nb(b.x() - c.x(), b.y() - c.y(), b.z() - c.z());
                    if (n.length2() < 1e-10f) n = nb;
                    if (n.length2() > 1e-10f) n.normalize(); else n.set(0, 0, 1);
                    tri(a, b, cc, n, part);
                    tri(a, cc, d, n, part);
                }
            }
            for (size_t i = before; i < v.size(); ++i) colors.push_back(col);
        }
    };

    static osg::Matrix pivotRot(const osg::Vec3& p, float angle, const osg::Vec3& axis)
    {
        return osg::Matrix::translate(-p) * osg::Matrix::rotate(angle, axis) * osg::Matrix::translate(p);
    }

static osg::Vec3 rotateNormal(const osg::Vec3& v, const osg::Matrix& m)
{
    return osg::Vec3(v.x() * m(0, 0) + v.y() * m(1, 0) + v.z() * m(2, 0),
                     v.x() * m(0, 1) + v.y() * m(1, 1) + v.z() * m(2, 1),
                     v.x() * m(0, 2) + v.y() * m(1, 2) + v.z() * m(2, 2));
}

    static float hash01(double a, double b, double c)
    {
        double s = sin(a * 12.9898 + b * 78.233 + c * 37.719) * 43758.5453;
        s -= floor(s);
        return (float)s;
    }

    static bool pedDrivable(const osgVerse::Ctl1RoadEdge& e)
    {
        return e.pts.size() >= 2 && e.rclass < 5 && e.level <= 1;
    }

    static float pedLateral(const osgVerse::Ctl1RoadEdge& e, int side)
    {
        // Just beyond the kerb line: the compiled sidewalk band is narrow on
        // Midtown blocks, so a large offset would put walkers inside facades.
        float lat = e.pedestrian ? (e.width * 0.25f + 0.25f) : (e.width * 0.5f + 0.65f);
        lat = osg::clampBetween(lat, 1.0f, 12.0f);
        return lat * side;
    }
}

ValdradaPedestrianSystem::ValdradaPedestrianSystem(int maxPeds, double spawnRadius, double despawnRadius,
                                                   bool useCrowd)
    : _maxPeds(maxPeds), _spawnRadius(spawnRadius), _despawnRadius(despawnRadius),
      _useCrowd(useCrowd), _rng(0x1234ABCDu), _activeCount(0)
{
    _root = new osg::Group;
    _root->setName("valdrada_pedestrians");
    osgVerse::Pipeline::setPipelineMask(*_root, DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK,
        osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
    buildStateSet();
}

ValdradaPedestrianSystem::~ValdradaPedestrianSystem() {}

void ValdradaPedestrianSystem::buildStateSet()
{
    _stateSet = new osg::StateSet;
    _stateSet->setTextureAttributeAndModes(
        3, valdrada::makeMaterialTexture(0.82f, 0.0f), osg::StateAttribute::ON);
}

double ValdradaPedestrianSystem::rand01()
{
    _rng = _rng * 1664525u + 1013904223u;
    return (double)((_rng >> 8) & 0xffffffu) / 16777216.0;
}

bool ValdradaPedestrianSystem::createPed(Ped& ped, double cx, double cy)
{
    unsigned int rng = _rng ^ 0x9E3779B9u;
    nextRnd(rng);
    if (_useCrowd && ValdradaCrowdLibrary::instance().ready())
    {
        ValdradaCrowdLibrary& lib = ValdradaCrowdLibrary::instance();
        int tc = lib.templateCount();
        int ti = (int)(randF(rng) * (float)tc) % tc;
        CrowdInstance inst;
        if (lib.createInstance(ti, inst, rng))
        {
            const CrowdTemplate* T = lib.getTemplate(ti);
            ped.crowd = inst;
            ped.crowdMode = true;
            ped.geom = inst.geom;   // carries the template's atlas StateSet
            ped.mt = new osg::MatrixTransform;
            ped.mt->setName("valdrada_crowd_mt");
            ped.mt->addChild(ped.geom.get());
            ped.scale = (T ? T->scale : 1.0f) * (0.96f + 0.08f * randF(rng));
            ped.speed = 1.05f + 0.65f * randF(rng);
            ped.phase = randF(rng) * 2.0f * (float)osg::PI;
            ped.active = false;
            _root->addChild(ped.mt.get());
            (void)cx; (void)cy;
            return true;
        }
    }
    ped.crowdMode = false;
    Pal pal = makePalette(rng);
    ped.verts.clear();
    std::vector<osg::Vec4> colors;
    Builder b(ped.verts);

    // torso, pelvis, neck, head, hair, backpack
    b.box(osg::Vec3(0, 0, 1.24f), osg::Vec3(0.36f, 0.22f, 0.58f), pal.shirt, P_STATIC, colors);
    b.box(osg::Vec3(0, 0, 0.95f), osg::Vec3(0.30f, 0.20f, 0.18f), pal.pants, P_STATIC, colors);
    b.box(osg::Vec3(0, 0, 1.55f), osg::Vec3(0.10f, 0.10f, 0.10f), pal.skin, P_STATIC, colors);
    b.sphere(osg::Vec3(0, 0.01f, 1.67f), osg::Vec3(0.105f, 0.12f, 0.135f), pal.skin, P_STATIC, colors);
    b.sphere(osg::Vec3(0, -0.005f, 1.705f), osg::Vec3(0.109f, 0.122f, 0.105f), pal.hair, P_STATIC, colors);
    if (randF(rng) < 0.45f)
        b.box(osg::Vec3(0, -0.17f, 1.27f), osg::Vec3(0.28f, 0.15f, 0.36f), pal.bag, P_STATIC, colors);

    for (int side = -1; side <= 1; side += 2)
    {
        float sx = 0.095f * side;
        int thighPart = side < 0 ? P_THIGH_L : P_THIGH_R;
        int shinPart = side < 0 ? P_SHIN_L : P_SHIN_R;
        int uarmPart = side < 0 ? P_UARM_L : P_UARM_R;
        int farmPart = side < 0 ? P_FARM_L : P_FARM_R;
        b.box(osg::Vec3(sx, 0, 0.73f), osg::Vec3(0.135f, 0.15f, 0.43f), pal.pants, thighPart, colors);
        b.box(osg::Vec3(sx, 0, 0.31f), osg::Vec3(0.115f, 0.13f, 0.43f), pal.pants, shinPart, colors);
        b.box(osg::Vec3(sx, 0.055f, 0.055f), osg::Vec3(0.105f, 0.25f, 0.10f), pal.shoes, shinPart, colors);
        float ax = 0.24f * side;
        b.box(osg::Vec3(ax, 0, 1.27f), osg::Vec3(0.09f, 0.10f, 0.29f), pal.shirt, uarmPart, colors);
        b.box(osg::Vec3(ax, 0, 0.99f), osg::Vec3(0.08f, 0.09f, 0.27f), pal.shirt, farmPart, colors);
        b.box(osg::Vec3(ax, 0.01f, 0.845f), osg::Vec3(0.07f, 0.09f, 0.08f), pal.skin, farmPart, colors);
    }

    size_t nv = ped.verts.size();
    ped.pos = new osg::Vec3Array(nv);
    ped.norm = new osg::Vec3Array(nv);
    osg::ref_ptr<osg::Vec4Array> col = new osg::Vec4Array(nv);
    for (size_t i = 0; i < nv; ++i)
    {
        (*ped.pos)[i] = ped.verts[i].basePos;
        (*ped.norm)[i] = ped.verts[i].baseNorm;
        (*col)[i] = i < colors.size() ? colors[i] : osg::Vec4(0.7f, 0.7f, 0.7f, 1.0f);
    }
    ped.pos->setDataVariance(osg::Object::DYNAMIC);
    ped.norm->setDataVariance(osg::Object::DYNAMIC);
    ped.geom = new osg::Geometry;
    ped.geom->setName("valdrada_ped");
    ped.geom->setVertexArray(ped.pos.get());
    ped.geom->setNormalArray(ped.norm.get(), osg::Array::BIND_PER_VERTEX);
    ped.geom->setColorArray(col.get(), osg::Array::BIND_PER_VERTEX);
    ped.geom->addPrimitiveSet(new osg::DrawArrays(GL_TRIANGLES, 0, (GLsizei)nv));
    ped.geom->setStateSet(_stateSet.get());
    ped.geom->setDataVariance(osg::Object::DYNAMIC);
    ped.geom->computeBound();
    ped.mt = new osg::MatrixTransform;
    ped.mt->setName("valdrada_ped_mt");
    ped.mt->addChild(ped.geom.get());
    ped.scale = 0.90f + 0.18f * randF(rng);
    ped.speed = 1.05f + 0.65f * randF(rng);
    ped.amp = osg::clampBetween(ped.speed / 1.35f, 0.55f, 1.15f);
    ped.phase = randF(rng) * 2.0f * (float)osg::PI;
    ped.active = false;
    _root->addChild(ped.mt.get());
    (void)cx; (void)cy;
    return true;
}

bool ValdradaPedestrianSystem::spawnPed(Ped& ped, double cx, double cy)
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
        if (!pedDrivable(e) || e.length < 8.0f || e.rclass > 4) continue;
        float d = (float)(0.1 + 0.8 * rand01()) * e.length;
        // sample point to test the spawn ring
        osg::Vec3 p0 = e.pts.front();
        osg::Vec3 p1 = e.pts.back();
        osg::Vec3 mid = p0 + (p1 - p0) * (d / osg::maximum(e.length, 0.1f));
        double dx = mid.x() - cx, dy = mid.y() - cy, d2 = dx * dx + dy * dy;
        double r0 = 8.0, r1 = _spawnRadius;
        if (d2 < r0 * r0 || d2 > r1 * r1) continue;
        int dir = rand01() < 0.5 ? 1 : -1;
        int side = rand01() < 0.5 ? 1 : -1;
        float lateral = pedLateral(e, side);
        valdrada::RoadPath leg;
        valdrada::buildEdgeLeg(leg, e, dir, lateral);
        if (leg.pts.size() < 2 || leg.length < 2.0f) continue;
        ped.path = leg;
        ped.s = osg::clampBetween(d, 0.5f, ped.path.length - 0.5f);
        ped.endNode = dir > 0 ? e.nodeB : e.nodeA;
        ped.endDir = dir; ped.side = side;
        ped.lastEdgeId = e.id;
        ped.speed = 1.05f + 0.65f * (float)rand01();
        ped.amp = osg::clampBetween(ped.speed / 1.35f, 0.55f, 1.15f);
        ped.active = true;
        osg::Vec3 pos; osg::Vec2 pdir;
        ped.path.sample(ped.s, pos, pdir);
        ped.yaw = atan2f(-pdir.x(), pdir.y());
        return true;
    }
    return false;
}

bool ValdradaPedestrianSystem::extendPed(Ped& ped, const osgVerse::Ctl1RoadGraphManager* graph,
                                         double cx, double cy)
{
    if (!graph || ped.path.pts.size() < 2) return false;
    osg::Vec3 endPos; osg::Vec2 endDir;
    ped.path.sample(ped.path.length, endPos, endDir);
    const osgVerse::Ctl1RoadNode* node = graph->findNode(ped.endNode);
    if (!node || node->out.empty()) return false;
    const std::vector<osgVerse::Ctl1RoadEdge>& edges = graph->getEdges();
    struct Cand { unsigned int id; int dir; float align; };
    std::vector<Cand> cands;
    for (size_t i = 0; i < node->out.size(); ++i)
    {
        unsigned int id = node->out[i].first; int dir = node->out[i].second;
        if (id >= edges.size()) continue;
        const osgVerse::Ctl1RoadEdge& e = edges[id];
        if (!pedDrivable(e) || e.length < 6.0f || e.rclass > 4) continue;
        if (id == ped.lastEdgeId && node->out.size() > 1) continue;
        osg::Vec3 dd = (dir > 0) ? (e.pts[1] - e.pts[0]) : (e.pts[e.pts.size() - 2] - e.pts[e.pts.size() - 1]);
        float dl = (float)sqrt(dd.x() * dd.x() + dd.y() * dd.y());
        osg::Vec2 sd = dl > 1e-5f ? osg::Vec2(dd.x() / dl, dd.y() / dl) : osg::Vec2(0.0f, 1.0f);
        Cand c; c.id = id; c.dir = dir; c.align = sd.x() * endDir.x() + sd.y() * endDir.y();
        cands.push_back(c);
    }
    if (cands.empty()) return false;
    std::vector<Cand> good;
    for (size_t i = 0; i < cands.size(); ++i)
        if (cands[i].align > -0.5f) good.push_back(cands[i]);
    const Cand& pick = (good.empty() ? cands[(size_t)(rand01() * cands.size()) % cands.size()]
                                     : good[(size_t)(rand01() * good.size()) % good.size()]);
    const osgVerse::Ctl1RoadEdge& ne = edges[pick.id];
    float oldLen = ped.path.length;
    float overshoot = osg::maximum(0.0f, ped.s - oldLen);
    float lateral = pedLateral(ne, ped.side);
    valdrada::RoadPath leg;
    valdrada::buildEdgeLeg(leg, ne, pick.dir, lateral);
    if (leg.pts.size() < 2) return false;
    osg::Vec3 l0 = leg.pts[0], l1 = leg.pts[1];
    osg::Vec3 ld3 = l1 - l0;
    float ldl = (float)sqrt(ld3.x() * ld3.x() + ld3.y() * ld3.y());
    osg::Vec2 legDir = ldl > 1e-5f ? osg::Vec2(ld3.x() / ldl, ld3.y() / ldl) : endDir;
    valdrada::RoadPath np;
    np.pts.push_back(endPos);
    valdrada::appendCubic(np.pts, endPos, endDir, l0, legDir, 6);
    for (size_t i = 1; i < leg.pts.size(); ++i) np.pts.push_back(leg.pts[i]);
    np.rebuild();
    if (np.pts.size() < 2) return false;
    ped.path = np;
    ped.s = osg::clampBetween(overshoot, 0.0f, ped.path.length - 0.01f);
    ped.endNode = pick.dir > 0 ? ne.nodeB : ne.nodeA;
    ped.endDir = pick.dir;
    ped.lastEdgeId = ne.id;
    (void)cx; (void)cy;
    return true;
}

void ValdradaPedestrianSystem::posePed(Ped& ped, double dt)
{
    if (ped.crowdMode)
    {
        ValdradaCrowdLibrary::instance().updateInstance(ped.crowd, (float)dt, ped.speed, 1.0f);
        return;
    }
    if (!ped.pos.valid() || !ped.norm.valid()) return;
    ped.phase += (float)dt * ped.speed / 1.30f * 2.0f * (float)osg::PI;
    if (ped.phase > 2.0f * (float)osg::PI) ped.phase -= 2.0f * (float)osg::PI;
    float amp = ped.amp;
    float bob = fabsf(sinf(ped.phase)) * 0.045f * amp;

    osg::Matrix m[9];
    m[P_STATIC] = osg::Matrix::identity();
    for (int side = -1; side <= 1; side += 2)
    {
        float lp = ped.phase + (side > 0 ? (float)osg::PI : 0.0f);
        float thigh = 0.55f * amp * sinf(lp);
        float knee = 0.95f * amp * osg::maximum(0.0f, sinf(lp - 1.35f));
        float arm = -0.45f * amp * sinf(lp);
        float elbow = 0.28f + 0.18f * amp * (0.5f + 0.5f * sinf(lp));
        osg::Vec3 hip(side * 0.095f, 0.0f, 0.94f), kn(side * 0.095f, 0.0f, 0.52f);
        osg::Vec3 sho(side * 0.24f, 0.0f, 1.40f), elb(side * 0.24f, 0.0f, 1.12f);
        osg::Matrix hipM = pivotRot(hip, thigh, osg::X_AXIS);
        osg::Matrix kneeM = pivotRot(kn, -knee, osg::X_AXIS);
        osg::Matrix shoM = pivotRot(sho, arm, osg::X_AXIS);
        osg::Matrix elbM = pivotRot(elb, elbow, osg::X_AXIS);
        int tp = side < 0 ? P_THIGH_L : P_THIGH_R;
        int sp = side < 0 ? P_SHIN_L : P_SHIN_R;
        int up = side < 0 ? P_UARM_L : P_UARM_R;
        int fp = side < 0 ? P_FARM_L : P_FARM_R;
        m[tp] = hipM;
        m[sp] = kneeM * hipM;
        m[up] = shoM;
        m[fp] = elbM * shoM;
    }
    size_t nv = ped.verts.size();
    for (size_t i = 0; i < nv; ++i)
    {
        const ValdradaPedestrianSystem::PedVertex& v = ped.verts[i];
        int p = (int)v.part; if (p < 0 || p > 8) p = 0;
        osg::Vec3 pos = v.basePos * m[p];
        pos.z() += bob;
        osg::Vec3 n = rotateNormal(v.baseNorm, m[p]);
        if (n.length2() > 1e-12f) n.normalize(); else n.set(0, 0, 1);
        (*ped.pos)[i] = pos;
        (*ped.norm)[i] = n;
    }
    ped.pos->dirty();
    ped.norm->dirty();
}

void ValdradaPedestrianSystem::update(double dt, double centerX, double centerY)
{
    dt = osg::clampBetween(dt, 0.0, 0.1);
    osgVerse::Ctl1RoadGraphManager* graph = osgVerse::Ctl1RoadGraphManager::instance();
    if (!_root.valid()) return;

    if (_maxPeds > 0)
    {
        int budget = 6;
        while ((int)_peds.size() < _maxPeds && budget-- > 0 && graph && graph->getEdgeCount() >= 20)
        {
            Ped p;
            if (!createPed(p, centerX, centerY)) break;
            if (!spawnPed(p, centerX, centerY))
            {
                _root->removeChild(p.mt.get());
                break;
            }
            _peds.push_back(p);
        }
        _activeCount = 0;
        for (size_t i = 0; i < _peds.size(); ++i)
        {
            Ped& ped = _peds[i];
            if (!ped.active || ped.path.pts.size() < 2)
            { if (!spawnPed(ped, centerX, centerY)) continue; }
            if (ped.s >= ped.path.length)
            {
                if (!extendPed(ped, graph, centerX, centerY))
                { spawnPed(ped, centerX, centerY); continue; }
            }
            ped.s += ped.speed * (float)dt;
            if (ped.s >= ped.path.length)
            {
                if (!extendPed(ped, graph, centerX, centerY))
                { spawnPed(ped, centerX, centerY); continue; }
            }
            osg::Vec3 pos; osg::Vec2 dir;
            if (!ped.path.sample(ped.s, pos, dir)) { spawnPed(ped, centerX, centerY); continue; }
            double dx = pos.x() - centerX, dy = pos.y() - centerY;
            if (dx * dx + dy * dy > _despawnRadius * _despawnRadius)
            { spawnPed(ped, centerX, centerY); continue; }
            ped.yaw = atan2f(-dir.x(), dir.y());
            float footZ = ped.crowdMode ? 0.02f : 0.14f;
            osg::Matrix world = osg::Matrix::scale(ped.scale, ped.scale, ped.scale)
                              * osg::Matrix::rotate(ped.yaw, osg::Z_AXIS)
                              * osg::Matrix::translate(pos.x(), pos.y(), pos.z() + footZ);
            ped.mt->setMatrix(world);
            posePed(ped, dt);
            ++_activeCount;
        }
    }
    (void)_activeCount;
}
