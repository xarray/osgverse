#include <osg/io_utils>
#include <osg/ArgumentParser>
#include <osg/Group>
#include <osg/MatrixTransform>
#include <osg/ShapeDrawable>
#include <osg/Material>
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
#include <readerwriter/Utilities.h>
#include <modeling/Utilities.h>
#include <ui/Utilities.h>
#include <osgText/Text>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iomanip>
#include <iostream>
#include <sstream>
#include "MhrAsset.h"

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
                (ea.getKey() == 'r' || ea.getKey() == 'R'))
            {
                if (_manipulator.valid()) _manipulator->home(0.0);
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
    bool showSkeleton = arguments.read("--skeleton");
    bool verifyMorph = arguments.read("--verify-morph");
    bool verifyBody = arguments.read("--verify-body");
    std::string morphArg; bool hasMorphArg = arguments.read("--morph", morphArg);
    std::string bodyPresetArg, bodyAssignArg, projectArg, bodySeedArg;
    bool hasBodyPreset = arguments.read("--body-preset", bodyPresetArg);
    bool hasBodyAssign = arguments.read("--body", bodyAssignArg);
    bool hasBodySeed = arguments.read("--body-seed", bodySeedArg);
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

    const std::string configFile = findSiblingFile(modelFile, "mhr_body_params.json");
    if (!configFile.empty())
    {
        std::string configError;
        if (humansculpt::BodyParameters::loadConfig(configFile, &configError))
            OSG_NOTICE << "[HumanSculpt] Body preset config: " << configFile << std::endl;
        else OSG_WARN << "[HumanSculpt] " << configError << std::endl;
    }

    if (verifyBody)
    {
        osg::ref_ptr<humansculpt::MhrMorphDeformer> tester = new humansculpt::MhrMorphDeformer(asset);
        bool ok = verifyBodyDeformer(*tester, asset);
        OSG_NOTICE << "[HumanSculpt] Body verification " << (ok ? "PASSED" : "FAILED") << std::endl;
        return ok ? 0 : 1;
    }

    osgViewer::Viewer viewer;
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
    player->setMeshModifier([deformer](int meshIndex, float* positions, float* normals, int vertexCount)
    {
        deformer->modify(meshIndex, positions, normals, vertexCount);
    });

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

    const bool legacyMorph = hasMorphArg;
    int currentMode = MORPH_NEUTRAL;
    unsigned int currentSeed = morphSeed;
    const float effectiveScale = (morphScale > 0.0f) ? morphScale : 1.0f;
    if (hasMorphArg && !parseMorphMode(morphArg, currentMode))
        OSG_WARN << "[HumanSculpt] Unknown --morph value '" << morphArg
                 << "', using neutral." << std::endl;

    humansculpt::BodyParameters bodyParams;
    bodyParams.seed = bodySeed ? bodySeed : 1u;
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
            if (bodyParams.loadProject(projectPath, &loadError))
                OSG_NOTICE << "[HumanSculpt] Loaded project: " << projectPath
                           << " (preset " << bodyParams.preset << ")" << std::endl;
            else OSG_WARN << "[HumanSculpt] " << loadError << std::endl;
        }
        if (hasBodySeed) bodyParams.seed = bodySeed ? bodySeed : 1u;
        if (hasBodyPreset)
        {
            if (bodyPresetArg == "random")
            {
                randomizeBody(bodyParams, bodyParams.seed);
                OSG_NOTICE << "[HumanSculpt] Applied random body preset (seed "
                           << bodyParams.seed << ")" << std::endl;
            }
            else if (bodyParams.applyPreset(bodyPresetArg))
                OSG_NOTICE << "[HumanSculpt] Applied body preset: " << bodyPresetArg << std::endl;
            else
                OSG_WARN << "[HumanSculpt] Unknown body preset '" << bodyPresetArg << "'" << std::endl;
        }
        if (hasBodyAssign)
        {
            int applied = applyBodyAssignments(bodyAssignArg, bodyParams);
            if (applied > 0) bodyParams.preset = "custom";
        }
        bodyParams.selected = std::max(0, std::min(
            (int)humansculpt::BodyParameters::definitions().size() - 1, bodyParams.selected));
    }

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
        else
        {
            const std::vector<humansculpt::BodySliderDef>& defs =
                humansculpt::BodyParameters::definitions();
            int sel = std::max(0, std::min((int)defs.size() - 1, bodyParams.selected));
            const humansculpt::BodySliderDef& sd = defs[(size_t)sel];
            float value = (sel < (int)bodyParams.values.size()) ? bodyParams.values[(size_t)sel] : 0.0f;
            float frac = (sd.maxValue > sd.minValue) ? (value - sd.minValue) / (sd.maxValue - sd.minValue) : 0.0f;
            frac = std::max(0.0f, std::min(1.0f, frac));
            int fill = (int)std::floor(frac * 24.0f + 0.5f);
            ss << "Game_HumanSculpt  |  Meta Momentum Human Rig v1.2.2 (LOD0)  |  M2 Body\n"
               << "Vertices " << asset.vertexCount << " unique / " << asset.renderVertexCount
               << " render   Triangles " << (asset.indexCount / 3)
               << "   Joints " << asset.jointCount << "\n"
               << "Body preset: " << bodyParams.preset << "   seed " << bodyParams.seed
               << "   active identity " << countActive(id) << "/"
               << humansculpt::MhrAsset::IdentityShapes << "   expression "
               << countActive(ex) << "/" << humansculpt::MhrAsset::ExpressionShapes << "\n"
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
               << "Keys: Up/Down select | Left/Right adjust (Shift x5) | 0 reset | 1-6 presets | N random\n"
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

    std::vector<humansculpt::BodyParameters> undoStack, redoStack;
    auto applyBodyState = [&]()
    {
        deformer->setBodyParameters(bodyParams);
        deformer->recompute();
        if (!player->updateBindPose(deformer->getRestJointBindings(), deformer->getInverseBindPoses()))
            OSG_WARN << "[HumanSculpt] updateBindPose() failed." << std::endl;
        refreshHud();
        const std::vector<humansculpt::BodySliderDef>& defs =
            humansculpt::BodyParameters::definitions();
        int sel = std::max(0, std::min((int)defs.size() - 1, bodyParams.selected));
        osg::BoundingBox bb = deformer->computeBounds();
        OSG_NOTICE << "[HumanSculpt] Body preset=" << bodyParams.preset
                   << " seed=" << bodyParams.seed << " selected=" << defs[(size_t)sel].id
                   << "=" << bodyParams.values[(size_t)sel] << " height="
                   << std::fixed << std::setprecision(3) << (bb.yMax() - bb.yMin())
                   << " m floor=" << bb.yMin() << " update=" << deformer->getLastUpdateMs()
                   << " ms bounds=" << formatBounds(bb) << std::endl;
    };
    auto commitBody = [&](const humansculpt::BodyParameters& next)
    {
        if (!bodyParams.sameValues(next))
        {
            undoStack.push_back(bodyParams);
            if (undoStack.size() > 100) undoStack.erase(undoStack.begin());
            redoStack.clear();
        }
        bodyParams = next;
        applyBodyState();
    };
    auto undoBody = [&]()
    {
        if (undoStack.empty()) return;
        redoStack.push_back(bodyParams);
        bodyParams = undoStack.back(); undoStack.pop_back();
        applyBodyState();
    };
    auto redoBody = [&]()
    {
        if (redoStack.empty()) return;
        undoStack.push_back(bodyParams);
        bodyParams = redoStack.back(); redoStack.pop_back();
        applyBodyState();
    };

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
        viewer.addEventHandler(new BodyKeyHandler([&](int cmd, int arg)
        {
            const std::vector<humansculpt::BodySliderDef>& defs =
                humansculpt::BodyParameters::definitions();
            const std::vector<std::string>& names = humansculpt::BodyParameters::presetNames();
            if (cmd == BODY_CMD_SELECT)
            {
                int n = (int)defs.size();
                int sel = (bodyParams.selected + arg) % n;
                if (sel < 0) sel += n;
                bodyParams.selected = sel;
                refreshHud();
            }
            else if (cmd == BODY_CMD_ADJUST)
            {
                int sel = std::max(0, std::min((int)defs.size() - 1, bodyParams.selected));
                humansculpt::BodyParameters next = bodyParams;
                float value = bodyParams.values[(size_t)sel] + defs[(size_t)sel].step * arg;
                next.setValue(sel, value); next.preset = "custom";
                commitBody(next);
            }
            else if (cmd == BODY_CMD_RESET)
            {
                humansculpt::BodyParameters next = bodyParams;
                next.reset(); next.seed = bodyParams.seed; next.selected = bodyParams.selected;
                commitBody(next);
            }
            else if (cmd == BODY_CMD_PRESET)
            {
                if (arg >= 0 && arg < (int)names.size())
                {
                    humansculpt::BodyParameters next = bodyParams;
                    if (next.applyPreset(names[(size_t)arg]))
                    {
                        next.seed = bodyParams.seed; next.selected = bodyParams.selected;
                        commitBody(next);
                    }
                }
            }
            else if (cmd == BODY_CMD_RANDOM)
            {
                unsigned int newSeed = (bodyParams.seed + 1u) & 0x7FFFFFFFu;
                if (newSeed == 0) newSeed = 1;
                humansculpt::BodyParameters next = bodyParams;
                randomizeBody(next, newSeed);
                next.selected = bodyParams.selected; next.seed = newSeed;
                commitBody(next);
            }
            else if (cmd == BODY_CMD_UNDO) undoBody();
            else if (cmd == BODY_CMD_REDO) redoBody();
        }));
        applyBodyState();
    }
    if (infoText && !noHud) refreshHud();

    while (!viewer.done())
    {
        if (showSkeleton && skeletonRoot.valid())
            player->applyTransforms(*skeletonRoot, true, true, jointShape.get(), 0);
        viewer.frame();
    }

    if (!legacyMorph && !projectPath.empty() && (!agentMode || explicitProject))
    {
        std::error_code ec;
        std::filesystem::path p(projectPath);
        if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
        std::string saveError;
        if (bodyParams.saveProject(projectPath, &saveError))
            OSG_NOTICE << "[HumanSculpt] Project saved: " << projectPath << std::endl;
        else OSG_WARN << "[HumanSculpt] " << saveError << std::endl;
    }
    return osgVerse::getAgentExitCode();
}
