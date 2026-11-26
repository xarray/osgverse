#include "viewer_inspector.h"

#include <osg/io_utils>
#include <osg/Camera>
#include <osg/Geode>
#include <osg/State>
#include <osg/UserDataContainer>
#include <osg/ValueObject>
#include <osgGA/GUIEventAdapter>

#include <imgui/imgui.h>

#include <pipeline/Global.h>
#include <pipeline/IntersectionManager.h>
#include <pipeline/NodeSelector.h>
#include <pipeline/Pipeline.h>
#include <ui/ImGui.h>

#include <animation/PlayerAnimation.h>
#include <animation/TweenAnimation.h>

#include <cstdio>
#include <sstream>

#if defined(__has_include)
#  if __has_include(<bim/BimScene.h>)
#    include <bim/BimScene.h>
#    define VIEWER_INSPECTOR_HAS_BIM 1
#  endif
#endif

namespace osgVerse
{
namespace
{
    /* ---------- user data value formatting ---------- */

    struct ValueToStringVisitor : public osg::ValueObject::GetValueVisitor
    {
        std::string value;

        virtual void apply(bool v) { value = v ? "true" : "false"; }
        virtual void apply(char v) { value = std::to_string((int)v); }
        virtual void apply(unsigned char v) { value = std::to_string((unsigned int)v); }
        virtual void apply(short v) { value = std::to_string((int)v); }
        virtual void apply(unsigned short v) { value = std::to_string((unsigned int)v); }
        virtual void apply(int v) { value = std::to_string(v); }
        virtual void apply(unsigned int v) { value = std::to_string(v); }
        virtual void apply(float v) { std::ostringstream oss; oss << v; value = oss.str(); }
        virtual void apply(double v) { std::ostringstream oss; oss << v; value = oss.str(); }
        virtual void apply(const std::string& v) { value = v; }

    #define VAL_STREAM_APPLY(TYPE) \
        virtual void apply(const osg::TYPE& v) \
        { std::ostringstream oss; oss << v; value = oss.str(); }

        VAL_STREAM_APPLY(Vec2b) VAL_STREAM_APPLY(Vec3b) VAL_STREAM_APPLY(Vec4b)
        VAL_STREAM_APPLY(Vec2s) VAL_STREAM_APPLY(Vec3s) VAL_STREAM_APPLY(Vec4s)
        VAL_STREAM_APPLY(Vec2i) VAL_STREAM_APPLY(Vec3i) VAL_STREAM_APPLY(Vec4i)
        VAL_STREAM_APPLY(Vec2f) VAL_STREAM_APPLY(Vec3f) VAL_STREAM_APPLY(Vec4f)
        VAL_STREAM_APPLY(Vec2d) VAL_STREAM_APPLY(Vec3d) VAL_STREAM_APPLY(Vec4d)
        VAL_STREAM_APPLY(Vec4ub) VAL_STREAM_APPLY(Quat) VAL_STREAM_APPLY(Plane)
        VAL_STREAM_APPLY(Matrixf) VAL_STREAM_APPLY(Matrixd)
    #undef VAL_STREAM_APPLY

        virtual void apply(const osg::BoundingBoxf& v)
        { std::ostringstream oss; oss << "[" << v._min << ", " << v._max << "]"; value = oss.str(); }
        virtual void apply(const osg::BoundingBoxd& v)
        { std::ostringstream oss; oss << "[" << v._min << ", " << v._max << "]"; value = oss.str(); }

        virtual void apply(const osg::Vec2ub& v)
        { std::ostringstream oss; oss << (int)v.x() << " " << (int)v.y(); value = oss.str(); }
        virtual void apply(const osg::Vec3ub& v)
        { std::ostringstream oss; oss << (int)v.x() << " " << (int)v.y() << " " << (int)v.z(); value = oss.str(); }
        virtual void apply(const osg::Vec2us& v)
        { std::ostringstream oss; oss << (int)v.x() << " " << (int)v.y(); value = oss.str(); }
        virtual void apply(const osg::Vec3us& v)
        { std::ostringstream oss; oss << (int)v.x() << " " << (int)v.y() << " " << (int)v.z(); value = oss.str(); }
        virtual void apply(const osg::Vec4us& v)
        { std::ostringstream oss; oss << (int)v.x() << " " << (int)v.y() << " " << (int)v.z() << " " << (int)v.w(); value = oss.str(); }
        virtual void apply(const osg::Vec2ui& v)
        { std::ostringstream oss; oss << v.x() << " " << v.y(); value = oss.str(); }
        virtual void apply(const osg::Vec3ui& v)
        { std::ostringstream oss; oss << v.x() << " " << v.y() << " " << v.z(); value = oss.str(); }
        virtual void apply(const osg::Vec4ui& v)
        { std::ostringstream oss; oss << v.x() << " " << v.y() << " " << v.z() << " " << v.w(); value = oss.str(); }
        virtual void apply(const osg::BoundingSpheref& v)
        { std::ostringstream oss; oss << "c=" << v.center() << " r=" << v.radius(); value = oss.str(); }
        virtual void apply(const osg::BoundingSphered& v)
        { std::ostringstream oss; oss << "c=" << v.center() << " r=" << v.radius(); value = oss.str(); }
    };

    static std::string getValueObjectText(osg::Object* obj)
    {
        osg::ValueObject* valueObject = obj ? obj->asValueObject() : NULL;
        if (!valueObject) return std::string();
        ValueToStringVisitor visitor;
        valueObject->get(visitor);
        return visitor.value;
    }

#ifdef VIEWER_INSPECTOR_HAS_BIM
    static std::string getBimPropertyText(const bim::PropertyValue& v)
    {
#ifdef VIEWER_INSPECTOR_HAS_BIM_VALUES
        return v.toString();
#else
        // Without the BIM core library only the inline accessors are available
        std::ostringstream oss;
        switch (v.type())
        {
        case bim::PropertyValue::Type::String: return v.asString();
        case bim::PropertyValue::Type::Vector:
            oss << v.asVector().x << " " << v.asVector().y << " " << v.asVector().z;
            return oss.str();
        default: return std::string();
        }
#endif
    }

    static void showBimField(const char* label, const std::string& value)
    {
        if (!value.empty()) ImGui::TextWrapped("%s: %s", label, value.c_str());
    }

    static void showBimObject(osg::Object* obj)
    {
        if (bim::ElementInfoObject* info = dynamic_cast<bim::ElementInfoObject*>(obj))
        {
            showBimField("GUID", info->info.guid);
            showBimField("Name", info->info.name);
            showBimField("Type", info->info.typeName);
            showBimField("Category", info->info.category);
            showBimField("Level", info->info.levelName);
            showBimField("Host", info->info.hostGuid);
            showBimField("Material", info->info.materialName);
            showBimField("Source class", info->info.sourceClass);
            showBimField("Native id", info->info.nativeTypeId);
            ImGui::Text("Source id: %lld", (long long)info->info.sourceId);
        }
        else if (bim::PropertySetObject* ps = dynamic_cast<bim::PropertySetObject*>(obj))
        {
            const std::vector<bim::PropertySet>& sets = ps->table.sets();
            for (size_t i = 0; i < sets.size(); ++i)
            {
                const bim::PropertySet& set = sets[i];
                const char* title = set.name.empty() ? "(unnamed set)" : set.name.c_str();
                if (ImGui::TreeNodeEx((const void*)&set, ImGuiTreeNodeFlags_DefaultOpen, "%s", title))
                {
                    for (size_t j = 0; j < set.properties.size(); ++j)
                    {
                        const bim::Property& prop = set.properties[j];
                        std::string text = getBimPropertyText(prop.value);
                        if (!prop.unit.empty()) text += " " + prop.unit;
                        ImGui::TextWrapped("%s: %s", prop.name.c_str(), text.c_str());
                    }
                    ImGui::TreePop();
                }
            }
        }
        else if (bim::SpatialInfoObject* si = dynamic_cast<bim::SpatialInfoObject*>(obj))
        {
            showBimField("Name", si->info.name);
            showBimField("GUID", si->info.guid);
            ImGui::Text("Elevation: %.3f", si->info.elevation);
        }
    }
#endif

    static bool isInternalUserObject(osg::Object* obj)
    {   // Pipeline::setPipelineMask() stores its mask/flags as user values of the scene nodes
        return obj != NULL && (obj->getName() == "PipelineMask"
                            || obj->getName() == "PipelineFlags");
    }

    static bool hasVisibleUserObject(osg::UserDataContainer* container)
    {
        if (!container) return false;
        for (unsigned int i = 0; i < container->getNumUserObjects(); ++i)
        {
            if (!isInternalUserObject(container->getUserObject(i))) return true;
        }
        return false;
    }

    static void showUserObject(osg::Object* obj, int index)
    {
        if (!obj) return;
        if (isInternalUserObject(obj)) return;  // internal pipeline bookkeeping, not user data
        std::string label = std::string(obj->libraryName()) + "::" + obj->className();
        if (!obj->getName().empty()) label += " '" + obj->getName() + "'";

        ImGui::PushID(index);
        if (ImGui::TreeNodeEx("##userObject", ImGuiTreeNodeFlags_DefaultOpen, "%s", label.c_str()))
        {
            std::string value = getValueObjectText(obj);
            if (!value.empty()) ImGui::TextWrapped("Value: %s", value.c_str());
        #ifdef VIEWER_INSPECTOR_HAS_BIM
            showBimObject(obj);
        #endif
            ImGui::TreePop();
        }
        ImGui::PopID();
    }

    /* ---------- animation controls ---------- */

    static void showTweenControls(osgVerse::TweenAnimation* anim)
    {
        std::vector<std::string> names = anim->getAnimationNames();
        if (names.empty()) { ImGui::TextDisabled("(no clips)"); return; }

        std::string current = anim->getCurrentAnimation();
        if (current.empty()) current = names[0];
        if (ImGui::BeginCombo("Clip", current.c_str()))
        {
            for (size_t i = 0; i < names.size(); ++i)
            {
                bool selected = (names[i] == current);
                if (ImGui::Selectable(names[i].c_str(), selected))
                    anim->play(names[i], osgVerse::TweenAnimation::Looping);
                if (selected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }

        if (ImGui::Button("Play")) anim->play(current, osgVerse::TweenAnimation::Looping);
        ImGui::SameLine();
        if (ImGui::Button("Stop")) anim->stop();

        float ratio = (float)anim->getCurrentTimeRatio();
        char text[64]; snprintf(text, sizeof(text), "%.0f%%", ratio * 100.0f);
        ImGui::ProgressBar(ratio, ImVec2(-1.0f, 0.0f), text);
        ImGui::Text("Time: %.2fs", anim->getCurrentTime());
    }

    static void showPlayerControls(osgVerse::ViewerInspector* owner,
                                   osgVerse::PlayerAnimation* anim)
    {
        std::vector<std::string> names = anim->getAnimationNames();
        if (names.empty()) { ImGui::TextDisabled("(no clips)"); return; }

        std::string key = owner->getPlayerAnimationKey();
        bool validKey = false;
        for (size_t i = 0; i < names.size(); ++i) { if (names[i] == key) validKey = true; }
        if (!validKey) { key = names[0]; owner->setPlayerAnimationKey(key); }

        if (ImGui::BeginCombo("Clip", key.c_str()))
        {
            for (size_t i = 0; i < names.size(); ++i)
            {
                bool selected = (names[i] == key);
                if (ImGui::Selectable(names[i].c_str(), selected))
                {
                    owner->setPlayerAnimationKey(names[i]);
                    anim->select(names[i], 1.0f, true);
                }
                if (selected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }

        bool playing = anim->getPlaying();
        if (ImGui::Button("Play"))
        {
            if (anim->getAnimationWeight(key) <= 0.0f) anim->select(key, 1.0f, true);
            anim->setPlaying(true);
        }
        ImGui::SameLine();
        if (ImGui::Button("Stop")) anim->setPlaying(false);

        float ratio = anim->getTimeRatio(key), duration = anim->getDuration(key);
        char text[64]; snprintf(text, sizeof(text), "%.0f%%", ratio * 100.0f);
        ImGui::ProgressBar(ratio, ImVec2(-1.0f, 0.0f), text);
        ImGui::Text("%s  %.2fs / %.2fs", playing ? "Playing" : "Stopped",
                    ratio * duration, duration);
    }

    static void drawSelection(osgVerse::ViewerInspector* owner)
    {
        osg::Node* node = owner->getSelectedNode();
        if (!node) return;

        const std::vector<osg::ref_ptr<osg::Node>>& levels = owner->getSelectionLevels();
        int level = owner->getSelectionLevel();
        bool canCoarser = level > 0, canFiner = level + 1 < (int)levels.size();

        if (!canCoarser) ImGui::BeginDisabled();
        if (ImGui::ArrowButton("##coarser", ImGuiDir_Left)) owner->setSelectionLevel(level - 1);
        if (!canCoarser) ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::Text("Type: %s", node->className());
        ImGui::SameLine();
        if (!canFiner) ImGui::BeginDisabled();
        if (ImGui::ArrowButton("##finer", ImGuiDir_Right)) owner->setSelectionLevel(level + 1);
        if (!canFiner) ImGui::EndDisabled();

        ImGui::TextWrapped("Name: %s",
                           node->getName().empty() ? "(unnamed)" : node->getName().c_str());
        if (node->getNumDescriptions() > 0)
        {
            ImGui::TextUnformatted("Description:");
            for (unsigned int i = 0; i < node->getNumDescriptions(); ++i)
                ImGui::BulletText("%s", node->getDescription(i).c_str());
        }
        else
            ImGui::TextDisabled("Description: (none)");

        ImGui::Separator();
        if (ImGui::CollapsingHeader("User Data", ImGuiTreeNodeFlags_DefaultOpen))
        {
            bool any = false;
            for (int i = level; i >= 0; --i)
            {
                osg::Node* n = levels[i].get();
                osg::UserDataContainer* container = n ? n->getUserDataContainer() : NULL;
                if (!hasVisibleUserObject(container)) continue;

                any = true;
                std::string title = n->getName();
                if (title.empty()) title = n->className();
                else title += std::string(" (") + n->className() + ")";
                if (ImGui::TreeNodeEx((const void*)n, ImGuiTreeNodeFlags_DefaultOpen,
                                      "%s", title.c_str()))
                {
                    for (unsigned int j = 0; j < container->getNumUserObjects(); ++j)
                        showUserObject(container->getUserObject(j), (int)j);
                    ImGui::TreePop();
                }
            }
            if (!any) ImGui::TextDisabled("(no user data)");
        }

        if (owner->getTweenAnimation() || owner->getPlayerAnimation())
        {
            ImGui::Separator();
            ImGui::TextUnformatted("Animation");
            if (osgVerse::TweenAnimation* tween = owner->getTweenAnimation())
                showTweenControls(tween);
            else if (osgVerse::PlayerAnimation* player = owner->getPlayerAnimation())
                showPlayerControls(owner, player);
        }
    }

    static TweenAnimation* findTweenAnimation(osg::Node* node)
    {
        osg::NodeCallback* cb = node ?
            dynamic_cast<osg::NodeCallback*>(node->getUpdateCallback()) : NULL;
        while (cb)
        {
            TweenAnimation* tween = dynamic_cast<TweenAnimation*>(cb);
            if (tween) return tween;
            cb = dynamic_cast<osg::NodeCallback*>(cb->getNestedCallback());
        }
        return NULL;
    }

    static PlayerAnimation* findPlayerAnimation(osg::Node* node)
    {
        osg::NodeCallback* cb = node ?
            dynamic_cast<osg::NodeCallback*>(node->getUpdateCallback()) : NULL;
        while (cb)
        {
            PlayerAnimation* player = dynamic_cast<PlayerAnimation*>(cb);
            if (player) return player;
            cb = dynamic_cast<osg::NodeCallback*>(cb->getNestedCallback());
        }
        return NULL;
    }

    /** The selection bound of NodeSelector stores its color in an overall vertex-color array,
        which OSG dispatches as the current osg_Color attribute. That value is not restored when
        the next geometry has no color array, while the deferred G-buffer shader reads osg_Color
        unconditionally: the next frame would multiply the whole scene by the selection color.
        The overlay camera is the last render stage, so resetting the attribute here keeps the
        pipeline's next frame untouched. */
    class ResetColorAttributeCallback : public CameraDrawCallback
    {
    public:
        virtual void operator()(osg::RenderInfo& renderInfo) const
        {
            osg::State* state = renderInfo.getState();
            if (state) state->Color(1.0f, 1.0f, 1.0f, 1.0f);
        }
    };
}

/* ViewerInspector */

struct InspectorPanel : public ImGuiContentHandler
{
    osg::observer_ptr<ViewerInspector> owner;

    virtual void runInternal(ImGuiManager* mgr)
    {
        ViewerInspector* inspector = owner.get();
        if (!inspector || !inspector->hasSelection()) return;

        std::map<std::string, ImFont*>::iterator font = ImGuiFonts.find("LXGWFasmartGothic");
        if (font != ImGuiFonts.end()) ImGui::PushFont(font->second);

        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        const float width = 380.0f, margin = 12.0f;
        ImGui::SetNextWindowPos(
            ImVec2(viewport->WorkPos.x + viewport->WorkSize.x - width - margin,
                   viewport->WorkPos.y + margin), ImGuiCond_Always);
        ImGui::SetNextWindowSize(
            ImVec2(width, viewport->WorkSize.y - margin * 2.0f), ImGuiCond_Always);

        ImGuiWindowFlags flags = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize
                               | ImGuiWindowFlags_NoCollapse;
        if (ImGui::Begin("Object Inspector", NULL, flags)) drawSelection(inspector);
        ImGui::End();

        if (font != ImGuiFonts.end()) ImGui::PopFont();
    }
};

ViewerInspector::ViewerInspector(osgViewer::View* view, Pipeline* pipeline,
                                 osg::Group* hostRoot, osg::Node* sceneRoot)
    : _view(view), _pipeline(pipeline), _hostRoot(hostRoot), _sceneRoot(sceneRoot),
      _level(-1), _applied(false),
      _pushX(0.0f), _pushY(0.0f), _pushed(false)
{
}

ViewerInspector::~ViewerInspector()
{
    if (_selector.valid()) _selector->clearAllSelectedNodes();
}

void ViewerInspector::apply()
{
    if (_applied || !_view.valid() || !_hostRoot.valid()) return;
    _applied = true;

    _auxRoot = new osg::Group;
    _auxRoot->setName("InspectorAuxRoot");
    Pipeline::setPipelineMask(*_auxRoot, FORWARD_SCENE_MASK);
    _hostRoot->addChild(_auxRoot.get());

    // The selection box is drawn after the final display pass, in world space, by a
    // POST_RENDER camera that inherits the view/projection of the scene cameras
    _camera = new osg::Camera;
    _camera->setName("InspectorCamera");
    _camera->setClearMask(GL_DEPTH_BUFFER_BIT);
    _camera->setRenderOrder(osg::Camera::POST_RENDER, 10001);
    _camera->setComputeNearFarMode(osg::Camera::DO_NOT_COMPUTE_NEAR_FAR);
    if (_view->getCamera() && _view->getCamera()->getViewport())
        _camera->setViewport(new osg::Viewport(*_view->getCamera()->getViewport()));
    _auxRoot->addChild(_camera.get());

    _selector = new NodeSelector;
    _selector->setMainCamera(_pipeline.valid() ? _pipeline->getForwardCamera() : NULL);
    _selector->setBoundType(NodeSelector::BOUND_BOX);
    _selector->setBoundColor(osg::Vec4(1.0f, 0.75f, 0.2f, 1.0f));
    _selector->setBoundDeltaLength(0.25f);
    _camera->addChild(_selector->getAuxiliaryRoot());

    _panel = new InspectorPanel;
    _panel->owner = this;

    _imgui = new ImGuiManager;
    _imgui->setChineseSimplifiedFont(MISC_DIR + "LXGWFasmartGothic.otf");
    _imgui->initialize(_panel.get(), false);
    _imgui->addToView(_view.get(), _camera.get());

    // Installed as the final draw callback: the selection bound leaves the current osg_Color
    // attribute at the bound color, which would tint the following frame (see the callback)
    osg::ref_ptr<ResetColorAttributeCallback> resetColor = new ResetColorAttributeCallback;
    resetColor->setup(_camera.get(), 3);

    // Added after the ImGui handler so that clicks on the panel never reach the picking
    _view->addEventHandler(this);
}

void ViewerInspector::selectNode(osg::Node* node)
{
    _levels.clear();
    if (node)
    {
        std::vector<osg::Node*> chain;
        for (osg::Node* n = node; n != NULL; n = (n->getNumParents() > 0) ? n->getParent(0) : NULL)
            chain.push_back(n);
        _levels.assign(chain.rbegin(), chain.rend());
        _level = (int)_levels.size() - 1;
    }
    else
        _level = -1;
    updateSelection();
}

osg::Node* ViewerInspector::getSelectedNode() const
{
    if (_level < 0 || _level >= (int)_levels.size()) return NULL;
    return _levels[_level].get();
}

void ViewerInspector::setSelectionLevel(int level)
{
    if (level < 0) level = 0;
    else if (level >= (int)_levels.size()) level = (int)_levels.size() - 1;
    if (level == _level) return;

    _level = level;
    updateSelection();
}

void ViewerInspector::selectFromIntersection(const IntersectionResult& result)
{
    _levels.clear();
    for (size_t i = 0; i < result.nodePath.size(); ++i)
    { if (result.nodePath[i]) _levels.push_back(result.nodePath[i]); }

    // Prefer the drawable level; NodeSelector only accepts osg::Node, so a drawable which
    // is not a node falls back to the nearest Geode above it
    osg::Node* picked = dynamic_cast<osg::Node*>(result.drawable.get());
    if (picked) _levels.push_back(picked);
    else
    {
        osg::Node* geode = NULL;
        for (int i = (int)result.nodePath.size() - 1; i >= 0 && !geode; --i)
        { if (dynamic_cast<osg::Geode*>(result.nodePath[i])) geode = result.nodePath[i]; }

        if (geode)
        {
            while (!_levels.empty() && _levels.back().get() != geode) _levels.pop_back();
        }
    }

    if (_levels.empty()) { clearSelection(); return; }
    _level = (int)_levels.size() - 1;
    updateSelection();
}

void ViewerInspector::clearSelection()
{
    _levels.clear(); _level = -1;
    _tween = NULL; _player = NULL; _playerKey.clear();
    if (_selector.valid()) _selector->clearAllSelectedNodes();
}

void ViewerInspector::updateSelection()
{
    if (_selector.valid()) _selector->clearAllSelectedNodes();
    osg::Node* node = getSelectedNode();
    if (_selector.valid() && node) _selector->addSelectedNode(node);
    updateAnimations();
}

void ViewerInspector::updateAnimations()
{
    _tween = NULL; _player = NULL; _playerKey.clear();
    for (osg::Node* n = getSelectedNode(); n != NULL;
         n = (n->getNumParents() > 0) ? n->getParent(0) : NULL)
    {
        if (!_tween.valid()) _tween = findTweenAnimation(n);
        if (!_player.valid()) _player = findPlayerAnimation(n);
        if (_tween.valid() && _player.valid()) break;
    }

    if (_player.valid())
    {
        std::vector<std::string> names = _player->getAnimationNames();
        if (!names.empty()) _playerKey = names[0];
    }
}

bool ViewerInspector::handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter& aa)
{
    // Ctrl + left click selects; the press position distinguishes a click from a camera drag
    if (ea.getButton() != osgGA::GUIEventAdapter::LEFT_MOUSE_BUTTON) return false;
    if (ea.getEventType() == osgGA::GUIEventAdapter::PUSH)
    {
        _pushX = ea.getX(); _pushY = ea.getY(); _pushed = true;
        return false;
    }
    if (ea.getEventType() != osgGA::GUIEventAdapter::RELEASE || !_pushed) return false;
    _pushed = false;

    if (!(ea.getModKeyMask() & osgGA::GUIEventAdapter::MODKEY_CTRL)) return false;
    float dx = ea.getX() - _pushX, dy = ea.getY() - _pushY;
    if (dx * dx + dy * dy > 16.0f) return false;  // Ctrl + drag still navigates the camera

    if (ImGui::GetCurrentContext() != NULL)
    { if (ImGui::GetIO().WantCaptureMouse) return false; }

    osgViewer::View* view = dynamic_cast<osgViewer::View*>(&aa);
    osg::Camera* camera = _pipeline.valid() ? _pipeline->getForwardCamera() : NULL;
    if (!camera && view) camera = view->getCamera();
    osg::Node* root = _sceneRoot.get();
    if (!root && view) root = view->getSceneData();
    if (!camera || !root) return false;

    osg::Matrix invVP =
        osg::Matrix::inverse(camera->getViewMatrix() * camera->getProjectionMatrix());
    osg::Vec3d start =
        osg::Vec3d(ea.getXnormalized(), ea.getYnormalized(), -1.0) * invVP;
    osg::Vec3d end =
        osg::Vec3d(ea.getXnormalized(), ea.getYnormalized(), 1.0) * invVP;

    IntersectionCondition condition;
    IntersectionResult result = findNearestIntersection(root, start, end, &condition);
    if (!result.drawable) { clearSelection(); return false; }

    selectFromIntersection(result);
    return false;
}
}
