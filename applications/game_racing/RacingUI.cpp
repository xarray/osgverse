#include <osg/io_utils>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <iomanip>
#include "RacingUI.h"
using namespace osgVerse;

namespace racing
{
    static const ImU32 kColWhite  = IM_COL32(244, 245, 247, 255);
    static const ImU32 kColMuted  = IM_COL32(169, 176, 187, 255);
    static const ImU32 kColAccent = IM_COL32(255, 58, 47, 255);
    static const ImU32 kColPanel  = IM_COL32(13, 15, 20, 215);
    static const ImU32 kColPanel2 = IM_COL32(26, 29, 36, 232);
    static const ImU32 kColLine   = IM_COL32(255, 255, 255, 36);
    static const ImU32 kColGreen  = IM_COL32(95, 227, 154, 255);
    static const ImU32 kColPurple = IM_COL32(199, 155, 255, 255);
    static const ImU32 kColYellow = IM_COL32(255, 213, 79, 255);

    static ImVec4 vec4(const osg::Vec4& c) { return ImVec4(c.x(), c.y(), c.z(), c.w()); }
    static ImU32 u32(const osg::Vec4& c)
    { return IM_COL32((int)(c.x() * 255), (int)(c.y() * 255), (int)(c.z() * 255), (int)(c.w() * 255)); }

    static void text(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const std::string& s)
    {
        if (!dl || s.empty()) return;
        if (font) dl->AddText(font, size, pos, col, s.c_str());
        else dl->AddText(pos, col, s.c_str());
    }

    static float textWidth(ImFont* font, float size, const std::string& s)
    {
        if (s.empty()) return 0.0f;
        if (!font) return (float)s.size() * 7.0f;
        ImVec2 sz = font->CalcTextSizeA(size, FLT_MAX, 0.0f, s.c_str());
        return sz.x;
    }

    static void centeredText(ImDrawList* dl, ImFont* font, float size, float cx, float y, ImU32 col,
                             const std::string& s)
    {
        float w = textWidth(font, size, s); text(dl, font, size, ImVec2(cx - w * 0.5f, y), col, s);
    }

    static void roundedPanel(ImDrawList* dl, float x, float y, float w, float h, ImU32 col, float rounding = 6.0f)
    { dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), col, rounding); }

    static std::string fmtTime(double sec)
    {
        if (sec < 0.0) return "--";
        int m = (int)(sec / 60.0); double s = sec - m * 60.0;
        char buf[64]; std::snprintf(buf, sizeof(buf), "%d:%05.2f", m, s);
        return buf;
    }

    static void styleButton(Button* b, const std::string& name, const osg::Vec2& size,
                            const ImVec4& normal, const ImVec4& hovered, const ImVec4& active,
                            const osg::Vec4& textColor = osg::Vec4(1, 1, 1, 1))
    {
        b->name = name; b->size = size; b->styled = true;
        b->styleNormal = ImColor(normal); b->styleHovered = ImColor(hovered); b->styleActive = ImColor(active);
        (void)textColor;
    }

    RacingUI::RacingUI(RacingGame* game)
    :   _game(game), _splitShowUntil(0.0), _lastSplitShown(-1), _lastSplitTimeShown(-1.0)
    {
        std::memset(_nicknameBuf, 0, sizeof(_nicknameBuf));
        std::string n = game->nickname(); if (n.size() > 15) n.resize(15);
        std::memcpy(_nicknameBuf, n.c_str(), n.size());
        drawButtonsSetup();

        TrackLine& line = getTrackLine();
        _minimapMin.set(1e9f, 1e9f); _minimapMax.set(-1e9f, -1e9f);
        const std::vector<TrackLine::Point>& pts = line.points();
        _mapPoints.reserve(pts.size());
        for (size_t i = 0; i < pts.size(); ++i)
        {
            osg::Vec2 p(pts[i].pos.x(), pts[i].pos.y());
            _mapPoints.push_back(p);
            _minimapMin.x() = std::min(_minimapMin.x(), p.x()); _minimapMax.x() = std::max(_minimapMax.x(), p.x());
            _minimapMin.y() = std::min(_minimapMin.y(), p.y()); _minimapMax.y() = std::max(_minimapMax.y(), p.y());
        }
    }

    void RacingUI::drawButtonsSetup()
    {
        ImVec4 red(1.0f, 0.227f, 0.184f, 1.0f), redHover(1.0f, 0.353f, 0.310f, 1.0f), redActive(0.85f, 0.16f, 0.12f, 1.0f);
        ImVec4 dark(0.06f, 0.07f, 0.09f, 0.82f), darkHover(0.20f, 0.22f, 0.26f, 0.95f), darkActive(0.28f, 0.30f, 0.35f, 0.95f);
        ImVec4 grey(0.16f, 0.18f, 0.22f, 0.90f), greyHover(0.25f, 0.28f, 0.34f, 0.95f), greyActive(0.30f, 0.33f, 0.40f, 1.0f);

        _playButton = new Button("Join race"); styleButton(_playButton.get(), "Join race", osg::Vec2(150, 52), red, redHover, redActive);
        _playButton->callback = [this](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase*)
        {
            std::string nick(_nicknameBuf);
            while (!nick.empty() && (nick[0] == ' ' || nick[0] == '\t')) nick.erase(0, 1);
            while (!nick.empty() && (nick[nick.size() - 1] == ' ' || nick[nick.size() - 1] == '\t')) nick.pop_back();
            bool ok = nick.size() >= 3 && nick.size() <= 12;
            for (size_t i = 0; i < nick.size() && ok; ++i)
            { char c = nick[i]; if (c == ' ' || c == '\t') ok = false; }
            if (!ok) { _errorText = "Nickname must be 3-12 characters. Spaces and special characters are not allowed."; return; }
            _errorText.clear(); _game->setNickname(nick); _game->enterGarage();
        };
        _startButton = new Button("Start"); styleButton(_startButton.get(), "Start", osg::Vec2(300, 52), red, redHover, redActive);
        _startButton->callback = [this](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase*) { _game->startEvent(); };
        _backButton = new Button("Back"); styleButton(_backButton.get(), "Back", osg::Vec2(84, 36), dark, darkHover, darkActive);
        _backButton->callback = [this](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase*) { _game->backToStart(); };
        _resumeButton = new Button("Resume"); styleButton(_resumeButton.get(), "Resume", osg::Vec2(300, 46), red, redHover, redActive);
        _resumeButton->callback = [this](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase*) { _game->togglePause(); };
        _restartButton = new Button("Restart"); styleButton(_restartButton.get(), "Restart", osg::Vec2(300, 44), grey, greyHover, greyActive);
        _restartButton->callback = [this](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase*) { _game->restartCurrent(); };
        _changeButton = new Button("Change vehicle"); styleButton(_changeButton.get(), "Change vehicle / mode", osg::Vec2(300, 44), grey, greyHover, greyActive);
        _changeButton->callback = [this](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase*) { _game->changeVehicle(); };
        _resultNextButton = new Button("Race again"); styleButton(_resultNextButton.get(), "Race again", osg::Vec2(240, 46), red, redHover, redActive);
        _resultNextButton->callback = [this](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase*)
        {
            if (_game->state() == SCREEN_RESULT && _game->resultType() == RESULT_QUALI) _game->startRaceFromGrid();
            else if (_game->state() == SCREEN_RESULT) _game->restartCurrent();
        };
        _resultRetryButton = new Button("Retry lap"); styleButton(_resultRetryButton.get(), "Retry lap", osg::Vec2(150, 46), grey, greyHover, greyActive);
        _resultRetryButton->callback = [this](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase*) { _game->retryQualifying(); };
        _resultChangeButton = new Button("Change vehicle"); styleButton(_resultChangeButton.get(), "Change vehicle / mode", osg::Vec2(240, 46), grey, greyHover, greyActive);
        _resultChangeButton->callback = [this](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase*) { _game->changeVehicle(); };
        _helpCloseButton = new Button("Close"); styleButton(_helpCloseButton.get(), "Close##help", osg::Vec2(130, 44), red, redHover, redActive);
        _helpCloseButton->callback = [this](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase*) { _game->setShowHelp(false); };
        _howToButton = new Button("How to play"); styleButton(_howToButton.get(), "How to play##top", osg::Vec2(124, 34), dark, darkHover, darkActive);
        _howToButton->callback = [this](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase*) { _game->setShowHelp(true); };
        _leaderboardButton = new Button("Leaderboard"); styleButton(_leaderboardButton.get(), "Leaderboard##top", osg::Vec2(120, 34), dark, darkHover, darkActive);
        _leaderboardButton->callback = [this](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase*) { /* static panel */ };
        _resultChangeButton->name = "Change vehicle / mode##result";
        _changeButton->name = "Change vehicle / mode##pause";
    }

    ImFont* RacingUI::uiFont() const
    {
        for (std::map<std::string, ImFont*>::const_iterator it = ImGuiFonts.begin(); it != ImGuiFonts.end(); ++it)
            if (!it->first.empty() && it->second) return it->second;
        if (ImGui::GetCurrentContext() && ImGui::GetIO().Fonts && ImGui::GetIO().Fonts->Fonts.Size > 0)
            return ImGui::GetIO().Fonts->Fonts[0];
        return NULL;
    }

    void RacingUI::runInternal(ImGuiManager* mgr)
    {
        if (!_game || !ImGui::GetCurrentContext()) return;
        ImFont* font = uiFont();
        if (font) ImGui::PushFont(font);
        ImGuiIO& io = ImGui::GetIO();
        // Shared minimal style for full-screen overlay windows
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4, 4));

        switch (_game->state())
        {
        case SCREEN_LOADING: drawLoading(mgr); break;
        case SCREEN_START: drawStart(mgr); break;
        case SCREEN_GARAGE: drawGarage(mgr); break;
        case SCREEN_RACE: drawRaceHud(mgr); break;
        case SCREEN_RESULT: drawRaceHud(mgr); drawResultModal(mgr); break;
        default: break;
        }
        if (_game->showHelp()) drawHelpModal(mgr);
        ImGui::PopStyleVar(3);
        if (font) ImGui::PopFont();
    }

    void RacingUI::drawLoading(ImGuiManager* mgr)
    {
        (void)mgr; ImGuiIO& io = ImGui::GetIO(); float W = io.DisplaySize.x, H = io.DisplaySize.y;
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2(W, H));
        ImGui::Begin("##loading", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoInputs);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), IM_COL32(11, 13, 17, 255));
        ImFont* font = uiFont();
        float edge = std::max(20.0f, W * 0.035f);
        float size = std::min(110.0f, std::max(56.0f, W * 0.075f));
        float baseY = H - edge - size - 110.0f;
        // Wordmark RACE.VERSE at bottom-left
        std::string a = "RACE", dot = ".", b = "VERSE";
        float x = edge;
        text(dl, font, size, ImVec2(x, baseY), kColWhite, a);
        x += textWidth(font, size, a);
        text(dl, font, size, ImVec2(x, baseY), kColAccent, dot);
        x += textWidth(font, size, dot);
        text(dl, font, size * 0.62f, ImVec2(x + 4, baseY + size * 0.28f), kColWhite, b);

        float barY = baseY + size + 26.0f, barW = W - edge * 2.0f;
        dl->AddRectFilled(ImVec2(edge, barY), ImVec2(edge + barW, barY + 4.0f), IM_COL32(255, 255, 255, 32));
        float p = std::max(0.03f, std::min(1.0f, _game->loadingProgress()));
        dl->AddRectFilled(ImVec2(edge, barY), ImVec2(edge + barW * p, barY + 4.0f), kColAccent);
        text(dl, font, 15.0f, ImVec2(edge, barY + 16.0f), kColMuted, _game->loadingText());
        ImGui::End();
    }

    void RacingUI::drawStart(ImGuiManager* mgr)
    {
        ImGuiIO& io = ImGui::GetIO(); float W = io.DisplaySize.x, H = io.DisplaySize.y;
        ImGui::SetNextWindowPos(ImVec2(0, 0)); ImGui::SetNextWindowSize(ImVec2(W, H));
        ImGui::Begin("##start", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImFont* font = uiFont();

        // Left dark gradient and bottom fade
        dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(W * 0.68f, H), IM_COL32(8, 9, 12, 235), IM_COL32(8, 9, 12, 150),
                                    IM_COL32(8, 9, 12, 150), IM_COL32(8, 9, 12, 235));
        dl->AddRectFilledMultiColor(ImVec2(0, H * 0.72f), ImVec2(W, H), IM_COL32(8, 9, 12, 0), IM_COL32(8, 9, 12, 0),
                                    IM_COL32(8, 9, 12, 210), IM_COL32(8, 9, 12, 210));
        float edge = std::max(28.0f, W * 0.038f);

        // Header: wordmark + nav
        text(dl, font, 26.0f, ImVec2(edge, 26.0f), kColWhite, "RACE");
        float ww = textWidth(font, 26.0f, "RACE");
        text(dl, font, 26.0f, ImVec2(edge + ww, 26.0f), kColAccent, ".");
        text(dl, font, 26.0f, ImVec2(edge + ww + textWidth(font, 26.0f, ".") + 2.0f, 26.0f), kColWhite, "VERSE");

        float bx = W - edge - 124.0f;
        ImGui::SetCursorScreenPos(ImVec2(bx, 24.0f)); _howToButton->show(mgr, this);
        bx -= 124.0f;
        ImGui::SetCursorScreenPos(ImVec2(bx, 24.0f)); _leaderboardButton->show(mgr, this);

        // Hero block
        float titleSize = std::min(88.0f, std::max(48.0f, W * 0.058f));
        float tx = edge, ty = H * 0.28f;
        text(dl, font, titleSize, ImVec2(tx, ty), kColWhite, "Formula racing");
        text(dl, font, titleSize, ImVec2(tx, ty + titleSize * 1.02f), kColWhite, "simulator");
        text(dl, font, 18.0f, ImVec2(tx, ty + titleSize * 2.35f), IM_COL32(223, 226, 231, 255),
             "F1-style racing on the 1992 Spa circuit, with qualifying, pit stops and overtake mode.");

        float formY = ty + titleSize * 2.35f + 52.0f;
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(14, 13));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.03f, 0.035f, 0.047f, 0.78f));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0.05f, 0.055f, 0.07f, 0.9f));
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0.05f, 0.055f, 0.07f, 0.95f));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1, 1, 1, 0.45f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        ImGui::SetCursorScreenPos(ImVec2(tx, formY)); ImGui::SetNextItemWidth(280.0f);
        if (ImGui::InputText("##nick", _nicknameBuf, sizeof(_nicknameBuf))) _errorText.clear();
        ImGui::PopStyleVar(3); ImGui::PopStyleColor(4);
        ImGui::SetCursorScreenPos(ImVec2(tx + 292.0f, formY - 1.0f));
        _playButton->show(mgr, this);
        if (!_errorText.empty())
            text(dl, font, 14.0f, ImVec2(tx, formY + 58.0f), IM_COL32(255, 157, 149, 255), _errorText);
        double best = _game->timing().bestLap;
        if (best > 0.0)
            text(dl, font, 15.0f, ImVec2(tx, formY + 82.0f), kColWhite, "Your best lap: " + fmtTime(best));

        // Fastest laps board
        float bw = 330.0f, bh = 230.0f, bx0 = W - edge - bw, by0 = H * 0.52f;
        roundedPanel(dl, bx0, by0, bw, bh, kColPanel, 6.0f);
        text(dl, font, 16.0f, ImVec2(bx0 + 18, by0 + 16), kColWhite, "Fastest laps");
        if (best > 0.0)
        {
            text(dl, font, 14.0f, ImVec2(bx0 + 18, by0 + 52), kColMuted, "1");
            text(dl, font, 14.0f, ImVec2(bx0 + 48, by0 + 52), kColWhite, _game->nickname());
            std::string ts = fmtTime(best);
            text(dl, font, 14.0f, ImVec2(bx0 + bw - 18 - textWidth(font, 14.0f, ts), by0 + 52), kColWhite, ts);
        }
        else
            text(dl, font, 14.0f, ImVec2(bx0 + 18, by0 + 56), kColMuted, "No laps submitted yet. Set the first one.");

        // Footer
        text(dl, font, 12.5f, ImVec2(edge, H - 32.0f), IM_COL32(195, 200, 208, 255),
             "Track: 1992 Spa Francorchamps by Dave Love SketchFab (CC-BY-4.0)");
        ImGui::End();
    }

    void RacingUI::drawOptionRow(const char* label, const std::vector<std::string>& items, int& value,
                                 float x, float y, float width, float itemH)
    {
        ImDrawList* dl = ImGui::GetWindowDrawList(); ImFont* font = uiFont();
        text(dl, font, 13.0f, ImVec2(x, y + itemH * 0.5f - 8.0f), kColMuted, label);
        float labelW = 86.0f, bx0 = x + labelW, avail = width - labelW;
        float bw = (avail - (float)(items.size() - 1) * 3.0f) / (float)std::max(1, (int)items.size());
        for (size_t i = 0; i < items.size(); ++i)
        {
            bool sel = ((int)i == value);
            ImVec2 p0(bx0 + (bw + 3.0f) * (float)i, y), p1(p0.x + bw, y + itemH);
            ImGui::PushID(label); ImGui::PushID((int)i);
            ImGui::SetCursorScreenPos(p0);
            if (ImGui::InvisibleButton("##opt", ImVec2(bw, itemH)))
            { value = (int)i; }
            bool hovered = ImGui::IsItemHovered();
            ImGui::PopID(); ImGui::PopID();
            ImU32 bg = sel ? IM_COL32(255, 255, 255, 235) : (hovered ? IM_COL32(48, 53, 64, 235) : IM_COL32(20, 23, 29, 225));
            ImU32 fg = sel ? IM_COL32(11, 13, 17, 255) : kColWhite;
            dl->AddRectFilled(p0, p1, bg, 3.0f);
            if (!sel) dl->AddRect(p0, p1, IM_COL32(255, 255, 255, 45), 3.0f);
            float tw = textWidth(font, 13.0f, items[i]);
            text(dl, font, 13.0f, ImVec2(p0.x + (bw - tw) * 0.5f, y + itemH * 0.5f - 8.0f), fg, items[i]);
        }
    }

    void RacingUI::drawGarage(ImGuiManager* mgr)
    {
        ImGuiIO& io = ImGui::GetIO(); float W = io.DisplaySize.x, H = io.DisplaySize.y;
        ImGui::SetNextWindowPos(ImVec2(0, 0)); ImGui::SetNextWindowSize(ImVec2(W, H));
        ImGui::Begin("##garage", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground);
        ImDrawList* dl = ImGui::GetWindowDrawList(); ImFont* font = uiFont();
        dl->AddRectFilledMultiColor(ImVec2(0, H * 0.55f), ImVec2(W, H), IM_COL32(8, 9, 12, 0), IM_COL32(8, 9, 12, 0),
                                    IM_COL32(8, 9, 12, 225), IM_COL32(8, 9, 12, 225));
        float edge = std::max(26.0f, W * 0.032f);

        ImGui::SetCursorScreenPos(ImVec2(edge, edge)); _backButton->show(mgr, this);

        const std::vector<VehicleSpec>& specs = getVehicleSpecs();
        int sel = std::max(0, std::min((int)specs.size() - 1, _game->selectedVehicle()));
        const VehicleSpec& v = specs[sel];

        // Left info
        float ix = edge, iy = edge + 60.0f;
        text(dl, font, 54.0f, ImVec2(ix, iy), kColWhite, v.displayName);
        text(dl, font, 16.0f, ImVec2(ix, iy + 62.0f), kColMuted, "Free");
        float sy = iy + 108.0f;
        struct StatRow { const char* label; float frac; const char* val; };
        char sbuf[64];
        std::snprintf(sbuf, sizeof(sbuf), "%d km/h", (int)v.topSpeedKmh);
        StatRow rows[3] = { { "Top speed", std::min(1.0f, v.topSpeedKmh / 360.0f), sbuf },
                            { "Cornering", std::min(1.0f, v.cornering / 100.0f), "" },
                            { "Acceleration", std::min(1.0f, v.accelMultiplier / 1.4f), "" } };
        std::snprintf(sbuf, sizeof(sbuf), "%d", (int)v.cornering); rows[1].val = sbuf;
        char sbuf2[32]; std::snprintf(sbuf2, sizeof(sbuf2), "%.2fx", v.accelMultiplier); rows[2].val = sbuf2;
        for (int r = 0; r < 3; ++r)
        {
            float ry = sy + r * 28.0f;
            text(dl, font, 14.0f, ImVec2(ix, ry), kColWhite, rows[r].label);
            float barX = ix + 104.0f, barW = 220.0f;
            dl->AddRectFilled(ImVec2(barX, ry + 7.0f), ImVec2(barX + barW, ry + 13.0f), IM_COL32(8, 9, 12, 140), 2.0f);
            dl->AddRectFilled(ImVec2(barX, ry + 7.0f), ImVec2(barX + barW * rows[r].frac, ry + 13.0f), kColWhite, 2.0f);
            text(dl, font, 14.0f, ImVec2(barX + barW + 12.0f, ry), kColWhite, rows[r].val);
        }
        float ty = sy + 3 * 28.0f + 14.0f;
        float tw = textWidth(font, 13.0f, v.traitName) + 16.0f;
        dl->AddRectFilled(ImVec2(ix, ty), ImVec2(ix + tw, ty + 24.0f), kColWhite, 3.0f);
        text(dl, font, 13.0f, ImVec2(ix + 8, ty + 4.0f), IM_COL32(11, 13, 17, 255), v.traitName);
        text(dl, font, 13.5f, ImVec2(ix + tw + 8, ty + 4.0f), IM_COL32(230, 232, 236, 255), v.traitText);

        // Vehicle cards row
        float panelW = 340.0f, rightX = W - panelW - edge;
        float availW = rightX - edge - 16.0f, gap = 8.0f;
        float cardW = (availW - gap * 4.0f) / 5.0f, cardH = 104.0f, cardY = H - cardH - edge - 8.0f;
        for (int i = 0; i < (int)specs.size(); ++i)
        {
            const VehicleSpec& sp = specs[i]; bool selected = (i == sel);
            ImVec2 p0(edge + i * (cardW + gap), cardY), p1(p0.x + cardW, cardY + cardH);
            ImGui::PushID(i); ImGui::SetCursorScreenPos(p0);
            if (ImGui::InvisibleButton("##card", ImVec2(cardW, cardH))) _game->setSelectedVehicle(i);
            bool hov = ImGui::IsItemHovered(); ImGui::PopID();
            dl->AddRectFilled(p0, p1, selected ? IM_COL32(38, 42, 52, 245) : (hov ? IM_COL32(30, 34, 42, 235) : kColPanel), 4.0f);
            if (selected) dl->AddRectFilled(ImVec2(p0.x, p1.y - 3.0f), p1, kColAccent, 0.0f);
            // Simple stylized car swatch
            float swW = cardW - 24.0f, swH = 30.0f;
            ImVec2 s0(p0.x + 12.0f, p0.y + 12.0f);
            dl->AddRectFilled(s0, ImVec2(s0.x + swW, s0.y + swH), IM_COL32(20, 23, 29, 255), 4.0f);
            ImU32 carCol = u32(sp.color);
            float cx = s0.x + swW * 0.5f, cy = s0.y + swH * 0.56f;
            dl->AddRectFilled(ImVec2(cx - swW * 0.34f, cy - 3.0f), ImVec2(cx + swW * 0.34f, cy + 3.0f), carCol, 2.0f);
            dl->AddRectFilled(ImVec2(cx - swW * 0.15f, cy - 8.0f), ImVec2(cx + swW * 0.10f, cy), carCol, 2.0f);
            dl->AddRectFilled(ImVec2(cx - swW * 0.38f, cy + 3.0f), ImVec2(cx - swW * 0.28f, cy + 8.0f), IM_COL32(15, 15, 18, 255), 2.0f);
            dl->AddRectFilled(ImVec2(cx + swW * 0.28f, cy + 3.0f), ImVec2(cx + swW * 0.38f, cy + 8.0f), IM_COL32(15, 15, 18, 255), 2.0f);
            text(dl, font, 14.0f, ImVec2(p0.x + 12.0f, p0.y + 48.0f), kColWhite, sp.displayName);
            char line1[48], line2[48];
            std::snprintf(line1, sizeof(line1), "%d km/h", (int)sp.topSpeedKmh);
            std::snprintf(line2, sizeof(line2), "Corner %d  %.2fx", (int)sp.cornering, sp.accelMultiplier);
            text(dl, font, 11.5f, ImVec2(p0.x + 12.0f, p0.y + 68.0f), kColMuted, line1);
            text(dl, font, 11.5f, ImVec2(p0.x + 12.0f, p0.y + 84.0f), kColMuted, line2);
        }

        // Right side options panel
        float py0 = H * 0.16f, py1 = H - edge, px0 = rightX, pw = panelW;
        roundedPanel(dl, px0, py0, pw, py1 - py0, kColPanel, 6.0f);
        float ox = px0 + 20.0f, ow = pw - 40.0f, oy = py0 + 18.0f, rowH = 28.0f, rowStep = 39.0f;
        RaceOptions& opt = _game->options();
        drawOptionRow("Mode", { "Race vs AI", "Time Attack" }, opt.mode, ox, oy, ow, rowH); oy += rowStep;
        drawOptionRow("AI", { "Easy", "Normal", "Hard" }, opt.level, ox, oy, ow, rowH); oy += rowStep;
        int lapsIdx = (opt.laps == 1) ? 0 : (opt.laps >= 5 ? 2 : 1);
        drawOptionRow("Laps", { "1", "3", "5" }, lapsIdx, ox, oy, ow, rowH);
        opt.laps = (lapsIdx == 0) ? 1 : (lapsIdx == 2 ? 5 : 3); oy += rowStep;
        int qualiVal = opt.quali ? 1 : 0;
        drawOptionRow("Qualifying", { "Off", "On" }, qualiVal, ox, oy, ow, rowH); opt.quali = (qualiVal == 1); oy += rowStep;
        drawOptionRow("Start on", { "Soft", "Medium", "Hard" }, opt.tyre, ox, oy, ow, rowH); oy += rowStep;
        int gearVal = opt.manualGear ? 1 : 0;
        drawOptionRow("Gears", { "Auto", "Manual" }, gearVal, ox, oy, ow, rowH); opt.manualGear = (gearVal == 1); oy += rowStep;
        int guideVal = opt.racingLine ? 1 : 0;
        drawOptionRow("Racing line", { "Off", "On" }, guideVal, ox, oy, ow, rowH); opt.racingLine = (guideVal == 1); oy += rowStep;
        drawOptionRow("Steering", { "Low", "Normal", "High" }, opt.steer, ox, oy, ow, rowH); oy += rowStep + 10.0f;

        ImGui::SetCursorScreenPos(ImVec2(ox, py1 - 70.0f));
        _startButton->size = osg::Vec2(ow, 50.0f); _startButton->show(mgr, this);
        ImGui::End();
    }

    std::string RacingUI::formatTime(double sec) const { return fmtTime(sec); }

    void RacingUI::drawMinimap(ImDrawList* dl, float x, float y, float w, float h)
    {
        roundedPanel(dl, x, y, w, h, kColPanel, 6.0f);
        if (_mapPoints.empty()) return;
        float pad = 12.0f;
        float sx = (w - pad * 2.0f) / std::max(1.0f, _minimapMax.x() - _minimapMin.x());
        float sy = (h - pad * 2.0f) / std::max(1.0f, _minimapMax.y() - _minimapMin.y());
        float s = std::min(sx, sy);
        float offX = x + (w - (_minimapMax.x() - _minimapMin.x()) * s) * 0.5f;
        float offY = y + (h - (_minimapMax.y() - _minimapMin.y()) * s) * 0.5f;
        auto mapPt = [&](float px, float py) -> ImVec2
        { return ImVec2(offX + (px - _minimapMin.x()) * s, offY + (_minimapMax.y() - py) * s); };
        std::vector<ImVec2> pts; pts.reserve(_mapPoints.size());
        for (size_t i = 0; i < _mapPoints.size(); ++i) pts.push_back(mapPt(_mapPoints[i].x(), _mapPoints[i].y()));
        pts.push_back(pts[0]);
        dl->AddPolyline(&pts[0], (int)pts.size(), IM_COL32(255, 255, 255, 125), 0, 2.0f);
        // rival dots
        const std::vector<RivalState>& rivals = _game->rivals();
        TrackLine& line = getTrackLine();
        for (size_t i = 0; i < rivals.size(); ++i)
        {
            TrackPose pose = line.sample(rivals[i].progress, rivals[i].lateral);
            ImVec2 p = mapPt(pose.pos.x(), pose.pos.y());
            dl->AddCircleFilled(p, 4.0f, IM_COL32(255, 120, 100, 230));
        }
        osg::Vec3 pp = _game->playerWorldPosition();
        ImVec2 p = mapPt(pp.x(), pp.y());
        dl->AddCircleFilled(p, 5.5f, kColWhite);
        dl->AddCircle(p, 5.5f, kColAccent, 0, 2.0f);
    }

    void RacingUI::drawTower(ImDrawList* dl, float x, float y, float w)
    {
        if (_game->options().mode != MODE_RACE || _game->qualifyingSession()) return;
        struct Entry { std::string name; float progress; double finish; bool me; int color; };
        std::vector<Entry> list;
        const std::vector<RivalState>& rivals = _game->rivals();
        for (size_t i = 0; i < rivals.size(); ++i)
        { Entry e; e.name = rivals[i].name; e.progress = rivals[i].progress; e.finish = rivals[i].finished ? rivals[i].finishTime : -1.0; e.me = false; e.color = (int)i; list.push_back(e); }
        Entry me; me.name = _game->nickname().empty() ? "YOU" : _game->nickname();
        me.progress = _game->playerLapDistance(); me.finish = -1.0; me.me = true; me.color = 99; list.push_back(me);
        std::sort(list.begin(), list.end(), [](const Entry& a, const Entry& b)
        {
            bool af = a.finish >= 0.0, bf = b.finish >= 0.0;
            if (af && bf) return a.finish < b.finish;
            if (af != bf) return af;
            return a.progress > b.progress;
        });
        int n = (int)list.size(); float rowH = 25.0f;
        roundedPanel(dl, x, y, w, n * rowH + 12.0f, kColPanel, 6.0f);
        ImFont* font = uiFont(); float leader = list.empty() ? 0.0f : list[0].progress;
        for (int i = 0; i < n; ++i)
        {
            float ry = y + 6.0f + i * rowH;
            if (list[i].me) dl->AddRectFilled(ImVec2(x + 4.0f, ry), ImVec2(x + w - 4.0f, ry + rowH - 1.0f), IM_COL32(245, 245, 247, 245), 2.0f);
            ImU32 fg = list[i].me ? IM_COL32(11, 13, 17, 255) : kColWhite;
            char pos[8]; std::snprintf(pos, sizeof(pos), "%d", i + 1);
            text(dl, font, 13.0f, ImVec2(x + 10.0f, ry + 4.0f), fg, pos);
            ImU32 barCol = kColAccent;
            if (!list[i].me)
            {
                static const ImU32 cols[5] = { IM_COL32(74, 163, 255, 255), IM_COL32(255, 82, 82, 255),
                                               IM_COL32(255, 255, 255, 255), IM_COL32(164, 255, 79, 255), IM_COL32(74, 163, 255, 255) };
                barCol = cols[list[i].color % 5];
            }
            dl->AddRectFilled(ImVec2(x + 32.0f, ry + 4.0f), ImVec2(x + 35.0f, ry + rowH - 5.0f), barCol, 1.0f);
            text(dl, font, 13.0f, ImVec2(x + 42.0f, ry + 4.0f), fg, list[i].name);
            if (i > 0)
            {
                float gap = (leader - list[i].progress) / std::max(30.0f, _game->playerSpeed() + 1.0f);
                char gb[24]; std::snprintf(gb, sizeof(gb), "+%.1fs", std::max(0.0f, gap));
                text(dl, font, 11.5f, ImVec2(x + w - 46.0f, ry + 5.0f), list[i].me ? IM_COL32(60, 65, 75, 255) : kColMuted, gb);
            }
        }
    }

    void RacingUI::drawHudPanels(ImDrawList* dl, float W, float H)
    {
        ImFont* font = uiFont();
        const RaceTiming& tm = _game->timing();
        // Top-left timing panel
        float px = 20.0f, py = 20.0f, pw = 196.0f, ph = 172.0f;
        roundedPanel(dl, px, py, pw, ph, kColPanel, 6.0f);
        struct Row { const char* label; std::string val; };
        Row rows[5] = {
            { "TIME", fmtTime(_game->raceClock()) },
            { "LAP", std::to_string(_game->currentLapNumber()) + "/" + std::to_string(_game->totalLaps()) },
            { "CURR", fmtTime(_game->currentLapTime()) },
            { "BEST", fmtTime(tm.bestLap) },
            { "TYRE", (int)(_game->tyreWearPct() * 100.0f) >= 0 ? (std::to_string((int)(_game->tyreWearPct() * 100.0f)) + "%") : "--" }
        };
        for (int i = 0; i < 5; ++i)
        {
            float ry = py + 10.0f + i * 31.0f;
            if (i) dl->AddLine(ImVec2(px + 12, ry - 4), ImVec2(px + pw - 12, ry - 4), IM_COL32(255, 255, 255, 22));
            text(dl, font, 12.0f, ImVec2(px + 12.0f, ry + 5.0f), kColMuted, rows[i].label);
            float tw = textWidth(font, 16.0f, rows[i].val);
            text(dl, font, 16.0f, ImVec2(px + pw - 12.0f - tw, ry + 2.0f), kColWhite, rows[i].val);
        }
        // Sector panel
        float sy = py + ph + 8.0f;
        roundedPanel(dl, px, sy, pw, 126.0f, kColPanel, 6.0f);
        text(dl, font, 12.0f, ImVec2(px + 12.0f, sy + 8.0f), kColMuted, "SECTOR BEST");
        const double secVal[3] = { tm.bestS1, tm.bestS2, tm.bestS3 };
        const double sessVal[3] = { tm.sessionBestS1, tm.sessionBestS2, tm.sessionBestS3 };
        for (int i = 0; i < 3; ++i)
        {
            float ry = sy + 32.0f + i * 29.0f;
            text(dl, font, 12.0f, ImVec2(px + 12.0f, ry + 4.0f), kColMuted, std::string("S") + std::to_string(i + 1));
            ImU32 col = (secVal[i] < 0.0) ? kColMuted : ((sessVal[i] >= 0.0 && std::fabs(secVal[i] - sessVal[i]) < 0.0005) ? kColPurple : kColGreen);
            std::string vs = fmtTime(secVal[i]);
            text(dl, font, 16.0f, ImVec2(px + pw - 12.0f - textWidth(font, 16.0f, vs), ry + 1.0f), col, vs);
        }

        // Tower
        drawTower(dl, 20.0f, sy + 134.0f, 190.0f);

        // Minimap bottom-left
        drawMinimap(dl, 20.0f, H - 214.0f, 220.0f, 192.0f);

        // Dashboard bottom-right
        float dw = 290.0f, dh = 176.0f, dx = W - dw - 20.0f, dy = H - dh - 20.0f;
        roundedPanel(dl, dx, dy, dw, dh, kColPanel, 8.0f);
        // gear box
        int gear = _game->playerGear();
        std::string gearStr = (gear == 0) ? "R" : std::to_string(gear);
        text(dl, font, 48.0f, ImVec2(dx + 20.0f, dy + 8.0f), kColAccent, gearStr);
        // speed
        std::string spd = std::to_string((int)(_game->playerSpeedKmh() + 0.5f));
        float spW = textWidth(font, 46.0f, spd);
        text(dl, font, 46.0f, ImVec2(dx + dw - 54.0f - spW, dy + 10.0f), kColWhite, spd);
        text(dl, font, 14.0f, ImVec2(dx + dw - 46.0f, dy + 36.0f), kColMuted, "km/h");
        // RPM strip 12 segments
        float rpm = _game->playerRpmPct();
        int lit = (int)std::ceil(rpm * 12.0f);
        float segW = (dw - 40.0f - 11 * 4.0f) / 12.0f, segY = dy + 66.0f;
        for (int i = 0; i < 12; ++i)
        {
            ImVec2 s0(dx + 20.0f + i * (segW + 4.0f), segY), s1(s0.x + segW, segY + 8.0f);
            bool on = i < lit;
            ImU32 col = i < 6 ? IM_COL32(60, 210, 110, 255) : (i < 9 ? IM_COL32(245, 195, 50, 255) : IM_COL32(255, 60, 50, 255));
            dl->AddRectFilled(s0, s1, on ? col : IM_COL32(255, 255, 255, 30), 2.0f);
        }
        // ERS
        text(dl, font, 11.5f, ImVec2(dx + 20.0f, dy + 84.0f), kColMuted, "ERS (Shift / E)");
        ImU32 ersCol = _game->ersActive() ? IM_COL32(250, 204, 21, 255) : IM_COL32(56, 189, 248, 255);
        dl->AddRectFilled(ImVec2(dx + 20.0f, dy + 102.0f), ImVec2(dx + dw - 20.0f, dy + 109.0f), IM_COL32(255, 255, 255, 30), 3.0f);
        dl->AddRectFilled(ImVec2(dx + 20.0f, dy + 102.0f), ImVec2(dx + 20.0f + (dw - 40.0f) * std::max(0.0f, std::min(1.0f, _game->ersCharge())), dy + 109.0f), ersCol, 3.0f);
        // footer position / gap
        if (_game->options().mode == MODE_RACE && !_game->qualifyingSession())
        {
            std::string pstr = "P" + std::to_string(_game->playerPosition());
            text(dl, font, 15.0f, ImVec2(dx + 20.0f, dy + 140.0f), kColWhite, pstr);
            std::string gap = _game->gapAheadText();
            if (!gap.empty())
                text(dl, font, 12.5f, ImVec2(dx + dw - 20.0f - textWidth(font, 12.5f, gap), dy + 142.0f), kColMuted, gap);
        }
        else
            text(dl, font, 13.0f, ImVec2(dx + 20.0f, dy + 142.0f), kColMuted,
                 _game->qualifyingSession() ? "QUALIFYING" : "TIME ATTACK");

        // lights panel
        if (_game->lightsActive() || (_game->lightsOut() && _game->lightsStep() <= 6))
        {
            bool cols[5]; _game->getLightsState(cols);
            float lw = 330.0f, lh = 104.0f, lx = (W - lw) * 0.5f, ly = 38.0f;
            roundedPanel(dl, lx, ly, lw, lh, IM_COL32(10, 12, 16, 220), 8.0f);
            for (int c = 0; c < 5; ++c)
            {
                float cx = lx + 42.0f + c * 61.0f;
                for (int r = 0; r < 2; ++r)
                {
                    ImVec2 cc(cx, ly + 34.0f + r * 38.0f);
                    bool on = _game->lightsActive() && cols[c];
                    dl->AddCircleFilled(cc, 14.0f, on ? IM_COL32(255, 45, 35, 255) : IM_COL32(40, 44, 52, 255));
                    if (on) dl->AddCircle(cc, 19.0f, IM_COL32(255, 60, 45, 90), 0, 4.0f);
                }
            }
        }

        // toast
        const std::string& toast = _game->toastText();
        float alpha = _game->toastAlpha();
        if (!toast.empty() && alpha > 0.01f)
        {
            ImFont* font = uiFont();
            float tw = textWidth(font, 24.0f, toast) + 44.0f, th = 46.0f;
            float tx = (W - tw) * 0.5f, ty = _game->lightsActive() ? 160.0f : 120.0f;
            
            ImU32 bg = IM_COL32(13, 15, 20, (int)(220 * alpha));
            roundedPanel(dl, tx, ty, tw, th, bg, 6.0f);
            ImU32 col = _game->toastStyle() == 1 ? IM_COL32(105, 240, 174, (int)(255 * alpha)) :
                        (_game->toastStyle() == 2 ? IM_COL32(255, 122, 107, (int)(255 * alpha)) :
                         IM_COL32(255, 255, 255, (int)(255 * alpha)));
            text(dl, font, 24.0f, ImVec2(tx + 22.0f, ty + 8.0f), col, toast);
        }

        // split flash (top-right)
        double now = _game->getTime();
        if (_game->timing().lastSplitIndex >= 0 && _game->timing().lastSplitTime > 0.0)
        {
            if (_lastSplitTimeShown != _game->timing().lastSplitTime || _lastSplitShown != _game->timing().lastSplitIndex)
            {
                _lastSplitTimeShown = _game->timing().lastSplitTime;
                _lastSplitShown = _game->timing().lastSplitIndex;
                _splitShowUntil = now + 2.6;
            }
            if (now < _splitShowUntil)
            {
                int si = _game->timing().lastSplitIndex;
                std::string sname = std::string("S") + std::to_string(si + 1);
                std::string stime = fmtTime(_game->timing().lastSplitTime);
                ImU32 bar = _game->timing().lastSplitPurple ? kColPurple : (_game->timing().lastSplitGreen ? kColGreen : kColYellow);
                float fw = 210.0f, fx = W - fw - 20.0f, fy = 224.0f;
                roundedPanel(dl, fx, fy, fw, 36.0f, kColPanel, 4.0f);
                dl->AddRectFilled(ImVec2(fx + fw - 5.0f, fy), ImVec2(fx + fw, fy + 36.0f), bar, 0.0f);
                text(dl, font, 13.0f, ImVec2(fx + 12.0f, fy + 9.0f), kColMuted, sname);
                text(dl, font, 18.0f, ImVec2(fx + 70.0f, fy + 6.0f), bar, stime);
            }
        }

        // key hint
        if (_game->raceClock() < 8.0 || _game->paused())
        {
            std::string hint = "Shift/E ERS  |  C Camera  |  T Back to track  |  R Restart  |  Esc Pause";
            float hw = textWidth(font, 13.0f, hint) + 28.0f;
            roundedPanel(dl, (W - hw) * 0.5f, H - 44.0f, hw, 28.0f, kColPanel, 4.0f);
            text(dl, font, 13.0f, ImVec2((W - hw) * 0.5f + 14.0f, H - 39.0f), IM_COL32(230, 230, 235, 255), hint);
        }
    }

    void RacingUI::drawRaceHud(ImGuiManager* mgr)
    {
        (void)mgr; ImGuiIO& io = ImGui::GetIO(); float W = io.DisplaySize.x, H = io.DisplaySize.y;
        ImGui::SetNextWindowPos(ImVec2(0, 0)); ImGui::SetNextWindowSize(ImVec2(W, H));
        ImGui::Begin("##hud", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        drawHudPanels(dl, W, H);
        if (_game->paused()) drawPauseModal(mgr);
        ImGui::End();
    }

    void RacingUI::drawPauseModal(ImGuiManager* mgr)
    {
        ImGuiIO& io = ImGui::GetIO(); float W = io.DisplaySize.x, H = io.DisplaySize.y;
        ImDrawList* dl = ImGui::GetWindowDrawList(); ImFont* font = uiFont();
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), IM_COL32(6, 7, 10, 175));
        float pw = 380.0f, ph = 300.0f, px = (W - pw) * 0.5f, py = (H - ph) * 0.5f;
        roundedPanel(dl, px, py, pw, ph, IM_COL32(18, 21, 27, 250), 6.0f);
        centeredText(dl, font, 26.0f, W * 0.5f, py + 20.0f, kColWhite, "Paused");
        ImGui::SetCursorScreenPos(ImVec2(px + 40.0f, py + 74.0f)); _resumeButton->show(mgr, this);
        ImGui::SetCursorScreenPos(ImVec2(px + 40.0f, py + 128.0f)); _restartButton->show(mgr, this);
        ImGui::SetCursorScreenPos(ImVec2(px + 40.0f, py + 180.0f)); _changeButton->show(mgr, this);
        text(dl, font, 12.5f, ImVec2(px + 40.0f, py + 254.0f), kColMuted, "Esc: resume   R: restart   C: camera");
    }

    void RacingUI::drawResultModal(ImGuiManager* mgr)
    {
        ImGuiIO& io = ImGui::GetIO(); float W = io.DisplaySize.x, H = io.DisplaySize.y;
        ImDrawList* dl = ImGui::GetWindowDrawList(); ImFont* font = uiFont();
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), IM_COL32(6, 7, 10, 185));
        float pw = 560.0f, rowH = 30.0f, ph = 190.0f + (float)_game->resultRows().size() * rowH;
        float px = (W - pw) * 0.5f, py = (H - ph) * 0.5f;
        roundedPanel(dl, px, py, pw, ph, IM_COL32(18, 21, 27, 250), 6.0f);
        text(dl, font, 28.0f, ImVec2(px + 28.0f, py + 20.0f), kColWhite, _game->resultTitle());
        text(dl, font, 15.0f, ImVec2(px + 28.0f, py + 58.0f), kColMuted, _game->resultDesc());
        float ty = py + 92.0f;
        const std::vector<RacingGame::ResultRow>& rows = _game->resultRows();
        for (size_t i = 0; i < rows.size(); ++i)
        {
            float ry = ty + i * rowH;
            if (rows[i].me) dl->AddRectFilled(ImVec2(px + 20.0f, ry), ImVec2(px + pw - 20.0f, ry + rowH - 3.0f), IM_COL32(255, 58, 47, 55), 3.0f);
            else if (i) dl->AddLine(ImVec2(px + 20.0f, ry - 1.0f), ImVec2(px + pw - 20.0f, ry - 1.0f), IM_COL32(255, 255, 255, 18));
            ImU32 fg = rows[i].me ? kColWhite : IM_COL32(225, 228, 233, 255);
            text(dl, font, 15.0f, ImVec2(px + 32.0f, ry + 5.0f), fg, rows[i].pos);
            text(dl, font, 15.0f, ImVec2(px + 86.0f, ry + 5.0f), fg, rows[i].name);
            text(dl, font, 15.0f, ImVec2(px + pw - 34.0f - textWidth(font, 15.0f, rows[i].time), ry + 5.0f), fg, rows[i].time);
        }
        float by = py + ph - 66.0f;
        _resultNextButton->name = _game->resultNextLabel() + "##resultNext";
        ImGui::SetCursorScreenPos(ImVec2(px + 28.0f, by)); _resultNextButton->show(mgr, this);
        if (_game->resultType() == RESULT_QUALI)
        {
            ImGui::SetCursorScreenPos(ImVec2(px + 280.0f, by)); _resultRetryButton->show(mgr, this);
        }
        ImGui::SetCursorScreenPos(ImVec2(px + pw - 28.0f - 240.0f, by)); _resultChangeButton->show(mgr, this);
    }

    void RacingUI::drawHelpModal(ImGuiManager* mgr)
    {
        ImGuiIO& io = ImGui::GetIO(); float W = io.DisplaySize.x, H = io.DisplaySize.y;
        ImDrawList* dl = ImGui::GetWindowDrawList(); ImFont* font = uiFont();
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), IM_COL32(6, 7, 10, 185));
        float pw = std::min(640.0f, W - 80.0f), ph = std::min(560.0f, H - 80.0f);
        float px = (W - pw) * 0.5f, py = (H - ph) * 0.5f;
        roundedPanel(dl, px, py, pw, ph, IM_COL32(18, 21, 27, 250), 6.0f);
        text(dl, font, 26.0f, ImVec2(px + 28.0f, py + 20.0f), kColWhite, "How to Play");
        float y = py + 66.0f, x = px + 28.0f;
        const char* lines[] = {
            "CONTROLS",
            "W / Up: Accelerate    S / Down: Brake / Reverse    A D / Left Right: Steer",
            "Shift / E: ERS boost (braking recharges the battery)",
            "C: Camera    T: Back to track    R: Restart    Esc: Pause",
            "",
            "MODES",
            "Race vs AI: one qualifying lap sets your grid position, then beat five rivals.",
            "Time Attack: drive alone against the clock.",
            "",
            "RACE",
            "When the F1-style lights go out, go!",
            "Off the track you hit grass: speed is limited and grip is reduced.",
            "Overtake mode and tyres wear over a race distance; choose the right compound.",
            "",
            "VEHICLES",
            "All five vehicles are free. Each one trades top speed, cornering and acceleration."
        };
        for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); ++i)
        {
            if (lines[i][0] == '\0') { y += 8.0f; continue; }
            bool header = (std::string(lines[i]) == "CONTROLS" || std::string(lines[i]) == "MODES" ||
                           std::string(lines[i]) == "RACE" || std::string(lines[i]) == "VEHICLES");
            text(dl, font, header ? 16.0f : 13.5f, ImVec2(x, y), header ? kColWhite : IM_COL32(213, 217, 223, 255), lines[i]);
            y += header ? 26.0f : 22.0f;
        }
        ImGui::SetCursorScreenPos(ImVec2(px + pw - 28.0f - 130.0f, py + ph - 58.0f));
        _helpCloseButton->show(mgr, this);
    }
}
