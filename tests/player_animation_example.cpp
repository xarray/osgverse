#include <osg/io_utils>
#include <osg/Point>
#include <osg/PolygonMode>
#include <osg/MatrixTransform>
#include <osg/Geometry>
#include <osg/ValueObject>
#include <osgDB/ReadFile>
#include <osgDB/FileUtils>
#include <osgDB/WriteFile>
#include <osgGA/GUIEventHandler>
#include <osgGA/TrackballManipulator>
#include <osgGA/StateSetManipulator>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>
#include <pipeline/Global.h>
#include <pipeline/Utilities.h>
#include <animation/PlayerAnimation.h>
#include <animation/BlendShapeAnimation.h>
#include <readerwriter/LoadSceneFBX.h>
#include <readerwriter/Utilities.h>
#include <modeling/Utilities.h>
#include <ui/Utilities.h>
#include <algorithm>
#include <iostream>
#include <sstream>
#include <vector>

#ifndef _DEBUG
#include <backward.hpp>  // for better debug info
namespace backward { backward::SignalHandling sh; }
#endif

class FindAnimationVisitor : public osg::NodeVisitor
{
public:
    FindAnimationVisitor() : osg::NodeVisitor(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN) {}
    std::map<osgVerse::PlayerAnimation*, osg::Geode*> animations;

    virtual void apply(osg::Node& node)
    { traverse(node); }

    virtual void apply(osg::Geode& geode)
    {
        osgVerse::PlayerAnimation* anim = dynamic_cast<osgVerse::PlayerAnimation*>(geode.getUpdateCallback());
        if (anim) animations[anim] = &geode; traverse(geode);
    }
};

std::map<osgVerse::PlayerAnimation*, osg::Geode*> findAnimationManagers(osg::Node* node)
{
    FindAnimationVisitor fav;
    if (node != NULL) node->accept(fav);
    return fav.animations;
}

namespace
{
    bool hasAnimation(osgVerse::PlayerAnimation* player, const std::string& name)
    {
        if (player == NULL) return false;
        std::vector<std::string> names = player->getAnimationNames();
        return std::find(names.begin(), names.end(), name) != names.end();
    }

    /** Controls playback of the loaded clips: Stop pauses the current clip, Continue resumes it,
        Next switches to the next loaded clip. Mouse buttons and keyboard shortcuts both call
        into the same methods, and the HUD status text is refreshed after each change. */
    class AnimationController : public osgGA::GUIEventHandler
    {
    public:
        AnimationController(const std::vector<osgVerse::PlayerAnimation*>& players,
                            const std::vector<std::string>& animations, osgText::Text* statusText)
            : _players(players), _animations(animations), _statusText(statusText),
              _current(0), _paused(false), _restPose(false) {}

        void setStatusText(osgText::Text* text) { _statusText = text; updateStatus(); }

        void setInitialIndex(int index, bool paused)
        {
            if (_animations.empty()) { _paused = paused; updateStatus(); return; }
            _current = osg::clampBetween(index, 0, (int)_animations.size() - 1);
            _paused = paused; applyCurrent(true);
        }

        void setRestPose(bool rest)
        {
            _restPose = rest;
            if (rest && _paused && !_animations.empty())
            {
                for (size_t i = 0; i < _players.size(); ++i)
                    _players[i]->setPlaying(false, true);
                updateStatus();
            }
        }

        void stop()
        {
            if (_animations.empty()) return;
            _paused = true; _restPose = false;
            for (size_t i = 0; i < _players.size(); ++i)
                _players[i]->setPlaying(false, false);
            updateStatus();
        }

        void play()
        {
            if (_animations.empty()) return;
            if (_paused && !_restPose)
            {
                // seek() resets the sampler start time so playback continues from the paused frame
                const std::string& name = _animations[_current];
                for (size_t i = 0; i < _players.size(); ++i)
                {
                    if (!hasAnimation(_players[i], name)) continue;
                    float ratio = _players[i]->getTimeRatio(name);
                    _players[i]->seek(name, ratio);
                }
            }
            _paused = false; _restPose = false;
            const std::string& name = _animations[_current];
            for (size_t i = 0; i < _players.size(); ++i)
            {
                if (!hasAnimation(_players[i], name)) continue;
                if (_animations.size() > 0 && _players[i]->getAnimationWeight(name) <= 0.0f)
                    _players[i]->select(name, 1.0f, true, true);
                _players[i]->setPlaying(true, false);
            }
            updateStatus();
        }

        void next()
        {
            if (_animations.empty()) return;
            _current = (_current + 1) % (int)_animations.size();
            _paused = false; _restPose = false;
            applyCurrent(true);
        }

        void togglePause()
        {
            if (_paused) play(); else stop();
        }

        virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&)
        {
            if (ea.getEventType() != osgGA::GUIEventAdapter::KEYDOWN) return false;
            switch (ea.getKey())
            {
            case ' ': togglePause(); return true;
            case 's': case 'S': stop(); return true;
            case 'p': case 'P': play(); return true;
            case 'n': case 'N':
            case osgGA::GUIEventAdapter::KEY_Right: next(); return true;
            default: break;
            }
            return false;
        }

    protected:
        void applyCurrent(bool resetTime)
        {
            if (_animations.empty()) { updateStatus(); return; }
            const std::string& name = _animations[_current];
            for (size_t i = 0; i < _players.size(); ++i)
            {
                osgVerse::PlayerAnimation* player = _players[i];
                if (!hasAnimation(player, name)) continue;
                player->select(name, 1.0f, true, true);
                if (resetTime) player->seek(name, 0.0f);
                player->setPlaying(!_paused, false);
                if (_paused && _restPose) player->setPlaying(false, true);
            }
            updateStatus();
        }

        void updateStatus()
        {
            if (_statusText == NULL) return;
            std::ostringstream ss;
            if (_animations.empty())
                ss << "No animation loaded for this character.";
            else
            {
                const std::string& name = _animations[_current];
                float duration = 0.0f;
                for (size_t i = 0; i < _players.size(); ++i)
                {
                    if (!hasAnimation(_players[i], name)) continue;
                    duration = _players[i]->getDuration(name); break;
                }
                ss << "Animation: " << name << "  (" << (_current + 1) << "/" << _animations.size()
                   << ", " << duration << "s)    State: "
                   << (_paused ? (_restPose ? "STOPPED (rest pose)" : "STOPPED") : "PLAYING");
            }
            ss << "\nButtons: Stop / Continue / Next    Keys: S = stop, P = continue, N = next, Space = toggle";
            _statusText->setText(ss.str(), osgText::String::ENCODING_UTF8);
        }

        std::vector<osgVerse::PlayerAnimation*> _players;
        std::vector<std::string> _animations;
        osgText::Text* _statusText;
        int _current;
        bool _paused, _restPose;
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
            unsigned int screenW = 0, screenH = 0;
            osgVerse::obtainScreenResolution(screenW, screenH);
            width = (int)screenW; height = (int)screenH;
        }
        if (width <= 0 || height <= 0) { width = 1920; height = 1080; }
    }

    void addHudButton(osgVerse::HeadUpDisplayCanvas& hud, const std::string& id,
                      const std::wstring& label, int fontSize, int width, int height,
                      osgVerse::HeadUpDisplayCanvas::OnClickEvent ev)
    {
        hud.createText(id, label, fontSize, width, height, "buttons",
                       osgVerse::HeadUpDisplayCanvas::FREE, osgVerse::HeadUpDisplayCanvas::CENTER);
        hud.setAsButton(id, ev, osg::Vec3(0.18f, 0.22f, 0.30f), osg::Vec3(0.10f, 0.14f, 0.22f),
                        osg::Vec3(0.26f, 0.34f, 0.46f));
    }
}

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments = osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    bool noSkinning = arguments.read("--no-skinning"), noAnimation = arguments.read("--no-animation");
    bool showOriginal = arguments.read("--show-original"), noHud = arguments.read("--no-hud");
    int jointToOutput = -1, rootBoneId = 0; arguments.read("--root-bone", rootBoneId);
    if (arguments.read("--joint-skinning", jointToOutput)) noAnimation = true;
    std::string animDir; bool customAnimDir = arguments.read("--anim-dir", animDir);

    // The HUD canvas is built in pixel coordinates: read --agent-size before the agent handler
    // consumes it, so automated captures get a canvas matching the (resized) window
    int hudWidth = 0, hudHeight = 0; queryHudSize(arguments, hudWidth, hudHeight);

    osg::ref_ptr<osg::MatrixTransform> skeleton = new osg::MatrixTransform;
    osg::ref_ptr<osg::MatrixTransform> playerRoot = new osg::MatrixTransform;
    std::string animToPlay; arguments.read("--animation", animToPlay);
    std::string bsToPlay; arguments.read("--blendshape", bsToPlay);
    float bsWeight = 1.0f; arguments.read("--blendshape-weight", bsWeight);

    // Create the viewer before reading models, so that --agent* options are consumed here and
    // will not be treated as file names by osgDB::readNodeFiles()
    osgViewer::Viewer viewer;
    viewer.addEventHandler(new osgViewer::StatsHandler);
    viewer.addEventHandler(new osgViewer::WindowSizeHandler);
    viewer.addEventHandler(new osgGA::StateSetManipulator(viewer.getCamera()->getStateSet()));
    viewer.setCameraManipulator(new osgGA::TrackballManipulator);
    osgVerse::configureViewerForAgent(arguments, &viewer);  // --agent capture support

    osg::ref_ptr<osg::MatrixTransform> root = new osg::MatrixTransform;
#if defined(OSG_GLES2_AVAILABLE) || defined(OSG_GLES3_AVAILABLE) || defined(OSG_GL3_AVAILABLE)
    root->getOrCreateStateSet()->setAttribute(osgVerse::createDefaultProgram("baseTexture"));
    root->getOrCreateStateSet()->addUniform(new osg::Uniform("baseTexture", (int)0));
#endif
    root->addChild(playerRoot.get());
    root->addChild(osgDB::readNodeFile("axes.osgt"));

    std::map<osgVerse::PlayerAnimation*, osg::Geode*> animManagers;
    osg::ref_ptr<osgDB::Options> opt = new osgDB::Options("DisabledPBR=1");
    // Only pass real local files to osgDB::readNodeFiles(): it treats every non-option token as a
    // file name, so a run with options only (e.g. the --agent* ones) would load nothing at all
    std::vector<std::string> playerFiles;
    for (int i = 1; i < arguments.argc(); ++i)
    {
        std::string name = arguments[i];
        if (!osg::ArgumentParser::isOption(name.c_str()) && osgDB::fileExists(name))
            playerFiles.push_back(name);
    }
    std::string defaultModel = BASE_DIR + "/models/Characters/mixamo/MixamoBot.fbx";
    osg::ref_ptr<osg::Node> player = playerFiles.empty()
        ? osgDB::readNodeFile(defaultModel, opt.get())
        : osgDB::readNodeFiles(playerFiles, opt.get());
    if (!player.valid())
    {
        OSG_WARN << "[PlayerAnimation] Failed to load character model."
                 << (playerFiles.empty() ? (" Default file: " + defaultModel) : "") << std::endl;
        return 1;
    }
    playerRoot->addChild(player.get());
    animManagers = findAnimationManagers(player.get());
    playerRoot->addChild(skeleton.get());

    if (animManagers.empty())
        OSG_WARN << "[PlayerAnimation] No PlayerAnimation callback found in the model." << std::endl;

    std::vector<osgVerse::PlayerAnimation*> playerList;
    for (std::map<osgVerse::PlayerAnimation*, osg::Geode*>::iterator it = animManagers.begin();
         it != animManagers.end(); ++it) playerList.push_back(it->first);

    // Load animation-only FBX clips onto the base character. This works for Mixamo exports:
    // the clip files only contain the skeleton and take, and are matched by bone name/parent
    if (animDir.empty()) animDir = BASE_DIR + "/models/Characters/mixamo/";
    if (!animDir.empty() && animDir[animDir.size() - 1] != '/' && animDir[animDir.size() - 1] != '\\')
        animDir += '/';

    bool hasMixamoSkeleton = false;
    for (size_t i = 0; i < playerList.size(); ++i)
    {
        if (playerList[i]->getSkeletonJointIndex("mixamorig:Hips") >= 0)
        { hasMixamoSkeleton = true; break; }
    }

    std::vector<std::string> loadedAnimations;
    if (!playerList.empty() && (hasMixamoSkeleton || customAnimDir))
    {
        const char* clipNames[] = { "Climbing", "Dying", "Kneeling", "Taunt", "WalkStrafeLeft" };
        for (size_t i = 0; i < sizeof(clipNames) / sizeof(clipNames[0]); ++i)
        {
            std::string clipName = clipNames[i], file = animDir + clipName + ".fbx";
            if (!osgDB::fileExists(file))
            {
                OSG_NOTICE << "[PlayerAnimation] Clip file not found, skipped: " << file << std::endl;
                continue;
            }

            bool loaded = false;
            for (size_t j = 0; j < playerList.size(); ++j)
            {
                osgVerse::FbxAnimationLoadReport report;
                if (osgVerse::loadFbxAnimation(file, *(playerList[j]), clipName, &report))
                    loaded = true;
                else
                {
                    OSG_WARN << "[PlayerAnimation] Skip clip '" << clipName << "' for character '"
                             << playerList[j]->getName() << "': "
                             << (report.hasMismatch() ? "skeleton mismatch" : "invalid animation data")
                             << " (see warning above; retargeting is not implemented yet)" << std::endl;
                }
            }
            if (loaded) loadedAnimations.push_back(clipName);
        }
        if (loadedAnimations.empty())
            OSG_WARN << "[PlayerAnimation] No mixamo animation clip could be loaded from " << animDir << std::endl;
        else
        {
            OSG_NOTICE << "[PlayerAnimation] Loaded " << loadedAnimations.size()
                       << " animation clip(s) for the character." << std::endl;
        }
    }

    if (showOriginal)
    {
        osgVerse::QuickObjectVisitor qov; qov.setNodeMaskOverride(0xffffffff);  // to visit nodes with mask=0
        qov.setNodeFinder([](osg::Object& node)
            {
                bool isOriginal = false; node.getUserValue("OriginalPlayerMesh", isOriginal);
                if (isOriginal)
                {
                    static_cast<osg::Node&>(node).setNodeMask(0xffffffff);
                    static_cast<osg::Node&>(node).getOrCreateStateSet()->setAttributeAndModes(
                        new osg::PolygonMode(osg::PolygonMode::FRONT_AND_BACK, osg::PolygonMode::LINE));
                }
                return false;
            });
        root->accept(qov);  // find original player node and display it, for comparing with ozz one
    }

    for (std::map<osgVerse::PlayerAnimation*, osg::Geode*>::iterator it = animManagers.begin();
         it != animManagers.end(); ++it)
    {
        osgVerse::PlayerAnimation* animManager = it->first;
        OSG_NOTICE << "*** Character " << animManager->getName() << " ***" << std::endl;

        // Joints
        std::vector<osgVerse::PlayerAnimation::ThisAndParent> joints = animManager->getSkeletonIndices();
        OSG_NOTICE << "  Joints " << joints.size() << ":" << std::endl;
        for (size_t i = 0; i < joints.size(); ++i)
        {
            osgVerse::PlayerAnimation::ThisAndParent p = joints[i];
            OSG_NOTICE << "    " << p.first << ": " << animManager->getSkeletonJointName(p.first)
                       << ", parent ID = " << p.second << std::endl;
        }

        // Blendshapes
        OSG_NOTICE << "  Blendshapes " << animManager->getNumBlendShapeCallbacks() << ":" << std::endl;
        for (size_t i = 0; i < animManager->getNumBlendShapeCallbacks(); ++i)
        {
            osgVerse::BlendShapeAnimation* bs = animManager->getBlendShapeCallback(i);
            if (!bs) continue;  // It is common to have an empty BS callback... Check it by yourself

            OSG_NOTICE << "    " << bs->getName() << ": ";
            for (size_t j = 0; j < bs->getNumBlendShapes(); ++j)
                OSG_NOTICE << bs->getBlendShapeData(j)->name << ", ";
            OSG_NOTICE << "... Total: " << bs->getNumBlendShapes() << std::endl;
        }
        if (!bsToPlay.empty())
            animManager->setBlendShape(bsToPlay, bsWeight);  // For blendshape test

        // Animations
        std::vector<std::string> animations = animManager->getAnimationNames();
        OSG_NOTICE << "  Animations " << animations.size() << ":" << std::endl;
        for (size_t i = 0; i < animations.size(); ++i)
        {
            const std::string& animName = animations[i];
            OSG_NOTICE << "    " << animName << ": T = " << animManager->getDuration(animName) << std::endl;
        }

        // To play/pause animation, or show only rest pose
        animManager->setPlaying(!noAnimation, noAnimation);
        animManager->setDrawingSkinning(!noSkinning);

        // Add a validator if your character can't be shown correctly...
        animManager->setSkinningValidator([](osg::Vec3* src, osg::Vec3* dst, int start, int count)
            {
                static int s_validatingCount = 0; unsigned int invalidNum = 0;
                if (s_validatingCount++ > 100) { memcpy(dst + start, src, sizeof(osg::Vec3) * count); return; }

                for (int k = 0; k < count; ++k)
                {
                    osg::Vec3& vec = src[k];
                    if (!vec.valid() || vec.length() > 1e5) invalidNum++;
                    else dst[start + k] = vec;
                }

                if (invalidNum > 0)
                {
                    std::cout << "Skinning has invalid data: " << invalidNum << "/" << count << "\n";
                    s_validatingCount = 0;  // so to always print invalid information
                }
            });
    }

    // Displayed animation list: loaded FBX clips first, otherwise the model's own animations
    std::vector<std::string> displayAnimations = loadedAnimations;
    if (displayAnimations.empty() && !playerList.empty())
        displayAnimations = playerList.front()->getAnimationNames();
    int startAnimation = 0;
    if (!animToPlay.empty())
    {
        for (size_t i = 0; i < displayAnimations.size(); ++i)
        {
            if (displayAnimations[i].find(animToPlay) != std::string::npos)
            { startAnimation = (int)i; break; }
        }
    }

    // Scene root: the character under 'root', and the HUD camera as an independent sibling so
    // that it does not inherit the root state set used by GL3/GLES modes
    osg::ref_ptr<osg::Group> sceneRoot = new osg::Group;
    sceneRoot->addChild(root.get());

    osg::ref_ptr<AnimationController> controller =
        new AnimationController(playerList, displayAnimations, NULL);
    osgVerse::HeadUpDisplayCanvas hudCanvas;
    if (!noHud)
    {
        int canvasW = hudWidth, canvasH = hudHeight;
        osg::Camera* hudCamera = hudCanvas.create(canvasW, canvasH);
        sceneRoot->addChild(hudCamera);

        int fontSize = osg::maximum(18, canvasH / 36);
        int statusW = canvasW - 40, statusH = osg::maximum(80, canvasH / 7);
        hudCanvas.createText("status", L"", fontSize, statusW, statusH, "root",
                             osgVerse::HeadUpDisplayCanvas::FREE,
                             osgVerse::HeadUpDisplayCanvas::BOTTOM | osgVerse::HeadUpDisplayCanvas::LEFT);
        osgText::Text* statusText = hudCanvas.texts["status"].get();
        if (statusText != NULL)
        {
            statusText->setAlignment(osgText::Text::LEFT_TOP);
            statusText->setPosition(osg::Vec3(20.0f, (float)canvasH - 20.0f, 0.0f));
            statusText->setColor(osg::Vec4(0.95f, 0.97f, 1.0f, 1.0f));
            statusText->setBackdropType(osgText::Text::OUTLINE);
            statusText->setBackdropColor(osg::Vec4(0.0f, 0.0f, 0.0f, 1.0f));
            statusText->setBackdropOffset(0.07f);
            statusText->setDataVariance(osg::Object::DYNAMIC);
        }

        int btnW = osg::maximum(150, canvasW / 7), btnH = osg::maximum(40, canvasH / 14);
        // JUSTIFY_START keeps earlier buttons at their final x while later ones are added: the
        // canvas snapshot of item rects is taken at createText() time, and the default centered
        // row would shift them when siblings are inserted afterwards
        osgVerse::HeadUpDisplayCanvas::ChildLayout row = static_cast<osgVerse::HeadUpDisplayCanvas::ChildLayout>(
            osgVerse::HeadUpDisplayCanvas::ROW | osgVerse::HeadUpDisplayCanvas::JUSTIFY_START);
        hudCanvas.createText("buttons", L"", fontSize, btnW * 3, btnH, "root", row,
                             osgVerse::HeadUpDisplayCanvas::BOTTOM | osgVerse::HeadUpDisplayCanvas::RIGHT);
        addHudButton(hudCanvas, "btn_stop", L"Stop", fontSize, btnW, btnH,
                     [controller]() { controller->stop(); });
        addHudButton(hudCanvas, "btn_continue", L"Continue", fontSize, btnW, btnH,
                     [controller]() { controller->play(); });
        addHudButton(hudCanvas, "btn_next", L"Next", fontSize, btnW, btnH,
                     [controller]() { controller->next(); });
        controller->setStatusText(statusText);
    }

    controller->setInitialIndex(startAnimation, noAnimation);
    controller->setRestPose(noAnimation);
    viewer.addEventHandler(controller.get());

    viewer.setSceneData(sceneRoot.get());
    viewer.setUpViewOnSingleScreen(0);

    if (jointToOutput >= 0)
    {
        // Display specified joint weight data (as colors of vertices)
        for (std::map<osgVerse::PlayerAnimation*, osg::Geode*>::iterator it = animManagers.begin();
             it != animManagers.end(); ++it)
        {
            osgVerse::PlayerAnimation* animManager = it->first;
            //(*animManager)(it->second, viewer.getUpdateVisitor());

            std::vector<osgVerse::PlayerAnimation::ThisAndParent> joints = animManager->getSkeletonIndices();
            osgVerse::PlayerAnimation::VertexWeights weights = animManager->getSkeletonVertexWeights();
            for (size_t i = 0; i < joints.size(); ++i)
            {
                osgVerse::PlayerAnimation::ThisAndParent p = joints[i];
                std::string jointName = animManager->getSkeletonJointName(p.first);
                if (jointToOutput != p.first) continue;

                osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array;
                osg::ref_ptr<osg::Vec4Array> ca = new osg::Vec4Array;
                for (osgVerse::PlayerAnimation::VertexWeights::iterator itr = weights.begin();
                    itr != weights.end(); ++itr)
                {
                    const std::vector<osgVerse::PlayerAnimation::JointAndWeight>& jointList = itr->second;
                    for (size_t j = 0; j < jointList.size(); ++j)
                    {
                        if (jointList[j].first != p.first) continue;
                        float w = jointList[j].second; va->push_back(itr->first);
                        ca->push_back(osg::Vec4(1.0f, 0.0f, w, 1.0f));
                    }
                }

                osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
                geom->setVertexArray(va.get());
                geom->setColorArray(ca.get()); geom->setColorBinding(osg::Geometry::BIND_PER_VERTEX);
                geom->addPrimitiveSet(new osg::DrawArrays(GL_POINTS, 0, va->size()));
#if !defined(OSG_GLES2_AVAILABLE) && !defined(OSG_GLES3_AVAILABLE) && !defined(OSG_GL3_AVAILABLE)
                geom->getOrCreateStateSet()->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
                geom->getOrCreateStateSet()->setAttributeAndModes(new osg::Point(5.0f));
#endif

                osg::ref_ptr<osg::Geode> jointGeode = new osg::Geode;
                jointGeode->addDrawable(geom.get());
                skeleton->addChild(jointGeode.get());
                //osgDB::writeNodeFile(*jointGeode, "joint_skinning.osg");
            }
        }
    }

    float axisScale = player.valid() ? player->getBound().radius() * 0.05f : 1.0f;
    osg::ref_ptr<osg::MatrixTransform> axis = new osg::MatrixTransform;
    axis->setMatrix(osg::Matrix::scale(axisScale, axisScale, axisScale));
    axis->addChild(osgDB::readNodeFile("axes.osgt"));
    while (!viewer.done())
    {
        for (std::map<osgVerse::PlayerAnimation*, osg::Geode*>::iterator it = animManagers.begin();
             it != animManagers.end(); ++it) it->first->applyTransforms(*skeleton, true, true, axis.get(), rootBoneId);
        viewer.frame();

        // Report the imported data once, so that a wrong import convention (mesh vs skeleton
        // spaces) can be noticed without looking at the image
        static int s_frameCount = 0;
        if (++s_frameCount == 10)
        {
            if (player.valid())
            {
                osg::BoundingSphere bs = player->getBound();
                OSG_NOTICE << "[Test] Original model bounds: center = " << bs.center()
                           << ", radius = " << bs.radius() << std::endl;
            }
            for (std::map<osgVerse::PlayerAnimation*, osg::Geode*>::iterator it = animManagers.begin();
                 it != animManagers.end(); ++it)
            {
                it->second->computeBound();
                osg::BoundingSphere bs = it->second->getBound();
                osg::BoundingBox kb = it->first->computeSkeletonBounds();
                OSG_NOTICE << "[Test] Skinned mesh bounds: center = " << bs.center()
                           << ", radius = " << bs.radius() << "; skeleton bounds = ("
                           << kb._min << ") - (" << kb._max << ")" << std::endl;
            }
        }
    }
    //osgDB::writeNodeFile(*player, "test_skeleton.osg");
    return 0;
}
