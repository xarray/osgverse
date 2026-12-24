#include PREPENDED_HEADER
#include <osgDB/ReadFile>
#include <osgDB/FileNameUtils>
#include <osgGA/StateSetManipulator>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>
#include <picojson.h>
#include <readerwriter/OrbitObjectManipulator.h>
#include "defines.h"
GlobalData g_data;

#include <wrappers/Export.h>
#ifdef OSG_LIBRARY_STATIC
USE_OSG_PLUGINS()
USE_VERSE_PLUGINS()
USE_VERSE_WRAPPERS()
#endif
USE_GRAPICSWINDOW_IMPLEMENTATION(SDL)
USE_GRAPICSWINDOW_IMPLEMENTATION(GLFW)

class MyViewer : public osgViewer::Viewer
{
public:
    MyViewer(osgVerse::Pipeline* p) : osgViewer::Viewer(), _pipeline(p) {}
    osg::ref_ptr<osgVerse::Pipeline> _pipeline;

protected:
    virtual osg::GraphicsOperation* createRenderer(osg::Camera* camera)
    {
        if (_pipeline.valid()) return _pipeline->createRenderer(camera);
        else return osgViewer::Viewer::createRenderer(camera);
    }
};

class SceneManipulator : public osgVerse::OrbitObjectManipulator
{
public:
    SceneManipulator() : osgVerse::OrbitObjectManipulator() {}
    virtual bool performMovement()
    {
        if (_ga_t0.get() == NULL || _ga_t1.get() == NULL) return false;
        double eventTimeDelta = _ga_t0->getTime() - _ga_t1->getTime();
        if (eventTimeDelta < 0.0) eventTimeDelta = 0.0;

        float dx = _ga_t0->getXnormalized() - _ga_t1->getXnormalized();
        float dy = _ga_t0->getYnormalized() - _ga_t1->getYnormalized();
        if (dx == 0.0 && dy == 0.0) return false;

        unsigned int bm = _ga_t1->getButtonMask(), mk = _ga_t1->getModKeyMask();
        bool modKeyDown = (mk & osgGA::GUIEventAdapter::MODKEY_ALT);
        if (bm == osgGA::GUIEventAdapter::RIGHT_MOUSE_BUTTON && modKeyDown)
        {
            return performMovementRightMouseButton(eventTimeDelta, dx, dy);
        }
        else if ((bm == osgGA::GUIEventAdapter::LEFT_MOUSE_BUTTON && modKeyDown) ||
            bm == osgGA::GUIEventAdapter::RIGHT_MOUSE_BUTTON)
        {
            return performMovementLeftMouseButton(eventTimeDelta, dx, dy);
        }
        else if (bm == osgGA::GUIEventAdapter::MIDDLE_MOUSE_BUTTON)
        {
            return performMovementMiddleMouseButton(eventTimeDelta, dx, dy);
        }
        return false;
    }
};

/** Handle single left clicks in the 3D view: pick the object under the cursor and select
    the corresponding item (or the nearest parent item) in the scene hierarchy. */
class ScenePickHandler : public osgGA::GUIEventHandler
{
public:
    ScenePickHandler(osgVerse::SceneHierarchy* hierarchy, osg::Camera* cam, osg::Node* sceneRoot)
        : _hierarchy(hierarchy), _camera(cam), _sceneRoot(sceneRoot), _pushX(0.0f), _pushY(0.0f),
          _pushed(false) {}

    virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter& aa)
    {
        if (ea.getEventType() == osgGA::GUIEventAdapter::PUSH &&
            ea.getButton() == osgGA::GUIEventAdapter::LEFT_MOUSE_BUTTON)
        {
            _pushX = ea.getX(); _pushY = ea.getY(); _pushed = true;
        }
        else if (ea.getEventType() == osgGA::GUIEventAdapter::RELEASE && _pushed &&
                 ea.getButton() == osgGA::GUIEventAdapter::LEFT_MOUSE_BUTTON)
        {
            _pushed = false;

            // Never pick when the click belongs to the UI (or a gizmo): otherwise clicking a
            // hierarchy row would also pick the scene and the two selections would fight.
            if (ea.getModKeyMask() & osgGA::GUIEventAdapter::MODKEY_ALT) return false;
            if (ImGui::GetCurrentContext() != NULL)
            {
                ImGuiIO& io = ImGui::GetIO();
                if (io.WantCaptureMouse || ImGuizmo::IsUsing()) return false;
            }

            // Only accept a click, not a camera drag
            float dx = ea.getX() - _pushX, dy = ea.getY() - _pushY;
            if (dx * dx + dy * dy > 16.0f) return false;

            osg::Camera* cam = _camera.get(); osg::Node* root = _sceneRoot.get();
            if (cam == NULL || root == NULL || !_hierarchy.valid()) return false;

            // Build the world-space pick ray from the display camera and intersect the scene
            osg::Matrix invVP = osg::Matrix::inverse(
                cam->getViewMatrix() * cam->getProjectionMatrix());
            osg::Vec3d start = osg::Vec3d(ea.getXnormalized(), ea.getYnormalized(), -1.0) * invVP;
            osg::Vec3d end = osg::Vec3d(ea.getXnormalized(), ea.getYnormalized(), 1.0) * invVP;

            osgVerse::IntersectionResult result =
                osgVerse::findNearestIntersection(root, start, end, &_condition);

            // Select the nearest mapped *node* (walking up from the picked drawable). NodeSelector
            // can only bound osg::Node, so picking the drawable itself would leave no box to show.
            osgVerse::TreeView::TreeData* item = NULL;
            if (result.drawable.valid())
            {
                for (int i = (int)result.nodePath.size() - 1; i >= 0 && item == NULL; --i)
                    item = _hierarchy->findItem(result.nodePath[i]);
            }

            // Nothing hit (empty space, or the sky which is not part of sceneRoot): clear selection
            if (item != NULL) _hierarchy->selectItem(item, true, true);
            else _hierarchy->clearSelection(true);
        }
        return false;
    }

protected:
    osg::observer_ptr<osgVerse::SceneHierarchy> _hierarchy;
    osg::observer_ptr<osg::Camera> _camera;
    osg::observer_ptr<osg::Node> _sceneRoot;
    osgVerse::IntersectionCondition _condition;
    float _pushX, _pushY; bool _pushed;
};

EditorContentHandler::EditorContentHandler()
    : _uiFrameNumber(0), _hasHome(false), _wireframe(false)
{
    std::string err, file = BASE_DIR + "/misc/editor_defaults.json";
    osgVerse::SerializerFactory* factory = osgVerse::SerializerFactory::instance();

    std::ifstream in(file.c_str(), std::ios::in | std::ios::binary);
    picojson::value document; err = picojson::parse(document, in);
    if (err.empty())
    {
        picojson::value& propJson = document.get("property");
        picojson::array& blJson = propJson.get("blacklists").get<picojson::array>();
        for (size_t i = 0; i < blJson.size(); ++i)
            factory->registerPropertyHint(blJson[i].get<std::string>(), osgVerse::SerializerFactory::BLACKLISTED, NULL);

        // TODO: readonly properties
    }

    std::map<std::string, std::pair<std::string, GLenum>> glEnums = osgVerse::createGLEnumMapper();
    for (std::map<std::string, std::pair<std::string, GLenum>>::iterator it = glEnums.begin();
         it != glEnums.end(); ++it) { factory->registerGLEnum(it->second.first, it->first, it->second.second); }

    // Reuse a shared GL enum group for properties named differently (e.g. BlendFunc's
    // SourceRGB/DestinationRGB use the "Blending" group), otherwise their TypeSelector
    // combo would have no item to select and display as "???".
    std::map<std::string, std::string> glAliases = osgVerse::createGLEnumPropertyAliases();
    for (std::map<std::string, std::string>::iterator a = glAliases.begin();
         a != glAliases.end(); ++a)
    {
        for (std::map<std::string, std::pair<std::string, GLenum>>::iterator it = glEnums.begin();
             it != glEnums.end(); ++it)
        {
            if (it->second.first == a->second)
                factory->registerGLEnum(a->first, it->first, it->second.second);
        }
    }

    _mainMenu = new osgVerse::MainMenuBar;
    _mainMenu->userData = this;
    createEditorMenu1();
    createEditorMenu2();
    createEditorMenu3();

    _navigationData = new osgVerse::SceneNavigation;
    _navigationData->setCamera(g_data.view->getCamera());
    _navigationData->setTransformAction([this](osgVerse::SceneNavigation* nav, osg::Transform* t)
    {
        // Notify properties
        for (size_t i = 0; i < _interfaces.size(); ++i) _interfaces[i]->dirty();
    });

    _hierarchyData = new osgVerse::SceneHierarchy;
    _hierarchyData->setViewer(g_data.view.get(), g_data.sceneRoot.get());
    _hierarchyData->setItemClickAction(
        [this](osgVerse::TreeView* tree, osgVerse::TreeView::TreeData* item) {
            osg::Object* obj = (item != NULL) ?
                osgVerse::SceneDataProxy::get<osg::Object*>(item->userData.get()) : NULL;
            g_data.selector->clearAllSelectedNodes();
            if (obj != NULL)
            {
                _entry = osgVerse::SerializerFactory::instance()
                       ->createInterfaces(obj, NULL, _interfaces);
                _navigationData->setSelection(dynamic_cast<osg::Transform*>(obj));
                g_data.selector->addSelectedNode(dynamic_cast<osg::Node*>(obj));
            }
            else
            {
                // NULL item means "clear": empty the properties panel and the 3D selection
                _entry = NULL; _interfaces.clear();
                _navigationData->setSelection(NULL);
            }
        });
    _hierarchyData->setItemDoubleClickAction(
        [this](osgVerse::TreeView* tree, osgVerse::TreeView::TreeData* item) {
            // Double click focuses the camera on the item's object: the view direction is unchanged,
            // the object just becomes the new orbit center (so navigating orbits around it)
            if (item == NULL || !g_data.view.valid()) return;
            osg::Object* obj = osgVerse::SceneDataProxy::get<osg::Object*>(item->userData.get());
            osg::Node* node = dynamic_cast<osg::Node*>(obj);
            
            osgVerse::OrbitObjectManipulator* manip = dynamic_cast<osgVerse::OrbitObjectManipulator*>(
                g_data.view->getCameraManipulator());
            if (node == NULL || manip == NULL) return;

            osg::Camera* cam = g_data.pipeline.valid() ? g_data.pipeline->getForwardCamera() : NULL;
            manip->focusOnObject(node, cam);
        });
    _hierarchyData->setItemVisibilityAction(
        [this](osgVerse::TreeView* tree, osgVerse::TreeView::TreeData* item, bool visible) {
            // Select the toggled item: the click action rebuilds the property
            // interfaces, so the NodeMask row shows the value just written
            if (item != NULL) _hierarchyData->selectItem(item, true, false);
        });

    _hierarchy = new osgVerse::Window(TR0("Hierarchy") + "##editor");
    _hierarchy->pos = osg::Vec2(0.0f, 0.02f);
    _hierarchy->size = osg::Vec2(0.15f, 0.75f);
    _hierarchy->alpha = 0.9f;
    _hierarchy->flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_HorizontalScrollbar;
    _hierarchy->userData = this;

    _navigation = new osgVerse::Window(TR0("Navigation") + "##editor");
    _navigation->pos = osg::Vec2(0.2f, 0.02f);
    _navigation->size = osg::Vec2(0.38f, 0.115f);  // kept attached to the properties panel
    _navigation->alpha = 0.0f; _navigation->withBorder = false;
    _navigation->flags = ImGuiWindowFlags_NoDecoration;
    _navigation->userData = this;

    _properties = new osgVerse::Window(TR0("Properties") + "##editor");
    _properties->pos = osg::Vec2(0.75f, 0.02f);
    _properties->size = osg::Vec2(0.25f, 0.75f);
    _properties->alpha = 0.9f;
    _properties->flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_HorizontalScrollbar;
    _properties->userData = this;

    updateRecentMenu();
}

std::string EditorContentHandler::defaultDialogDirectory() const
{
    if (!_workspaceDir.empty()) return _workspaceDir;
    if (!_currentSceneFile.empty())
    {
        std::string dir = osgDB::getFilePath(_currentSceneFile);
        if (!dir.empty()) return dir;
    }
    return ".";
}

void EditorContentHandler::notifyError(const std::string& title, const std::string& message)
{ osgVerse::FileDialog::notify(osgVerse::FileDialog::Error, title, message, osgVerse::FileDialog::Ok); }

void EditorContentHandler::notifyInfo(const std::string& title, const std::string& message)
{ osgVerse::FileDialog::notify(osgVerse::FileDialog::Info, title, message, osgVerse::FileDialog::Ok); }

void EditorContentHandler::addRecentFile(const std::string& file)
{
    if (file.empty()) return;
    for (size_t i = 0; i < _recentFiles.size(); ++i)
    {
        if (_recentFiles[i] == file) { _recentFiles.erase(_recentFiles.begin() + i); break; }
    }
    _recentFiles.insert(_recentFiles.begin(), file);
    if (_recentFiles.size() > 10) _recentFiles.resize(10);
    updateRecentMenu();
}

void EditorContentHandler::updateRecentMenu()
{
    if (!_mainMenu.valid()) return;
    for (size_t i = 0; i < _mainMenu->menuDataList.size(); ++i)
    {
        std::vector<osgVerse::MenuBar::MenuItemData>& items = _mainMenu->menuDataList[i].items;
        for (size_t j = 0; j < items.size(); ++j)
        {
            osgVerse::MenuBar::MenuItemData& item = items[j];
            std::string base = item.name.substr(0, item.name.find("##"));
            if (base != "Open Recently") continue;
            item.subItems.clear();
            for (size_t k = 0; k < _recentFiles.size(); ++k)
            {
                std::string file = _recentFiles[k];
                osgVerse::MenuBar::MenuItemData recentItem(
                    file + "##recent" + std::to_string(k));
                recentItem.callback = [this, file](osgVerse::ImGuiManager*,
                    osgVerse::ImGuiContentHandler*, osgVerse::ImGuiComponentBase*)
                { openScene(file); };
                item.subItems.push_back(recentItem);
            }
            if (!_recentFiles.empty())
                item.subItems.push_back(osgVerse::MenuBar::MenuItemData::separator);
            osgVerse::MenuBar::MenuItemData clearItem(osgVerse::MenuBar::TR("Clear All") + "##menu010301");
            clearItem.callback = [this](osgVerse::ImGuiManager*, osgVerse::ImGuiContentHandler*,
                                        osgVerse::ImGuiComponentBase*)
            { _recentFiles.clear(); updateRecentMenu(); };
            item.subItems.push_back(clearItem);
            return;
        }
    }
}

void EditorContentHandler::setMenuItemChecked(const std::string& name, bool checked)
{
    if (!_mainMenu.valid()) return;
    for (size_t i = 0; i < _mainMenu->menuDataList.size(); ++i)
    {
        std::vector<osgVerse::MenuBar::MenuItemData>& items = _mainMenu->menuDataList[i].items;
        for (size_t j = 0; j < items.size(); ++j)
        {
            osgVerse::MenuBar::MenuItemData& item = items[j];
            std::string base = item.name.substr(0, item.name.find("##"));
            if (base == name) { item.selected = checked; continue; }
            for (size_t k = 0; k < item.subItems.size(); ++k)
            {
                osgVerse::MenuBar::MenuItemData& sub = item.subItems[k];
                std::string subBase = sub.name.substr(0, sub.name.find("##"));
                if (subBase == name) sub.selected = checked;
            }
        }
    }
}

void EditorContentHandler::newScene()
{
    if (!_hierarchyData.valid()) return;
    _hierarchyData->clearOperation();
    _hierarchyData->clearSelection(true);
    _interfaces.clear(); _entry = NULL;
    _currentSceneFile.clear();
    osg::MatrixTransform* rootTransform =
        dynamic_cast<osg::MatrixTransform*>(g_data.sceneRoot.get());
    if (rootTransform) rootTransform->setMatrix(osg::Matrix::identity());
}

bool EditorContentHandler::openScene(const std::string& file)
{
    if (file.empty() || !_hierarchyData.valid() || !g_data.sceneRoot.valid()) return false;
    osg::ref_ptr<osg::Node> loaded = osgDB::readNodeFile(file);
    if (!loaded.valid())
    {
        notifyError(TR0("Open Scene"), "Failed to load scene file:\n" + file);
        return false;
    }

    newScene();
    osgVerse::TreeView::TreeData* rootItem = _hierarchyData->findItem(g_data.sceneRoot.get());
    osg::ref_ptr<osg::MatrixTransform> loadedRoot = dynamic_cast<osg::MatrixTransform*>(loaded.get());
    if (loadedRoot.valid() && loadedRoot->getName() == "SceneRoot")
    {
        // Saved documents store our anchor SceneRoot transform: adopt its matrix and children
        osg::MatrixTransform* targetRoot =
            dynamic_cast<osg::MatrixTransform*>(g_data.sceneRoot.get());
        if (targetRoot) targetRoot->setMatrix(loadedRoot->getMatrix());
        while (loadedRoot->getNumChildren() > 0)
        {
            osg::ref_ptr<osg::Node> child = loadedRoot->getChild(0);
            loadedRoot->removeChild((unsigned int)0);
            _hierarchyData->addNodeOperation(rootItem, child.get());
        }
    }
    else
        _hierarchyData->addNodeOperation(rootItem, loaded.get());

    _currentSceneFile = file;
    addRecentFile(file);
    if (g_data.view.valid())
    {
        g_data.view->getCameraManipulator()->home(0.0);
        _hasHome = false;
    }
    return true;
}

bool EditorContentHandler::saveScene(const std::string& fileName)
{
    if (fileName.empty() || !g_data.sceneRoot.valid()) return false;
    std::string file = fileName;
    if (osgDB::getLowerCaseFileExtension(file).empty()) file += ".osgb";
    if (!osgDB::writeNodeFile(*g_data.sceneRoot, file))
    {
        notifyError(TR0("Save Scene"), "Failed to save scene file:\n" + file);
        return false;
    }
    _currentSceneFile = file;
    addRecentFile(file);
    return true;
}

bool EditorContentHandler::saveSceneAs()
{
    std::string defaultPath = _currentSceneFile.empty() ?
        (defaultDialogDirectory() + "/scene.osgb") : _currentSceneFile;
    std::string file = osgVerse::FileDialog::saveFile(
        TR0("Save Scene As"), defaultPath, "*.osgb;*.osgt;*.osg|OpenSceneGraph scene files");
    if (file.empty()) return false;
    return saveScene(file);
}

void EditorContentHandler::importScene()
{
    std::string file = osgVerse::FileDialog::selectFile(
        TR0("Import Scene"), defaultDialogDirectory(),
        "*.osgb;*.osgt;*.osg;*.ive;*.osgx;*.gltf;*.glb;*.fbx;*.obj|3D scene files");
    if (file.empty() || !_hierarchyData.valid()) return;
    if (!_hierarchyData->importOperation(_hierarchyData->getSelectedItem(), file))
        notifyError(TR0("Import Scene"), "Failed to import scene file:\n" + file);
}

void EditorContentHandler::addNodeOfType(const std::string& type)
{
    if (_hierarchyData.valid())
        _hierarchyData->addOperation(_hierarchyData->getSelectedItem(), type);
}

void EditorContentHandler::addGeometryOfType(const std::string& primitive)
{
    if (_hierarchyData.valid())
        _hierarchyData->addGeometryOperation(_hierarchyData->getSelectedItem(), primitive);
}

void EditorContentHandler::addLight()
{
    if (_hierarchyData.valid())
        _hierarchyData->addLightOperation(_hierarchyData->getSelectedItem());
}

void EditorContentHandler::removeSelectedNode()
{
    if (_hierarchyData.valid() && _hierarchyData->getSelectedItem())
        _hierarchyData->removeOperation(_hierarchyData->getSelectedItem());
}

void EditorContentHandler::renameSelectedNode()
{
    if (_hierarchyData.valid() && _hierarchyData->getSelectedItem())
        _hierarchyData->requestRenameOperation(_hierarchyData->getSelectedItem());
}

void EditorContentHandler::setSelectedVisible(bool visible)
{
    if (_hierarchyData.valid() && _hierarchyData->getSelectedItem())
        _hierarchyData->setVisibleOperation(_hierarchyData->getSelectedItem(), visible);
}

void EditorContentHandler::copySelected(bool asShare)
{
    if (_hierarchyData.valid() && _hierarchyData->getSelectedItem())
        _hierarchyData->copyOperation(_hierarchyData->getSelectedItem(), asShare);
}

void EditorContentHandler::cutSelected()
{
    if (_hierarchyData.valid() && _hierarchyData->getSelectedItem())
        _hierarchyData->cutOperation(_hierarchyData->getSelectedItem());
}

void EditorContentHandler::pasteClipboard()
{
    if (_hierarchyData.valid())
        _hierarchyData->pasteOperation(_hierarchyData->getSelectedItem());
}

void EditorContentHandler::unshareSelected()
{
    if (_hierarchyData.valid() && _hierarchyData->getSelectedItem())
        _hierarchyData->unshareOperation(_hierarchyData->getSelectedItem());
}

void EditorContentHandler::findNode()
{
    if (!_hierarchyData.valid()) return;
    osgVerse::ImGuiComponentBase::registerInputDialog(
        [this](const std::string& value, bool confirmed)
        {
            if (!confirmed || value.empty() || !_hierarchyData.valid()) return;
            osgVerse::TreeView::TreeData* item = _hierarchyData->findItemByName(value);
            if (item) _hierarchyData->selectItem(item, true, true);
        },
        "FindNodeDialog##editor", TR0("Find Node"), "", true, TR0("OK"), TR0("Cancel"));
}

void EditorContentHandler::changeView(int viewType)
{
    if (!g_data.view.valid()) return;
    osgGA::OrbitManipulator* manip = dynamic_cast<osgGA::OrbitManipulator*>(
        g_data.view->getCameraManipulator());
    if (!manip) return;
    osg::Vec3d eye, center, up;
    manip->getTransformation(eye, center, up);
    double distance = (eye - center).length();
    if (distance <= 0.0) distance = 10.0;

    osg::Vec3d dir = eye - center;
    if (viewType == 1) { dir.set(0.0, 0.0, 1.0); up.set(0.0, 1.0, 0.0); }
    else if (viewType == 2) { dir.set(0.0, -1.0, 0.0); up.set(0.0, 0.0, 1.0); }
    else if (viewType == 3) { dir.set(-1.0, 0.0, 0.0); up.set(0.0, 0.0, 1.0); }
    else { dir.set(1.0, -1.0, 0.6); up.set(0.0, 0.0, 1.0); }
    dir.normalize();
    manip->setTransformation(center + dir * distance, center, up);
}

void EditorContentHandler::toggleWireframe(bool wireframe)
{
    _wireframe = wireframe;
    if (!g_data.sceneRoot.valid()) return;
    osg::StateSet* ss = g_data.sceneRoot->getOrCreateStateSet();
    if (wireframe)
        ss->setAttributeAndModes(new osg::PolygonMode(osg::PolygonMode::FRONT_AND_BACK,
                                                     osg::PolygonMode::LINE), osg::StateAttribute::ON);
    else
        ss->setAttributeAndModes(new osg::PolygonMode(osg::PolygonMode::FRONT_AND_BACK,
                                                     osg::PolygonMode::FILL), osg::StateAttribute::ON);
}

void EditorContentHandler::toggleFullScreen()
{
    if (!g_data.view.valid()) return;
    osgGA::EventQueue* queue = g_data.view->getEventQueue();
    if (!queue) return;
    queue->keyPress('f'); queue->keyRelease('f');
}

void EditorContentHandler::setLayoutPreset(int preset)
{
    if (!_hierarchy.valid() || !_properties.valid() || !_navigation.valid()) return;
    if (preset == 2)  // clean: hide all editing panels
    {
        _hierarchy->isOpen = false; _properties->isOpen = false; _navigation->isOpen = false;
    }
    else if (preset == 1)  // tall: panels take the full height
    {
        _hierarchy->isOpen = true; _properties->isOpen = true; _navigation->isOpen = true;
        _hierarchy->resize(osg::Vec2(0.0f, 0.02f), osg::Vec2(0.18f, 0.95f));
        _properties->resize(osg::Vec2(0.72f, 0.02f), osg::Vec2(0.28f, 0.95f));
    }
    else  // default
    {
        _hierarchy->isOpen = true; _properties->isOpen = true; _navigation->isOpen = true;
        _hierarchy->resize(osg::Vec2(0.0f, 0.02f), osg::Vec2(0.15f, 0.75f));
        _properties->resize(osg::Vec2(0.75f, 0.02f), osg::Vec2(0.25f, 0.75f));
    }
}

void EditorContentHandler::runInternal(osgVerse::ImGuiManager* mgr)
{
    ImGui::PushFont(ImGuiFonts["LXGWFasmartGothic"]);

    bool done = _hierarchy->show(mgr, this), edited = false;
    if (done)
    {
        _hierarchyData->show(mgr, this);
        _hierarchy->showEnd();
    }

    // Keep the navigation bar attached to the left side of the properties panel
    osg::Vec4 propRect = _properties->getCurrentRectangle();
    if (propRect[2] > 0.0f && propRect[3] > 0.0f)
    {
        _navigation->pos = osg::Vec2(propRect[0] - _navigation->size[0] - 0.005f, propRect[1]);
        _navigation->sizeApplied = false;  // apply the new position at each frame
    }

    done = _navigation->show(mgr, this);
    if (done)
    {
        _navigationData->show(mgr, this);
        _navigation->showEnd();
    }

    done = _properties->show(mgr, this);
    if (done)
    {
        for (size_t i = 0; i < _interfaces.size(); ++i)
        {
            _interfaces[i]->show(mgr, this);
            edited |= _interfaces[i]->checkEdited();
        }
        if (edited) _hierarchyData->refreshItem();
        _properties->showEnd();
    }

    setMenuItemChecked("Show Hierarchy", _hierarchy->isOpen);
    setMenuItemChecked("Show Properties", _properties->isOpen);
    setMenuItemChecked("Show Navigation", _navigation->isOpen);
    setMenuItemChecked("Show Wireframe", _wireframe);
    _mainMenu->show(mgr, this);

    bool confirmed = false; std::string inputValue;
    osgVerse::ImGuiComponentBase::showConfirmDialog(confirmed);
    osgVerse::ImGuiComponentBase::showInputDialog(confirmed);
    osgVerse::ImGuiComponentBase::showFloatingWindows(mgr, this);

    ImGui::PopFont();
    _uiFrameNumber++;
}

int main(int argc, char** argv)
{
    osg::setNotifyHandler(new osgVerse::ConsoleHandler);
    osg::ArgumentParser arguments = osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    osgVerse::updateOsgBinaryWrappers();

    // Core scene graph
    osg::ref_ptr<osg::MatrixTransform> sceneRoot = new osg::MatrixTransform;
    sceneRoot->setName("SceneRoot");
    osgVerse::Pipeline::setPipelineMask(*sceneRoot, DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK);

    osg::ref_ptr<osg::Group> auxRoot = new osg::Group;
    auxRoot->setName("AuxRoot");
    osgVerse::Pipeline::setPipelineMask(*auxRoot, FORWARD_SCENE_MASK);

    osg::ref_ptr<osg::Group> root = new osg::Group;
    root->addChild(sceneRoot.get());
    root->addChild(auxRoot.get());

    // Main light
    osg::ref_ptr<osgVerse::LightDrawable> light0 = new osgVerse::LightDrawable;
    light0->setColor(osg::Vec3(1.5f, 1.5f, 1.2f));
    light0->setDirection(osg::Vec3(0.02f, 0.1f, -1.0f));
    light0->setDirectional(true);

    osg::ref_ptr<osg::Geode> lightGeode = new osg::Geode;
    lightGeode->addDrawable(light0.get());
    root->addChild(lightGeode.get());

    // Pipeline initialization
    osg::ref_ptr<osgVerse::Pipeline> pipeline = new osgVerse::Pipeline;
    int screenNo = 0; arguments.read("--screen", screenNo);

    // Performance options (same set as osgVerse_Viewer) for large tiled datasets:
    // the default pipeline (3 shadow cascades + SSAO/SSGI/bloom/exposure) renders
    // this 15M-triangle site at ~10 fps; --photogrammetry or the individual
    // --no-* flags restore interactive frame rates.
    bool photoMode = arguments.read("--photogrammetry");
    bool noShadows = arguments.read("--no-shadows");
    bool noPost = arguments.read("--no-posteffects");
    bool noSSAO = arguments.read("--no-ssao");
    bool noSSGI = arguments.read("--no-ssgi");
    bool noBloom = arguments.read("--no-bloom");
    bool noExposure = arguments.read("--no-exposure");

    // Set-up the viewer
    MyViewer viewer(pipeline.get());
    viewer.addEventHandler(new osgViewer::StatsHandler);
    viewer.addEventHandler(new osgViewer::WindowSizeHandler);
    //viewer.addEventHandler(new osgGA::StateSetManipulator(viewer.getCamera()->getOrCreateStateSet()));
    viewer.setCameraManipulator(new SceneManipulator);
    viewer.setSceneData(root.get());
    //viewer.setKeyEventSetsDone(0);
    viewer.setThreadingModel(osgViewer::Viewer::SingleThreaded);
    viewer.setUpViewOnSingleScreen(screenNo);

    float lodScale = photoMode ? 2.5f : 1.0f;
    if (arguments.read("--lod-scale", lodScale) || photoMode)
        viewer.getCamera()->setLODScale(lodScale);
    {
        osgDB::DatabasePager* pager = viewer.getDatabasePager();
        if (pager)
        {
            int pagerThreads = photoMode ? 8 : 4;
            const char* threadsEnv = getenv("VERSE_PAGER_THREADS");
            if (threadsEnv && atoi(threadsEnv) > 0) pagerThreads = atoi(threadsEnv);
            arguments.read("--pager-threads", pagerThreads);
            if (pagerThreads > 0)
                pager->setUpThreads((unsigned int)pagerThreads, 1);

            int maxLod = 3000;
            const char* maxLodEnv = getenv("VERSE_PAGER_MAX_LOD");
            if (maxLodEnv && atoi(maxLodEnv) > 0) maxLod = atoi(maxLodEnv);
            arguments.read("--pager-max-lod", maxLod);
            if (maxLod > 0) pager->setTargetMaximumNumberOfPageLOD(maxLod);

            if (arguments.read("--shared-textures") || photoMode)
            {
                pager->setUnrefImageDataAfterApplyPolicy(false, false);
                osgDB::Registry::instance()->setSharedStateManager(
                    new osgDB::SharedStateManager);
            }
        }
    }

    osgVerse::StandardPipelineParameters params(SHADER_DIR, SKYBOX_DIR + "sunset.png");
    if (photoMode || noShadows) params.shadowNumber = 0;
    if (noPost) params.enablePostEffects = false;
    if (noSSAO) params.enableAO = false;
    if (noSSGI) params.enableGI = false;
    if (photoMode || noBloom) params.enableBloom = false;
    if (photoMode || noExposure) params.enableExposure = false;
    setupStandardPipeline(pipeline.get(), &viewer, params);

    osgVerse::ShadowModule* shadow = static_cast<osgVerse::ShadowModule*>(pipeline->getModule("Shadow"));
    if (shadow)
    {
        if (shadow->getFrustumGeode())
        {
            osgVerse::Pipeline::setPipelineMask(*shadow->getFrustumGeode(), FORWARD_SCENE_MASK);
            root->addChild(shadow->getFrustumGeode());
        }
    }

    osgVerse::LightModule* light = static_cast<osgVerse::LightModule*>(pipeline->getModule("Light"));
    if (light) light->setMainLight(light0.get(), "Shadow");

    // Post-HUD displays and utilities
#if !defined(OSG_GLES2_AVAILABLE) && !defined(OSG_GLES3_AVAILABLE)
    osg::ref_ptr<osg::Camera> skyCamera = osgVerse::SkyBox::createSkyCamera();
    auxRoot->addChild(skyCamera.get());

    osg::ref_ptr<osgVerse::SkyBox> skybox = new osgVerse::SkyBox(pipeline.get());
    {
        skybox->setSkyShaders(osgDB::readShaderFile(osg::Shader::VERTEX, SHADER_DIR + "skybox.vert.glsl"),
                              osgDB::readShaderFile(osg::Shader::FRAGMENT, SHADER_DIR + "skybox.frag.glsl"));
        skybox->setEnvironmentMap(params.skyboxMap.get(), false);
        skyCamera->addChild(skybox.get());
    }
#endif

    osg::ref_ptr<osg::Camera> postCamera = new osg::Camera;
    postCamera->setClearMask(GL_DEPTH_BUFFER_BIT);
    postCamera->setRenderOrder(osg::Camera::POST_RENDER, 10000);
    // Compute near/far from the selector bounds themselves. Inheriting the scene/forward camera's
    // clipped projection made the bound box disappear once the camera moved far away.
    postCamera->setComputeNearFarMode(osg::Camera::COMPUTE_NEAR_FAR_USING_BOUNDING_VOLUMES);
    auxRoot->addChild(postCamera.get());

    osg::ref_ptr<osgVerse::NodeSelector> selector = new osgVerse::NodeSelector;
    {
        selector->setMainCamera(pipeline->getForwardCamera());
        postCamera->addChild(selector->getAuxiliaryRoot());
        // TODO: also add to hud camera?
    }

    g_data.mainCamera = viewer.getCamera();
    g_data.sceneRoot = sceneRoot.get();
    g_data.auxiliaryRoot = auxRoot.get();
    g_data.selector = selector.get();
    g_data.view = &viewer;
    g_data.pipeline = pipeline.get();
    g_data.shadow = shadow;

    // UI settings
    osg::ref_ptr<EditorContentHandler> editorCore = new EditorContentHandler;

    osg::ref_ptr<osgVerse::ImGuiManager> imgui = new osgVerse::ImGuiManager;
    imgui->setChineseSimplifiedFont(MISC_DIR + "LXGWFasmartGothic.otf");
    imgui->initialize(editorCore.get());
    imgui->addToView(&viewer, postCamera.get());
    imgui->setGuiTexture("Navigation", BASE_DIR + "/textures/navigation.png");

    // Clicking an object in the 3D view selects the matching hierarchy item (and vice versa)
    viewer.addEventHandler(new ScenePickHandler(editorCore->getHierarchyData(),
                                                pipeline->getForwardCamera(), sceneRoot.get()));

    // Start with test scene
    osg::ref_ptr<osg::Node> scene = osgDB::readNodeFiles(arguments);
    if (!scene) scene = osgDB::readNodeFile(BASE_DIR + "/models/Sponza.osgb");
    g_data.sceneRoot->addChild(scene.get());
    g_data.view->getCameraManipulator()->home(0.0);

    editorCore->getHierarchyData()->addItem(NULL, g_data.sceneRoot.get());
    int result = viewer.run();

    // Explicit teardown while the viewer (and its GL context) is still alive:
    // make sure all rendering threads have joined (the ImGui PRE/POST_DRAW
    // callbacks run in the drawing thread and must not race the cleanup),
    // then shutdown ImGui first (idempotent), then release the scene graph
    // before the static singletons (TileManager, LightGlobalManager...)
    // get destructed
    viewer.stopThreading();
    imgui->shutdown();
    viewer.setSceneData(NULL);
    return result;
}
