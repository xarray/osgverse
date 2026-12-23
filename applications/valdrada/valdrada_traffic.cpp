#include "valdrada_traffic.h"
#include "valdrada_gltf.h"
#include "valdrada_roadnav.h"
#include "valdrada_glow.h"
#include "ctl1/Ctl1RoadGraph.h"
#include <pipeline/Pipeline.h>
#include <osg/Array>
#include <osg/ComputeBoundsVisitor>
#include <osg/Geometry>
#include <osg/Matrix>
#include <osg/Notify>
#include <osg/PrimitiveSet>
#include <osg/StateSet>
#include <osg/UserDataContainer>
#include <osgDB/FileUtils>
#include <osgDB/ReadFile>
#include <picojson.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace
{
    struct GlbHub
    {
        int id;
        osg::Vec3 p;
        float r;
        GlbHub() : id(0), r(0.0f) {}
    };
    struct GlbMeta
    {
        bool valid;
        float wheelbase;
        std::vector<GlbHub> hubs;
        std::vector<osg::Vec3> frontLights, rearLights;
        GlbMeta() : valid(false), wheelbase(2.8f) {}
    };

    static double jsonNum(const picojson::value& v, const char* key, double def = 0.0)
    {
        if (!v.is<picojson::object>() || !v.contains(key)) return def;
        const picojson::value& x = v.get(key);
        return x.is<double>() ? x.get<double>() : def;
    }

    // Reads the glTF JSON chunk and extracts node extras (hubs, lights, wheelbase).
    static GlbMeta readGlbMeta(const std::string& path)
    {
        GlbMeta meta;
        std::ifstream in(path.c_str(), std::ios::binary);
        if (!in) return meta;
        char header[12];
        if (!in.read(header, 12)) return meta;
        unsigned int magic = 0;
        std::memcpy(&magic, header, 4);
        if (magic != 0x46546C67u) return meta;   // 'glTF'
        unsigned int chunkLen = 0, chunkType = 0;
        if (!in.read((char*)&chunkLen, 4) || !in.read((char*)&chunkType, 4)) return meta;
        if (chunkType != 0x4E4F534Au || chunkLen == 0 || chunkLen > 64 * 1024 * 1024) return meta;
        std::string json(chunkLen, '\0');
        if (!in.read(&json[0], (std::streamsize)chunkLen)) return meta;
        picojson::value root;
        std::string err;
        picojson::parse(root, json.begin(), json.end(), &err);
        if (!err.empty() || !root.is<picojson::object>()) return meta;
        if (!root.contains("nodes") || !root.get("nodes").is<picojson::array>()) return meta;
        const picojson::array& nodes = root.get("nodes").get<picojson::array>();
        for (size_t ni = 0; ni < nodes.size(); ++ni)
        {
            const picojson::value& node = nodes[ni];
            if (!node.is<picojson::object>() || !node.contains("extras")) continue;
            const picojson::value& extras = node.get("extras");
            if (!extras.is<picojson::object>()) continue;
            if (!extras.contains("hubs") || !extras.get("hubs").is<picojson::array>()) continue;
            meta.valid = true;
            meta.wheelbase = (float)jsonNum(extras, "wheelbase", 2.8);
            const picojson::array& hubs = extras.get("hubs").get<picojson::array>();
            for (size_t hi = 0; hi < hubs.size(); ++hi)
            {
                const picojson::value& hv = hubs[hi];
                if (!hv.is<picojson::object>() || !hv.contains("p")) continue;
                if (!hv.get("p").is<picojson::array>()) continue;
                const picojson::array& p = hv.get("p").get<picojson::array>();
                if (p.size() < 3 || !p[0].is<double>() || !p[1].is<double>() || !p[2].is<double>()) continue;
                GlbHub hub;
                hub.id = (int)jsonNum(hv, "id", 0);
                double x = p[0].get<double>(), y = p[1].get<double>(), z = p[2].get<double>();
                // glTF (x left, y up, z forward) -> prototype (x right, y forward, z up)
                hub.p.set((float)(-x), (float)z, (float)y);
                hub.r = (float)jsonNum(hv, "r", 0.34);
                meta.hubs.push_back(hub);
            }
            if (extras.contains("lights") && extras.get("lights").is<picojson::array>())
            {
                const picojson::array& lights = extras.get("lights").get<picojson::array>();
                for (size_t li = 0; li < lights.size(); ++li)
                {
                    const picojson::value& lv = lights[li];
                    if (!lv.is<picojson::object>() || !lv.contains("p")) continue;
                    if (!lv.get("p").is<picojson::array>()) continue;
                    const picojson::array& p = lv.get("p").get<picojson::array>();
                    if (p.size() < 3 || !p[0].is<double>() || !p[1].is<double>() || !p[2].is<double>()) continue;
                    std::string name;
                    if (lv.contains("name") && lv.get("name").is<std::string>())
                        name = lv.get("name").get<std::string>();
                    osg::Vec3 q((float)(-p[0].get<double>()), (float)p[2].get<double>(),
                                (float)p[1].get<double>());
                    if (name.find("front") != std::string::npos && name.find("position") != std::string::npos)
                        meta.frontLights.push_back(q);
                    else if (name.find("back-position") != std::string::npos ||
                             name.find("back-brake") != std::string::npos)
                        meta.rearLights.push_back(q);
                }
            }
            break;
        }
        return meta;
    }

    static osg::FloatArray* getScalarTags(osg::Geometry* geom, const char* name)
    {
        if (!geom) return NULL;
        osg::UserDataContainer* udc = geom->getUserDataContainer();
        if (!udc) return NULL;
        for (unsigned int i = 0; i < udc->getNumUserObjects(); ++i)
        {
            osg::Object* obj = udc->getUserObject(i);
            if (obj && obj->getName() == name)
                return dynamic_cast<osg::FloatArray*>(obj);
        }
        return NULL;
    }

    static void appendTriangleIndices(osg::PrimitiveSet* ps, std::vector<unsigned int>& tris)
    {
        if (!ps) return;
        GLenum mode = ps->getMode();
        if (mode == GL_TRIANGLES)
        {
            if (osg::DrawElementsUInt* de = dynamic_cast<osg::DrawElementsUInt*>(ps))
            { for (size_t i = 0; i + 2 < de->size(); i += 3)
                { tris.push_back((*de)[i]); tris.push_back((*de)[i + 1]); tris.push_back((*de)[i + 2]); } }
            else if (osg::DrawElementsUShort* de = dynamic_cast<osg::DrawElementsUShort*>(ps))
            { for (size_t i = 0; i + 2 < de->size(); i += 3)
                { tris.push_back((*de)[i]); tris.push_back((*de)[i + 1]); tris.push_back((*de)[i + 2]); } }
            else if (osg::DrawElementsUByte* de = dynamic_cast<osg::DrawElementsUByte*>(ps))
            { for (size_t i = 0; i + 2 < de->size(); i += 3)
                { tris.push_back((*de)[i]); tris.push_back((*de)[i + 1]); tris.push_back((*de)[i + 2]); } }
            else if (osg::DrawArrays* da = dynamic_cast<osg::DrawArrays*>(ps))
            { for (GLsizei i = 0; i + 2 < da->getCount(); i += 3)
                { tris.push_back((unsigned int)(da->getFirst() + i));
                  tris.push_back((unsigned int)(da->getFirst() + i + 1));
                  tris.push_back((unsigned int)(da->getFirst() + i + 2)); } }
        }
        else if (mode == GL_TRIANGLE_FAN || mode == GL_TRIANGLE_STRIP)
        {
            std::vector<unsigned int> seq;
            if (osg::DrawElementsUInt* de = dynamic_cast<osg::DrawElementsUInt*>(ps))
                seq.assign(de->begin(), de->end());
            else if (osg::DrawElementsUShort* de = dynamic_cast<osg::DrawElementsUShort*>(ps))
                seq.assign(de->begin(), de->end());
            else if (osg::DrawElementsUByte* de = dynamic_cast<osg::DrawElementsUByte*>(ps))
                seq.assign(de->begin(), de->end());
            if (seq.size() < 3) return;
            for (size_t i = 1; i + 1 < seq.size(); ++i)
            {
                if (mode == GL_TRIANGLE_FAN)
                { tris.push_back(seq[0]); tris.push_back(seq[i]); tris.push_back(seq[i + 1]); }
                else if (i % 2) { tris.push_back(seq[i]); tris.push_back(seq[i - 1]); tris.push_back(seq[i + 1]); }
                else { tris.push_back(seq[i - 1]); tris.push_back(seq[i]); tris.push_back(seq[i + 1]); }
            }
        }
    }

    static osg::Vec3 rotateVec(const osg::Vec3& v, const osg::Matrix& M)
    {
        return osg::Vec3(v.x() * M(0, 0) + v.y() * M(1, 0) + v.z() * M(2, 0),
                          v.x() * M(0, 1) + v.y() * M(1, 1) + v.z() * M(2, 1),
                          v.x() * M(0, 2) + v.y() * M(1, 2) + v.z() * M(2, 2));
    }

    static osg::Geometry* buildSubGeometry(osg::Geometry* src, const osg::Matrix& M,
                                           const std::vector<unsigned int>& srcTris)
    {
        osg::Vec3Array* srcV = dynamic_cast<osg::Vec3Array*>(src->getVertexArray());
        osg::Vec3Array* srcN = dynamic_cast<osg::Vec3Array*>(src->getNormalArray());
        osg::Vec4Array* srcC = dynamic_cast<osg::Vec4Array*>(src->getColorArray());
        if (!srcV) return NULL;
        size_t nv = srcV->size(), triCount = srcTris.size() / 3;
        std::vector<int> remap(nv, -1);
        int next = 0;
        for (size_t ti = 0; ti < triCount; ++ti)
            for (int k = 0; k < 3; ++k)
            {
                unsigned int vi = srcTris[ti * 3 + k];
                if (vi < nv && remap[vi] < 0) remap[vi] = next++;
            }
        if (next == 0) return NULL;
        osg::ref_ptr<osg::Vec3Array> dstV = new osg::Vec3Array(next);
        osg::ref_ptr<osg::Vec3Array> dstN = srcN ? new osg::Vec3Array(next) : NULL;
        osg::ref_ptr<osg::Vec4Array> dstC = srcC ? new osg::Vec4Array(next) : NULL;
        std::vector<osg::ref_ptr<osg::Vec2Array> > dstUV;
        std::vector<int> uvUnit;
        for (unsigned int k = 0; k < 8; ++k)
        {
            osg::Vec2Array* uv = dynamic_cast<osg::Vec2Array*>(src->getTexCoordArray(k));
            if (!uv) continue;
            dstUV.push_back(new osg::Vec2Array(next));
            uvUnit.push_back((int)k);
        }
        for (size_t vi = 0; vi < nv; ++vi)
        {
            int ni = remap[vi];
            if (ni < 0) continue;
            (*dstV)[ni] = (*srcV)[vi] * M;
            if (dstN.valid() && srcN && vi < srcN->size())
            { osg::Vec3 n = rotateVec((*srcN)[vi], M); if (n.length2() > 1e-12f) n.normalize(); (*dstN)[ni] = n; }
            if (dstC.valid() && srcC && vi < srcC->size()) (*dstC)[ni] = (*srcC)[vi];
            for (size_t u = 0; u < dstUV.size(); ++u)
            {
                osg::Vec2Array* suv = dynamic_cast<osg::Vec2Array*>(src->getTexCoordArray(uvUnit[u]));
                if (suv && vi < suv->size()) (*dstUV[u])[ni] = (*suv)[vi];
            }
        }
        osg::ref_ptr<osg::Geometry> out = new osg::Geometry;
        out->setVertexArray(dstV.get());
        if (dstN.valid()) out->setNormalArray(dstN.get(), osg::Array::BIND_PER_VERTEX);
        if (dstC.valid()) out->setColorArray(dstC.get(), osg::Array::BIND_PER_VERTEX);
        for (size_t u = 0; u < dstUV.size(); ++u)
            out->setTexCoordArray((unsigned int)uvUnit[u], dstUV[u].get(), osg::Array::BIND_PER_VERTEX);
        osg::ref_ptr<osg::DrawElementsUInt> de = new osg::DrawElementsUInt(GL_TRIANGLES);
        de->reserve(triCount * 3);
        for (size_t ti = 0; ti < triCount; ++ti)
            for (int k = 0; k < 3; ++k)
            {
                unsigned int vi = srcTris[ti * 3 + k];
                if (vi < nv && remap[vi] >= 0) de->push_back((unsigned int)remap[vi]);
            }
        out->addPrimitiveSet(de.get());
        out->setStateSet(src->getStateSet());
        out->setDataVariance(osg::Object::STATIC);
        return out.release();
    }

    static void bakeAndSplit(osg::Geometry* src, const osg::Matrix& M,
                             std::vector<osg::ref_ptr<osg::Geometry> >& bodyOut,
                             std::vector<osg::ref_ptr<osg::Geometry> > wheelOut[4],
                             int& triTotal)
    {
        if (!src) return;
        osg::Vec3Array* srcV = dynamic_cast<osg::Vec3Array*>(src->getVertexArray());
        if (!srcV || srcV->empty()) return;
        osg::FloatArray* wheelIds = getScalarTags(src, "WheelIds");
        std::vector<unsigned int> tris;
        for (unsigned int i = 0; i < src->getNumPrimitiveSets(); ++i)
            appendTriangleIndices(src->getPrimitiveSet(i), tris);
        if (tris.empty()) return;
        size_t triCount = tris.size() / 3;
        std::vector<unsigned int> triGroup(triCount, 0);
        for (size_t ti = 0; ti < triCount; ++ti)
        {
            int g = 0;
            if (wheelIds)
            {
                float w0 = 0, w1 = 0, w2 = 0;
                unsigned int i0 = tris[ti * 3], i1 = tris[ti * 3 + 1], i2 = tris[ti * 3 + 2];
                if (i0 < wheelIds->size()) w0 = (*wheelIds)[i0];
                if (i1 < wheelIds->size()) w1 = (*wheelIds)[i1];
                if (i2 < wheelIds->size()) w2 = (*wheelIds)[i2];
                if (w0 > 0.5f && w1 > 0.5f && w2 > 0.5f &&
                    fabsf(w0 - w1) < 0.25f && fabsf(w0 - w2) < 0.25f)
                    g = (int)(w0 + 0.5f);
                else if (w0 > 0.5f && w1 > 0.5f) g = (int)(w0 + 0.5f);
                else if (w0 > 0.5f && w2 > 0.5f) g = (int)(w0 + 0.5f);
                else if (w1 > 0.5f && w2 > 0.5f) g = (int)(w1 + 0.5f);
            }
            if (g < 1 || g > 4) g = 0;
            triGroup[ti] = (unsigned int)g;
        }
        for (int g = 0; g < 5; ++g)
        {
            std::vector<unsigned int> subTris;
            for (size_t ti = 0; ti < triCount; ++ti)
            {
                if ((int)triGroup[ti] != g) continue;
                subTris.push_back(tris[ti * 3]); subTris.push_back(tris[ti * 3 + 1]); subTris.push_back(tris[ti * 3 + 2]);
            }
            if (subTris.empty()) continue;
            osg::Geometry* out = buildSubGeometry(src, M, subTris);
            if (!out) continue;
            triTotal += (int)(subTris.size() / 3);
            if (g == 0) bodyOut.push_back(out);
            else wheelOut[g - 1].push_back(out);
        }
    }

    struct LoadedGeom { osg::ref_ptr<osg::Geometry> geom; osg::Matrix world; };

    static int detectLodIndex(const std::string& name, int current)
    {
        for (int l = 0; l < 3; ++l)
        {
            char buf[8];
            sprintf(buf, "LOD%d", l);
            if (name.find(buf) != std::string::npos) return l;
        }
        return current;
    }

    static void collectGeoms(osg::Node* node, const osg::Matrix& parentWorld,
                             int curLod, std::vector<LoadedGeom> out[3])
    {
        if (!node) return;
        osg::Matrix local;
        if (osg::MatrixTransform* mt = dynamic_cast<osg::MatrixTransform*>(node))
            local = mt->getMatrix();
        osg::Matrix world = local * parentWorld;   // OSG row-vector order: local then parent
        int lod = detectLodIndex(node->getName(), curLod);
        if (osg::Geode* geode = node->asGeode())
        {
            for (unsigned int i = 0; i < geode->getNumDrawables(); ++i)
            {
                osg::Geometry* geom = geode->getDrawable(i)->asGeometry();
                if (!geom) continue;
                LoadedGeom lg; lg.geom = geom; lg.world = world;
                out[lod].push_back(lg);
            }
        }
        osg::Group* group = node->asGroup();
        if (group)
        {
            for (unsigned int i = 0; i < group->getNumChildren(); ++i)
                collectGeoms(group->getChild(i), world, lod, out);
        }
    }

    static osg::BoundingBox geomBounds(osg::Geode* geode)
    {
        osg::BoundingBox bb;
        if (!geode) return bb;
        for (unsigned int i = 0; i < geode->getNumDrawables(); ++i)
        {
            osg::Geometry* g = geode->getDrawable(i)->asGeometry();
            osg::Vec3Array* va = g ? dynamic_cast<osg::Vec3Array*>(g->getVertexArray()) : NULL;
            if (!va) continue;
            for (size_t k = 0; k < va->size(); ++k)
                bb.expandBy((*va)[k]);
        }
        return bb;
    }

    // ------------------------------------------------------------------ fleet
    struct FleetData
    {
        bool loaded;
        std::vector<ValdradaVehiclePrototype> protos;
        std::vector<int> movingWeights, parkedWeights;
        int movingTotal, parkedTotal;
        FleetData() : loaded(false), movingTotal(0), parkedTotal(0) {}
    };

    static FleetData& fleet()
    {
        // Intentionally leaked: static destruction after OSG teardown corrupts the heap.
        static FleetData* s_fleet = new FleetData;
        return *s_fleet;
    }

    static int weightForKind(const std::string& kind, bool parked)
    {
        if (kind == "taxi") return parked ? 16 : 22;
        if (kind == "taxi2") return parked ? 10 : 18;
        if (kind == "suv") return parked ? 22 : 20;
        if (kind == "van") return parked ? 14 : 13;
        if (kind == "lincoln") return parked ? 9 : 8;
        if (kind == "charger") return parked ? 8 : 6;
        if (kind == "boxtruck") return parked ? 3 : 6;
        if (kind == "mtaxd40" || kind == "mtalfs" || kind == "mtalfsal") return 5;
        if (kind == "nypd" || kind == "police") return parked ? 2 : 4;
        if (kind == "model3" || kind == "impala" || kind == "mini" || kind == "mercedes")
            return parked ? 6 : 4;
        return parked ? 4 : 5;
    }

    static bool loadPrototype(const std::string& path, ValdradaVehiclePrototype& proto)
    {
        GlbMeta meta = readGlbMeta(path);
        osg::ref_ptr<osgDB::Options> options = valdrada::createGltfOptions();
        osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(path, options.get());
        if (!node.valid()) return false;
        std::vector<LoadedGeom> collected[3];
        collectGeoms(node.get(), osg::Matrix::identity(), 0, collected);

        size_t totalCollected = collected[0].size() + collected[1].size() + collected[2].size();
        if (totalCollected == 0) return false;
        if (collected[1].empty() && !collected[0].empty()) collected[1] = collected[0];
        if (collected[2].empty()) collected[2] = collected[1].empty() ? collected[0] : collected[1];

        // glTF -> prototype frame: loaded root already maps gltf -> (x,-z,y); a further
        // Rz(180) gives (-x, z, y): +Y forward, +X right, +Z up.
        osg::Matrix axisFix = osg::Matrix::rotate(osg::PI, osg::Z_AXIS);
        for (int l = 0; l < 3; ++l)
        {
            std::vector<osg::ref_ptr<osg::Geometry> > bodyGeoms;
            std::vector<osg::ref_ptr<osg::Geometry> > wheelGeoms[4];
            int triTotal = 0;
            for (size_t i = 0; i < collected[l].size(); ++i)
            {
                osg::Matrix total = collected[l][i].world * axisFix;
                bakeAndSplit(collected[l][i].geom.get(), total, bodyGeoms, wheelGeoms, triTotal);
            }
            if (bodyGeoms.empty() && wheelGeoms[0].empty() && wheelGeoms[1].empty() &&
                wheelGeoms[2].empty() && wheelGeoms[3].empty()) continue;
            proto.triangles[l] = triTotal;
            if (!bodyGeoms.empty())
            {
                proto.lod[l].body = new osg::Geode;
                proto.lod[l].body->setName(proto.kind + "_body_lod" + (char)('0' + l));
                for (size_t i = 0; i < bodyGeoms.size(); ++i)
                    proto.lod[l].body->addDrawable(bodyGeoms[i].get());
            }
            for (int w = 0; w < 4; ++w)
            {
                if (wheelGeoms[w].empty()) continue;
                proto.lod[l].wheel[w] = new osg::Geode;
                proto.lod[l].wheel[w]->setName(proto.kind + "_wheel" + (char)('1' + w) + "_lod" + (char)('0' + l));
                for (size_t i = 0; i < wheelGeoms[w].size(); ++i)
                    proto.lod[l].wheel[w]->addDrawable(wheelGeoms[w][i].get());
                proto.hasWheelGeom[w] = true;
            }
        }

        // Bounds from the first valid LOD give length/width/height.
        osg::BoundingBox bb;
        for (int l = 0; l < 3 && !bb.valid(); ++l)
        {
            bb.expandBy(geomBounds(proto.lod[l].body.get()));
            for (int w = 0; w < 4; ++w) bb.expandBy(geomBounds(proto.lod[l].wheel[w].get()));
        }
        if (!bb.valid()) return false;
        proto.width = bb.xMax() - bb.xMin();
        proto.length = bb.yMax() - bb.yMin();
        proto.height = bb.zMax() - bb.zMin();
        proto.wheelbase = meta.wheelbase > 0.5f ? meta.wheelbase : (float)proto.length * 0.58f;

        // Hub positions: metadata when present, else each wheel part's own bbox centre.
        for (int w = 0; w < 4; ++w)
        {
            bool haveMeta = false;
            for (size_t hi = 0; hi < meta.hubs.size(); ++hi)
                if (meta.hubs[hi].id == w + 1) { proto.hubs[w] = meta.hubs[hi].p; haveMeta = true; break; }
            if (!haveMeta)
            {
                osg::BoundingBox wb;
                for (int l = 0; l < 3; ++l) wb.expandBy(geomBounds(proto.lod[l].wheel[w].get()));
                if (wb.valid())
                    proto.hubs[w].set(wb.center().x(), wb.center().y(), 0.5f * (wb.zMax() - wb.zMin()));
                else
                    proto.hubs[w].set((w % 2 ? 0.42f : -0.42f) * (float)proto.width,
                                      (w < 2 ? 0.30f : -0.30f) * (float)proto.length,
                                      (float)proto.wheelRadius);
            }
        }
        float rSum = 0.0f; int rN = 0;
        for (size_t hi = 0; hi < meta.hubs.size(); ++hi)
            if (meta.hubs[hi].r > 0.05f) { rSum += meta.hubs[hi].r; ++rN; }
        proto.wheelRadius = rN > 0 ? rSum / rN : 0.34f;
        if (proto.length < 1.0 || proto.width < 0.5 || proto.height < 0.5) return false;

        // Lamp anchors from node extras (front-position / back-position lights); if
        // the model has none, place symmetric fallbacks on the front/rear faces.
        for (size_t i = 0; i < meta.frontLights.size() && proto.frontLampCount < 4; ++i)
        {
            const osg::Vec3& q = meta.frontLights[i];
            if (fabsf(q.x()) < 0.08f) continue;   // skip centre markers
            proto.frontLamps[proto.frontLampCount++] = q;
        }
        for (size_t i = 0; i < meta.rearLights.size() && proto.rearLampCount < 4; ++i)
        {
            const osg::Vec3& q = meta.rearLights[i];
            if (fabsf(q.x()) < 0.08f) continue;
            proto.rearLamps[proto.rearLampCount++] = q;
        }
        if (proto.frontLampCount == 0)
        {
            float hx = (float)proto.width * 0.31f, hy = (float)proto.length * 0.44f;
            proto.frontLamps[0].set(-hx, hy, (float)proto.height * 0.42f);
            proto.frontLamps[1].set(hx, hy, (float)proto.height * 0.42f);
            proto.frontLampCount = 2;
        }
        if (proto.rearLampCount == 0)
        {
            float hx = (float)proto.width * 0.31f, hy = (float)proto.length * 0.44f;
            proto.rearLamps[0].set(-hx, -hy, (float)proto.height * 0.48f);
            proto.rearLamps[1].set(hx, -hy, (float)proto.height * 0.48f);
            proto.rearLampCount = 2;
        }
        return true;
    }

    static void setPipelineMaskAll(osg::Node* node, unsigned int mask)
    {
        if (!node) return;
        osgVerse::Pipeline::setPipelineMask(*node, mask,
            osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
    }

    static float sampleEdgeAt(const osgVerse::Ctl1RoadEdge& e, float d,
                              osg::Vec3& pos, osg::Vec2& dir)
    {
        if (e.pts.size() < 2) return 0.0f;
        std::vector<float> cum = e.cum;
        if (cum.size() != e.pts.size())
        {
            cum.resize(e.pts.size()); cum[0] = 0.0f;
            for (size_t i = 1; i < e.pts.size(); ++i)
                cum[i] = cum[i - 1] + (float)(e.pts[i] - e.pts[i - 1]).length();
        }
        float len = cum.back();
        d = osg::clampBetween(d, 0.0f, len);
        size_t lo = 0, hi = cum.size() - 1;
        while (hi - lo > 1)
        {
            size_t mid = (lo + hi) / 2;
            if (cum[mid] <= d) lo = mid; else hi = mid;
        }
        float seg = cum[hi] - cum[lo];
        float t = seg > 1e-5f ? (d - cum[lo]) / seg : 0.0f;
        pos = e.pts[lo] + (e.pts[hi] - e.pts[lo]) * t;
        osg::Vec3 dd = e.pts[hi] - e.pts[lo];
        float dl = (float)sqrt(dd.x() * dd.x() + dd.y() * dd.y());
        if (dl > 1e-5f) dir.set((float)dd.x() / dl, (float)dd.y() / dl);
        else dir.set(0.0f, 1.0f);
        return len;
    }
}

void preloadValdradaCarPrototypes(const std::string& modelsDir, int maxKinds)
{
    FleetData& f = fleet();
    if (f.loaded) return;
    f.loaded = true;
    if (maxKinds <= 0) maxKinds = 8;
    std::string dir = modelsDir;
    if (!dir.empty() && dir[dir.size() - 1] != '/' && dir[dir.size() - 1] != '\\') dir += "/";
    dir += "fleet24/";

    static const char* kPreferred[] = {
        "taxi.glb", "suv.glb", "van.glb", "taxi2.glb", "lincoln.glb", "charger.glb",
        "boxtruck.glb", "mtaxd40.glb", "mtalfs.glb", "nypd.glb", "police.glb",
        "schoolbus.glb", "stepvan.glb", "cargovan.glb", "model3.glb", "impala.glb",
        "mini.glb", "mercedes.glb", "ambulance.glb", "firetruck.glb", "mtaxd60.glb",
        "mtalfsa.glb", "mtalfsal.glb", "taxinv200.glb", "uspsllv.glb", "uspsngdv.glb",
        "dsny.glb", "foodtruck.glb", "icecream.glb", "minibus.glb", "auditt.glb",
        "mustang.glb", "boxtruck26.glb", "boxtruck26_vh36.glb"
    };
    std::vector<std::string> candidates;
    for (size_t i = 0; i < sizeof(kPreferred) / sizeof(kPreferred[0]); ++i)
    {
        std::string p = dir + kPreferred[i];
        if (osgDB::fileExists(p)) candidates.push_back(p);
    }
    for (int ci = 0; ci < (int)candidates.size() && (int)f.protos.size() < maxKinds; ++ci)
    {
        ValdradaVehiclePrototype proto;
        std::string file = candidates[ci];
        size_t a = file.find_last_of("/\\"), b = file.rfind('.');
        size_t nameStart = (a == std::string::npos) ? 0 : a + 1;
        proto.kind = file.substr(nameStart, (b == std::string::npos) ? std::string::npos : b - nameStart);
        if (!loadPrototype(file, proto))
        { OSG_WARN << "[Valdrada] failed to load fleet model " << file << std::endl; continue; }
        f.protos.push_back(proto);
        const ValdradaVehiclePrototype& p = f.protos.back();
        OSG_NOTICE << "[Valdrada] fleet " << p.kind << ": " << p.length << " x " << p.width
                   << " x " << p.height << " m, wb=" << p.wheelbase << " r=" << p.wheelRadius
                   << ", tris LOD0/1/2=" << p.triangles[0] << "/" << p.triangles[1] << "/" << p.triangles[2]
                   << ", wheels=" << (p.hasWheelGeom[0] ? 1 : 0) << (p.hasWheelGeom[1] ? 1 : 0)
                   << (p.hasWheelGeom[2] ? 1 : 0) << (p.hasWheelGeom[3] ? 1 : 0) << std::endl;
    }
    for (size_t i = 0; i < f.protos.size(); ++i)
    {
        int wm = weightForKind(f.protos[i].kind, false);
        int wp = weightForKind(f.protos[i].kind, true);
        f.movingWeights.push_back(wm); f.parkedWeights.push_back(wp);
        f.movingTotal += wm; f.parkedTotal += wp;
    }
    if (f.protos.empty())
        OSG_NOTICE << "[Valdrada] no fleet24 .glb found under " << dir << std::endl;
}

int valdradaFleetCount() { return (int)fleet().protos.size(); }

const ValdradaVehiclePrototype* valdradaFleetProto(int index)
{
    FleetData& f = fleet();
    if (index < 0 || index >= (int)f.protos.size()) return NULL;
    return &f.protos[index];
}

static int pickKindFrom(const std::vector<int>& weights, int total, unsigned int hash)
{
    if (total <= 0 || weights.empty()) return -1;
    int target = (int)(hash % (unsigned int)total), acc = 0;
    for (size_t i = 0; i < weights.size(); ++i)
    {
        acc += weights[i];
        if (target < acc) return (int)i;
    }
    return (int)weights.size() - 1;
}

int valdradaPickMovingKind(unsigned int hash)
{ return pickKindFrom(fleet().movingWeights, fleet().movingTotal, hash); }

int valdradaPickParkedKind(unsigned int hash)
{ return pickKindFrom(fleet().parkedWeights, fleet().parkedTotal, hash); }

ValdradaVehicleInstance createValdradaVehicleInstance(int protoIndex, bool withLights)
{
    ValdradaVehicleInstance inst;
    FleetData& f = fleet();
    if (protoIndex < 0 || protoIndex >= (int)f.protos.size()) return inst;
    const ValdradaVehiclePrototype& p = f.protos[protoIndex];
    inst.proto = protoIndex;
    inst.root = new osg::MatrixTransform;
    inst.root->setName("valdrada_vehicle");
    inst.lod = new osg::LOD;
    inst.lod->setName(p.kind + "_lod");
    inst.lod->setCenterMode(osg::LOD::USER_DEFINED_CENTER);
    inst.lod->setCenter(osg::Vec3(0.0f, 0.0f, (float)(p.height * 0.5)));
    inst.lod->setRadius((float)osg::maximum(p.length, p.width) * 0.6f);
    const float ranges[3][2] = { { 0.0f, 24.0f }, { 24.0f, 78.0f }, { 78.0f, 1.0e7f } };
    for (int l = 0; l < 3; ++l)
    {
        const ValdradaVehicleLOD& lod = p.lod[l];
        bool any = lod.body.valid();
        for (int w = 0; w < 4; ++w) if (lod.wheel[w].valid()) any = true;
        if (!any) continue;
        osg::ref_ptr<osg::Group> level = new osg::Group;
        level->setName(p.kind + "_level" + (char)('0' + l));
        if (lod.body.valid()) level->addChild(lod.body.get());
        for (int w = 0; w < 4; ++w)
        {
            if (!lod.wheel[w].valid()) continue;
            osg::ref_ptr<osg::MatrixTransform> mt = new osg::MatrixTransform;
            mt->setName(p.kind + "_wheel_mt");
            mt->addChild(lod.wheel[w].get());
            inst.wheels[l][w] = mt;
            inst.hasWheel[w] = true;
            level->addChild(mt.get());
        }
        inst.lod->addChild(level.get(), ranges[l][0], ranges[l][1]);
    }
    if (inst.lod->getNumChildren() == 0) { inst.proto = -1; return inst; }
    inst.root->addChild(inst.lod.get());
    setPipelineMaskAll(inst.root.get(), DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK);
    // Night lamps: additive forward glow quads attached to the car root so they
    // follow the vehicle; the shared glow uniform is 0 during the day.
    if (withLights && valdradaGlowReady())
    {
        std::vector<osg::Vec3> lp; std::vector<osg::Vec4> lc;
        for (int i = 0; i < p.frontLampCount; ++i)
        { lp.push_back(p.frontLamps[i]); lc.push_back(osg::Vec4(3.2f, 2.8f, 2.1f, 1.0f)); }
        for (int i = 0; i < p.rearLampCount; ++i)
        { lp.push_back(p.rearLamps[i]); lc.push_back(osg::Vec4(2.6f, 0.18f, 0.10f, 1.0f)); }
        osg::Geometry* glow = makeValdradaGlowGeometry(lp, lc, 0.34f, 2);
        if (glow)
        {
            osg::ref_ptr<osg::Geode> gg = new osg::Geode;
            gg->setName(p.kind + "_glow");
            gg->addDrawable(glow);
            gg->setStateSet(getValdradaGlowStateSet());
            osgVerse::Pipeline::setPipelineMask(*gg, FORWARD_SCENE_MASK,
                osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
            inst.root->addChild(gg.get());
        }
    }
    updateValdradaVehicleWheels(inst, 0.0, 0.0);
    return inst;
}

void setValdradaVehiclePose(ValdradaVehicleInstance& inst, const osg::Matrix& world)
{
    if (inst.root.valid()) inst.root->setMatrix(world);
}

void updateValdradaVehicleWheels(ValdradaVehicleInstance& inst, double spin, double steer)
{
    FleetData& f = fleet();
    if (inst.proto < 0 || inst.proto >= (int)f.protos.size()) return;
    const ValdradaVehiclePrototype& p = f.protos[inst.proto];
    for (int l = 0; l < 3; ++l)
    {
        for (int w = 0; w < 4; ++w)
        {
            osg::MatrixTransform* mt = inst.wheels[l][w].get();
            if (!mt) continue;
            const osg::Vec3& hub = p.hubs[w];
            osg::Matrix m = osg::Matrix::translate(-hub)
                          * osg::Matrix::rotate((float)spin, osg::X_AXIS);
            if (w < 2) m = m * osg::Matrix::rotate((float)steer, osg::Z_AXIS);
            m = m * osg::Matrix::translate(hub);
            mt->setMatrix(m);
        }
    }
}

static void ensureFleetLoaded(const std::string& modelsDir)
{
    if (!fleet().loaded) preloadValdradaCarPrototypes(modelsDir);
}

static float hash01(double a, double b, double c)
{
    double s = sin(a * 12.9898 + b * 78.233 + c * 37.719) * 43758.5453;
    s -= floor(s);
    return (float)s;
}

osg::Group* createValdradaParkedTraffic(const std::string& tilesDir, const std::string& modelsDir,
                                        double centerX, double centerY, int maxCars,
                                        double tileRadius)
{
    if (maxCars <= 0) return NULL;
    ensureFleetLoaded(modelsDir);
    if (valdradaFleetCount() == 0) return NULL;
    osgVerse::Ctl1RoadGraphManager* graph = osgVerse::Ctl1RoadGraphManager::instance();
    if (!graph || graph->getEdgeCount() == 0) return NULL;

    osg::ref_ptr<osg::Group> group = new osg::Group;
    group->setName("valdrada_parked_cars");
    const std::vector<osgVerse::Ctl1RoadEdge>& edges = graph->getEdges();
    int placed = 0;
    for (size_t ei = 0; ei < edges.size() && placed < maxCars; ++ei)
    {
        const osgVerse::Ctl1RoadEdge& e = edges[ei];
        if (!valdrada::edgeDrivable(e) || e.rclass > 2 || e.level > 0 || e.park == 0 || e.length < 12.0f)
            continue;
        int sides[2]; int nSides = 0;
        if (e.park >= 2) { sides[nSides++] = 1; sides[nSides++] = -1; }
        else sides[nSides++] = (e.segId % 2) ? 1 : -1;
        float nsz = 6.0f;
        float d0 = osg::maximum(9.0f, e.mouthA + nsz);
        float d1 = e.length - osg::maximum(9.0f, e.mouthB + nsz);
        if (d1 <= d0) continue;
        for (int si = 0; si < nSides && placed < maxCars; ++si)
        {
            int side = sides[si];
            int slot = 0;
            for (float d = d0; d < d1 && placed < maxCars; d += 7.4f, ++slot)
            {
                float h = hash01((double)e.segId, (double)side, (double)slot);
                if (h > 0.74f) continue;
                osg::Vec3 p; osg::Vec2 dir;
                sampleEdgeAt(e, d, p, dir);
                float rx = dir.y(), ry = -dir.x();    // right of +d in world x/y
                float lat = (float)e.width * 0.5f - 1.30f;
                if (lat < 1.0f) lat = 1.0f;
                osg::Vec3 pos(p.x() + rx * lat * side, p.y() + ry * lat * side, p.z() + 0.02f);
                double dx = pos.x() - centerX, dy = pos.y() - centerY;
                if (dx * dx + dy * dy > tileRadius * tileRadius) continue;
                // one-way streets face both curbs along the allowed direction;
                // on two-way roads the left curb faces against +d.
                bool back = (e.oneway != 0) ? (e.oneway < 0) : (side < 0);
                float fx = back ? -dir.x() : dir.x(), fy = back ? -dir.y() : dir.y();
                float yaw = (float)atan2(-fx, fy);
                unsigned int kh = (unsigned int)(h * 100000.0f) * 2654435761u ^ ((unsigned int)e.segId << 8);
                int proto = valdradaPickParkedKind(kh);
                ValdradaVehicleInstance inst = createValdradaVehicleInstance(proto, false);
                if (inst.proto < 0) continue;
                osg::Matrix world = osg::Matrix::rotate(yaw, osg::Z_AXIS) * osg::Matrix::translate(pos);
                setValdradaVehiclePose(inst, world);
                group->addChild(inst.root.get());
                ++placed;
            }
        }
    }
    if (placed == 0) return NULL;
    OSG_NOTICE << "[Valdrada] parked cars: " << placed << " vehicles from " << edges.size()
               << " road edges (" << valdradaFleetCount() << " fleet kinds)" << std::endl;
    return group.release();
}
