#include "valdrada_elevated.h"
#include "valdrada_data.h"
#include <osg/Array>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/LOD>
#include <osg/Notify>
#include <osg/PrimitiveSet>
#include <pipeline/Pipeline.h>
#include <picojson.h>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>

namespace
{
    const osg::Vec3 UP(0.0f, 0.0f, 1.0f);

    static float srgbChannel(float c)
    { return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f); }
    static osg::Vec4 srgb(float r, float g, float b)
    { return osg::Vec4(srgbChannel(r), srgbChannel(g), srgbChannel(b), 1.0f); }

    static const osg::Vec4 C_STEEL = srgb(0.204f, 0.220f, 0.231f);  // 0x34383b
    static const osg::Vec4 C_BED = srgb(0.227f, 0.216f, 0.200f);    // 0x3a3733
    static const osg::Vec4 C_RAIL = srgb(0.420f, 0.435f, 0.447f);   // 0x6b6f72
    static const osg::Vec4 C_THIRD = srgb(0.55f, 0.42f, 0.22f);
    static const osg::Vec4 C_PLATFORM = srgb(0.46f, 0.45f, 0.42f);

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

        void boxRot(const osg::Vec3& center, float lx, float ly, float lz,
                    float rot, const osg::Vec4& color)
        {
            float c = cosf(rot), s = sinf(rot);
            osg::Vec3 u(c, s, 0.0f), v(-s, c, 0.0f);
            u *= lx * 0.5f; v *= ly * 0.5f;
            osg::Vec3 h(0.0f, 0.0f, lz * 0.5f);
            osg::Vec3 a = center - u - v - h, b = center + u - v - h;
            osg::Vec3 d = center + u + v - h, e = center - u + v - h;
            osg::Vec3 A = a + h * 2.0f, B = b + h * 2.0f;
            osg::Vec3 D = d + h * 2.0f, E = e + h * 2.0f;
            quad(a, b, B, A, color); quad(b, d, D, B, color);
            quad(d, e, E, D, color); quad(e, a, A, E, color);
            quad(A, B, D, E, color); quad(e, d, b, a, color);
        }

        void boxAlong(const osg::Vec3& p0, const osg::Vec3& p1, float width,
                      float height, const osg::Vec4& color)
        {
            osg::Vec3 dir = p1 - p0;
            if (dir.length2() < 1e-8f) return;
            dir.normalize();
            osg::Vec3 side = UP ^ dir;
            if (side.length2() < 1e-8f) side.set(1.0f, 0.0f, 0.0f);
            side.normalize();
            side *= width * 0.5f;
            osg::Vec3 h(0.0f, 0.0f, height * 0.5f);
            osg::Vec3 a = p0 - side - h, b = p0 + side - h;
            osg::Vec3 d = p1 + side - h, e = p1 - side - h;
            osg::Vec3 A = a + h * 2.0f, B = b + h * 2.0f;
            osg::Vec3 D = d + h * 2.0f, E = e + h * 2.0f;
            quad(a, b, B, A, color); quad(b, d, D, B, color);
            quad(d, e, E, D, color); quad(e, a, A, E, color);
            quad(A, B, D, E, color); quad(e, d, b, a, color);
        }

        void beam(const osg::Vec3& p0, const osg::Vec3& p1, float radius,
                  const osg::Vec4& color, int sides = 6)
        {
            osg::Vec3 d = p1 - p0;
            if (d.length2() < 1e-8f) return;
            d.normalize();
            osg::Vec3 ref = fabsf(d.z()) > 0.94f ? osg::Vec3(0.0f, 1.0f, 0.0f) : UP;
            osg::Vec3 u = d ^ ref; u.normalize();
            osg::Vec3 v = d ^ u; v.normalize();
            for (int i = 0; i < sides; ++i)
            {
                float a0 = 6.2831853f * (float)i / sides;
                float a1 = 6.2831853f * (float)(i + 1) / sides;
                osg::Vec3 r0 = u * (cosf(a0) * radius) + v * (sinf(a0) * radius);
                osg::Vec3 r1 = u * (cosf(a1) * radius) + v * (sinf(a1) * radius);
                quad(p0 + r0, p0 + r1, p1 + r1, p1 + r0, color);
            }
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

    struct Track
    {
        std::string name, svc;
        std::vector<osg::Vec3> pts;
    };
    struct Bent
    {
        double x, z, rot, a, b, y0, y1;
        Bent() : x(0.0), z(0.0), rot(0.0), a(3.2), b(3.2), y0(3.4), y1(9.77) {}
    };

    static void buildTracks(Batch& batch, const std::vector<Track>& tracks, bool detailed = true)
    {
        for (size_t ti = 0; ti < tracks.size(); ++ti)
        {
            const Track& tr = tracks[ti];
            bool isIrt = tr.name.find("IRT Broadway") != std::string::npos;
            for (size_t i = 0; i + 1 < tr.pts.size(); ++i)
            {
                osg::Vec3 p0 = tr.pts[i], p1 = tr.pts[i + 1];
                osg::Vec3 tangent = p1 - p0; tangent.z() = 0.0f;
                float len = tangent.length();
                if (len < 0.3f) continue;
                tangent /= len;
                osg::Vec3 side = UP ^ tangent; side.normalize();
                float rot = atan2f(tangent.y(), tangent.x());
                osg::Vec3 center = (p0 + p1) * 0.5f;
                float ext = len + 0.08f;
                float cy = center.z();

                batch.boxRot(center + osg::Vec3(0.0f, 0.0f, -0.33f),
                             ext, 2.7f, 0.42f, rot, C_BED);
                if (detailed) for (int sign = -1; sign <= 1; sign += 2)
                {
                    osg::Vec3 off = side * (1.25f * sign);
                    batch.boxRot(center + off + osg::Vec3(0.0f, 0.0f, -0.99f),
                                 ext, 0.28f, 0.90f, rot, C_STEEL);
                    off = side * (0.72f * sign);
                    batch.boxRot(center + off + osg::Vec3(0.0f, 0.0f, -0.07f),
                                 ext, 0.07f, 0.14f, rot, C_RAIL);
                }
                // The NYC elevated uses a third rail, not an overhead catenary.
                if (detailed && !isIrt && tr.svc.empty())
                    batch.boxRot(center + side * 1.55f + osg::Vec3(0.0f, 0.0f, -0.24f),
                                 ext, 0.08f, 0.10f, rot, C_THIRD);
            }
        }
    }

    static void buildBents(Batch& batch, const std::vector<Bent>& bents, bool detailed = true)
    {
        for (size_t i = 0; i < bents.size(); ++i)
        {
            if (!detailed && (i % 4) != 0) continue;
            const Bent& b = bents[i];
            float h = (float)(b.y1 - b.y0);
            if (h < 3.0f) continue;
            float c = (float)cos(b.rot), s = (float)sin(b.rot);
            osg::Vec3 normal(c, s, 0.0f);
            osg::Vec3 center((float)b.x, (float)(-b.z), 0.0f);
            for (int k = 0; k < 2; ++k)
            {
                double dist = k == 0 ? -b.a : b.b;
                osg::Vec3 col = center + normal * (float)dist;
                batch.boxRot(osg::Vec3(col.x(), col.y(), (float)(b.y0 + h * 0.5f)),
                             0.55f, 0.55f, h, 0.0f, C_STEEL);
                batch.boxRot(osg::Vec3(col.x(), col.y(), (float)(b.y1 - 0.175f)),
                             0.95f, 0.95f, 0.35f, 0.0f, C_STEEL);
                batch.boxRot(osg::Vec3(col.x(), col.y(), (float)(b.y0 + 0.15f)),
                             0.95f, 0.95f, 0.30f, 0.0f, C_STEEL);
            }
            osg::Vec3 mid = center + normal * (float)((b.b - b.a) * 0.5);
            osg::Vec3 left = mid - normal * (float)((b.a + b.b + 1.4) * 0.5);
            osg::Vec3 right = mid + normal * (float)((b.a + b.b + 1.4) * 0.5);
            left.z() = right.z() = (float)(b.y1 + 0.475f);
            batch.boxAlong(left, right, 0.95f, 0.42f, C_STEEL);
        }
    }

    static void buildMVVArch(Batch& batch)
    {
        // AR33 Manhattan Valley Viaduct, 125th St (client/src/city/vk/mvv.js:12-29).
        const osg::Vec3 C(1088.46f, 3623.33f, 0.0f);
        osg::Vec3 axis(0.48469f, 0.87468f, 0.0f); axis.normalize();
        osg::Vec3 side = UP ^ axis; side.normalize();
        const float rail = 19.52f, span = 51.36f, rise = 17.0f;
        const int panels = 14;
        const float offsets[3] = { -7.47f, 0.0f, 7.47f };
        for (int r = 0; r < 3; ++r)
        {
            osg::Vec3 prev; bool hasPrev = false;
            for (int k = 0; k <= panels; ++k)
            {
                float u = -span * 0.5f + span * (float)k / panels;
                float t = (float)k / panels;
                osg::Vec3 p = C + axis * u + side * offsets[r];
                p.z() = rail + rise * 4.0f * t * (1.0f - t);
                if (hasPrev) batch.beam(prev, p, 0.34f, C_STEEL, 6);
                prev = p; hasPrev = true;
                if (k > 0 && k < panels && k % 2 == 0)
                    batch.beam(p, osg::Vec3(p.x(), p.y(), rail + 0.8f), 0.07f, C_RAIL, 5);
            }
        }
        for (int k = 1; k < panels; k += 2)
        {
            float u = -span * 0.5f + span * (float)k / panels;
            float t = (float)k / panels;
            float z = rail + rise * 4.0f * t * (1.0f - t);
            osg::Vec3 l = C + axis * u + side * offsets[0]; l.z() = z;
            osg::Vec3 r = C + axis * u + side * offsets[2]; r.z() = z;
            batch.beam(l, r, 0.18f, C_STEEL, 5);
        }
        // The 125th St platform edge and its column rhythm (mvvStation.js:16-23,99+).
        for (int sign = -1; sign <= 1; sign += 2)
        {
            osg::Vec3 a = C + axis * (-98.8f) + side * (6.5f * sign);
            osg::Vec3 b = C + axis * 58.0f + side * (6.5f * sign);
            a.z() = b.z() = rail + 1.11f;
            batch.boxAlong(a, b, 2.6f, 0.18f, C_PLATFORM);
            for (float u = -96.0f; u < 56.0f; u += 4.2f)
            {
                osg::Vec3 p = C + axis * u + side * (6.5f * sign);
                batch.boxRot(osg::Vec3(p.x(), p.y(), rail + 0.55f),
                             0.22f, 0.22f, 1.1f, 0.0f, C_STEEL);
            }
        }
    }
}

namespace
{
    typedef std::pair<int, int> ChunkCell;
    struct Chunk
    {
        std::vector<Track> tracks;
        std::vector<Bent> bents;
    };

    static ChunkCell cellFor(const osg::Vec3& p)
    {
        const float size = 256.0f;
        return ChunkCell((int)floorf(p.x() / size), (int)floorf(p.y() / size));
    }

    static osg::Geode* makeElevatedGeode(osg::Geometry* geom, const std::string& name)
    {
        osg::Geode* geode = new osg::Geode;
        geode->setName(name);
        geode->addDrawable(geom);
        osgVerse::Pipeline::setPipelineMask(*geode,
            DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK,
            osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
        return geode;
    }

    static size_t triangleCount(osg::Geometry* geom)
    {
        if (!geom || geom->getNumPrimitiveSets() == 0) return 0;
        const osg::PrimitiveSet* ps = geom->getPrimitiveSet(0);
        return ps->getNumIndices() / 3;
    }
}

osg::Group* createValdradaElevated(const std::string& elevatedFile, bool withArch,
                                   bool chunkedLod)
{
    std::ifstream in(elevatedFile.c_str(), std::ios::in | std::ios::binary);
    if (!in.good())
    {
        printValdradaDataHint(elevatedFile);
        return NULL;
    }
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    picojson::value root;
    std::string err = picojson::parse(root, content);
    if (!err.empty() || !root.is<picojson::object>())
    {
        printValdradaDataHint(elevatedFile + " (invalid JSON: " + err + ")");
        return NULL;
    }

    std::vector<Track> tracks;
    const picojson::value& tv = root.get("tracks");
    if (tv.is<picojson::array>())
    {
        const picojson::array& arr = tv.get<picojson::array>();
        for (size_t i = 0; i < arr.size(); ++i)
        {
            if (!arr[i].is<picojson::object>() || !arr[i].contains("pts")) continue;
            const picojson::value& pv = arr[i].get("pts");
            if (!pv.is<picojson::array>()) continue;
            Track tr;
            tr.name = text(arr[i], "name");
            tr.svc = text(arr[i], "svc");
            const picojson::array& pts = pv.get<picojson::array>();
            for (size_t k = 0; k < pts.size(); ++k)
            {
                double x = 0.0, y = 0.0, z = 0.0;
                if (point3(pts[k], x, y, z)) tr.pts.push_back(toOsg(x, y, z));
            }
            if (tr.pts.size() >= 2) tracks.push_back(tr);
        }
    }

    std::vector<Bent> bents;
    const picojson::value& bv = root.get("bents");
    if (bv.is<picojson::array>())
    {
        const picojson::array& arr = bv.get<picojson::array>();
        for (size_t i = 0; i < arr.size(); ++i)
        {
            if (!arr[i].is<picojson::object>()) continue;
            Bent b;
            b.x = num(arr[i], "x"); b.z = num(arr[i], "z");
            b.rot = num(arr[i], "rot");
            b.a = num(arr[i], "a", 3.2); b.b = num(arr[i], "b", 3.2);
            b.y0 = num(arr[i], "y0", 3.4); b.y1 = num(arr[i], "y1", 9.77);
            bents.push_back(b);
        }
    }

    osg::Group* group = new osg::Group;
    group->setName("valdrada_elevated");
    size_t chunkCount = 0, detailTris = 0, coarseTris = 0;
    const float detailRange = 640.0f;

    if (!chunkedLod)
    {
        Batch batch;
        buildTracks(batch, tracks, true);
        buildBents(batch, bents, true);
        if (withArch) buildMVVArch(batch);
        osg::Geometry* geom = batch.finish();
        if (geom)
        {
            detailTris = triangleCount(geom);
            group->addChild(makeElevatedGeode(geom, "valdrada_elevated_railway"));
        }
    }
    else
    {
        // One LOD per 256m cell: switching must follow the local railway, not
        // the city centre, or a distant chunk would stay detailed forever.
        std::map<ChunkCell, Chunk> chunks;
        for (size_t ti = 0; ti < tracks.size(); ++ti)
        {
            const Track& tr = tracks[ti];
            for (size_t i = 0; i + 1 < tr.pts.size(); ++i)
            {
                osg::Vec3 mid = (tr.pts[i] + tr.pts[i + 1]) * 0.5f;
                Track piece;
                piece.name = tr.name; piece.svc = tr.svc;
                piece.pts.push_back(tr.pts[i]); piece.pts.push_back(tr.pts[i + 1]);
                chunks[cellFor(mid)].tracks.push_back(piece);
            }
        }
        for (size_t i = 0; i < bents.size(); ++i)
            chunks[cellFor(osg::Vec3((float)bents[i].x, (float)(-bents[i].z), 0.0f))]
                .bents.push_back(bents[i]);

        for (std::map<ChunkCell, Chunk>::iterator itr = chunks.begin(); itr != chunks.end(); ++itr)
        {
            Batch detailed, coarse;
            buildTracks(detailed, itr->second.tracks, true);
            buildBents(detailed, itr->second.bents, true);
            buildTracks(coarse, itr->second.tracks, false);
            buildBents(coarse, itr->second.bents, false);
            osg::Geometry* dg = detailed.finish();
            osg::Geometry* cg = coarse.finish();
            if (!dg && !cg) continue;

            osg::LOD* lod = new osg::LOD;
            lod->setName("valdrada_elevated_chunk");
            lod->setCenterMode(osg::LOD::USER_DEFINED_CENTER);
            lod->setRangeMode(osg::LOD::DISTANCE_FROM_EYE_POINT);
            osg::BoundingSphere bs = dg ? dg->getBound() : cg->getBound();
            lod->setCenter(bs.center());
            lod->setRadius(bs.radius());
            const float far = std::numeric_limits<float>::max();
            if (dg)
            {
                detailTris += triangleCount(dg);
                lod->addChild(makeElevatedGeode(dg, "valdrada_elevated_railway"),
                              0.0f, cg ? detailRange : far);
            }
            if (cg)
            {
                coarseTris += triangleCount(cg);
                lod->addChild(makeElevatedGeode(cg, "valdrada_elevated_railway_coarse"),
                              dg ? detailRange : 0.0f, far);
            }
            group->addChild(lod); chunkCount++;
        }
        if (withArch)
        {
            Batch arch;
            buildMVVArch(arch);
            osg::Geometry* ag = arch.finish();
            if (ag)
            {
                detailTris += triangleCount(ag);
                group->addChild(makeElevatedGeode(ag, "valdrada_elevated_arch"));
            }
        }
    }

    if (group->getNumChildren() == 0) return NULL;
    OSG_NOTICE << "[Valdrada] elevated built: " << tracks.size() << " tracks, "
               << bents.size() << " bents, arch=" << (withArch ? 1 : 0)
               << ", lod=" << (chunkedLod ? 1 : 0) << ", chunks=" << chunkCount
               << ", detailTris=" << detailTris << ", coarseTris=" << coarseTris << std::endl;
    return group;
}
