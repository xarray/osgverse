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
#include <cmath>
#include <cstdlib>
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
    osg::ArgumentParser arguments = osgVerse::globalInitialize(
        argc, argv, osgVerse::defaultInitParameters());
    osg::setNotifyHandler(new osgVerse::ConsoleHandler);
    bool noHud = arguments.read("--no-hud");
    bool showSkeleton = arguments.read("--skeleton");
    bool verifyMorph = arguments.read("--verify-morph");
    std::string morphArg; bool hasMorphArg = arguments.read("--morph", morphArg);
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

    int currentMode = MORPH_NEUTRAL;
    unsigned int currentSeed = morphSeed;
    const float effectiveScale = (morphScale > 0.0f) ? morphScale : 1.0f;
    if (hasMorphArg && !parseMorphMode(morphArg, currentMode))
        OSG_WARN << "[HumanSculpt] Unknown --morph value '" << morphArg
                 << "', using neutral." << std::endl;

    std::function<void()> refreshHud = [&]()
    {
        if (!infoText) return;
        const std::vector<float>& id = deformer->getIdentity();
        const std::vector<float>& ex = deformer->getExpression();
        osg::BoundingBox bb = deformer->computeBounds();
        std::ostringstream ss;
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

    viewer.addEventHandler(new MorphKeyHandler([&](int mode)
    {
        unsigned int seed = currentSeed;
        if (mode >= MORPH_RANDOM_IDENTITY) seed = (currentSeed + 1u) & 0x7FFFFFFFu;
        applyMorphMode(mode, seed);
    }));

    applyMorphMode(currentMode, currentSeed);
    if (infoText && !noHud) refreshHud();

    while (!viewer.done())
    {
        if (showSkeleton && skeletonRoot.valid())
            player->applyTransforms(*skeletonRoot, true, true, jointShape.get(), 0);
        viewer.frame();
    }
    return osgVerse::getAgentExitCode();
}
