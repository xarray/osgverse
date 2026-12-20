#include "BodyParameters.h"
#include <3rdparty/picojson.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>

namespace humansculpt
{
    namespace
    {
        std::vector<BodySliderDef> makeDefinitions()
        {
            std::vector<BodySliderDef> defs;
            struct Row { const char* id; const char* label; const char* group; };
            const Row rows[] = {
                { "height", "Height", "Body" },
                { "frame", "Frame", "Body" },
                { "fullness", "Fullness", "Body" },
                { "muscle", "Muscle", "Body" },
                { "shoulders", "Shoulder width", "Torso" },
                { "chest", "Chest width", "Torso" },
                { "bust", "Bust", "Torso" },
                { "waist", "Waist", "Torso" },
                { "hips", "Hip width", "Torso" },
                { "seat", "Seat", "Torso" },
                { "depth", "Torso depth", "Torso" },
                { "torsoLength", "Torso length", "Torso" },
                { "legLength", "Leg length", "Legs" },
                { "thighLength", "Thigh length", "Legs" },
                { "thighs", "Thighs", "Legs" },
                { "knees", "Knees", "Legs" },
                { "calves", "Calves", "Legs" },
                { "ankles", "Ankles", "Legs" },
                { "footLength", "Foot length", "Legs" },
                { "footWidth", "Foot width", "Legs" },
                { "arch", "Arch", "Legs" },
                { "armLength", "Arm length", "Arms" },
                { "upperArms", "Upper arms", "Arms" },
                { "forearms", "Forearms", "Arms" },
                { "wrists", "Wrists", "Arms" },
                { "handSize", "Hand size", "Arms" },
                { "neckLength", "Neck length", "Head" },
                { "neckWidth", "Neck width", "Head" },
                { "headSize", "Head size", "Head" },
            };
            for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i)
            {
                BodySliderDef d;
                d.id = rows[i].id; d.label = rows[i].label; d.group = rows[i].group;
                d.minValue = -100.0f; d.maxValue = 100.0f; d.defaultValue = 0.0f;
                d.step = 1.0f; d.directIdentity = -1;
                if (d.id == "height")
                {
                    d.minValue = 145.0f; d.maxValue = 210.0f; d.defaultValue = 173.0f;
                    d.step = 1.0f;
                }
                defs.push_back(d);
            }
            const int remapped[] = {
                13, 14, 15, 16, 17, 18, 19,
                25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39,
                41, 42, 43, 44
            };
            for (size_t i = 0; i < sizeof(remapped) / sizeof(remapped[0]); ++i)
            {
                int k = remapped[i];
                BodySliderDef d;
                std::ostringstream id; id << "identity_" << k;
                std::ostringstream label;
                const char* prefix = (k < 20) ? "Body detail " : ((k < 40) ? "Head detail " : "Hand detail ");
                label << prefix << k;
                d.id = id.str(); d.label = label.str(); d.group = "Detail";
                d.minValue = -200.0f; d.maxValue = 200.0f; d.defaultValue = 0.0f;
                d.step = 1.0f; d.directIdentity = k;
                defs.push_back(d);
            }
            return defs;
        }

        const std::vector<std::string>& builtinPresetNames()
        {
            static const std::vector<std::string> names = {
                "neutral", "slim", "athletic", "curvy", "heavy", "anime"
            };
            return names;
        }

        std::map<std::string, std::map<std::string, float> > makeBuiltinPresets()
        {
            std::map<std::string, std::map<std::string, float> > presets;
            presets["neutral"] = {};
            presets["slim"] = {
                { "height", 170.0f }, { "frame", -20.0f }, { "fullness", -45.0f },
                { "muscle", -15.0f }, { "shoulders", -20.0f }, { "bust", -15.0f },
                { "waist", -25.0f }, { "hips", -15.0f }, { "seat", -15.0f },
                { "thighs", -25.0f }, { "calves", -15.0f }, { "upperArms", -15.0f },
                { "forearms", -10.0f }
            };
            presets["athletic"] = {
                { "height", 178.0f }, { "frame", 25.0f }, { "fullness", 20.0f },
                { "muscle", 65.0f }, { "shoulders", 35.0f }, { "chest", 25.0f },
                { "bust", -5.0f }, { "waist", -15.0f }, { "seat", 15.0f },
                { "upperArms", 40.0f }, { "forearms", 25.0f }, { "thighs", 35.0f },
                { "calves", 25.0f }
            };
            presets["curvy"] = {
                { "height", 170.0f }, { "frame", 10.0f }, { "fullness", 35.0f },
                { "bust", 55.0f }, { "waist", -20.0f }, { "hips", 45.0f },
                { "seat", 45.0f }, { "thighs", 35.0f }, { "calves", 15.0f },
                { "upperArms", 10.0f }
            };
            presets["heavy"] = {
                { "height", 174.0f }, { "frame", 25.0f }, { "fullness", 75.0f },
                { "muscle", 10.0f }, { "chest", 25.0f }, { "bust", 20.0f },
                { "waist", 45.0f }, { "hips", 35.0f }, { "seat", 35.0f },
                { "thighs", 45.0f }, { "calves", 30.0f }, { "upperArms", 30.0f },
                { "forearms", 20.0f }
            };
            presets["anime"] = {
                { "height", 162.0f }, { "frame", -30.0f }, { "fullness", -15.0f },
                { "muscle", -15.0f }, { "shoulders", -35.0f }, { "waist", -25.0f },
                { "hips", -10.0f }, { "legLength", 25.0f }, { "thighs", -15.0f },
                { "armLength", -10.0f }, { "handSize", -15.0f }, { "neckLength", -20.0f },
                { "neckWidth", -30.0f }, { "headSize", 55.0f }
            };
            return presets;
        }

        std::map<std::string, std::map<std::string, float> >& presetTable()
        {
            static std::map<std::string, std::map<std::string, float> > table = makeBuiltinPresets();
            return table;
        }

        bool readNumber(const picojson::object& obj, const char* key, double& out)
        {
            picojson::object::const_iterator it = obj.find(key);
            if (it == obj.end() || !it->second.is<double>()) return false;
            out = it->second.get<double>(); return true;
        }

        bool readObject(const picojson::object& obj, const char* key, const picojson::object*& out)
        {
            picojson::object::const_iterator it = obj.find(key);
            if (it == obj.end() || !it->second.is<picojson::object>()) return false;
            out = &it->second.get<picojson::object>(); return true;
        }

        bool readString(const picojson::object& obj, const char* key, std::string& out)
        {
            picojson::object::const_iterator it = obj.find(key);
            if (it == obj.end() || !it->second.is<std::string>()) return false;
            out = it->second.get<std::string>(); return true;
        }
    }

    const std::vector<BodySliderDef>& BodyParameters::definitions()
    {
        static const std::vector<BodySliderDef> defs = makeDefinitions();
        return defs;
    }

    const std::vector<std::string>& BodyParameters::presetNames()
    {
        return builtinPresetNames();
    }

    BodyParameters::BodyParameters() : seed(1), selected(0)
    {
        const std::vector<BodySliderDef>& defs = definitions();
        values.resize(defs.size());
        for (size_t i = 0; i < defs.size(); ++i) values[i] = defs[i].defaultValue;
        preset = "neutral";
    }

    int BodyParameters::findSlider(const std::string& id) const
    {
        const std::vector<BodySliderDef>& defs = definitions();
        for (size_t i = 0; i < defs.size(); ++i)
            if (defs[i].id == id) return (int)i;
        return -1;
    }

    float BodyParameters::get(const std::string& id) const
    {
        int index = findSlider(id);
        if (index < 0 || index >= (int)values.size()) return 0.0f;
        return values[(size_t)index];
    }

    bool BodyParameters::set(const std::string& id, float value)
    {
        int index = findSlider(id);
        if (index < 0) return false;
        setValue(index, value); return true;
    }

    void BodyParameters::setValue(int index, float value)
    {
        const std::vector<BodySliderDef>& defs = definitions();
        if (index < 0 || index >= (int)defs.size() || index >= (int)values.size()) return;
        values[(size_t)index] = std::max(defs[(size_t)index].minValue,
                                         std::min(defs[(size_t)index].maxValue, value));
    }

    void BodyParameters::reset()
    {
        const std::vector<BodySliderDef>& defs = definitions();
        values.resize(defs.size());
        for (size_t i = 0; i < defs.size(); ++i) values[i] = defs[i].defaultValue;
        preset = "neutral";
        blend.clear();
    }

    bool BodyParameters::applyPreset(const std::string& name)
    {
        std::map<std::string, std::map<std::string, float> >& table = presetTable();
        std::map<std::string, std::map<std::string, float> >::const_iterator it = table.find(name);
        if (it == table.end()) return false;
        reset();
        for (std::map<std::string, float>::const_iterator v = it->second.begin();
             v != it->second.end(); ++v)
            set(v->first, v->second);
        preset = name; blend.clear();
        return true;
    }

    bool BodyParameters::applyBlend(const std::vector<std::pair<std::string, float> >& slots)
    {
        if (slots.empty() || slots.size() > 3) return false;
        std::map<std::string, std::map<std::string, float> >& table = presetTable();
        float sum = 0.0f;
        for (size_t i = 0; i < slots.size(); ++i)
        {
            if (table.find(slots[i].first) == table.end()) return false;
            sum += std::max(0.0f, slots[i].second);
        }
        if (sum <= 1e-6f) return false;
        reset();
        std::vector<float> accum(values.size(), 0.0f);
        for (size_t i = 0; i < slots.size(); ++i)
        {
            const std::map<std::string, float>& row = table[slots[i].first];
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

    bool BodyParameters::loadConfig(const std::string& file, std::string* error)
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
        const picojson::object* presets = NULL;
        if (!readObject(root, "presets", presets))
        {
            if (error) *error = "Missing presets object in " + file;
            return false;
        }
        std::map<std::string, std::map<std::string, float> >& table = presetTable();
        for (picojson::object::const_iterator it = presets->begin(); it != presets->end(); ++it)
        {
            if (!it->second.is<picojson::object>()) continue;
            const picojson::object& row = it->second.get<picojson::object>();
            std::map<std::string, float>& dest = table[it->first];
            for (picojson::object::const_iterator v = row.begin(); v != row.end(); ++v)
                if (v->second.is<double>()) dest[v->first] = (float)v->second.get<double>();
        }
        return true;
    }

    bool BodyParameters::loadProject(const std::string& file, std::string* error)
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
        reset();
        const picojson::object* valuesObj = NULL;
        if (readObject(root, "values", valuesObj))
        {
            for (int i = 0; i < (int)definitions().size(); ++i)
            {
                double v = 0.0;
                if (readNumber(*valuesObj, definitions()[(size_t)i].id.c_str(), v))
                    setValue(i, (float)v);
            }
        }
        std::string presetName; double seedValue = 1.0, selectedValue = 0.0;
        if (readString(root, "preset", presetName)) preset = presetName;
        if (readNumber(root, "seed", seedValue)) seed = (unsigned int)std::max(1.0, seedValue);
        if (readNumber(root, "selected", selectedValue))
            selected = std::max(0, std::min((int)definitions().size() - 1, (int)selectedValue));
        return true;
    }

    bool BodyParameters::saveProject(const std::string& file, std::string* error) const
    {
        picojson::object root, valuesObj;
        root["version"] = picojson::value(1.0);
        root["preset"] = picojson::value(preset);
        root["seed"] = picojson::value((double)seed);
        root["selected"] = picojson::value((double)selected);
        for (size_t i = 0; i < definitions().size() && i < values.size(); ++i)
            valuesObj[definitions()[i].id] = picojson::value((double)values[i]);
        root["values"] = picojson::value(valuesObj);
        std::ofstream out(file.c_str(), std::ios::out | std::ios::binary | std::ios::trunc);
        if (!out) { if (error) *error = "Cannot write project " + file; return false; }
        out << picojson::value(root).serialize(true) << "\n";
        if (!out.good()) { if (error) *error = "Failed writing project " + file; return false; }
        return true;
    }

    bool BodyParameters::sameValues(const BodyParameters& other) const
    {
        return values == other.values;
    }

    void computeBodyIdentity(const BodyParameters& params, std::vector<float>& identity)
    {
        identity.assign(45, 0.0f);
        float F = params.get("frame") * 0.01f;
        float W = params.get("fullness") * 0.01f;
        float M = params.get("muscle") * 0.01f;
        float shoulders = params.get("shoulders") * 0.01f;
        float chest = params.get("chest") * 0.01f;
        float bust = params.get("bust") * 0.01f;
        float waist = params.get("waist") * 0.01f;
        float hips = params.get("hips") * 0.01f;
        float seat = params.get("seat") * 0.01f;
        float depth = params.get("depth") * 0.01f;
        float torsoLength = params.get("torsoLength") * 0.01f;
        float legLength = params.get("legLength") * 0.01f;
        float thighLength = params.get("thighLength") * 0.01f;
        float thighs = params.get("thighs") * 0.01f;
        float knees = params.get("knees") * 0.01f;
        float calves = params.get("calves") * 0.01f;
        float ankles = params.get("ankles") * 0.01f;
        float footLength = params.get("footLength") * 0.01f;
        float footWidth = params.get("footWidth") * 0.01f;
        float arch = params.get("arch") * 0.01f;
        float armLength = params.get("armLength") * 0.01f;
        float upperArms = params.get("upperArms") * 0.01f;
        float forearms = params.get("forearms") * 0.01f;
        float wrists = params.get("wrists") * 0.01f;
        float handSize = params.get("handSize") * 0.01f;
        float neckLength = params.get("neckLength") * 0.01f;
        float neckWidth = params.get("neckWidth") * 0.01f;
        float headSize = params.get("headSize") * 0.01f;

        // Identity mapping adapted from Humanoit src/body/parameters.js
        identity[0] = W * (W < 0.0f ? 2.48f : 1.87f) - 0.2f * M - 0.1f;
        identity[1] = -1.74f * F - 0.39f * M + 0.27f * hips;
        identity[2] = -0.64f * M + 0.39f * depth + 0.27f * bust;
        identity[3] = -0.46f * seat - 0.32f * M;
        identity[4] = 0.68f * F - 0.46f * bust + 0.36f * waist;
        identity[5] = 0.49f * M - 0.28f * depth;
        identity[6] = -0.71f * M - 0.48f * upperArms;
        identity[7] = 0.29f * calves - 0.19f * W;
        identity[8] = 0.39f * knees + 0.28f * thighs;
        identity[9] = 0.55f * calves + 0.19f * M;
        identity[10] = 0.41f * thighs;
        identity[11] = 0.36f * M;
        identity[12] = 0.21f * seat;
        identity[20] = 0.8f * F + 0.25f * W + 0.16f * M;
        identity[21] = -0.25f * F - 0.14f * W;
        identity[22] = -0.21f * F;
        identity[23] = 0.3f * F;
        identity[24] = 0.31f * W;
        identity[40] = handSize;
        (void)shoulders; (void)chest; (void)torsoLength; (void)legLength;
        (void)thighLength; (void)ankles; (void)footLength; (void)footWidth;
        (void)arch; (void)armLength; (void)forearms; (void)wrists;
        (void)neckLength; (void)neckWidth; (void)headSize;

        // Direct basis sliders cover the remaining identity dimensions.
        const std::vector<BodySliderDef>& defs = BodyParameters::definitions();
        for (size_t i = 0; i < defs.size() && i < params.values.size(); ++i)
        {
            int k = defs[i].directIdentity;
            if (k >= 0 && k < 45) identity[(size_t)k] += params.values[i] * 0.01f;
        }
    }
}
