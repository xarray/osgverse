#include <pipeline/Pipeline.h>
#include <pipeline/Utilities.h>
#include <readerwriter/Utilities.h>
#include <ui/Utilities.h>
#include <EnttBridge.h>
#include <osgGA/TrackballManipulator>
#include <osgViewer/Viewer>
#include <osgText/Text>
#include "TetrisGame.h"
#include "TetrisScene.h"

namespace
{
    class TetrisInputHandler : public osgGA::GUIEventHandler
    {
    public:
        TetrisInputHandler(game::TetrisGame* g, osgViewer::Viewer* v) : _game(g), _viewer(v) {}

        virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&)
        {
            if (ea.getEventType() != osgGA::GUIEventAdapter::KEYDOWN) return false;
            switch (ea.getKey())
            {
            case 'w': case 'W': _game->move(0, 1); break;
            case 's': case 'S': _game->move(0, -1); break;
            case 'a': case 'A': _game->move(-1, 0); break;
            case 'd': case 'D': _game->move(1, 0); break;
            case 'q': case 'Q': _game->rotate(0); break;
            case 'e': case 'E': _game->rotate(1); break;
            case 'r': case 'R': _game->rotate(2); break;
            case osgGA::GUIEventAdapter::KEY_Space: _game->hardDrop(); break;
            case 'p': case 'P': _game->togglePause(); break;
            case osgGA::GUIEventAdapter::KEY_Return: _game->start(); break;
            case osgGA::GUIEventAdapter::KEY_Escape: _viewer->setDone(true); break;
            default: return false;
            }
            return true;
        }

    protected:
        game::TetrisGame* _game;
        osgViewer::Viewer* _viewer;
    };

    void setHudText(osgVerse::HeadUpDisplayCanvas& hud, const std::string& id,
                    const std::wstring& value)
    {
        osgText::Text* text = hud.texts[id].get();
        if (text) text->setText(value.c_str());
    }
}

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments = osgVerse::globalInitialize(
        argc, argv, osgVerse::defaultInitParameters());
    osg::setNotifyHandler(new osgVerse::ConsoleHandler);

    osg::ref_ptr<osg::Group> root = new osg::Group;
    osg::Group* board = game::createBoard();
    root->addChild(board);
    osgVerse::Pipeline::setPipelineMask(*board, DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK);

    osgVerse::EnttWorld world;
    world.setRoot(board);
    game::TetrisGame gameLogic(world, board);

    osgVerse::HeadUpDisplayCanvas hud;
    root->addChild(hud.create(1920, 1080));

    typedef osgVerse::HeadUpDisplayCanvas HUD;
    hud.createText("title", L"3D Tetris", 46, 460, 70, "root", HUD::FREE, HUD::TOP);
    hud.createText("score", L"Score: 0", 30, 460, 50, "root", HUD::FREE, HUD::TOP | HUD::LEFT);
    hud.createText("next", L"Next: ?", 26, 320, 46, "root", HUD::FREE, HUD::TOP | HUD::RIGHT);
    hud.createText("status", L"", 28, 520, 50, "root", HUD::FREE, HUD::CENTER);
    hud.createText("controls", L"WASD move   Q/E/R rotate   SPACE drop   P pause   ENTER restart",
                   20, 980, 40, "root", HUD::FREE, HUD::BOTTOM);

    osgVerse::StandardPipelineViewer viewer(false, false);
    viewer.getCamera()->setClearColor(osg::Vec4(0.282f, 0.286f, 0.329f, 1.0f));
    osgGA::TrackballManipulator* manipulator = new osgGA::TrackballManipulator;
    manipulator->setHomePosition(osg::Vec3(11.0, 13.0, 27.0), osg::Vec3(0.0, 6.0, 0.0),
                                 osg::Vec3(0.0, 1.0, 0.0));
    viewer.setCameraManipulator(manipulator);
    viewer.addEventHandler(new TetrisInputHandler(&gameLogic, &viewer));
    viewer.setSceneData(root.get());
    viewer.setUpViewOnSingleScreen(0);
    viewer.realize();
    osgVerse::configureViewerForAgent(arguments, &viewer);
    gameLogic.start();

    double lastT = 0.016;
    while (!viewer.done())
    {
        double t = viewer.getFrameStamp()->getSimulationTime();
        double dt = (t > lastT) ? (t - lastT) : 0.016;
        lastT = t;
        gameLogic.update(dt);
        world.syncSceneNodes();

        setHudText(hud, "score", L"Score: " + std::to_wstring(gameLogic.score()) +
                   L"   High: " + std::to_wstring(gameLogic.highScore()));
        const std::string& nextName = game::pieceShapes()[gameLogic.next()].name;
        setHudText(hud, "next", L"Next: " + std::wstring(nextName.begin(), nextName.end()));
        setHudText(hud, "status", gameLogic.gameOver() ? L"GAME OVER - ENTER to restart" :
                   (gameLogic.paused() ? L"PAUSED" : L""));
        viewer.frame();
    }
    return osgVerse::getAgentExitCode();
}
