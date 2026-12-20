#ifndef GAME_HUMANSCULPT_BODYPARAMETERS_H
#define GAME_HUMANSCULPT_BODYPARAMETERS_H

#include <string>
#include <utility>
#include <vector>

namespace humansculpt
{
    /** One high-level body/sculpt slider. High-level rows follow Humanoit's
        body parameter set (MIT license, see HUMANOIT_NOTICE.md). Sliders with
        directIdentity >= 0 drive one remaining MHR identity basis vector
        directly so all 45 identity dimensions are reachable. */
    struct BodySliderDef
    {
        std::string id, label, group;
        float minValue, maxValue, defaultValue, step;
        int directIdentity; // -1 for mapped sliders, 0..44 for basis sliders
    };

    struct BodyParameters
    {
        std::vector<float> values; // aligned with definitions()
        std::string preset;
        std::vector<std::pair<std::string, float> > blend;
        unsigned int seed;
        int selected;

        BodyParameters();

        static const std::vector<BodySliderDef>& definitions();
        static const std::vector<std::string>& presetNames();

        /** Load preset overrides from mhr_body_params.json (optional). */
        static bool loadConfig(const std::string& file, std::string* error = NULL);

        int findSlider(const std::string& id) const;
        float get(const std::string& id) const;
        bool set(const std::string& id, float value);
        void setValue(int index, float value);
        void reset();
        bool applyPreset(const std::string& name);
        bool applyBlend(const std::vector<std::pair<std::string, float> >& slots);

        bool loadProject(const std::string& file, std::string* error = NULL);
        bool saveProject(const std::string& file, std::string* error = NULL) const;
        bool sameValues(const BodyParameters& other) const;
    };

    /** Map body sliders (normalized: sliders * 0.01, height in cm) to the
        45 MHR identity coefficients. Used by the morph deformer and by the
        coverage self-check. */
    void computeBodyIdentity(const BodyParameters& params, std::vector<float>& identity);
}

#endif
