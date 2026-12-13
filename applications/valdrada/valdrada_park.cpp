#include "valdrada_park.h"
#include <osg/Array>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Notify>
#include <osg/PrimitiveSet>
#include <pipeline/Pipeline.h>
#include <cmath>
#include <vector>

namespace
{
    static float srgbChannel(float c)
    { return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f); }
    static osg::Vec4 srgb(float r, float g, float b)
    { return osg::Vec4(srgbChannel(r), srgbChannel(g), srgbChannel(b), 1.0f); }
    static const osg::Vec4 C_STONE = srgb(0.62f, 0.59f, 0.52f);
    static const osg::Vec4 C_STONE_DARK = srgb(0.48f, 0.46f, 0.41f);
    static const osg::Vec4 C_BRICK = srgb(0.55f, 0.29f, 0.22f);
    static const osg::Vec4 C_IRON = srgb(0.30f, 0.33f, 0.34f);
    static const osg::Vec4 C_WOOD = srgb(0.46f, 0.33f, 0.21f);
    static const osg::Vec4 C_WATER = srgb(0.16f, 0.30f, 0.32f);

    static osg::Vec3 toOsg(double x, double up, double south)
    { return osg::Vec3((float)x, (float)(-south), (float)up); }

    struct Batch
    {
        osg::ref_ptr<osg::Vec3Array> verts;
        osg::ref_ptr<osg::Vec3Array> norms;
        osg::ref_ptr<osg::Vec4Array> colors;
        osg::ref_ptr<osg::DrawElementsUInt> indices;
        Batch() : verts(new osg::Vec3Array), norms(new osg::Vec3Array),
                  colors(new osg::Vec4Array), indices(new osg::DrawElementsUInt(GL_TRIANGLES)) {}

        void face(const osg::Vec3& a, const osg::Vec3& b, const osg::Vec3& c,
                  const osg::Vec4& col)
        {
            osg::Vec3 n = (b - a) ^ (c - a);
            if (n.length2() < 1e-12f) return;
            n.normalize();
            unsigned int base = (unsigned int)verts->size();
            verts->push_back(a); verts->push_back(b); verts->push_back(c);
            norms->push_back(n); norms->push_back(n); norms->push_back(n);
            colors->push_back(col); colors->push_back(col); colors->push_back(col);
            indices->push_back(base); indices->push_back(base + 1); indices->push_back(base + 2);
        }
        void quad(const osg::Vec3& a, const osg::Vec3& b, const osg::Vec3& c,
                  const osg::Vec3& d, const osg::Vec4& col)
        { face(a, b, c, col); face(a, c, d, col); }
        static std::vector<osg::Vec3> ring(float cx, float cy, float z, float rx, float ry,
                                           int sides, float rot = 0.0f)
        {
            std::vector<osg::Vec3> out;
            for (int i = 0; i < sides; ++i)
            {
                float a = 6.2831853f * i / sides + rot;
                out.push_back(osg::Vec3(cx + cosf(a) * rx, cy + sinf(a) * ry, z));
            }
            return out;
        }
        void frustum(const std::vector<osg::Vec3>& lo, const std::vector<osg::Vec3>& hi,
                     const osg::Vec4& col)
        {
            if (lo.size() < 3 || lo.size() != hi.size()) return;
            for (size_t i = 0; i < lo.size(); ++i)
            {
                size_t j = (i + 1) % lo.size();
                quad(lo[i], lo[j], hi[j], hi[i], col);
            }
            for (size_t i = 1; i + 1 < lo.size(); ++i)
            {
                face(lo[0], lo[i + 1], lo[i], col);
                face(hi[0], hi[i], hi[i + 1], col);
            }
        }
        void box(float cx, float cy, float z0, float z1, float w, float d,
                 const osg::Vec4& col, float rot = 0.0f)
        {
            frustum(ring(cx, cy, z0, w * 0.5f, d * 0.5f, 4, rot + 0.7853982f),
                    ring(cx, cy, z1, w * 0.5f, d * 0.5f, 4, rot + 0.7853982f), col);
        }
        void coneZ(float cx, float cy, float z0, float z1, float r0, float r1,
                   const osg::Vec4& col, int sides = 12)
        {
            frustum(ring(cx, cy, z0, r0, r0, sides), ring(cx, cy, z1, r1, r1, sides), col);
        }
        void beam(const osg::Vec3& p0, const osg::Vec3& p1, float radius,
                  const osg::Vec4& col, int sides = 5)
        {
            osg::Vec3 d = p1 - p0;
            if (d.length2() < 1e-8f) return;
            d.normalize();
            osg::Vec3 ref = fabsf(d.z()) > 0.94f ? osg::Vec3(0.0f, 1.0f, 0.0f) : osg::Vec3(0.0f, 0.0f, 1.0f);
            osg::Vec3 u = d ^ ref; u.normalize();
            osg::Vec3 v = d ^ u; v.normalize();
            for (int i = 0; i < sides; ++i)
            {
                float a0 = 6.2831853f * i / sides, a1 = 6.2831853f * (i + 1) / sides;
                osg::Vec3 r0 = u * (cosf(a0) * radius) + v * (sinf(a0) * radius);
                osg::Vec3 r1 = u * (cosf(a1) * radius) + v * (sinf(a1) * radius);
                quad(p0 + r0, p0 + r1, p1 + r1, p1 + r0, col);
            }
        }
        osg::Geometry* finish()
        {
            if (indices->empty()) return NULL;
            osg::Geometry* g = new osg::Geometry;
            g->setVertexArray(verts.get());
            g->setNormalArray(norms.get()); g->setNormalBinding(osg::Geometry::BIND_PER_VERTEX);
            g->setColorArray(colors.get()); g->setColorBinding(osg::Geometry::BIND_PER_VERTEX);
            g->addPrimitiveSet(indices.get());
            g->setDataVariance(osg::Object::STATIC);
            return g;
        }
    };

    static osg::Vec3 at(const osg::Vec3& c, const osg::Vec3& axis, const osg::Vec3& side,
                        float u, float w, float z)
    { return c + axis * u + side * w + osg::Vec3(0.0f, 0.0f, z); }

    struct ArchSpec
    {
        const char* name; const char* material;
        float cx, cz, ax, az, u0, u1, w0, w1;
    };
    // client/src/city/cpLandmarks.js:399-417 (OSM man_made=bridge outlines).
    static const ArchSpec ARCHES[15] =
    {
        {"Greyshot Arch","",-729.43f,1539.75f,-0.33f,0.94f,-11.02f,9.26f,-8.63f,11.2f},
        {"Dalehead Arch","",-619.42f,1374.83f,0.69f,-0.73f,-13.08f,11.28f,-15.95f,12.42f},
        {"Willowdell Arch","brick",-8.03f,1440.11f,0.49f,-0.87f,-15.48f,18.08f,-6.79f,8.28f},
        {"Denesmouth Arch","",15.07f,1634.62f,0.82f,0.57f,-20.62f,15.67f,-4.71f,6.0f},
        {"Green Gap Arch","",-171.91f,1684.09f,0.02f,1.0f,-17.65f,15.28f,-15.37f,11.02f},
        {"Springbanks Arch","stone",1104.27f,-1173.33f,0.95f,0.3f,-3.77f,3.47f,-11.62f,9.76f},
        {"Glen Span Arch","stone",1014.85f,-1287.09f,-0.31f,0.95f,-11.62f,12.93f,-4.87f,6.06f},
        {"110th Street Bridge","",1123.53f,-1872.79f,0.28f,0.96f,-12.75f,12.74f,-6.49f,8.48f},
        {"Winterdale Arch","",150.22f,137.47f,0.08f,1.0f,-10.32f,12.89f,-7.41f,8.28f},
        {"Eaglevale Bridge","stone",-173.85f,428.63f,0.61f,0.8f,-18.13f,24.1f,-8.03f,5.95f},
        {"Trefoil Arch","",194.24f,952.34f,0.58f,-0.82f,-5.8f,5.24f,-12.5f,9.7f},
        {"Huddlestone Arch","",1311.79f,-1412.38f,-0.37f,-0.93f,-5.78f,5.15f,-11.61f,4.59f},
        {"","",1408.97f,-1443.47f,-0.85f,0.53f,-29.99f,36.35f,-2.79f,3.86f},
        {"","",1424.3f,-1537.13f,0.43f,0.9f,-7.89f,6.85f,-2.91f,2.63f},
        {"","",1577.05f,-1536.42f,-0.98f,-0.18f,-32.23f,34.2f,-9.55f,8.62f}
    };

    static void buildArches(Batch& batch)
    {
        for (int i = 0; i < 15; ++i)
        {
            const ArchSpec& a = ARCHES[i];
            float len = a.u1 - a.u0;
            if (len < 6.0f) continue;
            osg::Vec3 center = toOsg(a.cx, 0.0, a.cz);
            osg::Vec3 axis(a.ax, -a.az, 0.0f); axis.normalize();
            osg::Vec3 side = osg::Vec3(0.0f, 0.0f, 1.0f) ^ axis; side.normalize();
            float width = a.w1 - a.w0;
            float wmid = (a.w0 + a.w1) * 0.5f;
            float deckY = 5.0f, springY = 3.4f;
            const osg::Vec4& col = (a.material && a.material[0] == 'b') ? C_BRICK : C_STONE;

            osg::Vec3 d0 = at(center, axis, side, a.u0, a.w0, deckY);
            osg::Vec3 d1 = at(center, axis, side, a.u1, a.w0, deckY);
            osg::Vec3 d2 = at(center, axis, side, a.u1, a.w1, deckY);
            osg::Vec3 d3 = at(center, axis, side, a.u0, a.w1, deckY);
            osg::Vec3 down(0.0f, 0.0f, -0.6f);
            batch.quad(d0, d1, d2, d3, C_STONE_DARK);
            batch.quad(d0 + down, d3 + down, d2 + down, d1 + down, col);
            for (int s = -1; s <= 1; s += 2)
            {
                float w = wmid + s * width * 0.5f;
                osg::Vec3 r0 = at(center, axis, side, a.u0, w, deckY + 0.9f);
                osg::Vec3 r1 = at(center, axis, side, a.u1, w, deckY + 0.9f);
                batch.beam(r0, r1, 0.28f, col, 5);
            }

            float span = osg::maximum(3.5f, osg::minimum(5.5f, len / 3.0f));
            float rise = osg::maximum(1.6f, deckY - springY - 0.5f);
            float mid = (a.u0 + a.u1) * 0.5f;
            for (int s = -1; s <= 1; s += 2)
            {
                float w = wmid + s * width * 0.40f;
                osg::Vec3 prev; bool hasPrev = false;
                for (int k = 0; k <= 12; ++k)
                {
                    float t = (float)k / 12.0f;
                    float u = mid - span * 0.5f + span * t;
                    float z = springY + rise * 4.0f * t * (1.0f - t);
                    osg::Vec3 p = at(center, axis, side, u, w, z);
                    if (hasPrev) batch.beam(prev, p, 0.55f, (k % 2) ? col : C_STONE_DARK, 6);
                    prev = p; hasPrev = true;
                }
            }
            for (int k = 1; k < 12; k += 2)
            {
                float t = (float)k / 12.0f;
                float u = mid - span * 0.5f + span * t;
                float z = springY + rise * 4.0f * t * (1.0f - t);
                osg::Vec3 l = at(center, axis, side, u, wmid - width * 0.40f, z);
                osg::Vec3 r = at(center, axis, side, u, wmid + width * 0.40f, z);
                batch.beam(l, r, 0.22f, col, 5);
            }
        }
    }

    static void buildBow(Batch& batch)
    {
        osg::Vec3 c = toOsg(-48.12, 0.0, 815.78);
        osg::Vec3 axis(-0.5186f, 0.8551f, 0.0f); axis.normalize();
        osg::Vec3 side = osg::Vec3(0.0f, 0.0f, 1.0f) ^ axis; side.normalize();
        const float end = 21.65f, half = 2.45f;
        for (int k = 0; k < 31; ++k)
        {
            float u0 = -end + 2.0f * end * k / 31.0f;
            float u1 = -end + 2.0f * end * (k + 1) / 31.0f;
            float z0 = 1.9f + 0.6f * (1.0f - (u0 / end) * (u0 / end));
            float z1 = 1.9f + 0.6f * (1.0f - (u1 / end) * (u1 / end));
            osg::Vec3 a = at(c, axis, side, u0, -half, z0), b = at(c, axis, side, u1, -half, z1);
            osg::Vec3 d = at(c, axis, side, u1, half, z1), e = at(c, axis, side, u0, half, z0);
            batch.quad(a, b, d, e, C_WOOD);
        }
        for (int s = -1; s <= 1; s += 2)
        {
            float w = half * s;
            osg::Vec3 prev; bool hasPrev = false;
            for (int k = 0; k <= 24; ++k)
            {
                float u = -end + 2.0f * end * k / 24.0f;
                float z = 2.7f + 0.6f * (1.0f - (u / end) * (u / end));
                osg::Vec3 p = at(c, axis, side, u, w, z);
                if (hasPrev) batch.beam(prev, p, 0.12f, C_IRON, 5);
                prev = p; hasPrev = true;
                if (k % 2 == 0)
                    batch.beam(p, at(c, axis, side, u, w, z + 0.92f), 0.05f, C_IRON, 5);
            }
        }
        for (int r = 0; r < 5; ++r)
        {
            float w = -3.0f + r * 1.5f;
            osg::Vec3 prev; bool hasPrev = false;
            for (int k = 0; k <= 16; ++k)
            {
                float t = (float)k / 16.0f;
                float u = -9.15f + 18.3f * t;
                float z = 0.8f + 2.1f * 4.0f * t * (1.0f - t);
                osg::Vec3 p = at(c, axis, side, u, w, z);
                if (hasPrev) batch.beam(prev, p, 0.22f, C_IRON, 6);
                prev = p; hasPrev = true;
            }
        }
    }

    static void buildGapstow(Batch& batch)
    {
        osg::Vec3 c = toOsg(-221.8, 0.0, 1797.3);
        osg::Vec3 axis(0.8909f, 0.4543f, 0.0f); axis.normalize();
        osg::Vec3 side = osg::Vec3(0.0f, 0.0f, 1.0f) ^ axis; side.normalize();
        const float half = 11.6f, w = 3.03f;
        osg::Vec3 a = at(c, axis, side, -half, -w, 4.2f), b = at(c, axis, side, half, -w, 4.2f);
        osg::Vec3 d = at(c, axis, side, half, w, 4.2f), e = at(c, axis, side, -half, w, 4.2f);
        batch.quad(a, b, d, e, C_STONE_DARK);
        for (int s = -1; s <= 1; s += 2)
        {
            float ww = w * s;
            osg::Vec3 prev; bool hasPrev = false;
            for (int k = 0; k <= 20; ++k)
            {
                float t = (float)k / 20.0f;
                float u = -half + 2.0f * half * t;
                float z = 0.9f + 3.66f * 4.0f * t * (1.0f - t);
                osg::Vec3 p = at(c, axis, side, u, ww, z);
                if (hasPrev) batch.beam(prev, p, 0.35f, C_STONE, 6);
                prev = p; hasPrev = true;
                if (k % 2 == 0)
                    batch.beam(p, at(c, axis, side, u, ww, 4.2f), 0.07f, C_STONE, 5);
            }
        }
    }

    static void buildBethesda(Batch& batch)
    {
        osg::Vec3 c = toOsg(31.313, 0.0, 976.286);
        const float base = 16.6f, r = 14.63f;
        batch.coneZ(c.x(), c.y(), base, base + 0.8f, r + 2.0f, r + 2.0f, C_STONE, 24);
        batch.coneZ(c.x(), c.y(), base + 0.8f, base + 1.0f, r, r, C_WATER, 24);
        batch.coneZ(c.x(), c.y(), base + 1.0f, base + 3.6f, 3.0f, 2.2f, C_STONE, 12);
        batch.coneZ(c.x(), c.y(), base + 3.6f, base + 6.0f, 1.4f, 0.7f, C_STONE_DARK, 10);
    }

    static void buildBelvedere(Batch& batch)
    {
        osg::Vec3 o = toOsg(196.66, 0.0, 418.45);
        osg::Vec3 axis(0.8716f, -0.4903f, 0.0f); axis.normalize();
        osg::Vec3 side = osg::Vec3(0.0f, 0.0f, 1.0f) ^ axis; side.normalize();
        const float floor = 39.6f;
        osg::Vec3 keep = at(o, axis, side, 2.57f, 3.43f, floor);
        batch.box(keep.x(), keep.y(), floor, floor + 8.62f, 5.14f, 6.85f, C_STONE);
        osg::Vec3 wing = at(o, axis, side, -4.32f, -0.3f, floor);
        batch.box(wing.x(), wing.y(), floor, floor + 4.62f, 8.64f, 5.34f, C_STONE_DARK);
        osg::Vec3 turret = at(o, axis, side, 5.56f, 5.9f, floor);
        batch.coneZ(turret.x(), turret.y(), floor, floor + 11.95f, 1.5f, 1.5f, C_STONE, 12);
        batch.coneZ(turret.x(), turret.y(), floor + 11.95f, floor + 15.85f,
                    1.7f, 0.1f, C_IRON, 12);
    }
}

osg::Group* createValdradaPark(bool withBethesda)
{
    Batch batch;
    buildArches(batch);
    buildBow(batch);
    buildGapstow(batch);
    if (withBethesda) buildBethesda(batch);
    buildBelvedere(batch);
    osg::Geometry* geom = batch.finish();
    if (!geom) return NULL;
    osg::Geode* geode = new osg::Geode;
    geode->setName("valdrada_park_landmarks");
    geode->addDrawable(geom);
    osgVerse::Pipeline::setPipelineMask(*geode,
        DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK,
        osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
    osg::Group* group = new osg::Group;
    group->setName("valdrada_park");
    group->addChild(geode);
    OSG_NOTICE << "[Valdrada] park landmarks built: triangles="
               << geom->getPrimitiveSet(0)->getNumIndices() / 3 << std::endl;
    return group;
}
