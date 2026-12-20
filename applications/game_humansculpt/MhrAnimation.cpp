#include "MhrAnimation.h"
#include <animation/PlayerAnimation.h>
#include <pipeline/Utilities.h>
#include <readerwriter/LoadSceneFBX.h>
#include <readerwriter/Utilities.h>
#include <osg/Matrix>
#include <osgDB/FileUtils>
#include <cstdio>
#include <cstdlib>

namespace humansculpt
{
    const std::vector<std::string>& mhrAnimationClipNames()
    {
        static const std::vector<std::string> names = {
            "Climbing", "Dying", "Kneeling", "Taunt", "WalkStrafeLeft"
        };
        return names;
    }

    std::string findMhrAnimationDir(const std::string& explicitDir)
    {
        std::vector<std::string> candidates;
        if (!explicitDir.empty()) candidates.push_back(explicitDir);
        if (const char* env = std::getenv("HUMANSCULPT_ANIM_DIR"))
            if (env[0]) candidates.push_back(env);
        const std::string exeDir = osgVerse::ProcessAuxiliary::executableDir();
        if (!exeDir.empty())
        {
            candidates.push_back(exeDir + "/../models/Characters/mixamo");
            candidates.push_back(exeDir + "/../assets/models/Characters/mixamo");
        }
        candidates.push_back(BASE_DIR + "/models/Characters/mixamo");
        candidates.push_back(BASE_DIR + "/assets/models/Characters/mixamo");
        candidates.push_back("assets/models/Characters/mixamo");
        for (size_t i = 0; i < candidates.size(); ++i)
        {
            std::string dir = candidates[i];
            if (!dir.empty() && dir[dir.size() - 1] != '/' && dir[dir.size() - 1] != '\\')
                dir += '/';
            if (osgDB::fileExists(dir + "Taunt.fbx") || osgDB::fileExists(dir + "Climbing.fbx"))
                return dir;
        }
        return "";
    }

    std::map<std::string, std::string> mhrToMixamoBoneMap()
    {
        std::map<std::string, std::string> m;
        m["root"] = "mixamorig:Hips";
        m["c_spine0"] = "mixamorig:Spine";
        m["c_spine1"] = "mixamorig:Spine";
        m["c_spine2"] = "mixamorig:Spine1";
        m["c_spine3"] = "mixamorig:Spine2";
        m["c_neck"] = "mixamorig:Neck";
        m["c_head"] = "mixamorig:Head";

        const char* sides[2] = { "l_", "r_" };
        const char* prefixes[2] = { "Left", "Right" };
        for (int s = 0; s < 2; ++s)
        {
            std::string t(sides[s]), mx = std::string("mixamorig:") + prefixes[s];
            m[t + "clavicle"] = mx + "Shoulder";
            m[t + "uparm"] = mx + "Arm";
            m[t + "lowarm"] = mx + "ForeArm";
            m[t + "wrist"] = mx + "Hand";
            m[t + "upleg"] = mx + "UpLeg";
            m[t + "lowleg"] = mx + "Leg";
            m[t + "foot"] = mx + "Foot";
            m[t + "ball"] = mx + "ToeBase";

            const char* digits[5] = { "Thumb", "Index", "Middle", "Ring", "Pinky" };
            for (int d = 0; d < 5; ++d)
            {
                int first = (d == 0 || d == 4) ? 0 : 1; // thumb0..3, pinky0..3, others 1..3
                int last = 3;
                for (int i = first; i <= last; ++i)
                {
                    char mhrName[32], mxName[64];
                    std::snprintf(mhrName, sizeof(mhrName), "%s%s%d", t.c_str(),
                                  (d == 0 ? "thumb" : d == 1 ? "index" : d == 2 ? "middle"
                                   : d == 3 ? "ring" : "pinky"), i);
                    std::snprintf(mxName, sizeof(mxName), "%sHand%s%d", mx.c_str(),
                                  digits[d], i - first + 1);
                    m[mhrName] = mxName;
                }
            }
        }
        return m;
    }

    bool loadMhrAnimation(osgVerse::PlayerAnimation& player, const std::string& file,
                          const std::string& clipName, bool includeRootMotion,
                          osgVerse::FbxRetargetReport* report, std::string* error)
    {
        if (!osgDB::fileExists(file))
        {
            if (error) *error = "Animation clip not found: " + file;
            return false;
        }
        osgVerse::FbxAnimationRetargetOptions options;
        options.boneMap = mhrToMixamoBoneMap();
        options.rootJoint = "root";
        // FBX loader target space: +X left/right, +Z up, -Y front.
        // MHR character space: +X left/right, +Y up, +Z front.
        options.sourceToTarget = osg::Matrix(1.0f, 0.0f, 0.0f, 0.0f,
                                             0.0f, 0.0f, -1.0f, 0.0f,
                                             0.0f, 1.0f, 0.0f, 0.0f,
                                             0.0f, 0.0f, 0.0f, 1.0f);
        options.includeHorizontalRootMotion = includeRootMotion;
        options.includeVerticalRootMotion = true;
        options.rootMotionScale = 0.0f; // automatic height ratio
        options.sampleRate = 30.0;
        // Mixamo bones point along their local +Y axis; align the MHR A-pose limbs
        // to the source T-pose reference before applying the animation deltas.
        options.sourceAimAxis = osg::Vec3(0.0f, 1.0f, 0.0f);
        options.alignmentChains.push_back(std::make_pair(std::string("l_uparm"), std::string("l_lowarm")));
        options.alignmentChains.push_back(std::make_pair(std::string("r_uparm"), std::string("r_lowarm")));
        options.alignmentChains.push_back(std::make_pair(std::string("l_upleg"), std::string("l_lowleg")));
        options.alignmentChains.push_back(std::make_pair(std::string("r_upleg"), std::string("r_lowleg")));
        options.alignmentChains.push_back(std::make_pair(std::string("l_foot"), std::string("l_ball")));
        options.alignmentChains.push_back(std::make_pair(std::string("r_foot"), std::string("r_ball")));
        bool ok = osgVerse::loadFbxAnimationRetargeted(file, player, clipName, options, report);
        if (!ok && error) *error = "Failed to retarget animation clip: " + file;
        return ok;
    }
}
