#include "valdrada_landmarks.h"
#include "valdrada_data.h"
#include <osg/Array>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/LOD>
#include <osg/MatrixTransform>
#include <osg/Notify>
#include <osg/PrimitiveSet>
#include <osgDB/ReadFile>
#include <pipeline/Pipeline.h>
#include <picojson.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>

namespace
{
    static float srgbChannel(float c)
    { return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f); }
    static osg::Vec4 srgb(float r, float g, float b)
    { return osg::Vec4(srgbChannel(r), srgbChannel(g), srgbChannel(b), 1.0f); }

    static const osg::Vec4 C_STONE = srgb(0.68f, 0.63f, 0.54f);
    static const osg::Vec4 C_LIMESTONE = srgb(0.77f, 0.74f, 0.67f);
    static const osg::Vec4 C_CONCRETE = srgb(0.56f, 0.56f, 0.54f);
    static const osg::Vec4 C_STEEL = srgb(0.30f, 0.34f, 0.37f);
    static const osg::Vec4 C_GLASS = srgb(0.24f, 0.36f, 0.44f);
    static const osg::Vec4 C_GLASS_WARM = srgb(0.38f, 0.39f, 0.36f);
    static const osg::Vec4 C_COPPER = srgb(0.31f, 0.51f, 0.44f);
    static const osg::Vec4 C_GOLD = srgb(0.72f, 0.57f, 0.24f);

    static double num(const picojson::value& v, const char* key, double def = 0.0)
    {
        if (!v.is<picojson::object>() || !v.contains(key)) return def;
        const picojson::value& x = v.get(key);
        return x.is<double>() ? x.get<double>() : def;
    }
    static std::string text(const picojson::value& v, const char* key)
    {
        if (!v.is<picojson::object>() || !v.contains(key)) return std::string();
        const picojson::value& x = v.get(key);
        return x.is<std::string>() ? x.get<std::string>() : std::string();
    }
    static bool point3(const picojson::value& v, double& x, double& y, double& z)
    {
        if (!v.is<picojson::array>()) return false;
        const picojson::array& a = v.get<picojson::array>();
        if (a.size() < 3 || !a[0].is<double>() || !a[1].is<double>() || !a[2].is<double>())
            return false;
        x = a[0].get<double>(); y = a[1].get<double>(); z = a[2].get<double>();
        return true;
    }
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
        { face(a, b, c, color); face(a, c, d, color); }

        void frustum(const std::vector<osg::Vec3>& lo, const std::vector<osg::Vec3>& hi,
                     const osg::Vec4& color)
        {
            if (lo.size() < 3 || lo.size() != hi.size()) return;
            for (size_t i = 0; i < lo.size(); ++i)
            {
                size_t j = (i + 1) % lo.size();
                quad(lo[i], lo[j], hi[j], hi[i], color);
            }
            for (size_t i = 1; i + 1 < lo.size(); ++i)
            {
                face(lo[0], lo[i + 1], lo[i], color);
                face(hi[0], hi[i], hi[i + 1], color);
            }
        }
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
        void box(float cx, float cy, float z0, float z1, float w, float d,
                 const osg::Vec4& color, float rot = 0.0f)
        {
            frustum(ring(cx, cy, z0, w * 0.5f, d * 0.5f, 4, rot + 0.7853982f),
                    ring(cx, cy, z1, w * 0.5f, d * 0.5f, 4, rot + 0.7853982f), color);
        }
        void coneZ(float cx, float cy, float z0, float z1, float r0, float r1,
                   const osg::Vec4& color, int sides = 12)
        {
            frustum(ring(cx, cy, z0, r0, r0, sides), ring(cx, cy, z1, r1, r1, sides), color);
        }
        void beamBox(const osg::Vec3& p0, const osg::Vec3& p1, float w, float d,
                     const osg::Vec4& color)
        {
            osg::Vec3 dir = p1 - p0;
            if (dir.length2() < 1e-8f) return;
            dir.normalize();
            osg::Vec3 side = osg::Vec3(-dir.y(), dir.x(), 0.0f);
            if (side.length2() < 1e-8f) side.set(1.0f, 0.0f, 0.0f);
            side.normalize();
            osg::Vec3 up = dir ^ side; up.normalize();
            side *= w * 0.5f; up *= d * 0.5f;
            std::vector<osg::Vec3> a, b;
            a.push_back(p0 - side - up); a.push_back(p0 + side - up);
            a.push_back(p0 + side + up); a.push_back(p0 - side + up);
            b.push_back(p1 - side - up); b.push_back(p1 + side - up);
            b.push_back(p1 + side + up); b.push_back(p1 - side + up);
            frustum(a, b, color);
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

    struct Level { float f, w, d; };
    struct Record
    {
        std::string key, name, kind, feature, drawnBy, mode, bin;
        int lmId;
        double cx, cz, top, radius;
        double originY;
        int v0, nv, i0, ni;
        Record() : lmId(0), cx(0.0), cz(0.0), top(0.0), radius(50.0),
                   originY(0.0), v0(0), nv(0), i0(0), ni(0) {}
    };

    static void parseRecords(const picojson::value& root, std::vector<Record>& out)
    {
        if (!root.contains("landmarks") || !root.get("landmarks").is<picojson::array>()) return;
        const picojson::array& arr = root.get("landmarks").get<picojson::array>();
        for (size_t i = 0; i < arr.size(); ++i)
        {
            const picojson::value& v = arr[i];
            if (!v.is<picojson::object>()) continue;
            Record r;
            r.key = text(v, "key"); r.name = text(v, "name");
            r.kind = text(v, "kind"); r.feature = text(v, "feature");
            r.drawnBy = text(v, "drawnBy"); r.mode = text(v, "mode");
            r.bin = text(v, "bin");
            r.lmId = (int)num(v, "lmId");
            double x = 0.0, y = 0.0, z = 0.0;
            if (v.contains("center")) point3(v.get("center"), x, y, z);
            r.cx = x; r.cz = z;
            r.top = num(v, "top", 40.0); r.radius = num(v, "radius", 50.0);
            if (v.contains("l6") && v.get("l6").is<picojson::object>())
            {
                const picojson::value& l = v.get("l6");
                double ox = 0.0, oy = 0.0, oz = 0.0;
                if (l.contains("origin")) point3(l.get("origin"), ox, oy, oz);
                r.originY = oy;
                r.v0 = (int)num(l, "v0"); r.nv = (int)num(l, "nv");
                r.i0 = (int)num(l, "i0"); r.ni = (int)num(l, "ni");
            }
            out.push_back(r);
        }
    }

    static std::string dirName(const std::string& path)
    {
        std::string p = path;
        while (!p.empty() && (p[p.size() - 1] == '/' || p[p.size() - 1] == '\\'))
            p.erase(p.size() - 1);
        size_t pos = p.find_last_of("/\\");
        return pos == std::string::npos ? std::string() : p.substr(0, pos);
    }

    struct L6Cache
    {
        std::vector<char> data;
        const int16_t* pos;
        const uint8_t* col;
        const uint32_t* idx;
        size_t posCount, colCount, idxCount;
        float scale;
        L6Cache() : pos(NULL), col(NULL), idx(NULL), posCount(0), colCount(0),
                    idxCount(0), scale(0.125f) {}

        bool section(const picojson::value& header, const char* name,
                     size_t base, size_t total, const char** ptr, size_t& count)
        {
            if (!header.contains("sections") || !header.get("sections").is<picojson::array>())
                return false;
            const picojson::array& ss = header.get("sections").get<picojson::array>();
            for (size_t i = 0; i < ss.size(); ++i)
            {
                if (text(ss[i], "name") != name) continue;
                size_t off = (size_t)num(ss[i], "offset");
                size_t bytes = (size_t)num(ss[i], "bytes");
                count = (size_t)num(ss[i], "length");
                if (base + off + bytes > total) return false;
                *ptr = &data[base + off];
                return true;
            }
            return false;
        }
        bool load(const std::string& file)
        {
            std::ifstream in(file.c_str(), std::ios::in | std::ios::binary);
            if (!in.good()) return false;
            in.seekg(0, std::ios::end); size_t size = (size_t)in.tellg(); in.seekg(0);
            if (size < 16) return false;
            data.resize(size);
            in.read(&data[0], size);
            uint32_t magic = 0, headerLen = 0;
            memcpy(&magic, &data[0], 4); memcpy(&headerLen, &data[4], 4);
            if (magic != 0x43544c31 || headerLen == 0 || 8 + headerLen > size) return false;
            std::string json(&data[8], headerLen);
            picojson::value header; std::string err = picojson::parse(header, json);
            if (!err.empty()) return false;
            scale = (float)num(header, "scale", 0.125);
            size_t base = 8 + headerLen + ((4 - ((8 + headerLen) % 4)) % 4);
            const char* p = NULL; size_t n = 0;
            if (!section(header, "pos", base, size, &p, n)) return false;
            pos = reinterpret_cast<const int16_t*>(p); posCount = n;
            if (!section(header, "col", base, size, &p, n)) return false;
            col = reinterpret_cast<const uint8_t*>(p); colCount = n;
            if (!section(header, "idx", base, size, &p, n)) return false;
            idx = reinterpret_cast<const uint32_t*>(p); idxCount = n;
            return posCount >= 3 && colCount >= 4 && idxCount > 0;
        }
    };

    static void buildFromL6(Batch& batch, const std::vector<Record>& records,
                            const L6Cache& cache, bool skipStatue)
    {
        int skippedTriangles = 0;
        for (size_t k = 0; k < records.size(); ++k)
        {
            const Record& r = records[k];
            // Bridges are already built by valdrada_bridges.cpp; the liberty GLB
            // replaces the L6 silhouette when the four-level model is available.
            if (r.ni < 3 || r.kind == "bridge" ||
                (skipStatue && r.key == "statueOfLiberty")) continue;
            if (r.i0 < 0) continue;
            const size_t i0 = (size_t)r.i0;
            const size_t iEnd = std::min(i0 + (size_t)r.ni, cache.idxCount);
            for (size_t t = i0; t + 2 < iEnd; t += 3)
            {
                osg::Vec3 tri[3];
                osg::Vec4 colr;
                bool valid = true;
                for (int w = 0; w < 3; ++w)
                {
                    uint32_t vi = cache.idx[t + w];
                    if ((size_t)vi >= cache.posCount / 3 || (size_t)vi * 4 + 3 >= cache.colCount)
                    { valid = false; break; }
                    float x = (float)(cache.pos[vi * 3] * cache.scale);
                    float y = (float)(cache.pos[vi * 3 + 1] * cache.scale);
                    float z = (float)(cache.pos[vi * 3 + 2] * cache.scale);
                    tri[w] = toOsg(x, y, z);
                    if (w == 0)
                        colr = osg::Vec4(srgbChannel(cache.col[vi * 4] / 255.0f),
                                         srgbChannel(cache.col[vi * 4 + 1] / 255.0f),
                                         srgbChannel(cache.col[vi * 4 + 2] / 255.0f), 1.0f);
                }
                if (!valid) { ++skippedTriangles; continue; }
                const osg::Vec3 offset((float)r.cx, (float)(-r.cz), (float)r.originY);
                batch.face(tri[0] + offset, tri[1] + offset, tri[2] + offset, colr);
            }
        }
        if (skippedTriangles > 0)
            OSG_WARN << "[Valdrada] L6 landmarks skipped " << skippedTriangles
                     << " triangles with out-of-range indices" << std::endl;
    }

    static void addSetback(Batch& batch, float x, float y, float base, float h,
                           float w, float d, const std::vector<Level>& levels,
                           const osg::Vec4& color, float mast)
    {
        if (levels.size() < 2) return;
        for (size_t i = 0; i + 1 < levels.size(); ++i)
        {
            float z0 = base + h * levels[i].f, z1 = base + h * levels[i + 1].f;
            if (z1 - z0 < 0.5f) continue;
            batch.box(x, y, z0, z1, w * levels[i].w, d * levels[i].d, color);
        }
        float top = base + h * levels.back().f;
        if (mast > 1.0f)
        {
            batch.coneZ(x, y, top, base + h + mast,
                        w * levels.back().w * 0.12f, 0.25f, C_STEEL, 8);
        }
    }

    static void addColumns(Batch& batch, float x, float y, float base, float h,
                           float w, float d, int count, const osg::Vec4& color)
    {
        float span = w * 0.86f;
        for (int i = 0; i < count; ++i)
        {
            float u = count == 1 ? 0.0f : -0.5f + (float)i / (count - 1);
            batch.coneZ(x + u * span, y - d * 0.5f, base, base + h, 0.6f, 0.5f, color, 8);
        }
    }

    static void addPediment(Batch& batch, float x, float y, float base, float h,
                            float w, float d, const osg::Vec4& color)
    {
        std::vector<osg::Vec3> lo, hi;
        lo.push_back(osg::Vec3(x - w * 0.5f, y - d * 0.5f, base));
        lo.push_back(osg::Vec3(x + w * 0.5f, y - d * 0.5f, base));
        lo.push_back(osg::Vec3(x + w * 0.5f, y - d * 0.5f - 0.3f, base));
        lo.push_back(osg::Vec3(x - w * 0.5f, y - d * 0.5f - 0.3f, base));
        hi.push_back(osg::Vec3(x - w * 0.5f, y - d * 0.5f, base + h * 0.28f));
        hi.push_back(osg::Vec3(x + w * 0.5f, y - d * 0.5f, base + h * 0.28f));
        hi.push_back(osg::Vec3(x, y - d * 0.5f - 0.3f, base + h));
        hi.push_back(osg::Vec3(x, y - d * 0.5f - 0.3f, base + h));
        batch.frustum(lo, hi, color);
    }

    static void addClassic(Batch& batch, const Record& r, float x, float y,
                           float base, float h, float w, float d, bool dome, bool spire)
    {
        batch.box(x, y, base, base + 1.2f, w * 1.15f, d * 1.15f, C_CONCRETE);
        batch.box(x, y, base + 1.2f, base + h * 0.62f, w, d, C_STONE);
        addColumns(batch, x, y, base + 1.2f, h * 0.42f, w, d, 8, C_LIMESTONE);
        batch.box(x, y, base + h * 0.62f, base + h * 0.70f, w * 1.05f, d * 1.05f, C_LIMESTONE);
        addPediment(batch, x, y, base + h * 0.70f, h * 0.16f, w * 0.9f, d, C_LIMESTONE);
        if (dome)
        {
            float dz = base + h * 0.70f;
            float rad = osg::minimum(w, d) * 0.34f;
            batch.coneZ(x, y, dz, dz + h * 0.22f, rad, rad * 0.96f, C_LIMESTONE, 16);
            batch.coneZ(x, y, dz + h * 0.22f, dz + h * 0.32f, rad, rad * 0.15f, C_LIMESTONE, 16);
            if (spire) batch.coneZ(x, y, dz + h * 0.32f, base + h, 1.6f, 0.2f, C_GOLD, 8);
        }
        else if (spire)
            batch.coneZ(x, y, base + h * 0.70f, base + h, w * 0.16f, 0.4f, C_STONE, 8);
        (void)r;
    }

    static void addLibertyPedestal(Batch& batch, float x, float y, float base, float h)
    {
        float ped = h * 0.47f;
        batch.box(x, y, base, base + ped * 0.18f, 30.0f, 30.0f, C_STONE);
        batch.box(x, y, base + ped * 0.18f, base + ped * 0.78f, 22.0f, 22.0f, C_STONE);
        batch.box(x, y, base + ped * 0.78f, base + ped, 26.0f, 26.0f, C_LIMESTONE);
    }

    static void addStatue(Batch& batch, float x, float y, float base, float h)
    {
        float ped = h * 0.47f;
        addLibertyPedestal(batch, x, y, base, h);
        batch.coneZ(x, y, base + ped, base + ped + h * 0.22f, 12.0f, 6.0f, C_COPPER, 16);
        batch.coneZ(x, y, base + ped + h * 0.22f, base + ped + h * 0.31f,
                    6.0f, 3.4f, C_COPPER, 12);
        float headZ = base + ped + h * 0.35f;
        batch.coneZ(x, y, headZ - 3.0f, headZ + 2.5f, 3.2f, 2.4f, C_COPPER, 10);
        for (int i = 0; i < 7; ++i)
        {
            float a = 6.2831853f * i / 7.0f;
            float sx = x + cosf(a) * 3.2f, sy = y + sinf(a) * 3.2f;
            batch.coneZ(sx, sy, headZ + 1.5f, headZ + 6.0f, 0.45f, 0.06f, C_COPPER, 5);
        }
        osg::Vec3 shoulder(x - 3.0f, y, headZ - 2.0f);
        osg::Vec3 hand(x - 8.0f, y - 1.0f, headZ + 6.0f);
        batch.beamBox(shoulder, hand, 2.4f, 2.4f, C_COPPER);
        batch.beamBox(hand, hand + osg::Vec3(0.0f, 0.0f, h * 0.12f),
                      0.45f, 0.45f, C_COPPER);
        batch.coneZ(hand.x(), hand.y(), hand.z() + h * 0.12f - 1.5f,
                    base + h, 3.0f, 0.4f, C_GOLD, 8);
        batch.beamBox(osg::Vec3(x + 3.0f, y, base + ped + h * 0.12f),
                      osg::Vec3(x + 9.0f, y + 2.0f, base + ped + h * 0.34f),
                      1.2f, 0.3f, C_COPPER);
    }

    static void buildProcedural(Batch& batch, const Record& r)
    {
        float x = (float)r.cx, y = (float)(-r.cz);
        float base = (float)r.originY;
        float h = (float)r.top;
        // radius in landmarks.json is the bounding radius of the whole massing,
        // not the half-width. The near tile's own extrusion is about 0.73*r by
        // 0.53*r, so the replacement must be at least that large to cover it.
        float w = osg::maximum(24.0f, osg::minimum(220.0f, (float)(r.radius * 0.78)));
        float d = osg::maximum(20.0f, osg::minimum(180.0f, (float)(r.radius * 0.58)));
        const std::string& k = r.key;

        if (k == "statueOfLiberty") { addStatue(batch, x, y, base, h); return; }
        if (k == "oneWTC") { w = 96.0f; d = 96.0f; }
        if (k == "flatiron") { w = 88.0f; d = 64.0f; }

        if (k == "empireState")
        {
            std::vector<Level> lv = {{0,1.0f,1.0f},{.07f,.94f,.94f},{.21f,.86f,.86f},
                {.27f,.78f,.78f},{.70f,.62f,.62f},{.79f,.55f,.55f},{.83f,.49f,.49f},
                {.87f,.40f,.40f},{.90f,.34f,.34f},{.93f,.30f,.30f}};
            addSetback(batch, x, y, base, h, w, d, lv, C_LIMESTONE, h * 0.16f);
            return;
        }
        if (k == "chrysler")
        {
            std::vector<Level> lv = {{0,1.0f,1.0f},{.22f,.92f,.92f},{.55f,.78f,.78f},
                {.70f,.68f,.68f},{.78f,.72f,.72f},{.84f,.60f,.60f},{.90f,.42f,.42f},
                {.96f,.24f,.24f}};
            addSetback(batch, x, y, base, h, w, d, lv, C_STEEL, h * 0.12f);
            for (int i = 0; i < 7; ++i)
                batch.box(x, y, base + h * (0.71f + i * 0.035f),
                          base + h * (0.725f + i * 0.035f), w * (0.70f - i * 0.05f),
                          d * (0.70f - i * 0.05f), C_GOLD);
            return;
        }
        if (k == "oneWTC")
        {
            float rad = w * 0.68f;
            for (int i = 0; i < 8; ++i)
            {
                float a0 = 6.2831853f * i / 8.0f, a1 = 6.2831853f * (i + 1) / 8.0f;
                std::vector<osg::Vec3> lo, hi;
                lo.push_back(osg::Vec3(x, y, base));
                lo.push_back(osg::Vec3(x + cosf(a0) * rad, y + sinf(a0) * rad, base));
                lo.push_back(osg::Vec3(x + cosf(a1) * rad, y + sinf(a1) * rad, base));
                hi.push_back(osg::Vec3(x, y, base + h * 0.86f));
                hi.push_back(osg::Vec3(x + cosf(a0) * rad * 0.26f, y + sinf(a0) * rad * 0.26f,
                                       base + h * 0.86f));
                hi.push_back(osg::Vec3(x + cosf(a1) * rad * 0.26f, y + sinf(a1) * rad * 0.26f,
                                       base + h * 0.86f));
                batch.frustum(lo, hi, i % 2 ? C_GLASS : C_GLASS_WARM);
            }
            batch.coneZ(x, y, base + h * 0.86f, base + h, 4.0f, 0.3f, C_STEEL, 12);
            return;
        }
        if (k == "flatiron")
        {
            std::vector<osg::Vec3> lo, hi;
            for (int i = 0; i < 3; ++i)
            {
                float a = 6.2831853f * i / 3.0f + 0.35f;
                lo.push_back(osg::Vec3(x + cosf(a) * w * 0.55f, y + sinf(a) * d * 0.55f, base));
                hi.push_back(osg::Vec3(x + cosf(a) * w * 0.48f, y + sinf(a) * d * 0.48f,
                                       base + h));
            }
            batch.frustum(lo, hi, C_STONE);
            return;
        }
        if (k == "lowLibrary" || k == "grantsTomb" || k == "riversideChurch" ||
            k == "stJohnDivine" || k == "stPatricks" || k == "nypl" ||
            k == "grandCentral" || k == "municipalBldg" || k == "unSecretariat")
        {
            bool dome = k == "lowLibrary" || k == "grantsTomb";
            bool spire = k == "riversideChurch" || k == "stJohnDivine" || k == "stPatricks";
            addClassic(batch, r, x, y, base, h, w, d, dome, spire);
            return;
        }

        std::vector<Level> lv;
        if (k == "p432park" || k == "cpTower" || k == "steinway" || k == "one57" ||
            k == "p56leonard")
            lv = {{0,1.0f,1.0f},{.82f,1.0f,1.0f},{1.0f,1.0f,1.0f}};
        else if (k == "woolworth" || k == "metLife")
            lv = {{0,1.0f,1.0f},{.55f,.82f,.82f},{.74f,.62f,.62f},{.88f,.42f,.42f},{1.0f,.18f,.18f}};
        else if (k == "citigroup" || k == "boaTower" || k == "p30hudson" || k == "p8spruce")
            lv = {{0,1.0f,1.0f},{.15f,.92f,.92f},{.62f,.78f,.78f},{.86f,.62f,.62f},{1.0f,.48f,.48f}};
        else
            lv = {{0,1.0f,1.0f},{.18f,.90f,.90f},{.42f,.76f,.76f},{.68f,.62f,.62f},
                  {.84f,.50f,.50f},{.94f,.40f,.40f}};
        const osg::Vec4& color = (k == "hearst" || k == "seagram") ? C_GLASS : C_CONCRETE;
        addSetback(batch, x, y, base, h, w, d, lv, color, k == "oneTimesSquare" ? 0.0f : h * 0.05f);
    }
}

    // Four-level Statue of Liberty scan, matching the client's LOD distances.
    // The loader converts glTF Y-up to OSG Z-up; the source GLBs use
    // KHR_mesh_quantization + EXT_meshopt_compression.
    static osg::Node* loadStatueLod(const Record& r, const std::string& modelsDir)
    {
        static const char* files[] =
        {
            "liberty_statue_l0.glb", "liberty_statue_l1.glb",
            "liberty_statue_l2.glb", "liberty_statue_l3.glb"
        };
        static const float distances[] = { 0.0f, 650.0f, 2400.0f, 7000.0f };
        struct LoadedLevel { osg::ref_ptr<osg::Node> node; int level; };
        std::vector<LoadedLevel> levels;
        for (int i = 0; i < 4; ++i)
        {
            std::string file = modelsDir.empty() ? files[i] : modelsDir + "/" + files[i];
            osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(file);
            if (node.valid()) { LoadedLevel l; l.node = node; l.level = i; levels.push_back(l); }
            else OSG_WARN << "[Valdrada] Liberty LOD missing: " << file << std::endl;
        }
        if (levels.empty()) return NULL;

        osg::ref_ptr<osg::LOD> lod = new osg::LOD;
        lod->setName("liberty:statue");
        lod->setRangeMode(osg::LOD::DISTANCE_FROM_EYE_POINT);
        lod->setCenterMode(osg::LOD::USER_DEFINED_CENTER);
        lod->setCenter(osg::Vec3(0.0f, 0.0f, 0.0f));
        lod->setRadius(60.0f);
        for (size_t k = 0; k < levels.size(); ++k)
        {
            // If a level is missing, stretch the nearest loaded level to cover
            // its range rather than leaving a hole in the statue.
            float minDistance = k == 0 ? 0.0f : distances[levels[k].level];
            float maxDistance = (k + 1 < levels.size()) ? distances[levels[k + 1].level] : FLT_MAX;
            lod->addChild(levels[k].node.get());
            lod->setRange((unsigned int)k, minDistance, maxDistance);
        }

        osg::MatrixTransform* root = new osg::MatrixTransform;
        root->setName("valdrada_liberty_statue");
        // The GLB contains the statue and flame, not Hunt's pedestal. Keep the
        // procedural pedestal and seat the scan on its top.
        root->setMatrix(osg::Matrix::translate(r.cx, -r.cz,
                         r.originY + r.top * 0.47));
        root->addChild(lod.get());
        osgVerse::Pipeline::setPipelineMask(*root,
            DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK,
            osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
        OSG_NOTICE << "[Valdrada] liberty statue LOD: " << levels.size()
                   << " levels from " << modelsDir << std::endl;
        return root;
    }

osg::Group* createValdradaLandmarks(const std::string& landmarksFile)
{
    std::ifstream in(landmarksFile.c_str(), std::ios::in | std::ios::binary);
    if (!in.good())
    {
        printValdradaDataHint(landmarksFile);
        return NULL;
    }
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    picojson::value root;
    std::string err = picojson::parse(root, content);
    if (!err.empty() || !root.is<picojson::object>())
    {
        printValdradaDataHint(landmarksFile + " (invalid JSON: " + err + ")");
        return NULL;
    }

    std::vector<Record> records;
    parseRecords(root, records);
    const Record* statueRecord = NULL;
    for (size_t i = 0; i < records.size(); ++i)
        if (records[i].key == "statueOfLiberty") { statueRecord = &records[i]; break; }

    std::string dataDir = dirName(landmarksFile);
    std::string modelsDir = dataDir.empty() ? std::string()
                          : dirName(dataDir) + "/models/landmarks";
    osg::ref_ptr<osg::Node> statue;
    if (statueRecord) statue = loadStatueLod(*statueRecord, modelsDir);
    const bool skipStatue = statue.valid();

    Batch batch;
    std::string source = "procedural builders";
    std::string l6name = text(root, "file");
    if (!l6name.empty())
    {
        std::string l6file = dirName(landmarksFile);
        if (!l6file.empty()) l6file += "/";
        l6file += l6name;
        L6Cache cache;
        if (cache.load(l6file))
        {
            buildFromL6(batch, records, cache, skipStatue);
            source = l6file;
        }
        else printValdradaDataHint(l6file);
    }
    else printValdradaDataHint(landmarksFile + " (no L6 'file' field)");

    if (source == "procedural builders" || batch.indices->empty())
    {
        if (source != "procedural builders")
            source += " (empty, procedural fallback)";
        for (size_t i = 0; i < records.size(); ++i)
        {
            const Record& r = records[i];
            if (r.kind == "bridge" || (skipStatue && r.key == "statueOfLiberty")) continue;
            buildProcedural(batch, r);
        }
    }
    if (skipStatue && statueRecord)
        addLibertyPedestal(batch, (float)statueRecord->cx,
                           (float)(-statueRecord->cz), (float)statueRecord->originY,
                           (float)statueRecord->top);

    osg::Geometry* geom = batch.finish();
    osg::Group* group = new osg::Group;
    group->setName("valdrada_landmarks");
    if (geom)
    {
        osg::Geode* geode = new osg::Geode;
        geode->setName("valdrada_landmarks");
        geode->addDrawable(geom);
        osgVerse::Pipeline::setPipelineMask(*geode,
            DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK,
            osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
        group->addChild(geode);
    }
    if (statue.valid()) group->addChild(statue.get());
    if (group->getNumChildren() == 0) return NULL;
    OSG_NOTICE << "[Valdrada] landmarks built: " << records.size() << " records, source="
               << source << ", triangles="
               << (geom ? geom->getPrimitiveSet(0)->getNumIndices() / 3 : 0)
               << ", libertyLod=" << (statue.valid() ? "on" : "off") << std::endl;
    return group;
}
