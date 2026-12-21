#include <osg/io_utils>
#include <osg/ArgumentParser>
#include <osg/FrameStamp>
#include <osg/Timer>
#include <osg/Group>
#include <osg/MatrixTransform>
#include <osg/ShapeDrawable>
#include <osg/Material>
#include <osg/Point>
#include <osg/Uniform>
#include <osgDB/FileUtils>
#include <osgGA/GUIEventHandler>
#include <osgGA/StateSetManipulator>
#include <osgGA/TrackballManipulator>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>
#include <animation/PlayerAnimation.h>
#include <pipeline/Global.h>
#include <pipeline/Utilities.h>
#include <readerwriter/LoadSceneFBX.h>
#include <readerwriter/Utilities.h>
#include <modeling/Utilities.h>
#include <ui/Utilities.h>
#include <ui/ImGui.h>
#include <3rdparty/imgui/imgui.h>
#include <osgText/Text>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <ghc/filesystem.hpp>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include "MhrAsset.h"
#include "MhrAnimation.h"
#include "MhrCorrectives.h"
#include "MhrMaterials.h"
#include "SculptUI.h"
#include "ProjectState.h"
#include "CharacterExport.h"

#ifndef _DEBUG
#include <backward.hpp>
namespace backward { backward::SignalHandling sh; }
#endif

#ifdef OSG_LIBRARY_STATIC
USE_OSG_PLUGINS()
USE_VERSE_PLUGINS()
USE_VERSE_WRAPPERS()
#endif

namespace
{
    enum MorphMode
    {
        MORPH_NEUTRAL = 0,
        MORPH_IDENTITY,
        MORPH_EXPRESSION,
        MORPH_MIX,
        MORPH_RANDOM_IDENTITY,
        MORPH_RANDOM_EXPRESSION,
        MORPH_RANDOM_MIX
    };

    const char* morphModeName(int mode)
    {
        switch (mode)
        {
        case MORPH_IDENTITY: return "identity preset";
        case MORPH_EXPRESSION: return "expression preset";
        case MORPH_MIX: return "identity+expression preset";
        case MORPH_RANDOM_IDENTITY: return "random identity";
        case MORPH_RANDOM_EXPRESSION: return "random expression";
        case MORPH_RANDOM_MIX: return "random identity+expression";
        default: return "neutral";
        }
    }

    bool parseMorphMode(const std::string& value, int& mode)
    {
        if (value == "neutral") { mode = MORPH_NEUTRAL; return true; }
        if (value == "identity") { mode = MORPH_IDENTITY; return true; }
        if (value == "expression") { mode = MORPH_EXPRESSION; return true; }
        if (value == "mix") { mode = MORPH_MIX; return true; }
        if (value == "random-identity") { mode = MORPH_RANDOM_IDENTITY; return true; }
        if (value == "random-expression") { mode = MORPH_RANDOM_EXPRESSION; return true; }
        if (value == "random-mix") { mode = MORPH_RANDOM_MIX; return true; }
        if (value == "random") { mode = MORPH_RANDOM_MIX; return true; }
        return false;
    }

    struct MorphRng
    {
        unsigned int state;
        explicit MorphRng(unsigned int seed) : state(seed ? seed : 1u) {}
        float uniform()
        {
            state ^= state << 13; state ^= state >> 17; state ^= state << 5;
            return (float)(state & 0x00FFFFFFu) / 16777215.0f;
        }
        float signedUnit() { return uniform() * 2.0f - 1.0f; }
    };

    void makeMorphCoefficients(int mode, unsigned int seed, float scale,
                               std::vector<float>& identity, std::vector<float>& expression)
    {
        identity.assign(humansculpt::MhrAsset::IdentityShapes, 0.0f);
        expression.assign(humansculpt::MhrAsset::ExpressionShapes, 0.0f);
        if (mode == MORPH_NEUTRAL) return;

        bool useIdentity = (mode == MORPH_IDENTITY || mode == MORPH_MIX ||
                            mode == MORPH_RANDOM_IDENTITY || mode == MORPH_RANDOM_MIX);
        bool useExpression = (mode == MORPH_EXPRESSION || mode == MORPH_MIX ||
                              mode == MORPH_RANDOM_EXPRESSION || mode == MORPH_RANDOM_MIX);
        bool preset = (mode == MORPH_IDENTITY || mode == MORPH_EXPRESSION || mode == MORPH_MIX);
        unsigned int baseSeed = seed ? seed : 1u;
        if (useIdentity)
        {
            unsigned int s = preset ? 0x48534D31u : (baseSeed * 2u + 1u);
            MorphRng rng(s);
            for (size_t i = 0; i < identity.size(); ++i)
                identity[i] = rng.signedUnit() * scale * 0.35f;
        }
        if (useExpression)
        {
            unsigned int s = preset ? 0x48534D32u : (baseSeed * 2u + 2u);
            MorphRng rng(s);
            for (size_t i = 0; i < expression.size(); ++i)
                expression[i] = rng.signedUnit() * scale * 0.25f;
        }
    }

    int countActive(const std::vector<float>& coeffs)
    {
        int count = 0;
        for (size_t i = 0; i < coeffs.size(); ++i)
            if (coeffs[i] != 0.0f) ++count;
        return count;
    }

    std::string formatBounds(const osg::BoundingBox& bb)
    {
        std::ostringstream ss; ss << std::fixed << std::setprecision(3)
            << "X[" << bb.xMin() << "," << bb.xMax() << "] Y[" << bb.yMin() << "," << bb.yMax()
            << "] Z[" << bb.zMin() << "," << bb.zMax() << "]";
        return ss.str();
    }

    std::string findSiblingFile(const std::string& modelFile, const std::string& name)
    {
        std::vector<std::string> candidates;
        size_t slash = modelFile.find_last_of("/\\");
        if (slash != std::string::npos)
            candidates.push_back(modelFile.substr(0, slash + 1) + name);
        const std::string exeDir = osgVerse::ProcessAuxiliary::executableDir();
        if (!exeDir.empty())
            candidates.push_back(exeDir + "/../models/Characters/mhr/" + name);
        candidates.push_back(BASE_DIR + "/models/Characters/mhr/" + name);
        candidates.push_back("assets/models/Characters/mhr/" + name);
        for (size_t i = 0; i < candidates.size(); ++i)
            if (osgDB::fileExists(candidates[i])) return candidates[i];
        return "";
    }

    bool hasAgentArguments(int argc, char** argv)
    {
        for (int i = 1; i < argc; ++i)
        {
            if (!argv[i]) continue;
            std::string arg(argv[i]);
            if (arg.compare(0, 7, "--agent") == 0) return true;
        }
        return false;
    }

    int applyBodyAssignments(const std::string& text, humansculpt::BodyParameters& params)
    {
        int applied = 0;
        std::string token;
        std::stringstream ss(text);
        while (std::getline(ss, token, ';'))
        {
            std::stringstream cs(token);
            std::string part;
            while (std::getline(cs, part, ','))
            {
                size_t eq = part.find('=');
                if (eq == std::string::npos) continue;
                std::string key = part.substr(0, eq);
                float value = (float)atof(part.substr(eq + 1).c_str());
                while (!key.empty() && (key[0] == ' ' || key[0] == '\t')) key.erase(key.begin());
                if (params.set(key, value)) ++applied;
                else OSG_WARN << "[HumanSculpt] Unknown body slider '" << key << "'" << std::endl;
            }
        }
        return applied;
    }

    int applyFaceAssignments(const std::string& text, humansculpt::FaceParameters& params)
    {
        int applied = 0;
        std::string token;
        std::stringstream ss(text);
        while (std::getline(ss, token, ';'))
        {
            std::stringstream cs(token);
            std::string part;
            while (std::getline(cs, part, ','))
            {
                size_t eq = part.find('=');
                if (eq == std::string::npos) continue;
                std::string key = part.substr(0, eq);
                float value = (float)atof(part.substr(eq + 1).c_str());
                if (params.set(key, value)) ++applied;
                else OSG_WARN << "[HumanSculpt] Unknown face slider '" << key << "'" << std::endl;
            }
        }
        if (applied > 0) { params.preset = "custom"; params.blend.clear(); }
        return applied;
    }

    bool parseFaceBlend(const std::string& text,
                        std::vector<std::pair<std::string, float> >& slots)
    {
        std::string token;
        std::stringstream ss(text);
        while (std::getline(ss, token, ','))
        {
            size_t sep = token.find(':');
            if (sep == std::string::npos) sep = token.find('=');
            if (sep == std::string::npos) continue;
            std::string name = token.substr(0, sep);
            float weight = (float)atof(token.substr(sep + 1).c_str());
            if (!name.empty()) slots.push_back(std::make_pair(name, weight));
        }
        return !slots.empty() && slots.size() <= 3;
    }

    int applyFacePointSpecs(const std::string& text, humansculpt::FaceSculptState& sculpt)
    {
        int applied = 0;
        std::string token;
        std::stringstream ss(text);
        while (std::getline(ss, token, ';'))
        {
            float v[8] = { 0, 0, 0, 0, 0, 0, 2.0f, 1.0f };
            int count = 0;
            std::stringstream cs(token);
            std::string part;
            while (std::getline(cs, part, ',') && count < 8)
                v[count++] = (float)atof(part.c_str());
            if (count < 6) continue;
            humansculpt::PrecisionEdit e;
            e.centerCm.set(v[0], v[1], v[2]);
            e.deltaM.set(v[3] * 0.001f, v[4] * 0.001f, v[5] * 0.001f);
            e.radiusCm = (count >= 7) ? std::max(0.05f, v[6]) : 2.0f;
            e.mirror = (count >= 8) ? (v[7] != 0.0f) : true;
            sculpt.precisionEdits.push_back(e); ++applied;
        }
        return applied;
    }

    int applyFaceLandmarkSpecs(const std::string& text, humansculpt::FaceSculptState& sculpt)
    {
        const std::vector<humansculpt::FaceLandmarkDef>& lms = humansculpt::faceLandmarks();
        int applied = 0;
        std::string token;
        std::stringstream ss(text);
        while (std::getline(ss, token, ';'))
        {
            size_t sep = token.find(':');
            if (sep == std::string::npos) continue;
            std::string id = token.substr(0, sep);
            int idx = -1;
            for (size_t i = 0; i < lms.size(); ++i) if (lms[i].id == id) { idx = (int)i; break; }
            if (idx < 0) { OSG_WARN << "[HumanSculpt] Unknown landmark '" << id << "'" << std::endl; continue; }
            float v[3] = { 0, 0, 0 }; int count = 0;
            std::stringstream cs(token.substr(sep + 1));
            std::string part;
            while (std::getline(cs, part, ',') && count < 3) v[count++] = (float)atof(part.c_str());
            if (count < 3) continue;
            sculpt.ensureSize();
            sculpt.addLandmarkOffset(idx, osg::Vec3(v[0], v[1], v[2]) * 0.001f, sculpt.symmetry);
            applied++;
        }
        return applied;
    }

    void randomizeBody(humansculpt::BodyParameters& params, unsigned int seed)
    {
        MorphRng rng(seed ? seed : 1u);
        const std::vector<humansculpt::BodySliderDef>& defs = humansculpt::BodyParameters::definitions();
        params.reset();
        for (size_t i = 0; i < defs.size(); ++i)
        {
            const humansculpt::BodySliderDef& d = defs[i];
            if (d.directIdentity >= 0) continue;
            if (d.id == "height")
            {
                params.setValue((int)i, std::round(155.0f + rng.uniform() * 38.0f));
                continue;
            }
            float amp = 55.0f;
            if (d.id == "fullness" || d.id == "muscle" || d.id == "frame") amp = 75.0f;
            else if (d.id == "torsoLength" || d.id == "legLength" || d.id == "thighLength" ||
                     d.id == "armLength" || d.id == "footLength") amp = 45.0f;
            else if (d.id == "headSize" || d.id == "neckLength" || d.id == "neckWidth") amp = 55.0f;
            else if (d.id == "handSize") amp = 45.0f;
            float tri = rng.uniform() + rng.uniform() - 1.0f; // centralised [-1, 1]
            params.setValue((int)i, std::round(tri * amp));
        }
        params.preset = "random";
        params.seed = seed ? seed : 1u;
    }

    double maxBindDeviation(const humansculpt::MhrMorphDeformer& deformer)
    {
        const std::vector<osgVerse::PlayerAnimation::JointBinding>& joints = deformer.getRestJointBindings();
        const std::vector<osg::Matrix>& inv = deformer.getInverseBindPoses();
        if (joints.empty() || inv.size() < joints.size()) return 1e9;
        std::vector<osg::Matrix> worlds(joints.size());
        double maxDev = 0.0;
        for (size_t i = 0; i < joints.size(); ++i)
        {
            osg::Matrix local = joints[i].toMatrix();
            int p = joints[i].parent;
            worlds[i] = (p >= 0 && p < (int)i) ? (local * worlds[(size_t)p]) : local;
            osg::Matrix m = worlds[i] * inv[i];
            for (int r = 0; r < 4; ++r)
                for (int c = 0; c < 4; ++c)
                    maxDev = std::max(maxDev, std::fabs(m(r, c) - ((r == c) ? 1.0 : 0.0)));
        }
        return maxDev;
    }

    struct BodyCheckResult
    {
        double maxDelta, normalError;
        bool allFinite;
        osg::BoundingBox bounds;
    };

    BodyCheckResult checkBodyMesh(const humansculpt::MhrMorphDeformer& deformer,
                                  const std::vector<osg::Vec3>& reference)
    {
        BodyCheckResult r;
        r.maxDelta = 0.0; r.normalError = 0.0; r.allFinite = true;
        const std::vector<osg::Vec3>& pos = deformer.getDeformedUniquePositions();
        const std::vector<osg::Vec3>& nrm = deformer.getDeformedUniqueNormals();
        if (pos.size() != reference.size() || nrm.size() != reference.size())
        {
            r.allFinite = false; return r;
        }
        for (size_t i = 0; i < pos.size(); ++i)
        {
            if (!std::isfinite(pos[i].x()) || !std::isfinite(pos[i].y()) ||
                !std::isfinite(pos[i].z()) || !std::isfinite(nrm[i].x()) ||
                !std::isfinite(nrm[i].y()) || !std::isfinite(nrm[i].z()))
            {
                r.allFinite = false; break;
            }
            r.normalError = std::max(r.normalError, (double)std::fabs(nrm[i].length() - 1.0f));
            r.maxDelta = std::max(r.maxDelta, (double)(pos[i] - reference[i]).length());
        }
        r.bounds = deformer.computeBounds();
        return r;
    }

    bool verifyBodyDeformer(humansculpt::MhrMorphDeformer& deformer,
                            const humansculpt::MhrAsset& asset)
    {
        OSG_NOTICE << "[HumanSculpt] Verifying M2 body parameter deformer..." << std::endl;
        bool ok = true;
        const std::vector<humansculpt::BodySliderDef>& defs =
            humansculpt::BodyParameters::definitions();
        humansculpt::BodyParameters neutral;

        // 1) All 45 MHR identity dimensions must be reachable through sliders.
        std::vector<float> baseId;
        humansculpt::computeBodyIdentity(neutral, baseId);
        std::vector<bool> covered(45, false);
        for (size_t i = 0; i < defs.size(); ++i)
        {
            if (defs[i].directIdentity >= 0)
            {
                humansculpt::BodyParameters p = neutral;
                p.setValue((int)i, 100.0f);
                std::vector<float> id;
                humansculpt::computeBodyIdentity(p, id);
                int k = defs[i].directIdentity;
                if (k >= 0 && k < 45 && std::fabs(id[(size_t)k] - baseId[(size_t)k]) > 1e-6f)
                    covered[(size_t)k] = true;
                continue;
            }
            if (defs[i].id == "height") continue;
            for (int s = 0; s < 2; ++s)
            {
                humansculpt::BodyParameters p = neutral;
                p.setValue((int)i, s == 0 ? 70.0f : -70.0f);
                std::vector<float> id;
                humansculpt::computeBodyIdentity(p, id);
                for (int k = 0; k < 45; ++k)
                    if (std::fabs(id[(size_t)k] - baseId[(size_t)k]) > 1e-6f)
                        covered[(size_t)k] = true;
            }
        }
        int missing = 0;
        for (int k = 0; k < 45; ++k) if (!covered[(size_t)k]) ++missing;
        bool coverageOk = (missing == 0);
        OSG_NOTICE << "[HumanSculpt] Identity slider coverage: " << (45 - missing)
                   << "/45 dimensions, sliders=" << defs.size() << " -> "
                   << (coverageOk ? "PASS" : "FAIL") << std::endl;
        ok = ok && coverageOk;

        // 2) Default neutral body: finite, unit normals, target height, floor and bind pose.
        deformer.setBodyParameters(neutral); deformer.recompute();
        const std::vector<osg::Vec3> neutralPos = deformer.getDeformedUniquePositions();
        BodyCheckResult neutralCheck = checkBodyMesh(deformer, neutralPos);
        double neutralHeight = neutralCheck.bounds.yMax() - neutralCheck.bounds.yMin();
        double neutralBind = maxBindDeviation(deformer);
        bool neutralOk = neutralCheck.allFinite && neutralCheck.normalError < 1e-3 &&
                         neutralCheck.bounds.valid() &&
                         std::fabs(neutralHeight - neutral.get("height") * 0.01) < 0.002 &&
                         std::fabs(neutralCheck.bounds.yMin()) < 0.002 && neutralBind < 1e-3;
        OSG_NOTICE << "[HumanSculpt] Neutral body: height=" << std::fixed << std::setprecision(3)
                   << neutralHeight << " m, floor=" << neutralCheck.bounds.yMin()
                   << " m, normal error=" << std::scientific << neutralCheck.normalError
                   << ", bind deviation=" << neutralBind << std::fixed
                   << " -> " << (neutralOk ? "PASS" : "FAIL") << std::endl;
        ok = ok && neutralOk;

        // 3) Presets.
        const std::vector<std::string>& presets = humansculpt::BodyParameters::presetNames();
        for (size_t i = 0; i < presets.size(); ++i)
        {
            humansculpt::BodyParameters p = neutral;
            bool applied = p.applyPreset(presets[i]);
            deformer.setBodyParameters(p); deformer.recompute();
            BodyCheckResult r = checkBodyMesh(deformer, neutralPos);
            double h = r.bounds.yMax() - r.bounds.yMin();
            double target = p.get("height") * 0.01;
            double bind = maxBindDeviation(deformer);
            bool changed = (presets[i] == "neutral") || r.maxDelta > 1e-4;
            bool presetOk = applied && r.allFinite && r.normalError < 1e-3 && r.bounds.valid() &&
                            std::fabs(h - target) < 0.003 && std::fabs(r.bounds.yMin()) < 0.003 &&
                            bind < 1e-3 && changed;
            OSG_NOTICE << "[HumanSculpt] Preset " << presets[i] << ": height="
                       << std::fixed << std::setprecision(3) << h << " m (target " << target
                       << "), delta=" << r.maxDelta * 1000.0 << " mm, update="
                       << deformer.getLastUpdateMs() << " ms, bind=" << std::scientific << bind
                       << std::fixed << " -> " << (presetOk ? "PASS" : "FAIL") << std::endl;
            ok = ok && presetOk;
        }
        {
            humansculpt::BodyParameters p = neutral;
            std::vector<std::pair<std::string, float> > slots;
            if (presets.size() > 2)
            {
                slots.push_back(std::make_pair(presets[1], 0.5f));
                slots.push_back(std::make_pair(presets[2], 0.5f));
            }
            bool applied = p.applyBlend(slots);
            deformer.setBodyParameters(p); deformer.recompute();
            BodyCheckResult r = checkBodyMesh(deformer, neutralPos);
            double target = p.get("height") * 0.01;
            double bind = maxBindDeviation(deformer);
            bool pass = applied && r.allFinite && r.normalError < 1e-3 && bind < 1e-3 &&
                        std::fabs(r.bounds.yMax() - r.bounds.yMin() - target) < 0.003 &&
                        r.maxDelta > 1e-4 && p.blend.size() == slots.size();
            OSG_NOTICE << "[HumanSculpt] Body preset blend slim:0.5/athletic:0.5: height="
                       << std::fixed << std::setprecision(3) << (r.bounds.yMax() - r.bounds.yMin())
                       << " m (target " << target << "), delta=" << r.maxDelta * 1000.0
                       << " mm -> " << (pass ? "PASS" : "FAIL") << std::endl;
            ok = ok && pass;
        }

        // 4) Every slider must have a finite, bind-safe effect at its extremes.
        int tested = 0, failed = 0;
        double minEffect = 1e9, maxUpdate = 0.0;
        for (size_t i = 0; i < defs.size(); ++i)
        {
            std::vector<float> testValues;
            if (defs[i].id == "height") { testValues.push_back(defs[i].minValue); testValues.push_back(defs[i].maxValue); }
            else if (defs[i].directIdentity >= 0) testValues.push_back(defs[i].maxValue);
            else { testValues.push_back(defs[i].maxValue); testValues.push_back(defs[i].minValue); }
            for (size_t v = 0; v < testValues.size(); ++v)
            {
                humansculpt::BodyParameters p = neutral;
                p.setValue((int)i, testValues[v]);
                deformer.setBodyParameters(p); deformer.recompute();
                BodyCheckResult r = checkBodyMesh(deformer, neutralPos);
                double bind = maxBindDeviation(deformer);
                double h = r.bounds.yMax() - r.bounds.yMin();
                bool finite = r.allFinite && r.normalError < 1e-3 && r.bounds.valid() && bind < 1e-3;
                bool effect;
                double effectAmount;
                if (defs[i].id == "height")
                {
                    effectAmount = std::fabs(h - neutral.get("height") * 0.01);
                    effect = effectAmount > 0.005;
                }
                else
                {
                    effectAmount = r.maxDelta;
                    effect = effectAmount > 1e-5;
                }
                minEffect = std::min(minEffect, effectAmount);
                maxUpdate = std::max(maxUpdate, deformer.getLastUpdateMs());
                ++tested;
                if (!finite || !effect)
                {
                    ++failed;
                    OSG_WARN << "[HumanSculpt] Slider check failed: " << defs[i].id
                             << "=" << testValues[v] << " finite=" << (finite ? "yes" : "no")
                             << " in-bounds=" << (r.bounds.valid() ? "yes" : "no")
                             << " delta=" << r.maxDelta * 1000.0 << " mm bind=" << bind << std::endl;
                }
            }
        }
        bool sweepOk = (failed == 0);
        OSG_NOTICE << "[HumanSculpt] Slider sweep: " << tested << " extreme cases, min effect="
                   << std::fixed << std::setprecision(3) << minEffect * 1000.0
                   << " mm, max update=" << maxUpdate << " ms -> "
                   << (sweepOk ? "PASS" : "FAIL") << std::endl;
        ok = ok && sweepOk;

        // 5) Typical edit timing.
        humansculpt::BodyParameters athletic = neutral; athletic.applyPreset("athletic");
        double totalMs = 0.0; const int repeats = 5;
        for (int r = 0; r < repeats; ++r)
        {
            athletic.set("waist", -15.0f + (float)r);
            deformer.setBodyParameters(athletic); deformer.recompute();
            totalMs += deformer.getLastUpdateMs();
        }
        OSG_NOTICE << "[HumanSculpt] Body edit timing: avg=" << std::fixed << std::setprecision(3)
                   << (totalMs / repeats) << " ms" << std::endl;
        deformer.setBodyParameters(neutral); deformer.recompute();
        return ok;
    }

    int countFaceFlips(const humansculpt::MhrAsset& asset,
                       const std::vector<osg::Vec3>& reference,
                       const std::vector<osg::Vec3>& current,
                       float minAreaM2 = 1e-5f, double* maxAreaMm2 = NULL)
    {
        int flips = 0;
        double maxArea = 0.0;
        const size_t triCount = asset.indices.size() / 3;
        for (size_t t = 0; t < triCount; ++t)
        {
            uint32_t ia = asset.baseIndices[asset.indices[t * 3 + 0]];
            uint32_t ib = asset.baseIndices[asset.indices[t * 3 + 1]];
            uint32_t ic = asset.baseIndices[asset.indices[t * 3 + 2]];
            osg::Vec3 n0 = (reference[ib] - reference[ia]) ^ (reference[ic] - reference[ia]);
            float area0 = n0.length() * 0.5f;
            if (area0 < minAreaM2) continue;
            osg::Vec3 n1 = (current[ib] - current[ia]) ^ (current[ic] - current[ia]);
            if (n1.length2() > 1e-18f && (n0 * n1) < 0.0f)
            {
                ++flips;
                maxArea = std::max(maxArea, (double)area0 * 1e6);
            }
        }
        if (maxAreaMm2) *maxAreaMm2 = maxArea;
        return flips;
    }

    int findLandmarkById(const std::string& id)
    {
        const std::vector<humansculpt::FaceLandmarkDef>& lms = humansculpt::faceLandmarks();
        for (size_t i = 0; i < lms.size(); ++i)
            if (lms[i].id == id) return (int)i;
        return -1;
    }

    bool verifyFaceDeformer(humansculpt::MhrMorphDeformer& deformer,
                            const humansculpt::MhrAsset& asset)
    {
        OSG_NOTICE << "[HumanSculpt] Verifying M3 face sculpt/expression deformer..." << std::endl;
        bool ok = true;
        const std::vector<humansculpt::FaceSliderDef>& fdefs = humansculpt::faceSliderDefs();
        const std::vector<humansculpt::FaceLandmarkDef>& lms = humansculpt::faceLandmarks();
        const std::vector<humansculpt::FaceExpressionDef>& exprs = humansculpt::faceExpressionDefs();
        bool metaOk = fdefs.size() >= 30 && lms.size() >= 30 && lms.size() <= 60 && exprs.size() >= 5;
        OSG_NOTICE << "[HumanSculpt] Face metadata: sliders=" << fdefs.size()
                   << ", landmarks=" << lms.size() << ", expression presets=" << exprs.size()
                   << " -> " << (metaOk ? "PASS" : "FAIL") << std::endl;
        ok = ok && metaOk;

        // Compact precision kernel: (1-d)^4 (4d+1), normalized d in [0,1].
        float k0 = humansculpt::FaceSculptEngine::compactKernel(0.0f);
        float kMid = humansculpt::FaceSculptEngine::compactKernel(0.5f);
        float k1 = humansculpt::FaceSculptEngine::compactKernel(1.0f);
        bool kernelOk = std::fabs(k0 - 1.0f) < 1e-6f && std::fabs(k1) < 1e-6f &&
                        kMid > 0.0f && kMid < 1.0f;
        OSG_NOTICE << "[HumanSculpt] Precision kernel: k(0)=" << k0 << ", k(0.5)=" << kMid
                   << ", k(1)=" << k1 << " -> " << (kernelOk ? "PASS" : "FAIL") << std::endl;
        ok = ok && kernelOk;

        const size_t vCount = (size_t)asset.vertexCount;
        humansculpt::BodyParameters body;
        humansculpt::FaceParameters face;
        humansculpt::FaceSculptState emptySculpt;
        emptySculpt.ensureSize();
        std::vector<float> zeroExpr(humansculpt::MhrAsset::ExpressionShapes, 0.0f);
        deformer.setBodyParameters(body);
        deformer.setFaceState(face, emptySculpt);
        deformer.setExpression(zeroExpr);
        deformer.recompute();
        const std::vector<osg::Vec3> neutralPos = deformer.getDeformedUniquePositions();
        BodyCheckResult neutralCheck = checkBodyMesh(deformer, neutralPos);
        double neutralBind = maxBindDeviation(deformer);
        bool neutralOk = neutralCheck.allFinite && neutralCheck.normalError < 1e-3 &&
                         neutralCheck.bounds.valid() && neutralBind < 1e-3;
        OSG_NOTICE << "[HumanSculpt] Face neutral: finite=" << (neutralCheck.allFinite ? "yes" : "no")
                   << ", normal error=" << std::scientific << neutralCheck.normalError
                   << ", bind=" << neutralBind << std::fixed
                   << " -> " << (neutralOk ? "PASS" : "FAIL") << std::endl;
        ok = ok && neutralOk;

        // Face presets.
        const std::vector<std::string>& facePresetNames = humansculpt::facePresetNames();
        for (size_t i = 0; i < facePresetNames.size(); ++i)
        {
            humansculpt::FaceParameters p = face;
            bool applied = p.applyPreset(facePresetNames[i]);
            deformer.setFaceState(p, emptySculpt); deformer.recompute();
            BodyCheckResult r = checkBodyMesh(deformer, neutralPos);
            int flips = countFaceFlips(asset, neutralPos, deformer.getDeformedUniquePositions());
            double bind = maxBindDeviation(deformer);
            bool changed = facePresetNames[i] == "neutral" || r.maxDelta > 1e-4;
            bool pass = applied && r.allFinite && r.normalError < 1e-3 && bind < 1e-3 &&
                        flips == 0 && changed;
            OSG_NOTICE << "[HumanSculpt] Face preset " << facePresetNames[i] << ": delta="
                       << std::fixed << std::setprecision(3) << r.maxDelta * 1000.0
                       << " mm, flips=" << flips << ", update=" << deformer.getLastUpdateMs()
                       << " ms -> " << (pass ? "PASS" : "FAIL") << std::endl;
            ok = ok && pass;
        }

        // Face preset blend (up to 3 presets).
        {
            humansculpt::FaceParameters p = face;
            std::vector<std::pair<std::string, float> > blend;
            if (facePresetNames.size() > 2)
            {
                blend.push_back(std::make_pair(facePresetNames[1], 0.6f));
                blend.push_back(std::make_pair(facePresetNames[2], 0.4f));
            }
            bool applied = p.applyBlend(blend);
            deformer.setFaceState(p, emptySculpt); deformer.recompute();
            BodyCheckResult r = checkBodyMesh(deformer, neutralPos);
            int flips = countFaceFlips(asset, neutralPos, deformer.getDeformedUniquePositions());
            bool pass = applied && r.allFinite && r.normalError < 1e-3 && flips == 0 &&
                        r.maxDelta > 1e-4;
            OSG_NOTICE << "[HumanSculpt] Face preset blend soft:0.6/sharp:0.4: delta="
                       << std::fixed << std::setprecision(3) << r.maxDelta * 1000.0
                       << " mm, flips=" << flips << " -> " << (pass ? "PASS" : "FAIL") << std::endl;
            ok = ok && pass;
        }

        // Every face semantic slider at both extremes: finite, no flips, visible effect.
        int tested = 0, failed = 0;
        double minEffect = 1e9, maxUpdate = 0.0;
        for (size_t i = 0; i < fdefs.size(); ++i)
        {
            for (int s = 0; s < 2; ++s)
            {
                humansculpt::FaceParameters p = face;
                float value = (s == 0) ? fdefs[i].maxValue : fdefs[i].minValue;
                p.setValue((int)i, value);
                deformer.setFaceState(p, emptySculpt); deformer.recompute();
                BodyCheckResult r = checkBodyMesh(deformer, neutralPos);
                int flips = countFaceFlips(asset, neutralPos, deformer.getDeformedUniquePositions());
                double bind = maxBindDeviation(deformer);
                bool pass = r.allFinite && r.normalError < 1e-3 && bind < 1e-3 &&
                            flips == 0 && r.maxDelta > 1e-5;
                minEffect = std::min(minEffect, r.maxDelta);
                maxUpdate = std::max(maxUpdate, deformer.getLastUpdateMs());
                ++tested;
                if (!pass)
                {
                    ++failed;
                    OSG_WARN << "[HumanSculpt] Face slider failed: " << fdefs[i].id << "=" << value
                             << " finite=" << (r.allFinite ? "yes" : "no")
                             << " normalErr=" << r.normalError << " bind=" << bind
                             << " flips=" << flips << " delta=" << r.maxDelta * 1000.0
                             << " mm" << std::endl;
                }
            }
        }
        bool sliderOk = (failed == 0);
        OSG_NOTICE << "[HumanSculpt] Face slider sweep: " << tested << " extremes, min effect="
                   << std::fixed << std::setprecision(3) << minEffect * 1000.0
                   << " mm, max update=" << maxUpdate << " ms -> "
                   << (sliderOk ? "PASS" : "FAIL") << std::endl;
        ok = ok && sliderOk;

        // Landmark solver: drag with symmetry, check target accuracy, mirror and pins.
        int lmLeft = findLandmarkById("mouthCornerL");
        int lmRight = findLandmarkById("mouthCornerR");
        int lmPin = findLandmarkById("chin");
        if (lmLeft >= 0 && lmRight >= 0 && lmPin >= 0)
        {
            humansculpt::FaceSculptState sculpt = emptySculpt;
            osg::Vec3 target(0.006f, 0.003f, 0.002f);
            sculpt.addLandmarkOffset(lmLeft, target, true);
            sculpt.pinned[(size_t)lmPin] = 1;
            sculpt.addLandmarkOffset(lmLeft, osg::Vec3(0.001f, 0.0f, 0.0f), true);
            // The second add tests additive strokes; keep the final target for verification.
            target += osg::Vec3(0.001f, 0.0f, 0.0f);
            deformer.setFaceState(face, sculpt); deformer.recompute();
            const std::vector<osg::Vec3>& pos = deformer.getDeformedUniquePositions();
            BodyCheckResult r = checkBodyMesh(deformer, neutralPos);
            int flips = countFaceFlips(asset, neutralPos, pos);
            osg::Vec3 dL = pos[(size_t)lms[(size_t)lmLeft].vertex] - neutralPos[(size_t)lms[(size_t)lmLeft].vertex];
            osg::Vec3 dR = pos[(size_t)lms[(size_t)lmRight].vertex] - neutralPos[(size_t)lms[(size_t)lmRight].vertex];
            osg::Vec3 dPin = pos[(size_t)lms[(size_t)lmPin].vertex] - neutralPos[(size_t)lms[(size_t)lmPin].vertex];
            double targetErr = (dL - target).length();
            double mirrorErr = (dR - osg::Vec3(-target.x(), target.y(), target.z())).length();
            double pinErr = dPin.length();
            bool pass = r.allFinite && r.normalError < 1e-3 && flips == 0 &&
                        targetErr < 0.0025 && mirrorErr < 0.0025 && pinErr < 0.001;
            OSG_NOTICE << "[HumanSculpt] Landmark drag: target error="
                       << std::fixed << std::setprecision(3) << targetErr * 1000.0
                       << " mm, mirror error=" << mirrorErr * 1000.0
                       << " mm, pin error=" << pinErr * 1000.0 << " mm, flips=" << flips
                       << ", update=" << deformer.getLastUpdateMs() << " ms -> "
                       << (pass ? "PASS" : "FAIL") << std::endl;
            ok = ok && pass;

            // Smoothing pass on the same sculpt field.
            sculpt.smoothing = 0.6f;
            deformer.setFaceState(face, sculpt); deformer.recompute();
            r = checkBodyMesh(deformer, neutralPos);
            flips = countFaceFlips(asset, neutralPos, deformer.getDeformedUniquePositions());
            bool smoothOk = r.allFinite && r.normalError < 1e-3 && flips == 0;
            OSG_NOTICE << "[HumanSculpt] Landmark sculpt smoothing 0.6: flips=" << flips
                       << ", update=" << deformer.getLastUpdateMs() << " ms -> "
                       << (smoothOk ? "PASS" : "FAIL") << std::endl;
            ok = ok && smoothOk;

            // Precision point edit kernel at the nose tip.
            int nose = findLandmarkById("noseTip");
            if (nose >= 0)
            {
                sculpt.clearAll();
                humansculpt::PrecisionEdit edit;
                edit.centerCm = asset.basePositions[(size_t)lms[(size_t)nose].vertex] * 100.0f;
                edit.deltaM = osg::Vec3(0.0f, 0.0f, 0.004f);
                edit.radiusCm = 2.0f; edit.mirror = false;
                sculpt.precisionEdits.push_back(edit);
                deformer.setFaceState(face, sculpt); deformer.recompute();
                r = checkBodyMesh(deformer, neutralPos);
                flips = countFaceFlips(asset, neutralPos, deformer.getDeformedUniquePositions());
                osg::Vec3 dNose = deformer.getDeformedUniquePositions()[(size_t)lms[(size_t)nose].vertex] -
                                  neutralPos[(size_t)lms[(size_t)nose].vertex];
                bool pass = r.allFinite && r.normalError < 1e-3 && flips == 0 &&
                            dNose.z() > 0.002f;
                OSG_NOTICE << "[HumanSculpt] Precision point edit: nose dz="
                           << std::fixed << std::setprecision(3) << dNose.z() * 1000.0
                           << " mm, flips=" << flips << ", update=" << deformer.getLastUpdateMs()
                           << " ms -> " << (pass ? "PASS" : "FAIL") << std::endl;
                ok = ok && pass;
            }
        }
        else
        {
            OSG_WARN << "[HumanSculpt] Missing required landmarks for solver tests." << std::endl;
            ok = false;
        }

        // Expression previews: independent from identity sculpt, check each preset.
        deformer.setFaceState(face, emptySculpt);
        deformer.setExpression(zeroExpr); deformer.recompute();
        const std::vector<osg::Vec3> expressionNeutral = deformer.getDeformedUniquePositions();
        std::vector<float> identityRef = deformer.getIdentity();
        for (size_t i = 0; i < exprs.size(); ++i)
        {
            deformer.setExpression(exprs[i].weights); deformer.recompute();
            BodyCheckResult r = checkBodyMesh(deformer, expressionNeutral);
            int flips = countFaceFlips(asset, expressionNeutral, deformer.getDeformedUniquePositions());
            double bind = maxBindDeviation(deformer);
            bool unchanged = (deformer.getIdentity() == identityRef);
            bool changed = exprs[i].id == "neutral" || r.maxDelta > 1e-5;
            bool pass = r.allFinite && r.normalError < 1e-3 && bind < 1e-3 &&
                        flips == 0 && changed && unchanged;
            OSG_NOTICE << "[HumanSculpt] Expression " << exprs[i].id << ": delta="
                       << std::fixed << std::setprecision(3) << r.maxDelta * 1000.0
                       << " mm, flips=" << flips << ", update=" << deformer.getLastUpdateMs()
                       << " ms -> " << (pass ? "PASS" : "FAIL") << std::endl;
            ok = ok && pass;
        }
        deformer.setExpression(zeroExpr);
        deformer.setFaceState(face, emptySculpt);
        deformer.recompute();
        return ok;
    }

    bool isFiniteMatrix(const osg::Matrix& m)
    {
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c)
                if (!std::isfinite(m(r, c))) return false;
        return true;
    }

    bool verifyMhrAnimation(const humansculpt::MhrAsset& asset, const std::string& explicitDir)
    {
        OSG_NOTICE << "[HumanSculpt] Verifying MHR animation retargeting..." << std::endl;
        bool ok = true;
        const std::string dir = humansculpt::findMhrAnimationDir(explicitDir);
        OSG_NOTICE << "[HumanSculpt] Animation clip directory: "
                   << (dir.empty() ? std::string("<missing>") : dir) << std::endl;
        if (dir.empty()) return false;

        osg::ref_ptr<osgVerse::PlayerAnimation> player;
        osg::ref_ptr<osg::Geode> meshGeode;
        std::string error;
        if (!humansculpt::createMhrPlayer(asset, NULL, player, meshGeode, NULL, &error))
        {
            OSG_WARN << "[HumanSculpt] " << error << std::endl;
            return false;
        }
        const std::vector<std::string>& clips = humansculpt::mhrAnimationClipNames();
        const std::vector<osgVerse::PlayerAnimation::JointBinding>& bindings =
            player->getJointBindings();
        std::vector<osg::Matrix> restPoses = player->getSkeletonRestPoseMatrices();
        int rootIndex = player->getSkeletonJointIndex("root");
        float restRootX = 0.0f, restRootZ = 0.0f;
        if (rootIndex >= 0 && rootIndex < (int)restPoses.size())
        {
            restRootX = restPoses[(size_t)rootIndex].getTrans().x();
            restRootZ = restPoses[(size_t)rootIndex].getTrans().z();
        }
        const float ratios[5] = { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f };

        for (size_t ci = 0; ci < clips.size(); ++ci)
        {
            const std::string& clip = clips[ci];
            const std::string file = dir + clip + ".fbx";
            if (!osgDB::fileExists(file))
            {
                OSG_WARN << "[HumanSculpt] Animation clip missing: " << file << std::endl;
                ok = false; continue;
            }
            osgVerse::FbxRetargetReport report;
            std::string animError;
            if (!humansculpt::loadMhrAnimation(*player, file, clip, false, &report, &animError))
            {
                OSG_WARN << "[HumanSculpt] " << animError << std::endl;
                ok = false; continue;
            }
            player->select(clip, 1.0f, true, true);
            player->setPlaying(false, false);
            std::vector<osg::Matrix> prevPoses;
            double maxJointMove = 0.0, maxRootDrift = 0.0;
            float minRootY = 1e9f, maxRootY = -1e9f;
            bool finite = true;
            for (int k = 0; k < 5 && finite; ++k)
            {
                player->seek(clip, ratios[k]);
                osg::FrameStamp stamp; stamp.setSimulationTime(0.0);
                if (!player->update(stamp, true)) { finite = false; break; }
                std::vector<osg::Matrix> poses((size_t)bindings.size());
                for (int j = 0; j < (int)bindings.size(); ++j)
                {
                    poses[(size_t)j] = player->getModelSpaceJointMatrix(j);
                    if (finite && !isFiniteMatrix(poses[(size_t)j]))
                    {
                        OSG_WARN << "[HumanSculpt] Non-finite joint '" << bindings[(size_t)j].name
                                 << "' at ratio " << ratios[k] << std::endl;
                        finite = false;
                    }
                    if (!prevPoses.empty())
                    {
                        osg::Vec3 d = poses[(size_t)j].getTrans() - prevPoses[(size_t)j].getTrans();
                        maxJointMove = std::max(maxJointMove, (double)d.length());
                    }
                }
                if (rootIndex >= 0 && rootIndex < (int)poses.size())
                {
                    const osg::Vec3 p = poses[(size_t)rootIndex].getTrans();
                    maxRootDrift = std::max(maxRootDrift,
                        (double)std::sqrt((p.x() - restRootX) * (p.x() - restRootX) +
                                          (p.z() - restRootZ) * (p.z() - restRootZ)));
                    minRootY = std::min(minRootY, p.y());
                    maxRootY = std::max(maxRootY, p.y());
                }
                prevPoses.swap(poses);
            }
            bool pass = finite && report.mappedJoints >= 50 && report.sampleCount >= 10 &&
                        report.duration > 0.1 && report.unmatchedTargets.empty() &&
                        maxJointMove > 0.05 && maxRootDrift < 0.02;
            OSG_NOTICE << "[HumanSculpt] Animation " << clip << ": joints " << report.mappedJoints
                       << ", tracks " << report.sourceNodes << ", samples " << report.sampleCount
                       << ", duration " << std::fixed << std::setprecision(2) << report.duration
                       << "s, max joint move " << std::setprecision(3) << maxJointMove
                       << " m, in-place root drift " << maxRootDrift << " m, root Y "
                       << minRootY << ".." << maxRootY << " (scale " << report.rootMotionScale
                       << ") -> " << (pass ? "PASS" : "FAIL") << std::endl;
            ok = ok && pass;
        }

        // Root motion: WalkStrafeLeft must move sideways when enabled.
        {
            const std::string file = dir + "WalkStrafeLeft.fbx";
            osgVerse::FbxRetargetReport report; std::string animError;
            if (osgDB::fileExists(file) &&
                humansculpt::loadMhrAnimation(*player, file, "WalkStrafeLeft_RootMotion",
                                              true, &report, &animError))
            {
                player->select("WalkStrafeLeft_RootMotion", 1.0f, true, true);
                player->setPlaying(false, false);
                osg::Vec3 p0, p1; bool finite = true;
                for (int k = 0; k < 2; ++k)
                {
                    player->seek("WalkStrafeLeft_RootMotion", k == 0 ? 0.0f : 1.0f);
                    osg::FrameStamp stamp; stamp.setSimulationTime(0.0);
                    if (!player->update(stamp, true)) finite = false;
                    osg::Matrix m = player->getModelSpaceJointMatrix(rootIndex);
                    if (!isFiniteMatrix(m)) finite = false;
                    if (k == 0) p0 = m.getTrans(); else p1 = m.getTrans();
                }
                float horizontal = std::sqrt((p1.x() - p0.x()) * (p1.x() - p0.x()) +
                                             (p1.z() - p0.z()) * (p1.z() - p0.z()));
                bool pass = finite && horizontal > 0.3f;
                OSG_NOTICE << "[HumanSculpt] Root motion WalkStrafeLeft: horizontal displacement "
                           << std::fixed << std::setprecision(3) << horizontal << " m -> "
                           << (pass ? "PASS" : "FAIL") << std::endl;
                ok = ok && pass;
            }
            else
            {
                OSG_WARN << "[HumanSculpt] Failed to load WalkStrafeLeft for root-motion test." << std::endl;
                ok = false;
            }
        }
        return ok;
    }

    bool verifyMhrCorrectives(const humansculpt::MhrAsset& asset, const std::string& file)
    {
        OSG_NOTICE << "[HumanSculpt] Verifying MHR pose correctives: " << file << std::endl;
        humansculpt::MhrPoseCorrectives pc;
        std::string err;
        if (!pc.load(file, &err))
        {
            OSG_WARN << "[HumanSculpt] " << err << std::endl;
            return false;
        }
        bool headerOk = (pc.getVertexCount() == asset.vertexCount && pc.getHiddenCount() == 3000 &&
                         pc.getFeatureCount() == 750 && pc.getJointCount() == 125 &&
                         pc.getSupportCount() == 91 && pc.getNonzeroComponents() == 2184 &&
                         pc.getSparseEntryCount() == 53136 && pc.getQuantMaxErrorMm() < 0.08);
        OSG_NOTICE << "[HumanSculpt] Correctives archive: hidden " << pc.getHiddenCount()
                   << ", nonzero " << pc.getNonzeroComponents() << ", supports " << pc.getSupportCount()
                   << ", sparse " << pc.getSparseEntryCount() << ", quant error "
                   << std::fixed << std::setprecision(4) << pc.getQuantMaxErrorMm()
                   << " mm, load " << std::setprecision(2) << pc.getLoadMs() << " ms -> "
                   << (headerOk ? "PASS" : "FAIL") << std::endl;
        bool ok = headerOk;

        // Neutral features must produce no offsets.
        std::vector<float> zero(750, 0.0f);
        std::vector<osg::Vec3> offsets;
        pc.evaluateFeatures(zero.data(), offsets);
        double zeroMax = 0.0; bool finite = (offsets.size() == (size_t)asset.vertexCount);
        for (size_t i = 0; finite && i < offsets.size(); ++i)
        {
            const osg::Vec3& o = offsets[i]; zeroMax = std::max(zeroMax, (double)o.length());
            if (!std::isfinite(o.x()) || !std::isfinite(o.y()) || !std::isfinite(o.z())) finite = false;
        }
        bool neutralOk = finite && zeroMax < 1e-7;
        OSG_NOTICE << "[HumanSculpt] Correctives neutral: max offset " << zeroMax << " cm -> "
                   << (neutralOk ? "PASS" : "FAIL") << std::endl;
        ok = ok && neutralOk;

        // Deterministic test pose through direct Euler features and through quaternion path.
        std::vector<float> euler; humansculpt::MhrPoseCorrectives::makeTestEulerAngles(125, euler);
        std::vector<float> featEuler, featQuat, featModel;
        humansculpt::MhrPoseCorrectives::buildFeaturesFromEuler(euler.data(), 125, featEuler);
        std::vector<osg::Quat> local(asset.jointCount), pre = asset.jointPrerotations;
        for (int j = 0; j < asset.jointCount; ++j)
        {
            osg::Quat q = (j >= 2 && j < 127)
                        ? humansculpt::MhrPoseCorrectives::eulerXYZToQuat(
                              euler[(size_t)(j - 2) * 3], euler[(size_t)(j - 2) * 3 + 1],
                              euler[(size_t)(j - 2) * 3 + 2]) : osg::Quat();
            local[(size_t)j] = pre[(size_t)j] * q;
        }
        pc.computeFeatures(local, pre, featQuat);
        double featDiff = 0.0;
        for (size_t i = 0; i < 750 && i < featEuler.size() && i < featQuat.size(); ++i)
            featDiff = std::max(featDiff, (double)std::fabs(featEuler[i] - featQuat[i]));
        bool featureOk = featDiff < 1e-4;
        OSG_NOTICE << "[HumanSculpt] Correctives 6D feature path: max diff " << featDiff << " -> "
                   << (featureOk ? "PASS" : "FAIL") << std::endl;
        ok = ok && featureOk;

        // Quaternion -> model space -> local rotations -> features round trip.
        std::vector<osg::Matrix> models((size_t)asset.jointCount);
        for (int j = 0; j < asset.jointCount; ++j)
        {
            osg::Matrix lm = osg::Matrix::rotate(local[(size_t)j])
                           * osg::Matrix::translate(asset.jointOffsets[(size_t)j]);
            int p = asset.parents[(size_t)j];
            models[(size_t)j] = (p >= 0 && p < j) ? (lm * models[(size_t)p]) : lm;
        }
        std::vector<osg::Quat> extracted;
        humansculpt::MhrPoseCorrectives::extractLocalRotations(models, asset.parents, extracted);
        pc.computeFeatures(extracted, pre, featModel);
        double modelDiff = 0.0;
        for (size_t i = 0; i < 750 && i < featEuler.size() && i < featModel.size(); ++i)
            modelDiff = std::max(modelDiff, (double)std::fabs(featEuler[i] - featModel[i]));
        bool modelOk = modelDiff < 1e-3;
        OSG_NOTICE << "[HumanSculpt] Correctives model-matrix path: max diff " << modelDiff << " -> "
                   << (modelOk ? "PASS" : "FAIL") << std::endl;
        ok = ok && modelOk;

        std::vector<osg::Vec3> testOffsets;
        pc.evaluateFeatures(featEuler.data(), testOffsets);
        double maxMag = 0.0, maxGap = 0.0; int moved = 0;
        finite = (testOffsets.size() == (size_t)asset.vertexCount);
        for (size_t i = 0; finite && i < testOffsets.size(); ++i)
        {
            const osg::Vec3& o = testOffsets[i];
            if (!std::isfinite(o.x()) || !std::isfinite(o.y()) || !std::isfinite(o.z())) finite = false;
            double len = (double)o.length(); maxMag = std::max(maxMag, len);
            if (len > 1e-4) ++moved;
        }
        std::vector<int> gv; std::vector<osg::Vec3> go;
        if (pc.getVerifyOffsets(gv, go))
        {
            for (size_t i = 0; i < gv.size(); ++i)
            {
                if (gv[i] < 0 || gv[i] >= asset.vertexCount) { maxGap = 1e9; continue; }
                maxGap = std::max(maxGap, (double)(testOffsets[(size_t)gv[i]] - go[i]).length());
            }
        }
        else maxGap = 1e9;
        bool evalOk = finite && moved > 5000 && maxMag > 0.001 && maxMag < 10.0 && maxGap < 0.005;
        OSG_NOTICE << "[HumanSculpt] Correctives test pose: moved " << moved << " vertices, max "
                   << std::fixed << std::setprecision(3) << maxMag << " cm, golden max gap "
                   << std::setprecision(5) << maxGap << " cm, last eval " << pc.getLastEvalMs()
                   << " ms -> " << (evalOk ? "PASS" : "FAIL") << std::endl;
        ok = ok && evalOk;

        for (int i = 0; i < 8; ++i) pc.evaluateFeatures(featEuler.data(), testOffsets);
        OSG_NOTICE << "[HumanSculpt] Correctives timing: avg " << std::setprecision(2)
                   << pc.getAverageEvalMs() << " ms (last " << pc.getLastEvalMs() << " ms)" << std::endl;
        return ok;
    }

    class RawKeyHandler : public osgGA::GUIEventHandler
    {
    public:
        typedef std::function<bool(int, int)> Callback;
        explicit RawKeyHandler(const Callback& cb) : _callback(cb) {}
        virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&)
        {
            if (ea.getEventType() != osgGA::GUIEventAdapter::KEYDOWN) return false;
            return _callback ? _callback(ea.getKey(), ea.getModKeyMask()) : false;
        }
    protected:
        Callback _callback;
    };

    class LandmarkMouseHandler : public osgGA::GUIEventHandler
    {
    public:
        typedef std::function<int(float, float, osgViewer::View*)> PickFunc;
        typedef std::function<void(int, float, float, osgViewer::View*, int)> DragFunc;
        LandmarkMouseHandler(const PickFunc& pick, const DragFunc& drag)
            : _pick(pick), _drag(drag), _dragging(-1) {}

        virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter& aa)
        {
            osgViewer::View* view = dynamic_cast<osgViewer::View*>(&aa);
            if (!view) return false;
            if (ea.getEventType() == osgGA::GUIEventAdapter::PUSH &&
                ea.getButton() == osgGA::GUIEventAdapter::LEFT_MOUSE_BUTTON)
            {
                int hit = _pick ? _pick(ea.getX(), ea.getY(), view) : -1;
                if (hit < 0) return false;
                _dragging = hit;
                if (_drag) _drag(hit, ea.getX(), ea.getY(), view, 0);
                return true;
            }
            if (ea.getEventType() == osgGA::GUIEventAdapter::DRAG && _dragging >= 0)
            {
                if (_drag) _drag(_dragging, ea.getX(), ea.getY(), view, 1);
                return true;
            }
            if (ea.getEventType() == osgGA::GUIEventAdapter::RELEASE && _dragging >= 0)
            {
                if (_drag) _drag(_dragging, ea.getX(), ea.getY(), view, 2);
                _dragging = -1;
                return true;
            }
            return false;
        }
    protected:
        PickFunc _pick;
        DragFunc _drag;
        int _dragging;
    };

    enum BodyCommand
    {
        BODY_CMD_SELECT = 1,
        BODY_CMD_ADJUST,
        BODY_CMD_RESET,
        BODY_CMD_PRESET,
        BODY_CMD_RANDOM,
        BODY_CMD_UNDO,
        BODY_CMD_REDO
    };

    class BodyKeyHandler : public osgGA::GUIEventHandler
    {
    public:
        typedef std::function<void(int, int)> Callback;
        explicit BodyKeyHandler(const Callback& cb) : _callback(cb) {}

        virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&)
        {
            if (ea.getEventType() != osgGA::GUIEventAdapter::KEYDOWN) return false;
            int key = ea.getKey();
            int mods = ea.getModKeyMask();
            bool ctrl = (mods & osgGA::GUIEventAdapter::MODKEY_CTRL) != 0;
            bool shift = (mods & osgGA::GUIEventAdapter::MODKEY_SHIFT) != 0;
            if (ctrl && (key == 'z' || key == 'Z' || key == 26))
            { if (_callback) _callback(BODY_CMD_UNDO, 0); return true; }
            if (ctrl && (key == 'y' || key == 'Y' || key == 25))
            { if (_callback) _callback(BODY_CMD_REDO, 0); return true; }
            if (key == osgGA::GUIEventAdapter::KEY_Up) { if (_callback) _callback(BODY_CMD_SELECT, -1); return true; }
            if (key == osgGA::GUIEventAdapter::KEY_Down) { if (_callback) _callback(BODY_CMD_SELECT, 1); return true; }
            int step = shift ? 5 : 1;
            if (key == osgGA::GUIEventAdapter::KEY_Left) { if (_callback) _callback(BODY_CMD_ADJUST, -step); return true; }
            if (key == osgGA::GUIEventAdapter::KEY_Right) { if (_callback) _callback(BODY_CMD_ADJUST, step); return true; }
            if (key == '0') { if (_callback) _callback(BODY_CMD_RESET, 0); return true; }
            if (key >= '1' && key <= '6')
            {
                if (_callback) _callback(BODY_CMD_PRESET, key - '1');
                return true;
            }
            if (key == 'n' || key == 'N') { if (_callback) _callback(BODY_CMD_RANDOM, 0); return true; }
            return false;
        }
    protected:
        Callback _callback;
    };

    bool verifyMorphDeformer(humansculpt::MhrMorphDeformer& deformer,
                             const humansculpt::MhrAsset& asset)
    {
        OSG_NOTICE << "[HumanSculpt] Verifying MHR morph deformer..." << std::endl;
        bool ok = true;
        const size_t vCount = asset.vertexCount;

        float maxScale = 0.0f;
        for (size_t i = 0; i < asset.shapeScales.size(); ++i)
            maxScale = std::max(maxScale, asset.shapeScales[i]);
        // 12-bit quantization: half a step = 0.5 / 2047 of the per-vector scale (cm -> mm).
        double maxQuantErrorMm = (double)maxScale * 0.5 / 2047.0 * 10.0;
        bool quantOk = maxQuantErrorMm < 0.05;
        OSG_NOTICE << "[HumanSculpt] Shape quantization bound: max scale=" << maxScale
                   << " cm, max error=" << std::fixed << std::setprecision(4) << maxQuantErrorMm
                   << " mm (limit 0.05 mm) -> " << (quantOk ? "PASS" : "FAIL") << std::endl;
        ok = ok && quantOk;

        // Neutral: zero coefficients must reproduce the exact base mesh and unit normals.
        deformer.reset(); deformer.recompute();
        const std::vector<osg::Vec3>& neutralPos = deformer.getDeformedUniquePositions();
        const std::vector<osg::Vec3>& neutralNrm = deformer.getDeformedUniqueNormals();
        double maxNeutralError = 0.0, maxNormalError = 0.0;
        bool finite = (neutralPos.size() == vCount && neutralNrm.size() == vCount);
        if (finite)
        {
            for (size_t i = 0; i < vCount; ++i)
            {
                osg::Vec3 d = neutralPos[i] - asset.basePositions[i];
                maxNeutralError = std::max(maxNeutralError, (double)d.length());
                float len = neutralNrm[i].length();
                maxNormalError = std::max(maxNormalError, (double)std::fabs(len - 1.0f));
                if (!std::isfinite(neutralPos[i].x()) || !std::isfinite(neutralPos[i].y()) ||
                    !std::isfinite(neutralPos[i].z()) || !std::isfinite(len)) finite = false;
            }
        }
        bool neutralOk = finite && maxNeutralError < 1e-7 && maxNormalError < 1e-3;
        OSG_NOTICE << "[HumanSculpt] Neutral check: base error=" << std::scientific
                   << maxNeutralError << " m, normal error=" << maxNormalError
                   << ", finite=" << (finite ? "yes" : "no") << " -> "
                   << (neutralOk ? "PASS" : "FAIL") << std::setprecision(4) << std::fixed << std::endl;
        ok = ok && neutralOk;

        osg::BoundingBox restBounds = deformer.computeBounds();
        const int modes[3] = { MORPH_IDENTITY, MORPH_EXPRESSION, MORPH_MIX };
        for (int m = 0; m < 3; ++m)
        {
            std::vector<float> id, ex;
            makeMorphCoefficients(modes[m], 1u, 1.0f, id, ex);
            deformer.setIdentityExpression(id, ex); deformer.recompute();
            const std::vector<osg::Vec3>& pos = deformer.getDeformedUniquePositions();
            const std::vector<osg::Vec3>& nrm = deformer.getDeformedUniqueNormals();
            bool posFinite = (pos.size() == vCount && nrm.size() == vCount);
            double maxDelta = 0.0;
            for (size_t i = 0; i < vCount && posFinite; ++i)
            {
                if (!std::isfinite(pos[i].x()) || !std::isfinite(pos[i].y()) ||
                    !std::isfinite(pos[i].z())) posFinite = false;
                maxDelta = std::max(maxDelta, (double)(pos[i] - asset.basePositions[i]).length());
            }
            osg::BoundingBox bb = deformer.computeBounds();
            bool boundsOk = bb.valid() && std::isfinite(bb.radius()) && bb.radius() > 0.1f;
            bool changed = maxDelta > 1e-4;
            bool modeOk = posFinite && boundsOk && changed;
            OSG_NOTICE << "[HumanSculpt] " << morphModeName(modes[m]) << ": active identity="
                       << countActive(id) << "/" << humansculpt::MhrAsset::IdentityShapes
                       << ", expression=" << countActive(ex) << "/"
                       << humansculpt::MhrAsset::ExpressionShapes
                       << ", max delta=" << std::fixed << std::setprecision(3) << maxDelta * 1000.0
                       << " mm, update=" << deformer.getLastUpdateMs() << " ms, finite="
                       << (posFinite ? "yes" : "no") << ", bounds=" << formatBounds(bb)
                       << " -> " << (modeOk ? "PASS" : "FAIL") << std::endl;
            ok = ok && modeOk;
        }

        // Dense worst-case timing: all 117 shape vectors active.
        std::vector<float> denseId(humansculpt::MhrAsset::IdentityShapes, 1.0f);
        std::vector<float> denseEx(humansculpt::MhrAsset::ExpressionShapes, 1.0f);
        double totalMs = 0.0; const int repeats = 5;
        for (int r = 0; r < repeats; ++r)
        {
            denseId[0] = 1.0f + (float)r * 0.01f;
            deformer.setIdentityExpression(denseId, denseEx);
            deformer.recompute();
            totalMs += deformer.getLastUpdateMs();
        }
        double avgMs = totalMs / repeats;
        OSG_NOTICE << "[HumanSculpt] Dense 117-vector deform: avg=" << std::fixed
                   << std::setprecision(3) << avgMs << " ms (last=" << deformer.getLastUpdateMs()
                   << " ms)" << std::endl;

        // Typical interactive edit: only a couple of active vectors.
        std::vector<float> sparseId(humansculpt::MhrAsset::IdentityShapes, 0.0f);
        std::vector<float> sparseEx(humansculpt::MhrAsset::ExpressionShapes, 0.0f);
        sparseId[0] = 0.5f; sparseEx[0] = 0.5f;
        totalMs = 0.0;
        for (int r = 0; r < repeats; ++r)
        {
            sparseId[0] = 0.5f + (float)r * 0.01f;
            deformer.setIdentityExpression(sparseId, sparseEx);
            deformer.recompute();
            totalMs += deformer.getLastUpdateMs();
        }
        avgMs = totalMs / repeats;
        OSG_NOTICE << "[HumanSculpt] Sparse 2-vector deform: avg=" << std::fixed
                   << std::setprecision(3) << avgMs << " ms (last=" << deformer.getLastUpdateMs()
                   << " ms)" << std::endl;
        deformer.reset(); deformer.recompute();
        return ok;
    }

    class MorphKeyHandler : public osgGA::GUIEventHandler
    {
    public:
        typedef std::function<void(int)> Callback;
        explicit MorphKeyHandler(const Callback& cb) : _callback(cb) {}

        virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&)
        {
            if (ea.getEventType() != osgGA::GUIEventAdapter::KEYDOWN) return false;
            int mode = -1;
            switch (ea.getKey())
            {
            case '0': mode = MORPH_NEUTRAL; break;
            case '1': mode = MORPH_IDENTITY; break;
            case '2': mode = MORPH_EXPRESSION; break;
            case '3': mode = MORPH_MIX; break;
            case '4': mode = MORPH_RANDOM_IDENTITY; break;
            case '5': mode = MORPH_RANDOM_EXPRESSION; break;
            case '6': mode = MORPH_RANDOM_MIX; break;
            default: break;
            }
            if (mode < 0) return false;
            if (_callback) _callback(mode);
            return true;
        }
    protected:
        Callback _callback;
    };

    void queryHudSize(osg::ArgumentParser& arguments, int& width, int& height)
    {
        width = 0; height = 0;
        for (int i = 0; i + 2 < arguments.argc(); ++i)
        {
            std::string arg = arguments[i] ? arguments[i] : "";
            if (arg == "--agent-size")
            {
                width = atoi(arguments[i + 1]); height = atoi(arguments[i + 2]); break;
            }
        }
        if (width <= 0 || height <= 0)
        {
            unsigned int sw = 0, sh = 0;
            osgVerse::obtainScreenResolution(sw, sh);
            width = (int)sw; height = (int)sh;
        }
        if (width <= 0 || height <= 0) { width = 1920; height = 1080; }
    }

    std::string findModelFile(osg::ArgumentParser& arguments)
    {
        std::string path;
        if (arguments.read("--model", path) && !path.empty()) return path;
        if (const char* env = std::getenv("HUMANSCULPT_MODEL"))
            if (env[0]) return env;
        std::vector<std::string> candidates;
        const std::string exeDir = osgVerse::ProcessAuxiliary::executableDir();
        if (!exeDir.empty())
            candidates.push_back(exeDir + "/../models/Characters/mhr/mhr_base_v1.mhrc");
        candidates.push_back(BASE_DIR + "/models/Characters/mhr/mhr_base_v1.mhrc");
#ifdef HUMANSCULPT_MODEL_SOURCE
        candidates.push_back(HUMANSCULPT_MODEL_SOURCE);
#endif
        candidates.push_back("assets/models/Characters/mhr/mhr_base_v1.mhrc");
        for (size_t i = 0; i < candidates.size(); ++i)
            if (osgDB::fileExists(candidates[i])) return candidates[i];
        return candidates.front();
    }

    class ResetHomeHandler : public osgGA::GUIEventHandler
    {
    public:
        ResetHomeHandler(osgGA::TrackballManipulator* m, osgViewer::Viewer* v)
            : _manipulator(m), _viewer(v) {}

        virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&)
        {
            if (ea.getEventType() == osgGA::GUIEventAdapter::KEYDOWN &&
                ImGui::GetCurrentContext() && ImGui::GetIO().WantCaptureKeyboard)
                return false;
            if (ea.getEventType() == osgGA::GUIEventAdapter::KEYDOWN &&
                (ea.getKey() == 'r' || ea.getKey() == 'R'))
            {
                if (_manipulator.valid())
                {
                    _manipulator->setHomePosition(osg::Vec3(1.1f, 1.1f, 4.3f),
                                                  osg::Vec3(0.0f, 0.86f, 0.0f),
                                                  osg::Vec3(0.0f, 1.0f, 0.0f));
                    _manipulator->home(0.0);
                }
                return true;
            }
            if (ea.getEventType() == osgGA::GUIEventAdapter::KEYDOWN &&
                ea.getKey() == osgGA::GUIEventAdapter::KEY_Escape)
            {
                if (_viewer.valid()) _viewer->setDone(true);
                return true;
            }
            return false;
        }
    protected:
        osg::observer_ptr<osgGA::TrackballManipulator> _manipulator;
        osg::observer_ptr<osgViewer::Viewer> _viewer;
    };
}

int main(int argc, char** argv)
{
    const bool agentMode = hasAgentArguments(argc, argv);
    osg::ArgumentParser arguments = osgVerse::globalInitialize(
        argc, argv, osgVerse::defaultInitParameters());
    osg::setNotifyHandler(new osgVerse::ConsoleHandler);
    bool noHud = arguments.read("--no-hud");
    bool noImgui = arguments.read("--no-imgui");
    bool forceHud = arguments.read("--hud");
    std::string uiFontArg; bool hasUiFont = arguments.read("--ui-font", uiFontArg);
    bool showSkeleton = arguments.read("--skeleton");
    bool verifyMorph = arguments.read("--verify-morph");
    bool verifyBody = arguments.read("--verify-body");
    bool verifyFace = arguments.read("--verify-face");
    bool verifyAnimation = arguments.read("--verify-animation");
    bool verifyCorrectives = arguments.read("--verify-correctives");
    bool verifyMaterials = arguments.read("--verify-materials");
    std::string renderModeArg, textureDirArg;
    bool hasRenderMode = arguments.read("--render-mode", renderModeArg);
    bool hasTextureDir = arguments.read("--texture-dir", textureDirArg);
    std::string correctivesFileArg, poseCorrectivesArg;
    bool hasCorrectivesFile = arguments.read("--correctives", correctivesFileArg);
    bool hasPoseCorrectivesArg = arguments.read("--pose-correctives", poseCorrectivesArg);
    std::string animationArg, animDirArg, animTimeArg, animSpeedArg;
    bool hasAnimTime = arguments.read("--animation-time", animTimeArg);
    bool hasAnimSpeed = arguments.read("--animation-speed", animSpeedArg);
    bool animPausedArg = arguments.read("--animation-paused");
    bool animRootMotionArg = arguments.read("--animation-root-motion");
    bool hasAnimDir = arguments.read("--anim-dir", animDirArg);
    bool hasAnimation = arguments.read("--animation", animationArg);
    std::string morphArg; bool hasMorphArg = arguments.read("--morph", morphArg);
    std::string bodyPresetArg, bodyAssignArg, bodyBlendArg, projectArg, bodySeedArg;
    bool hasBodyPreset = arguments.read("--body-preset", bodyPresetArg);
    bool hasBodyBlend = arguments.read("--body-blend", bodyBlendArg);
    bool hasBodyAssign = arguments.read("--body", bodyAssignArg);
    bool hasBodySeed = arguments.read("--body-seed", bodySeedArg);
    std::string facePresetArg, faceBlendArg, faceAssignArg, faceExprArg, faceSmoothArg, facePointArg, faceLandmarkArg;
    bool hasFacePreset = arguments.read("--face-preset", facePresetArg);
    bool hasFaceBlend = arguments.read("--face-blend", faceBlendArg);
    bool hasFaceAssign = arguments.read("--face", faceAssignArg);
    bool hasFaceExpr = arguments.read("--expression", faceExprArg);
    bool hasFaceSmooth = arguments.read("--face-smooth", faceSmoothArg);
    bool hasFacePoint = arguments.read("--face-point", facePointArg);
    bool hasFaceLandmark = arguments.read("--face-landmark", faceLandmarkArg);
    std::string uiModeArg; bool hasUiMode = arguments.read("--ui-mode", uiModeArg);
    std::string exportPrefix, exportFormatsArg;
    bool hasExport = arguments.read("--export", exportPrefix);
    bool hasExportFormats = arguments.read("--export-formats", exportFormatsArg);
    bool hasProjectArg = arguments.read("--project", projectArg);
    unsigned int bodySeed = 1u;
    if (hasBodySeed) bodySeed = (unsigned int)strtoul(bodySeedArg.c_str(), NULL, 10);
    std::string seedArg, scaleArg;
    unsigned int morphSeed = 1u; float morphScale = 1.0f;
    if (arguments.read("--morph-seed", seedArg)) morphSeed = (unsigned int)strtoul(seedArg.c_str(), NULL, 10);
    if (arguments.read("--morph-scale", scaleArg)) morphScale = (float)atof(scaleArg.c_str());
    int hudWidth = 0, hudHeight = 0; queryHudSize(arguments, hudWidth, hudHeight);

    const std::string modelFile = findModelFile(arguments);
    OSG_NOTICE << "[HumanSculpt] Loading compact MHR base: " << modelFile << std::endl;
    humansculpt::MhrAsset asset; std::string error;
    if (!humansculpt::loadMhrAsset(modelFile, asset, &error))
    {
        OSG_FATAL << "[HumanSculpt] " << error << std::endl;
        return 1;
    }
    OSG_NOTICE << "[HumanSculpt] MHRC loaded: joints=" << asset.jointCount
               << ", unique vertices=" << asset.vertexCount
               << ", render vertices=" << asset.renderVertexCount
               << ", triangles=" << (asset.indexCount / 3)
               << ", shape vectors=" << asset.shapeCount << std::endl;

    if (verifyMorph)
    {
        osg::ref_ptr<humansculpt::MhrMorphDeformer> tester = new humansculpt::MhrMorphDeformer(asset);
        bool ok = verifyMorphDeformer(*tester, asset);
        OSG_NOTICE << "[HumanSculpt] Morph verification " << (ok ? "PASSED" : "FAILED") << std::endl;
        return ok ? 0 : 1;
    }
    if (verifyAnimation)
    {
        bool ok = verifyMhrAnimation(asset, hasAnimDir ? animDirArg : std::string());
        OSG_NOTICE << "[HumanSculpt] Animation verification " << (ok ? "PASSED" : "FAILED") << std::endl;
        return ok ? 0 : 1;
    }
    const std::string correctivesFile = hasCorrectivesFile ? correctivesFileArg
        : findSiblingFile(modelFile, "mhr_correctives_v1.mhrp");
    std::string textureDir;
    if (hasTextureDir && !textureDirArg.empty()) textureDir = textureDirArg;
    else
    {
        size_t slash = modelFile.find_last_of("/\\");
        if (slash != std::string::npos) textureDir = modelFile.substr(0, slash + 1) + "textures";
        else textureDir = "assets/models/Characters/mhr/textures";
    }
    if (verifyMaterials)
    {
        humansculpt::MhrMaterialLibrary tester;
        std::string matError;
        bool ok = tester.load(textureDir, &matError);
        if (!ok) OSG_WARN << "[HumanSculpt] " << matError << std::endl;
        else
        {
            osg::StateSet* skin = tester.createMaterialStateSet(humansculpt::MHR_MATERIAL_SKIN);
            osg::StateSet* eye = tester.createMaterialStateSet(humansculpt::MHR_MATERIAL_EYE);
            osg::StateSet* teeth = tester.createMaterialStateSet(humansculpt::MHR_MATERIAL_TEETH);
            ok = tester.getProgram() && skin && eye && teeth && tester.getTextureCount() == 5 &&
                 tester.getTotalTextureMegabytes() < 1.0;
            OSG_NOTICE << "[HumanSculpt] Materials: " << tester.getTextureCount()
                       << " compressed WebP textures, " << std::fixed << std::setprecision(2)
                       << tester.getTotalTextureMegabytes() << " MB, load " << tester.getLoadMs()
                       << " ms -> " << (ok ? "PASS" : "FAIL") << std::endl;
        }
        OSG_NOTICE << "[HumanSculpt] Material verification " << (ok ? "PASSED" : "FAILED") << std::endl;
        return ok ? 0 : 1;
    }
    if (verifyCorrectives)
    {
        if (correctivesFile.empty() || !osgDB::fileExists(correctivesFile))
        {
            OSG_WARN << "[HumanSculpt] Pose correctives archive not found (use --correctives <file>)." << std::endl;
            return 1;
        }
        bool ok = verifyMhrCorrectives(asset, correctivesFile);
        OSG_NOTICE << "[HumanSculpt] Correctives verification " << (ok ? "PASSED" : "FAILED") << std::endl;
        return ok ? 0 : 1;
    }

    const std::string configFile = findSiblingFile(modelFile, "mhr_body_params.json");
    if (!configFile.empty())
    {
        std::string configError;
        if (humansculpt::BodyParameters::loadConfig(configFile, &configError))
            OSG_NOTICE << "[HumanSculpt] Body preset config: " << configFile << std::endl;
        else OSG_WARN << "[HumanSculpt] " << configError << std::endl;
    }
    const std::string faceConfigFile = findSiblingFile(modelFile, "mhr_face_params.json");
    if (!faceConfigFile.empty())
    {
        std::string faceError;
        if (humansculpt::loadFaceConfig(faceConfigFile, &faceError))
            OSG_NOTICE << "[HumanSculpt] Face config: " << faceConfigFile << std::endl;
        else OSG_WARN << "[HumanSculpt] " << faceError << std::endl;
    }
    else OSG_WARN << "[HumanSculpt] Missing mhr_face_params.json" << std::endl;
    const std::string faceLandmarkFile = findSiblingFile(modelFile, "mhr_face_landmarks.json");
    if (!faceLandmarkFile.empty())
    {
        std::string faceError;
        if (humansculpt::loadFaceLandmarks(faceLandmarkFile, &faceError))
            OSG_NOTICE << "[HumanSculpt] Face landmarks: " << humansculpt::faceLandmarks().size()
                       << " from " << faceLandmarkFile << std::endl;
        else OSG_WARN << "[HumanSculpt] " << faceError << std::endl;
    }
    else OSG_WARN << "[HumanSculpt] Missing mhr_face_landmarks.json" << std::endl;

    if (verifyBody)
    {
        osg::ref_ptr<humansculpt::MhrMorphDeformer> tester = new humansculpt::MhrMorphDeformer(asset);
        bool ok = verifyBodyDeformer(*tester, asset);
        OSG_NOTICE << "[HumanSculpt] Body verification " << (ok ? "PASSED" : "FAILED") << std::endl;
        return ok ? 0 : 1;
    }
    if (verifyFace)
    {
        osg::ref_ptr<humansculpt::MhrMorphDeformer> tester = new humansculpt::MhrMorphDeformer(asset);
        bool ok = verifyFaceDeformer(*tester, asset);
        OSG_NOTICE << "[HumanSculpt] Face verification " << (ok ? "PASSED" : "FAILED") << std::endl;
        return ok ? 0 : 1;
    }

    const bool legacyMorph = hasMorphArg;
    const bool showImgui = !noImgui && !legacyMorph;
    if (showImgui && !forceHud) noHud = true;
    int currentMode = MORPH_NEUTRAL;
    unsigned int currentSeed = morphSeed;
    const float effectiveScale = (morphScale > 0.0f) ? morphScale : 1.0f;
    if (hasMorphArg && !parseMorphMode(morphArg, currentMode))
        OSG_WARN << "[HumanSculpt] Unknown --morph value '" << morphArg
                 << "', using neutral." << std::endl;

    humansculpt::ProjectState state;
    state.body.seed = bodySeed ? bodySeed : 1u;
    state.sculpt.ensureSize();
    std::string projectPath;
    const bool explicitProject = hasProjectArg;
    if (!legacyMorph)
    {
        if (hasProjectArg && !projectArg.empty()) projectPath = projectArg;
        else if (!agentMode)
        {
            const std::string exeDir = osgVerse::ProcessAuxiliary::executableDir();
            if (!exeDir.empty()) projectPath = exeDir + "/../humansculpt/project.json";
        }
        if (!projectPath.empty() && osgDB::fileExists(projectPath))
        {
            std::string loadError;
            if (humansculpt::loadProjectState(projectPath, state, &loadError))
                OSG_NOTICE << "[HumanSculpt] Loaded project: " << projectPath
                           << " (body " << state.body.preset << ", face " << state.face.preset
                           << ", expression " << state.expressionPreset << ")" << std::endl;
            else OSG_WARN << "[HumanSculpt] " << loadError << std::endl;
        }
        if (hasBodySeed) state.body.seed = bodySeed ? bodySeed : 1u;
        if (hasBodyPreset)
        {
            if (bodyPresetArg == "random")
            {
                randomizeBody(state.body, state.body.seed);
                OSG_NOTICE << "[HumanSculpt] Applied random body preset (seed "
                           << state.body.seed << ")" << std::endl;
            }
            else if (state.body.applyPreset(bodyPresetArg))
                OSG_NOTICE << "[HumanSculpt] Applied body preset: " << bodyPresetArg << std::endl;
            else
                OSG_WARN << "[HumanSculpt] Unknown body preset '" << bodyPresetArg << "'" << std::endl;
        }
        if (hasBodyBlend)
        {
            std::vector<std::pair<std::string, float> > slots;
            if (parseFaceBlend(bodyBlendArg, slots) && state.body.applyBlend(slots))
                OSG_NOTICE << "[HumanSculpt] Applied body preset blend: " << bodyBlendArg << std::endl;
            else OSG_WARN << "[HumanSculpt] Invalid body blend '" << bodyBlendArg << "'" << std::endl;
        }
        if (hasBodyAssign)
        {
            int applied = applyBodyAssignments(bodyAssignArg, state.body);
            if (applied > 0) { state.body.preset = "custom"; state.body.blend.clear(); }
        }
        state.body.selected = std::max(0, std::min(
            (int)humansculpt::BodyParameters::definitions().size() - 1, state.body.selected));

        if (hasFacePreset)
        {
            if (state.face.applyPreset(facePresetArg))
                OSG_NOTICE << "[HumanSculpt] Applied face preset: " << facePresetArg << std::endl;
            else OSG_WARN << "[HumanSculpt] Unknown face preset '" << facePresetArg << "'" << std::endl;
        }
        if (hasFaceBlend)
        {
            std::vector<std::pair<std::string, float> > slots;
            if (parseFaceBlend(faceBlendArg, slots) && state.face.applyBlend(slots))
                OSG_NOTICE << "[HumanSculpt] Applied face preset blend: " << faceBlendArg << std::endl;
            else OSG_WARN << "[HumanSculpt] Invalid face blend '" << faceBlendArg << "'" << std::endl;
        }
        if (hasFaceAssign)
        {
            int applied = applyFaceAssignments(faceAssignArg, state.face);
            if (applied <= 0) OSG_WARN << "[HumanSculpt] No face sliders applied from --face" << std::endl;
        }
        if (hasFaceExpr) state.expressionPreset = faceExprArg;
        if (!humansculpt::findFaceExpression(state.expressionPreset))
        {
            OSG_WARN << "[HumanSculpt] Unknown expression '" << state.expressionPreset
                     << "', using neutral." << std::endl;
            state.expressionPreset = "neutral";
        }
        if (hasFaceSmooth)
            state.sculpt.smoothing = std::max(0.0f, std::min(1.0f, (float)atof(faceSmoothArg.c_str())));
        if (hasFacePoint && applyFacePointSpecs(facePointArg, state.sculpt) <= 0)
            OSG_WARN << "[HumanSculpt] Invalid --face-point specification." << std::endl;
        if (hasFaceLandmark && applyFaceLandmarkSpecs(faceLandmarkArg, state.sculpt) <= 0)
            OSG_WARN << "[HumanSculpt] Invalid --face-landmark specification." << std::endl;
        state.face.selected = std::max(0, std::min(
            (int)humansculpt::faceSliderDefs().size() - 1, state.face.selected));
        state.sculpt.ensureSize();
    }
    int uiMode = 0; // 0 = body, 1 = face
    if (hasUiMode && uiModeArg == "face") uiMode = 1;
    bool showLandmarks = true;
    int selectedLandmark = 0;

    if (hasExport && !exportPrefix.empty())
    {
        if (legacyMorph)
        {
            OSG_WARN << "[HumanSculpt] --export is not supported together with legacy --morph mode."
                     << std::endl;
            return 1;
        }
        std::vector<std::string> formats;
        if (hasExportFormats && !exportFormatsArg.empty())
        {
            std::string token; std::stringstream ss(exportFormatsArg);
            while (std::getline(ss, token, ','))
                if (!token.empty()) formats.push_back(token);
        }
        else { formats.push_back("glb"); formats.push_back("obj"); formats.push_back("osgb"); formats.push_back("project"); }
        osg::ref_ptr<humansculpt::MhrMorphDeformer> exporter = new humansculpt::MhrMorphDeformer(asset);
        exporter->setBodyParameters(state.body);
        exporter->setFaceState(state.face, state.sculpt);
        std::vector<float> exprWeights;
        humansculpt::computeProjectExpressionWeights(state, exprWeights);
        exporter->setExpression(exprWeights);
        exporter->recompute();
        std::string exportError;
        bool ok = humansculpt::exportCharacter(exportPrefix, formats, asset, *exporter,
                                               state, &exportError);
        if (ok)
            OSG_NOTICE << "[HumanSculpt] Exported character to '" << exportPrefix
                       << "' (" << formats.size() << " format(s))" << std::endl;
        else OSG_WARN << "[HumanSculpt] Export failed: " << exportError << std::endl;
        return ok ? 0 : 1;
    }

    osgViewer::Viewer viewer;
    // Single-threaded rendering: the ImGui panel runs in the camera's POST_DRAW
    // callback and edits the mesh/deformer/skeleton, while PlayerAnimation updates
    // the vertex arrays in the update traversal. OSG's default DrawThreadPerContext
    // would run those on different threads, racing on the sketch/VBO data and
    // tearing the two OZZ submeshes apart for a frame after every edit.
    viewer.setThreadingModel(osgViewer::Viewer::SingleThreaded);
    viewer.addEventHandler(new osgViewer::StatsHandler);
    viewer.addEventHandler(new osgViewer::WindowSizeHandler);
    viewer.addEventHandler(new osgGA::StateSetManipulator(viewer.getCamera()->getStateSet()));
    osgVerse::configureViewerForAgent(arguments, &viewer);

    osg::ref_ptr<osg::Group> sceneRoot = new osg::Group;
    sceneRoot->setName("HumanSculpt_Scene");
    osg::ref_ptr<osg::Group> characterRoot = new osg::Group;
    characterRoot->setName("HumanSculpt_Character");
#if !defined(OSG_GLES2_AVAILABLE) && !defined(OSG_GLES3_AVAILABLE) && !defined(OSG_GL3_AVAILABLE)
    viewer.setLightingMode(osg::View::HEADLIGHT);
    characterRoot->getOrCreateStateSet()->setMode(GL_LIGHTING, osg::StateAttribute::ON);
    characterRoot->getOrCreateStateSet()->setMode(GL_NORMALIZE, osg::StateAttribute::ON);
#else
    characterRoot->getOrCreateStateSet()->setAttribute(osgVerse::createDefaultProgram("baseTexture"));
    characterRoot->getOrCreateStateSet()->addUniform(new osg::Uniform("baseTexture", (int)0));
#endif
    sceneRoot->addChild(characterRoot.get());

    osg::ref_ptr<osgVerse::PlayerAnimation> player;
    osg::ref_ptr<osg::Geode> meshGeode;
    std::vector<std::vector<uint32_t>> meshRenderVertices;
    if (!humansculpt::createMhrPlayer(asset, sceneRoot.get(), player, meshGeode,
                                      &meshRenderVertices, &error))
    {
        OSG_FATAL << "[HumanSculpt] " << error << std::endl;
        return 1;
    }
    characterRoot->addChild(meshGeode.get());
    characterRoot->addChild(humansculpt::createGroundGrid());

    // CPU morph layer: evaluate identity/expression shapes and push deformed
    // positions/normals into the OZZ submeshes before skinning each frame.
    osg::ref_ptr<humansculpt::MhrMorphDeformer> deformer = new humansculpt::MhrMorphDeformer(asset);
    for (size_t i = 0; i < meshRenderVertices.size(); ++i)
        deformer->setMeshRenderVertices((int)i, meshRenderVertices[i]);
    bool poseCorrectivesRequested = true;
    if (hasPoseCorrectivesArg)
    {
        std::string v = poseCorrectivesArg; for (size_t i = 0; i < v.size(); ++i)
            v[i] = (char)std::tolower((unsigned char)v[i]);
        poseCorrectivesRequested = !(v == "off" || v == "0" || v == "false" || v == "no");
    }
    std::unique_ptr<humansculpt::MhrPoseCorrectives> poseCorrectives;
    bool poseCorrectivesLoaded = false, poseCorrectivesEnabled = false;
    if (!correctivesFile.empty() && osgDB::fileExists(correctivesFile))
    {
        poseCorrectives.reset(new humansculpt::MhrPoseCorrectives);
        std::string pcError;
        if (poseCorrectives->load(correctivesFile, &pcError))
        {
            poseCorrectivesLoaded = true; poseCorrectivesEnabled = poseCorrectivesRequested;
            OSG_NOTICE << "[HumanSculpt] Pose correctives loaded: " << correctivesFile
                       << " (" << poseCorrectives->getNonzeroComponents() << " components, "
                       << poseCorrectives->getSupportCount() << " supports, load "
                       << std::fixed << std::setprecision(1) << poseCorrectives->getLoadMs()
                       << " ms, " << (poseCorrectivesEnabled ? "enabled" : "disabled") << ")" << std::endl;
        }
        else OSG_WARN << "[HumanSculpt] Pose correctives unavailable: " << pcError << std::endl;
    }
    std::vector<osg::Quat> prevCorrectiveLocal;
    std::vector<float> correctiveFeatures;
    std::vector<osg::Vec3> correctiveOffsetsCm;
    auto updatePoseCorrectives = [&](bool force)
    {
        if (!poseCorrectivesLoaded || !poseCorrectivesEnabled) return;
        std::vector<osg::Matrix> models((size_t)asset.jointCount);
        for (int j = 0; j < asset.jointCount; ++j)
            models[(size_t)j] = player->getModelSpaceJointMatrix(j);
        std::vector<osg::Quat> local;
        humansculpt::MhrPoseCorrectives::extractLocalRotations(models, asset.parents, local);
        bool changed = force || local.size() != prevCorrectiveLocal.size();
        if (!changed)
        {
            for (size_t i = 0; i < local.size(); ++i)
            {
                const osg::Quat& a = local[i]; const osg::Quat& b = prevCorrectiveLocal[i];
                if (std::fabs(a.x() - b.x()) + std::fabs(a.y() - b.y()) +
                    std::fabs(a.z() - b.z()) + std::fabs(a.w() - b.w()) > 1e-4f)
                { changed = true; break; }
            }
        }
        if (!changed) return;
        poseCorrectives->computeFeatures(local, asset.jointPrerotations, correctiveFeatures);
        poseCorrectives->evaluateFeatures(correctiveFeatures.data(), correctiveOffsetsCm);
        deformer->setPoseCorrectiveOffsets(correctiveOffsetsCm, true);
        prevCorrectiveLocal.swap(local);
    };
    auto setPoseCorrectivesEnabled = [&](bool enabled)
    {
        poseCorrectivesEnabled = enabled && poseCorrectivesLoaded;
        if (!poseCorrectivesEnabled)
        {
            deformer->clearPoseCorrectiveOffsets();
            prevCorrectiveLocal.clear();
        }
        else updatePoseCorrectives(true);
    };
    player->setMeshModifier([&](int meshIndex, float* positions, float* normals, int vertexCount)
    {
        if (meshIndex == 0) updatePoseCorrectives(false);
        deformer->modify(meshIndex, positions, normals, vertexCount);
    });

    // Compressed WebP skin / eye / teeth material library and render modes.
    humansculpt::MhrMaterialLibrary materials;
    std::string materialError;
    bool materialsLoaded = materials.load(textureDir, &materialError);
    if (!materialsLoaded)
        OSG_WARN << "[HumanSculpt] Textures unavailable (" << materialError
                 << "), using clay material." << std::endl;
    int renderMode = materialsLoaded ? humansculpt::MHR_RENDER_TEXTURED : humansculpt::MHR_RENDER_CLAY;
    if (hasRenderMode)
    {
        std::string v = renderModeArg; for (size_t i = 0; i < v.size(); ++i)
            v[i] = (char)std::tolower((unsigned char)v[i]);
        if (v == "clay") renderMode = humansculpt::MHR_RENDER_CLAY;
        else if (v == "textured" || v == "skin") renderMode = humansculpt::MHR_RENDER_TEXTURED;
        else if (v == "wireframe" || v == "wire") renderMode = humansculpt::MHR_RENDER_WIREFRAME;
    }
    auto applyRenderMode = [&]()
    {
        if (player->getMeshBindings().empty()) return;
        osg::StateSet* ss = player->getMeshBindings()[0].stateSet.get();
        materials.applyRenderMode(ss, renderMode);
    };
    applyRenderMode();
    if (materialsLoaded)
        OSG_NOTICE << "[HumanSculpt] Materials loaded: " << materials.getTextureCount()
                   << " WebP textures, " << std::fixed << std::setprecision(2)
                   << materials.getTotalTextureMegabytes() << " MB ("
                   << (renderMode == humansculpt::MHR_RENDER_TEXTURED ? "textured" :
                       renderMode == humansculpt::MHR_RENDER_WIREFRAME ? "wireframe" : "clay")
                   << ")." << std::endl;

    // Optional retargeted Mixamo animation playback (M4). Clips are loaded on
    // demand and retargeted onto the current MHR rest skeleton; body edits
    // rebuild the active clip's root motion/bind-dependent keys.
    const std::vector<std::string>& animClips = humansculpt::mhrAnimationClipNames();
    std::string animDir = legacyMorph ? std::string()
        : humansculpt::findMhrAnimationDir(hasAnimDir ? animDirArg : std::string());
    int animCurrent = -1;
    bool animPaused = false, animRootMotion = animRootMotionArg;
    float animSpeed = 1.0f;
    std::string animLoadedClip;
    if (hasAnimSpeed && !animSpeedArg.empty())
    {
        float s = (float)atof(animSpeedArg.c_str());
        if (s > 0.0f && std::isfinite(s)) animSpeed = s;
    }
    auto loadAnimationClip = [&](int index, float seekRatio, bool paused) -> bool
    {
        if (legacyMorph) return false;
        if (index < 0 || index >= (int)animClips.size()) return false;
        if (animDir.empty())
        {
            OSG_WARN << "[HumanSculpt] Mixamo animation directory not found; use --anim-dir."
                     << std::endl; return false;
        }
        const std::string& clip = animClips[(size_t)index];
        const std::string file = animDir + clip + ".fbx";
        osgVerse::FbxRetargetReport report; std::string animError;
        if (!humansculpt::loadMhrAnimation(*player, file, clip, animRootMotion, &report, &animError))
        {
            OSG_WARN << "[HumanSculpt] " << animError << std::endl; return false;
        }
        player->select(clip, 1.0f, true, true);
        player->setPlaybackSpeed(clip, animSpeed);
        player->seek(clip, std::max(0.0f, std::min(1.0f, seekRatio)));
        player->setPlaying(!paused, false);
        animCurrent = index; animPaused = paused; animLoadedClip = clip;
        OSG_NOTICE << "[HumanSculpt] Animation '" << clip << "' loaded: " << report.mappedJoints
                   << " joints mapped, " << report.sampleCount << " samples, "
                   << std::fixed << std::setprecision(2) << report.duration << " s, "
                   << (paused ? "paused" : "playing") << ", "
                   << (animRootMotion ? "root motion" : "in-place")
                   << " (source " << file << ")" << std::endl;
        return true;
    };

    osg::ref_ptr<osg::MatrixTransform> skeletonRoot;
    osg::ref_ptr<osg::Geode> jointShape;
    if (showSkeleton)
    {
        skeletonRoot = new osg::MatrixTransform;
        skeletonRoot->setName("MHR_SkeletonDebug");
        characterRoot->addChild(skeletonRoot.get());
        jointShape = new osg::Geode;
        jointShape->addDrawable(new osg::ShapeDrawable(new osg::Sphere(osg::Vec3(), 0.012f)));
        jointShape->getOrCreateStateSet()->setAttributeAndModes(
            new osg::Material, osg::StateAttribute::PROTECTED | osg::StateAttribute::ON);
    }

    osgGA::TrackballManipulator* manipulator = new osgGA::TrackballManipulator;
    manipulator->setHomePosition(osg::Vec3(1.1f, 1.1f, 4.3f), osg::Vec3(0.0f, 0.86f, 0.0f),
                                 osg::Vec3(0.0f, 1.0f, 0.0f));
    viewer.setCameraManipulator(manipulator);
    viewer.addEventHandler(new ResetHomeHandler(manipulator, &viewer));
    viewer.setSceneData(sceneRoot.get());
    viewer.setUpViewOnSingleScreen(0);
    viewer.realize();
    if (manipulator) manipulator->home(0.0);

    osgText::Text* infoText = NULL;
    osgVerse::HeadUpDisplayCanvas hudCanvas;
    if (!noHud)
    {
        int canvasW = hudWidth, canvasH = hudHeight;
        OSG_NOTICE << "[HumanSculpt] HUD canvas " << canvasW << "x" << canvasH << std::endl;
        osg::Camera* hudCamera = hudCanvas.create(canvasW, canvasH);
        sceneRoot->addChild(hudCamera);
        int fontSize = osg::maximum(16, canvasH / 44);
        hudCanvas.createText("info", L"", fontSize, canvasW - 60, canvasH / 4, "root",
                             osgVerse::HeadUpDisplayCanvas::FREE,
                             osgVerse::HeadUpDisplayCanvas::BOTTOM | osgVerse::HeadUpDisplayCanvas::LEFT);
        infoText = hudCanvas.texts["info"].get();
        if (infoText)
        {
            infoText->setAlignment(osgText::Text::LEFT_TOP);
            infoText->setPosition(osg::Vec3(24.0f, (float)canvasH - 24.0f, 0.0f));
            infoText->setColor(osg::Vec4(0.95f, 0.96f, 0.98f, 1.0f));
            infoText->setBackdropType(osgText::Text::OUTLINE);
            infoText->setBackdropColor(osg::Vec4(0.0f, 0.0f, 0.0f, 1.0f));
            infoText->setBackdropOffset(0.08f);
            infoText->setDataVariance(osg::Object::DYNAMIC);
        }
    }

    // Landmark marker overlay (unlit points, visible through the mesh).
    osg::ref_ptr<osg::Vec3Array> landmarkPoints = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec4Array> landmarkColors = new osg::Vec4Array;
    osg::ref_ptr<osg::Geometry> landmarkGeom = new osg::Geometry;
    landmarkGeom->setVertexArray(landmarkPoints.get());
    landmarkGeom->setColorArray(landmarkColors.get());
    landmarkGeom->setColorBinding(osg::Geometry::BIND_PER_VERTEX);
    landmarkGeom->addPrimitiveSet(new osg::DrawArrays(GL_POINTS, 0, 0));
    landmarkGeom->setDataVariance(osg::Object::DYNAMIC);
    landmarkGeom->getOrCreateStateSet()->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
    landmarkGeom->getOrCreateStateSet()->setMode(GL_DEPTH_TEST, osg::StateAttribute::OFF);
    landmarkGeom->getOrCreateStateSet()->setAttributeAndModes(new osg::Point(10.0f));
    landmarkGeom->getOrCreateStateSet()->setRenderingHint(osg::StateSet::TRANSPARENT_BIN);
    osg::ref_ptr<osg::Geode> landmarkGeode = new osg::Geode;
    landmarkGeode->setName("MHR_FaceLandmarks");
    landmarkGeode->addDrawable(landmarkGeom.get());
    sceneRoot->addChild(landmarkGeode.get());

    auto updateLandmarkOverlay = [&]()
    {
        const std::vector<humansculpt::FaceLandmarkDef>& lms = humansculpt::faceLandmarks();
        const size_t n = lms.size();
        bool visible = !legacyMorph && uiMode == 1 && showLandmarks && n > 0;
        landmarkGeode->setNodeMask(visible ? 0xffffffffu : 0u);
        if (!visible) return;
        if (landmarkPoints->size() != n) landmarkPoints->resize(n);
        if (landmarkColors->size() != n) landmarkColors->resize(n);
        const std::vector<osg::Vec3>& pos = deformer->getDeformedUniquePositions();
        for (size_t i = 0; i < n; ++i)
        {
            int v = lms[i].vertex;
            (*landmarkPoints)[i] = (v >= 0 && v < (int)pos.size()) ? pos[(size_t)v] : osg::Vec3();
            bool pinned = i < state.sculpt.pinned.size() && state.sculpt.pinned[i] != 0;
            if ((int)i == selectedLandmark) (*landmarkColors)[i] = osg::Vec4(1.0f, 0.9f, 0.1f, 1.0f);
            else if (pinned) (*landmarkColors)[i] = osg::Vec4(0.1f, 0.9f, 1.0f, 1.0f);
            else (*landmarkColors)[i] = osg::Vec4(0.2f, 1.0f, 0.35f, 1.0f);
        }
        osg::DrawArrays* da = (osg::DrawArrays*)landmarkGeom->getPrimitiveSet(0);
        if (da) da->setCount((GLsizei)n);
        landmarkPoints->dirty(); landmarkColors->dirty();
        landmarkGeom->dirtyBound();
    };

    auto frameFaceCamera = [&]()
    {
        if (!manipulator || !deformer.valid()) return;
        osg::BoundingBox bb = deformer->computeBounds();
        float h = bb.yMax() - bb.yMin();
        osg::Vec3 center(0.0f, bb.yMin() + h * 0.92f, 0.10f);
        osg::Vec3 eye(center.x() + 0.22f, center.y() + 0.05f, center.z() + 0.52f);
        manipulator->setHomePosition(eye, center, osg::Vec3(0.0f, 1.0f, 0.0f));
        manipulator->home(0.0);
    };
    auto animationStatusLine = [&]() -> std::string
    {
        std::ostringstream as;
        if (legacyMorph) return "";
        if (animCurrent < 0 || animLoadedClip.empty())
            return "Animation: none  (G: load/next clip, Space: play/pause, T: root motion)\n";
        const std::string& clip = animLoadedClip;
        float dur = player->getDuration(clip);
        float ratio = player->getTimeRatio(clip);
        if (ratio < 0.0f) ratio = 0.0f;
        as << "Animation: " << clip << "  " << (animPaused ? "PAUSED" : "PLAYING") << "  "
           << std::fixed << std::setprecision(2) << ratio * dur << "/" << dur << "s"
           << "  speed " << animSpeed << "x  " << (animRootMotion ? "root-motion" : "in-place")
           << "  (G: next clip, Space: play/pause, T: root motion)\n";
        return as.str();
    };
    std::function<void()> refreshHud = [&]()
    {
        if (!infoText) return;
        const std::vector<float>& id = deformer->getIdentity();
        const std::vector<float>& ex = deformer->getExpression();
        osg::BoundingBox bb = deformer->computeBounds();
        std::ostringstream ss;
        if (legacyMorph)
        {
            ss << "Game_HumanSculpt  |  Meta Momentum Human Rig v1.2.2 (LOD0)\n"
               << "Vertices " << asset.vertexCount << " unique / " << asset.renderVertexCount
               << " render   Triangles " << (asset.indexCount / 3)
               << "   Joints " << asset.jointCount << "\n"
               << "PlayerAnimation: rest pose, OZZ skinning, 2 submeshes   Shape vectors "
               << asset.shapeCount << " (45 identity + 72 expression, 12-bit)\n"
               << "Morph: " << morphModeName(currentMode);
            if (currentMode >= MORPH_RANDOM_IDENTITY) ss << " (seed " << currentSeed << ")";
            ss << "   active identity " << countActive(id) << "/" << humansculpt::MhrAsset::IdentityShapes
               << ", expression " << countActive(ex) << "/" << humansculpt::MhrAsset::ExpressionShapes
               << "   scale " << effectiveScale << "\n"
               << std::fixed << std::setprecision(2)
               << "Deform: last " << deformer->getLastUpdateMs() << " ms, avg "
               << deformer->getAverageUpdateMs() << " ms, updates " << deformer->getUpdateCount() << "\n"
               << "Bounds: " << formatBounds(bb) << "  height " << (bb.yMax() - bb.yMin()) << " m\n"
               << "Keys: 0 neutral  1 identity  2 expression  3 mix  4 random identity  "
               << "5 random expression  6 random mix\n"
               << "Left-drag: orbit   Right-drag: pan   Wheel: zoom   R: reset view   Esc: quit";
        }
        else if (uiMode == 0)
        {
            const std::vector<humansculpt::BodySliderDef>& defs =
                humansculpt::BodyParameters::definitions();
            int sel = std::max(0, std::min((int)defs.size() - 1, state.body.selected));
            const humansculpt::BodySliderDef& sd = defs[(size_t)sel];
            float value = (sel < (int)state.body.values.size()) ? state.body.values[(size_t)sel] : 0.0f;
            float frac = (sd.maxValue > sd.minValue) ? (value - sd.minValue) / (sd.maxValue - sd.minValue) : 0.0f;
            frac = std::max(0.0f, std::min(1.0f, frac));
            int fill = (int)std::floor(frac * 24.0f + 0.5f);
            ss << "Game_HumanSculpt  |  Meta Momentum Human Rig v1.2.2 (LOD0)  |  M3 Body\n"
               << "Vertices " << asset.vertexCount << " unique / " << asset.renderVertexCount
               << " render   Triangles " << (asset.indexCount / 3)
               << "   Joints " << asset.jointCount << "\n"
               << "Body preset: " << state.body.preset;
            if (!state.body.blend.empty())
            {
                ss << " (blend";
                for (size_t i = 0; i < state.body.blend.size(); ++i)
                    ss << (i ? "," : " ") << state.body.blend[i].first << ":" << state.body.blend[i].second;
                ss << ")";
            }
            ss << "   seed " << state.body.seed
               << "   active identity " << countActive(id) << "/"
               << humansculpt::MhrAsset::IdentityShapes << "   expression "
               << countActive(ex) << "/" << humansculpt::MhrAsset::ExpressionShapes << "\n"
               << "Face: " << state.face.preset << "   expression: " << state.expressionPreset << "\n"
               << "Slider " << (sel + 1) << "/" << defs.size() << " [" << sd.group << "] "
               << sd.label << ": " << std::fixed << std::setprecision(0) << value
               << (sd.id == "height" ? " cm" : "") << "  (" << sd.minValue << ".." << sd.maxValue << ")\n"
               << "  [";
            for (int i = 0; i < 24; ++i) ss << (i < fill ? '#' : '-');
            ss << "]\n" << std::fixed << std::setprecision(2)
               << "Deform: last " << deformer->getLastUpdateMs() << " ms, avg "
               << deformer->getAverageUpdateMs() << " ms, updates " << deformer->getUpdateCount()
               << "   height " << (bb.yMax() - bb.yMin()) << " m\n"
               << "Bounds: " << formatBounds(bb) << "\n"
               << "Project: " << (projectPath.empty() ? std::string("none") : projectPath) << "\n"
               << animationStatusLine()
               << "Keys: Up/Down select | Left/Right adjust (Shift x5) | 0 reset | 1-6 presets | N random\n"
               << "      Tab: Face mode | Ctrl+Z/Y undo/redo | R view | Esc quit";
        }
        else
        {
            const std::vector<humansculpt::FaceSliderDef>& defs = humansculpt::faceSliderDefs();
            int sel = std::max(0, std::min((int)defs.size() - 1, state.face.selected));
            const humansculpt::FaceSliderDef& sd = defs[(size_t)sel];
            float value = (sel < (int)state.face.values.size()) ? state.face.values[(size_t)sel] : 0.0f;
            float frac = (sd.maxValue > sd.minValue) ? (value - sd.minValue) / (sd.maxValue - sd.minValue) : 0.0f;
            frac = std::max(0.0f, std::min(1.0f, frac));
            int fill = (int)std::floor(frac * 24.0f + 0.5f);
            const std::vector<humansculpt::FaceLandmarkDef>& lms = humansculpt::faceLandmarks();
            int lmCount = (int)lms.size();
            int lmIdx = (lmCount > 0) ? std::max(0, std::min(lmCount - 1, selectedLandmark)) : 0;
            bool pinned = lmIdx < (int)state.sculpt.pinned.size() && state.sculpt.pinned[(size_t)lmIdx] != 0;
            osg::Vec3 offM = (lmIdx < (int)state.sculpt.landmarkOffsetsM.size())
                           ? state.sculpt.landmarkOffsetsM[(size_t)lmIdx] : osg::Vec3();
            ss << "Game_HumanSculpt  |  Meta Momentum Human Rig v1.2.2 (LOD0)  |  M3 Face\n"
               << "Face preset: " << state.face.preset;
            if (!state.face.blend.empty())
            {
                ss << " (blend";
                for (size_t i = 0; i < state.face.blend.size(); ++i)
                    ss << (i ? "," : " ") << state.face.blend[i].first << ":" << state.face.blend[i].second;
                ss << ")";
            }
            ss << "   expression: " << state.expressionPreset << "   active identity "
               << countActive(id) << "/" << humansculpt::MhrAsset::IdentityShapes << "\n"
               << "Slider " << (sel + 1) << "/" << defs.size() << " [" << sd.group << "] "
               << sd.label << ": " << std::fixed << std::setprecision(0) << value
               << "  (" << sd.minValue << ".." << sd.maxValue << ")\n"
               << "  [";
            for (int i = 0; i < 24; ++i) ss << (i < fill ? '#' : '-');
            ss << "]\n";
            if (lmCount > 0)
            {
                const humansculpt::FaceLandmarkDef& lm = lms[(size_t)lmIdx];
                ss << "Landmark " << (lmIdx + 1) << "/" << lmCount << " " << lm.label
                   << (pinned ? " [PINNED]" : "") << " offset(" << std::fixed << std::setprecision(1)
                   << offM.x() * 1000.0f << "," << offM.y() * 1000.0f << "," << offM.z() * 1000.0f
                   << ")mm\n";
            }
            ss << "Sculpt: symmetry " << (state.sculpt.symmetry ? "ON" : "OFF")
               << " | markers " << (showLandmarks ? "ON" : "OFF")
               << " | smoothing " << std::fixed << std::setprecision(2) << state.sculpt.smoothing
               << " | precision " << state.sculpt.precisionEdits.size() << "\n"
               << "Deform: last " << deformer->getLastUpdateMs() << " ms, avg "
               << deformer->getAverageUpdateMs() << " ms, updates " << deformer->getUpdateCount()
               << " | bounds " << formatBounds(bb) << "\n"
               << "Project: " << (projectPath.empty() ? std::string("none") : projectPath) << "\n"
               << animationStatusLine()
               << "Keys: Up/Down slider | Left/Right adjust (Shift x5) | 1-6 face presets | V expression\n"
               << "      Drag marker: mouse | L next landmark | P pin | O symmetry | C clear sculpt\n"
               << "      A/D X  W/S Y  Q/E Z landmark (Shift x5) | F frame face | M markers | Tab body\n"
               << "      Ctrl+Z/Y undo/redo | R view | Esc quit";
        }
        infoText->setText(ss.str(), osgText::String::ENCODING_UTF8);
    };

    auto applyMorphMode = [&](int mode, unsigned int seed)
    {
        currentMode = mode; currentSeed = seed;
        std::vector<float> id, ex;
        makeMorphCoefficients(mode, seed, effectiveScale, id, ex);
        deformer->setIdentityExpression(id, ex);
        deformer->recompute(); // evaluate immediately for HUD / logs / validation
        refreshHud();
        osg::BoundingBox bb = deformer->computeBounds();
        OSG_NOTICE << "[HumanSculpt] Morph " << morphModeName(mode)
                   << " (seed " << seed << ", scale " << effectiveScale << "): identity "
                   << countActive(id) << "/" << humansculpt::MhrAsset::IdentityShapes
                   << ", expression " << countActive(ex) << "/"
                   << humansculpt::MhrAsset::ExpressionShapes << ", update "
                   << std::fixed << std::setprecision(3) << deformer->getLastUpdateMs()
                   << " ms, bounds " << formatBounds(bb) << std::endl;
    };

    std::vector<humansculpt::ProjectState> undoStack, redoStack;
    auto expressionWeights = [&]()
    {
        std::vector<float> w(humansculpt::MhrAsset::ExpressionShapes, 0.0f);
        const humansculpt::FaceExpressionDef* def = humansculpt::findFaceExpression(state.expressionPreset);
        if (def) w = def->weights;
        return w;
    };
    auto applyStateNow = [&]()
    {
        deformer->setBodyParameters(state.body);
        deformer->setFaceState(state.face, state.sculpt);
        deformer->setExpression(expressionWeights());
        deformer->recompute();
        if (!player->updateBindPose(deformer->getRestJointBindings(), deformer->getInverseBindPoses()))
            OSG_WARN << "[HumanSculpt] updateBindPose() failed." << std::endl;
        if (!legacyMorph && animCurrent >= 0 && animCurrent < (int)animClips.size())
        {
            float ratio = player->getTimeRatio(animLoadedClip);
            if (ratio < 0.0f) ratio = 0.0f;
            loadAnimationClip(animCurrent, ratio, animPaused);
        }
        refreshHud();
        updateLandmarkOverlay();
        osg::BoundingBox bb = deformer->computeBounds();
        int offsetCount = 0;
        for (size_t i = 0; i < state.sculpt.landmarkOffsetsM.size(); ++i)
            if (state.sculpt.landmarkOffsetsM[i].length2() > 1e-14f) ++offsetCount;
        OSG_NOTICE << "[HumanSculpt] State body=" << state.body.preset
                   << " face=" << state.face.preset << " expression=" << state.expressionPreset
                   << " landmarkOffsets=" << offsetCount
                   << " precision=" << state.sculpt.precisionEdits.size()
                   << " height=" << std::fixed << std::setprecision(3)
                   << (bb.yMax() - bb.yMin()) << " m update=" << deformer->getLastUpdateMs()
                   << " ms bounds=" << formatBounds(bb) << std::endl;
    };
    auto applyState = [&]() { applyStateNow(); };
    // Changes made by the ImGui panel arrive in the camera POST_DRAW callback,
    // i.e. mid-render traversal. Update only the plain state there and apply the
    // deformer/skeleton/HUD update at the top of the next frame instead.
    bool uiApplyPending = false;
    auto pushUndoFor = [&](const humansculpt::ProjectState& next)
    {
        if (!state.sameDocument(next))
        {
            undoStack.push_back(state);
            if (undoStack.size() > 100) undoStack.erase(undoStack.begin());
            redoStack.clear();
        }
    };
    auto commitState = [&](const humansculpt::ProjectState& next)
    {
        pushUndoFor(next);
        state = next;
        applyStateNow();
    };
    auto commitStateDeferred = [&](const humansculpt::ProjectState& next)
    {
        pushUndoFor(next);
        state = next;
        uiApplyPending = true;
    };
    auto undoState = [&]()
    {
        if (undoStack.empty()) return;
        redoStack.push_back(state);
        state = undoStack.back(); undoStack.pop_back();
        applyState();
    };
    auto redoState = [&]()
    {
        if (redoStack.empty()) return;
        undoStack.push_back(state);
        state = redoStack.back(); redoStack.pop_back();
        applyState();
    };

    // Landmark dragging via mouse (screen-plane projection) and keyboard.
    bool landmarkDragActive = false, landmarkDragUndoPushed = false;
    int dragLandmarkIndex = -1;
    osg::Vec3 dragPlanePoint, dragPlaneNormal, dragStartHit, dragStartOffset;
    osg::Matrix dragHeadInv = osg::Matrix::identity();

    auto makeViewRay = [](osgViewer::View* view, double x, double y,
                          osg::Vec3& origin, osg::Vec3& dir) -> bool
    {
        osg::Camera* cam = view ? view->getCamera() : NULL;
        osg::Viewport* vp = cam ? cam->getViewport() : NULL;
        if (!cam || !vp || vp->width() <= 0.0 || vp->height() <= 0.0) return false;
        double nx = 2.0 * (x - vp->x()) / vp->width() - 1.0;
        double ny = 2.0 * (y - vp->y()) / vp->height() - 1.0;
        osg::Matrixd inv = osg::Matrixd::inverse(
            cam->getViewMatrix() * cam->getProjectionMatrix());
        osg::Vec4d nearP = osg::Vec4d(nx, ny, -1.0, 1.0) * inv;
        osg::Vec4d farP = osg::Vec4d(nx, ny, 1.0, 1.0) * inv;
        if (std::fabs(nearP.w()) < 1e-9 || std::fabs(farP.w()) < 1e-9) return false;
        osg::Vec3d a(nearP.x() / nearP.w(), nearP.y() / nearP.w(), nearP.z() / nearP.w());
        osg::Vec3d b(farP.x() / farP.w(), farP.y() / farP.w(), farP.z() / farP.w());
        origin.set((float)a.x(), (float)a.y(), (float)a.z());
        dir.set((float)(b.x() - a.x()), (float)(b.y() - a.y()), (float)(b.z() - a.z()));
        dir.normalize();
        return true;
    };
    auto rayPlane = [](const osg::Vec3& origin, const osg::Vec3& dir,
                       const osg::Vec3& point, const osg::Vec3& normal, osg::Vec3& hit) -> bool
    {
        float denom = dir * normal;
        if (std::fabs(denom) < 1e-8f) return false;
        float t = ((point - origin) * normal) / denom;
        hit = origin + dir * t;
        return true;
    };
    auto pickLandmark = [&](float x, float y, osgViewer::View* view) -> int
    {
        if (legacyMorph || uiMode != 1 || !showLandmarks) return -1;
        const std::vector<humansculpt::FaceLandmarkDef>& lms = humansculpt::faceLandmarks();
        osg::Camera* cam = view ? view->getCamera() : NULL;
        osg::Viewport* vp = cam ? cam->getViewport() : NULL;
        if (!cam || !vp || lms.empty()) return -1;
        const std::vector<osg::Vec3>& pos = deformer->getDeformedUniquePositions();
        osg::Matrix viewProj = cam->getViewMatrix() * cam->getProjectionMatrix();
        osg::Matrix window = vp->computeWindowMatrix();
        float threshold = std::max(10.0f, (float)vp->height() / 55.0f);
        float best = threshold * threshold; int bestIndex = -1;
        for (size_t i = 0; i < lms.size(); ++i)
        {
            int v = lms[i].vertex;
            if (v < 0 || v >= (int)pos.size()) continue;
            const osg::Vec3& p = pos[(size_t)v];
            osg::Vec4 clip = osg::Vec4(p.x(), p.y(), p.z(), 1.0f) * viewProj;
            if (clip.w() <= 1e-6f) continue;
            osg::Vec4 win = osg::Vec4(clip.x() / clip.w(), clip.y() / clip.w(),
                                      clip.z() / clip.w(), 1.0f) * window;
            float dx = (float)win.x() - x, dy = (float)win.y() - y;
            float d2 = dx * dx + dy * dy;
            if (d2 < best) { best = d2; bestIndex = (int)i; }
        }
        return bestIndex;
    };
    auto landmarkDrag = [&](int index, float x, float y, osgViewer::View* view, int phase)
    {
        if (legacyMorph || uiMode != 1) return;
        const std::vector<humansculpt::FaceLandmarkDef>& lms = humansculpt::faceLandmarks();
        if (index < 0 || index >= (int)lms.size()) return;
        if (phase == 0)
        {
            selectedLandmark = index;
            refreshHud(); updateLandmarkOverlay();
            if (index < (int)state.sculpt.pinned.size() && state.sculpt.pinned[(size_t)index]) return;
            osg::Vec3 origin, dir;
            if (!makeViewRay(view, x, y, origin, dir)) return;
            const std::vector<osg::Vec3>& pos = deformer->getDeformedUniquePositions();
            int v = lms[(size_t)index].vertex;
            osg::Vec3 landmarkWorld = (v >= 0 && v < (int)pos.size()) ? pos[(size_t)v] : osg::Vec3();
            dragPlanePoint = landmarkWorld; dragPlaneNormal = dir;
            if (!rayPlane(origin, dir, dragPlanePoint, dragPlaneNormal, dragStartHit))
                dragStartHit = landmarkWorld;
            state.sculpt.ensureSize();
            dragStartOffset = (index < (int)state.sculpt.landmarkOffsetsM.size())
                            ? state.sculpt.landmarkOffsetsM[(size_t)index] : osg::Vec3();
            dragHeadInv = osg::Matrix::inverse(deformer->getHeadDeformDelta());
            dragHeadInv.setTrans(0.0f, 0.0f, 0.0f); // vector delta: linear part only
            dragLandmarkIndex = index;
            landmarkDragActive = true;
            landmarkDragUndoPushed = false;
        }
        else if (phase == 1 && landmarkDragActive && dragLandmarkIndex >= 0)
        {
            if (dragLandmarkIndex < (int)state.sculpt.pinned.size() &&
                state.sculpt.pinned[(size_t)dragLandmarkIndex]) return;
            osg::Vec3 origin, dir, hit;
            if (!makeViewRay(view, x, y, origin, dir)) return;
            if (!rayPlane(origin, dir, dragPlanePoint, dragPlaneNormal, hit)) return;
            osg::Vec3 worldDelta = hit - dragStartHit;
            osg::Vec3 baseDelta = worldDelta * dragHeadInv;
            osg::Vec3 newOffset = dragStartOffset + baseDelta;
            int mirror = state.sculpt.mirrorOf(dragLandmarkIndex);
            if (state.sculpt.symmetry && mirror == dragLandmarkIndex) newOffset.x() = 0.0f;
            osg::Vec3 cur = state.sculpt.landmarkOffsetsM[(size_t)dragLandmarkIndex];
            if ((newOffset - cur).length2() < 1e-12f) return;
            humansculpt::ProjectState next = state;
            next.sculpt.ensureSize();
            next.sculpt.landmarkOffsetsM[(size_t)dragLandmarkIndex] = newOffset;
            if (next.sculpt.symmetry && mirror != dragLandmarkIndex &&
                mirror >= 0 && mirror < (int)next.sculpt.landmarkOffsetsM.size() &&
                !(mirror < (int)next.sculpt.pinned.size() && next.sculpt.pinned[(size_t)mirror]))
                next.sculpt.landmarkOffsetsM[(size_t)mirror] =
                    osg::Vec3(-newOffset.x(), newOffset.y(), newOffset.z());
            if (!landmarkDragUndoPushed)
            {
                undoStack.push_back(state);
                if (undoStack.size() > 100) undoStack.erase(undoStack.begin());
                redoStack.clear();
                landmarkDragUndoPushed = true;
            }
            state = next;
            applyState();
        }
        else if (phase == 2)
        {
            landmarkDragActive = false; dragLandmarkIndex = -1; landmarkDragUndoPushed = false;
        }
    };

    std::string uiExportPrefix;
    bool uiExportFormats[5] = { true, true, true, false, true };
    osg::ref_ptr<humansculpt::SculptUI> sculptUI;
    osg::ref_ptr<osgVerse::ImGuiManager> imgui;
    if (showImgui)
    {
        const std::string exeDir = osgVerse::ProcessAuxiliary::executableDir();
        uiExportPrefix = (exeDir.empty() ? std::string(".") : exeDir + "/..") +
                         "/humansculpt/export/character";
        sculptUI = new humansculpt::SculptUI;
        humansculpt::SculptUIContext& ctx = sculptUI->context();
        ctx.state = &state; ctx.deformer = deformer; ctx.asset = &asset; ctx.player = player;
        ctx.correctives = poseCorrectives.get(); ctx.materials = &materials;
        ctx.animClips = &animClips; ctx.animDir = &animDir; ctx.uiMode = &uiMode;
        ctx.animCurrent = &animCurrent; ctx.animPaused = &animPaused;
        ctx.animRootMotion = &animRootMotion; ctx.animSpeed = &animSpeed;
        ctx.poseCorrectivesLoaded = &poseCorrectivesLoaded;
        ctx.poseCorrectivesEnabled = &poseCorrectivesEnabled;
        ctx.renderMode = &renderMode; ctx.projectPath = &projectPath;
        ctx.exportPrefix = &uiExportPrefix; ctx.exportFormats = uiExportFormats;
        ctx.showLandmarks = &showLandmarks; ctx.selectedLandmark = &selectedLandmark;
        // ImGui callbacks run in the camera POST_DRAW pass: only record the state
        // change here and let the main loop apply it before the next viewer.frame().
        ctx.commitState = [&](const humansculpt::ProjectState& next) { commitStateDeferred(next); };
        ctx.pushUndo = [&]()
        {
            undoStack.push_back(state);
            if (undoStack.size() > 100) undoStack.erase(undoStack.begin());
            redoStack.clear();
        };
        ctx.applyState = [&]() { uiApplyPending = true; };
        ctx.undo = [&]()
        {
            if (undoStack.empty()) return;
            redoStack.push_back(state);
            state = undoStack.back(); undoStack.pop_back();
            uiApplyPending = true;
        };
        ctx.redo = [&]()
        {
            if (redoStack.empty()) return;
            undoStack.push_back(state);
            state = redoStack.back(); redoStack.pop_back();
            uiApplyPending = true;
        };
        ctx.canUndo = [&]() { return !undoStack.empty(); };
        ctx.canRedo = [&]() { return !redoStack.empty(); };
        ctx.randomBody = [&]()
        {
            unsigned int newSeed = (state.body.seed + 1u) & 0x7FFFFFFFu;
            if (newSeed == 0) newSeed = 1;
            humansculpt::ProjectState next = state;
            randomizeBody(next.body, newSeed);
            next.body.selected = state.body.selected; next.body.seed = newSeed;
            commitStateDeferred(next);
        };
        ctx.loadClip = [&](int index, float ratio, bool paused)
        { return loadAnimationClip(index, ratio, paused); };
        ctx.seekClip = [&](float ratio)
        {
            if (animCurrent < 0 || animCurrent >= (int)animClips.size()) return;
            const std::string& clip = animClips[(size_t)animCurrent];
            player->seek(clip, std::max(0.0f, std::min(1.0f, ratio)));
            if (animPaused) player->setPlaying(false, false);
            refreshHud();
        };
        ctx.setPaused = [&](bool paused)
        {
            if (animCurrent < 0 || animCurrent >= (int)animClips.size()) return;
            const std::string& clip = animClips[(size_t)animCurrent];
            if (paused) { player->setPlaying(false, false); animPaused = true; }
            else
            {
                float ratio = std::max(0.0f, std::min(1.0f, player->getTimeRatio(clip)));
                player->select(clip, 1.0f, true, true);
                player->setPlaybackSpeed(clip, animSpeed);
                player->seek(clip, ratio);
                player->setPlaying(true, false);
                animPaused = false;
            }
            refreshHud();
        };
        ctx.setRootMotion = [&](bool rootMotion)
        {
            if (animRootMotion == rootMotion) return;
            float ratio = 0.0f;
            if (animCurrent >= 0 && !animLoadedClip.empty())
                ratio = std::max(0.0f, std::min(1.0f, player->getTimeRatio(animLoadedClip)));
            animRootMotion = rootMotion;
            if (animCurrent >= 0) loadAnimationClip(animCurrent, ratio, animPaused);
            refreshHud();
        };
        ctx.setSpeed = [&](float speed)
        {
            animSpeed = speed;
            if (animCurrent >= 0 && animCurrent < (int)animClips.size())
                player->setPlaybackSpeed(animClips[(size_t)animCurrent], speed);
            refreshHud();
        };
        ctx.setPoseCorrectives = [&](bool enabled)
        { setPoseCorrectivesEnabled(enabled); refreshHud(); };
        ctx.applyRenderMode = [&]() { applyRenderMode(); };
        ctx.updateLandmarks = [&]() { updateLandmarkOverlay(); refreshHud(); };
        ctx.refreshHud = [&]() { refreshHud(); };
        ctx.resetCamera = [&]() { if (manipulator) manipulator->home(0.0); };
        ctx.frameFaceCamera = [&]() { frameFaceCamera(); };
        ctx.saveProject = [&]()
        {
            if (projectPath.empty())
            {
                OSG_WARN << "[HumanSculpt] No project path set (use --project <file.json>)."
                         << std::endl; return;
            }
            std::error_code ec; ghc::filesystem::path p(projectPath);
            if (p.has_parent_path()) ghc::filesystem::create_directories(p.parent_path(), ec);
            std::string saveError;
            if (humansculpt::saveProjectState(projectPath, state, &saveError))
                OSG_NOTICE << "[HumanSculpt] Project saved: " << projectPath << std::endl;
            else OSG_WARN << "[HumanSculpt] " << saveError << std::endl;
        };
        ctx.exportAction = [&](const std::string& prefix, const std::vector<std::string>& formats,
                               std::string* exportError) -> bool
        {
            if (prefix.empty())
            { if (exportError) *exportError = "Empty export prefix"; return false; }
            osg::ref_ptr<humansculpt::MhrMorphDeformer> exporter =
                new humansculpt::MhrMorphDeformer(asset);
            exporter->setBodyParameters(state.body);
            exporter->setFaceState(state.face, state.sculpt);
            std::vector<float> exprWeights;
            humansculpt::computeProjectExpressionWeights(state, exprWeights);
            exporter->setExpression(exprWeights);
            exporter->recompute();
            std::string localError;
            bool ok = humansculpt::exportCharacter(prefix, formats, asset, *exporter, state,
                                                   &localError);
            if (ok) OSG_NOTICE << "[HumanSculpt] Exported character to '" << prefix
                               << "' (" << formats.size() << " format(s))" << std::endl;
            else
            {
                OSG_WARN << "[HumanSculpt] Export failed: " << localError << std::endl;
                if (exportError) *exportError = localError;
            }
            return ok;
        };
        imgui = new osgVerse::ImGuiManager;
        if (hasUiFont && !uiFontArg.empty()) imgui->setChineseSimplifiedFont(uiFontArg);
        imgui->initialize(sculptUI.get());
        imgui->addToView(&viewer);
        OSG_NOTICE << "[HumanSculpt] ImGui interface enabled (" << animClips.size()
                   << " animation clips, " << (materialsLoaded ? "materials" : "clay")
                   << ")." << std::endl;
    }

    if (legacyMorph)
    {
        viewer.addEventHandler(new MorphKeyHandler([&](int mode)
        {
            unsigned int seed = currentSeed;
            if (mode >= MORPH_RANDOM_IDENTITY) seed = (currentSeed + 1u) & 0x7FFFFFFFu;
            applyMorphMode(mode, seed);
        }));
        applyMorphMode(currentMode, currentSeed);
    }
    else
    {
        viewer.addEventHandler(new LandmarkMouseHandler(
            [&](float x, float y, osgViewer::View* v)
            {
                if (showImgui && ImGui::GetCurrentContext() && ImGui::GetIO().WantCaptureMouse)
                    return -1;
                return pickLandmark(x, y, v);
            },
            [&](int idx, float x, float y, osgViewer::View* v, int phase)
            {
                if (phase == 0 && showImgui && ImGui::GetCurrentContext() &&
                    ImGui::GetIO().WantCaptureMouse) return;
                landmarkDrag(idx, x, y, v, phase);
            }));

        viewer.addEventHandler(new RawKeyHandler([&](int key, int mods) -> bool
        {
            if (showImgui && ImGui::GetCurrentContext() && ImGui::GetIO().WantCaptureKeyboard)
                return false;
            bool ctrl = (mods & osgGA::GUIEventAdapter::MODKEY_CTRL) != 0;
            bool shift = (mods & osgGA::GUIEventAdapter::MODKEY_SHIFT) != 0;
            if (ctrl && (key == 'z' || key == 'Z' || key == 26)) { undoState(); return true; }
            if (ctrl && (key == 'y' || key == 'Y' || key == 25)) { redoState(); return true; }
            if (key == osgGA::GUIEventAdapter::KEY_Space || key == ' ')
            {
                if (animCurrent < 0)
                {
                    if (!loadAnimationClip(0, 0.0f, false) && infoText) refreshHud();
                }
                else if (animPaused)
                {
                    const std::string& clip = animClips[(size_t)animCurrent];
                    float ratio = std::max(0.0f, std::min(1.0f, player->getTimeRatio(clip)));
                    player->select(clip, 1.0f, true, true);
                    player->setPlaybackSpeed(clip, animSpeed);
                    player->seek(clip, ratio);
                    player->setPlaying(true, false);
                    animPaused = false; refreshHud();
                }
                else
                {
                    player->setPlaying(false, false);
                    animPaused = true; refreshHud();
                }
                return true;
            }
            if (key == 'g' || key == 'G')
            {
                if (!animClips.empty())
                {
                    int next = (animCurrent < 0) ? 0 : (animCurrent + 1) % (int)animClips.size();
                    if (loadAnimationClip(next, 0.0f, false) && infoText) refreshHud();
                }
                return true;
            }
            if (key == 't' || key == 'T')
            {
                if (!legacyMorph)
                {
                    if (animCurrent >= 0 && !animLoadedClip.empty())
                    {
                        float ratio = player->getTimeRatio(animLoadedClip);
                        animRootMotion = !animRootMotion;
                        loadAnimationClip(animCurrent, std::max(0.0f, ratio), animPaused);
                    }
                    else animRootMotion = !animRootMotion;
                    if (infoText) refreshHud();
                }
                return true;
            }
            if (key == osgGA::GUIEventAdapter::KEY_Tab)
            {
                uiMode = (uiMode == 0) ? 1 : 0;
                refreshHud(); updateLandmarkOverlay();
                return true;
            }
            if (uiMode == 0)
            {
                const std::vector<humansculpt::BodySliderDef>& defs =
                    humansculpt::BodyParameters::definitions();
                if (key == osgGA::GUIEventAdapter::KEY_Up || key == osgGA::GUIEventAdapter::KEY_Down)
                {
                    int n = (int)defs.size(); if (n <= 0) return true;
                    int delta = (key == osgGA::GUIEventAdapter::KEY_Up) ? -1 : 1;
                    int sel = (state.body.selected + delta) % n; if (sel < 0) sel += n;
                    state.body.selected = sel; refreshHud(); return true;
                }
                if (key == osgGA::GUIEventAdapter::KEY_Left || key == osgGA::GUIEventAdapter::KEY_Right)
                {
                    int n = (int)defs.size(); if (n <= 0) return true;
                    int sel = std::max(0, std::min(n - 1, state.body.selected));
                    int step = (key == osgGA::GUIEventAdapter::KEY_Left) ? -1 : 1;
                    if (shift) step *= 5;
                    humansculpt::ProjectState next = state;
                    next.body.setValue(sel, state.body.values[(size_t)sel] + defs[(size_t)sel].step * step);
                    next.body.preset = "custom"; next.body.blend.clear();
                    commitState(next); return true;
                }
                if (key == '0')
                {
                    humansculpt::ProjectState next = state;
                    next.body.reset(); next.body.seed = state.body.seed;
                    next.body.selected = state.body.selected;
                    commitState(next); return true;
                }
                if (key >= '1' && key <= '6')
                {
                    const std::vector<std::string>& names = humansculpt::BodyParameters::presetNames();
                    int idx = key - '1';
                    if (idx >= 0 && idx < (int)names.size())
                    {
                        humansculpt::ProjectState next = state;
                        if (next.body.applyPreset(names[(size_t)idx]))
                        {
                            next.body.seed = state.body.seed; next.body.selected = state.body.selected;
                            commitState(next);
                        }
                    }
                    return true;
                }
                if (key == 'n' || key == 'N')
                {
                    unsigned int newSeed = (state.body.seed + 1u) & 0x7FFFFFFFu;
                    if (newSeed == 0) newSeed = 1;
                    humansculpt::ProjectState next = state;
                    randomizeBody(next.body, newSeed);
                    next.body.selected = state.body.selected; next.body.seed = newSeed;
                    commitState(next); return true;
                }
                return false;
            }

            // Face mode
            const std::vector<humansculpt::FaceSliderDef>& fdefs = humansculpt::faceSliderDefs();
            const std::vector<humansculpt::FaceLandmarkDef>& lms = humansculpt::faceLandmarks();
            if (key == osgGA::GUIEventAdapter::KEY_Up || key == osgGA::GUIEventAdapter::KEY_Down)
            {
                int n = (int)fdefs.size(); if (n <= 0) return true;
                int delta = (key == osgGA::GUIEventAdapter::KEY_Up) ? -1 : 1;
                int sel = (state.face.selected + delta) % n; if (sel < 0) sel += n;
                state.face.selected = sel; refreshHud(); return true;
            }
            if (key == osgGA::GUIEventAdapter::KEY_Left || key == osgGA::GUIEventAdapter::KEY_Right)
            {
                int n = (int)fdefs.size(); if (n <= 0) return true;
                int sel = std::max(0, std::min(n - 1, state.face.selected));
                int step = (key == osgGA::GUIEventAdapter::KEY_Left) ? -1 : 1;
                if (shift) step *= 5;
                humansculpt::ProjectState next = state;
                next.face.setValue(sel, state.face.values[(size_t)sel] + fdefs[(size_t)sel].step * step);
                next.face.preset = "custom"; next.face.blend.clear();
                commitState(next); return true;
            }
            if (key == '0')
            {
                humansculpt::ProjectState next = state;
                next.face.reset(); next.face.selected = state.face.selected;
                next.sculpt.clearAll(); next.expressionPreset = "neutral";
                commitState(next); return true;
            }
            if (key >= '1' && key <= '6')
            {
                const std::vector<std::string>& names = humansculpt::facePresetNames();
                int idx = key - '1';
                if (idx >= 0 && idx < (int)names.size())
                {
                    humansculpt::ProjectState next = state;
                    if (next.face.applyPreset(names[(size_t)idx]))
                    {
                        next.face.selected = state.face.selected;
                        commitState(next);
                    }
                }
                return true;
            }
            if (key == 'v' || key == 'V')
            {
                const std::vector<humansculpt::FaceExpressionDef>& exprs =
                    humansculpt::faceExpressionDefs();
                if (!exprs.empty())
                {
                    int cur = 0;
                    for (size_t i = 0; i < exprs.size(); ++i)
                        if (exprs[i].id == state.expressionPreset) { cur = (int)i; break; }
                    int nextIdx = (cur + (shift ? (int)exprs.size() - 1 : 1)) % (int)exprs.size();
                    humansculpt::ProjectState next = state;
                    next.expressionPreset = exprs[(size_t)nextIdx].id;
                    commitState(next);
                }
                return true;
            }
            if (key == 'l' || key == 'L')
            {
                if (!lms.empty())
                {
                    selectedLandmark = (selectedLandmark + 1) % (int)lms.size();
                    refreshHud(); updateLandmarkOverlay();
                }
                return true;
            }
            if (key == 'm' || key == 'M')
            {
                showLandmarks = !showLandmarks; refreshHud(); updateLandmarkOverlay(); return true;
            }
            if (key == 'p' || key == 'P')
            {
                if (!lms.empty())
                {
                    state.sculpt.ensureSize();
                    int idx = std::max(0, std::min((int)lms.size() - 1, selectedLandmark));
                    humansculpt::ProjectState next = state;
                    next.sculpt.ensureSize();
                    bool newState = !(next.sculpt.pinned[(size_t)idx] != 0);
                    next.sculpt.pinned[(size_t)idx] = newState ? 1 : 0;
                    int mirror = next.sculpt.mirrorOf(idx);
                    if (next.sculpt.symmetry && mirror != idx && mirror >= 0 && mirror < (int)lms.size())
                        next.sculpt.pinned[(size_t)mirror] = newState ? 1 : 0;
                    commitState(next);
                }
                return true;
            }
            if (key == 'o' || key == 'O')
            {
                humansculpt::ProjectState next = state;
                next.sculpt.symmetry = !state.sculpt.symmetry;
                commitState(next); return true;
            }
            if (key == 'c' || key == 'C')
            {
                humansculpt::ProjectState next = state;
                next.sculpt.clearAll();
                commitState(next); return true;
            }
            if (key == 'f' || key == 'F')
            {
                frameFaceCamera();
                return true;
            }
            // Keyboard landmark nudges in base space (A/D X, W/S Y, Q/E Z).
            {
                osg::Vec3 delta(0.0f, 0.0f, 0.0f);
                float step = 0.002f * (shift ? 5.0f : 1.0f);
                if (key == 'a' || key == 'A') delta.x() = -step;
                else if (key == 'd' || key == 'D') delta.x() = step;
                else if (key == 'w' || key == 'W') delta.y() = step;
                else if (key == 's' || key == 'S') delta.y() = -step;
                else if (key == 'q' || key == 'Q') delta.z() = -step;
                else if (key == 'e' || key == 'E') delta.z() = step;
                if (delta.length2() > 0.0f && !lms.empty())
                {
                    int idx = std::max(0, std::min((int)lms.size() - 1, selectedLandmark));
                    state.sculpt.ensureSize();
                    if (idx < (int)state.sculpt.pinned.size() && state.sculpt.pinned[(size_t)idx])
                        return true;
                    humansculpt::ProjectState next = state;
                    next.sculpt.ensureSize();
                    next.sculpt.addLandmarkOffset(idx, delta, next.sculpt.symmetry);
                    commitState(next);
                    return true;
                }
            }
            return false;
        }));
        if (uiMode == 1) frameFaceCamera();
        applyState();
        if (hasAnimation && !animationArg.empty())
        {
            int idx = -1;
            for (size_t i = 0; i < animClips.size(); ++i)
                if (animClips[i] == animationArg) { idx = (int)i; break; }
            if (idx < 0)
            {
                OSG_WARN << "[HumanSculpt] Unknown animation '" << animationArg << "' (available:";
                for (size_t i = 0; i < animClips.size(); ++i) OSG_WARN << " " << animClips[i];
                OSG_WARN << ")." << std::endl;
            }
            else
            {
                bool paused = animPausedArg || hasAnimTime;
                if (loadAnimationClip(idx, 0.0f, paused) && hasAnimTime && !animTimeArg.empty())
                {
                    float t = (float)atof(animTimeArg.c_str());
                    const std::string& clip = animClips[(size_t)idx];
                    float dur = player->getDuration(clip);
                    float ratio = (dur > 1e-4f) ? std::max(0.0f, std::min(1.0f, t / dur)) : 0.0f;
                    player->seek(clip, ratio);
                    player->setPlaying(false, false);
                    animPaused = true;
                    OSG_NOTICE << "[HumanSculpt] Animation '" << clip << "' paused at "
                               << std::fixed << std::setprecision(2) << std::min(t, dur)
                               << " s (ratio " << ratio << ")." << std::endl;
                }
            }
        }
    }
    if (infoText && !noHud) refreshHud();
    if (!legacyMorph) updateLandmarkOverlay();

    osg::Timer_t lastHudTick = osg::Timer::instance()->tick();
    while (!viewer.done())
    {
        if (uiApplyPending)
        {
            uiApplyPending = false;
            applyStateNow();
        }
        if (!legacyMorph) updateLandmarkOverlay();
        if (materialsLoaded)
        {
            osg::Matrix invView = osg::Matrix::inverse(viewer.getCamera()->getViewMatrix());
            materials.setCameraWorldPosition(invView.getTrans());
        }
        if (showSkeleton && skeletonRoot.valid())
            player->applyTransforms(*skeletonRoot, true, true, jointShape.get(), 0);
        viewer.frame();
        if (animCurrent >= 0 && !animPaused && infoText)
        {
            osg::Timer_t now = osg::Timer::instance()->tick();
            if (osg::Timer::instance()->delta_s(lastHudTick, now) > 0.1)
            {
                lastHudTick = now; refreshHud();
            }
        }
    }

    // Tear down while the viewer/GL context is still alive: make sure no
    // rendering thread can still run the ImGui POST_DRAW panel or read the
    // meshes, detach the per-frame modifier (it captures local state that dies
    // before the scene graph), then release the scene before locals go away.
    viewer.stopThreading();
    if (player.valid())
        player->setMeshModifier(osgVerse::PlayerAnimation::MeshModifierFunc());
    if (imgui.valid())
    {
        osg::GraphicsContext* gc = viewer.getCamera() ? viewer.getCamera()->getGraphicsContext() : NULL;
        if (gc) gc->makeCurrent();
        imgui->shutdown();
    }
    viewer.setSceneData(NULL);
    if (!legacyMorph && !projectPath.empty() && (!agentMode || explicitProject))
    {
        std::error_code ec;
        ghc::filesystem::path p(projectPath);
        if (p.has_parent_path()) ghc::filesystem::create_directories(p.parent_path(), ec);
        std::string saveError;
        if (humansculpt::saveProjectState(projectPath, state, &saveError))
            OSG_NOTICE << "[HumanSculpt] Project saved: " << projectPath << std::endl;
        else OSG_WARN << "[HumanSculpt] " << saveError << std::endl;
    }
    return osgVerse::getAgentExitCode();
}
