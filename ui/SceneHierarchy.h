#ifndef MANA_UI_SCENEHIERARCHY_HPP
#define MANA_UI_SCENEHIERARCHY_HPP

#include "ImGui.h"
#include "ImGuiComponents.h"
#include "../script/Entry.h"
#include <osgViewer/View>
#include <map>

namespace osgVerse
{
    struct SceneDataProxy : public osg::Referenced
    {
        osg::observer_ptr<osg::Object> data;
        SceneDataProxy(osg::Object* o) { data = o; }

        template<typename T>
        static T get(osg::Referenced* ud)
        {
            SceneDataProxy* p = static_cast<SceneDataProxy*>(ud);
            return p ? dynamic_cast<T>(p->data.get()) : NULL;
        }
    };

    class SceneHierarchy : public ImGuiComponentBase
    {
    public:
        SceneHierarchy();
        void setViewer(osgViewer::View* view, osg::Node* rootNode = NULL);

        TreeView* getTreeView() { return _treeView.get(); }
        TreeView::TreeData* getViewerRoot() { return _camTreeData.get(); }
        TreeView::TreeData* getSceneRoot() { return _sceneTreeData.get(); }

        typedef std::map<osg::Object*, std::vector<osg::observer_ptr<TreeView::TreeData>>> NodeToItemMapper;
        NodeToItemMapper& getNodeToItemMap() { return _nodeToItemMap; }

        typedef std::map<std::string, osg::ref_ptr<LibraryEntry>> EntryMapper;
        EntryMapper& getEntries() { return _entries; }

        typedef std::function<void(TreeView*, TreeView::TreeData*)> ActionCallback;
        void setItemClickAction(ActionCallback act) { _clickAction = act; }
        void setItemDoubleClickAction(ActionCallback act) { _dbClickAction = act; }

        // Called after an item's visibility checkbox toggles the object mask,
        // so that external editors (e.g. a properties panel) can re-sync
        typedef std::function<void(TreeView*, TreeView::TreeData*, bool)> VisibilityCallback;
        void setItemVisibilityAction(VisibilityCallback act) { _visAction = act; }

        TreeView::TreeData* addItem(TreeView::TreeData* parent, osg::Object* obj,
                                    bool asSubGraph = true, unsigned int parentMask = 0xffffffff);
        bool removeItem(TreeView::TreeData* parent, osg::Object* obj, bool asSubGraph = true);
        void refreshItem(TreeView::TreeData* parent = NULL);

        /** Find the tree item mapped to a scene object, or NULL if it has no item */
        TreeView::TreeData* findItem(osg::Object* obj) const;

        /** Programmatically select an item (highlight it in the tree and optionally run
            the click action). Used for picking a node in the 3D view. */
        void selectItem(TreeView::TreeData* item, bool notify = true, bool scrollIntoView = false);

        /** Clear the current selection (also runs the click action with a NULL item) */
        void clearSelection(bool notify = true);

        /** Move an item up/down among its siblings, reordering the scene graph the same way */
        bool moveOperation(TreeView::TreeData* item, bool moveUp);

        /** Add a primitive geometry (Box/Sphere/Cylinder/Cone/Capsule/Plane/Quad) under an item */
        bool addGeometryOperation(TreeView::TreeData* item, const std::string& primitive);

        /** Create a child object (e.g. "osg::MatrixTransform", "osg::Camera") through the
            osgVerseScript LibraryEntry interface and attach it with serializer methods */
        bool addOperation(TreeView::TreeData* item, const std::string& childType);

        /** Create an osgVerse::LightDrawable inside a Geode and attach it to the group item */
        bool addLightOperation(TreeView::TreeData* item);

        /** Attach an already loaded node through the serializer and add its items to the tree */
        bool addNodeOperation(TreeView::TreeData* item, osg::Node* node);

        /** Load a node file and add it under the item (selected/root by default) */
        bool importOperation(TreeView::TreeData* item, const std::string& fileName);

        /** Remove an item and its object from all of its parents */
        bool removeOperation(TreeView::TreeData* child);

        /** Remove all children of the scene root (used by "New Scene"/"Open Scene") */
        bool clearOperation();

        /** Serialization-based clipboard operations: objects are written to/read from an in-memory
            OSG serialized stream and attached through the serializer method layer */
        bool copyOperation(TreeView::TreeData* item, bool asShare = false);
        bool cutOperation(TreeView::TreeData* item);
        bool pasteOperation(TreeView::TreeData* item);
        bool shareOperation(TreeView::TreeData* item) { return copyOperation(item, true); }
        bool unshareOperation(TreeView::TreeData* item);
        bool hasClipboard() const;

        /** Rename an item's object through the serializer property interface */
        bool renameOperation(TreeView::TreeData* item, const std::string& newName);
        bool requestRenameOperation(TreeView::TreeData* item);

        /** Change an item's object visibility (node/drawable node mask) */
        bool setVisibleOperation(TreeView::TreeData* item, bool visible);
        bool toggleVisibleOperation(TreeView::TreeData* item);

        /** Find the first scene item whose object name/class matches the given text */
        TreeView::TreeData* findItemByName(const std::string& name) const;

        /** Get the item mapped to an object under a specific parent (or NULL) */
        TreeView::TreeData* findChildItem(TreeView::TreeData* parent, osg::Object* obj) const;

        /** Get the selected item (or NULL when nothing is selected) */
        TreeView::TreeData* getSelectedItem() const { return _selectedItem.get(); }

        /** Public accessor for the object owned by an item */
        osg::Object* getItemObject(TreeView::TreeData* item) const { return getObject(item); }

        virtual bool show(ImGuiManager* mgr, ImGuiContentHandler* content);
        void showPopupMenu(osgVerse::TreeView::TreeData* item, osgVerse::ImGuiManager* mgr,
                           osgVerse::ImGuiContentHandler* content);

    protected:
        MenuBar::MenuItemData createPopupMenu(const std::string& name,
                                              ImGuiComponentBase::ActionCallback cb = NULL);
        void updateStateInformation(TreeView::TreeData* item, osg::Object* obj, unsigned int parentMask);
        void removeUnusedItem(TreeView::TreeData* parent, bool recursively);

        // Toggle a node/drawable's visibility through its node mask. The mask
        // bits also carry pipeline classification in osgVerse, so the original
        // mask is saved on hide, and restored on show only if the mask was not
        // modified elsewhere in the meantime
        void setObjectVisible(osg::Object* obj, bool visible);

        osg::Object* getObject(TreeView::TreeData* item) const;
        TreeView::TreeData* getParentItem(TreeView::TreeData* item) const;
        TreeView::TreeData* getSceneRootItem() const;

        bool addObjectOperation(TreeView::TreeData* targetItem, osg::Object* child, bool selectNew);
        bool serializeObject(osg::Object* obj, std::string& data, bool& isNode);
        osg::Object* deserializeObject(const std::string& data, bool isNode);
        void registerItem(TreeView::TreeData* item, osg::Object* obj);
        void unregisterItem(TreeView::TreeData* item, osg::Object* obj);
        void unregisterSubtree(TreeView::TreeData* item);
        void removeTreeSubtree(TreeView::TreeData* parent, TreeView::TreeData* item);

        osg::ref_ptr<TreeView> _treeView;
        osg::ref_ptr<TreeView::TreeData> _camTreeData, _sceneTreeData;
        osg::ref_ptr<MenuBar> _popupBar;
        osg::observer_ptr<TreeView::TreeData> _selectedItem;
        std::vector<MenuBarBase::MenuItemData> _popupMenus;
        NodeToItemMapper _nodeToItemMap;
        EntryMapper _entries;

        ActionCallback _clickAction, _dbClickAction;
        VisibilityCallback _visAction;
        std::string _postfix;
        int _stateFlags;  // small button display: 0: ss, 1: cb, 2: refcount
        bool _selectedItemPopupTriggered;
        std::map<osg::Object*, unsigned int> _hiddenMasks;  // saved node masks of hidden items
        std::string _clipboardData;
        bool _clipboardIsNode;
        osg::ref_ptr<osg::Object> _sharedClipboard;
    };
}

#endif
