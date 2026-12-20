#ifndef GAME_HUMANSCULPT_MHRANIMATION_H
#define GAME_HUMANSCULPT_MHRANIMATION_H

#include <map>
#include <string>
#include <vector>

namespace osgVerse
{
    class PlayerAnimation;
    struct FbxRetargetReport;
}

namespace humansculpt
{
    /** Names of the bundled Mixamo clips that can be retargeted onto MHR. */
    const std::vector<std::string>& mhrAnimationClipNames();

    /** Locate the Mixamo clip directory: explicit directory, HUMANSCULPT_ANIM_DIR,
        build-tree models directory, BASE_DIR, then the source-tree fallback. */
    std::string findMhrAnimationDir(const std::string& explicitDir = std::string());

    /** MHR target joint name -> Mixamo FBX bone name mapping table (root, spine,
        neck/head, arms, legs and fingers). */
    std::map<std::string, std::string> mhrToMixamoBoneMap();

    /** Retarget a Mixamo animation-only FBX clip onto the MHR skeleton. The FBX
        coordinate space (Z-up, front -Y) is converted to the MHR Y-up character
        space. Horizontal root motion is removed unless includeRootMotion is true;
        vertical pelvis motion is always kept. */
    bool loadMhrAnimation(osgVerse::PlayerAnimation& player, const std::string& file,
                          const std::string& clipName, bool includeRootMotion,
                          osgVerse::FbxRetargetReport* report = NULL,
                          std::string* error = NULL);
}

#endif
