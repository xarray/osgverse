#ifndef GAME_HUMANSCULPT_CHARACTEREXPORT_H
#define GAME_HUMANSCULPT_CHARACTEREXPORT_H

#include <string>
#include <vector>

namespace humansculpt
{
    struct MhrAsset;
    class MhrMorphDeformer;
    struct ProjectState;

    /** Export the current deformed character. Supported formats: "glb" (static
        glTF 2.0 skinned mesh + MHR skeleton/weights/UVs), "obj" (OBJ + MTL with
        current positions/normals/UVs), "osgb"/"osgt" (static OSG mesh) and
        "project" (project JSON v2 next to the prefix). */
    bool exportCharacter(const std::string& prefix, const std::vector<std::string>& formats,
                         const MhrAsset& asset, const MhrMorphDeformer& deformer,
                         const ProjectState& state, std::string* error = NULL);
}

#endif
