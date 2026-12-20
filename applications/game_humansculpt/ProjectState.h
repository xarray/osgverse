#ifndef GAME_HUMANSCULPT_PROJECTSTATE_H
#define GAME_HUMANSCULPT_PROJECTSTATE_H

#include "BodyParameters.h"
#include "FaceParameters.h"
#include <string>

namespace humansculpt
{
    struct ProjectState
    {
        BodyParameters body;
        FaceParameters face;
        FaceSculptState sculpt;
        std::string expressionPreset;

        ProjectState() : expressionPreset("neutral") { sculpt.ensureSize(); }
        bool sameDocument(const ProjectState& other) const
        {
            return body.sameValues(other.body) && face.sameValues(other.face) &&
                   sculpt.same(other.sculpt) && expressionPreset == other.expressionPreset;
        }
    };

    bool loadProjectState(const std::string& file, ProjectState& state,
                          std::string* error = NULL);
    bool saveProjectState(const std::string& file, const ProjectState& state,
                          std::string* error = NULL);
    void computeProjectExpressionWeights(const ProjectState& state,
                                         std::vector<float>& weights);
}

#endif
