#include "valdrada_crowd.h"
#include "valdrada_gltf.h"
#include "valdrada_kit.h"
#include <readerwriter/LoadTextureKTX.h>
#include <picojson.h>
#include <osg/Array>
#include <osg/Geode>
#include <osg/Group>
#include <osg/Image>
#include <osg/MatrixTransform>
#include <osg/Notify>
#include <osg/PrimitiveSet>
#include <osg/StateSet>
#include <osg/Texture2D>
#include <osg/UserDataContainer>
#include <osg/io_utils>
#include <osgDB/ReadFile>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <set>

namespace
{
    static bool readTextFile(const std::string& path, std::string& out)
    {
        std::ifstream f(path.c_str(), std::ios::binary);
        if (!f) return false;
        out.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        return !out.empty();
    }

    static bool readFloatFile(const std::string& path, std::vector<float>& out)
    {
        std::ifstream f(path.c_str(), std::ios::binary | std::ios::ate);
        if (!f) return false;
        std::streamoff sz = f.tellg(); if (sz <= 0) return false;
        f.seekg(0, std::ios::beg);
        out.resize((size_t)sz / 4);
        f.read((char*)out.data(), (std::streamsize)out.size() * 4);
        return f.good();
    }

    static const picojson::value* jfield(const picojson::value& v, const char* key)
    {
        if (!v.is<picojson::object>()) return NULL;
        picojson::object::const_iterator it = v.get<picojson::object>().find(key);
        return it == v.get<picojson::object>().end() ? NULL : &it->second;
    }

    static double jnum(const picojson::value& v, const char* key, double def)
    {
        const picojson::value* f = jfield(v, key);
        return (f && f->is<double>()) ? f->get<double>() : def;
    }

    static bool jbool(const picojson::value& v, const char* key, bool def)
    {
        const picojson::value* f = jfield(v, key);
        return (f && f->is<bool>()) ? f->get<bool>() : def;
    }

    static std::string jstr(const picojson::value& v, const char* key)
    {
        const picojson::value* f = jfield(v, key);
        return (f && f->is<std::string>()) ? f->get<std::string>() : std::string();
    }

    static std::vector<float> jfloatArray(const picojson::value& v, const char* key)
    {
        std::vector<float> out;
        const picojson::value* f = jfield(v, key);
        if (!f || !f->is<picojson::array>()) return out;
        const picojson::array& a = f->get<picojson::array>();
        out.reserve(a.size());
        for (size_t i = 0; i < a.size(); ++i) out.push_back(a[i].is<double>() ? (float)a[i].get<double>() : 0.0f);
        return out;
    }

    // ---- quaternion / vector helpers (matching the client's POSE_FS) --------
    static osg::Vec4 qnormalize(const osg::Vec4& q)
    { float l = q.length(); return l > 1e-8f ? osg::Vec4(q.x() / l, q.y() / l, q.z() / l, q.w() / l) : osg::Vec4(0, 0, 0, 1); }

    static osg::Vec4 qmul(const osg::Vec4& a, const osg::Vec4& b)
    {
        return osg::Vec4(a.w() * b.x() + b.w() * a.x() + (a.y() * b.z() - a.z() * b.y()),
                         a.w() * b.y() + b.w() * a.y() + (a.z() * b.x() - a.x() * b.z()),
                         a.w() * b.z() + b.w() * a.z() + (a.x() * b.y() - a.y() * b.x()),
                         a.w() * b.w() - (a.x() * b.x() + a.y() * b.y() + a.z() * b.z()));
    }

    static osg::Vec3 qrot(const osg::Vec4& q, const osg::Vec3& v)
    {
        osg::Vec3 u(q.x(), q.y(), q.z());
        osg::Vec3 t = (u ^ v) + v * q.w();
        return v + (u ^ t) * 2.0f;
    }

    static osg::Vec4 qnlerp(osg::Vec4 a, osg::Vec4 b, float t)
    {
        if (a * b < 0.0f) b = osg::Vec4(-b.x(), -b.y(), -b.z(), -b.w());
        return qnormalize(a * (1.0f - t) + b * t);
    }

    // ---- scene-graph extraction (same pattern as valdrada_traffic.cpp) ------
    static osg::FloatArray* getScalarTags(osg::Geometry* geom, const char* name)
    {
        if (!geom) return NULL;
        osg::UserDataContainer* udc = geom->getUserDataContainer();
        if (!udc) return NULL;
        for (unsigned int i = 0; i < udc->getNumUserObjects(); ++i)
        {
            osg::Object* obj = udc->getUserObject(i);
            if (obj && obj->getName() == name) return dynamic_cast<osg::FloatArray*>(obj);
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

    struct RawGeom { osg::Matrix world; osg::Geometry* geom; };

    static void collectNamedGeoms(osg::Node* node, const osg::Matrix& parentWorld,
                                  const std::string& name, std::vector<RawGeom>& out, bool inside)
    {
        if (!node) return;
        osg::Matrix local;
        if (osg::MatrixTransform* mt = dynamic_cast<osg::MatrixTransform*>(node)) local = mt->getMatrix();
        osg::Matrix world = local * parentWorld;
        bool here = inside || (node->getName() == name);
        if (osg::Geode* geode = node->asGeode())
        {
            if (here)
                for (unsigned int i = 0; i < geode->getNumDrawables(); ++i)
                {
                    osg::Geometry* g = geode->getDrawable(i) ? geode->getDrawable(i)->asGeometry() : NULL;
                    if (g) { RawGeom rg; rg.world = world; rg.geom = g; out.push_back(rg); }
                }
        }
        osg::Group* group = node->asGroup();
        if (group)
            for (unsigned int i = 0; i < group->getNumChildren(); ++i)
                collectNamedGeoms(group->getChild(i), world, name, out, here);
    }

    struct BuildVert
    {
        osg::Vec3 pos, norm;
        osg::Vec2 uv;
        float joints[4], weights[4];
        float layer, cls;
    };
}

ValdradaCrowdLibrary::ValdradaCrowdLibrary()
    : _clipData2(), _clipData3(), _parents2(), _parents3(), _nb2(0), _nb3(0),
      _hips2(-1), _hips3(-1), _loaded(false)
{
}

ValdradaCrowdLibrary& ValdradaCrowdLibrary::instance()
{
    static ValdradaCrowdLibrary lib;
    return lib;
}

const CrowdTemplate* ValdradaCrowdLibrary::getTemplate(int i) const
{
    return (i >= 0 && i < (int)_templates.size()) ? &_templates[i] : NULL;
}

const CrowdClip* ValdradaCrowdLibrary::getClip(int i) const
{
    return (i >= 0 && i < (int)_clips.size()) ? &_clips[i] : NULL;
}

bool ValdradaCrowdLibrary::load(const std::string& modelsDir, int maxTemplates)
{
    if (_loaded) return ready();
    _loaded = true;
    const std::string dir = modelsDir + "/peds24";
    const std::string manifestPath = dir + "/manifest.json";
    const std::string clipsPath = dir + "/clips.json";
    std::string manifestText, clipsText;
    if (!readTextFile(manifestPath, manifestText) || !readTextFile(clipsPath, clipsText))
    {
        OSG_NOTICE << "[Crowd] peds24 assets not found under " << dir
                   << "; keeping procedural walkers" << std::endl;
        return false;
    }

    picojson::value manifest, clipsJson; std::string err;
    picojson::parse(manifest, manifestText.begin(), manifestText.end(), &err);
    if (!err.empty() || !manifest.is<picojson::object>())
    { OSG_WARN << "[Crowd] manifest.json parse failed: " << err << std::endl; return false; }
    err.clear();
    picojson::parse(clipsJson, clipsText.begin(), clipsText.end(), &err);
    if (!err.empty() || !clipsJson.is<picojson::object>())
    { OSG_WARN << "[Crowd] clips.json parse failed: " << err << std::endl; return false; }

    // ---- skeletons ---------------------------------------------------------
    const picojson::value* skelsV = jfield(manifest, "skeletons");
    if (!skelsV || !skelsV->is<picojson::object>())
    { OSG_WARN << "[Crowd] manifest has no skeletons" << std::endl; return false; }
    const picojson::object& skels = skelsV->get<picojson::object>();
    for (int si = 0; si < 2; ++si)
    {
        const char* key = si == 0 ? "gen2" : "gen3";
        picojson::object::const_iterator it = skels.find(key);
        if (it == skels.end()) continue;
        const picojson::value* par = jfield(it->second, "parents");
        const picojson::value* bones = jfield(it->second, "bones");
        if (!par || !par->is<picojson::array>()) continue;
        std::vector<int> parents; const picojson::array& pa = par->get<picojson::array>();
        for (size_t i = 0; i < pa.size(); ++i)
            parents.push_back(pa[i].is<double>() ? (int)pa[i].get<double>() : -1);
        int hips = -1;
        if (bones && bones->is<picojson::array>())
        {
            const picojson::array& ba = bones->get<picojson::array>();
            for (size_t i = 0; i < ba.size() && hips < 0; ++i)
            {
                if (!ba[i].is<std::string>()) continue;
                std::string bn = ba[i].get<std::string>();
                for (size_t c = 0; c < bn.size(); ++c) bn[c] = (char)tolower((unsigned char)bn[c]);
                if (bn.find("hips") != std::string::npos) hips = (int)i;
            }
        }
        if (si == 0) { _parents2 = parents; _nb2 = (int)parents.size(); _hips2 = hips; }
        else { _parents3 = parents; _nb3 = (int)parents.size(); _hips3 = hips; }
    }
    if (_nb2 <= 0) { OSG_WARN << "[Crowd] gen2 skeleton missing" << std::endl; return false; }

    // ---- clip binaries + clip table ---------------------------------------
    bool have2 = readFloatFile(dir + "/clips_gen2.bin", _clipData2);
    bool have3 = readFloatFile(dir + "/clips_gen3.bin", _clipData3);
    if (!have2) { OSG_WARN << "[Crowd] clips_gen2.bin unreadable" << std::endl; return false; }
    const picojson::value* clipArrV = jfield(clipsJson, "clips");
    if (!clipArrV || !clipArrV->is<picojson::array>())
    { OSG_WARN << "[Crowd] clips.json has no clips" << std::endl; return false; }
    const picojson::array& clipArr = clipArrV->get<picojson::array>();
    for (size_t i = 0; i < clipArr.size(); ++i)
    {
        const picojson::value& cv = clipArr[i];
        if (!cv.is<picojson::object>()) continue;
        CrowdClip c;
        c.name = jstr(cv, "name"); c.kind = jstr(cv, "kind"); c.age = jstr(cv, "age");
        std::string sk = jstr(cv, "skeleton");
        c.skeleton = (sk == "gen3") ? 3 : 2;
        if (c.skeleton == 3 && !have3) continue;
        c.nb = c.skeleton == 3 ? _nb3 : _nb2;
        c.row = (int)jnum(cv, "row", 0);
        c.frames = (int)jnum(cv, "frames", 0);
        c.fps = (int)jnum(cv, "fps", 30);
        c.speed = (float)jnum(cv, "speed", 1.0);
        c.hipsH = (float)jnum(cv, "hipsH", 1.0);
        c.loop = jbool(cv, "loop", true);
        c.data = c.skeleton == 3 ? &_clipData3 : &_clipData2;
        if (c.frames <= 0 || c.nb <= 0) continue;
        int hips = c.skeleton == 3 ? _hips3 : _hips2;
        const int W = c.nb * 8;
        if (c.data && (size_t)(c.row + c.frames) * W <= c.data->size() && hips >= 0)
        {
            if (c.loop && c.frames > 3)
            {   // fixLoop: centre the hips' horizontal path in the authored
                // skeleton frame (skeleton up is -z, forward is +y)
                double mx = 0.0, my = 0.0;
                const float* base = c.data->data() + (size_t)c.row * W;
                for (int f = 0; f < c.frames; ++f)
                { const float* t = base + (size_t)f * W + hips * 8 + 4; mx += t[0]; my += t[1]; }
                c.meanHipX = (float)(mx / c.frames); c.meanHipY = (float)(my / c.frames);
            }
        }
        _clips.push_back(c);
    }
    int walkClip = -1;
    for (size_t i = 0; i < _clips.size() && walkClip < 0; ++i)
        if (_clips[i].name == "s_neutral_walk" && _clips[i].skeleton == 2) walkClip = (int)i;
    for (size_t i = 0; i < _clips.size() && walkClip < 0; ++i)
        if (_clips[i].name == "walk_m" && _clips[i].skeleton == 2) walkClip = (int)i;
    if (walkClip < 0)
    { OSG_WARN << "[Crowd] no gen2 adult walk clip found" << std::endl; return false; }

    // ---- variant / body selection -----------------------------------------
    const picojson::value* bodiesV = jfield(manifest, "bodies");
    const picojson::value* variantsV = jfield(manifest, "variants");
    if (!bodiesV || !bodiesV->is<picojson::object>() || !variantsV || !variantsV->is<picojson::array>())
    { OSG_WARN << "[Crowd] manifest bodies/variants missing" << std::endl; return false; }
    const picojson::object& bodies = bodiesV->get<picojson::object>();
    struct VariantDef
    {
        std::string name, body, gender, age;
        float scale;
        std::vector<int> layers;
    };
    static const char* kPreferred[] = {
        "BP_Walker_MaleEuro", "BP_Walker_FemaleEuro", "BP_Walker_FemaleAsia_v1",
        "BP_Walker_MaleAfro_v1", "BP_Walker_MaleAsia_v1", "BP_Walker_FemaleAfro02",
        "BP_Walker_MaleAmer_v1", "BP_Walker_FemaleAfro03_v1", "BP_Walker_Male_Asia02_v1",
        "BP_Walker_FemaleAfro"
    };
    std::vector<VariantDef> chosen;
    std::set<std::string> usedBodies;
    const picojson::array& variants = variantsV->get<picojson::array>();
    for (size_t pi = 0; pi < sizeof(kPreferred) / sizeof(kPreferred[0]) &&
                        (int)chosen.size() < maxTemplates; ++pi)
    {
        for (size_t vi = 0; vi < variants.size() && (int)chosen.size() < maxTemplates; ++vi)
        {
            const picojson::value& vv = variants[vi];
            if (!vv.is<picojson::object>()) continue;
            if (jstr(vv, "name") != kPreferred[pi]) continue;
            std::string body = jstr(vv, "body");
            if (usedBodies.count(body)) continue;
            picojson::object::const_iterator bit = bodies.find(body);
            if (bit == bodies.end()) continue;
            const picojson::value& bv = bit->second;
            std::string sk = jstr(bv, "skeleton");
            std::string age = jstr(vv, "age");
            if (sk != "gen2" || age != "adult") continue;   // gen2 adult walk clip
            VariantDef vd;
            vd.name = jstr(vv, "name"); vd.body = body;
            vd.gender = jstr(vv, "gender"); vd.age = age;
            vd.scale = (float)jnum(vv, "scale", 1.0);
            vd.layers.clear();
            const picojson::value* lv = jfield(vv, "layers");
            if (lv && lv->is<picojson::array>())
            {
                const picojson::array& la = lv->get<picojson::array>();
                for (size_t k = 0; k < la.size(); ++k)
                    vd.layers.push_back(la[k].is<double>() ? (int)la[k].get<double>() : -1);
            }
            chosen.push_back(vd); usedBodies.insert(body);
            break;
        }
    }
    if (chosen.empty())
    { OSG_WARN << "[Crowd] no usable adult gen2 variant in manifest" << std::endl; return false; }

    // ---- collect the KTX2 layers needed by the chosen variants -------------
    std::set<int> albedoLayerSet, hairLayerSet;
    for (size_t ci = 0; ci < chosen.size(); ++ci)
    {
        picojson::object::const_iterator bit = bodies.find(chosen[ci].body);
        if (bit == bodies.end()) continue;
        const picojson::value* slotsV = jfield(bit->second, "slots");
        if (!slotsV || !slotsV->is<picojson::array>()) continue;
        const picojson::array& slots = slotsV->get<picojson::array>();
        for (size_t si = 0; si < slots.size() && si < chosen[ci].layers.size(); ++si)
        {
            int layer = chosen[ci].layers[si];
            if (layer < 0 || !slots[si].is<picojson::object>()) continue;
            if (jstr(slots[si], "cls") == "hair") hairLayerSet.insert(layer);
            else albedoLayerSet.insert(layer);
        }
    }
    std::vector<int> albedoLayers(albedoLayerSet.begin(), albedoLayerSet.end());
    std::vector<int> hairLayers(hairLayerSet.begin(), hairLayerSet.end());
    std::vector<osg::ref_ptr<osg::Image> > albedoImgs, hairImgs;
    std::map<int, osg::Image*> albedoMap, hairMap;
    if (!albedoLayers.empty())
    {
        if (osgVerse::loadKtxLayers(dir + "/tex/albedo.ktx2", albedoLayers, albedoImgs))
            for (size_t i = 0; i < albedoImgs.size(); ++i) albedoMap[albedoLayers[i]] = albedoImgs[i].get();
        else
            OSG_WARN << "[Crowd] albedo.ktx2 layer decode failed" << std::endl;
    }
    if (!hairLayers.empty())
    {
        if (osgVerse::loadKtxLayers(dir + "/tex/hair.ktx2", hairLayers, hairImgs))
            for (size_t i = 0; i < hairImgs.size(); ++i) hairMap[hairLayers[i]] = hairImgs[i].get();
        else
            OSG_WARN << "[Crowd] hair.ktx2 layer decode failed" << std::endl;
    }

    // ---- build templates ---------------------------------------------------
    _templates.clear();
    for (size_t ci = 0; ci < chosen.size(); ++ci)
    {
        const VariantDef& vd = chosen[ci];
        picojson::object::const_iterator bit = bodies.find(vd.body);
        if (bit == bodies.end()) continue;
        const picojson::value& bv = bit->second;
        std::string bodyFile = jstr(bv, "file");
        if (bodyFile.empty()) continue;
        CrowdTemplate T;
        T.name = vd.name; T.bodyName = vd.body; T.gender = vd.gender; T.age = vd.age;
        float bodyHeight = (float)jnum(bv, "height", 1.75);
        T.height = bodyHeight * vd.scale;
        float target = (vd.gender == "f") ? 1.65f : 1.77f;
        T.scale = osg::clampBetween(target / osg::maximum(T.height, 0.5f), 0.7f, 1.1f);
        T.hips = _hips2;
        T.clip = walkClip;
        T.skel.parents = _parents2;
        std::vector<float> refT = jfloatArray(bv, "refT");
        std::vector<float> refR = jfloatArray(bv, "refR");
        T.skel.ibm = jfloatArray(bv, "ibm");
        int nb = _nb2;
        if ((int)refT.size() < nb * 3 || (int)refR.size() < nb * 4 || (int)T.skel.ibm.size() < nb * 16)
        { OSG_WARN << "[Crowd] body " << vd.body << " has incomplete skeleton data" << std::endl; continue; }
        T.skel.refT.resize(nb); T.skel.refR.resize(nb);
        for (int b = 0; b < nb; ++b)
        {
            T.skel.refT[b].set(refT[b * 3], refT[b * 3 + 1], refT[b * 3 + 2]);
            T.skel.refR[b].set(refR[b * 4], refR[b * 4 + 1], refR[b * 4 + 2], refR[b * 4 + 3]);
        }
        T.hipsH = T.skel.refT[T.hips].length();
        if (T.hipsH < 0.1f) T.hipsH = 1.0f;

        osg::ref_ptr<osgDB::Options> options = valdrada::createGltfOptions();
        osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(dir + "/" + bodyFile, options.get());
        if (!node.valid())
        { OSG_WARN << "[Crowd] failed to read body " << bodyFile << std::endl; continue; }
        node->setNodeMask(0);
        std::vector<RawGeom> geoms;
        // Keep the body in glTF space (Y-up, +Z forward): the manifests'
        // refT/refR/IBM pose data is authored in that same space, so skinning
        // must run there. Skip the loader's Y-up -> Z-up root matrix.
        if (node->asTransform() && node->asTransform()->asMatrixTransform() && node->asGroup())
        {
            osg::Group* rg = node->asGroup();
            for (unsigned int i = 0; i < rg->getNumChildren(); ++i)
                collectNamedGeoms(rg->getChild(i), osg::Matrix::identity(), "LOD2", geoms, false);
        }
        else
            collectNamedGeoms(node.get(), osg::Matrix::identity(), "LOD2", geoms, false);
        if (geoms.empty())
        { OSG_WARN << "[Crowd] body " << bodyFile << " has no LOD2 mesh" << std::endl; continue; }

        std::vector<BuildVert> raw;
        for (size_t gi = 0; gi < geoms.size(); ++gi)
        {
            osg::Geometry* geom = geoms[gi].geom; const osg::Matrix& world = geoms[gi].world;
            osg::Vec3Array* varr = dynamic_cast<osg::Vec3Array*>(geom->getVertexArray());
            if (!varr || varr->empty()) continue;
            osg::Vec3Array* narr = dynamic_cast<osg::Vec3Array*>(geom->getNormalArray());
            osg::Vec2Array* uvarr = dynamic_cast<osg::Vec2Array*>(geom->getTexCoordArray(0));
            osg::FloatArray* jids = getScalarTags(geom, "JointIds");
            osg::FloatArray* wids = getScalarTags(geom, "JointWeights");
            osg::FloatArray* sids = getScalarTags(geom, "SlotIds");
            osg::FloatArray* cids = getScalarTags(geom, "ClsIds");
            size_t base = raw.size(), nv = varr->size();
            for (size_t i = 0; i < nv; ++i)
            {
                BuildVert bvtx;
                bvtx.pos = (*varr)[i] * world;
                if (narr && i < narr->size())
                { osg::Vec3 n = rotateVec((*narr)[i], world); n.normalize(); bvtx.norm = n; }
                else bvtx.norm.set(0, 0, 1);
                if (uvarr && i < uvarr->size()) bvtx.uv = (*uvarr)[i];
                for (int k = 0; k < 4; ++k)
                {
                    bvtx.joints[k] = (jids && i * 4 + k < jids->size()) ? (*jids)[i * 4 + k] : 0.0f;
                    bvtx.weights[k] = (wids && i * 4 + k < wids->size()) ? (*wids)[i * 4 + k] : 0.0f;
                }
                int slot = (sids && i < sids->size()) ? (int)((*sids)[i] + 0.5f) : -1;
                bvtx.layer = (slot >= 0 && slot < (int)vd.layers.size()) ? (float)vd.layers[slot] : -1.0f;
                bvtx.cls = (cids && i < cids->size()) ? (*cids)[i] : 0.0f;
                raw.push_back(bvtx);
            }
            std::vector<unsigned int> tris;
            for (unsigned int p = 0; p < geom->getNumPrimitiveSets(); ++p)
                appendTriangleIndices(geom->getPrimitiveSet(p), tris);
            for (size_t t = 0; t < tris.size(); ++t)
                T.indices.push_back((unsigned int)base + tris[t]);
        }
        if (raw.empty() || T.indices.empty())
        { OSG_WARN << "[Crowd] body " << bodyFile << " extracted no vertices" << std::endl; continue; }

        // Sanity metadata in glTF skin space: Y is up, feet near y=0 and the
        // toes extend toward the facing axis (normally +Z).
        float minY = 1e9f, maxY = -1e9f;
        for (size_t i = 0; i < raw.size(); ++i)
        { minY = std::min(minY, raw[i].pos.y()); maxY = std::max(maxY, raw[i].pos.y()); }
        float feetFwd = 0.0f; int feetN = 0;
        for (size_t i = 0; i < raw.size(); ++i)
            if (raw[i].pos.y() < minY + 0.14f) { feetFwd += raw[i].pos.z(); ++feetN; }
        feetFwd = feetN > 0 ? feetFwd / feetN : 0.0f;
        T.frontPos = feetFwd >= 0.0f;

        // ---- pack the used KTX2 layers into a 2D atlas ---------------------
        // Key = (isHair ? 1 : 0, layerIndex). Layer -1 slots (eye occlusion,
        // lacrimal fluid) map to a flat dark fallback cell.
        typedef std::pair<int, int> LayerKey;
        std::set<LayerKey> keySet;
        bool needFallback = false;
        for (size_t i = 0; i < raw.size(); ++i)
        {
            int lay = (int)floorf(raw[i].layer + 0.5f);
            if (lay < 0) { needFallback = true; continue; }
            float tile = floorf(raw[i].uv.x());
            int isHair = raw[i].cls > 2.5f ? 1 : 0;
            LayerKey k(isHair, lay + (int)tile);
            osg::Image* src = isHair ? (hairMap.count(k.second) ? hairMap[k.second] : NULL)
                                     : (albedoMap.count(k.second) ? albedoMap[k.second] : NULL);
            if (src) keySet.insert(k); else needFallback = true;
        }
        if (needFallback) keySet.insert(LayerKey(2, 0));
        std::vector<LayerKey> keys(keySet.begin(), keySet.end());
        std::map<LayerKey, int> keyToCell;
        for (size_t i = 0; i < keys.size(); ++i) keyToCell[keys[i]] = (int)i;
        int nCells = std::max(1, (int)keys.size());
        int cols = nCells <= 1 ? 1 : (nCells <= 4 ? 2 : 4);
        int rows = (nCells + cols - 1) / cols;
        const int cell = 512;
        int aw = cols * cell, ah = rows * cell;
        osg::ref_ptr<osg::Image> atlas = new osg::Image;
        atlas->allocateImage(aw, ah, 1, GL_RGBA, GL_UNSIGNED_BYTE);
        unsigned char* ad = atlas->data();
        memset(ad, 0, (size_t)aw * (size_t)ah * 4);
        for (size_t ki = 0; ki < keys.size(); ++ki)
        {
            const LayerKey& k = keys[ki];
            int cx = (int)ki % cols, cy = (int)ki / cols;
            if (k.first == 2)
            {   // dark neutral fallback for untagged detail slots
                for (int y = 0; y < cell; ++y)
                    for (int x = 0; x < cell; ++x)
                    {
                        unsigned char* d = ad + (((size_t)(cy * cell + y) * aw) + (cx * cell + x)) * 4;
                        d[0] = 12; d[1] = 10; d[2] = 9; d[3] = 255;
                    }
                continue;
            }
            osg::Image* src = k.first ? (hairMap.count(k.second) ? hairMap[k.second] : NULL)
                                      : (albedoMap.count(k.second) ? albedoMap[k.second] : NULL);
            if (!src || !src->data() || src->s() <= 0 || src->t() <= 0) continue;
            const int sw = src->s(), sh = src->t();
            const unsigned char* sd = src->data();
            for (int y = 0; y < cell; ++y)
            {
                int sy0 = y * sh / cell, sy1 = std::max(sy0 + 1, (y + 1) * sh / cell);
                if (sy1 > sh) sy1 = sh;
                for (int x = 0; x < cell; ++x)
                {
                    int sx0 = x * sw / cell, sx1 = std::max(sx0 + 1, (x + 1) * sw / cell);
                    if (sx1 > sw) sx1 = sw;
                    float r = 0, g = 0, b = 0, a = 0; int cnt = 0;
                    for (int yy = sy0; yy < sy1; ++yy)
                        for (int xx = sx0; xx < sx1; ++xx)
                        {
                            const unsigned char* p = sd + ((size_t)yy * sw + xx) * 4;
                            r += p[0]; g += p[1]; b += p[2]; a += p[3]; ++cnt;
                        }
                    if (cnt < 1) cnt = 1;
                    r /= (255.0f * cnt); g /= (255.0f * cnt); b /= (255.0f * cnt); a /= (255.0f * cnt);
                    // Keep the albedo in sRGB: the GBuffer stores it raw and the PBR
                    // lighting stage converts with pow(diffuse, 2.2) itself.
                    unsigned char* d = ad + (((size_t)(cy * cell + y) * aw) + (cx * cell + x)) * 4;
                    d[0] = (unsigned char)(osg::clampBetween(r, 0.0f, 1.0f) * 255.0f);
                    d[1] = (unsigned char)(osg::clampBetween(g, 0.0f, 1.0f) * 255.0f);
                    d[2] = (unsigned char)(osg::clampBetween(b, 0.0f, 1.0f) * 255.0f);
                    d[3] = k.first ? (unsigned char)(osg::clampBetween(a, 0.0f, 1.0f) * 255.0f) : 255;
                }
            }
        }
        atlas->setOrigin(osg::Image::BOTTOM_LEFT);
        T.atlas = new osg::Texture2D(atlas.get());
        T.atlas->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR_MIPMAP_LINEAR);
        T.atlas->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
        T.atlas->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
        T.atlas->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
        T.atlas->setMaxAnisotropy(4.0f);

        T.stateSet = new osg::StateSet;
        T.stateSet->setTextureAttributeAndModes(0, T.atlas.get(), osg::StateAttribute::ON);
        T.stateSet->setTextureAttributeAndModes(3, valdrada::makeMaterialTexture(0.85f, 0.0f),
                                                osg::StateAttribute::ON);
        T.stateSet->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);   // double-sided hair cards

        // Remap vertex UVs into their layer's atlas cell.
        T.verts.resize(raw.size());
        T.uvs = new osg::Vec2Array(raw.size());
        T.whiteColors = new osg::Vec4Array(raw.size());
        for (size_t i = 0; i < raw.size(); ++i)
        {
            CrowdSkinVertex& sv = T.verts[i];
            sv.pos = raw[i].pos; sv.norm = raw[i].norm;
            for (int k = 0; k < 4; ++k) { sv.joints[k] = raw[i].joints[k]; sv.weights[k] = raw[i].weights[k]; }
            float u = raw[i].uv.x(), v = raw[i].uv.y();
            float tile = floorf(u); u -= tile;
            int lay = (int)floorf(raw[i].layer + 0.5f);
            int isHair = raw[i].cls > 2.5f ? 1 : 0;
            LayerKey k(isHair, lay >= 0 ? lay + (int)tile : 0);
            std::map<LayerKey, int>::iterator kit = keyToCell.find(k);
            if (lay < 0 || kit == keyToCell.end()) { k = LayerKey(2, 0); kit = keyToCell.find(k); }
            int idx = (kit != keyToCell.end()) ? kit->second : 0;
            int cx = idx % cols, cy = idx / cols;
            u = osg::clampBetween(u, 0.0f, 1.0f); v = osg::clampBetween(v, 0.0f, 1.0f);
            sv.uv.set(((float)cx + u) / (float)cols, ((float)cy + (1.0f - v)) / (float)rows);
            (*T.uvs)[i] = sv.uv;
            (*T.whiteColors)[i] = osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f);
        }
        T.uvs->setDataVariance(osg::Object::STATIC);
        T.whiteColors->setDataVariance(osg::Object::STATIC);

        OSG_NOTICE << "[Crowd] template " << T.name << " (" << T.bodyName << "): "
                   << T.verts.size() << " verts, " << T.indices.size() / 3 << " tris, height="
                   << T.height << " scale=" << T.scale << " hipsH=" << T.hipsH
                   << " atlas=" << aw << "x" << ah << " (" << nCells << " cells)" << std::endl;
        _templates.push_back(T);
    }
    OSG_NOTICE << "[Crowd] loaded " << _templates.size() << " templates ("
               << albedoLayers.size() << " albedo layers, " << hairLayers.size()
               << " hair layers, clip '" << _clips[walkClip].name << "')" << std::endl;
    if (_templates.empty()) return false;
    return true;
}

bool ValdradaCrowdLibrary::createInstance(int tmplIndex, CrowdInstance& out, unsigned int seed)
{
    if (tmplIndex < 0 || tmplIndex >= (int)_templates.size()) return false;
    const CrowdTemplate& T = _templates[tmplIndex];
    size_t nv = T.verts.size();
    if (nv == 0 || T.indices.empty() || !T.uvs.valid() || !T.whiteColors.valid()) return false;

    out.tmpl = tmplIndex;
    out.pos = new osg::Vec3Array(nv);
    out.norm = new osg::Vec3Array(nv);
    for (size_t i = 0; i < nv; ++i)
    { (*out.pos)[i] = T.verts[i].pos; (*out.norm)[i] = T.verts[i].norm; }
    out.pos->setDataVariance(osg::Object::DYNAMIC);
    out.norm->setDataVariance(osg::Object::DYNAMIC);

    osg::ref_ptr<osg::Geometry> g = new osg::Geometry;
    g->setName("valdrada_crowd");
    g->setVertexArray(out.pos.get());
    g->setNormalArray(out.norm.get(), osg::Array::BIND_PER_VERTEX);
    g->setColorArray(T.whiteColors.get(), osg::Array::BIND_PER_VERTEX);
    g->setTexCoordArray(0, T.uvs.get(), osg::Array::BIND_PER_VERTEX);
    osg::ref_ptr<osg::DrawElementsUInt> de = new osg::DrawElementsUInt(GL_TRIANGLES);
    de->reserve(T.indices.size());
    for (size_t i = 0; i < T.indices.size(); ++i) de->push_back(T.indices[i]);
    g->addPrimitiveSet(de.get());
    g->setUseDisplayList(false);
    g->setUseVertexBufferObjects(true);
    g->setDataVariance(osg::Object::DYNAMIC);
    g->setStateSet(T.stateSet.get());
    out.geom = g;

    unsigned int r = seed ? seed : 1u;
    r = r * 1664525u + 1013904223u;
    float f01 = (float)((r >> 8) & 0xffffffu) / 16777216.0f;
    const CrowdClip* C = getClip(T.clip);
    out.time = C ? f01 * (float)C->frames : 0.0f;
    out.phase = f01;
    updateInstance(out, 0.0f, 1.3f);
    return true;
}

void ValdradaCrowdLibrary::updateInstance(CrowdInstance& inst, float dt, float speed, float pace)
{
    if (inst.tmpl < 0 || inst.tmpl >= (int)_templates.size() || !inst.geom.valid()) return;
    const CrowdTemplate& T = _templates[inst.tmpl];
    const CrowdClip* C = getClip(T.clip);
    if (!C || !C->data || C->nb <= 0 || C->frames <= 0) return;
    const int nb = C->nb;

    // Playback rate tracks the walker's ground speed so the feet stay planted.
    float gait = (T.hipsH / 1.035f) * T.scale;
    if (gait < 0.5f) gait = 0.5f;
    float rate = 1.0f;
    if (C->speed > 0.01f) rate = speed / (C->speed * gait);
    rate = osg::clampBetween(rate, 0.5f, 2.3f);
    inst.time += dt * (float)C->fps * rate * pace;

    float F = (float)C->frames;
    float tt = fmodf(inst.time, F); if (tt < 0.0f) tt += F;
    int f0 = (int)floorf(tt); float a = tt - (float)f0;
    if (f0 >= C->frames) f0 = C->frames - 1;
    int f1 = (f0 + 1) % C->frames;
    const int W = nb * 8;
    const float* row0 = C->data->data() + (size_t)C->row * W + (size_t)f0 * W;
    const float* row1 = C->data->data() + (size_t)C->row * W + (size_t)f1 * W;

    // Hierarchy order (parents before children).
    std::vector<int> dep(nb, 0), order(nb);
    for (int b = 0; b < nb; ++b)
    {
        int p = T.skel.parents[b], d = 0, guard = 0;
        while (p >= 0 && guard++ < nb) { ++d; p = T.skel.parents[p]; }
        dep[b] = d; order[b] = b;
    }
    std::sort(order.begin(), order.end(), [&](int x, int y) { return dep[x] < dep[y]; });

    float hipsScale = T.hipsH / (C->hipsH > 0.01f ? C->hipsH : T.hipsH);
    std::vector<osg::Vec4> gq(nb, osg::Vec4(0, 0, 0, 1));
    std::vector<osg::Vec3> gt(nb, osg::Vec3(0, 0, 0));
    for (int oi = 0; oi < nb; ++oi)
    {
        int b = order[oi];
        const float* q0 = row0 + b * 8; const float* t0 = row0 + b * 8 + 4;
        const float* q1 = row1 + b * 8; const float* t1 = row1 + b * 8 + 4;
        bool ok = t0[3] > 0.5f;
        osg::Vec4 lq = ok ? qnlerp(osg::Vec4(q0[0], q0[1], q0[2], q0[3]),
                                   osg::Vec4(q1[0], q1[1], q1[2], q1[3]), a)
                          : T.skel.refR[b];
        osg::Vec3 lt = T.skel.refT[b];
        if (ok)
        {
            float tx = t0[0] + (t1[0] - t0[0]) * a;
            float ty = t0[1] + (t1[1] - t0[1]) * a;
            float tz = t0[2] + (t1[2] - t0[2]) * a;
            if (b == T.hips)
            {
                if (C->loop) { tx -= C->meanHipX; ty -= C->meanHipY; }
                tx *= hipsScale; ty *= hipsScale; tz *= hipsScale;
            }
            lt.set(tx, ty, tz);
        }
        int p = T.skel.parents[b];
        if (p < 0 || p >= nb) { gq[b] = lq; gt[b] = lt; }
        else
        {
            gq[b] = qnormalize(qmul(gq[p], lq));
            gt[b] = gt[p] + qrot(gq[p], lt);
        }
    }

    // Skinning matrices S = G * IBM, stored as affine A*x + c.
    struct BMat { float A[9]; float c[3]; };
    std::vector<BMat> mats(nb);
    for (int b = 0; b < nb; ++b)
    {
        const float* m = &T.skel.ibm[b * 16];
        // Rotation matrix columns = rotated basis vectors (Rg[r][c] = col c, comp r).
        osg::Vec3 cx = qrot(gq[b], osg::Vec3(1, 0, 0));
        osg::Vec3 cy = qrot(gq[b], osg::Vec3(0, 1, 0));
        osg::Vec3 cz = qrot(gq[b], osg::Vec3(0, 0, 1));
        float Rg[3][3] = {
            { cx.x(), cy.x(), cz.x() },
            { cx.y(), cy.y(), cz.y() },
            { cx.z(), cy.z(), cz.z() }
        };
        float Bm[3][3] = {
            { m[0], m[4], m[8] },
            { m[1], m[5], m[9] },
            { m[2], m[6], m[10] }
        };
        float tv[3] = { m[12], m[13], m[14] };
        BMat& M = mats[b];
        for (int r = 0; r < 3; ++r)
        {
            for (int c = 0; c < 3; ++c)
                M.A[r * 3 + c] = Rg[r][0] * Bm[0][c] + Rg[r][1] * Bm[1][c] + Rg[r][2] * Bm[2][c];
            M.c[r] = Rg[r][0] * tv[0] + Rg[r][1] * tv[1] + Rg[r][2] * tv[2] + gt[b][r];
        }
    }

    osg::Vec3Array& P = *inst.pos; osg::Vec3Array& N = *inst.norm;
    const CrowdSkinVertex* V = T.verts.data();
    const size_t nv = T.verts.size();
    for (size_t i = 0; i < nv; ++i)
    {
        const CrowdSkinVertex& sv = V[i];
        osg::Vec3 pp(0, 0, 0), nn(0, 0, 0); float wsum = 0.0f;
        for (int k = 0; k < 4; ++k)
        {
            float wk = sv.weights[k];
            if (wk <= 1e-4f) continue;
            int b = (int)(sv.joints[k] + 0.5f);
            if (b < 0 || b >= nb) continue;
            const BMat& M = mats[b];
            const osg::Vec3& p = sv.pos;
            pp += osg::Vec3(M.A[0] * p.x() + M.A[1] * p.y() + M.A[2] * p.z() + M.c[0],
                            M.A[3] * p.x() + M.A[4] * p.y() + M.A[5] * p.z() + M.c[1],
                            M.A[6] * p.x() + M.A[7] * p.y() + M.A[8] * p.z() + M.c[2]) * wk;
            const osg::Vec3& n = sv.norm;
            nn += osg::Vec3(M.A[0] * n.x() + M.A[1] * n.y() + M.A[2] * n.z(),
                            M.A[3] * n.x() + M.A[4] * n.y() + M.A[5] * n.z(),
                            M.A[6] * n.x() + M.A[7] * n.y() + M.A[8] * n.z()) * wk;
            wsum += wk;
        }
        if (wsum > 1e-4f) pp /= wsum;
        float nl = nn.length(); if (nl > 1e-8f) nn /= nl; else nn = sv.norm;
        // glTF skin space (Y up, +Z front) -> ped model space (Z up, +Y front).
        if (T.frontPos)
        { P[i] = osg::Vec3(-pp.x(), pp.z(), pp.y()); N[i] = osg::Vec3(-nn.x(), nn.z(), nn.y()); }
        else
        { P[i] = osg::Vec3(pp.x(), pp.z(), -pp.y()); N[i] = osg::Vec3(nn.x(), nn.z(), -nn.y()); }
    }
    P.dirty(); N.dirty();
    inst.geom->dirtyBound();
}
