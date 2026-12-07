#include "valdrada_bridges.h"
#include "valdrada_data.h"
#include <osg/Array>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/LOD>
#include <osg/Notify>
#include <osg/PrimitiveSet>
#include <osg/StateSet>
#include <pipeline/Pipeline.h>
#include <picojson.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>

namespace
{
    const osg::Vec3 UP(0.0f, 0.0f, 1.0f);

    static float srgbChannel(float c)
    {
        return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
    }
    static osg::Vec4 srgb(float r, float g, float b)
    {
        return osg::Vec4(srgbChannel(r), srgbChannel(g), srgbChannel(b), 1.0f);
    }

    static const osg::Vec4 C_DECK = srgb(0.16f, 0.16f, 0.15f);
    static const osg::Vec4 C_ASPHALT = srgb(0.17f, 0.17f, 0.16f);
    static const osg::Vec4 C_CONCRETE = srgb(0.54f, 0.53f, 0.50f);
    static const osg::Vec4 C_STONE = srgb(0.62f, 0.56f, 0.46f);
    static const osg::Vec4 C_STEEL = srgb(0.28f, 0.31f, 0.33f);
    static const osg::Vec4 C_RED_STEEL = srgb(0.55f, 0.24f, 0.18f);
    static const osg::Vec4 C_CABLE = srgb(0.68f, 0.69f, 0.68f);
    static const osg::Vec4 C_RAIL = srgb(0.43f, 0.45f, 0.44f);
    static const osg::Vec4 C_LINE_W = srgb(0.84f, 0.83f, 0.79f);
    static const osg::Vec4 C_LINE_Y = srgb(0.82f, 0.64f, 0.14f);

    static double num(const picojson::value& v, const char* key, double def = 0.0)
    {
        if (!v.is<picojson::object>() || !v.contains(key)) return def;
        const picojson::value& x = v.get(key);
        return x.is<double>() ? x.get<double>() : def;
    }
    static std::string text(const picojson::value& v, const char* key,
                            const std::string& def = std::string())
    {
        if (!v.is<picojson::object>() || !v.contains(key)) return def;
        const picojson::value& x = v.get(key);
        return x.is<std::string>() ? x.get<std::string>() : def;
    }
    static bool boolean(const picojson::value& v, const char* key, bool def = false)
    {
        if (!v.is<picojson::object>() || !v.contains(key)) return def;
        const picojson::value& x = v.get(key);
        return x.is<bool>() ? x.get<bool>() : def;
    }
    static bool numberArray(const picojson::value& v, double& a, double& b, double& c)
    {
        if (!v.is<picojson::array>()) return false;
        const picojson::array& q = v.get<picojson::array>();
        if (q.size() < 3 || !q[0].is<double>() || !q[1].is<double>() || !q[2].is<double>())
            return false;
        a = q[0].get<double>(); b = q[1].get<double>(); c = q[2].get<double>();
        return true;
    }
    // Client world is [east, up, south]; osgVerse is Z-up with Y = -south.
    static osg::Vec3 toOsg(double x, double up, double south)
    { return osg::Vec3((float)x, (float)(-south), (float)up); }
    static double flatDistance(const osg::Vec3& a, const osg::Vec3& b)
    {
        float dx = a.x() - b.x(), dy = a.y() - b.y();
        return sqrt((double)(dx * dx + dy * dy));
    }

    struct Batch
    {
        osg::ref_ptr<osg::Vec3Array> verts;
        osg::ref_ptr<osg::Vec3Array> norms;
        osg::ref_ptr<osg::Vec4Array> colors;
        osg::ref_ptr<osg::DrawElementsUInt> indices;

        Batch() : verts(new osg::Vec3Array), norms(new osg::Vec3Array),
                  colors(new osg::Vec4Array), indices(new osg::DrawElementsUInt(GL_TRIANGLES)) {}

        void triangle(const osg::Vec3& a, const osg::Vec3& b, const osg::Vec3& c,
                      const osg::Vec4& color)
        {
            osg::Vec3 n = (b - a) ^ (c - a);
            if (n.length2() < 1e-12f) return;
            n.normalize();
            unsigned int base = (unsigned int)verts->size();
            verts->push_back(a); verts->push_back(b); verts->push_back(c);
            norms->push_back(n); norms->push_back(n); norms->push_back(n);
            colors->push_back(color); colors->push_back(color); colors->push_back(color);
            indices->push_back(base); indices->push_back(base + 1); indices->push_back(base + 2);
        }
        void quad(const osg::Vec3& a, const osg::Vec3& b, const osg::Vec3& c,
                  const osg::Vec3& d, const osg::Vec4& color)
        { triangle(a, b, c, color); triangle(a, c, d, color); }

        void beam(const osg::Vec3& p0, const osg::Vec3& p1, float radius,
                  const osg::Vec4& color, int sides = 6)
        {
            osg::Vec3 d = p1 - p0;
            if (d.length2() < 1e-8f) return;
            d.normalize();
            osg::Vec3 ref = fabs(d.z()) > 0.94f ? osg::Vec3(0.0f, 1.0f, 0.0f) : UP;
            osg::Vec3 u = d ^ ref; u.normalize();
            osg::Vec3 v = d ^ u; v.normalize();
            for (int i = 0; i < sides; ++i)
            {
                float a0 = 6.2831853f * (float)i / (float)sides;
                float a1 = 6.2831853f * (float)(i + 1) / (float)sides;
                osg::Vec3 r0 = u * (cosf(a0) * radius) + v * (sinf(a0) * radius);
                osg::Vec3 r1 = u * (cosf(a1) * radius) + v * (sinf(a1) * radius);
                quad(p0 + r0, p0 + r1, p1 + r1, p1 + r0, color);
            }
        }

        void box(const osg::Vec3& p0, const osg::Vec3& p1, float width, float height,
                 const osg::Vec4& color)
        {
            osg::Vec3 d = p1 - p0;
            if (d.length2() < 1e-8f) return;
            d.normalize();
            osg::Vec3 ref = fabs(d.z()) > 0.94f ? osg::Vec3(0.0f, 1.0f, 0.0f) : UP;
            osg::Vec3 u = d ^ ref; u.normalize();
            osg::Vec3 v = d ^ u; v.normalize();
            u *= width * 0.5f; v *= height * 0.5f;
            osg::Vec3 a = p0 - u - v, b = p0 + u - v, c = p0 + u + v, e = p0 - u + v;
            osg::Vec3 A = p1 - u - v, B = p1 + u - v, C = p1 + u + v, E = p1 - u + v;
            quad(a, b, B, A, color); quad(b, c, C, B, color);
            quad(c, e, E, C, color); quad(e, a, A, E, color);
            quad(e, c, b, a, color); quad(A, B, C, E, color);
        }

        void taperedColumn(const osg::Vec3& p0, const osg::Vec3& p1,
                           float size0, float size1, const osg::Vec4& color)
        {
            osg::Vec3 d = p1 - p0;
            if (d.length2() < 1e-8f) return;
            d.normalize();
            osg::Vec3 u = osg::Vec3(-d.y(), d.x(), 0.0f);
            if (u.length2() < 1e-8f) u.set(1.0f, 0.0f, 0.0f);
            u.normalize();
            osg::Vec3 v = d ^ u; v.normalize();
            u *= 0.5f; v *= 0.5f;
            osg::Vec3 b0 = p0 - u * size0 - v * size0, b1 = p0 + u * size0 - v * size0;
            osg::Vec3 b2 = p0 + u * size0 + v * size0, b3 = p0 - u * size0 + v * size0;
            osg::Vec3 t0 = p1 - u * size1 - v * size1, t1 = p1 + u * size1 - v * size1;
            osg::Vec3 t2 = p1 + u * size1 + v * size1, t3 = p1 - u * size1 + v * size1;
            quad(b0, b1, t1, t0, color); quad(b1, b2, t2, t1, color);
            quad(b2, b3, t3, t2, color); quad(b3, b0, t0, t3, color);
            quad(t3, t2, t1, t0, color);
        }

        osg::Geometry* finish()
        {
            if (indices->empty()) return NULL;
            osg::Geometry* geom = new osg::Geometry;
            geom->setVertexArray(verts.get());
            geom->setNormalArray(norms.get());
            geom->setNormalBinding(osg::Geometry::BIND_PER_VERTEX);
            geom->setColorArray(colors.get());
            geom->setColorBinding(osg::Geometry::BIND_PER_VERTEX);
            geom->addPrimitiveSet(indices.get());
            geom->setDataVariance(osg::Object::STATIC);
            return geom;
        }
    };

    struct TowerSpec
    {
        double s, x, z, y;
        TowerSpec() : s(-1.0), x(0.0), z(0.0), y(0.0) {}
    };
    struct LayoutSpec
    {
        std::vector<TowerSpec> towers, anchors;
        std::vector<double> main, side, piers;
        double yMid, yAnch;
        std::vector<std::pair<double, double> > arches;
        std::string kind;
        LayoutSpec() : yMid(0.0), yAnch(0.0) {}
    };

    struct Bridge
    {
        std::string key, type, tower;
        double width, towerH, clearance, length, archRise;
        bool foot, promenade;
        std::vector<osg::Vec3> deck;
        std::vector<double> cum, ground;
        LayoutSpec layout;

        Bridge() : width(20.0), towerH(0.0), clearance(0.0), length(0.0), archRise(0.0),
                   foot(false), promenade(false) {}

        double nearestStation(double x, double zSouth) const
        {
            osg::Vec3 p = toOsg(x, 0.0, zSouth);
            double best = 0.0, bestD = 1e30;
            for (size_t i = 0; i < deck.size(); ++i)
            {
                double d = flatDistance(p, deck[i]);
                if (d < bestD) { bestD = d; best = cum[i]; }
            }
            return best;
        }
        void sample(double s, osg::Vec3& pos, osg::Vec3& tangent) const
        {
            if (deck.empty()) { pos.set(0.0f, 0.0f, 0.0f); tangent.set(1.0f, 0.0f, 0.0f); return; }
            s = osg::maximum(0.0, osg::minimum(s, length));
            size_t i = 0;
            while (i + 1 < cum.size() && cum[i + 1] < s) ++i;
            size_t j = osg::minimum(i + 1, deck.size() - 1);
            double span = cum[j] - cum[i];
            float t = span > 1e-6 ? (float)((s - cum[i]) / span) : 0.0f;
            pos = deck[i] * (1.0f - t) + deck[j] * t;
            if (j > i) tangent = deck[j] - deck[i]; else tangent.set(1.0f, 0.0f, 0.0f);
            tangent.z() = 0.0f;
            if (tangent.length2() < 1e-8f) tangent.set(1.0f, 0.0f, 0.0f);
            tangent.normalize();
        }
        double groundAt(double s) const
        {
            if (ground.empty()) return std::numeric_limits<double>::quiet_NaN();
            s = osg::maximum(0.0, osg::minimum(s, length));
            size_t i = 0;
            while (i + 1 < cum.size() && cum[i + 1] < s) ++i;
            size_t j = osg::minimum(i + 1, ground.size() - 1);
            double span = cum[j] - cum[i];
            double a = ground[osg::minimum(i, ground.size() - 1)];
            double b = ground[j];
            if (!std::isfinite(a) || !std::isfinite(b)) return std::numeric_limits<double>::quiet_NaN();
            double t = span > 1e-6 ? (s - cum[i]) / span : 0.0;
            return a * (1.0 - t) + b * t;
        }
        osg::Vec3 sideAt(const osg::Vec3& tangent) const
        {
            osg::Vec3 side = UP ^ tangent;
            if (side.length2() < 1e-8f) side.set(0.0f, 1.0f, 0.0f);
            side.normalize();
            return side;
        }
    };

    static TowerSpec parseTowerSpec(const picojson::value& v, const Bridge& b)
    {
        TowerSpec t;
        t.x = num(v, "x"); t.z = num(v, "z"); t.y = num(v, "y");
        t.s = num(v, "s", -1.0);
        if (t.s < 0.0) t.s = b.nearestStation(t.x, t.z);
        return t;
    }
    static void parseNumberList(const picojson::value& v, std::vector<double>& out)
    {
        out.clear();
        if (!v.is<picojson::array>()) return;
        const picojson::array& a = v.get<picojson::array>();
        for (size_t i = 0; i < a.size(); ++i)
            if (a[i].is<double>()) out.push_back(a[i].get<double>());
    }

    static bool parseBridge(const picojson::value& v, Bridge& b)
    {
        if (!v.is<picojson::object>()) return false;
        b.key = text(v, "key");
        if (b.key.empty()) return false;
        b.type = text(v, "type", "girder");
        b.tower = text(v, "tower");
        b.width = num(v, "width", 20.0);
        b.towerH = num(v, "towerH");
        b.clearance = num(v, "clearance");
        b.archRise = num(v, "archRise");
        b.foot = boolean(v, "foot");
        b.promenade = boolean(v, "promenade");

        if (!v.contains("deck") || !v.get("deck").is<picojson::array>()) return false;
        const picojson::array& deck = v.get("deck").get<picojson::array>();
        b.deck.clear(); b.cum.clear(); b.ground.clear();
        double s = 0.0;
        for (size_t i = 0; i < deck.size(); ++i)
        {
            double x = 0.0, up = 0.0, south = 0.0;
            if (!numberArray(deck[i], x, up, south)) continue;
            osg::Vec3 p = toOsg(x, up, south);
            if (!b.deck.empty()) s += flatDistance(p, b.deck.back());
            b.deck.push_back(p); b.cum.push_back(s);
            double g = std::numeric_limits<double>::quiet_NaN();
            if (v.contains("ground") && v.get("ground").is<picojson::array>())
            {
                const picojson::array& ga = v.get("ground").get<picojson::array>();
                if (i < ga.size() && ga[i].is<double>()) g = ga[i].get<double>();
            }
            b.ground.push_back(g);
        }
        if (b.deck.size() < 2) return false;
        b.length = b.cum.back();
        if (b.length < 1.0) return false;

        if (v.contains("layout") && v.get("layout").is<picojson::object>())
        {
            const picojson::value& l = v.get("layout");
            b.layout.kind = text(l, "kind");
            b.layout.yMid = num(l, "yMid");
            b.layout.yAnch = num(l, "yAnch");
            if (l.contains("main"))
            {
                const picojson::value& mv = l.get("main");
                if (mv.is<double>()) b.layout.main.push_back(mv.get<double>());
                else parseNumberList(mv, b.layout.main);
            }
            parseNumberList(l.get("side"), b.layout.side);
            parseNumberList(l.get("piers"), b.layout.piers);
            if (l.contains("towers") && l.get("towers").is<picojson::array>())
            {
                const picojson::array& ta = l.get("towers").get<picojson::array>();
                for (size_t i = 0; i < ta.size(); ++i)
                    b.layout.towers.push_back(parseTowerSpec(ta[i], b));
            }
            if (l.contains("anchorages") && l.get("anchorages").is<picojson::array>())
            {
                const picojson::array& aa = l.get("anchorages").get<picojson::array>();
                for (size_t i = 0; i < aa.size(); ++i)
                    b.layout.anchors.push_back(parseTowerSpec(aa[i], b));
            }
            if (l.contains("arches") && l.get("arches").is<picojson::array>())
            {
                const picojson::array& ar = l.get("arches").get<picojson::array>();
                for (size_t i = 0; i < ar.size(); ++i)
                {
                    double a0 = 0.0, a1 = 0.0, dummy = 0.0;
                    if (ar[i].is<picojson::array>())
                    {
                        const picojson::array& q = ar[i].get<picojson::array>();
                        if (q.size() >= 2 && q[0].is<double>() && q[1].is<double>())
                        { a0 = q[0].get<double>(); a1 = q[1].get<double>(); }
                    }
                    else if (numberArray(ar[i], a0, a1, dummy)) { }
                    else continue;
                    b.layout.arches.push_back(std::make_pair(a0, a1));
                }
            }
        }
        return true;
    }

    static void buildDeck(Batch& batch, const Bridge& b, bool detailed = true)
    {
        float hw = (float)(b.width * 0.5);
        float thickness = b.foot ? 0.8f : 2.2f;
        osg::Vec4 deckColor = b.foot ? C_CONCRETE : C_ASPHALT;
        for (size_t i = 0; i + 1 < b.deck.size(); ++i)
        {
            osg::Vec3 t = b.deck[i + 1] - b.deck[i]; t.z() = 0.0f;
            if (t.length2() < 1e-8f) continue;
            t.normalize();
            osg::Vec3 side = b.sideAt(t);
            osg::Vec3 a = b.deck[i] + side * hw, c = b.deck[i] - side * hw;
            osg::Vec3 d = b.deck[i + 1] + side * hw, e = b.deck[i + 1] - side * hw;
            osg::Vec3 down(0.0f, 0.0f, -thickness);
            batch.quad(a, c, e, d, deckColor);
            batch.quad(c, e, e + down, c + down, C_STEEL);
            batch.quad(d, a, a + down, d + down, C_STEEL);

            if (detailed && !b.foot)
            {
                osg::Vec3 lw = side * (hw - 0.35f), le = -side * (hw - 0.35f);
                osg::Vec3 lift(0.0f, 0.0f, 0.04f);
                batch.quad(b.deck[i] + le + lift, b.deck[i + 1] + le + lift,
                           b.deck[i + 1] + le + side * 0.12f + lift,
                           b.deck[i] + le + side * 0.12f + lift, C_LINE_W);
                batch.quad(b.deck[i] + lw - side * 0.12f + lift,
                           b.deck[i + 1] + lw - side * 0.12f + lift,
                           b.deck[i + 1] + lw + lift, b.deck[i] + lw + lift, C_LINE_W);
                double smid = (b.cum[i] + b.cum[i + 1]) * 0.5;
                if (fmod(smid, 7.0) < 3.0)
                    batch.quad(b.deck[i] + side * 0.08f + lift,
                               b.deck[i + 1] + side * 0.08f + lift,
                               b.deck[i + 1] - side * 0.08f + lift,
                               b.deck[i] - side * 0.08f + lift, C_LINE_Y);
            }
        }

        if (detailed) for (int sign = -1; sign <= 1; sign += 2)
        {
            osg::Vec3 prev;
            bool hasPrev = false;
            int postCounter = 0;
            for (double s = 0.0; s <= b.length; s += 12.0)
            {
                osg::Vec3 p, t; b.sample(s, p, t);
                osg::Vec3 side = b.sideAt(t) * (float)sign * (hw - 0.3f);
                osg::Vec3 rail = p + side + osg::Vec3(0.0f, 0.0f, 1.15f);
                if (hasPrev) batch.beam(prev, rail, 0.07f, C_RAIL, 5);
                prev = rail; hasPrev = true;
                if (++postCounter >= 2)
                {
                    batch.beam(p + side, rail, 0.06f, C_RAIL, 5);
                    postCounter = 0;
                }
            }
        }
    }

    static void buildPiers(Batch& batch, const Bridge& b)
    {
        float offset = (float)(b.width * 0.34);
        for (double s = 12.0; s < b.length - 12.0; s += 26.0)
        {
            double g = b.groundAt(s);
            osg::Vec3 p, t; b.sample(s, p, t);
            double base = std::isfinite(g) ? g - 1.0 : -3.0;
            if (p.z() - base < 4.0) continue;
            osg::Vec3 side = b.sideAt(t) * offset;
            osg::Vec3 capZ(0.0f, 0.0f, -2.2f);
            osg::Vec3 l = p + side + capZ, r = p - side + capZ;
            batch.box(l, r, 1.2f, 1.4f, C_CONCRETE);
            for (int sign = -1; sign <= 1; sign += 2)
            {
                osg::Vec3 top = p + side * (float)sign + capZ;
                osg::Vec3 foot(top.x(), top.y(), (float)base);
                batch.taperedColumn(foot, top, 2.8f, 2.0f, C_CONCRETE);
            }
        }
    }

    static void buildTowers(Batch& batch, const Bridge& b, const osg::Vec4& color)
    {
        if (b.layout.towers.empty()) return;
        float spread = (float)(b.width * 0.42);
        bool gothic = b.tower == "gothic";
        bool lattice = b.tower == "lattice" || b.tower == "steelTruss" || b.tower == "steel";
        for (size_t i = 0; i < b.layout.towers.size(); ++i)
        {
            const TowerSpec& tw = b.layout.towers[i];
            osg::Vec3 p, t; b.sample(tw.s, p, t);
            osg::Vec3 side = b.sideAt(t) * spread;
            double top = b.towerH;
            if (top < tw.y + 12.0) top = tw.y + (b.towerH > 1.0 ? b.towerH : 35.0);
            double g = b.groundAt(tw.s);
            double base = std::isfinite(g) ? g - 1.0 : -3.0;
            if (top < tw.y + 12.0) top = tw.y + 35.0;

            osg::Vec3 leg0Base(p.x() + side.x(), p.y() + side.y(), (float)base);
            osg::Vec3 leg1Base(p.x() - side.x(), p.y() - side.y(), (float)base);
            osg::Vec3 leg0Top(p.x() + side.x(), p.y() + side.y(), (float)top);
            osg::Vec3 leg1Top(p.x() - side.x(), p.y() - side.y(), (float)top);
            batch.taperedColumn(leg0Base, leg0Top, 5.0f, 3.2f, color);
            batch.taperedColumn(leg1Base, leg1Top, 5.0f, 3.2f, color);
            batch.box(leg0Top, leg1Top, 2.4f, 3.0f, color);
            osg::Vec3 cap0(p.x() + side.x(), p.y() + side.y(), (float)(tw.y + 3.0));
            osg::Vec3 cap1(p.x() - side.x(), p.y() - side.y(), (float)(tw.y + 3.0));
            batch.box(cap0, cap1, 2.0f, 2.0f, color);

            if (gothic)
            {
                osg::Vec3 prev;
                bool hasPrev = false;
                for (int k = 0; k <= 8; ++k)
                {
                    float u = (float)k / 8.0f;
                    float xu = -1.0f + 2.0f * u;
                    float z = (float)(tw.y + 8.0 + (top - tw.y - 14.0) * sqrtf(osg::maximum(0.0f, 1.0f - xu * xu)));
                    osg::Vec3 q(p.x() + side.x() * xu, p.y() + side.y() * xu, z);
                    if (hasPrev) batch.beam(prev, q, 1.7f, color, 6);
                    prev = q; hasPrev = true;
                }
            }
            else if (lattice)
            {
                int levels = 6;
                for (int k = 0; k < levels; ++k)
                {
                    double z0 = tw.y + 4.0 + (top - tw.y - 10.0) * (double)k / levels;
                    double z1 = tw.y + 4.0 + (top - tw.y - 10.0) * (double)(k + 1) / levels;
                    osg::Vec3 a(p.x() + side.x(), p.y() + side.y(), (float)z0);
                    osg::Vec3 bb(p.x() - side.x(), p.y() - side.y(), (float)z0);
                    osg::Vec3 c(p.x() + side.x(), p.y() + side.y(), (float)z1);
                    osg::Vec3 d(p.x() - side.x(), p.y() - side.y(), (float)z1);
                    batch.beam(a, d, 0.35f, color, 5);
                    batch.beam(bb, c, 0.35f, color, 5);
                }
            }
        }
    }

    static double cableY(double s, const std::vector<double>& stations,
                         const std::vector<double>& heights, const std::vector<double>& sags)
    {
        if (stations.size() < 2) return 0.0;
        for (size_t i = 0; i + 1 < stations.size(); ++i)
        {
            if (s <= stations[i + 1] || i + 1 == stations.size() - 1)
            {
                double span = stations[i + 1] - stations[i];
                double t = span > 1e-6 ? (s - stations[i]) / span : 0.0;
                t = osg::maximum(0.0, osg::minimum(t, 1.0));
                return heights[i] * (1.0 - t) + heights[i + 1] * t
                       - 4.0 * sags[i] * t * (1.0 - t);
            }
        }
        return heights.back();
    }

    static void buildSuspension(Batch& batch, const Bridge& b)
    {
        if (b.layout.towers.size() < 2 || b.layout.anchors.size() < 2) return;
        const TowerSpec& t0 = b.layout.towers.front();
        const TowerSpec& t1 = b.layout.towers.back();
        const TowerSpec& a0 = b.layout.anchors.front();
        const TowerSpec& a1 = b.layout.anchors.back();
        double top = osg::maximum(b.towerH, t0.y + 35.0);
        double saddle = top - osg::maximum(4.0, top * 0.025);
        if (saddle < t0.y + 15.0) saddle = t0.y + 15.0;
        double midY = b.layout.yMid > t0.y + 1.0 ? b.layout.yMid : t0.y + 6.0;
        double sag = osg::maximum(3.0, saddle - midY);
        double mainSpan = osg::maximum(1.0, t1.s - t0.s);
        double side0 = osg::maximum(1.0, t0.s - a0.s), side1 = osg::maximum(1.0, a1.s - t1.s);
        std::vector<double> stations;
        stations.push_back(a0.s); stations.push_back(t0.s);
        stations.push_back(t1.s); stations.push_back(a1.s);
        std::vector<double> heights;
        heights.push_back(a0.y); heights.push_back(saddle);
        heights.push_back(saddle); heights.push_back(a1.y);
        std::vector<double> sags;
        sags.push_back(sag * side0 * side0 / (mainSpan * mainSpan));
        sags.push_back(sag);
        sags.push_back(sag * side1 * side1 / (mainSpan * mainSpan));

        float cableOffset = (float)(b.width * 0.31);
        for (int sign = -1; sign <= 1; sign += 2)
        {
            osg::Vec3 prev; bool hasPrev = false;
            for (double s = a0.s; s <= a1.s; s += 6.0)
            {
                osg::Vec3 p, t; b.sample(s, p, t);
                osg::Vec3 side = b.sideAt(t) * cableOffset * (float)sign;
                osg::Vec3 q(p.x() + side.x(), p.y() + side.y(),
                            (float)cableY(s, stations, heights, sags));
                if (hasPrev) batch.beam(prev, q, 0.34f, C_CABLE, 6);
                prev = q; hasPrev = true;
            }
            for (double s = t0.s + 10.0; s < t1.s - 10.0; s += 6.0)
            {
                osg::Vec3 p, t; b.sample(s, p, t);
                osg::Vec3 side = b.sideAt(t) * cableOffset * (float)sign;
                osg::Vec3 topP(p.x() + side.x(), p.y() + side.y(),
                               (float)cableY(s, stations, heights, sags));
                osg::Vec3 botP(p.x() + side.x(), p.y() + side.y(), p.z() + 1.3f);
                batch.beam(topP, botP, 0.06f, C_CABLE, 5);
            }
        }
    }

    static void buildStayed(Batch& batch, const Bridge& b)
    {
        if (b.layout.towers.empty()) return;
        double top = osg::maximum(b.towerH, b.layout.towers[0].y + 35.0);
        float offset = (float)(b.width * 0.29);
        for (size_t ti = 0; ti < b.layout.towers.size(); ++ti)
        {
            const TowerSpec& tw = b.layout.towers[ti];
            for (int dir = -1; dir <= 1; dir += 2)
            {
                for (int k = 1; k <= 14; ++k)
                {
                    double s = tw.s + dir * (double)k * 7.0;
                    if (s < 0.0 || s > b.length) continue;
                    osg::Vec3 p, t; b.sample(s, p, t);
                    osg::Vec3 side = b.sideAt(t) * offset;
                    for (int sign = -1; sign <= 1; sign += 2)
                    {
                        osg::Vec3 head(p.x() + side.x() * (float)sign,
                                       p.y() + side.y() * (float)sign,
                                       (float)(top - 5.0 - k * 0.5));
                        osg::Vec3 foot(p.x() + side.x() * (float)sign,
                                       p.y() + side.y() * (float)sign, p.z() + 1.4f);
                        batch.beam(head, foot, 0.09f, C_CABLE, 5);
                    }
                }
            }
        }
    }

    static void buildArch(Batch& batch, const Bridge& b)
    {
        if (b.layout.arches.empty()) return;
        float ribOffset = (float)(b.width * 0.34);
        const osg::Vec4& color = b.type == "archRail" ? C_RED_STEEL : C_STEEL;
        double rise = b.archRise > 2.0 ? b.archRise : 32.0;
        for (size_t ai = 0; ai < b.layout.arches.size(); ++ai)
        {
            double s0 = b.layout.arches[ai].first, s1 = b.layout.arches[ai].second;
            if (s1 - s0 < 2.0) continue;
            for (int sign = -1; sign <= 1; sign += 2)
            {
                osg::Vec3 prev; bool hasPrev = false;
                int segments = 24;
                for (int k = 0; k <= segments; ++k)
                {
                    float u = (float)k / segments;
                    double s = s0 + (s1 - s0) * u;
                    osg::Vec3 p, t; b.sample(s, p, t);
                    osg::Vec3 side = b.sideAt(t) * ribOffset * (float)sign;
                    double z = p.z() + rise * 4.0 * u * (1.0 - u);
                    osg::Vec3 q(p.x() + side.x(), p.y() + side.y(), (float)z);
                    if (hasPrev) batch.beam(prev, q, 0.75f, color, 6);
                    prev = q; hasPrev = true;
                    if (k % 3 == 0 && k > 0 && k < segments)
                        batch.beam(q, osg::Vec3(q.x(), q.y(), p.z() + 0.8f), 0.07f, C_CABLE, 5);
                }
            }
            osg::Vec3 prevCross; bool hasCross = false;
            for (int k = 2; k <= 22; k += 4)
            {
                double s = s0 + (s1 - s0) * (double)k / 24.0;
                osg::Vec3 p, t; b.sample(s, p, t);
                osg::Vec3 side = b.sideAt(t) * ribOffset;
                float u = (float)k / 24.0f;
                double z = p.z() + rise * 4.0 * u * (1.0 - u);
                osg::Vec3 l(p.x() + side.x(), p.y() + side.y(), (float)z);
                osg::Vec3 r(p.x() - side.x(), p.y() - side.y(), (float)z);
                batch.beam(l, r, 0.22f, color, 5);
                if (hasCross) batch.beam(prevCross, r, 0.18f, color, 5);
                prevCross = l; hasCross = true;
            }
        }
    }

    static void buildTruss(Batch& batch, const Bridge& b, const osg::Vec4& color,
                           bool isCantilever)
    {
        double s0 = b.layout.main.size() >= 2 ? b.layout.main[0] : 0.0;
        double s1 = b.layout.main.size() >= 2 ? b.layout.main[1] : b.length;
        if (s1 - s0 < 4.0) { s0 = 0.0; s1 = b.length; }
        float offset = (float)(b.width * 0.42);
        double hPier = osg::minimum(36.0, osg::maximum(16.0, b.towerH * 0.25));
        double hMid = isCantilever ? 12.0 : 9.0;
        int panels = osg::maximum(4, (int)((s1 - s0) / 10.0));
        for (int sign = -1; sign <= 1; sign += 2)
        {
            osg::Vec3 prevBottom, prevTop; bool hasPrev = false;
            for (int k = 0; k <= panels; ++k)
            {
                double s = s0 + (s1 - s0) * (double)k / panels;
                osg::Vec3 p, t; b.sample(s, p, t);
                osg::Vec3 side = b.sideAt(t) * offset * (float)sign;
                float u = (float)k / panels;
                float shape = powf(fabsf(2.0f * u - 1.0f), 1.4f);
                float h = (float)(hMid + (hPier - hMid) * shape);
                osg::Vec3 bottom(p.x() + side.x(), p.y() + side.y(), p.z() + 1.2f);
                osg::Vec3 top(p.x() + side.x(), p.y() + side.y(), p.z() + 1.2f + h);
                if (hasPrev)
                {
                    batch.beam(prevBottom, bottom, 0.42f, color, 5);
                    batch.beam(prevTop, top, 0.42f, color, 5);
                    batch.beam(prevBottom, top, 0.28f, color, 5);
                    batch.beam(prevTop, bottom, 0.28f, color, 5);
                }
                batch.beam(bottom, top, 0.30f, color, 5);
                prevBottom = bottom; prevTop = top; hasPrev = true;
            }
        }
    }
}

osg::Group* createValdradaBridges(const std::string& bridgesFile, const std::string& onlyKey)
{
    std::ifstream in(bridgesFile.c_str(), std::ios::in | std::ios::binary);
    if (!in.good())
    {
        printValdradaDataHint(bridgesFile);
        return NULL;
    }
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    picojson::value root;
    std::string err = picojson::parse(root, content);
    if (!err.empty() || !root.is<picojson::array>())
    {
        printValdradaDataHint(bridgesFile + " (invalid JSON: " + err + ")");
        return NULL;
    }

    osg::Group* group = new osg::Group;
    group->setName("valdrada_bridges");
    int built = 0, total = 0; size_t triangles = 0;
    const picojson::array& records = root.get<picojson::array>();
    for (size_t i = 0; i < records.size(); ++i)
    {
        Bridge b;
        if (!parseBridge(records[i], b)) continue;
        ++total;
        if (!onlyKey.empty() && onlyKey != b.key) continue;

        Batch batch, coarse;
        bool gothic = b.tower == "gothic";
        bool suspension = b.type == "suspension";
        bool stayed = b.type == "cablestayed";
        bool arch = b.type == "arch" || b.type == "archRail";
        bool cantilever = b.type == "cantilever";
        bool movable = b.type == "swing" || b.type == "lift" || b.type == "bascule";
        bool truss = b.type == "truss" || cantilever || movable;

        buildDeck(batch, b);
        buildPiers(batch, b);
        if (suspension || stayed || cantilever || movable)
            buildTowers(batch, b, gothic ? C_STONE : C_STEEL);
        if (suspension) buildSuspension(batch, b);
        else if (stayed) buildStayed(batch, b);
        else if (arch) buildArch(batch, b);
        if (truss) buildTruss(batch, b, b.type == "archRail" ? C_RED_STEEL : C_STEEL, cantilever);

        // Coarse level keeps the deck/piers (and truss chords for cantilevers)
        // but drops cables, hangers, rails and lane paint beyond 1300 m, as in
        // client/src/city/bridgeKit.js:437-471.
        buildDeck(coarse, b, false);
        buildPiers(coarse, b);
        if (cantilever || movable)
            buildTruss(coarse, b, C_STEEL, cantilever);

        osg::Geometry* geom = batch.finish();
        osg::Geometry* coarseGeom = coarse.finish();
        if (!geom) continue;
        osg::LOD* lod = new osg::LOD;
        lod->setName(std::string("valdrada_bridge_lod_") + b.key);
        osg::Geode* geode = new osg::Geode;
        geode->setName(std::string("valdrada_bridge_") + b.key);
        geode->addDrawable(geom);
        lod->addChild(geode, 0.0f, 1300.0f);
        if (coarseGeom)
        {
            osg::Geode* cgeode = new osg::Geode;
            cgeode->setName(std::string("valdrada_bridge_") + b.key + "_coarse");
            cgeode->addDrawable(coarseGeom);
            lod->addChild(cgeode, 1300.0f, 1e30f);
            triangles += coarseGeom->getPrimitiveSet(0)->getNumIndices() / 3;
        }
        osgVerse::Pipeline::setPipelineMask(*lod,
            DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK,
            osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
        group->addChild(lod);
        triangles += geom->getPrimitiveSet(0)->getNumIndices() / 3;
        ++built;
    }
    OSG_NOTICE << "[Valdrada] bridges built " << built << "/" << total
               << " from " << bridgesFile << ", triangles=" << triangles << std::endl;
    if (built == 0) { group->unref(); return NULL; }
    return group;
}
