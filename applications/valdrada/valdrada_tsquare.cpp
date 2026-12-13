#include "valdrada_tsquare.h"
#include "valdrada_ads.h"
#include <readerwriter/Ctl1RoadGraph.h>
#include <pipeline/Pipeline.h>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Image>
#include <osg/Math>
#include <osg/Notify>
#include <osg/Texture2D>
#include <osg/io_utils>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <vector>

namespace
{
    // Display-referred colours: the deferred lighting gamma-decodes the G-Buffer
    // diffuse, so these stay sRGB like the other Valdrada layers. The pipeline's
    // exposure is hot at street level in direct sun, and these pieces carry no
    // baked AO or texture, so the whole palette is scaled down to keep granite
    // grey and the cafe reds from reading as white.
    static const float COLOUR_GAIN = 0.72f;
    static osg::Vec4 col(float r, float g, float b)
    { return osg::Vec4(r * COLOUR_GAIN, g * COLOUR_GAIN, b * COLOUR_GAIN, 1.0f); }

    // The bowtie of Broadway between 42nd and 47th, in OSG world coordinates
    // (x east, y north = -clientZ, z up). Client x -1330..-1120, z 2600..3070.
    static const float BOX_X0 = -1330.0f, BOX_X1 = -1120.0f;
    static const float BOX_Y0 = -3070.0f, BOX_Y1 = -2600.0f;

    // The road graph stores the carriageway height (3.385 m in Midtown) while
    // the compiled sidewalks stand ~0.06 m above it and the Duffy Square lawn
    // on the client's park datum (3.51 m) higher still. The plaza is one flat
    // precast surface set just over the lawn, so it never sinks under either.
    static const float PLAZA_SURFACE = 3.54f;
    static const float PLAZA_LIFT = 0.09f;

    static float segDistance(const osg::Vec2& p, const osg::Vec2& a, const osg::Vec2& b)
    {
        osg::Vec2 ab = b - a; float l2 = ab.length2();
        float t = (l2 > 1e-6f) ? osg::clampBetween(((p - a) * ab) / l2, 0.0f, 1.0f) : 0.0f;
        return (p - (a + ab * t)).length();
    }

    struct Corridor { osg::Vec2 a, b; float hw; Corridor() : hw(0.0f) {} };

    // One pedestrian Broadway piece (the compiled plaza's centre line).
    struct Ribbon
    {
        std::vector<osg::Vec3> pts;
        float hw;
        std::string name;
        Ribbon() : hw(0.0f) {}
    };

    struct Station { osg::Vec2 p, u; float z; };

    // ---------------------------------------------------------------- geometry
    struct Batch
    {
        osg::ref_ptr<osg::Vec3Array> verts;
        osg::ref_ptr<osg::Vec3Array> norms;
        osg::ref_ptr<osg::Vec4Array> colors;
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

        osg::Geometry* finish()
        {
            if (indices->empty()) return NULL;
            osg::Geometry* g = new osg::Geometry;
            g->setVertexArray(verts.get());
            g->setNormalArray(norms.get(), osg::Array::BIND_PER_VERTEX);
            g->setColorArray(colors.get(), osg::Array::BIND_PER_VERTEX);
            g->addPrimitiveSet(indices.get());
            g->setDataVariance(osg::Object::STATIC);
            return g;
        }
    };

    static osg::Texture2D* makeMaterialTexture(float roughness, float metallic)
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

    static void addGeode(osg::Group* group, const std::string& name, Batch& batch,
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

    // A box in the local frame (c, u = forward/along, b = right/across).
    static void boxAt(Batch& B, const osg::Vec2& c, const osg::Vec2& u,
                      float along0, float along1, float across0, float across1,
                      float z0, float z1, const osg::Vec4& cc)
    {
        osg::Vec2 b(u.y(), -u.x());
        osg::Vec3 P[4];
        P[0] = osg::Vec3(c + u * along0 + b * across0, 0.0f);
        P[1] = osg::Vec3(c + u * along1 + b * across0, 0.0f);
        P[2] = osg::Vec3(c + u * along1 + b * across1, 0.0f);
        P[3] = osg::Vec3(c + u * along0 + b * across1, 0.0f);
        osg::Vec3 up(0.0f, 0.0f, 1.0f), dn(0.0f, 0.0f, -1.0f);
        for (int i = 0; i < 4; ++i) { P[i].z() = z0; }
        osg::Vec3 T[4] = { P[0], P[1], P[2], P[3] };
        for (int i = 0; i < 4; ++i) T[i].z() = z1;

        B.face(T[0], T[1], T[2], T[3], up, cc);   // top
        B.face(P[0], P[1], P[2], P[3], dn, cc);   // bottom
        osg::Vec3 nb(-b.x(), -b.y(), 0.0f), pb(b.x(), b.y(), 0.0f);
        B.face(P[0], P[1], T[1], T[0], nb, cc);   // across0
        B.face(P[3], P[2], T[2], T[3], pb, cc);   // across1
        osg::Vec3 nu(-u.x(), -u.y(), 0.0f), pu(u.x(), u.y(), 0.0f);
        B.face(P[0], P[3], T[3], T[0], nu, cc);   // along0
        B.face(P[1], P[2], T[2], T[1], pu, cc);   // along1
    }

    // A box of half extents (hx along, hy across) centred at c.
    static void boxC(Batch& B, const osg::Vec2& c, const osg::Vec2& u,
                     float hx, float hy, float z0, float z1, const osg::Vec4& cc)
    { boxAt(B, c, u, -hx, hx, -hy, hy, z0, z1, cc); }

    static void cylinderAt(Batch& B, const osg::Vec2& c, float r, float z0, float z1,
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

    // A square-section bar from p0 to p1 (the steps' handrails and posts).
    static void barAt(Batch& B, const osg::Vec3& p0, const osg::Vec3& p1, float r,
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
            osg::Vec3 n = ((c[i] + c[j]) * 0.5f - (p0 + p1) * 0.5f);
            // the quad's own normal: perpendicular to d and the face edge
            n = (c[j] - c[i]) ^ d; if (n.length2() > 1e-12f) n.normalize();
            B.face(c[i], c[j], c[j + 4], c[i + 4], n, cc);
        }
        B.face(c[4], c[5], c[6], c[7], d, cc);
        B.face(c[0], c[1], c[2], c[3], -d, cc);
    }

    // ---------------------------------------------------------------- the plaza
    struct Plaza
    {
        std::vector<Ribbon> ribbons;
        std::vector<Corridor> cars;
        std::vector<osg::Vec2> island;   // Duffy Square island, OSG coords

        bool inCarCorridor(const osg::Vec2& p) const
        {
            for (size_t i = 0; i < cars.size(); ++i)
                if (segDistance(p, cars[i].a, cars[i].b) < cars[i].hw) return true;
            return false;
        }

        bool inRibbon(const osg::Vec2& p, float margin) const
        {
            for (size_t i = 0; i < ribbons.size(); ++i)
            {
                const Ribbon& r = ribbons[i];
                for (size_t k = 0; k + 1 < r.pts.size(); ++k)
                {
                    osg::Vec2 a(r.pts[k].x(), r.pts[k].y()), b(r.pts[k + 1].x(), r.pts[k + 1].y());
                    if (segDistance(p, a, b) < r.hw + margin) return true;
                }
            }
            return false;
        }

        bool inIsland(const osg::Vec2& p) const
        {
            if (island.size() < 3) return false;
            bool inside = false;
            for (size_t i = 0, j = island.size() - 1; i < island.size(); j = i++)
            {
                const osg::Vec2& a = island[i]; const osg::Vec2& b = island[j];
                if (((a.y() > p.y()) != (b.y() > p.y())) &&
                    (p.x() < (b.x() - a.x()) * (p.y() - a.y()) / (b.y() - a.y()) + a.x()))
                    inside = !inside;
            }
            return inside;
        }

        bool onPlaza(const osg::Vec2& p) const
        {
            if (!inRibbon(p, 0.5f) && !inIsland(p)) return false;
            return !inCarCorridor(p);
        }

        float groundAt(const osg::Vec2& p, float fallback) const
        {
            float best = fallback, bestD = 1e9f;
            for (size_t i = 0; i < ribbons.size(); ++i)
                for (size_t k = 0; k < ribbons[i].pts.size(); ++k)
                {
                    const osg::Vec3& q = ribbons[i].pts[k];
                    float d = (p - osg::Vec2(q.x(), q.y())).length();
                    if (d < bestD) { bestD = d; best = q.z(); }
                }
            return best;
        }

        // Height of the finished plaza surface (the pavement, not the asphalt).
        float pavementAt(const osg::Vec2& p, float fallback) const
        { return std::max(groundAt(p, fallback) + PLAZA_LIFT, PLAZA_SURFACE); }
    };

    // The Duffy Square island (46th-47th between the Broadway plaza and Seventh
    // Avenue) as the client's four street lines: each line's compiled centre
    // line, moved out by its half width, on the side that holds the booth.
    static std::vector<osg::Vec2> buildIslandPolygon()
    {
        struct Line { double ax, az, bx, bz, hw; };
        static const Line LINES[4] = {
            { -1191.9, 2711.4, -1172.4, 2633.8, 9.15 },   // Broadway, the plaza's east edge
            { -1167.5, 2724.7, -1139.7, 2671.6, 7.60 },   // Seventh Avenue, its west kerb
            { -1131.2, 2655.2, -1166.2, 2635.7, 4.55 },   // W 47th St, its south kerb
            { -1167.5, 2724.7, -1191.9, 2711.4, 5.20 }    // W 46th St, its north kerb
        };
        const double cx = -1157.65, cz = 2661.15;

        // Sutherland-Hodgman in the client's (x, z) plane
        std::vector<osg::Vec2> poly;
        poly.push_back(osg::Vec2(-1240.0f, 2600.0f)); poly.push_back(osg::Vec2(-1090.0f, 2600.0f));
        poly.push_back(osg::Vec2(-1090.0f, 2740.0f)); poly.push_back(osg::Vec2(-1240.0f, 2740.0f));

        for (int i = 0; i < 4; ++i)
        {
            const Line& l = LINES[i];
            double dx = l.bx - l.ax, dz = l.bz - l.az, len = sqrt(dx * dx + dz * dz);
            if (len < 1e-6) continue;
            dx /= len; dz /= len;
            // signed distance, cross(d, p - a); the side holding the booth wins
            double side = ((cx - l.ax) * (-dz) + (cz - l.az) * dx) >= 0.0 ? 1.0 : -1.0;
            // inside: side * sd(p) > hw
            std::vector<osg::Vec2> out;
            const size_t n = poly.size();
            for (size_t k = 0; k < n; ++k)
            {
                const osg::Vec2& P = poly[k]; const osg::Vec2& Q = poly[(k + 1) % n];
                double fp = side * ((P.x() - l.ax) * (-dz) + (P.y() - l.az) * dx) - l.hw;
                double fq = side * ((Q.x() - l.ax) * (-dz) + (Q.y() - l.az) * dx) - l.hw;
                if ((fp >= 0.0) != (fq >= 0.0))
                {
                    double t = fp / (fp - fq);
                    out.push_back(osg::Vec2((float)(P.x() + (Q.x() - P.x()) * t),
                                            (float)(P.y() + (Q.y() - P.y()) * t)));
                }
                if (fq >= 0.0) out.push_back(Q);
            }
            poly = out;
            if (poly.size() < 3) break;
        }
        // the client's (x, z) plane -> OSG (x, -z)
        for (size_t i = 0; i < poly.size(); ++i) poly[i].y() = -poly[i].y();
        return poly;
    }

    // ---------------------------------------------------------------- pieces
    // The compiled tiles already draw the pedestrian Broadway pieces as a
    // pavement surface (their ground shader re-kinds the plaza), so the ground
    // is not re-drawn here: only Duffy Square's lawn island, still compiled as
    // NYC Parks grass, is paved over, and the whole square is furnished.
    static unsigned int emitIslandPavers(Batch& paver, const Plaza& plaza, const osg::Vec4& cc)
    {
        if (plaza.island.size() < 3) return 0;
        osg::Vec2 c(0.0f, 0.0f);
        for (size_t i = 0; i < plaza.island.size(); ++i) c += plaza.island[i];
        c /= (float)plaza.island.size();
        // The island is compiled as the NYC Parks lawn (the client's park datum is
        // 3.51 m); the pavers sit just over it so the whole square is one surface.
        float z = std::max(plaza.pavementAt(c, 3.45f), PLAZA_SURFACE + 0.04f);
        unsigned int n = 0;
        for (size_t i = 0; i < plaza.island.size(); ++i)
        {
            const osg::Vec2& a = plaza.island[i];
            const osg::Vec2& b = plaza.island[(i + 1) % plaza.island.size()];
            // the polygon is already clipped by the four street kerbs, so no
            // carriageway filter is needed here (the graph's 7th Avenue half
            // width reaches further than the compiled kerb and would eat the
            // island's east side)
            paver.tri(osg::Vec3(c, z), osg::Vec3(a, z), osg::Vec3(b, z),
                      osg::Vec3(0.0f, 0.0f, 1.0f), cc);
            ++n;
        }
        return n;
    }

    // Furniture helpers
    static void benchAt(Batch& stone, Batch& wood, const osg::Vec2& c, const osg::Vec2& u,
                        float L, float y)
    {
        boxAt(stone, c, u, -L * 0.5f, L * 0.5f, -0.75f, 0.75f, y + 0.12f, y + 0.415f,
              col(0.37f, 0.365f, 0.355f));
        boxAt(stone, c, u, -L * 0.5f + 0.1f, L * 0.5f - 0.1f, -0.65f, 0.65f, y, y + 0.12f,
              col(0.30f, 0.295f, 0.285f));
        for (int i = 0; i < 16; ++i)
        {
            float t = -0.7425f + 0.0375f + i * 0.094f;
            boxAt(wood, c, u, -L * 0.5f + 0.02f, L * 0.5f - 0.02f, t - 0.0375f, t + 0.0375f,
                  y + 0.415f, y + 0.46f, col(0.48f, 0.35f, 0.235f));
        }
    }

    static void bollardAt(Batch& steel, const osg::Vec2& c, float y)
    {
        osg::Vec4 cc = col(0.17f, 0.18f, 0.19f);
        cylinderAt(steel, c, 0.11f, y, y + 0.92f, cc, 10);
        cylinderAt(steel, c, 0.125f, y + 0.78f, y + 0.83f, cc, 10);
    }

    static void tableAt(Batch& red, const osg::Vec2& c, float y)
    {
        osg::Vec4 cc = col(0.64f, 0.13f, 0.11f);
        cylinderAt(red, c, 0.035f, y, y + 0.72f, cc, 8);
        cylinderAt(red, c, 0.30f, y + 0.70f, y + 0.735f, cc, 16);
        cylinderAt(red, c, 0.22f, y, y + 0.03f, cc, 12);
    }

    static void chairAt(Batch& red, const osg::Vec2& c, const osg::Vec2& face, float y)
    {
        osg::Vec4 cc = col(0.64f, 0.13f, 0.11f);
        osg::Vec2 u = face; u.normalize();
        osg::Vec2 b(u.y(), -u.x());
        boxAt(red, c, u, -0.22f, 0.22f, -0.22f, 0.22f, y + 0.42f, y + 0.455f, cc);
        boxAt(red, c, u, -0.26f, -0.21f, -0.22f, 0.22f, y + 0.455f, y + 0.83f, cc);
        for (int sx = -1; sx <= 1; sx += 2)
            for (int sz = -1; sz <= 1; sz += 2)
            {
                osg::Vec2 p = c + u * (sx * 0.19f) + b * (sz * 0.19f);
                boxAt(red, p, u, -0.02f, 0.02f, -0.02f, 0.02f, y, y + 0.42f, cc);
            }
    }

    static void planterAt(Batch& pot, Batch& shrub, const osg::Vec2& c, const osg::Vec2& u,
                          float y)
    {
        boxAt(pot, c, u, -1.1f, 1.1f, -0.55f, 0.55f, y, y + 0.76f, col(0.20f, 0.21f, 0.23f));
        osg::Vec4 leaf = col(0.18f, 0.29f, 0.14f);
        cylinderAt(shrub, c, 0.62f, y + 0.72f, y + 1.1f, leaf, 8);
        cylinderAt(shrub, c, 0.34f, y + 1.1f, y + 1.35f, leaf, 8);
    }

    // TF31: the granite benches framing the plaza, the cafe sets in the gaps
    // between them, and the bollards where the plaza meets the cross streets.
    static unsigned int emitFurniture(Batch& stone, Batch& wood, Batch& steel, Batch& red,
                                      Batch& pot, Batch& shrub, const Plaza& plaza)
    {
        unsigned int pieces = 0;
        for (size_t i = 0; i < plaza.ribbons.size(); ++i)
        {
            const Ribbon& r = plaza.ribbons[i];
            if (r.hw < 5.5f) continue;

            // stations every metre along the centre line
            std::vector<Station> st;
            for (size_t k = 0; k + 1 < r.pts.size(); ++k)
            {
                const osg::Vec3& A = r.pts[k]; const osg::Vec3& B = r.pts[k + 1];
                osg::Vec2 a(A.x(), A.y()), b(B.x(), B.y());
                osg::Vec2 d = b - a; float len = d.length();
                if (len < 1e-3f) continue;
                osg::Vec2 u = d / len;
                for (float t = 0.0f; t < len; t += 1.0f)
                {
                    Station s;
                    s.p = a + u * t; s.u = u;
                    s.z = A.z() + (B.z() - A.z()) * (t / len);
                    st.push_back(s);
                }
            }
            if (st.size() < 20) continue;
            const float Lt = (float)st.size() - 1.0f;
            #define AT(s) st[(int)osg::clampBetween((s), 0.0f, Lt)]

            // bollards across each end, 1.2 m in from it, every 1.6 m
            for (int e = 0; e < 2; ++e)
            {
                float s = (e == 0) ? 1.2f : Lt - 1.2f;
                const Station& q = AT(s);
                osg::Vec2 n(q.u.y(), -q.u.x());
                for (float t = -r.hw + 0.8f; t <= r.hw - 0.8f + 1e-6f; t += 1.6f)
                {
                    osg::Vec2 p = q.p + n * t;
                    if (!plaza.onPlaza(p)) continue;
                    bollardAt(steel, p, plaza.pavementAt(p, q.z));
                    ++pieces;
                }
            }

            // the framing benches, a 7 m gap between runs, the cafe sets in it
            for (int side = -1; side <= 1; side += 2)
            {
                float off = side * (r.hw - 1.9f);
                float s = 7.0f;
                bool firstRun = true;
                while (s < Lt - 7.0f)
                {
                    bool placed = false;
                    for (int c = 0; c < 2; ++c)
                    {
                        float L = (c == 0) ? 12.0f : 9.0f;
                        if (s + L > Lt - 7.0f) continue;
                        const Station& q = AT(s + L * 0.5f);
                        osg::Vec2 n(q.u.y(), -q.u.x());
                        osg::Vec2 p = q.p + n * off;
                        // the whole footprint has to be plaza, not carriageway
                        bool fits = true;
                        for (int a = -1; a <= 1 && fits; ++a)
                            for (int b = -1; b <= 1 && fits; b += 2)
                                if (!plaza.onPlaza(p + q.u * (a * L * 0.5f) + n * (b * 0.75f)))
                                    fits = false;
                        if (!fits) continue;
                        float y = plaza.pavementAt(p, q.z);
                        benchAt(stone, wood, p, q.u, L, y);
                        pieces += 2;
                        // a planter off the run's first bench end
                        if (firstRun)
                        {
                            osg::Vec2 pp = p - q.u * (L * 0.5f + 1.6f);
                            if (plaza.onPlaza(pp))
                            {
                                planterAt(pot, shrub, pp, q.u, plaza.pavementAt(pp, q.z));
                                ++pieces;
                            }
                            firstRun = false;
                        }
                        s += L; placed = true;
                        break;
                    }
                    // the gap: two cafe tables of three chairs each
                    const Station& g = AT(s + 3.5f);
                    osg::Vec2 gn(g.u.y(), -g.u.x());
                    for (int d = -1; d <= 1; d += 2)
                    {
                        osg::Vec2 tc = g.p + gn * off + g.u * (d * 1.6f);
                        bool fits = true;
                        for (int a = -1; a <= 1 && fits; ++a)
                            for (int b = -1; b <= 1 && fits; b += 2)
                                if (!plaza.onPlaza(tc + g.u * (a * 0.95f) + gn * (b * 0.95f)))
                                    fits = false;
                        if (!fits) continue;
                        float y = plaza.pavementAt(tc, g.z);
                        tableAt(red, tc, y);
                        for (int k = 0; k < 3; ++k)
                        {
                            float ang = (k / 3.0f) * 6.2831853f + (d > 0 ? 0.5f : 0.1f);
                            osg::Vec2 dir(sinf(ang), cosf(ang));
                            osg::Vec2 ch = tc + dir * 0.66f;
                            if (!plaza.onPlaza(ch)) continue;
                            chairAt(red, ch, -dir, y);
                            ++pieces;
                        }
                        ++pieces;
                    }
                    s += placed ? 7.0f : 2.0f;
                }
            }
            #undef AT
        }
        return pieces;
    }

    // ---------------------------------------------------------------- props
    static void kioskAt(Batch& red, Batch& dark, Batch& light, const osg::Vec2& c,
                        const osg::Vec2& u, float y)
    {
        boxAt(dark, c, u, -1.35f, 1.35f, -0.95f, 0.95f, y, y + 0.12f, col(0.10f, 0.10f, 0.11f));
        boxAt(red, c, u, -1.3f, 1.3f, -0.9f, 0.9f, y + 0.12f, y + 2.55f, col(0.70f, 0.14f, 0.11f));
        boxAt(light, c, u, -1.3f, 1.3f, -0.92f, -0.88f, y + 2.05f, y + 2.35f,
              col(0.93f, 0.92f, 0.88f));
        boxAt(dark, c, u, -1.4f, 1.4f, -1.0f, 1.0f, y + 2.55f, y + 2.7f, col(0.12f, 0.12f, 0.13f));
    }

    static void cartAt(Batch& steel, Batch& dark, Batch& red, const osg::Vec2& c,
                       const osg::Vec2& u, float y)
    {
        boxAt(dark, c, u, -0.95f, 0.95f, -0.45f, 0.45f, y, y + 0.35f, col(0.12f, 0.12f, 0.13f));
        boxAt(steel, c, u, -0.95f, 0.95f, -0.45f, 0.45f, y + 0.35f, y + 1.35f,
              col(0.66f, 0.68f, 0.70f));
        boxAt(steel, c, u, -1.05f, 1.05f, -0.5f, 0.5f, y + 1.35f, y + 1.43f,
              col(0.72f, 0.74f, 0.76f));
        cylinderAt(dark, c + u * 0.6f, 0.03f, y + 1.43f, y + 2.35f, col(0.2f, 0.2f, 0.21f), 6);
        cylinderAt(red, c + u * 0.6f, 1.25f, y + 2.3f, y + 2.42f, col(0.62f, 0.12f, 0.10f), 12);
        cylinderAt(red, c + u * 0.6f, 0.55f, y + 2.42f, y + 2.62f, col(0.66f, 0.14f, 0.12f), 12);
    }

    static void posterCubeAt(Batch& dark, Batch& art, const osg::Vec2& c, const osg::Vec2& u,
                             float y, int which)
    {
        static const osg::Vec4 SHOWS[3] = { col(0.34f, 0.04f, 0.05f), col(0.05f, 0.23f, 0.42f),
                                            col(0.12f, 0.29f, 0.17f) };
        boxAt(dark, c, u, -0.68f, 0.68f, -0.68f, 0.68f, y, y + 2.1f, col(0.08f, 0.08f, 0.09f));
        osg::Vec2 b(u.y(), -u.x());
        for (int f = 0; f < 4; ++f)
        {
            osg::Vec2 dir = (f == 0) ? u : (f == 1) ? b : (f == 2) ? -u : -b;
            osg::Vec2 p = c + dir * 0.69f;
            osg::Vec2 tang(dir.y(), -dir.x());
            art.face(osg::Vec3(p - tang * 0.6f, y + 0.25f), osg::Vec3(p + tang * 0.6f, y + 0.25f),
                     osg::Vec3(p + tang * 0.6f, y + 1.95f), osg::Vec3(p - tang * 0.6f, y + 1.95f),
                     osg::Vec3(dir.x(), dir.y(), 0.0f), SHOWS[(which + f) % 3]);
        }
    }

    static void binAt(Batch& dark, const osg::Vec2& c, const osg::Vec2& u, float y)
    {
        boxAt(dark, c, u, -0.32f, 0.32f, -0.32f, 0.32f, y, y + 1.22f, col(0.17f, 0.21f, 0.27f));
        boxAt(dark, c, u, -0.36f, 0.36f, -0.36f, 0.36f, y + 1.22f, y + 1.3f,
              col(0.12f, 0.15f, 0.20f));
    }

    static void streetKioskAt(Batch& dark, Batch& screen, const osg::Vec2& c, const osg::Vec2& u,
                              float y)
    {
        osg::Vec2 b(u.y(), -u.x());
        boxAt(dark, c, u, -0.17f, 0.17f, -0.5f, 0.5f, y, y + 2.9f, col(0.10f, 0.11f, 0.12f));
        for (int f = -1; f <= 1; f += 2)
        {
            osg::Vec2 p = c + b * (f * 0.51f);
            screen.face(osg::Vec3(p - u * 0.42f, y + 0.9f), osg::Vec3(p + u * 0.42f, y + 0.9f),
                        osg::Vec3(p + u * 0.42f, y + 2.2f), osg::Vec3(p - u * 0.42f, y + 2.2f),
                        osg::Vec3(b.x() * f, b.y() * f, 0.0f), col(0.06f, 0.28f, 0.55f));
        }
    }

    static void subwayCanopyAt(Batch& dark, Batch& steel, Batch& light, const osg::Vec2& c,
                               const osg::Vec2& u, float y)
    {
        osg::Vec2 b(u.y(), -u.x());
        for (int sx = -1; sx <= 1; sx += 2)
            for (int sy = -1; sy <= 1; sy += 2)
            {
                osg::Vec2 p = c + u * (sx * 2.4f) + b * (sy * 1.4f);
                boxC(steel, p, u, 0.08f, 0.08f, y, y + 2.95f, col(0.62f, 0.65f, 0.68f));
            }
        boxAt(dark, c, u, -2.65f, 2.65f, -1.65f, 1.65f, y + 2.95f, y + 3.12f,
              col(0.11f, 0.11f, 0.12f));
        // the fascia: black band with a lit strip along its top edge
        for (int f = -1; f <= 1; f += 2)
        {
            osg::Vec2 dir = (f < 0) ? b : -b;
            osg::Vec2 p = c + dir * 1.63f;
            osg::Vec2 tang(dir.y(), -dir.x());
            dark.face(osg::Vec3(p - tang * 2.6f, y + 2.1f), osg::Vec3(p + tang * 2.6f, y + 2.1f),
                      osg::Vec3(p + tang * 2.6f, y + 3.0f), osg::Vec3(p - tang * 2.6f, y + 3.0f),
                      osg::Vec3(dir.x(), dir.y(), 0.0f), col(0.06f, 0.06f, 0.07f));
            light.face(osg::Vec3(p - tang * 2.6f, y + 2.93f), osg::Vec3(p + tang * 2.6f, y + 2.93f),
                       osg::Vec3(p + tang * 2.6f, y + 3.0f), osg::Vec3(p - tang * 2.6f, y + 3.0f),
                       osg::Vec3(dir.x(), dir.y(), 0.0f), col(0.96f, 0.94f, 0.87f));
        }
    }

    // ---------------------------------------------------------------- TKTS steps
    // Duffy Square's 27 red glass steps rising north to 4.9 m over the booth,
    // with seats for the view down the bowtie (tsqPlaza.js tpBuildSteps).
    static void buildTktsSteps(Batch& riser, Batch& tread, Batch& steel, Batch& booth, float y0)
    {
        const double cx = -1157.65, cz = 2661.15;   // client
        const double ax = 0.374, az = -0.927;       // up the steps (north)
        const double bx = -az, bz = ax;             // across (east)
        const double W = 5.75, run = 13.5, land = 3.9, top = 4.9;
        const int n = 27;
        const double dRun = run / n, dRise = top / n, s0 = -(run + land) / 2.0;

        // client (x, z) -> OSG (x, -z, y0 + height)
        #define PT(s, t, h) osg::Vec3((float)(cx + ax * (s) + bx * (t)), \
                                      (float)-(cz + az * (s) + bz * (t)), \
                                      y0 + (float)(h))
        osg::Vec3 a3((float)ax, (float)(-az), 0.0f); a3.normalize();
        osg::Vec3 b3((float)bx, (float)(-bz), 0.0f); b3.normalize();
        osg::Vec3 up(0.0f, 0.0f, 1.0f);
        osg::Vec4 cRiser = col(0.62f, 0.05f, 0.04f), cTread = col(0.34f, 0.04f, 0.03f);
        osg::Vec4 cSteel = col(0.20f, 0.21f, 0.23f);

        for (int i = 0; i < n; ++i)
        {
            double sA = s0 + i * dRun, sB = sA + dRun, yL = i * dRise, yH = (i + 1) * dRise;
            riser.face(PT(sA, -W, yL), PT(sA, W, yL), PT(sA, W, yH), PT(sA, -W, yH), -a3, cRiser);
            tread.face(PT(sA, -W, yH), PT(sA, W, yH), PT(sB, W, yH), PT(sB, -W, yH), up, cTread);
            // the sawtooth sides down to the ground
            tread.face(PT(sA, W, 0.0), PT(sB, W, 0.0), PT(sB, W, yH), PT(sA, W, yH), b3, cTread);
            tread.face(PT(sB, -W, 0.0), PT(sA, -W, 0.0), PT(sA, -W, yH), PT(sB, -W, yH), -b3, cTread);
        }
        // the top landing over the booth's north end, and its two flanks
        double sL = s0 + run, sT = sL + land, yT = top;
        tread.face(PT(sL, -W, yT), PT(sL, W, yT), PT(sT, W, yT), PT(sT, -W, yT), up, cTread);
        tread.face(PT(sL, W, 0.0), PT(sT, W, 0.0), PT(sT, W, yT), PT(sL, W, yT), b3, cTread);
        tread.face(PT(sT, -W, 0.0), PT(sL, -W, 0.0), PT(sL, -W, yT), PT(sT, -W, yT), -b3, cTread);
        // the north face against the booth
        tread.face(PT(sT, W, 0.0), PT(sT, -W, 0.0), PT(sT, -W, yT), PT(sT, W, yT), a3, cTread);
        // the booth's lit ticket windows on that face
        for (int k = 0; k < 6; ++k)
        {
            double t0 = -W + 0.7 + k * ((2.0 * W - 1.4) / 6.0);
            double t1 = t0 + (2.0 * W - 1.4) / 6.0 - 0.35;
            booth.face(PT(sT + 0.02, t1, 1.05), PT(sT + 0.02, t0, 1.05),
                       PT(sT + 0.02, t0, 2.35), PT(sT + 0.02, t1, 2.35), a3,
                       col(0.96f, 0.94f, 0.87f));
        }

        // handrails 1.0 m over the nosings, posts every four steps
        for (int f = -1; f <= 1; f += 2)
        {
            float t = (float)(f * (W - 0.08));
            barAt(steel, PT(s0, t, 1.0 + dRise), PT(sL, t, yT + 1.0), 0.06f, cSteel);
            barAt(steel, PT(sL, t, yT + 1.0), PT(sT, t, yT + 1.0), 0.06f, cSteel);
            for (int i = 0; i <= n; i += 4)
            {
                double s = s0 + std::min(i, n) * dRun;
                double h = std::min(i + 1, n) * dRise;
                barAt(steel, PT(s, t, h), PT(s, t, h + 1.0), 0.05f, cSteel);
            }
        }
        #undef PT
    }



    // A standing bronze figure over the local primitives (this file predates the
    // shared kit): legs, tapered torso, shoulders, arms and a head; pose 1 holds
    // a book, pose 2 a cane.
    static void statueFigure(Batch& B, const osg::Vec2& c, float yaw, float u,
                             int pose, const osg::Vec4& cc)
    {
        osg::Vec2 f(cosf(yaw), sinf(yaw)), s2(-f.y(), f.x());
        for (int k = -1; k <= 1; k += 2)
            cylinderAt(B, c + s2 * (0.11f * u * k), 0.085f * u, 0.0f, 0.92f * u, cc, 6);
        cylinderAt(B, c, 0.17f * u, 0.86f * u, 1.06f * u, cc, 6);
        cylinderAt(B, c, 0.16f * u, 1.06f * u, 1.42f * u, cc, 6);
        cylinderAt(B, c, 0.20f * u, 1.42f * u, 1.52f * u, cc, 6);
        cylinderAt(B, c, 0.06f * u, 1.50f * u, 1.58f * u, cc, 6);
        cylinderAt(B, c, 0.115f * u, 1.56f * u, 1.60f * u, cc, 8);
        cylinderAt(B, c, 0.135f * u, 1.60f * u, 1.72f * u, cc, 8);
        for (int k = -1; k <= 1; k += 2)
        {
            osg::Vec2 sh = c + s2 * (0.20f * u * k);
            cylinderAt(B, sh, 0.07f * u, 1.24f * u, 1.46f * u, cc, 6);
            osg::Vec2 elbow = sh + s2 * (0.05f * u * k);
            if (pose == 1) elbow = sh + f * (0.10f * u);
            cylinderAt(B, elbow, 0.06f * u, 1.00f * u, 1.24f * u, cc, 6);
        }
        if (pose == 1)
            boxAt(B, c + f * (0.20f * u), s2, -0.13f * u, 0.13f * u, -0.05f * u, 0.05f * u,
                  1.02f * u, 1.20f * u, cc);
        else if (pose == 2)
        {
            // the cane from the right hand to the ground
            osg::Vec2 hand = c - s2 * (0.25f * u);
            boxAt(B, hand, f, -0.022f * u, 0.022f * u, -0.022f * u, 0.022f * u,
                  0.0f, 1.0f * u, cc);
        }
    }

    // Father Duffy and George M. Cohan (client tsqPlaza TF32): Duffy with his
    // Celtic cross 4.6 m before the red steps' foot, facing down the Square;
    // Cohan at the island's south end, hat on the plinth beside him.
    static unsigned int buildStatues(Batch& stone, Batch& bronze,
                                     const Plaza& plaza, float groundY)
    {
        // the steps' frame: cx,cz (client), axis, foot station
        const osg::Vec2 stepsC(-1157.65f, 2661.15f);
        const osg::Vec2 axis(0.374f, -0.927f);
        const float footS = -8.7f;

        // Duffy: 4.6 m along the axis *behind* the foot (down the Square)
        osg::Vec2 duffyC = stepsC + axis * (footS - 4.6f);
        osg::Vec2 duffy(duffyC.x(), -duffyC.y());
        float y = std::max(plaza.pavementAt(duffy, groundY), PLAZA_SURFACE);
        float yaw = atan2f(-axis.y(), axis.x());     // facing down the Square

        // the plinth and the cross behind
        boxAt(stone, duffy, osg::Vec2(axis.x(), -axis.y()), -1.1f, 1.1f, -1.1f, 1.1f,
              y, y + 0.9f, col(0.52f, 0.50f, 0.46f));
        boxAt(stone, duffy, osg::Vec2(axis.x(), -axis.y()), -0.9f, 0.9f, -0.9f, 0.9f,
              y + 0.9f, y + 1.5f, col(0.46f, 0.44f, 0.40f));
        osg::Vec2 crossC = duffy + osg::Vec2(-axis.x(), axis.y()) * 1.9f;
        float cy = y + 0.9f;
        boxAt(stone, crossC, osg::Vec2(axis.x(), -axis.y()), -0.28f, 0.28f, -0.28f, 0.28f,
              cy, cy + 4.4f, col(0.50f, 0.48f, 0.43f));
        boxAt(stone, crossC + osg::Vec2(0.0f, 0.0f), osg::Vec2(axis.x(), -axis.y()),
              -1.35f, 1.35f, -0.24f, 0.24f, cy + 2.55f, cy + 3.05f, col(0.50f, 0.48f, 0.43f));
        // the ring around the crossing
        for (int k = 0; k < 12; ++k)
        {
            float a0 = 6.2831853f * k / 12.0f;
            osg::Vec2 p = crossC + osg::Vec2(cosf(a0), sinf(a0)) * 0.85f;
            cylinderAt(stone, p, 0.12f, cy + 2.35f, cy + 3.25f, col(0.50f, 0.48f, 0.43f), 6);
        }
        statueFigure(bronze, duffy, yaw, 1.05f, 1, col(0.30f, 0.36f, 0.28f));

        // Cohan: the island's south end (46th St side), facing north
        osg::Vec2 cohan(-1163.0f, -2707.0f);
        float y2 = std::max(plaza.pavementAt(cohan, groundY), PLAZA_SURFACE);
        boxAt(stone, cohan, osg::Vec2(1.0f, 0.0f), -0.95f, 0.95f, -0.95f, 0.95f,
              y2, y2 + 1.35f, col(0.50f, 0.48f, 0.44f));
        statueFigure(bronze, cohan, -1.5708f, 1.05f, 2, col(0.32f, 0.36f, 0.30f));
        // the hat on the plinth
        cylinderAt(stone, cohan + osg::Vec2(0.55f, 0.0f), 0.20f, y2 + 1.35f, y2 + 1.62f,
                   col(0.34f, 0.30f, 0.26f), 10);
        cylinderAt(stone, cohan + osg::Vec2(0.55f, 0.0f), 0.34f, y2 + 1.35f, y2 + 1.40f,
                   col(0.34f, 0.30f, 0.26f), 10);
        return 2;
    }


    // The Kestrel Theatre's marquee on 1515 Broadway (client tsqPlaza MQ32): a
    // dark box 16 m wide, 2.2 m deep and 1.6 m tall, its front and ends carrying
    // one cell of the ad atlas (the wordmark reads as the show's name), and a lit
    // soffit under it.
    static unsigned int buildKestrelMarquee(osg::Group* group, Batch& dark, Batch& light)
    {
        // a: west end, b: east end of the frontage (client x, z); n: out of the wall
        const osg::Vec2 a(-1229.8f, -2798.3f), b(-1253.6f, -2841.8f);
        osg::Vec2 e = b - a; float L = e.length();
        if (L < 8.0f) return 0;
        e /= L;
        osg::Vec2 n(0.88f, -0.48f); n.normalize();
        osg::Vec2 c = (a + b) * 0.5f;

        const float W = 16.0f, H = 1.6f, D = 2.2f, Y0 = 4.6f;
        const osg::Vec2 u = e;
        boxAt(dark, c, u, -W * 0.5f, W * 0.5f, 0.0f, D, Y0, Y0 + H, col(0.16f, 0.16f, 0.17f));
        boxAt(light, c, u, -W * 0.5f + 0.2f, W * 0.5f - 0.2f, 0.2f, D - 0.2f, Y0 - 0.02f,
              Y0 + 0.02f, col(0.86f, 0.83f, 0.72f));

        // the textured face: front and the two ends, all one cell of the atlas
        osg::Image* atlas = valdradaAdsImage(MISC_DIR + "LXGWFasmartGothic.ttf");
        if (!atlas) return 1;
        const int GRID = 4;
        const int cell = 1;                     // HALCYON / NOW PLAYING
        const int col = cell % GRID, row = cell / GRID;
        const float u0 = (float)col / GRID, u1 = (float)(col + 1) / GRID;
        const float v1 = 1.0f - (float)row / GRID, v0 = 1.0f - (float)(row + 1) / GRID;

        osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array;
        osg::ref_ptr<osg::Vec2Array> ta = new osg::Vec2Array;
        osg::ref_ptr<osg::DrawElementsUInt> de = new osg::DrawElementsUInt(GL_TRIANGLES);
        const osg::Vec2 n2(n.x(), n.y());
        const float top = Y0 + H - 0.1f;
        struct Quad { osg::Vec2 p[4]; };
        Quad quads[3];
        // front, then the two ends
        quads[0].p[0] = c - u * (W * 0.5f) + n2 * D + osg::Vec2(0.0f, 0.0f);
        quads[0].p[1] = c + u * (W * 0.5f) + n2 * D;
        quads[0].p[2] = quads[0].p[1]; quads[0].p[3] = quads[0].p[0];
        quads[1].p[0] = c - u * (W * 0.5f);
        quads[1].p[1] = c - u * (W * 0.5f) + n2 * D;
        quads[1].p[2] = quads[1].p[1]; quads[1].p[3] = quads[1].p[0];
        quads[2].p[0] = c + u * (W * 0.5f) + n2 * D;
        quads[2].p[1] = c + u * (W * 0.5f);
        quads[2].p[2] = quads[2].p[1]; quads[2].p[3] = quads[2].p[0];
        for (int q = 0; q < 3; ++q)
        {
            unsigned int base = (unsigned int)va->size();
            va->push_back(osg::Vec3(quads[q].p[0], Y0));
            va->push_back(osg::Vec3(quads[q].p[1], Y0));
            va->push_back(osg::Vec3(quads[q].p[2], top));
            va->push_back(osg::Vec3(quads[q].p[3], top));
            ta->push_back(osg::Vec2(u0, v0)); ta->push_back(osg::Vec2(u1, v0));
            ta->push_back(osg::Vec2(u1, v1)); ta->push_back(osg::Vec2(u0, v1));
            de->push_back(base); de->push_back(base + 1); de->push_back(base + 2);
            de->push_back(base); de->push_back(base + 2); de->push_back(base + 3);
        }
        osg::Geometry* geom = new osg::Geometry;
        geom->setVertexArray(va.get());
        geom->setTexCoordArray(0, ta.get());
        osg::ref_ptr<osg::Vec4Array> ca = new osg::Vec4Array;
        ca->push_back(osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f)); geom->setColorArray(ca.get(), osg::Array::BIND_OVERALL);
        geom->addPrimitiveSet(de.get());
        osg::Geode* geode = new osg::Geode;
        geode->setName("valdrada_tsq_marquee_face");
        geode->addDrawable(geom);
        geode->getOrCreateStateSet()->setTextureAttributeAndModes(
            0, new osg::Texture2D(atlas), osg::StateAttribute::ON);
        geode->getOrCreateStateSet()->setTextureAttributeAndModes(
            3, makeMaterialTexture(0.55f, 0.0f), osg::StateAttribute::ON);
        osgVerse::Pipeline::setPipelineMask(*geode, DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK,
            osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
        group->addChild(geode);
        return 1;
    }

    // The armed forces recruiting station on the 43rd Street island (client
    // tf32 station()): stainless walls 4.6 m high on the measured footprint, a
    // roof slab, the neon flag on both long faces and the name over dark glass
    // on the two ends. The compiled building on the footprint is dropped by
    // Ctl1BuildingFilter (see valdrada_main.cpp).
    static unsigned int buildRecruitingStation(Batch& steel, Batch& glass, Batch& sign,
                                               Batch& red, Batch& blue, const Plaza& plaza)
    {
        const osg::Vec2 ring[4] = { osg::Vec2(-1264.4f, -2914.1f), osg::Vec2(-1260.7f, -2915.6f),
                                    osg::Vec2(-1265.3f, -2928.1f), osg::Vec2(-1270.9f, -2925.3f) };
        osg::Vec2 c(0.0f, 0.0f);
        for (int i = 0; i < 4; ++i) c += ring[i];
        c /= 4.0f;
        const float y = std::max(plaza.pavementAt(c, 3.45f), PLAZA_SURFACE);
        const float H = 4.6f;

        for (int i = 0; i < 4; ++i)
        {
            const osg::Vec2& a = ring[i];
            const osg::Vec2& b = ring[(i + 1) % 4];
            osg::Vec2 e = b - a; float len = e.length();
            if (len < 1e-3f) continue;
            osg::Vec2 u = e / len, n(u.y(), -u.x());      // outward normal
            osg::Vec2 mid = (a + b) * 0.5f;
            if ((mid - c) * n < 0.0f) n = -n;

            // the stainless wall (0.2 thick, its face just inside the ring)
            boxAt(steel, mid, u, -len * 0.5f, len * 0.5f, -0.1f, 0.06f, y, y + H, col(0.62f, 0.64f, 0.66f));
            if (len > 10.0f)
            {
                // the long faces carry the flag: stripes with a canton, read as
                // the neon banner from across the square
                float fw = len - 0.7f, fh = H - 1.1f, fy = y + 0.55f;
                osg::Vec4 white = col(0.86f, 0.85f, 0.80f), stripes = col(0.62f, 0.10f, 0.12f);
                boxAt(sign, mid, u, -fw * 0.5f, fw * 0.5f, 0.06f, 0.10f, fy, fy + fh, white);
                for (int k = 0; k < 7; ++k)
                {
                    float z0 = fy + fh * (float)k / 7.0f;
                    boxAt(red, mid, u, -fw * 0.5f, fw * 0.5f, 0.10f, 0.12f,
                          z0 + fh / 14.0f * 0.55f, z0 + fh / 14.0f * 1.45f, stripes);
                }
                boxAt(blue, mid, u, -fw * 0.5f, -fw * 0.5f + fw * 0.38f, 0.12f, 0.14f,
                      fy + fh * 0.54f, fy + fh, col(0.12f, 0.16f, 0.42f));
            }
            else
            {
                // the ends: dark glass under the station's name
                boxAt(glass, mid, u, -len * 0.5f + 0.4f, len * 0.5f - 0.4f, 0.06f, 0.09f,
                      y + 0.1f, y + 2.8f, col(0.10f, 0.10f, 0.12f));
                boxAt(sign, mid, u, -len * 0.5f + 0.25f, len * 0.5f - 0.25f, 0.09f, 0.12f,
                      y + 3.05f, y + 3.05f + len * 0.125f, col(0.84f, 0.82f, 0.74f));
            }
        }

        // the roof slab, a little larger than the footprint: the long axis is the
        // edge from ring[1] to ring[2], the short one from ring[0] to ring[1]
        osg::Vec2 eLong(ring[2] - ring[1]), eShort(ring[1] - ring[0]);
        float hl = eLong.length() * 0.5f + 0.5f, hs = eShort.length() * 0.5f + 0.5f;
        eLong.normalize();
        boxAt(steel, c, eLong, -hl, hl, -hs, hs, y + H, y + H + 0.3f, col(0.58f, 0.60f, 0.62f));
        return 1;
    }

    // The street pieces along the plaza: per block a red kiosk, a poster cube
    // and a food cart at its north end, compactor bins and a street kiosk at
    // its south end, and the subway canopy on the 42nd-43rd block.
    static unsigned int emitProps(Batch& red, Batch& steel, Batch& dark, Batch& light,
                                  Batch& art, const Plaza& plaza)
    {
        static const int PLAN[5][3] = {   // kiosk side, cart side, bins side
            {  0,  1, -1 }, { -1,  1,  1 }, {  1, -1, -1 }, { -1,  1,  1 }, {  1, -1, -1 }
        };
        unsigned int pieces = 0;
        for (size_t i = 0; i < plaza.ribbons.size(); ++i)
        {
            const Ribbon& r = plaza.ribbons[i];
            if (r.hw < 5.5f) continue;

            std::vector<Station> st;
            for (size_t k = 0; k + 1 < r.pts.size(); ++k)
            {
                const osg::Vec3& A = r.pts[k]; const osg::Vec3& B = r.pts[k + 1];
                osg::Vec2 a(A.x(), A.y()), b(B.x(), B.y());
                osg::Vec2 d = b - a; float len = d.length();
                if (len < 1e-3f) continue;
                osg::Vec2 u = d / len;
                for (float t = 0.0f; t < len; t += 1.0f)
                {
                    Station s;
                    s.p = a + u * t; s.u = u;
                    s.z = A.z() + (B.z() - A.z()) * (t / len);
                    st.push_back(s);
                }
            }
            if (st.size() < 50) continue;
            float Lt = (float)st.size() - 1.0f;
            int blk = (int)floorf((3032.1f + r.pts[0].y()) / 80.0f + 0.5f);
            blk = osg::clampBetween(blk, 0, 4);
            float off = r.hw - 1.9f;

            #define STATION(s) st[(int)osg::clampBetween((s), 0.0f, Lt)]

            auto emit = [&](const osg::Vec2& p, const osg::Vec2& u, float hl, float hw2) -> bool
            {
                osg::Vec2 n(u.y(), -u.x());
                if (!plaza.onPlaza(p)) return false;
                for (int a = -1; a <= 1; ++a)
                    for (int b = -1; b <= 1; b += 2)
                        if (!plaza.onPlaza(p + u * (a * hl) + n * (b * hw2))) return false;
                return true;
            };

            // north end: kiosk, poster cube, food cart
            {
                const Station& q = STATION(Lt - 3.3f);
                osg::Vec2 n(q.u.y(), -q.u.x());
                if (PLAN[blk][0] != 0)
                {
                    osg::Vec2 p = q.p + n * (PLAN[blk][0] * off);
                    if (emit(p, q.u, 1.3f, 0.9f))
                    {
                        kioskAt(red, dark, light, p, q.u, plaza.pavementAt(p, q.z));
                        ++pieces;
                    }
                }
                if (PLAN[blk][1] != 0)
                {
                    osg::Vec2 p = q.p + n * (PLAN[blk][1] * off);
                    if (emit(p, q.u, 0.95f, 0.45f))
                    {
                        cartAt(steel, dark, red, p, q.u, plaza.pavementAt(p, q.z));
                        ++pieces;
                    }
                }
                if (PLAN[blk][0] != 0)
                {
                    const Station& q2 = STATION(Lt - 6.7f);
                    osg::Vec2 n2(q2.u.y(), -q2.u.x());
                    osg::Vec2 p = q2.p + n2 * (PLAN[blk][0] * off);
                    if (emit(p, q2.u, 0.68f, 0.68f))
                    {
                        posterCubeAt(dark, art, p, q2.u, plaza.pavementAt(p, q2.z), blk);
                        ++pieces;
                    }
                }
            }
            // south end: compactor bins and the street kiosk opposite them
            {
                const Station& q = STATION(3.0f);
                osg::Vec2 n(q.u.y(), -q.u.x());
                for (int k = 0; k < 2; ++k)
                {
                    osg::Vec2 p = q.p + n * (PLAN[blk][2] * off) + q.u * (k * 1.6f);
                    if (!emit(p, q.u, 0.32f, 0.32f)) continue;
                    binAt(dark, p, q.u, plaza.pavementAt(p, q.z));
                    ++pieces;
                }
                osg::Vec2 p = q.p + n * (-PLAN[blk][2] * off);
                if (emit(p, q.u, 0.17f, 0.5f))
                {
                    streetKioskAt(dark, art, p, q.u, plaza.pavementAt(p, q.z));
                    ++pieces;
                }
            }
            // the 42nd-43rd block carries the subway canopy, open toward 42nd St
            if (blk == 0)
            {
                const Station& q = STATION(16.0f);
                if (emit(q.p, q.u, 2.55f, 1.55f))
                {
                    subwayCanopyAt(dark, steel, light, q.p, q.u, plaza.pavementAt(q.p, q.z));
                    ++pieces;
                }
            }
            #undef STATION
        }
        return pieces;
    }
}

osg::Group* createValdradaTimesSquare()
{
    osgVerse::Ctl1RoadGraphManager* graph = osgVerse::Ctl1RoadGraphManager::instance();
    if (!graph) return NULL;
    const std::vector<osgVerse::Ctl1RoadEdge>& edges = graph->getEdges();

    Plaza plaza;
    std::vector<std::pair<osg::Vec2, osg::Vec2> > carEnds;   // (end point, outward direction)
    std::vector<std::pair<std::string, float> > carEndNames;
    float groundSum = 0.0f; unsigned int groundCount = 0;

    for (size_t i = 0; i < edges.size(); ++i)
    {
        const osgVerse::Ctl1RoadEdge& e = edges[i];
        if (e.pts.size() < 2 || e.level != 0) continue;
        bool inBox = false;
        for (size_t k = 0; k < e.pts.size() && !inBox; ++k)
        {
            const osg::Vec3& p = e.pts[k];
            if (p.x() > BOX_X0 - 40.0f && p.x() < BOX_X1 + 40.0f &&
                p.y() > BOX_Y0 - 40.0f && p.y() < BOX_Y1 + 40.0f) inBox = true;
        }
        if (!inBox) continue;

        if (e.pedestrian)
        {
            // the Broadway plaza ribbons are the only named pedestrian pieces
            // the tiles compile through Times Square
            std::string name = e.name;
            for (size_t c = 0; c < name.size(); ++c) name[c] = (char)toupper(name[c]);
            if (name.find("BROADWAY") == std::string::npos) continue;
            Ribbon r; r.pts = e.pts; r.hw = e.width * 0.5f; r.name = e.name;
            plaza.ribbons.push_back(r);
            OSG_INFO << "[Valdrada] times square ribbon: " << e.name << " width = " << e.width
                     << " from " << e.pts.front() << " to " << e.pts.back() << std::endl;
            for (size_t k = 0; k < e.pts.size(); ++k)
            { groundSum += e.pts[k].z(); ++groundCount; }
        }
        else if (e.rclass <= 4)
        {
            for (size_t k = 0; k + 1 < e.pts.size(); ++k)
            {
                Corridor c;
                c.a = osg::Vec2(e.pts[k].x(), e.pts[k].y());
                c.b = osg::Vec2(e.pts[k + 1].x(), e.pts[k + 1].y());
                c.hw = e.width * 0.5f;
                plaza.cars.push_back(c);
            }
            // CSCL stops a cross street at both edges of the plaza; the junction
            // asphalt between the two ends is still that street's carriageway
            osg::Vec2 p0(e.pts.front().x(), e.pts.front().y());
            osg::Vec2 p1(e.pts.back().x(), e.pts.back().y());
            osg::Vec2 d0 = p0 - osg::Vec2(e.pts[1].x(), e.pts[1].y());
            osg::Vec2 d1 = p1 - osg::Vec2(e.pts[e.pts.size() - 2].x(), e.pts[e.pts.size() - 2].y());
            if (d0.length2() > 1e-6f) { d0.normalize(); carEnds.push_back(std::make_pair(p0, d0)); carEndNames.push_back(std::make_pair(e.name, e.width * 0.5f)); }
            if (d1.length2() > 1e-6f) { d1.normalize(); carEnds.push_back(std::make_pair(p1, d1)); carEndNames.push_back(std::make_pair(e.name, e.width * 0.5f)); }
        }
    }
    if (plaza.ribbons.empty())
    {
        OSG_INFO << "[Valdrada] times square: no Broadway plaza ribbon in the road graph yet" << std::endl;
        return NULL;
    }

    // bridge the pairs of ends that face each other across the plaza
    for (size_t a = 0; a < carEnds.size(); ++a)
        for (size_t b = 0; b < carEnds.size(); ++b)
        {
            if (a == b || carEndNames[a].first != carEndNames[b].first) continue;
            osg::Vec2 g = carEnds[b].first - carEnds[a].first;
            float len = g.length();
            if (len < 1.0f || len > 32.0f) continue;
            g /= len;
            if ((g * carEnds[a].second) < 0.96f) continue;
            if ((carEnds[a].second * carEnds[b].second) > -0.9f) continue;
            Corridor c;
            c.a = carEnds[a].first; c.b = carEnds[b].first;
            c.hw = osg::minimum(carEndNames[a].second, carEndNames[b].second);
            plaza.cars.push_back(c);
        }

    plaza.island = buildIslandPolygon();
    float groundY = groundCount ? (groundSum / groundCount) : 3.45f;

    osg::ref_ptr<osg::Group> group = new osg::Group;
    group->setName("valdrada_times_square");

    // sRGB values: the deferred lighting gamma-decodes the G-Buffer diffuse.
    // sRGB values: the deferred lighting gamma-decodes the G-Buffer diffuse.
    const osg::Vec4 cPaver = col(0.360f, 0.350f, 0.335f);
    Batch paver, stone, wood, steel, red, pot, shrub, dark, light, art, riser, tread, booth, bronze;
    unsigned int nPaver = emitIslandPavers(paver, plaza, cPaver);
    unsigned int nFurn = emitFurniture(stone, wood, steel, red, pot, shrub, plaza);
    unsigned int nProps = emitProps(red, steel, dark, light, art, plaza);
    buildTktsSteps(riser, tread, steel, booth, std::max(groundY + PLAZA_LIFT, PLAZA_SURFACE));
    unsigned int nStation = buildRecruitingStation(steel, dark, light, red, art, plaza);
    unsigned int nStatues = buildStatues(stone, bronze, plaza, groundY);
    unsigned int nMarquee = buildKestrelMarquee(group.get(), dark, light);

    addGeode(group.get(), "valdrada_tsq_pavers", paver, 0.92f, 0.0f);
    addGeode(group.get(), "valdrada_tsq_stone", stone, 0.78f, 0.02f);
    addGeode(group.get(), "valdrada_tsq_wood", wood, 0.74f, 0.0f);
    addGeode(group.get(), "valdrada_tsq_steel", steel, 0.40f, 0.65f);
    addGeode(group.get(), "valdrada_tsq_red", red, 0.46f, 0.25f);
    addGeode(group.get(), "valdrada_tsq_planter", pot, 0.60f, 0.40f);
    addGeode(group.get(), "valdrada_tsq_shrub", shrub, 0.95f, 0.0f);
    addGeode(group.get(), "valdrada_tsq_dark", dark, 0.45f, 0.50f);
    addGeode(group.get(), "valdrada_tsq_signs", light, 0.55f, 0.0f);
    addGeode(group.get(), "valdrada_tsq_posters", art, 0.55f, 0.0f);
    addGeode(group.get(), "valdrada_tsq_tkts_risers", riser, 0.35f, 0.0f);
    addGeode(group.get(), "valdrada_tsq_tkts_steps", tread, 0.30f, 0.0f);
    addGeode(group.get(), "valdrada_tsq_tkts_windows", booth, 0.55f, 0.0f);
    addGeode(group.get(), "valdrada_tsq_statues", bronze, 0.42f, 0.65f);

    OSG_NOTICE << "[Valdrada] times square: " << plaza.ribbons.size() << " plaza ribbons, "
               << plaza.cars.size() << " carriageway pieces, " << nPaver << " island paver tris, "
               << nFurn << " furniture pieces, " << nProps << " street pieces, ground = "
               << groundY << std::endl;
    return group.release();
}
