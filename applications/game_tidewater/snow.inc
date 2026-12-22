// ============================================================================ P14: marine snow
//
// Port of the reference's src/fx/MarineSnow.js: 12 000 suspended specks (plankton, sand grains,
// organic matter) in an 8 m box that wraps around the camera. Positions are procedural in the vertex
// shader -- a hash of the instance index, the reference's slow drift (0.05, -0.012, 0.03) m/s plus a
// tiny per-particle wander, wrapped into the camera box -- so nothing is simulated and nothing is
// rebuilt on the CPU: the only per-frame work is one uniform (the camera position).
//
// Each particle is a camera-facing quad 3-8 mm across, shrunk to nothing at the box edges and right
// in front of the lens, clipped above the mean water surface, drawn as an opaque depth-writing disc
// (the reference's LAYERS.OPAQUE) so the post pass's underwater medium attenuates every speck at its
// own distance. Only in the graph while the eye is under water, exactly like the reef and the fish.
//
// Difference from the reference: the orbital sway of the passing swell is approximated with two
// decaying sines instead of sampling the two longest FFT cascades in the vertex shader (the local
// scatter/FFT displacement texture is not bound to this material), and the camera box is centred on
// the eye's *mean* water level rather than the live query height.

#ifndef TW_SNOW_INC
#define TW_SNOW_INC

#include <osg/Geometry>
#include <osg/Geode>

namespace twSnow
{

static const int COUNT = 12000;

struct Ctx
{
    osg::ref_ptr<osg::Geode> geode;
    osg::ref_ptr<osg::Geometry> geo;
    osg::ref_ptr<osg::Vec3Array> corners;
    osg::ref_ptr<osg::Vec3Array> seeds;
    osg::ref_ptr<osg::Uniform> uCam;
    osg::ref_ptr<osg::Uniform> uLevel;
    bool ready;
    Ctx() : ready(false) {}
};
static Ctx g_s;

static osg::Node* create()
{
    g_s.corners = new osg::Vec3Array;
    g_s.seeds = new osg::Vec3Array;
    g_s.corners->resize((size_t)COUNT * 4);
    g_s.seeds->resize((size_t)COUNT * 4);
    static const float CO[4][2] = { { -0.5f, -0.5f }, { 0.5f, -0.5f }, { 0.5f, 0.5f }, { -0.5f, 0.5f } };
    for (int i = 0; i < COUNT; ++i)
    {
        for (int k = 0; k < 4; ++k)
        {
            (*g_s.corners)[(size_t)i * 4 + k].set(CO[k][0], CO[k][1], 0.0f);
            (*g_s.seeds)[(size_t)i * 4 + k].set((float)i, CO[k][0], CO[k][1]);
        }
    }
    osg::ref_ptr<osg::DrawElementsUInt> idx = new osg::DrawElementsUInt(GL_TRIANGLES);
    idx->reserve((size_t)COUNT * 6);
    for (int i = 0; i < COUNT; ++i)
    {
        const unsigned int b = (unsigned int)i * 4;
        idx->push_back(b + 0); idx->push_back(b + 1); idx->push_back(b + 2);
        idx->push_back(b + 0); idx->push_back(b + 2); idx->push_back(b + 3);
    }

    g_s.geo = new osg::Geometry;
    g_s.geo->setUseDisplayList(false);
    g_s.geo->setUseVertexBufferObjects(false);
    g_s.geo->setVertexArray(g_s.corners.get());
    g_s.geo->setVertexAttribArray(4, g_s.seeds.get(), osg::Array::BIND_PER_VERTEX);
    g_s.geo->addPrimitiveSet(idx.get());
    // the quads live around the camera wherever it goes: no culling, the node mask is the switch
    twSetGeometryCullingActive(g_s.geo, false);

    g_s.geode = new osg::Geode;
    g_s.geode->setName("TwMarineSnow");
    g_s.geode->addDrawable(g_s.geo.get());
    g_s.geode->setCullingActive(false);
    osg::StateSet* ss = g_s.geode->getOrCreateStateSet();
    osg::Program* program = createProgram("snow.vert", "snow.frag");
    if (program)
    {
        program->addBindAttribLocation("aSnow", 4);
        ss->setAttributeAndModes(program, osg::StateAttribute::ON);
    }
    applyCommonUniforms(ss);
    g_s.uCam = new osg::Uniform("snowCamPos", osg::Vec3(0, 0, 0));
    g_s.uCam->setDataVariance(osg::Object::DYNAMIC);
    g_s.uLevel = new osg::Uniform("snowSurface", 0.0f);
    g_s.uLevel->setDataVariance(osg::Object::DYNAMIC);
    ss->addUniform(g_s.uCam.get());
    ss->addUniform(g_s.uLevel.get());
    ss->addUniform(new osg::Uniform("snowBox", 8.0f));
    ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    ss->setRenderBinDetails(3, "RenderBin");
    g_s.geode->setNodeMask(0);
    g_s.ready = true;
    OSG_NOTICE << "[Tidewater] marine snow: " << COUNT << " quads, 8 m box" << std::endl;
    return g_s.geode.get();
}

static void setVisible(bool v)
{
    if (!g_s.ready) return;
    g_s.geode->setNodeMask(v ? 0xffffffffu : 0u);
}

static void update(const osg::Vec3& eye, float level)
{
    if (!g_s.ready) return;
    g_s.uCam->set(eye);
    g_s.uLevel->set(level);
}

} // namespace twSnow

#endif
