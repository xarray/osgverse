// ============================================================================ M2: air motes
//
// Port of the reference's src/fx/AirMotes.js: 3000 quads in a 12 m box wrapping around the camera --
// dust / pollen over the land, fine salt aerosol near the surf and over the sea, 48 seed tufts and
// 4 swarms of 12 gnats over the vegetation. Positions are procedural (hash of the instance index),
// drift with the wind (wrapped to the box) plus a slow two-octave swirl; the gnats hold station in
// their swarm home and dart in loops. Each speck is lit per particle through a Henyey-Greenstein
// forward-scattering phase (so they light up when backlit against a dark background) and drawn at
// least ~1.2 px wide with its opacity scaled by the real particle's coverage.
//
// Same structure as snow.inc: one instanced quad set, procedural in the vertex shader, the only
// per-frame CPU work is a handful of uniforms. Differences from the reference: no per-particle
// shadow-cascade / cloud visibility lookup (the reference's sunShadowCascadeHard + cloudsShadow +
// terrainSunShadowAt per mote; at 3000 particles the cloud march alone would cost more than the
// rest of the life layer), so motes in shade stay a little brighter than the reference's; the
// terrain height is sampled once per frame at the camera (the box is only 12 m across) rather than
// per particle.
#ifndef TW_AIRMOTES_INC
#define TW_AIRMOTES_INC

#include <osg/Geometry>
#include <osg/Geode>

namespace twAirMotes
{
static const int COUNT = 3000;

struct Ctx
{
    osg::ref_ptr<osg::Geode> geode;
    osg::ref_ptr<osg::Geometry> geo;
    osg::ref_ptr<osg::Vec3Array> corners;
    osg::ref_ptr<osg::Vec3Array> seeds;
    osg::ref_ptr<osg::Uniform> uCam, uEle, uP11, uResY, uWind, uInt;
    bool ready = false;
};
static Ctx g_m;
static bool g_forceOff = false;

static osg::Node* create(osg::Group* parent)
{
    if (std::getenv("TW_NOMOTES")) { OSG_NOTICE << "[Tidewater] air motes: TW_NOMOTES=1" << std::endl; return NULL; }
    g_m.corners = new osg::Vec3Array;
    g_m.seeds = new osg::Vec3Array;
    g_m.corners->resize((size_t)COUNT * 4);
    g_m.seeds->resize((size_t)COUNT * 4);
    static const float CO[4][2] = { { -1.0f, -1.0f }, { 1.0f, -1.0f }, { 1.0f, 1.0f }, { -1.0f, 1.0f } };
    for (int i = 0; i < COUNT; ++i)
        for (int k = 0; k < 4; ++k)
        {
            (*g_m.corners)[(size_t)i * 4 + k].set(CO[k][0], CO[k][1], 0.0f);
            (*g_m.seeds)[(size_t)i * 4 + k].set((float)i + 0.5f, CO[k][0], CO[k][1]);
        }
    osg::ref_ptr<osg::DrawElementsUInt> idx = new osg::DrawElementsUInt(GL_TRIANGLES);
    idx->reserve((size_t)COUNT * 6);
    for (int i = 0; i < COUNT; ++i)
    {
        const unsigned int b = (unsigned int)i * 4;
        idx->push_back(b + 0); idx->push_back(b + 1); idx->push_back(b + 2);
        idx->push_back(b + 0); idx->push_back(b + 2); idx->push_back(b + 3);
    }
    g_m.geo = new osg::Geometry;
    g_m.geo->setUseDisplayList(false);
    g_m.geo->setUseVertexBufferObjects(false);
    g_m.geo->setVertexArray(g_m.corners.get());
    g_m.geo->setVertexAttribArray(4, g_m.seeds.get(), osg::Array::BIND_PER_VERTEX);
    g_m.geo->addPrimitiveSet(idx.get());
    twSetGeometryCullingActive(g_m.geo, false);

    g_m.geode = new osg::Geode;
    g_m.geode->setName("TwAirMotes");
    g_m.geode->addDrawable(g_m.geo.get());
    g_m.geode->setCullingActive(false);
    osg::StateSet* ss = g_m.geode->getOrCreateStateSet();
    osg::Program* program = createProgram("airmotes.vert", "airmotes.frag");
    if (program)
    {
        program->addBindAttribLocation("aMote", 4);
        ss->setAttributeAndModes(program, osg::StateAttribute::ON);
    }
    applyCommonUniforms(ss);
    g_m.uCam = new osg::Uniform("moteCamPos", osg::Vec3(0, 0, 0));
    g_m.uCam->setDataVariance(osg::Object::DYNAMIC);
    g_m.uEle = new osg::Uniform("moteEle", 0.0f);
    g_m.uEle->setDataVariance(osg::Object::DYNAMIC);
    g_m.uP11 = new osg::Uniform("moteP11", 1.0f);
    g_m.uResY = new osg::Uniform("moteResY", 1267.0f);
    g_m.uWind = new osg::Uniform("moteWind", osg::Vec4(1.0f, 0.0f, 0.7f, 0.0f));
    g_m.uInt = new osg::Uniform("moteIntensity", 1.0f);
    ss->addUniform(g_m.uCam.get());
    ss->addUniform(g_m.uEle.get());
    ss->addUniform(g_m.uP11.get());
    ss->addUniform(g_m.uResY.get());
    ss->addUniform(g_m.uWind.get());
    ss->addUniform(g_m.uInt.get());
    ss->addUniform(new osg::Uniform("moteBox", 12.0f));
    ss->setMode(GL_BLEND, osg::StateAttribute::ON);
    ss->setAttributeAndModes(new osg::BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA));
    ss->setMode(GL_DEPTH_TEST, osg::StateAttribute::ON);
    ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    ss->setRenderBinDetails(21, "RenderBin");
    g_m.geode->setNodeMask(0);
    parent->addChild(g_m.geode.get());
    g_m.ready = true;
    OSG_NOTICE << "[Tidewater] air motes: " << COUNT << " quads (2904 motes, 48 seeds, 48 gnats), 12 m box"
               << std::endl;
    return g_m.geode.get();
}

// eye in local world; groundH = terrain height at the eye (m above sea, can be negative at sea);
// p11 = projection(1,1); resY = render height in pixels.
static void update(const osg::Vec3& eye, float level, float groundH, float p11, float resY)
{
    if (!g_m.ready) return;
    const bool visible = eye.z() > level + 0.05f;
    g_m.geode->setNodeMask(visible ? 0xffffffffu : 0u);
    if (!visible) return;
    g_m.uCam->set(eye);
    g_m.uEle->set(groundH);
    g_m.uP11->set(p11);
    g_m.uResY->set(resY);
    const float a = tw_tune::g_v.windDir * (float)M_PI / 180.0f;
    const float w = std::max(tw_tune::g_v.wind * 0.1f, 0.03f);
    g_m.uWind->set(osg::Vec4(std::cos(a), std::sin(a), w, 0.0f));
}

} // namespace twAirMotes
#endif
