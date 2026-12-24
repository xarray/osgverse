#ifndef GAME_RACING_UI_H
#define GAME_RACING_UI_H

#include <osg/ref_ptr>
#include <ui/ImGui.h>
#include <ui/ImGuiComponents.h>
#include <string>
#include <vector>
#include "RacingGame.h"

namespace racing
{
    class RacingUI : public osgVerse::ImGuiContentHandler
    {
    public:
        RacingUI(RacingGame* game);
        virtual void runInternal(osgVerse::ImGuiManager* mgr);

    protected:
        void drawLoading(osgVerse::ImGuiManager* mgr);
        void drawStart(osgVerse::ImGuiManager* mgr);
        void drawGarage(osgVerse::ImGuiManager* mgr);
        void drawRaceHud(osgVerse::ImGuiManager* mgr);
        void drawPauseModal(osgVerse::ImGuiManager* mgr);
        void drawResultModal(osgVerse::ImGuiManager* mgr);
        void drawHelpModal(osgVerse::ImGuiManager* mgr);
        void drawButtonsSetup();
        void updateButtonTexts();
        void drawOptionRow(const char* label, const std::vector<std::string>& items, int& value,
                           float x, float y, float width, float itemH);
        void drawMinimap(ImDrawList* dl, float x, float y, float w, float h);
        void drawTower(ImDrawList* dl, float x, float y, float w);
        void drawHudPanels(ImDrawList* dl, float W, float H);
        std::string formatTime(double sec) const;
        ImFont* uiFont() const;

        RacingGame* _game;
        char _nicknameBuf[32];
        std::string _errorText;
        double _splitShowUntil;
        int _lastSplitShown;
        double _lastSplitTimeShown;
        osg::Vec2 _minimapMin, _minimapMax;
        std::vector<osg::Vec2> _mapPoints;

        osg::ref_ptr<osgVerse::Button> _playButton, _startButton, _backButton;
        osg::ref_ptr<osgVerse::Button> _resumeButton, _restartButton, _changeButton;
        osg::ref_ptr<osgVerse::Button> _resultNextButton, _resultRetryButton, _resultChangeButton;
        osg::ref_ptr<osgVerse::Button> _helpCloseButton, _howToButton, _leaderboardButton;
    };
}

#endif
