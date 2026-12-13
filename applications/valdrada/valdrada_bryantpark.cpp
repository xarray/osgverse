#include "valdrada_bryantpark.h"
#include "valdrada_data.h"
#include <pipeline/Pipeline.h>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Image>
#include <osg/Math>
#include <osg/Notify>
#include <osg/Texture2D>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    // Display-referred colours: the deferred lighting gamma-decodes the G-Buffer
    // diffuse, so these stay sRGB like the other Valdrada layers.
    static osg::Vec4 col(float r, float g, float b, float a = 1.0f)
    { return osg::Vec4(r, g, b, a); }

    static bool loadText(const std::string& path, std::string& out)
    {
        std::ifstream in(path.c_str(), std::ios::binary);
        if (!in.good()) return false;
        std::stringstream ss; ss << in.rdbuf(); out = ss.str();
        return !out.empty();
    }

    static void parseNumbers(const std::string& s, std::vector<double>& out)
    {
        const char* p = s.c_str();
        while (*p)
        {
            while (*p && !(*p == '-' || *p == '+' || (*p >= '0' && *p <= '9'))) p++;
            if (!*p) break;
            char* end = NULL;
            double v = strtod(p, &end);
            if (end == p) { p++; continue; }
            out.push_back(v); p = end;
        }
    }

    static size_t findArray(const std::string& s, const char* name)
    {
        size_t p = s.find(name);
        if (p == std::string::npos) return p;
        p = s.find('[', p + strlen(name));
        return (p == std::string::npos) ? p : p + 1;
    }

    static std::string sliceBlock(const std::string& s, size_t openIdx)
    {
        if (openIdx >= s.size() || s[openIdx] != '[') return std::string();
        int depth = 0;
        for (size_t i = openIdx; i < s.size(); ++i)
        {
            if (s[i] == '[') depth++;
            else if (s[i] == ']') { depth--; if (depth == 0) return s.substr(openIdx, i - openIdx + 1); }
        }
        return std::string();
    }

    static double numberAfter(const std::string& s, const char* key, double fallback = 0.0)
    {
        size_t p = s.find(key);
        if (p == std::string::npos) return fallback;
        p += strlen(key);
        while (p < s.size() && (s[p] == ' ' || s[p] == ':' || s[p] == '\t')) p++;
        char* end = NULL;
        double v = strtod(s.c_str() + p, &end);
        return (end == s.c_str() + p) ? fallback : v;
    }

    // shared/geo.js project(): x east, z south, with the city anchor at
    // LAT0/LON0. Bryant Park's frame is the affine map through its three
    // NYC Parks corners (SW 40th/Sixth, NW 42nd/Sixth, NE 42nd at the library).
    struct ParkFrame
    {
        double swx, swz, ux, uz, vx, vz;
        osg::Vec2 toWorld(double u, double v) const
        { return osg::Vec2(swx + ux * u + vx * v, swz + uz * u + vz * v); }

        void init()
        {
            const double LAT0 = 40.7831, LON0 = -73.9712;
            const double mLat = 111132.0, mLon = 111320.0 * cos(LAT0 * osg::PI / 180.0);
            struct P { double lon, lat; };
            P sw = { -73.984802, 40.753557 }, nw = { -73.984011, 40.754645 }, ne = { -73.982616, 40.754058 };
            double sx = (sw.lon - LON0) * mLon, sz = -(sw.lat - LAT0) * mLat;
            double nx = (nw.lon - LON0) * mLon, nz = -(nw.lat - LAT0) * mLat;
            double ex = (ne.lon - LON0) * mLon, ez = -(ne.lat - LAT0) * mLat;
            double du = ex - nx, dv = ez - nz, lu = sqrt(du * du + dv * dv);
            ux = du / lu; uz = dv / lu;
            double dvx = nx - sx, dvz = nz - sz, lv = sqrt(dvx * dvx + dvz * dvz);
            vx = dvx / lv; vz = dvz / lv;
            swx = sx; swz = sz;
        }
        // world (x, -south) for an osg Z-up position
        osg::Vec3 osgPoint(double u, double v, float y) const
        { osg::Vec2 w = toWorld(u, v); return osg::Vec3((float)w.x(), (float)(-w.y()), y); }
    };

    struct Batch
    {
        osg::ref_ptr<osg::Vec3Array> verts;
        osg::ref_ptr<osg::Vec3Array> norms;
        osg::ref_ptr<osg::Vec4Array> colors;
        osg::ref_ptr<osg::DrawElementsUInt> indices;
        Batch() : verts(new osg::Vec3Array), norms(new osg::Vec3Array),
                  colors(new osg::Vec4Array), indices(new osg::DrawElementsUInt(GL_TRIANGLES)) {}

        void tri(const osg::Vec3& a, const osg::Vec3& b, const osg::Vec3& c, const osg::Vec4& cc)
        {
            osg::Vec3 n = (b - a) ^ (c - a);
            if (n.length2() < 1e-10f) return;
            n.normalize();
            unsigned int base = (unsigned int)verts->size();
            verts->push_back(a); verts->push_back(b); verts->push_back(c);
            norms->push_back(n); norms->push_back(n); norms->push_back(n);
            colors->push_back(cc); colors->push_back(cc); colors->push_back(cc);
            indices->push_back(base); indices->push_back(base + 1); indices->push_back(base + 2);
        }
        void quad(const osg::Vec3& a, const osg::Vec3& b, const osg::Vec3& c, const osg::Vec3& d,
                  const osg::Vec4& cc)
        { tri(a, b, c, cc); tri(a, c, d, cc); }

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
                         float roughness = 0.9f)
    {
        osg::Geometry* geom = batch.finish();
        if (!geom) return;
        osg::Geode* geode = new osg::Geode;
        geode->setName(name);
        geode->addDrawable(geom);
        geode->getOrCreateStateSet()->setTextureAttributeAndModes(
            3, makeMaterialTexture(roughness, 0.0f), osg::StateAttribute::ON);
        osgVerse::Pipeline::setPipelineMask(*geode, DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK,
            osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
        group->addChild(geode);
    }

    static void flatRect(Batch& b, const ParkFrame& f, double u0, double u1, double v0, double v1,
                         float y, const osg::Vec4& c)
    {
        b.quad(f.osgPoint(u0, v0, y), f.osgPoint(u1, v0, y),
               f.osgPoint(u1, v1, y), f.osgPoint(u0, v1, y), c);
    }

    static void disc(Batch& b, const ParkFrame& f, double cu, double cv, double r,
                     float y, const osg::Vec4& c, int sides = 40)
    {
        for (int i = 0; i < sides; ++i)
        {
            double a0 = 6.2831853 * i / sides, a1 = 6.2831853 * (i + 1) / sides;
            b.tri(f.osgPoint(cu, cv, y),
                  f.osgPoint(cu + cos(a0) * r, cv + sin(a0) * r, y),
                  f.osgPoint(cu + cos(a1) * r, cv + sin(a1) * r, y), c);
        }
    }

    static void cylinder(Batch& b, const ParkFrame& f, double cu, double cv, double r,
                         float y0, float y1, const osg::Vec4& c, int sides = 32)
    {
        for (int i = 0; i < sides; ++i)
        {
            double a0 = 6.2831853 * i / sides, a1 = 6.2831853 * (i + 1) / sides;
            b.quad(f.osgPoint(cu + cos(a0) * r, cv + sin(a0) * r, y0),
                   f.osgPoint(cu + cos(a1) * r, cv + sin(a1) * r, y0),
                   f.osgPoint(cu + cos(a1) * r, cv + sin(a1) * r, y1),
                   f.osgPoint(cu + cos(a0) * r, cv + sin(a0) * r, y1), c);
        }
    }
}

osg::Group* createValdradaBryantPark(const std::string& citySrcDir, double groundY)
{
    std::string treeText, planText;
    if (!loadText(citySrcDir + "/bryantParkData.js", treeText))
    {
        printValdradaDataHint(citySrcDir + "/bryantParkData.js (client/src/city)");
        return NULL;
    }
    loadText(citySrcDir + "/bryantParkKit.js", planText);

    ParkFrame frame; frame.init();
    const float y0 = (float)groundY;
    const osg::Vec4 cGravel = col(0.47f, 0.44f, 0.38f);
    const osg::Vec4 cLawn = col(0.27f, 0.40f, 0.17f);
    const osg::Vec4 cWalk = col(0.42f, 0.40f, 0.35f);
    const osg::Vec4 cStone = col(0.50f, 0.48f, 0.43f);
    const osg::Vec4 cWater = col(0.18f, 0.30f, 0.30f);
    const osg::Vec4 cTrunk = col(0.30f, 0.24f, 0.17f);

    // Plan constants from bryantParkKit.js (park-frame metres)
    double lawnU0 = 36.8, lawnU1 = 124.4, lawnV0 = 43.1, lawnV1 = 97.6;
    double plazaU0 = 6.2, plazaU1 = 31.1, plazaV0 = 51.2, plazaV1 = 90.1, plazaR = 13.1, plazaH = 0.3;
    double fountU = 29.4, fountV = 70.6;
    if (!planText.empty())
    {
        size_t p = planText.find("LAWN31");
        if (p != std::string::npos)
        {
            lawnU0 = numberAfter(planText.substr(p), "u0:", lawnU0);
            lawnU1 = numberAfter(planText.substr(p), "u1:", lawnU1);
            lawnV0 = numberAfter(planText.substr(p), "v0:", lawnV0);
            lawnV1 = numberAfter(planText.substr(p), "v1:", lawnV1);
        }
        p = planText.find("FPLAZA");
        if (p != std::string::npos)
        {
            plazaU0 = numberAfter(planText.substr(p), "u0:", plazaU0);
            plazaU1 = numberAfter(planText.substr(p), "u1:", plazaU1);
            plazaV0 = numberAfter(planText.substr(p), "v0:", plazaV0);
            plazaV1 = numberAfter(planText.substr(p), "v1:", plazaV1);
            plazaR = numberAfter(planText.substr(p), "r:", plazaR);
            plazaH = numberAfter(planText.substr(p), "h:", plazaH);
        }
        p = planText.find("FOUNT31");
        if (p != std::string::npos)
        {
            size_t ob = planText.find('[', p);
            std::vector<double> nums; parseNumbers(sliceBlock(planText, ob), nums);
            if (nums.size() >= 2) { fountU = nums[0]; fountV = nums[1]; }
        }
    }

    osg::ref_ptr<osg::Group> group = new osg::Group;
    group->setName("valdrada_bryant_park");

    // Gravel ground + lawn + walks + raised plaza + fountain
    {
        Batch gravel;
        flatRect(gravel, frame, 0.5, 134.5, 11.0, 127.0, y0 + 0.02f, cGravel);
        flatRect(gravel, frame, lawnU0, lawnU1, lawnV0, lawnV1, y0 + 0.07f, cLawn);

        // the four walks of WALK_LINES (v fixed, u range), 4 m wide
        const double walks[4][3] = {
            { 19.15, 6.5, 131.0 }, { 33.0, 31.5, 128.0 },
            { 108.3, 31.5, 128.0 }, { 122.15, 20.0, 131.0 }
        };
        for (int i = 0; i < 4; ++i)
        {
            double v = walks[i][0], u0 = walks[i][1], u1 = walks[i][2];
            flatRect(gravel, frame, u0, u1, v - 2.0, v + 2.0, y0 + 0.05f, cWalk);
        }
        addGeode(group.get(), "valdrada_bp_ground", gravel, 0.92f);
    }

    {
        // The fountain sits at the west end: a raised semicircular terrace with a
        // circular basin cut into it (the park's Josephine Shaw Lowell fountain).
        Batch plaza;
        flatRect(plaza, frame, plazaU0, plazaU1, plazaV0, plazaV1, y0 + (float)plazaH, cStone);
        cylinder(plaza, frame, fountU, fountV, plazaR, y0 + (float)plazaH,
                 y0 + (float)plazaH + 0.55f, cStone, 40);
        disc(plaza, frame, fountU, fountV, plazaR - 0.35, y0 + (float)plazaH + 0.30f, cWater, 40);

        // Central pedestal with a small water dome, so the basin reads as a
        // working fountain and not just a painted disc
        cylinder(plaza, frame, fountU, fountV, 0.9, y0 + (float)plazaH + 0.3f,
                 y0 + (float)plazaH + 1.6f, cStone, 16);
        disc(plaza, frame, fountU, fountV, 1.6, y0 + (float)plazaH + 1.7f,
             col(0.55f, 0.72f, 0.80f), 20);
        cylinder(plaza, frame, fountU, fountV, 0.35, y0 + (float)plazaH + 1.7f,
                 y0 + (float)plazaH + 3.4f, col(0.62f, 0.80f, 0.88f), 12);
        addGeode(group.get(), "valdrada_bp_plaza", plaza, 0.75f);
    }

    // Trees: BP_TREES_DM holds (u, v) in decimetres, park frame
    unsigned int treeCount = 0;
    {
        size_t p = findArray(treeText, "BP_TREES_DM");
        if (p != std::string::npos)
        {
            std::vector<double> nums; parseNumbers(sliceBlock(treeText, p - 1), nums);
            Batch trees;
            for (size_t i = 0; i + 1 < nums.size(); i += 2)
            {
                double u = nums[i] * 0.1, v = nums[i + 1] * 0.1;
                osg::Vec3 base = frame.osgPoint(u, v, y0);
                unsigned int h = (unsigned int)(u * 131.0 + v * 17.0);
                float crown = 3.6f + 1.6f * ((h % 100) / 100.0f);
                float trunkH = 2.9f + 0.9f * ((h % 37) / 37.0f);
                osg::Vec4 leaf = col(0.24f + 0.06f * ((h % 3) * 0.5f), 0.40f, 0.20f);

                // trunk
                float tr = 0.16f;
                osg::Vec3 t0 = base + osg::Vec3(-tr, -tr, 0.0f), t1 = base + osg::Vec3(tr, -tr, 0.0f);
                osg::Vec3 t2 = base + osg::Vec3(tr, tr, 0.0f), t3 = base + osg::Vec3(-tr, tr, 0.0f);
                osg::Vec3 u0 = t0 + osg::Vec3(0, 0, trunkH), u1 = t1 + osg::Vec3(0, 0, trunkH);
                osg::Vec3 u2 = t2 + osg::Vec3(0, 0, trunkH), u3 = t3 + osg::Vec3(0, 0, trunkH);
                trees.quad(t0, t1, u1, u0, cTrunk); trees.quad(t1, t2, u2, u1, cTrunk);
                trees.quad(t2, t3, u3, u2, cTrunk); trees.quad(t3, t0, u0, u3, cTrunk);

                // two-tier crown (London planes: broad and round)
                const int sides = 6;
                float z0 = trunkH, z1 = trunkH + crown * 0.62f, z2 = trunkH + crown * 1.05f;
                float r0 = crown * 0.42f, r1 = crown * 0.34f;
                for (int s = 0; s < sides; ++s)
                {
                    double a0 = 6.2831853 * s / sides, a1 = 6.2831853 * (s + 1) / sides;
                    osg::Vec3 p0 = base + osg::Vec3((float)cos(a0) * r0, (float)sin(a0) * r0, z0);
                    osg::Vec3 p1 = base + osg::Vec3((float)cos(a1) * r0, (float)sin(a1) * r0, z0);
                    osg::Vec3 q0 = base + osg::Vec3((float)cos(a0) * r1, (float)sin(a0) * r1, z1);
                    osg::Vec3 q1 = base + osg::Vec3((float)cos(a1) * r1, (float)sin(a1) * r1, z1);
                    osg::Vec3 apex = base + osg::Vec3(0.0f, 0.0f, z2);
                    trees.quad(p0, p1, q1, q0, leaf);
                    trees.tri(q0, q1, apex, leaf);
                }
                ++treeCount;
            }
            addGeode(group.get(), "valdrada_bp_trees", trees, 0.9f);
        }
    }

    if (group->getNumChildren() == 0) { group->unref(); return NULL; }
    OSG_NOTICE << "[Valdrada] Bryant Park: trees=" << treeCount << ", frame SW=("
               << frame.swx << ", " << frame.swz << "), lawn " << lawnU0 << "-" << lawnU1
               << " x " << lawnV0 << "-" << lawnV1 << std::endl;
    return group.release();
}
