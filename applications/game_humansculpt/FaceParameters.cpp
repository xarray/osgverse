#include "FaceParameters.h"
#include <3rdparty/picojson.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>

namespace humansculpt
{
    namespace
    {
        struct FaceConfig
        {
            std::vector<FaceSliderDef> sliders;
            std::vector<std::string> presetOrder;
            std::map<std::string, std::map<std::string, float> > presets;
            std::vector<std::string> expressionNames, expressionOrder;
            std::map<std::string, std::vector<float> > expressions;
            std::vector<FaceExpressionDef> expressionDefs;
            std::vector<FaceLandmarkDef> landmarks;
            bool configLoaded, landmarksLoaded;
            FaceConfig() : configLoaded(false), landmarksLoaded(false) {}
        };

        FaceConfig& config()
        {
            static FaceConfig c; return c;
        }

        const char* kDefaultPresetOrder[] = {
            "neutral", "soft", "sharp", "round", "mature", "delicate"
        };

        bool readNumber(const picojson::object& o, const char* key, double& out)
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

        bool readString(const picojson::object& o, const char* key, std::string& out)
        {
            picojson::object::const_iterator it = o.find(key);
            if (it == o.end() || !it->second.is<std::string>()) return false;
            out = it->second.get<std::string>(); return true;
        }

        bool readObject(const picojson::object& o, const char* key, const picojson::object*& out)
        {
            picojson::object::const_iterator it = o.find(key);
            if (it == o.end() || !it->second.is<picojson::object>()) return false;
            out = &it->second.get<picojson::object>(); return true;
        }

        bool readArray3(const picojson::object& o, const char* key, osg::Vec3& out)
        {
            picojson::object::const_iterator it = o.find(key);
            if (it == o.end()) return false;
            if (it->second.is<double>())
            {
                float v = (float)it->second.get<double>(); out.set(v, v, v); return true;
            }
            if (!it->second.is<picojson::array>()) return false;
            const picojson::array& arr = it->second.get<picojson::array>();
            if (arr.size() != 3) return false;
            out.set((float)arr[0].get<double>(), (float)arr[1].get<double>(),
                    (float)arr[2].get<double>());
            return true;
        }

        bool readArray3(const picojson::value& v, osg::Vec3& out)
        {
            if (!v.is<picojson::array>()) return false;
            const picojson::array& arr = v.get<picojson::array>();
            if (arr.size() != 3) return false;
            out.set((float)arr[0].get<double>(), (float)arr[1].get<double>(),
                    (float)arr[2].get<double>());
            return true;
        }

        std::map<std::string, std::map<std::string, float> > builtinPresets()
        {
            std::map<std::string, std::map<std::string, float> > p;
            p["neutral"] = {};
            return p;
        }

        std::vector<std::string> defaultPresetOrder()
        {
            return std::vector<std::string>(kDefaultPresetOrder,
                kDefaultPresetOrder + sizeof(kDefaultPresetOrder) / sizeof(kDefaultPresetOrder[0]));
        }
    }

    bool loadFaceConfig(const std::string& file, std::string* error)
    {
        std::ifstream in(file.c_str(), std::ios::in | std::ios::binary);
        if (!in) { if (error) *error = "Cannot open " + file; return false; }
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        picojson::value parsed;
        std::string parseError = picojson::parse(parsed, text);
        if (!parseError.empty() || !parsed.is<picojson::object>())
        {
            if (error) *error = "Invalid JSON in " + file + ": " + parseError;
            return false;
        }
        const picojson::object& root = parsed.get<picojson::object>();
        FaceConfig fresh;
        fresh.configLoaded = true;

        picojson::object::const_iterator orderIt = root.find("presetOrder");
        if (orderIt != root.end() && orderIt->second.is<picojson::array>())
        {
            const picojson::array& arr = orderIt->second.get<picojson::array>();
            for (size_t i = 0; i < arr.size(); ++i)
                if (arr[i].is<std::string>()) fresh.presetOrder.push_back(arr[i].get<std::string>());
        }
        if (fresh.presetOrder.empty()) fresh.presetOrder = defaultPresetOrder();

        const picojson::object* presetsObj = NULL;
        if (readObject(root, "presets", presetsObj))
        {
            for (picojson::object::const_iterator it = presetsObj->begin(); it != presetsObj->end(); ++it)
            {
                if (!it->second.is<picojson::object>()) continue;
                const picojson::object& row = it->second.get<picojson::object>();
                std::map<std::string, float>& dest = fresh.presets[it->first];
                for (picojson::object::const_iterator v = row.begin(); v != row.end(); ++v)
                    if (v->second.is<double>()) dest[v->first] = (float)v->second.get<double>();
            }
        }
        if (fresh.presets.empty()) fresh.presets = builtinPresets();

        picojson::object::const_iterator slidersIt = root.find("sliders");
        if (slidersIt == root.end() || !slidersIt->second.is<picojson::array>())
        {
            if (error) *error = "Missing sliders array in " + file;
            return false;
        }
        const picojson::array& sliders = slidersIt->second.get<picojson::array>();
        for (size_t i = 0; i < sliders.size(); ++i)
        {
            if (!sliders[i].is<picojson::object>()) continue;
            const picojson::object& s = sliders[i].get<picojson::object>();
            FaceSliderDef d;
            if (!readString(s, "id", d.id)) continue;
            readString(s, "label", d.label);
            readString(s, "group", d.group);
            double v = 0.0;
            if (readNumber(s, "min", v)) d.minValue = (float)v;
            if (readNumber(s, "max", v)) d.maxValue = (float)v;
            if (readNumber(s, "default", v)) d.defaultValue = (float)v;
            if (readNumber(s, "step", v)) d.step = (float)v;
            picojson::object::const_iterator opsIt = s.find("ops");
            if (opsIt != s.end() && opsIt->second.is<picojson::array>())
            {
                const picojson::array& ops = opsIt->second.get<picojson::array>();
                for (size_t k = 0; k < ops.size(); ++k)
                {
                    if (!ops[k].is<picojson::object>()) continue;
                    const picojson::object& o = ops[k].get<picojson::object>();
                    FaceOp op;
                    if (!readArray3(o, "center", op.centerCm) || !readArray3(o, "radii", op.radiiCm))
                        continue;
                    readArray3(o, "translate", op.translateMm);
                    readArray3(o, "rotate", op.rotateDeg);
                    readArray3(o, "scale", op.scaleFrac);
                    bool mirror = (std::fabs(op.centerCm.x()) > 1e-4f);
                    readBool(o, "mirror", mirror);
                    op.mirror = mirror;
                    d.ops.push_back(op);
                }
            }
            fresh.sliders.push_back(d);
        }

        picojson::object::const_iterator namesIt = root.find("expressionNames");
        if (namesIt != root.end() && namesIt->second.is<picojson::array>())
        {
            const picojson::array& arr = namesIt->second.get<picojson::array>();
            for (size_t i = 0; i < arr.size(); ++i)
                if (arr[i].is<std::string>()) fresh.expressionNames.push_back(arr[i].get<std::string>());
        }
        std::map<std::string, int> nameIndex;
        for (size_t i = 0; i < fresh.expressionNames.size(); ++i)
            nameIndex[fresh.expressionNames[i]] = (int)i;

        picojson::object::const_iterator order2 = root.find("expressionOrder");
        if (order2 != root.end() && order2->second.is<picojson::array>())
        {
            const picojson::array& arr = order2->second.get<picojson::array>();
            for (size_t i = 0; i < arr.size(); ++i)
                if (arr[i].is<std::string>()) fresh.expressionOrder.push_back(arr[i].get<std::string>());
        }
        const picojson::object* exprObj = NULL;
        if (readObject(root, "expressions", exprObj))
        {
            for (size_t i = 0; i < fresh.expressionOrder.size(); ++i)
            {
                const std::string& id = fresh.expressionOrder[i];
                picojson::object::const_iterator eit = exprObj->find(id);
                FaceExpressionDef def; def.id = id;
                def.weights.assign(72, 0.0f);
                if (eit != exprObj->end() && eit->second.is<picojson::object>())
                {
                    const picojson::object& row = eit->second.get<picojson::object>();
                    for (picojson::object::const_iterator w = row.begin(); w != row.end(); ++w)
                    {
                        if (!w->second.is<double>()) continue;
                        std::map<std::string, int>::const_iterator found = nameIndex.find(w->first);
                        if (found == nameIndex.end()) continue;
                        int idx = found->second;
                        if (idx >= 0 && idx < 72)
                            def.weights[(size_t)idx] = (float)w->second.get<double>();
                    }
                }
                fresh.expressionDefs.push_back(def);
            }
        }

        config() = fresh;
        return true;
    }

    bool loadFaceLandmarks(const std::string& file, std::string* error)
    {
        std::ifstream in(file.c_str(), std::ios::in | std::ios::binary);
        if (!in) { if (error) *error = "Cannot open " + file; return false; }
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        picojson::value parsed;
        std::string parseError = picojson::parse(parsed, text);
        if (!parseError.empty() || !parsed.is<picojson::object>())
        {
            if (error) *error = "Invalid JSON in " + file + ": " + parseError;
            return false;
        }
        const picojson::object& root = parsed.get<picojson::object>();
        picojson::object::const_iterator it = root.find("landmarks");
        if (it == root.end() || !it->second.is<picojson::array>())
        {
            if (error) *error = "Missing landmarks array in " + file;
            return false;
        }
        std::vector<FaceLandmarkDef> result;
        const picojson::array& arr = it->second.get<picojson::array>();
        for (size_t i = 0; i < arr.size(); ++i)
        {
            if (!arr[i].is<picojson::object>()) continue;
            const picojson::object& o = arr[i].get<picojson::object>();
            FaceLandmarkDef d;
            if (!readString(o, "id", d.id)) continue;
            readString(o, "label", d.label);
            readString(o, "region", d.region);
            double v = 0.0;
            if (readNumber(o, "vertex", v)) d.vertex = (int)v;
            if (readNumber(o, "mirror", v)) d.mirror = (int)v;
            if (readNumber(o, "radiusCm", v)) d.radiusCm = (float)v;
            osg::Vec3 base;
            if (readArray3(o, "baseCm", base)) d.baseCm = base;
            if (d.vertex >= 0) result.push_back(d);
        }
        FaceConfig& c = config();
        c.landmarks = result;
        c.landmarksLoaded = true;
        return true;
    }

    const std::vector<FaceSliderDef>& faceSliderDefs() { return config().sliders; }
    const std::vector<FaceLandmarkDef>& faceLandmarks() { return config().landmarks; }
    const std::vector<std::string>& facePresetNames()
    {
        FaceConfig& c = config();
        if (!c.presetOrder.empty()) return c.presetOrder;
        static const std::vector<std::string> defaults = defaultPresetOrder();
        return defaults;
    }
    const std::vector<FaceExpressionDef>& faceExpressionDefs() { return config().expressionDefs; }
    const std::vector<std::string>& faceExpressionNames() { return config().expressionNames; }
    const FaceExpressionDef* findFaceExpression(const std::string& id)
    {
        const std::vector<FaceExpressionDef>& defs = config().expressionDefs;
        for (size_t i = 0; i < defs.size(); ++i)
            if (defs[i].id == id) return &defs[i];
        return NULL;
    }

    FaceParameters::FaceParameters() : preset("neutral"), selected(0)
    {
        const std::vector<FaceSliderDef>& defs = faceSliderDefs();
        values.resize(defs.size());
        for (size_t i = 0; i < defs.size(); ++i) values[i] = defs[i].defaultValue;
    }

    int FaceParameters::findSlider(const std::string& id) const
    {
        const std::vector<FaceSliderDef>& defs = faceSliderDefs();
        for (size_t i = 0; i < defs.size(); ++i)
            if (defs[i].id == id) return (int)i;
        return -1;
    }

    float FaceParameters::get(const std::string& id) const
    {
        int idx = findSlider(id);
        return (idx >= 0 && idx < (int)values.size()) ? values[(size_t)idx] : 0.0f;
    }

    bool FaceParameters::set(const std::string& id, float value)
    {
        int idx = findSlider(id);
        if (idx < 0) return false;
        setValue(idx, value); return true;
    }

    void FaceParameters::setValue(int index, float value)
    {
        const std::vector<FaceSliderDef>& defs = faceSliderDefs();
        if (index < 0 || index >= (int)defs.size() || index >= (int)values.size()) return;
        values[(size_t)index] = std::max(defs[(size_t)index].minValue,
            std::min(defs[(size_t)index].maxValue, value));
    }

    void FaceParameters::reset()
    {
        const std::vector<FaceSliderDef>& defs = faceSliderDefs();
        values.resize(defs.size());
        for (size_t i = 0; i < defs.size(); ++i) values[i] = defs[i].defaultValue;
        preset = "neutral";
        blend.clear();
    }

    bool FaceParameters::applyPreset(const std::string& name)
    {
        FaceConfig& c = config();
        std::map<std::string, std::map<std::string, float> >::const_iterator it = c.presets.find(name);
        if (it == c.presets.end()) return false;
        reset();
        for (std::map<std::string, float>::const_iterator v = it->second.begin(); v != it->second.end(); ++v)
            set(v->first, v->second);
        preset = name; blend.clear();
        return true;
    }

    bool FaceParameters::applyBlend(const std::vector<std::pair<std::string, float> >& slots)
    {
        if (slots.empty() || slots.size() > 3) return false;
        FaceConfig& c = config();
        float sum = 0.0f;
        for (size_t i = 0; i < slots.size(); ++i)
        {
            if (c.presets.find(slots[i].first) == c.presets.end()) return false;
            sum += std::max(0.0f, slots[i].second);
        }
        if (sum <= 1e-6f) return false;
        reset();
        std::vector<float> accum(values.size(), 0.0f);
        for (size_t i = 0; i < slots.size(); ++i)
        {
            const std::map<std::string, float>& row = c.presets[slots[i].first];
            float w = std::max(0.0f, slots[i].second) / sum;
            for (std::map<std::string, float>::const_iterator v = row.begin(); v != row.end(); ++v)
            {
                int idx = findSlider(v->first);
                if (idx >= 0 && idx < (int)accum.size()) accum[(size_t)idx] += v->second * w;
            }
        }
        for (size_t i = 0; i < accum.size(); ++i) setValue((int)i, accum[i]);
        preset = "blend"; blend = slots;
        return true;
    }

    bool FaceParameters::sameValues(const FaceParameters& other) const
    {
        return values == other.values;
    }

    FaceSculptState::FaceSculptState() : symmetry(true), smoothing(0.0f) { ensureSize(); }

    void FaceSculptState::ensureSize()
    {
        size_t n = faceLandmarks().size();
        if (landmarkOffsetsM.size() != n)
        {
            landmarkOffsetsM.resize(n, osg::Vec3(0.0f, 0.0f, 0.0f));
            pinned.resize(n, 0);
        }
    }

    bool FaceSculptState::same(const FaceSculptState& other) const
    {
        if (symmetry != other.symmetry || smoothing != other.smoothing) return false;
        if (landmarkOffsetsM != other.landmarkOffsetsM || pinned != other.pinned) return false;
        if (precisionEdits.size() != other.precisionEdits.size()) return false;
        for (size_t i = 0; i < precisionEdits.size(); ++i)
        {
            const PrecisionEdit& a = precisionEdits[i]; const PrecisionEdit& b = other.precisionEdits[i];
            if (a.centerCm != b.centerCm || a.deltaM != b.deltaM ||
                a.radiusCm != b.radiusCm || a.mirror != b.mirror) return false;
        }
        return true;
    }

    int FaceSculptState::mirrorOf(int landmarkIndex) const
    {
        const std::vector<FaceLandmarkDef>& lms = faceLandmarks();
        if (landmarkIndex < 0 || landmarkIndex >= (int)lms.size()) return landmarkIndex;
        int m = lms[(size_t)landmarkIndex].mirror;
        return (m >= 0 && m < (int)lms.size()) ? m : landmarkIndex;
    }

    void FaceSculptState::addLandmarkOffset(int landmarkIndex, const osg::Vec3& deltaM, bool applySymmetry)
    {
        ensureSize();
        if (landmarkIndex < 0 || landmarkIndex >= (int)landmarkOffsetsM.size()) return;
        if (pinned[(size_t)landmarkIndex]) return;
        int mirror = mirrorOf(landmarkIndex);
        if (applySymmetry && mirror == landmarkIndex)
        {
            landmarkOffsetsM[(size_t)landmarkIndex] += osg::Vec3(0.0f, deltaM.y(), deltaM.z());
            landmarkOffsetsM[(size_t)landmarkIndex].x() = 0.0f;
            return;
        }
        landmarkOffsetsM[(size_t)landmarkIndex] += deltaM;
        if (applySymmetry && mirror >= 0 && mirror < (int)landmarkOffsetsM.size() &&
            mirror != landmarkIndex && !pinned[(size_t)mirror])
        {
            const osg::Vec3& v = landmarkOffsetsM[(size_t)landmarkIndex];
            landmarkOffsetsM[(size_t)mirror] = osg::Vec3(-v.x(), v.y(), v.z());
        }
    }

    void FaceSculptState::clearLandmark(int landmarkIndex)
    {
        ensureSize();
        if (landmarkIndex < 0 || landmarkIndex >= (int)landmarkOffsetsM.size()) return;
        landmarkOffsetsM[(size_t)landmarkIndex].set(0.0f, 0.0f, 0.0f);
        pinned[(size_t)landmarkIndex] = 0;
        int mirror = mirrorOf(landmarkIndex);
        if (mirror != landmarkIndex && mirror >= 0 && mirror < (int)landmarkOffsetsM.size())
        {
            landmarkOffsetsM[(size_t)mirror].set(0.0f, 0.0f, 0.0f);
            pinned[(size_t)mirror] = 0;
        }
    }

    void FaceSculptState::clearAll()
    {
        ensureSize();
        for (size_t i = 0; i < landmarkOffsetsM.size(); ++i)
            landmarkOffsetsM[i].set(0.0f, 0.0f, 0.0f);
        for (size_t i = 0; i < pinned.size(); ++i) pinned[i] = 0;
        precisionEdits.clear();
        smoothing = 0.0f;
    }
}
