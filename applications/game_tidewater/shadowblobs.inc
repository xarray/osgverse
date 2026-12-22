// ============================================================================ M2: contact shadow blobs
//
// Port of the reference's src/world/wildlife/ShadowBlobs.js: one instanced quad per small animal,
// drawn in the late (transparent) pass, darkening whatever is below it (premultiplied black, the
// velocity target is not involved). A round occlusion blob sits right under the body, plus a soft
// sun shadow stretched away from the key light; the quad follows the local ground slope and is
// lifted 1.2 cm off the sand so it never z-fights the terrain.
//
// Reference semantics kept verbatim:
//   record = ( ground position x, y(up), z(horizontal), radius ),
//            ( height of the body above the ground, darkness, dh/dx, dh/dz )
//   reach = min( height * |L.xz| / max(L.z, 0.12), radius * 4 )   (sun shadow stretch)
//   ao = exp(-2.2 q.q) * 0.55,  sun = exp(-1.6 c.c) * 0.6 (only while the real sun is up)
//   alpha = max(ao, sun) * darkness * ((1 - night) * 0.6 + 0.4)
//   shadowed objects: ghost/hermit crabs (radius 0.75/0.8 x body size, darkness from c.out),
//   sanderlings (radius 0.06 m, darkness 0.85). Those are the only users in the reference.
//
// Port-only extension: the 4 sand-loafing gulls (and low fliers over the island up to 6 m) get a
// softer blob (radius 0.20 m, darkness 0.58; the AO term fades out with height and the sun shadow
// stays). The reference gives birds no blob at all; rail / wheelhouse perches are left alone here
// because their contact shadow belongs on the deck/roof (a per-animal blob on the terrain would
// land under the pier, and the pier's own shadow-mapped structure already grounds the rails).
// The boat and whale are shadow-map casters on the water already (see shadow_map.inc / ocean.frag),
// so no duplicate water blob is added for them.
//
// Rendering: one instanced draw (uniform arrays indexed by gl_InstanceID; this OSG build has no
// BIND_PER_INSTANCE attributes). Blend GL_ONE / GL_ONE_MINUS_SRC_ALPHA with rgb = 0 darkens the
// frame buffer in place; depth test ON (so the water/terrain hides it naturally), depth write OFF.
// `TW_SHADOWBLOBS=0` drops the node entirely (= previous behaviour).
#ifndef TW_SHADOWBLOBS_INC
#define TW_SHADOWBLOBS_INC

#include <osg/Geometry>
#include <osg/Geode>
#include <osg/Uniform>
#include <osg/Depth>
#include <osg/BlendFunc>

namespace twShadowBlobs
{
static const int CAP = 160;

struct Blob
{
    float x, z;              // ground position, local horizontal (OSG x, y)
    float groundY;           // terrain height at (x, z)
    float radius, height, darkness;
    float sx, sz;            // ground slope dh/dx, dh/dz
    int kind;                // 0 ghost crab, 1 hermit crab, 2 sanderling, 3 gull/other bird
};

struct Ctx
{
    Blob blobs[CAP];
    int count = 0, dropped = 0;
    osg::ref_ptr<osg::Geode> geode;
    osg::ref_ptr<osg::Geometry> geo;
    osg::ref_ptr<osg::DrawElementsUInt> idx;
    osg::ref_ptr<osg::Uniform> uA, uB;
    bool ready = false;
};
static Ctx g_b;

static bool enabled() { return g_b.ready; }

// Gathered once per frame in the life block: begin() before the birds/shorebirds/crabs step,
// commit() after them. A blob is always grounded on the terrain at (x, z) -- the reference passes
// the crab/shorebird ground height and slope explicitly; here the same numbers come from
// islandHeight() so every caller stays on the same surface as the sand/terrain mesh.
static void begin()
{
    g_b.count = 0;
    g_b.dropped = 0;
}

// radius / height / darkness in metres and 0..1, matching ShadowBlobs.add().
static void add(float x, float z, float radius, float height, float darkness, int kind)
{
    if (!g_b.ready) return;
    if (g_b.count >= CAP) { ++g_b.dropped; return; }
    Blob& b = g_b.blobs[g_b.count++];
    b.x = x; b.z = z;
    b.groundY = islandHeight(x, z);
    const float e = 0.6f;
    b.sx = (islandHeight(x + e, z) - islandHeight(x - e, z)) / (2.0f * e);
    b.sz = (islandHeight(x, z + e) - islandHeight(x, z - e)) / (2.0f * e);
    b.radius = radius;
    b.height = height;
    b.darkness = darkness;
    b.kind = kind;
}

static osg::Node* create(osg::Group* parent)
{
    if (!parent) return NULL;
    if (!tw_tune::g_v.showShadowBlobs)
    {
        OSG_NOTICE << "[Tidewater] contact shadow blobs: TW_SHADOWBLOBS=0" << std::endl;
        return NULL;
    }
    g_b.count = 0; g_b.dropped = 0;

    // Unit quad in the local shadow frame: x = sideways, z = along the shadow axis, y = 0. The
    // vertex shader builds the world position from the per-instance record (same as ShadowBlobs).
    osg::ref_ptr<osg::Vec3Array> v = new osg::Vec3Array;
    v->push_back(osg::Vec3(-1.0f, 0.0f, -1.0f));
    v->push_back(osg::Vec3(1.0f, 0.0f, -1.0f));
    v->push_back(osg::Vec3(1.0f, 0.0f, 1.0f));
    v->push_back(osg::Vec3(-1.0f, 0.0f, 1.0f));
    g_b.idx = new osg::DrawElementsUInt(GL_TRIANGLES);
    g_b.idx->push_back(0); g_b.idx->push_back(1); g_b.idx->push_back(2);
    g_b.idx->push_back(0); g_b.idx->push_back(2); g_b.idx->push_back(3);
    g_b.idx->setNumInstances(0);

    g_b.geo = new osg::Geometry;
    g_b.geo->setUseDisplayList(false);
    g_b.geo->setUseVertexBufferObjects(true);
    g_b.geo->setVertexArray(v.get());
    g_b.geo->addPrimitiveSet(g_b.idx.get());
    twSetGeometryCullingActive(g_b.geo, false);

    g_b.geode = new osg::Geode;
    g_b.geode->setName("Tidewater_ShadowBlobs");
    g_b.geode->addDrawable(g_b.geo.get());
    g_b.geode->setCullingActive(false);
    osg::StateSet* ss = g_b.geode->getOrCreateStateSet();
    osg::Program* p = createProgram("shadowblobs.vert", "shadowblobs.frag");
    if (!p)
    {
        OSG_WARN << "[Tidewater] contact shadow blobs: shader failed, layer disabled" << std::endl;
        return NULL;
    }
    ss->setAttributeAndModes(p, osg::StateAttribute::ON);
    applyCommonUniforms(ss);
    // premultiplied black: dst = 0 * 1 + dst * (1 - a); no depth write, depth test keeps it on the
    // ground/water surfaces it is drawn over.
    ss->setMode(GL_BLEND, osg::StateAttribute::ON);
    ss->setAttributeAndModes(new osg::BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA));
    ss->setMode(GL_DEPTH_TEST, osg::StateAttribute::ON);
    ss->setAttributeAndModes(new osg::Depth(osg::Depth::LEQUAL, 0.0, 1.0, false));
    ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    // After the opaque scene and the ocean (bin 3), before spray (5) and wakes (6); tie with the
    // breakers at 4 is harmless (both are depth-tested and neither writes depth).
    ss->setRenderBinDetails(4, "RenderBin");

    g_b.uA = new osg::Uniform(osg::Uniform::FLOAT_VEC4, "aBlob", CAP);
    g_b.uB = new osg::Uniform(osg::Uniform::FLOAT_VEC4, "bBlob", CAP);
    g_b.uA->setDataVariance(osg::Object::DYNAMIC);
    g_b.uB->setDataVariance(osg::Object::DYNAMIC);
    for (int i = 0; i < CAP; ++i)
    {
        g_b.uA->setElement(i, osg::Vec4(0.0f, 0.0f, -1e4f, 0.0f));
        g_b.uB->setElement(i, osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f));
    }
    ss->addUniform(g_b.uA.get());
    ss->addUniform(g_b.uB.get());
    parent->addChild(g_b.geode.get());
    g_b.ready = true;
    OSG_NOTICE << "[Tidewater] contact shadow blobs: one instanced draw, capacity " << CAP
               << " (crabs + sanderlings + sand/low gulls; TW_SHADOWBLOBS=0 off)" << std::endl;
    return g_b.geode.get();
}

static void commit()
{
    if (!g_b.ready) return;
    for (int i = 0; i < CAP; ++i)
    {
        if (i < g_b.count)
        {
            const Blob& b = g_b.blobs[i];
            // shader world = (x, horizontal z, up height): the uniform carries the record as
            // (world x, world y, ground z, radius) / (height, darkness, slopeX, slopeZ).
            g_b.uA->setElement(i, osg::Vec4(b.x, b.z, b.groundY, b.radius));
            g_b.uB->setElement(i, osg::Vec4(b.height, b.darkness, b.sx, b.sz));
        }
        else
        {
            g_b.uA->setElement(i, osg::Vec4(0.0f, 0.0f, -1e4f, 0.0f));
            g_b.uB->setElement(i, osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f));
        }
    }
    g_b.idx->setNumInstances((GLsizei)g_b.count);
}

static int count() { return g_b.count; }
static int dropped() { return g_b.dropped; }

// Census for TW_LIFELOG: one line per live blob (kind: 0 ghost crab, 1 hermit, 2 sanderling, 3 bird).
static void logBlobs(FILE* f)
{
    if (!f) return;
    fprintf(f, "# shadow blobs n=%d dropped=%d\n", g_b.count, g_b.dropped);
    for (int i = 0; i < g_b.count; ++i)
    {
        const Blob& b = g_b.blobs[i];
        fprintf(f, "blob,%d,%.2f,%.2f,%.3f,%.3f,%.3f,%.2f\n", b.kind, b.x, b.z, b.groundY,
                b.radius, b.height, b.darkness);
    }
}

} // namespace twShadowBlobs
#endif
