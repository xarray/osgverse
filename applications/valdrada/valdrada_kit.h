#ifndef VALDRADA_KIT_H
#define VALDRADA_KIT_H

// Shared geometry helpers for the hand-built Valdrada layers (Times Square,
// West 125th Street). Every layer merges its pieces into a handful of
// per-material triangle batches and adds one geode per material, so a whole
// block costs a few draw calls and takes part in the deferred pipeline's
// shadows like the compiled city.

#include <pipeline/Pipeline.h>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Image>
#include <osg/Math>
#include <osg/Notify>
#include <osg/Texture2D>
#include <algorithm>

namespace valdrada
{
    // Display-referred colours: the deferred lighting gamma-decodes the G-Buffer
    // diffuse, so these stay sRGB. The pipeline's exposure is hot at street level
    // in direct sun and these pieces carry no baked AO or texture, so the whole
    // palette is scaled down to keep granite grey and the cafe reds from reading
    // as white.
    static const float COLOUR_GAIN = 0.72f;
    inline osg::Vec4 col(float r, float g, float b)
    { return osg::Vec4(r * COLOUR_GAIN, g * COLOUR_GAIN, b * COLOUR_GAIN, 1.0f); }

    struct Batch
    {
        osg::ref_ptr<osg::Vec3Array> verts;
        osg::ref_ptr<osg::Vec3Array> norms;
        osg::ref_ptr<osg::Vec4Array> colors;
        osg::ref_ptr<osg::Vec2Array> uvs;      // only used by textured batches
        osg::ref_ptr<osg::DrawElementsUInt> indices;
        Batch() : verts(new osg::Vec3Array), norms(new osg::Vec3Array),
                  colors(new osg::Vec4Array), indices(new osg::DrawElementsUInt(GL_TRIANGLES)) {}

        // Triangles are emitted with an explicit normal: the winding is fixed up
        // from the normal so back-face culling and the deferred G-Buffer agree.
        void tri(osg::Vec3 a, osg::Vec3 b, osg::Vec3 c, osg::Vec3 n, const osg::Vec4& cc)
        {
            if (((b - a) ^ (c - a)).length2() < 1e-12f) return;
            if (((b - a) ^ (c - a)) * n < 0.0f) { std::swap(b, c); }
            unsigned int base = (unsigned int)verts->size();
            verts->push_back(a); verts->push_back(b); verts->push_back(c);
            for (int i = 0; i < 3; ++i) { norms->push_back(n); colors->push_back(cc); }
            indices->push_back(base); indices->push_back(base + 1); indices->push_back(base + 2);
        }

        void face(osg::Vec3 a, osg::Vec3 b, osg::Vec3 c, osg::Vec3 d, osg::Vec3 n, const osg::Vec4& cc)
        {
            osg::Vec3 cr = (b - a) ^ (c - a);
            if (cr.length2() < 1e-12f) return;
            if (cr * n < 0.0f) { std::swap(b, d); }
            unsigned int base = (unsigned int)verts->size();
            verts->push_back(a); verts->push_back(b); verts->push_back(c); verts->push_back(d);
            for (int i = 0; i < 4; ++i) { norms->push_back(n); colors->push_back(cc); }
            indices->push_back(base); indices->push_back(base + 1); indices->push_back(base + 2);
            indices->push_back(base); indices->push_back(base + 2); indices->push_back(base + 3);
        }

        // A quad carrying texture coordinates (both texCoord0 and texCoord1:
        // the G-Buffer samples the diffuse map with uv0 and the emissive map
        // with uv1, so an atlas panel is lit and glows with one array).
        void quadUV(osg::Vec3 a, osg::Vec3 b, osg::Vec3 c, osg::Vec3 d,
                    osg::Vec2 ta, osg::Vec2 tb, osg::Vec2 tc, osg::Vec2 td,
                    osg::Vec3 n, const osg::Vec4& cc)
        {
            osg::Vec3 cr = (b - a) ^ (c - a);
            if (cr.length2() < 1e-12f) return;
            if (cr * n < 0.0f) { std::swap(b, d); std::swap(tb, td); }
            if (!uvs) uvs = new osg::Vec2Array;
            unsigned int base = (unsigned int)verts->size();
            verts->push_back(a); verts->push_back(b); verts->push_back(c); verts->push_back(d);
            uvs->push_back(ta); uvs->push_back(tb); uvs->push_back(tc); uvs->push_back(td);
            for (int i = 0; i < 4; ++i) { norms->push_back(n); colors->push_back(cc); }
            indices->push_back(base); indices->push_back(base + 1); indices->push_back(base + 2);
            indices->push_back(base); indices->push_back(base + 2); indices->push_back(base + 3);
        }

        osg::Geometry* finish()
        {
            if (indices->empty()) return NULL;
            osg::Geometry* g = new osg::Geometry;
            g->setVertexArray(verts.get());
            g->setNormalArray(norms.get(), osg::Array::BIND_PER_VERTEX);
            g->setColorArray(colors.get(), osg::Array::BIND_PER_VERTEX);
            if (uvs.valid() && !uvs->empty())
            {
                g->setTexCoordArray(0, uvs.get(), osg::Array::BIND_PER_VERTEX);
                g->setTexCoordArray(1, uvs.get(), osg::Array::BIND_PER_VERTEX);
            }
            g->addPrimitiveSet(indices.get());
            g->setDataVariance(osg::Object::STATIC);
            return g;
        }
    };

    // 1x1 ORM texture: G = roughness, B = metallic (glTF layout, read by the
    // G-Buffer shader's ShininessMap).
    inline osg::Texture2D* makeMaterialTexture(float roughness, float metallic)
    {
        osg::ref_ptr<osg::Image> image = new osg::Image;
        image->allocateImage(1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE);
        unsigned char* p = image->data();
        p[0] = 255;
        p[1] = (unsigned char)(osg::clampBetween(roughness, 0.0f, 1.0f) * 255.0f);
        p[2] = (unsigned char)(osg::clampBetween(metallic, 0.0f, 1.0f) * 255.0f);
        p[3] = 255;
        osg::Texture2D* tex = new osg::Texture2D(image.get());
        tex->setFilter(osg::Texture2D::MIN_FILTER, osg::Texture2D::NEAREST);
        tex->setFilter(osg::Texture2D::MAG_FILTER, osg::Texture2D::NEAREST);
        return tex;
    }

    inline void addGeode(osg::Group* group, const std::string& name, Batch& batch,
                         float roughness, float metallic)
    {
        osg::Geometry* geom = batch.finish();
        if (!geom) return;
        osg::Geode* geode = new osg::Geode;
        geode->setName(name);
        geode->addDrawable(geom);
        geode->getOrCreateStateSet()->setTextureAttributeAndModes(
            3, makeMaterialTexture(roughness, metallic), osg::StateAttribute::ON);
        osgVerse::Pipeline::setPipelineMask(*geode, DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK,
            osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
        group->addChild(geode);
    }

    // ---- ground frame: c + u*along + b*across, z up -------------------------
    inline void boxAt(Batch& B, const osg::Vec2& c, const osg::Vec2& u,
                      float along0, float along1, float across0, float across1,
                      float z0, float z1, const osg::Vec4& cc)
    {
        osg::Vec2 b(u.y(), -u.x());
        osg::Vec3 P[4], T[4];
        P[0] = osg::Vec3(c + u * along0 + b * across0, z0);
        P[1] = osg::Vec3(c + u * along1 + b * across0, z0);
        P[2] = osg::Vec3(c + u * along1 + b * across1, z0);
        P[3] = osg::Vec3(c + u * along0 + b * across1, z0);
        for (int i = 0; i < 4; ++i) T[i] = osg::Vec3(P[i].x(), P[i].y(), z1);

        B.face(T[0], T[1], T[2], T[3], osg::Vec3(0.0f, 0.0f, 1.0f), cc);
        B.face(P[0], P[1], P[2], P[3], osg::Vec3(0.0f, 0.0f, -1.0f), cc);
        B.face(P[0], P[1], T[1], T[0], osg::Vec3(-b.x(), -b.y(), 0.0f), cc);
        B.face(P[3], P[2], T[2], T[3], osg::Vec3(b.x(), b.y(), 0.0f), cc);
        B.face(P[0], P[3], T[3], T[0], osg::Vec3(-u.x(), -u.y(), 0.0f), cc);
        B.face(P[1], P[2], T[2], T[1], osg::Vec3(u.x(), u.y(), 0.0f), cc);
    }

    inline void boxC(Batch& B, const osg::Vec2& c, const osg::Vec2& u,
                     float hx, float hy, float z0, float z1, const osg::Vec4& cc)
    { boxAt(B, c, u, -hx, hx, -hy, hy, z0, z1, cc); }

    inline void cylinderAt(Batch& B, const osg::Vec2& c, float r, float z0, float z1,
                           const osg::Vec4& cc, int sides = 14)
    {
        osg::Vec2 v[64];
        for (int i = 0; i < sides; ++i)
        {
            float a = 6.2831853f * i / sides;
            v[i] = c + osg::Vec2(cosf(a) * r, sinf(a) * r);
        }
        for (int i = 0; i < sides; ++i)
        {
            const osg::Vec2& p0 = v[i]; const osg::Vec2& p1 = v[(i + 1) % sides];
            osg::Vec2 n = (p0 + p1) * 0.5f - c; n.normalize();
            B.face(osg::Vec3(p0, z0), osg::Vec3(p1, z0), osg::Vec3(p1, z1), osg::Vec3(p0, z1),
                   osg::Vec3(n.x(), n.y(), 0.0f), cc);
            if (z1 > z0)
            {
                B.tri(osg::Vec3(c, z1), osg::Vec3(p0, z1), osg::Vec3(p1, z1),
                      osg::Vec3(0.0f, 0.0f, 1.0f), cc);
                B.tri(osg::Vec3(c, z0), osg::Vec3(p0, z0), osg::Vec3(p1, z0),
                      osg::Vec3(0.0f, 0.0f, -1.0f), cc);
            }
        }
    }

    // ---- wall frame: c + u*along + n*out (horizontal), y up -----------------
    // Used for facades: `along` runs down the frontage, `out` leaves the wall.
    struct Frame3
    {
        osg::Vec3 c, u, n;
        Frame3() : c(), u(1.0f, 0.0f, 0.0f), n(0.0f, 1.0f, 0.0f) {}
        osg::Vec3 p(float along, float y, float out) const
        { return c + u * along + n * out + osg::Vec3(0.0f, 0.0f, y); }
    };

    // An axis-aligned box in a wall frame.
    inline void box3(Batch& B, const Frame3& f, float a0, float a1, float y0, float y1,
                     float w0, float w1, const osg::Vec4& cc)
    {
        osg::Vec3 up(0.0f, 0.0f, 1.0f), dn(0.0f, 0.0f, -1.0f);
        B.face(f.p(a0, y0, w0), f.p(a1, y0, w0), f.p(a1, y1, w0), f.p(a0, y1, w0), -f.n, cc);
        B.face(f.p(a0, y0, w1), f.p(a1, y0, w1), f.p(a1, y1, w1), f.p(a0, y1, w1), f.n, cc);
        B.face(f.p(a0, y0, w0), f.p(a0, y1, w0), f.p(a0, y1, w1), f.p(a0, y0, w1), -f.u, cc);
        B.face(f.p(a1, y0, w0), f.p(a1, y1, w0), f.p(a1, y1, w1), f.p(a1, y0, w1), f.u, cc);
        B.face(f.p(a0, y0, w0), f.p(a1, y0, w0), f.p(a1, y0, w1), f.p(a0, y0, w1), dn, cc);
        B.face(f.p(a0, y1, w0), f.p(a1, y1, w0), f.p(a1, y1, w1), f.p(a0, y1, w1), up, cc);
    }

    // A flat panel on a wall frame, facing +out (or -out when back is true).
    inline void panel3(Batch& B, const Frame3& f, float a0, float a1, float y0, float y1,
                       float w, const osg::Vec4& cc, bool back = false)
    {
        osg::Vec3 nrm = back ? -f.n : f.n;
        B.face(f.p(a0, y0, w), f.p(a1, y0, w), f.p(a1, y1, w), f.p(a0, y1, w), nrm, cc);
    }

    inline void barAt(Batch& B, const osg::Vec3& p0, const osg::Vec3& p1, float r,
                      const osg::Vec4& cc);   // defined below, used by the figure

    // A standing figure from primitives: two legs, a tapered torso, shoulders,
    // arms and a head. `pose` 0 = arms down, 1 = a book held at the chest,
    // 2 = a cane in the right hand. Used for the Square's statues and the
    // Angel; every piece is a box or a 6-sided prism, so it reads at 10 m and
    // costs nothing.
    inline void figureAt(Batch& B, const osg::Vec2& c, float yaw, float scale,
                         int pose, const osg::Vec4& cc)
    {
        osg::Vec2 f(cosf(yaw), sinf(yaw));          // facing
        osg::Vec2 s2(-f.y(), f.x());                // sideways
        const float u = scale;
        // legs (two tapered prisms, slightly apart)
        for (int k = -1; k <= 1; k += 2)
        {
            osg::Vec2 hip = c + s2 * (0.11f * u * k);
            cylinderAt(B, hip, 0.085f * u, 0.0f, 0.92f * u, cc, 6);
        }
        // hips and torso, narrowing to the shoulders
        cylinderAt(B, c, 0.17f * u, 0.86f * u, 1.06f * u, cc, 6);
        cylinderAt(B, c + f * (0.01f * u), 0.16f * u, 1.06f * u, 1.42f * u, cc, 6);
        // shoulders and neck
        cylinderAt(B, c, 0.20f * u, 1.42f * u, 1.52f * u, cc, 6);
        cylinderAt(B, c, 0.06f * u, 1.50f * u, 1.58f * u, cc, 6);
        // head
        cylinderAt(B, c, 0.115f * u, 1.56f * u, 1.60f * u, cc, 8);
        cylinderAt(B, c, 0.135f * u, 1.60f * u, 1.72f * u, cc, 8);

        // arms: from the shoulder down, then the forearm either down, forward
        // (holding a book) or out to a cane
        for (int k = -1; k <= 1; k += 2)
        {
            osg::Vec2 sh = c + s2 * (0.20f * u * k);
            cylinderAt(B, sh, 0.07f * u, 1.24f * u, 1.46f * u, cc, 6);
            osg::Vec2 elbow = sh + s2 * (0.05f * u * k);
            if (pose == 1) elbow = sh + f * (0.10f * u);
            cylinderAt(B, elbow, 0.06f * u, 1.00f * u, 1.24f * u, cc, 6);
            if (pose == 1)
                cylinderAt(B, c + f * (0.16f * u), 0.05f * u, 1.02f * u, 1.16f * u, cc, 6);
            else if (pose == 2 && k > 0)
            {
                // the cane: a thin bar from the hand to the ground, plus the ferrule
                osg::Vec3 hand(elbow.x(), elbow.y(), 1.00f * u);
                osg::Vec3 foot = hand + osg::Vec3(f.x(), f.y(), 0.0f) * (0.30f * u);
                foot.z() = 0.02f * u;
                barAt(B, hand, foot, 0.022f * u, cc);
            }
        }
        if (pose == 1)
        {
            // the book held at the chest
            boxAt(B, c + f * (0.20f * u), s2, -0.13f * u, 0.13f * u, -0.05f * u, 0.05f * u,
                  1.02f * u, 1.20f * u, cc);
        }
    }

    // A square-section bar between two world points (rails, arms, struts).
    inline void barAt(Batch& B, const osg::Vec3& p0, const osg::Vec3& p1, float r,
                      const osg::Vec4& cc)
    {
        osg::Vec3 d = p1 - p0; float len = d.length();
        if (len < 1e-4f) return;
        d /= len;
        osg::Vec3 ref(0.0f, 0.0f, 1.0f);
        if (fabsf(d.z()) > 0.95f) ref = osg::Vec3(1.0f, 0.0f, 0.0f);
        osg::Vec3 t1 = d ^ ref; t1.normalize();
        osg::Vec3 t2 = t1 ^ d; t2.normalize();
        osg::Vec3 c[8];
        for (int i = 0; i < 4; ++i)
        {
            float sx = (i == 0 || i == 3) ? -r : r;
            float sy = (i < 2) ? -r : r;
            osg::Vec3 off = t1 * sx + t2 * sy;
            c[i] = p0 + off; c[i + 4] = p1 + off;
        }
        for (int i = 0; i < 4; ++i)
        {
            int j = (i + 1) % 4;
            osg::Vec3 n = (c[j] - c[i]) ^ d;
            if (n.length2() > 1e-12f) n.normalize();
            B.face(c[i], c[j], c[j + 4], c[i + 4], n, cc);
        }
        B.face(c[4], c[5], c[6], c[7], d, cc);
        B.face(c[0], c[1], c[2], c[3], -d, cc);
    }
}

#endif
