#include "valdrada_cppark.h"
#include "valdrada_placement.h"
#include "valdrada_data.h"
#include <pipeline/Pipeline.h>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Math>
#include <osg/Notify>
#include <osg/Image>
#include <osg/Texture2D>
#include <osgDB/FileUtils>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    // The deferred G-Buffer treats vertex colours as sRGB and gamma-decodes
    // them in the lighting pass (albedo = pow(diffuse, 2.2)), so these values
    // are kept display-referred. Converting them to linear here as well would
    // square the curve and turn every surface almost black.
    static osg::Vec4 srgb(float r, float g, float b, float a = 1.0f)
    { return osg::Vec4(r, g, b, a); }

    static bool loadText(const std::string& path, std::string& out)
    {
        std::ifstream in(path.c_str(), std::ios::binary);
        if (!in.good()) return false;
        std::stringstream ss; ss << in.rdbuf(); out = ss.str();
        return !out.empty();
    }

    // Index just past the '[' that follows "name", or npos.
    static size_t findArray(const std::string& s, const char* name)
    {
        size_t p = s.find(name);
        if (p == std::string::npos) return p;
        p = s.find('[', p + strlen(name));
        return (p == std::string::npos) ? p : p + 1;
    }

    // Text of the bracketed block starting at the '[' at openIdx (inclusive).
    static std::string sliceBlock(const std::string& s, size_t openIdx)
    {
        if (openIdx >= s.size() || s[openIdx] != '[') return std::string();
        int depth = 0;
        for (size_t i = openIdx; i < s.size(); ++i)
        {
            if (s[i] == '[') depth++;
            else if (s[i] == ']')
            {
                depth--;
                if (depth == 0) return s.substr(openIdx, i - openIdx + 1);
            }
        }
        return std::string();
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

    static double parseNumberAfter(const std::string& s, const char* key, double fallback = 0.0)
    {
        size_t p = s.find(key);
        if (p == std::string::npos) return fallback;
        p += strlen(key);
        while (p < s.size() && (s[p] == ' ' || s[p] == ':' || s[p] == '\t')) p++;
        char* end = NULL;
        double v = strtod(s.c_str() + p, &end);
        return (end == s.c_str() + p) ? fallback : v;
    }

    // Base64 -> little-endian int16 (the client's dec() in cpRelief.js).
    static bool decodeBase64Int16(const std::string& text, std::vector<float>& out)
    {
        static const int8_t tbl[256] = {
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1, -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63, 52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
            -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14, 15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
            -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40, 41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1, -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1, -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1, -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1, -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1
        };
        std::vector<unsigned char> bytes;
        unsigned int acc = 0; int bits = 0;
        for (size_t i = 0; i < text.size(); ++i)
        {
            unsigned char c = (unsigned char)text[i];
            if (c == '=' ) break;
            int v = (c < 128) ? tbl[c] : -1;
            if (v < 0) continue;
            acc = (acc << 6) | (unsigned int)v; bits += 6;
            if (bits >= 8) { bits -= 8; bytes.push_back((unsigned char)((acc >> bits) & 0xFF)); }
        }
        if (bytes.size() < 2) return false;
        out.resize(bytes.size() / 2);
        for (size_t i = 0; i < out.size(); ++i)
        {
            int16_t v = (int16_t)((unsigned short)bytes[i * 2] | ((unsigned short)bytes[i * 2 + 1] << 8));
            out[i] = v / 100.0f;
        }
        return true;
    }

    struct ReliefGrid
    {
        double x0, z0, step; int nx, nz;
        // cpRelief()/cpDemToWorld() datum: the flat compile's lawn level. The rel
        // grid is relief ABOVE that membrane, not an absolute level, so the park
        // ground is CP_DATUM + relie
        double datum;
        std::vector<float> rel, dem;
        bool valid() const { return !rel.empty() && !dem.empty(); }
        // Piecewise linear on the same (i,j)-(i+1,j+1) diagonal split the
        // client uses, so ground pieces meet without cracks.
        static float sample(const std::vector<float>& a, double x0, double z0, double step,
                            int nx, int nz, double x, double z)
        {
            double fx = (x - x0) / step, fz = (z - z0) / step;
            if (fx < 0.0 || fz < 0.0 || fx > nx - 1.001 || fz > nz - 1.001) return 0.0f;
            int i = (int)floor(fx), j = (int)floor(fz);
            double u = fx - i, v = fz - j;
            float a00 = a[(size_t)j * nx + i], a11 = a[(size_t)(j + 1) * nx + i + 1];
            if (u >= v)
            {
                float a01 = a[(size_t)j * nx + i + 1];
                return (float)(a00 + (a01 - a00) * u + (a11 - a01) * v);
            }
            float a10 = a[(size_t)(j + 1) * nx + i];
            return (float)(a00 + (a10 - a00) * v + (a11 - a10) * u);
        }
        float groundY(double x, double z) const
        { return (float)datum + sample(rel, x0, z0, step, nx, nz, x, z); }
        float demY(double x, double z) const
        { return sample(dem, x0, z0, step, nx, nz, x, z); }
    };

    struct Batch
    {
        osg::ref_ptr<osg::Vec3Array> verts;
        osg::ref_ptr<osg::Vec3Array> norms;
        osg::ref_ptr<osg::Vec4Array> colors;
        osg::ref_ptr<osg::DrawElementsUInt> indices;
        Batch() : verts(new osg::Vec3Array), norms(new osg::Vec3Array),
                  colors(new osg::Vec4Array), indices(new osg::DrawElementsUInt(GL_TRIANGLES)) {}

        void tri(const osg::Vec3& a, const osg::Vec3& b, const osg::Vec3& c, const osg::Vec4& col)
        {
            osg::Vec3 n = (b - a) ^ (c - a);
            if (n.length2() < 1e-10f) return;
            n.normalize();
            unsigned int base = (unsigned int)verts->size();
            verts->push_back(a); verts->push_back(b); verts->push_back(c);
            norms->push_back(n); norms->push_back(n); norms->push_back(n);
            colors->push_back(col); colors->push_back(col); colors->push_back(col);
            indices->push_back(base); indices->push_back(base + 1); indices->push_back(base + 2);
        }
        void quad(const osg::Vec3& a, const osg::Vec3& b, const osg::Vec3& c, const osg::Vec3& d,
                  const osg::Vec4& col)
        { tri(a, b, c, col); tri(a, c, d, col); }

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

    // Simple convex-fan ear clipping (the park's rings are largely convex;
    // concave ears are skipped until progress stops so a bad ring never hangs).
    static void triangulateRing(const std::vector<osg::Vec2>& ring, double y,
                                Batch& batch, const osg::Vec4& col)
    {
        if (ring.size() < 3) return;
        std::vector<int> idx(ring.size());
        for (size_t i = 0; i < idx.size(); ++i) idx[i] = (int)i;
        // signed area in (x, -z) space decides the winding
        double area = 0.0;
        for (size_t i = 0; i < ring.size(); ++i)
        {
            const osg::Vec2& p = ring[i]; const osg::Vec2& q = ring[(i + 1) % ring.size()];
            area += p.x() * q.y() - q.x() * p.y();
        }
        if (area < 0.0) std::reverse(idx.begin(), idx.end());

        size_t guard = ring.size() * ring.size() + 16;
        while (idx.size() > 2 && guard-- > 0)
        {
            bool clipped = false;
            for (size_t k = 0; k < idx.size(); ++k)
            {
                int i0 = idx[(k + idx.size() - 1) % idx.size()], i1 = idx[k];
                int i2 = idx[(k + 1) % idx.size()];
                const osg::Vec2& a = ring[i0]; const osg::Vec2& b = ring[i1]; const osg::Vec2& c = ring[i2];
                double cross = (b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x());
                if (cross <= 1e-9) continue;  // reflex
                bool inside = false;
                for (size_t m = 0; m < idx.size(); ++m)
                {
                    int im = idx[m];
                    if (im == i0 || im == i1 || im == i2) continue;
                    const osg::Vec2& p = ring[im];
                    double d1 = (b.x() - a.x()) * (p.y() - a.y()) - (b.y() - a.y()) * (p.x() - a.x());
                    double d2 = (c.x() - b.x()) * (p.y() - b.y()) - (c.y() - b.y()) * (p.x() - b.x());
                    double d3 = (a.x() - c.x()) * (p.y() - c.y()) - (a.y() - c.y()) * (p.x() - c.x());
                    if (d1 >= 0.0 && d2 >= 0.0 && d3 >= 0.0) { inside = true; break; }
                }
                if (inside) continue;
                batch.tri(osg::Vec3(a.x(), a.y(), (float)y), osg::Vec3(b.x(), b.y(), (float)y),
                          osg::Vec3(c.x(), c.y(), (float)y), col);
                idx.erase(idx.begin() + k); clipped = true; break;
            }
            if (!clipped) break;
        }
    }

    struct Body
    {
        std::vector<osg::Vec2> ring;  // osg world (x, -south)
        double dem;
        std::string kind;
        std::string name;
    };

    static std::vector<std::string> splitObjects(const std::string& block)
    {
        std::vector<std::string> out;
        int depth = 0; size_t start = std::string::npos;
        for (size_t i = 0; i < block.size(); ++i)
        {
            if (block[i] == '{') { if (depth == 0) start = i; depth++; }
            else if (block[i] == '}')
            {
                depth--;
                if (depth == 0 && start != std::string::npos)
                { out.push_back(block.substr(start, i - start + 1)); start = std::string::npos; }
            }
        }
        return out;
    }

    static void parseBodies(const std::string& text, const char* name, std::vector<Body>& bodies)
    {
        size_t p = findArray(text, name);
        if (p == std::string::npos) return;
        std::string block = sliceBlock(text, p - 1);
        std::vector<std::string> objs = splitObjects(block);
        for (size_t i = 0; i < objs.size(); ++i)
        {
            Body b; b.dem = 0.0;
            size_t o = objs[i].find("\"outer\"");
            if (o == std::string::npos) o = objs[i].find("outer");
            size_t ob = (o == std::string::npos) ? std::string::npos
                                                : objs[i].find('[', o);
            if (ob == std::string::npos) continue;
            std::string ring = sliceBlock(objs[i], ob);
            std::vector<double> nums; parseNumbers(ring, nums);
            for (size_t k = 0; k + 1 < nums.size(); k += 2)
                b.ring.push_back(osg::Vec2((float)nums[k], (float)(-nums[k + 1])));
            if (b.ring.size() < 3) continue;

            size_t d = objs[i].find("\"dem\"");
            if (d == std::string::npos) d = objs[i].find("dem");
            if (d != std::string::npos)
            {
                size_t colon = objs[i].find(':', d);
                if (colon != std::string::npos) b.dem = atof(objs[i].c_str() + colon + 1);
            }
            size_t k = objs[i].find("\"kind\"");
            if (k == std::string::npos) k = objs[i].find("kind");
            if (k != std::string::npos)
            {
                size_t q0 = objs[i].find('\'', k); size_t q1 = objs[i].find('\'', (q0 == std::string::npos) ? k : q0 + 1);
                if (q0 != std::string::npos && q1 != std::string::npos)
                    b.kind = objs[i].substr(q0 + 1, q1 - q0 - 1);
            }
            size_t nm = objs[i].find("\"name\"");
            if (nm == std::string::npos) nm = objs[i].find("name");
            if (nm != std::string::npos)
            {
                size_t q0 = objs[i].find('"', nm + 4); size_t q1 = objs[i].find('"', (q0 == std::string::npos) ? nm : q0 + 1);
                if (q0 != std::string::npos && q1 != std::string::npos)
                    b.name = objs[i].substr(q0 + 1, q1 - q0 - 1);
            }
            bodies.push_back(b);
        }
    }

    static bool loadRelief(const std::string& citySrcDir, ReliefGrid& grid)
    {
        std::string text;
        if (!loadText(citySrcDir + "/cpReliefData.js", text)) return false;
        grid.datum = 3.51;
        std::string reliefText;
        if (loadText(citySrcDir + "/cpRelief.js", reliefText))
            grid.datum = parseNumberAfter(reliefText, "CP_DATUM =", 3.51);
        grid.x0 = parseNumberAfter(text, "x0:", -966.0);
        grid.z0 = parseNumberAfter(text, "z0:", -1946.0);
        grid.step = parseNumberAfter(text, "step:", 14.0);
        grid.nx = (int)parseNumberAfter(text, "nx:", 203);
        grid.nz = (int)parseNumberAfter(text, "nz:", 292);

        size_t rel = text.find("rel:");
        size_t dem = text.find("dem:");
        if (rel == std::string::npos || dem == std::string::npos) return false;
        size_t q0 = text.find('\'', rel), q1 = text.find('\'', q0 + 1);
        if (q0 == std::string::npos || q1 == std::string::npos) return false;
        if (!decodeBase64Int16(text.substr(q0 + 1, q1 - q0 - 1), grid.rel)) return false;
        q0 = text.find('\'', dem); q1 = text.find('\'', q0 + 1);
        if (q0 == std::string::npos || q1 == std::string::npos) return false;
        if (!decodeBase64Int16(text.substr(q0 + 1, q1 - q0 - 1), grid.dem)) return false;
        return grid.rel.size() == (size_t)grid.nx * grid.nz &&
               grid.dem.size() == (size_t)grid.nx * grid.nz;
    }

    static osg::Group* makeSceneGroup(const std::string& name)
    {
        osg::Group* group = new osg::Group;
        group->setName(name);
        return group;
    }

    // 1x1 occlusion/roughness/metallic texture for the G-Buffer's ShininessMap
    // (unit 3). Without it the pipeline's default is roughness 1 / metallic 0,
    // which makes the lakes look like painted concrete instead of water.
    static osg::Texture2D* makeMaterialTexture(float roughness, float metallic)
    {
        osg::ref_ptr<osg::Image> image = new osg::Image;
        image->allocateImage(1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE);
        unsigned char* ptr = image->data();
        ptr[0] = 255;
        ptr[1] = (unsigned char)(osg::clampBetween(roughness, 0.0f, 1.0f) * 255.0f);
        ptr[2] = (unsigned char)(osg::clampBetween(metallic, 0.0f, 1.0f) * 255.0f);
        ptr[3] = 255;
        osg::Texture2D* tex = new osg::Texture2D(image.get());
        tex->setFilter(osg::Texture2D::MIN_FILTER, osg::Texture2D::NEAREST);
        tex->setFilter(osg::Texture2D::MAG_FILTER, osg::Texture2D::NEAREST);
        tex->setWrap(osg::Texture2D::WRAP_S, osg::Texture2D::CLAMP_TO_EDGE);
        tex->setWrap(osg::Texture2D::WRAP_T, osg::Texture2D::CLAMP_TO_EDGE);
        return tex;
    }

    static void addGeode(osg::Group* group, const std::string& name, Batch& batch,
                         float roughness = 0.85f, float metallic = 0.0f,
                         unsigned int extraMask = SHADOW_CASTER_MASK)
    {
        osg::Geometry* geom = batch.finish();
        if (!geom) return;
        osg::Geode* geode = new osg::Geode;
        geode->setName(name);
        geode->addDrawable(geom);
        geode->getOrCreateStateSet()->setTextureAttributeAndModes(
            3, makeMaterialTexture(roughness, metallic), osg::StateAttribute::ON);
        osgVerse::Pipeline::setPipelineMask(*geode, DEFERRED_SCENE_MASK | extraMask,
            osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
        group->addChild(geode);
    }
}

osg::Group* createValdradaCentralPark(const std::string& citySrcDir,
                                      bool withWater, bool withFlora, bool withRocks, bool withDrives)
{
    if (!osgDB::fileExists(citySrcDir + "/cpLandData.js"))
    {
        printValdradaDataHint(citySrcDir + "/cpLandData.js (client/src/city)");
        return NULL;
    }

    ReliefGrid grid;
    bool hasRelief = loadRelief(citySrcDir, grid);

    std::string landText;
    if (!loadText(citySrcDir + "/cpLandData.js", landText))
    { printValdradaDataHint(citySrcDir + "/cpLandData.js"); return NULL; }

    osg::Group* group = makeSceneGroup("valdrada_central_park");
    unsigned int treeCount = 0, waterCount = 0, rockCount = 0, driveCount = 0, skippedTrees = 0;
    float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;

    // ---- Water bodies: flat polygons at their surveyed 3DEP level ------------
    if (withWater)
    {
        std::vector<Body> bodies;
        parseBodies(landText, "export const WATER", bodies);
        Batch batch;
        for (size_t i = 0; i < bodies.size(); ++i)
        {
            const Body& b = bodies[i];
            float y = 0.0f;
            if (hasRelief)
            {
                double cx = 0.0, cy = 0.0;
                for (size_t k = 0; k < b.ring.size(); ++k) { cx += b.ring[k].x(); cy += b.ring[k].y(); }
                cx /= b.ring.size(); cy /= b.ring.size();
                // cpDemToWorld(): the surveyed level relative to the bare-earth dem,
                // lifted onto the park's ground (rel)
                y = grid.groundY(cx, -cy) + (float)(b.dem - grid.demY(cx, -cy));
            }
            else y = 3.4f;
            osg::Vec4 col = srgb(0.10f, 0.22f, 0.235f);  // deep river green
            if (b.kind == "reservoir") col = srgb(0.09f, 0.20f, 0.25f);
            else if (b.kind == "stream") col = srgb(0.13f, 0.25f, 0.23f);
            triangulateRing(b.ring, y, batch, col);
            waterCount++;
        }
        addGeode(group, "valdrada_cp_water", batch, 0.10f, 0.0f);
    }

    // ---- Rock outcrops: low extruded slabs -----------------------------------
    if (withRocks && hasRelief)
    {
        std::vector<Body> rocks;
        parseBodies(landText, "export const ROCKS", rocks);
        Batch batch;
        osg::Vec4 top = srgb(0.52f, 0.50f, 0.45f), side = srgb(0.40f, 0.38f, 0.34f);
        for (size_t i = 0; i < rocks.size(); ++i)
        {
            const std::vector<osg::Vec2>& r = rocks[i].ring;
            if (r.size() < 3) continue;
            // outcrops sit at the local ground; a short skirt hides the seam
            for (size_t k = 0; k < r.size(); ++k)
            {
                const osg::Vec2& a = r[k]; const osg::Vec2& b = r[(k + 1) % r.size()];
                float ya = grid.groundY(a.x(), -a.y()), yb = grid.groundY(b.x(), -b.y());
                float h = 1.1f;
                osg::Vec3 p0(a.x(), a.y(), ya - 0.4f), p1(b.x(), b.y(), yb - 0.4f);
                osg::Vec3 p2(b.x(), b.y(), yb + h), p3(a.x(), a.y(), ya + h);
                batch.quad(p0, p1, p2, p3, side);
            }
            // top face, triangulated at a per-vertex ground offset
            std::vector<osg::Vec3> top3(r.size());
            for (size_t k = 0; k < r.size(); ++k)
                top3[k] = osg::Vec3(r[k].x(), r[k].y(),
                                   grid.groundY(r[k].x(), -r[k].y()) + 1.1f);
            for (size_t k = 1; k + 1 < top3.size(); ++k)
                batch.tri(top3[0], top3[k], top3[k + 1], top);
            rockCount++;
        }
        addGeode(group, "valdrada_cp_rocks", batch, 0.82f, 0.0f);
    }

    // ---- Park drives: asphalt ribbons ----------------------------------------
    if (withDrives && hasRelief)
    {
        std::string drivesText;
        if (loadText(citySrcDir + "/cpDrivesData.js", drivesText))
        {
            size_t p = findArray(drivesText, "export const CP_DRIVES");
            if (p != std::string::npos)
            {
                std::vector<std::string> objs = splitObjects(sliceBlock(drivesText, p - 1));
                Batch batch;
                osg::Vec4 col = srgb(0.18f, 0.18f, 0.17f);
                for (size_t i = 0; i < objs.size(); ++i)
                {
                    double w = parseNumberAfter(objs[i], "\"w\":", 0.0);
                    if (w <= 0.0) w = parseNumberAfter(objs[i], "w:", 8.0);
                    size_t pp = objs[i].find("pts");
                    if (pp == std::string::npos) continue;
                    size_t ob = objs[i].find('[', pp);
                    if (ob == std::string::npos) continue;
                    std::vector<double> nums;
                    parseNumbers(sliceBlock(objs[i], ob), nums);
                    if (nums.size() < 4) continue;
                    for (size_t k = 0; k + 3 < nums.size(); k += 2)
                    {
                        double x0 = nums[k], z0 = nums[k + 1], x1 = nums[k + 2], z1 = nums[k + 3];
                        double dx = x1 - x0, dz = z1 - z0, len = sqrt(dx * dx + dz * dz);
                        if (len < 1e-3) continue;
                        double nx = -dz / len * w * 0.5, nz = dx / len * w * 0.5;
                        // world y = -south
                        float ya = grid.groundY(x0, -z0) + 0.06f, yb = grid.groundY(x1, -z1) + 0.06f;
                        if (valdrada::excluded((float)((x0 + x1) * 0.5), (float)(-(z0 + z1) * 0.5)))
                            continue;   // a layer has opened the ground here
                        osg::Vec3 a((float)(x0 + nx), (float)-(z0 + nz), ya);
                        osg::Vec3 b((float)(x0 - nx), (float)-(z0 - nz), ya);
                        osg::Vec3 c((float)(x1 + nx), (float)-(z1 + nz), yb);
                        osg::Vec3 d((float)(x1 - nx), (float)-(z1 - nz), yb);
                        batch.quad(a, b, d, c, col);
                    }
                    driveCount++;
                }
                addGeode(group, "valdrada_cp_drives", batch, 0.72f, 0.0f);
            }
        }
    }

    // ---- Trees: 16k records of (x, z, crown, code) in decimetres -------------
    if (withFlora)
    {
        std::string floraText;
        if (loadText(citySrcDir + "/cpFloraData.js", floraText))
        {
            size_t p = floraText.find("const CP_TREES_37 = [");
            if (p != std::string::npos)
            {
                size_t ob = floraText.find('[', p + 20);
                std::string block = sliceBlock(floraText, ob);
                std::vector<double> nums; parseNumbers(block, nums);
                std::map<std::pair<int, int>, Batch*> chunks;
                const osg::Vec4 trunkCol = srgb(0.28f, 0.22f, 0.16f);

                for (size_t k = 0; k + 3 < nums.size(); k += 4)
                {
                    double wx = nums[k] * 0.1, south = nums[k + 1] * 0.1;
                    double crown = nums[k + 2] * 0.1;
                    int code = (int)nums[k + 3];
                    if (crown < 1.0) crown = 1.0;
                    if (crown > 40.0) crown = 40.0;
                    if (valdrada::excluded((float)wx, (float)-south)) { ++skippedTrees; continue; }   // pit, cut corridor
                    float y = hasRelief ? grid.groundY(wx, south) : 0.0f;
                    bool conifer = (code & 64) != 0;
                    bool woods = (code & 128) != 0;
                    int form = code & 15;

                    // species tint: woods darker, conifers darker still, a small
                    // per-tree variation so the canopy does not read as one mass
                    unsigned int h = (unsigned int)(nums[k] * 73856093.0 + nums[k + 1] * 19349663.0);
                    float v = 0.86f + 0.28f * ((h % 100) / 100.0f);
                    osg::Vec4 col = srgb(0.26f, 0.37f, 0.18f);
                    if (woods || form == 11) col = srgb(0.20f, 0.30f, 0.15f);
                    if (conifer || form == 9) col = srgb(0.15f, 0.25f, 0.16f);
                    if (form == 5 || form == 6) col = srgb(0.31f, 0.40f, 0.19f);  // planes/elms
                    col = osg::Vec4(col.r() * v, col.g() * v, col.b() * v, 1.0f);

                    float trunkH = (float)(conifer ? crown * 0.7 : 2.2 + crown * 0.35);
                    float r = (float)(crown * (conifer ? 0.34 : 0.5));
                    float canopyTop = (float)(conifer ? trunkH + crown * 2.2 : trunkH + crown * 0.95);

                    std::pair<int, int> key = std::make_pair((int)floor(wx / 512.0), (int)floor(south / 512.0));
                    Batch*& batch = chunks[key];
                    if (!batch) batch = new Batch();

                    // trunk: a 4-sided prism
                    float tx = (float)wx, ty = (float)-south;
                    float tr = (float)osg::maximum(0.12, crown * 0.045);
                    osg::Vec3 t0(tx - tr, ty - tr, y), t1(tx + tr, ty - tr, y);
                    osg::Vec3 t2(tx + tr, ty + tr, y), t3(tx - tr, ty + tr, y);
                    osg::Vec3 u0(tx - tr, ty - tr, y + trunkH), u1(tx + tr, ty - tr, y + trunkH);
                    osg::Vec3 u2(tx + tr, ty + tr, y + trunkH), u3(tx - tr, ty + tr, y + trunkH);
                    batch->quad(t0, t1, u1, u0, trunkCol); batch->quad(t1, t2, u2, u1, trunkCol);
                    batch->quad(t2, t3, u3, u2, trunkCol); batch->quad(t3, t0, u0, u3, trunkCol);

                    // canopy: three 5-sided tiers (conifers keep a narrow cone)
                    int sides = 5;
                    float r0 = r, r1 = conifer ? r * 0.62f : r * 0.82f, r2 = conifer ? r * 0.25f : r * 0.38f;
                    float z0 = y + trunkH, z1 = y + trunkH + (canopyTop - y - trunkH) * 0.45f;
                    float z2 = y + trunkH + (canopyTop - y - trunkH) * 0.78f;
                    float phase = (float)((h % 360) * 0.0174533);
                    std::vector<osg::Vec3> ring0(sides), ring1(sides), ring2(sides);
                    for (int s = 0; s < sides; ++s)
                    {
                        float a0 = phase + 6.2831853f * s / sides;
                        float a1 = phase + 6.2831853f * (s + 1) / sides;
                        ring0[s] = osg::Vec3(tx + cosf(a0) * r0, ty + sinf(a0) * r0, z0);
                        ring1[s] = osg::Vec3(tx + cosf(a0) * r1, ty + sinf(a0) * r1, z1);
                        ring2[s] = osg::Vec3(tx + cosf(a0) * r2, ty + sinf(a0) * r2, z2);
                        int sn = (s + 1) % sides;
                        osg::Vec3 b0(tx + cosf(a1) * r0, ty + sinf(a1) * r0, z0);
                        osg::Vec3 b1(tx + cosf(a1) * r1, ty + sinf(a1) * r1, z1);
                        osg::Vec3 b2(tx + cosf(a1) * r2, ty + sinf(a1) * r2, z2);
                        batch->quad(ring0[s], b0, b1, ring1[s], col);
                        batch->quad(ring1[s], b1, b2, ring2[s], col);
                        osg::Vec3 apex(tx, ty, canopyTop);
                        batch->tri(ring2[s], b2, apex, col);
                    }
                    treeCount++;
                    minX = osg::minimum(minX, (float)wx); maxX = osg::maximum(maxX, (float)wx);
                    minY = osg::minimum(minY, (float)-south); maxY = osg::maximum(maxY, (float)-south);
                }

                for (std::map<std::pair<int, int>, Batch*>::iterator it = chunks.begin();
                     it != chunks.end(); ++it)
                {
                    std::stringstream ss; ss << "valdrada_cp_trees_" << it->first.first
                                             << "_" << it->first.second;
                    addGeode(group, ss.str(), *it->second, 0.9f, 0.0f);
                    delete it->second;
                }
            }
        }
        else printValdradaDataHint(citySrcDir + "/cpFloraData.js");
    }

    if (group->getNumChildren() == 0) { group->unref(); return NULL; }
    OSG_NOTICE << "[Valdrada] central park: water=" << waterCount << " rocks=" << rockCount
               << " drives=" << driveCount << " trees=" << treeCount
               << " (skipped by exclusion: " << skippedTrees << ")"
               << " extent=(" << minX << "," << minY << ")-(" << maxX << "," << maxY << ")"
               << (hasRelief ? "" : " [no relief grid, flat]") << std::endl;
    return group;
}
