#ifndef GAME_HUMANSCULPT_SCULPTUI_H
#define GAME_HUMANSCULPT_SCULPTUI_H

#include <ui/ImGui.h>
#include <functional>
#include <string>
#include <vector>

namespace osgVerse { class PlayerAnimation; }

namespace humansculpt
{
    struct MhrAsset;
    struct ProjectState;
    class MhrMorphDeformer;
    class MhrPoseCorrectives;
    class MhrMaterialLibrary;

    /** Callbacks and state pointers provided by the application so the ImGui
        layer can drive body/face parameters, sculpting, animation, materials,
        project persistence and export without owning application state. */
    struct SculptUIContext
    {
        ProjectState* state;
        MhrMorphDeformer* deformer;
        const MhrAsset* asset;
        osgVerse::PlayerAnimation* player;
        MhrPoseCorrectives* correctives;
        MhrMaterialLibrary* materials;
        const std::vector<std::string>* animClips;
        const std::string* animDir;
        int* uiMode;
        int* animCurrent;
        bool* animPaused;
        bool* animRootMotion;
        float* animSpeed;
        bool* poseCorrectivesLoaded;
        bool* poseCorrectivesEnabled;
        int* renderMode;
        std::string* projectPath;
        std::string* exportPrefix;
        bool* exportFormats; // glb, obj, osgb, osgt, project
        bool* showLandmarks;
        int* selectedLandmark;

        std::function<void(const ProjectState&)> commitState;
        std::function<void()> pushUndo;
        std::function<void()> applyState;
        std::function<void()> undo;
        std::function<void()> redo;
        std::function<bool()> canUndo;
        std::function<bool()> canRedo;
        std::function<void()> randomBody;
        std::function<bool(int, float, bool)> loadClip;
        std::function<void(float)> seekClip;
        std::function<void(bool)> setPaused;
        std::function<void(bool)> setRootMotion;
        std::function<void(float)> setSpeed;
        std::function<void(bool)> setPoseCorrectives;
        std::function<void()> applyRenderMode;
        std::function<void()> updateLandmarks;
        std::function<void()> refreshHud;
        std::function<void()> resetCamera;
        std::function<void()> saveProject;
        std::function<void()> frameFaceCamera;
        std::function<bool(const std::string&, const std::vector<std::string>&, std::string*)>
            exportAction;

        SculptUIContext()
            : state(NULL), deformer(NULL), asset(NULL), player(NULL), correctives(NULL),
              materials(NULL), animClips(NULL), animDir(NULL), uiMode(NULL), animCurrent(NULL),
              animPaused(NULL), animRootMotion(NULL), animSpeed(NULL), poseCorrectivesLoaded(NULL),
              poseCorrectivesEnabled(NULL), renderMode(NULL), projectPath(NULL),
              exportPrefix(NULL), exportFormats(NULL), showLandmarks(NULL), selectedLandmark(NULL) {}
    };

    /** osgVerse::ImGuiContentHandler that draws the complete parameter panel. */
    class SculptUI : public osgVerse::ImGuiContentHandler
    {
    public:
        SculptUI() : _exportStatusShown(false), _exportOk(0) {}
        SculptUIContext& context() { return _ctx; }
        virtual void runInternal(osgVerse::ImGuiManager* manager);

    protected:
        virtual ~SculptUI() {}
        void draw();
        void drawHeader();
        void drawBodyTab();
        void drawFaceTab();
        void drawAnimationTab();
        void drawAppearanceTab();
        void drawExportTab();
        void sliderRow(const std::string& id, const char* label, float& value,
                       float minValue, float maxValue, float step, bool isInt,
                       std::function<void(float)> onChanged);
        bool presetCombo(const char* label, const std::string& current,
                         const std::vector<std::string>& names, std::string& chosen);

        SculptUIContext _ctx;
        std::string _exportMessage;
        bool _exportStatusShown;
        int _exportOk;
    };
}

#endif
