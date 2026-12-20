#include "ProjectState.h"
#include <3rdparty/picojson.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <string>

namespace humansculpt
{
    namespace
    {
        bool readNum(const picojson::object& o, const char* key, double& out)
        {
            picojson::object::const_iterator it = o.find(key);
            if (it == o.end() || !it->second.is<double>()) return false;
            out = it->second.get<double>(); return true;
        }
        bool readBool(const picojson::object& o, const char* key, bool& out)
        {
            picojson::object::const_iterator it = o.find(key);
            if (it == o.end() || !it->second.is<bool>()) return false;
            out = it->second.get<bool>(); return true;
        }
        bool readStr(const picojson::object& o, const char* key, std::string& out)
        {
            picojson::object::const_iterator it = o.find(key);
            if (it == o.end() || !it->second.is<std::string>()) return false;
            out = it->second.get<std::string>(); return true;
        }
        bool readObj(const picojson::object& o, const char* key, const picojson::object*& out)
        {
            picojson::object::const_iterator it = o.find(key);
            if (it == o.end() || !it->second.is<picojson::object>()) return false;
            out = &it->second.get<picojson::object>(); return true;
        }
        bool readVec3(const picojson::value& v, osg::Vec3& out)
        {
            if (!v.is<picojson::array>()) return false;
            const picojson::array& a = v.get<picojson::array>();
            if (a.size() != 3) return false;
            out.set((float)a[0].get<double>(), (float)a[1].get<double>(), (float)a[2].get<double>());
            return true;
        }
        bool readVec3Key(const picojson::object& o, const char* key, osg::Vec3& out)
        {
            picojson::object::const_iterator it = o.find(key);
            return (it != o.end()) && readVec3(it->second, out);
        }
        picojson::value vec3Value(const osg::Vec3& v)
        {
            picojson::array a;
            a.push_back(picojson::value((double)v.x()));
            a.push_back(picojson::value((double)v.y()));
            a.push_back(picojson::value((double)v.z()));
            return picojson::value(a);
        }
        int findLandmarkIndex(const std::string& id)
        {
            const std::vector<FaceLandmarkDef>& lms = faceLandmarks();
            for (size_t i = 0; i < lms.size(); ++i)
                if (lms[i].id == id) return (int)i;
            return -1;
        }
    }

    bool loadProjectState(const std::string& file, ProjectState& state, std::string* error)
    {
        std::ifstream in(file.c_str(), std::ios::in | std::ios::binary);
        if (!in) { if (error) *error = "Cannot open project " + file; return false; }
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        picojson::value parsed;
        std::string parseError = picojson::parse(parsed, text);
        if (!parseError.empty() || !parsed.is<picojson::object>())
        {
            if (error) *error = "Invalid project JSON: " + parseError; return false;
        }
        const picojson::object& root = parsed.get<picojson::object>();

        // Body section (compatible with M2 project files).
        state.body.reset(); state.body.seed = 1; state.body.selected = 0;
        std::string preset; double seedValue = 1.0, selectedValue = 0.0;
        if (readStr(root, "preset", preset)) state.body.preset = preset;
        if (readNum(root, "seed", seedValue)) state.body.seed = (unsigned int)std::max(1.0, seedValue);
        if (readNum(root, "selected", selectedValue))
            state.body.selected = std::max(0, std::min((int)BodyParameters::definitions().size() - 1,
                                                       (int)selectedValue));
        const picojson::object* bodyValues = NULL;
        if (readObj(root, "values", bodyValues))
        {
            for (int i = 0; i < (int)BodyParameters::definitions().size(); ++i)
            {
                double v = 0.0;
                if (readNum(*bodyValues, BodyParameters::definitions()[(size_t)i].id.c_str(), v))
                    state.body.setValue(i, (float)v);
            }
        }
        picojson::object::const_iterator bodyBlendIt = root.find("blend");
        if (bodyBlendIt != root.end() && bodyBlendIt->second.is<picojson::array>())
        {
            const picojson::array& arr = bodyBlendIt->second.get<picojson::array>();
            for (size_t i = 0; i < arr.size() && i < 3; ++i)
            {
                if (!arr[i].is<picojson::object>()) continue;
                const picojson::object& o = arr[i].get<picojson::object>();
                std::string name; double weight = 1.0;
                if (readStr(o, "preset", name) && readNum(o, "weight", weight))
                    state.body.blend.push_back(std::make_pair(name, (float)weight));
            }
        }

        // Face section (optional for M2 files).
        state.face.reset(); state.face.selected = 0;
        state.sculpt.clearAll(); state.sculpt.symmetry = true; state.sculpt.smoothing = 0.0f;
        state.expressionPreset = "neutral";
        const picojson::object* faceObj = NULL;
        if (readObj(root, "face", faceObj))
        {
            std::string facePreset, expression;
            double faceSelected = 0.0;
            if (readStr(*faceObj, "preset", facePreset)) state.face.preset = facePreset;
            if (readNum(*faceObj, "selected", faceSelected))
                state.face.selected = std::max(0, std::min((int)faceSliderDefs().size() - 1,
                                                           (int)faceSelected));
            const picojson::object* fv = NULL;
            if (readObj(*faceObj, "values", fv))
            {
                for (int i = 0; i < (int)faceSliderDefs().size(); ++i)
                {
                    double v = 0.0;
                    if (readNum(*fv, faceSliderDefs()[(size_t)i].id.c_str(), v))
                        state.face.setValue(i, (float)v);
                }
            }
            picojson::object::const_iterator blendIt = faceObj->find("blend");
            if (blendIt != faceObj->end() && blendIt->second.is<picojson::array>())
            {
                const picojson::array& arr = blendIt->second.get<picojson::array>();
                for (size_t i = 0; i < arr.size() && i < 3; ++i)
                {
                    if (!arr[i].is<picojson::object>()) continue;
                    const picojson::object& o = arr[i].get<picojson::object>();
                    std::string name; double weight = 1.0;
                    if (readStr(o, "preset", name) && readNum(o, "weight", weight))
                        state.face.blend.push_back(std::make_pair(name, (float)weight));
                }
            }
            if (readStr(*faceObj, "expression", expression)) state.expressionPreset = expression;
            const picojson::object* sculptObj = NULL;
            if (readObj(*faceObj, "sculpt", sculptObj))
            {
                bool symmetry = true; double smoothing = 0.0;
                if (readBool(*sculptObj, "symmetry", symmetry)) state.sculpt.symmetry = symmetry;
                if (readNum(*sculptObj, "smoothing", smoothing))
                    state.sculpt.smoothing = std::max(0.0f, std::min(1.0f, (float)smoothing));
                state.sculpt.ensureSize();
                picojson::object::const_iterator offIt = sculptObj->find("landmarkOffsets");
                if (offIt != sculptObj->end() && offIt->second.is<picojson::array>())
                {
                    const picojson::array& arr = offIt->second.get<picojson::array>();
                    for (size_t i = 0; i < arr.size(); ++i)
                    {
                        if (!arr[i].is<picojson::object>()) continue;
                        const picojson::object& o = arr[i].get<picojson::object>();
                        std::string id; osg::Vec3 offset;
                        if (!readStr(o, "id", id) || !readVec3Key(o, "offset", offset)) continue;
                        int idx = findLandmarkIndex(id);
                        if (idx >= 0) state.sculpt.landmarkOffsetsM[(size_t)idx] = offset;
                    }
                }
                picojson::object::const_iterator pinIt = sculptObj->find("pins");
                if (pinIt != sculptObj->end() && pinIt->second.is<picojson::array>())
                {
                    const picojson::array& arr = pinIt->second.get<picojson::array>();
                    for (size_t i = 0; i < arr.size(); ++i)
                    {
                        if (!arr[i].is<std::string>()) continue;
                        int idx = findLandmarkIndex(arr[i].get<std::string>());
                        if (idx >= 0) state.sculpt.pinned[(size_t)idx] = 1;
                    }
                }
                picojson::object::const_iterator precIt = sculptObj->find("precision");
                if (precIt != sculptObj->end() && precIt->second.is<picojson::array>())
                {
                    const picojson::array& arr = precIt->second.get<picojson::array>();
                    for (size_t i = 0; i < arr.size(); ++i)
                    {
                        if (!arr[i].is<picojson::object>()) continue;
                        const picojson::object& o = arr[i].get<picojson::object>();
                        PrecisionEdit e; double radius = 2.0; bool mirror = true;
                        if (!readVec3Key(o, "center", e.centerCm) ||
                            !readVec3Key(o, "delta", e.deltaM)) continue;
                        if (readNum(o, "radius", radius)) e.radiusCm = (float)radius;
                        if (readBool(o, "mirror", mirror)) e.mirror = mirror;
                        state.sculpt.precisionEdits.push_back(e);
                    }
                }
            }
        }
        return true;
    }

    void computeProjectExpressionWeights(const ProjectState& state, std::vector<float>& weights)
    {
        weights.assign(72, 0.0f);
        const FaceExpressionDef* def = findFaceExpression(state.expressionPreset);
        if (def) weights = def->weights;
    }

    bool saveProjectState(const std::string& file, const ProjectState& state, std::string* error)
    {
        picojson::object root, bodyValues;
        root["version"] = picojson::value(2.0);
        root["preset"] = picojson::value(state.body.preset);
        root["seed"] = picojson::value((double)state.body.seed);
        root["selected"] = picojson::value((double)state.body.selected);
        for (size_t i = 0; i < BodyParameters::definitions().size() && i < state.body.values.size(); ++i)
            bodyValues[BodyParameters::definitions()[i].id] = picojson::value((double)state.body.values[i]);
        root["values"] = picojson::value(bodyValues);
        picojson::array bodyBlendArr;
        for (size_t i = 0; i < state.body.blend.size(); ++i)
        {
            picojson::object b;
            b["preset"] = picojson::value(state.body.blend[i].first);
            b["weight"] = picojson::value((double)state.body.blend[i].second);
            bodyBlendArr.push_back(picojson::value(b));
        }
        root["blend"] = picojson::value(bodyBlendArr);

        picojson::object faceObj, faceValues;
        faceObj["preset"] = picojson::value(state.face.preset);
        faceObj["selected"] = picojson::value((double)state.face.selected);
        faceObj["expression"] = picojson::value(state.expressionPreset);
        for (size_t i = 0; i < faceSliderDefs().size() && i < state.face.values.size(); ++i)
            faceValues[faceSliderDefs()[i].id] = picojson::value((double)state.face.values[i]);
        faceObj["values"] = picojson::value(faceValues);
        picojson::array blendArr;
        for (size_t i = 0; i < state.face.blend.size(); ++i)
        {
            picojson::object b;
            b["preset"] = picojson::value(state.face.blend[i].first);
            b["weight"] = picojson::value((double)state.face.blend[i].second);
            blendArr.push_back(picojson::value(b));
        }
        faceObj["blend"] = picojson::value(blendArr);

        picojson::object sculptObj;
        sculptObj["symmetry"] = picojson::value(state.sculpt.symmetry);
        sculptObj["smoothing"] = picojson::value((double)state.sculpt.smoothing);
        picojson::array offsetsArr, pinsArr, precArr;
        const std::vector<FaceLandmarkDef>& lms = faceLandmarks();
        for (size_t i = 0; i < lms.size() && i < state.sculpt.landmarkOffsetsM.size(); ++i)
        {
            const osg::Vec3& off = state.sculpt.landmarkOffsetsM[i];
            if (off.length2() > 1e-14f)
            {
                picojson::object o;
                o["id"] = picojson::value(lms[i].id);
                o["offset"] = vec3Value(off);
                offsetsArr.push_back(picojson::value(o));
            }
            if (i < state.sculpt.pinned.size() && state.sculpt.pinned[i])
                pinsArr.push_back(picojson::value(lms[i].id));
        }
        sculptObj["landmarkOffsets"] = picojson::value(offsetsArr);
        sculptObj["pins"] = picojson::value(pinsArr);
        for (size_t i = 0; i < state.sculpt.precisionEdits.size(); ++i)
        {
            const PrecisionEdit& e = state.sculpt.precisionEdits[i];
            picojson::object o;
            o["center"] = vec3Value(e.centerCm);
            o["delta"] = vec3Value(e.deltaM);
            o["radius"] = picojson::value((double)e.radiusCm);
            o["mirror"] = picojson::value(e.mirror);
            precArr.push_back(picojson::value(o));
        }
        sculptObj["precision"] = picojson::value(precArr);
        faceObj["sculpt"] = picojson::value(sculptObj);
        root["face"] = picojson::value(faceObj);

        std::ofstream out(file.c_str(), std::ios::out | std::ios::binary | std::ios::trunc);
        if (!out) { if (error) *error = "Cannot write project " + file; return false; }
        out << picojson::value(root).serialize(true) << "\n";
        if (!out.good()) { if (error) *error = "Failed writing project " + file; return false; }
        return true;
    }
}
