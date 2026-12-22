// ============================================================================ gulls (P10)
//
// Port of the reference's src/world/Gulls.js: a flock of herring gulls soaring over the bay. Each
// bird circles its own thermal with a banked turn, wing beats arriving in slow bursts (gliding in
// between) and the characteristic bent "M" wing. The reference does the whole flight in the vertex
// shader from time + per-instance parameters and does no CPU work per frame; this port keeps that
// split. Because this OSG build has no BIND_PER_INSTANCE vertex attributes, the per-bird state lives
// in two uniform arrays indexed by gl_InstanceID.
//
// Reference constants: count 18, centre (35, -10) in reference coordinates (local x is mirrored,
// so -35), spread 140 m, height 14..50 m, radius 9..24 m, speed 8..12 m/s, wingspan 1.3 m.
#ifndef TW_GULLS_INC
#define TW_GULLS_INC

#include <osg/Geometry>
#include <osg/Geode>
#include <osg/Uniform>

namespace twGulls
{
static const int MAX_GULLS = 64;
static const int COUNT = 18;
static const float WINGSPAN = 1.3f;

static osg::ref_ptr<osg::Geometry> g_geom;
static osg::ref_ptr<osg::DrawElementsUInt> g_idx;
static osg::ref_ptr<osg::Uniform> g_uA, g_uB;
// per bird: cx, cz, radius, height / phase, speed, flapSeed, dir
static float g_a[MAX_GULLS][4], g_b[MAX_GULLS][4];

// A tiny xorshift so the flock is deterministic and needs no Random123 dependency.
static unsigned int g_rng = 7u;
static float frand()
{
    g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5;
    return (float)(g_rng & 0xFFFFFF) / 16777216.0f;
}

// ~1.3 m wingspan gull, in the local Z-up frame: x = span, y = forward, z = up.
// Body: two diamonds nose-to-tail. Wings: shoulder -> elbow -> tip with a leading/trailing edge.
static void buildMesh(osg::Vec3Array* v, osg::Vec4Array* c, osg::Vec4Array* uv,
                       osg::DrawElementsUInt* idx)
{
    const osg::Vec4 white(0.92f, 0.92f, 0.90f, 1.0f);
    const osg::Vec4 grey(0.55f, 0.58f, 0.62f, 1.0f);
    const osg::Vec4 black(0.045f, 0.045f, 0.05f, 1.0f);
    const osg::Vec4 bill(0.85f, 0.70f, 0.20f, 1.0f);
    // (x lateral, y forward, z up, colour, side, span)
    struct V { float x, y, z; osg::Vec4 col; float side, span; };
    std::vector<V> verts;
    auto add = [&](float x, float y, float z, const osg::Vec4& col, float side, float span)
    {
        V q; q.x = x; q.y = y; q.z = z; q.col = col; q.side = side; q.span = span;
        verts.push_back(q);
        return (unsigned int)(verts.size() - 1);
    };
    // body: nose (yellow bill) at +y, tail at -y
    const unsigned nose = add(0.0f, 0.26f, 0.012f, bill, 0.0f, 0.0f);
    const unsigned tail = add(0.0f, -0.24f, 0.0f, white, 0.0f, 0.0f);
    const unsigned lt = add(-0.045f, 0.02f, 0.030f, white, 0.0f, 0.0f);
    const unsigned rt = add(0.045f, 0.02f, 0.030f, white, 0.0f, 0.0f);
    const unsigned lb = add(-0.040f, 0.02f, -0.030f, white, 0.0f, 0.0f);
    const unsigned rb = add(0.040f, 0.02f, -0.030f, white, 0.0f, 0.0f);
    unsigned i0[8][3] = {
        { nose, rt, lt }, { nose, lb, rb }, { nose, lt, lb }, { nose, rb, rt },
        { tail, lt, rt }, { tail, rb, lb }, { tail, lb, lt }, { tail, rt, rb } };
    for (int i = 0; i < 8; ++i) { idx->push_back(i0[i][0]); idx->push_back(i0[i][1]); idx->push_back(i0[i][2]); }

    // wings: the leading edge dips (the "M"); outer third is black
    for (int s = -1; s <= 1; s += 2)
    {
        const float fs = (float)s;
        const unsigned ls = add(fs * 0.040f, 0.070f, 0.020f, grey, fs, 0.0f);
        const unsigned ts = add(fs * 0.040f, -0.080f, 0.020f, grey, fs, 0.0f);
        const unsigned le = add(fs * 0.320f, 0.050f, 0.050f, grey, fs, 0.5f);
        const unsigned te = add(fs * 0.320f, -0.090f, 0.050f, grey, fs, 0.5f);
        const unsigned tip = add(fs * 0.660f, -0.060f, 0.0f, black, fs, 1.0f);
        const unsigned tt = add(fs * 0.550f, -0.100f, 0.010f, black, fs, 0.85f);
        if (s > 0)
        {
            unsigned w[4][3] = { { ls, le, ts }, { ts, le, te }, { le, tip, te }, { te, tip, tt } };
            for (int i = 0; i < 4; ++i)
            { idx->push_back(w[i][0]); idx->push_back(w[i][1]); idx->push_back(w[i][2]); }
        }
        else
        {
            unsigned w[4][3] = { { ls, ts, le }, { ts, te, le }, { le, te, tip }, { te, tt, tip } };
            for (int i = 0; i < 4; ++i)
            { idx->push_back(w[i][0]); idx->push_back(w[i][1]); idx->push_back(w[i][2]); }
        }
    }
    for (size_t i = 0; i < verts.size(); ++i)
    {
        v->push_back(osg::Vec3(verts[i].x, verts[i].y, verts[i].z));
        c->push_back(verts[i].col);
        uv->push_back(osg::Vec4(verts[i].side, verts[i].span, 0.0f, 0.0f));
    }
}

static void create(osg::Group* parent)
{
    if (!parent) return;
    if (!tw_tune::g_v.showGulls) return;
    g_rng = 7u;
    for (int i = 0; i < COUNT; ++i)
    {
        g_a[i][0] = twWorldX(35.0f) + (frand() - 0.5f) * 140.0f;
        g_a[i][1] = -10.0f + (frand() - 0.5f) * 140.0f * 0.8f;
        g_a[i][2] = 9.0f + frand() * 24.0f;          // turn radius
        g_a[i][3] = 14.0f + frand() * 36.0f;         // height above the sea
        g_b[i][0] = frand() * 6.2831853f;            // phase
        g_b[i][1] = 8.0f + frand() * 4.0f;           // speed
        g_b[i][2] = frand() * 100.0f;                // flap seed
        g_b[i][3] = (frand() < 0.5f) ? -1.0f : 1.0f; // turn direction
    }

    osg::ref_ptr<osg::Vec3Array> v = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec4Array> c = new osg::Vec4Array;
    osg::ref_ptr<osg::Vec4Array> uv = new osg::Vec4Array;
    g_idx = new osg::DrawElementsUInt(GL_TRIANGLES);
    buildMesh(v.get(), c.get(), uv.get(), g_idx.get());
    g_idx->setNumInstances(COUNT);

    osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
    geom->setUseDisplayList(false);
    geom->setUseVertexBufferObjects(true);
    geom->setVertexArray(v.get());
    geom->setColorArray(c.get(), osg::Array::BIND_PER_VERTEX);
    geom->setTexCoordArray(0, uv.get());
    geom->addPrimitiveSet(g_idx.get());
    twSetGeometryCullingActive(geom, false);
    g_geom = geom;

    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->setName("Tidewater_Gulls");
    geode->addDrawable(geom.get());
    osg::Program* p = createProgram("gull.vert", "gull.frag");
    osg::StateSet* ss = geode->getOrCreateStateSet();
    if (p) ss->setAttributeAndModes(p, osg::StateAttribute::ON);
    applyCommonUniforms(ss);
    ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    g_uA = new osg::Uniform(osg::Uniform::FLOAT_VEC4, "aInst", MAX_GULLS);
    g_uB = new osg::Uniform(osg::Uniform::FLOAT_VEC4, "bInst", MAX_GULLS);
    for (int i = 0; i < MAX_GULLS; ++i)
    {
        g_uA->setElement(i, osg::Vec4(g_a[i][0], g_a[i][1], g_a[i][2], g_a[i][3]));
        g_uB->setElement(i, osg::Vec4(g_b[i][0], g_b[i][1], g_b[i][2], g_b[i][3]));
    }
    ss->addUniform(g_uA.get());
    ss->addUniform(g_uB.get());
    // TW_GULL_BIG: draw the flock 8x size (a debug switch for "is it drawn at all"). Live:
    // the panel's 海鸥放大 toggle writes g_v.gullBig and apply() pushes this every frame.
    tw_tune::u_gullScale = new osg::Uniform("gullScale", tw_tune::g_v.gullBig ? 8.0f : 1.0f);
    ss->addUniform(tw_tune::u_gullScale.get());
    if (std::getenv("TW_GULL_LOW"))
        for (int i = 0; i < COUNT; ++i)
        {
            g_a[i][0] = -15.0f + (frand() - 0.5f) * 40.0f;
            g_a[i][1] = -30.0f + (frand() - 0.5f) * 30.0f;
            g_a[i][3] = 6.0f + frand() * 8.0f;
            g_uA->setElement(i, osg::Vec4(g_a[i][0], g_a[i][1], g_a[i][2], g_a[i][3]));
        }
    parent->addChild(geode.get());
    OSG_NOTICE << "[Tidewater] P10 gulls: " << COUNT << " birds, " << v->size()
               << " verts, one instanced draw (uniform-array state)" << std::endl;
}

// The flight is entirely in gull.vert; the CPU only needs the per-bird matrices uploaded once.
static void step(float time)
{
    (void)time;
}
static bool active() { return g_uA.valid(); }

// Position of bird i at scene time t, for the round's on-screen count. Same formula as gull.vert.
static void getPos(int i, float t, float out[3], float& size)
{
    const float R = g_a[i][2], dir = g_b[i][3];
    const float th = g_b[i][0] + t * g_b[i][1] / R * dir;
    out[0] = g_a[i][0] + std::cos(th) * R;
    out[1] = g_a[i][1] + std::sin(th) * R;
    out[2] = g_a[i][3] + std::sin(th * 2.0f + g_b[i][2]) * 3.0f;
    size = WINGSPAN;
}
static int count() { return COUNT; }
static void logGulls(FILE* f, float t)
{
    if (!f) return;
    fprintf(f, "# gulls at t=%.2f (local frame)\n", t);
    for (int i = 0; i < COUNT; ++i)
    {
        float p[3], s = 0.0f;
        getPos(i, t, p, s);
        fprintf(f, "gull,%d,%.2f,%.2f,%.2f,%.2f,%.2f\n", i, p[0], p[1], p[2], s, g_b[i][1]);
    }
}

} // namespace twGulls
#endif
