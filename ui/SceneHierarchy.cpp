#include <osg/io_utils>
#include <osg/Version>
#include <osg/Texture2D>
#include <osg/MatrixTransform>
#include <osg/PagedLOD>
#include <osg/Geometry>
#include <osg/Geode>
#include <osg/Array>
#include <osg/ValueObject>
#include <osgDB/ReadFile>
#include <osgDB/Registry>
#include <osgDB/Options>
#include <osgDB/FileNameUtils>
#include <modeling/Utilities.h>
#include <nanoid/nanoid.h>
#include "SceneHierarchy.h"
#include "Utilities.h"
#include <algorithm>
#include <cctype>
#include <iostream>
#include <sstream>
#include <stack>
using namespace osgVerse;

// osg::Object::asDrawable() only exists from OSG 3.6.0 on; fall back to RTTI for older versions.
static osg::Drawable* asDrawableObject(osg::Object* obj)
{
#if OSG_VERSION_GREATER_THAN(3, 5, 9)
    return obj ? obj->asDrawable() : NULL;
#else
    return dynamic_cast<osg::Drawable*>(obj);
#endif
}

// osg::Object::asNode() is unavailable before OSG 3.4; fall back to RTTI for older versions.
static osg::Node* asNodeObject(osg::Object* obj)
{
#if OSG_VERSION_GREATER_THAN(3, 3, 0)
    return obj ? obj->asNode() : NULL;
#else
    return dynamic_cast<osg::Node*>(obj);
#endif
}

// osg::Drawable inherits osg::Node (and so supports node masks) only since OSG 3.4.
static unsigned int getNodeMaskSafe(osg::Node* node, osg::Drawable* drawable)
{
#if OSG_VERSION_GREATER_THAN(3, 3, 0)
    return node ? node->getNodeMask() : (drawable ? drawable->getNodeMask() : 1u);
#else
    return node ? node->getNodeMask() : 1u;
#endif
}

static void setNodeMaskSafe(osg::Node* node, osg::Drawable* drawable, unsigned int mask)
{
#if OSG_VERSION_GREATER_THAN(3, 3, 0)
    if (node) node->setNodeMask(mask); else if (drawable) drawable->setNodeMask(mask);
#else
    if (node) node->setNodeMask(mask); else (void)drawable;
#endif
}

// Build a solid box centered at the origin (4 vertices per face, so each face gets a flat normal)
static osg::Geometry* createBoxGeometry(float size)
{
    const float h = size * 0.5f;
    const osg::Vec3 normals[6] =
    {
        osg::Vec3(0.0f, 0.0f, 1.0f), osg::Vec3(0.0f, 0.0f, -1.0f),
        osg::Vec3(1.0f, 0.0f, 0.0f), osg::Vec3(-1.0f, 0.0f, 0.0f),
        osg::Vec3(0.0f, 1.0f, 0.0f), osg::Vec3(0.0f, -1.0f, 0.0f)
    };
    const osg::Vec3 corners[6][4] =
    {
        { osg::Vec3(-h, -h,  h), osg::Vec3( h, -h,  h), osg::Vec3( h,  h,  h), osg::Vec3(-h,  h,  h) },  // +Z
        { osg::Vec3(-h, -h, -h), osg::Vec3(-h,  h, -h), osg::Vec3( h,  h, -h), osg::Vec3( h, -h, -h) },  // -Z
        { osg::Vec3( h, -h, -h), osg::Vec3( h,  h, -h), osg::Vec3( h,  h,  h), osg::Vec3( h, -h,  h) },  // +X
        { osg::Vec3(-h, -h, -h), osg::Vec3(-h, -h,  h), osg::Vec3(-h,  h,  h), osg::Vec3(-h,  h, -h) },  // -X
        { osg::Vec3(-h,  h, -h), osg::Vec3(-h,  h,  h), osg::Vec3( h,  h,  h), osg::Vec3( h,  h, -h) },  // +Y
        { osg::Vec3(-h, -h, -h), osg::Vec3( h, -h, -h), osg::Vec3( h, -h,  h), osg::Vec3(-h, -h,  h) }   // -Y
    };
    const osg::Vec2 texcoords[4] =
    {
        osg::Vec2(0.0f, 0.0f), osg::Vec2(1.0f, 0.0f),
        osg::Vec2(1.0f, 1.0f), osg::Vec2(0.0f, 1.0f)
    };

    osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec3Array> na = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec2Array> ta = new osg::Vec2Array;
    osg::ref_ptr<osg::DrawElementsUInt> de = new osg::DrawElementsUInt(GL_TRIANGLES);
    for (int f = 0; f < 6; ++f)
    {
        unsigned int base = (unsigned int)va->size();
        for (int i = 0; i < 4; ++i)
        {
            va->push_back(corners[f][i]); na->push_back(normals[f]); ta->push_back(texcoords[i]);
        }
        de->push_back(base); de->push_back(base + 1); de->push_back(base + 2);
        de->push_back(base); de->push_back(base + 2); de->push_back(base + 3);
    }
    return osgVerse::createGeometry(va.get(), na.get(), ta.get(), de.get());
}

// Build a quad on the XY plane, centered at the origin
static osg::Geometry* createPlaneGeometry(float size)
{
    const float h = size * 0.5f;
    osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array;
    va->push_back(osg::Vec3(-h, -h, 0.0f)); va->push_back(osg::Vec3(h, -h, 0.0f));
    va->push_back(osg::Vec3(h, h, 0.0f)); va->push_back(osg::Vec3(-h, h, 0.0f));
    osg::ref_ptr<osg::Vec2Array> ta = new osg::Vec2Array;
    ta->push_back(osg::Vec2(0.0f, 0.0f)); ta->push_back(osg::Vec2(1.0f, 0.0f));
    ta->push_back(osg::Vec2(1.0f, 1.0f)); ta->push_back(osg::Vec2(0.0f, 1.0f));
    osg::ref_ptr<osg::DrawArrays> da = new osg::DrawArrays(GL_QUADS, 0, 4);
    return osgVerse::createGeometry(va.get(), NULL, ta.get(), da.get());
}

// Build a capsule (cylindrical body + two hemisphere caps) aligned with the Z axis, centered at
// the origin. There is no helper for this shape in modeling/Utilities.h, so the profile is revolved
// here: the radius/z/normal of every ring is listed and then turned around the Z axis.
static osg::Geometry* createCapsuleGeometry(float radius, float height, int segments)
{
    const float halfPi = 1.5707963268f, twoPi = 6.2831853072f;
    const float half = height * 0.5f; const int rings = 8;
    std::vector<osg::Vec4> profile;  // (radius, z, normalRadius, normalZ) for each ring
    for (int i = 0; i <= rings; ++i)  // bottom hemisphere: bottom pole -> equator
    {
        float a = halfPi * (float)i / (float)rings;
        profile.push_back(osg::Vec4(radius * sinf(a), -half - radius * cosf(a), sinf(a), -cosf(a)));
    }
    for (int i = 0; i <= rings; ++i)  // top hemisphere: equator -> top pole
    {
        float a = halfPi * (1.0f - (float)i / (float)rings);
        profile.push_back(osg::Vec4(radius * sinf(a), half + radius * cosf(a), sinf(a), cosf(a)));
    }

    osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec3Array> na = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec2Array> ta = new osg::Vec2Array;
    const int P = (int)profile.size();
    for (int j = 0; j < P; ++j)
    {
        const osg::Vec4& p = profile[j];
        for (int i = 0; i <= segments; ++i)
        {
            float theta = twoPi * (float)i / (float)segments;
            float ct = cosf(theta), st = sinf(theta);
            va->push_back(osg::Vec3(p[0] * ct, p[0] * st, p[1]));
            na->push_back(osg::Vec3(p[2] * ct, p[2] * st, p[3]));
            ta->push_back(osg::Vec2((float)i / (float)segments, (float)j / (float)(P - 1)));
        }
    }

    osg::ref_ptr<osg::DrawElementsUInt> de = new osg::DrawElementsUInt(GL_TRIANGLES);
    for (int j = 0; j < P - 1; ++j)
    {
        for (int i = 0; i < segments; ++i)
        {
            unsigned int a = j * (segments + 1) + i, b = a + 1,
                         c = (j + 1) * (segments + 1) + i, d = c + 1;
            de->push_back(a); de->push_back(b); de->push_back(c);
            de->push_back(b); de->push_back(d); de->push_back(c);
        }
    }
    return osgVerse::createGeometry(va.get(), na.get(), ta.get(), de.get());
}

// Create a primitive geometry for the "Add Child > Geometry" menu. Shapes that already have a
// builder in modeling/Utilities.h are created directly; Box/Plane/Capsule are built above.
static osg::Geometry* createPrimitiveGeometry(const std::string& type)
{
    const int segments = 32;
    if (type == "Box") return createBoxGeometry(2.0f);
    if (type == "Plane" || type == "Quad") return createPlaneGeometry(2.0f);
    if (type == "Capsule") return createCapsuleGeometry(1.0f, 2.0f, segments);
    if (type == "Sphere") return osgVerse::createEllipsoid(osg::Vec3(), 1.0f, 1.0f, 1.0f, segments);
    if (type == "Cylinder")
        return osgVerse::createPrism(osg::Vec3(0.0f, 0.0f, -1.0f), 1.0f, 1.0f, 2.0f, segments, true);
    if (type == "Cone")
        return osgVerse::createPyramid(osg::Vec3(0.0f, 0.0f, -1.0f), 1.0f, 2.0f, segments, true);
    return NULL;
}

class HierarchyCreatingVisitor : public osg::NodeVisitor
{
public:
    HierarchyCreatingVisitor(SceneHierarchy* h, TreeView::TreeData* parent, bool m)
        : osg::NodeVisitor(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN)
    {
        _maskStack.push(0xffffffff); _itemStack.push(parent);
        _hierarchy = h; _removingMode = m;
        setNodeMaskOverride(0xffffffff);
    }

    virtual void apply(osg::Drawable& node)
    {
#if OSG_VERSION_GREATER_THAN(3, 4, 1)
        _maskStack.push(_maskStack.top() & node.getNodeMask());
        push(&node); traverse(node); pop(&node);
        _maskStack.pop();
#endif
    }

    virtual void apply(osg::Geometry& node)
    {
#if OSG_VERSION_GREATER_THAN(3, 4, 1)
        _maskStack.push(_maskStack.top() & node.getNodeMask());
        push(&node); traverse(node); pop(&node);
        _maskStack.pop();
#endif
    }

    virtual void apply(osg::Node& node)
    {
        _maskStack.push(_maskStack.top() & node.getNodeMask());
        push(&node); traverse(node); pop(&node);
        _maskStack.pop();
    }

    virtual void apply(osg::Geode& node)
    {
        _maskStack.push(_maskStack.top() & node.getNodeMask());
#if OSG_VERSION_LESS_OR_EQUAL(3, 4, 1)
        for (unsigned int i = 0; i < node.getNumDrawables(); ++i)
            apply(*node.getDrawable(i));
#endif
        push(&node); traverse(node); pop(&node);
        _maskStack.pop();
    }

    void push(osg::Object* obj)
    {
        if (_removingMode)
        {
            TreeView::TreeData* parent = _itemStack.empty() ? NULL : _itemStack.top();
            TreeView::TreeData* item = _hierarchy->findChildItem(parent, obj);
            _itemStack.push(item ? item : parent);
        }
        else
        {
            TreeView::TreeData* item =
                _hierarchy->addItem(_itemStack.top(), obj, false, _maskStack.top());
            _itemStack.push(item ? item : _itemStack.top());
        }
    }

    void pop(osg::Object* obj)
    {
        _itemStack.pop();
        if (_removingMode && !_itemStack.empty())
        {
            TreeView::TreeData* parent = _itemStack.top();
            _hierarchy->removeItem(parent, obj, false);
        }
    }

protected:
    std::stack<unsigned int> _maskStack;
    std::stack<TreeView::TreeData*> _itemStack;
    osg::observer_ptr<SceneHierarchy> _hierarchy;
    bool _removingMode;
};

SceneHierarchy::SceneHierarchy()
    : _stateFlags(0), _selectedItemPopupTriggered(false)
{
    _postfix = "##" + nanoid::generate(8);
    _entries["osg"] = new LibraryEntry("osg");

    _treeView = new TreeView;
    _treeView->userData = this;
    {
        _camTreeData = new TreeView::TreeData;
        _camTreeData->name = TR("Viewer"); _camTreeData->id = "##viewer" + _postfix;
        _treeView->treeDataList.push_back(_camTreeData);

        _sceneTreeData = new TreeView::TreeData;
        _sceneTreeData->name = TR("Scene"); _sceneTreeData->id = "##scene_root" + _postfix;
        _treeView->treeDataList.push_back(_sceneTreeData);
    }

    // Selected events:
    // 1. LMB selects/double-clicks item: callbacks
    // 2. RMB selects item/empty = show popup window
    _treeView->callback = [&](ImGuiManager*, ImGuiContentHandler*,
                              ImGuiComponentBase* me, const std::string& id)
    {
        TreeView* treeView = static_cast<TreeView*>(me);
        _selectedItem = treeView->findByID(id); _selectedItemPopupTriggered = false;
        if (!_selectedItem) return;

        if (!ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            { if (_clickAction) _clickAction(treeView, _selectedItem.get()); }
        else if (_dbClickAction)
            _dbClickAction(treeView, _selectedItem.get());
    };

    _treeView->callbackR = [&](ImGuiManager*, ImGuiContentHandler*,
                               ImGuiComponentBase* me, const std::string& id)
    {
        TreeView* treeView = static_cast<TreeView*>(me);
        _selectedItem = treeView->findByID(id);
        if (_selectedItem.valid()) _selectedItemPopupTriggered = true;
    };

    _treeView->callbackCB = [&](ImGuiManager*, ImGuiContentHandler*,
                                ImGuiComponentBase* me, const std::string& id, bool visible)
    {
        TreeView* treeView = static_cast<TreeView*>(me);
        TreeView::TreeData* item = treeView->findByID(id);
        if (item != NULL && item->userData.valid())
        {
            setObjectVisible(SceneDataProxy::get<osg::Object*>(item->userData.get()), visible);
            if (_visAction) _visAction(treeView, item, visible);
        }
    };

    _popupBar = new osgVerse::MenuBar;
    {
        MenuBar::MenuItemData newItem = createPopupMenu("Add Child");
        {
            newItem.subItems.push_back(createPopupMenu("Transform",
                [&](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase* me)
            {
                if (!addOperation(_selectedItem.get(), "osg::MatrixTransform"))
                    OSG_WARN << "[SceneHierarchy] Failed adding transform: " << _selectedItem->name << std::endl;
            }));

            MenuBar::MenuItemData newGeomItem = createPopupMenu("Geometry");
            {
                newGeomItem.subItems.push_back(createPopupMenu("Box",
                    [&](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase* me)
                { if (!addGeometryOperation(_selectedItem.get(), "Box")) OSG_WARN << "[SceneHierarchy] Failed adding Box" << std::endl; }));
                newGeomItem.subItems.push_back(createPopupMenu("Sphere",
                    [&](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase* me)
                { if (!addGeometryOperation(_selectedItem.get(), "Sphere")) OSG_WARN << "[SceneHierarchy] Failed adding Sphere" << std::endl; }));
                newGeomItem.subItems.push_back(createPopupMenu("Cylinder",
                    [&](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase* me)
                { if (!addGeometryOperation(_selectedItem.get(), "Cylinder")) OSG_WARN << "[SceneHierarchy] Failed adding Cylinder" << std::endl; }));
                newGeomItem.subItems.push_back(createPopupMenu("Cone",
                    [&](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase* me)
                { if (!addGeometryOperation(_selectedItem.get(), "Cone")) OSG_WARN << "[SceneHierarchy] Failed adding Cone" << std::endl; }));
                newGeomItem.subItems.push_back(createPopupMenu("Capsule",
                    [&](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase* me)
                { if (!addGeometryOperation(_selectedItem.get(), "Capsule")) OSG_WARN << "[SceneHierarchy] Failed adding Capsule" << std::endl; }));
                newGeomItem.subItems.push_back(createPopupMenu("Plane",
                    [&](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase* me)
                { if (!addGeometryOperation(_selectedItem.get(), "Plane")) OSG_WARN << "[SceneHierarchy] Failed adding Plane" << std::endl; }));
            }
            newItem.subItems.push_back(newGeomItem);

            newItem.subItems.push_back(createPopupMenu("Light",
                [&](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase* me)
            {
                if (!addLightOperation(_selectedItem.get()))
                    OSG_WARN << "[SceneHierarchy] Failed adding light" << std::endl;
            }));

            newItem.subItems.push_back(createPopupMenu("Camera",
                [&](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase* me)
            {
                if (!addOperation(_selectedItem.get(), "osg::Camera"))
                    OSG_WARN << "[SceneHierarchy] Failed adding camera: " << _selectedItem->name << std::endl;
            }));
        }
        _popupMenus.push_back(newItem);

        _popupMenus.push_back(createPopupMenu("Add from ...",
            [&](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase* me)
        {
            std::string file = FileDialog::selectFile(
                TR("Add from ..."), ".", "*.osgb;*.osgt;*.osg;*.ive;*.osgx;*.gltf;*.glb;*.fbx;*.obj|3D scene files");
            if (!file.empty())
            {
                if (!importOperation(_selectedItem.get(), file))
                    OSG_WARN << "[SceneHierarchy] Failed importing: " << file << std::endl;
            }
        }));

        _popupMenus.push_back(createPopupMenu("Remove",
            [&](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase* me)
        {
            if (!removeOperation(_selectedItem.get()))
                OSG_WARN << "[SceneHierarchy] Failed removing child: "
                         << (_selectedItem.valid() ? _selectedItem->name : std::string("?")) << std::endl;
        }));

        _popupMenus.push_back(osgVerse::MenuBar::MenuItemData::separator);

        _popupMenus.push_back(createPopupMenu("Move Up",
            [&](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase* me)
        {
            if (!moveOperation(_selectedItem.get(), true))
                OSG_WARN << "[SceneHierarchy] Failed moving up: "
                         << (_selectedItem.valid() ? _selectedItem->name : std::string("?")) << std::endl;
        }));

        _popupMenus.push_back(createPopupMenu("Move Down",
            [&](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase* me)
        {
            if (!moveOperation(_selectedItem.get(), false))
                OSG_WARN << "[SceneHierarchy] Failed moving down: "
                         << (_selectedItem.valid() ? _selectedItem->name : std::string("?")) << std::endl;
        }));

        _popupMenus.push_back(createPopupMenu("Cut",
            [&](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase* me)
        {
            if (!cutOperation(_selectedItem.get()))
                OSG_WARN << "[SceneHierarchy] Failed cutting item" << std::endl;
        }));

        _popupMenus.push_back(createPopupMenu("Copy",
            [&](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase* me)
        {
            if (!copyOperation(_selectedItem.get(), false))
                OSG_WARN << "[SceneHierarchy] Failed copying item" << std::endl;
        }));

        _popupMenus.push_back(createPopupMenu("Paste",
            [&](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase* me)
        {
            if (!pasteOperation(_selectedItem.get()))
                OSG_WARN << "[SceneHierarchy] Failed pasting item" << std::endl;
        }));

        _popupMenus.push_back(osgVerse::MenuBar::MenuItemData::separator);

        MenuBar::MenuItemData stateItem = createPopupMenu("Information");
        {
            stateItem.subItems.push_back(createPopupMenu("Stateset",
                [&](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase* me)
            { _stateFlags = 0; refreshItem(_sceneTreeData.get()); }));

            stateItem.subItems.push_back(createPopupMenu("Callback",
                [&](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase* me)
            { _stateFlags = 1; refreshItem(_sceneTreeData.get()); }));

            stateItem.subItems.push_back(createPopupMenu("Ref Count",
                [&](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase* me)
            { _stateFlags = 2; refreshItem(_sceneTreeData.get()); }));
        }
        _popupMenus.push_back(stateItem);

        _popupMenus.push_back(createPopupMenu("Hide",
            [&](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase* me)
        {
            if (!toggleVisibleOperation(_selectedItem.get()))
                OSG_WARN << "[SceneHierarchy] Failed toggling visibility" << std::endl;
        }));

        _popupMenus.push_back(createPopupMenu("Rename",
            [&](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase* me)
        {
            if (!requestRenameOperation(_selectedItem.get()))
                OSG_WARN << "[SceneHierarchy] Failed renaming item" << std::endl;
        }));

        _popupMenus.push_back(createPopupMenu("Share",
            [&](ImGuiManager*, ImGuiContentHandler*, ImGuiComponentBase* me)
        {
            if (!shareOperation(_selectedItem.get()))
                OSG_WARN << "[SceneHierarchy] Failed sharing item" << std::endl;
        }));
    }
}

MenuBar::MenuItemData SceneHierarchy::createPopupMenu(const std::string& name,
                                                      ImGuiComponentBase::ActionCallback cb)
{
    MenuBar::MenuItemData item(osgVerse::MenuBar::TR(name) + "##popup" + _postfix);
    item.callback = cb; return item;
}

void SceneHierarchy::setViewer(osgViewer::View* view, osg::Node* rootNode)
{
    _camTreeData->userData = NULL;
    _sceneTreeData->userData = new SceneDataProxy(
        (rootNode != NULL) ? rootNode : view->getSceneData());
}

void SceneHierarchy::registerItem(TreeView::TreeData* item, osg::Object* obj)
{
    if (!item || !obj) return;
    std::vector<osg::observer_ptr<TreeView::TreeData>>& list = _nodeToItemMap[obj];
    for (size_t i = 0; i < list.size();)
    {
        if (!list[i].valid()) list.erase(list.begin() + i); else ++i;
    }
    for (size_t i = 0; i < list.size(); ++i)
    {
        if (list[i].get() == item) return;
    }
    list.push_back(item);
}

void SceneHierarchy::unregisterItem(TreeView::TreeData* item, osg::Object* obj)
{
    NodeToItemMapper::iterator itr = _nodeToItemMap.find(obj);
    if (itr == _nodeToItemMap.end()) return;
    std::vector<osg::observer_ptr<TreeView::TreeData>>& list = itr->second;
    for (size_t i = 0; i < list.size();)
    {
        if (!list[i].valid() || list[i].get() == item) list.erase(list.begin() + i); else ++i;
    }
    if (list.empty()) _nodeToItemMap.erase(itr);
}

void SceneHierarchy::unregisterSubtree(TreeView::TreeData* item)
{
    if (!item) return;
    osg::Object* obj = getObject(item);
    if (obj) unregisterItem(item, obj);
    else  // the object may already be gone; drop the stale observer from any list
    {
        for (NodeToItemMapper::iterator itr = _nodeToItemMap.begin();
             itr != _nodeToItemMap.end();)
        {
            std::vector<osg::observer_ptr<TreeView::TreeData>>& list = itr->second;
            for (size_t i = 0; i < list.size();)
            {
                if (!list[i].valid() || list[i].get() == item) list.erase(list.begin() + i); else ++i;
            }
            if (list.empty()) _nodeToItemMap.erase(itr++); else ++itr;
        }
    }
    for (size_t i = 0; i < item->children.size(); ++i)
        unregisterSubtree(item->children[i].get());
}

void SceneHierarchy::removeTreeSubtree(TreeView::TreeData* parent, TreeView::TreeData* item)
{
    if (!parent || !item) return;
    unregisterSubtree(item);
    std::vector<osg::ref_ptr<TreeView::TreeData>>::iterator it =
        std::find(parent->children.begin(), parent->children.end(), item);
    if (it != parent->children.end()) parent->children.erase(it);
}

TreeView::TreeData* SceneHierarchy::findChildItem(TreeView::TreeData* parent, osg::Object* obj) const
{
    if (!parent || !obj) return NULL;
    for (size_t i = 0; i < parent->children.size(); ++i)
    {
        TreeView::TreeData* child = parent->children[i].get();
        if (child && getObject(child) == obj) return child;
    }
    return NULL;
}

TreeView::TreeData* SceneHierarchy::addItem(TreeView::TreeData* parent, osg::Object* obj,
                                            bool asSubGraph, unsigned int parentMask)
{
    if (!obj) return NULL; else if (!parent) parent = _sceneTreeData.get();
    if (asSubGraph)
    {
        osg::Node* node = dynamic_cast<osg::Node*>(obj);
        if (node != NULL && asDrawableObject(obj) == NULL)
        { HierarchyCreatingVisitor hv(this, parent, false); node->accept(hv); }
    }

    // Refreshing a selected item visits the item's own object with the item as parent:
    // do not create a duplicate child item representing the same object.
    TreeView::TreeData* treeItem = NULL;
    if (parent != _sceneTreeData.get() && parent != _camTreeData.get() &&
        getObject(parent) == obj)
        treeItem = parent;
    else
        treeItem = findChildItem(parent, obj);
    if (treeItem == NULL)
    {
        treeItem = new TreeView::TreeData;
        treeItem->id = "##node_" + nanoid::generate(8);
        treeItem->tooltip = obj->libraryName() + std::string("::") + obj->className();
        treeItem->userData = new SceneDataProxy(obj);
        parent->children.push_back(treeItem);
        registerItem(treeItem, obj);
    }
    updateStateInformation(treeItem, obj, parentMask);
    return treeItem;
}

void SceneHierarchy::removeUnusedItem(TreeView::TreeData* parent, bool recursively)
{
    if (!parent) return;
    for (size_t i = 0; i < parent->children.size();)
    {
        TreeView::TreeData* child = parent->children[i].get();
        removeUnusedItem(child, true);
        if (child->userData.valid())
        {
            SceneDataProxy* proxy = static_cast<SceneDataProxy*>(child->userData.get());
            if (proxy && !proxy->data)  // if data is empty, scene is already deleted
            {
                unregisterSubtree(child);
                parent->children.erase(parent->children.begin() + i); continue;
            }
        } ++i;
    }
}

void SceneHierarchy::refreshItem(TreeView::TreeData* parent)
{
    if (!parent) parent = _selectedItem.get(); if (!parent) parent = _sceneTreeData.get();
    if (!parent) return; else removeUnusedItem(parent, true);

    osg::Node* node = SceneDataProxy::get<osg::Node*>(parent->userData.get());
    if (node != NULL) { HierarchyCreatingVisitor hv(this, parent, false); node->accept(hv); }
}

TreeView::TreeData* SceneHierarchy::findItem(osg::Object* obj) const
{
    NodeToItemMapper::const_iterator itr = _nodeToItemMap.find(obj);
    if (itr == _nodeToItemMap.end()) return NULL;
    const std::vector<osg::observer_ptr<TreeView::TreeData>>& list = itr->second;
    for (size_t i = 0; i < list.size(); ++i)
    {
        if (list[i].valid()) return list[i].get();
    }
    return NULL;
}

void SceneHierarchy::selectItem(TreeView::TreeData* item, bool notify, bool scrollIntoView)
{
    if (!item) return;
    _selectedItem = item;
    if (_treeView.valid())
    {
        _treeView->selectedItemID = item->id;
        item->flags |= ImGuiTreeNodeFlags_Selected;
        if (scrollIntoView) _treeView->showItemInView(item->id);
    }
    if (notify && _clickAction) _clickAction(_treeView.get(), item);
}

void SceneHierarchy::clearSelection(bool notify)
{
    if (_selectedItem.valid())
        _selectedItem->flags &= ~ImGuiTreeNodeFlags_Selected;
    _selectedItem = NULL;
    if (_treeView.valid()) _treeView->selectedItemID.clear();
    if (notify && _clickAction) _clickAction(_treeView.get(), NULL);
}

void SceneHierarchy::setObjectVisible(osg::Object* obj, bool visible)
{
    if (obj == NULL) return;
    osg::Node* node = asNodeObject(obj);
    osg::Drawable* drawable = asDrawableObject(obj);
    if (node == NULL && drawable == NULL) return;
#if OSG_VERSION_LESS_OR_EQUAL(3, 3, 0)
    if (node == NULL)
    {
        OSG_WARN << "[SceneHierarchy] Showing or hiding individual drawables requires "
                 << "OpenSceneGraph 3.4.0 or later" << std::endl;
        return;
    }
#endif

    unsigned int current = getNodeMaskSafe(node, drawable);
    if (!visible)
    {
        if (_hiddenMasks.find(obj) == _hiddenMasks.end())
            _hiddenMasks[obj] = current;
        setNodeMaskSafe(node, drawable, 0);
    }
    else
    {
        std::map<osg::Object*, unsigned int>::iterator it = _hiddenMasks.find(obj);
        if (it != _hiddenMasks.end())
        {
            // Restore the saved mask only when the object is still fully hidden;
            // if the mask was changed elsewhere (e.g. by a properties panel)
            // while hidden, the external value wins
            if (current == 0) setNodeMaskSafe(node, drawable, it->second);
            _hiddenMasks.erase(it);
        }
        else if (current == 0)
            setNodeMaskSafe(node, drawable, 0xffffffff);
    }
}

bool SceneHierarchy::removeItem(TreeView::TreeData* parent, osg::Object* obj, bool asSubGraph)
{
    if (!parent) parent = _sceneTreeData.get();
    TreeView::TreeData* current = findChildItem(parent, obj);
    if (current)
    {
        if (asSubGraph)
        {
            osg::Node* node = dynamic_cast<osg::Node*>(obj);
            if (node != NULL && asDrawableObject(obj) == NULL)
            { HierarchyCreatingVisitor hv(this, parent, true); node->accept(hv); return true; }
        }
        std::vector<osg::ref_ptr<TreeView::TreeData>>::iterator childIt =
            std::find(parent->children.begin(), parent->children.end(), current);
        if (childIt != parent->children.end())
        {
            unregisterSubtree(current);
            parent->children.erase(childIt);
        }
        return true;
    }
    else
        OSG_WARN << "[SceneHierarchy] Item to remove (" << (obj ? obj->getName() : std::string("?"))
                 << ") not belong to " << parent->name << std::endl;
    return false;
}

bool SceneHierarchy::show(ImGuiManager* mgr, ImGuiContentHandler* content)
{
    bool done = _treeView->show(mgr, content);
    if (_selectedItem.valid())
    {
        if (_selectedItemPopupTriggered)
        {
            ImGui::OpenPopup((_selectedItem->id + "Popup").c_str());
            _selectedItemPopupTriggered = false;
        }

        if (ImGui::BeginPopup((_selectedItem->id + "Popup").c_str()))
        {
            showPopupMenu(_selectedItem.get(), mgr, content);
            ImGui::EndPopup();
        }
    }
    return done;
}

void SceneHierarchy::showPopupMenu(osgVerse::TreeView::TreeData* item, osgVerse::ImGuiManager* mgr,
                                   osgVerse::ImGuiContentHandler* content)
{
    for (size_t i = 0; i < _popupMenus.size(); ++i)
        _popupBar->showMenuItem(_popupMenus[i], mgr, content);
}

void SceneHierarchy::updateStateInformation(TreeView::TreeData* item, osg::Object* obj,
                                            unsigned int parentMask)
{
    bool fixedColor = false; item->color = 0xFFFFFFFF;
    if (parentMask == 0) { item->color = 0xFF666666; fixedColor = true; }
    item->name = (obj->getName().empty() ? obj->className() : obj->getName()) + item->id;

    osg::Drawable* drawable = asDrawableObject(obj);
    if (drawable)
    {
        if (!fixedColor) item->color = 0xFF00FFFF;
#if OSG_VERSION_GREATER_THAN(3, 4, 1)
        item->showVisCheck = true; item->visState = drawable->getNodeMask() != 0;
#endif

        switch (_stateFlags)
        {
        case 0: item->state = drawable->getStateSet() ? "SS" : ""; break;
        case 1: item->state = (drawable->getUpdateCallback() || drawable->getEventCallback()) ? "CB" : ""; break;
        default: item->state = std::to_string(drawable->referenceCount()); break;
        }
    }
#if OSG_VERSION_GREATER_THAN(3, 3, 0)
    else if (asNodeObject(obj))
    {
        osg::Node* node = asNodeObject(obj);
#else
    else
    {
        osg::Node* node = dynamic_cast<osg::Node*>(obj); if (!node) return;
#endif
        item->showVisCheck = true; item->visState = node->getNodeMask() != 0;
        if (node->asGeode())
            { if (!fixedColor) item->color = 0xFFAAFFAA; }
        else if (node->asGroup())
        {
            if (node->asGroup()->asTransform())
                { if (!fixedColor) item->color = 0xFFFFAAAA; }
            else
            {
                osg::PagedLOD* plod = dynamic_cast<osg::PagedLOD*>(node);
                if (plod && !fixedColor) item->color = 0xFFAAAAFF;
            }
        }

        switch (_stateFlags)
        {
        case 0: item->state = node->getStateSet() ? "SS" : ""; break;
        case 1: item->state = (node->getUpdateCallback() || node->getEventCallback()) ? "CB" : ""; break;
        default: item->state = std::to_string(node->referenceCount()); break;
        }
    }
}

osg::Object* SceneHierarchy::getObject(TreeView::TreeData* item) const
{
    return item ? SceneDataProxy::get<osg::Object*>(item->userData.get()) : NULL;
}

TreeView::TreeData* SceneHierarchy::getParentItem(TreeView::TreeData* item) const
{
    if (!item || !_treeView.valid()) return NULL;
    std::vector<TreeView::TreeData*> parents = _treeView->findParents(item);
    return parents.empty() ? NULL : parents[0];
}

TreeView::TreeData* SceneHierarchy::getSceneRootItem() const
{
    if (!_sceneTreeData.valid()) return NULL;
    osg::Object* rootObj = getObject(_sceneTreeData.get());
    TreeView::TreeData* item = rootObj ? findItem(rootObj) : NULL;
    return item ? item : _sceneTreeData.get();
}

bool SceneHierarchy::addObjectOperation(TreeView::TreeData* targetItem, osg::Object* child,
                                        bool selectNew)
{
    if (!child) return false;
    if (!targetItem) targetItem = getSceneRootItem();
    if (!targetItem) targetItem = _sceneTreeData.get();
    if (!targetItem) return false;

    osg::ref_ptr<osg::Object> childRef = child;
    osg::Object* targetObj = getObject(targetItem);
    TreeView::TreeData* parentItem = targetItem;
    while (parentItem && !targetObj)
    { parentItem = getParentItem(parentItem); targetObj = getObject(parentItem); }
    if (!targetObj) return false;

    bool isDrawable = (asDrawableObject(child) != NULL);
    if (isDrawable)
    {
        osg::Geode* geode = dynamic_cast<osg::Geode*>(targetObj);
        if (geode == NULL)
        {
            // Prefer an existing Geode in the ancestor chain
            TreeView::TreeData* cur = parentItem;
            while (cur && geode == NULL)
            {
                osg::Object* obj = getObject(cur);
                geode = dynamic_cast<osg::Geode*>(obj);
                if (geode) { parentItem = cur; targetObj = obj; break; }
                cur = getParentItem(cur);
            }
            if (geode == NULL)
            {
                // No Geode: create one under target or its nearest Group ancestor
                TreeView::TreeData* groupItem = parentItem; osg::Object* groupObj = targetObj;
                while (groupItem && dynamic_cast<osg::Group*>(groupObj) == NULL)
                { groupItem = getParentItem(groupItem); groupObj = getObject(groupItem); }
                if (!groupItem || groupObj == NULL) return false;

                osg::ref_ptr<osg::Object> geodeObj = _entries["osg"]->create("osg::Geode");
                geode = dynamic_cast<osg::Geode*>(geodeObj.get());
                if (!geode) return false;
                _entries["osg"]->setProperty(geodeObj.get(), "Name", std::string("Geode"));
                if (!_entries["osg"]->callMethod(groupObj, "addChild", geodeObj.get())) return false;
                groupItem = addItem(groupItem, geodeObj.get(), true);
                if (!groupItem) return false;
                parentItem = groupItem; targetObj = geodeObj.get();
            }
        }

        TreeView::TreeData* existing = findChildItem(parentItem, child);
        if (existing)
        { if (selectNew) selectItem(existing, true, true); return true; }
        if (!_entries["osg"]->callMethod(geode, "addDrawable", child)) return false;
        TreeView::TreeData* newItem = addItem(parentItem, child, false);
        if (newItem && selectNew) selectItem(newItem, true, true);
        return true;
    }
    else
    {
        // Regular node: attach to the nearest non-Geode Group ancestor (or target itself)
        TreeView::TreeData* cur = parentItem; osg::Object* curObj = targetObj;
        osg::Group* group = NULL;
        while (cur)
        {
            if (dynamic_cast<osg::Group*>(curObj) != NULL &&
                dynamic_cast<osg::Geode*>(curObj) == NULL)
            { group = static_cast<osg::Group*>(curObj); parentItem = cur; break; }
            cur = getParentItem(cur); curObj = getObject(cur);
        }
        if (group == NULL) return false;

        TreeView::TreeData* existing = findChildItem(parentItem, child);
        if (existing)
        { if (selectNew) selectItem(existing, true, true); return true; }
        if (!_entries["osg"]->callMethod(group, "addChild", child)) return false;
        TreeView::TreeData* newItem = addItem(parentItem, child, true);
        if (newItem && selectNew) selectItem(newItem, true, true);
        return true;
    }
}

bool SceneHierarchy::addOperation(TreeView::TreeData* item, const std::string& childType)
{
    if (!_entries["osg"].valid()) return false;
    osg::ref_ptr<osg::Object> child = _entries["osg"]->create(childType);
    if (!child.valid()) return false;

    std::string name = childType;
    std::string::size_type sep = name.find("::");
    if (sep != std::string::npos) name = name.substr(sep + 2);
    if (!name.empty()) _entries["osg"]->setProperty(child.get(), "Name", name);
    return addObjectOperation(item ? item : getSceneRootItem(), child.get(), true);
}

bool SceneHierarchy::addLightOperation(TreeView::TreeData* item)
{
    if (!_entries["osg"].valid()) return false;
    if (_entries.find("osgVerse") == _entries.end())
        _entries["osgVerse"] = new LibraryEntry("osgVerse");
    LibraryEntry* verseEntry = _entries["osgVerse"].get();

    osg::ref_ptr<osg::Object> geodeObj = _entries["osg"]->create("osg::Geode");
    osg::ref_ptr<osg::Object> lightObj = verseEntry ? verseEntry->create("LightDrawable") : NULL;
    if (!geodeObj.valid() || !lightObj.valid())
    {
        OSG_WARN << "[SceneHierarchy] Failed creating LightDrawable, check osgVerse wrappers"
                 << std::endl;
        return false;
    }

    verseEntry->setProperty(lightObj.get(), "Name", std::string("Light"));
    verseEntry->setProperty(lightObj.get(), "Directional", false);
    verseEntry->setProperty(lightObj.get(), "Position", osg::Vec3(0.0f, 0.0f, 5.0f));
    verseEntry->setProperty(lightObj.get(), "Direction", osg::Vec3(0.02f, 0.1f, -1.0f));
    verseEntry->setProperty(lightObj.get(), "Range", 20.0f);
    _entries["osg"]->setProperty(geodeObj.get(), "Name", std::string("Light"));
    if (!_entries["osg"]->callMethod(geodeObj.get(), "addDrawable", lightObj.get())) return false;
    return addObjectOperation(item ? item : getSceneRootItem(), geodeObj.get(), true);
}

bool SceneHierarchy::addNodeOperation(TreeView::TreeData* item, osg::Node* node)
{
    return addObjectOperation(item ? item : getSceneRootItem(), node, true);
}

bool SceneHierarchy::importOperation(TreeView::TreeData* item, const std::string& fileName)
{
    if (fileName.empty()) return false;
    osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(fileName);
    if (!node.valid())
    {
        OSG_WARN << "[SceneHierarchy] Failed loading node file: " << fileName << std::endl;
        return false;
    }
    return addNodeOperation(item ? item : getSceneRootItem(), node.get());
}

bool SceneHierarchy::clearOperation()
{
    TreeView::TreeData* rootItem = getSceneRootItem();
    if (!rootItem) return false;
    clearSelection(true);

    std::vector<osg::ref_ptr<TreeView::TreeData>> children = rootItem->children;
    bool finishedAny = false;
    for (size_t i = 0; i < children.size(); ++i)
        finishedAny = removeOperation(children[i].get()) || finishedAny;
    _hiddenMasks.clear();
    return finishedAny || children.empty();
}

bool SceneHierarchy::removeOperation(TreeView::TreeData* subItem)
{
    osg::ref_ptr<osg::Object> child = getObject(subItem);
    if (!child.valid() || !_treeView.valid()) return false;

    bool selected = (subItem == _selectedItem.get()), finishedAny = false;
    std::vector<TreeView::TreeData*> parents = _treeView->findParents(subItem);
    for (size_t i = 0; i < parents.size(); ++i)
    {
        osg::ref_ptr<osg::Object> parent = getObject(parents[i]);
        if (!parent.valid()) continue;  // invalid parent: skip instead of passing NULL to the serializer

        bool finished = false;
        if (dynamic_cast<osg::Geode*>(parent.get()) != NULL)
            finished = _entries["osg"]->callMethod(parent.get(), "removeDrawable", child.get());
        else
            finished = _entries["osg"]->callMethod(parent.get(), "removeChild", child.get());
        if (finished && removeItem(parents[i], child.get(), true)) finishedAny = true;
    }

    // The removed object may be destroyed right after this call (the scene graph was its last
    // owner), so the selection and any panel depending on it must be cleared immediately -
    // otherwise the properties panel would dereference a dangling object next frame.
    if (finishedAny)
    {
        _hiddenMasks.erase(child.get());
        osg::Object* selObj = _selectedItem.valid() ? getObject(_selectedItem.get()) : NULL;
        if (selected || selObj == NULL) clearSelection(true);
    }
    return finishedAny;
}

bool SceneHierarchy::serializeObject(osg::Object* obj, std::string& data, bool& isNode)
{
    if (!obj) return false;
    osgDB::ReaderWriter* rw = osgDB::Registry::instance()->getReaderWriterForExtension("osgb");
    if (!rw) rw = osgDB::Registry::instance()->getReaderWriterForExtension("osgt");
    if (!rw)
    {
        OSG_WARN << "[SceneHierarchy] No OSG serializer plugin found for clipboard" << std::endl;
        return false;
    }

    osg::ref_ptr<osgDB::Options> option = new osgDB::Options;
    option->setPluginStringData("fileType", "Binary");
    isNode = (asNodeObject(obj) != NULL && asDrawableObject(obj) == NULL);
    std::stringstream stream(std::ios::in | std::ios::out | std::ios::binary);
    osgDB::ReaderWriter::WriteResult result;
    if (isNode)
        result = rw->writeNode(*static_cast<osg::Node*>(obj), stream, option.get());
    else
        result = rw->writeObject(*obj, stream, option.get());
    if (!result.success())
    {
        OSG_WARN << "[SceneHierarchy] Failed serializing object (status "
                 << (int)result.status() << "): " << result.message() << std::endl;
        return false;
    }
    data = stream.str();
    return !data.empty();
}

osg::Object* SceneHierarchy::deserializeObject(const std::string& data, bool isNode)
{
    if (data.empty()) return NULL;
    osgDB::ReaderWriter* rw = osgDB::Registry::instance()->getReaderWriterForExtension("osgb");
    if (!rw) rw = osgDB::Registry::instance()->getReaderWriterForExtension("osgt");
    if (!rw) return NULL;

    osg::ref_ptr<osgDB::Options> option = new osgDB::Options;
    option->setPluginStringData("fileType", "Binary");
    std::stringstream stream(data, std::ios::in | std::ios::binary);
    osgDB::ReaderWriter::ReadResult result;
    if (isNode) result = rw->readNode(stream, option.get());
    else result = rw->readObject(stream, option.get());
    if (!result.success())
    {
        OSG_WARN << "[SceneHierarchy] Failed deserializing object (status "
                 << (int)result.status() << "): " << result.message() << std::endl;
        return NULL;
    }
    return result.takeObject();
}

bool SceneHierarchy::copyOperation(TreeView::TreeData* item, bool asShare)
{
    osg::ref_ptr<osg::Object> obj = getObject(item);
    if (!obj.valid()) return false;
    if (asShare)
    {
        _sharedClipboard = obj; _clipboardData.clear(); _clipboardIsNode = false;
        return true;
    }

    std::string data; bool isNode = false;
    if (!serializeObject(obj.get(), data, isNode)) return false;
    _clipboardData = data; _clipboardIsNode = isNode; _sharedClipboard = NULL;
    return true;
}

bool SceneHierarchy::cutOperation(TreeView::TreeData* item)
{
    if (!copyOperation(item, false)) return false;
    return removeOperation(item);
}

bool SceneHierarchy::pasteOperation(TreeView::TreeData* item)
{
    osg::ref_ptr<osg::Object> child;
    if (_sharedClipboard.valid()) child = _sharedClipboard;
    else if (!_clipboardData.empty())
        child = deserializeObject(_clipboardData, _clipboardIsNode);
    if (!child.valid()) return false;

    TreeView::TreeData* target = item ? item : getSceneRootItem();
    return addObjectOperation(target, child.get(), true);
}

bool SceneHierarchy::hasClipboard() const
{ return _sharedClipboard.valid() || !_clipboardData.empty(); }

bool SceneHierarchy::unshareOperation(TreeView::TreeData* item)
{
    osg::ref_ptr<osg::Object> obj = getObject(item);
    if (!obj.valid()) return false;
    osg::ref_ptr<TreeView::TreeData> keepAlive = item;

    // Only make sense for an object referenced by more than one tree item/parent
    size_t itemCount = 0;
    NodeToItemMapper::iterator mapIt = _nodeToItemMap.find(obj.get());
    if (mapIt != _nodeToItemMap.end())
    {
        for (size_t i = 0; i < mapIt->second.size(); ++i)
            if (mapIt->second[i].valid()) itemCount++;
    }
    if (itemCount <= 1) return false;

    std::string data; bool isNode = false;
    if (!serializeObject(obj.get(), data, isNode)) return false;
    osg::ref_ptr<osg::Object> clone = deserializeObject(data, isNode);
    if (!clone.valid()) return false;

    TreeView::TreeData* parentItem = getParentItem(item);
    osg::ref_ptr<osg::Object> parentObj = getObject(parentItem);
    if (!parentObj.valid()) return false;

    bool replaced = false, serializedParents = false;
    osg::Parameters inArgs, outArgs;
    osg::Geode* geode = dynamic_cast<osg::Geode*>(parentObj.get());
    osg::Group* group = dynamic_cast<osg::Group*>(parentObj.get());
    if (geode && asDrawableObject(obj) != NULL)
    {
        for (unsigned int i = 0; i < geode->getNumDrawables(); ++i)
        {
            if (geode->getDrawable(i) == obj.get())
            {
                inArgs.push_back(new osg::UIntValueObject(std::string(), i)); inArgs.push_back(clone.get());
                serializedParents = _entries["osg"]->callMethod(
                    parentObj.get(), "setDrawable", inArgs, outArgs);
                replaced = serializedParents; break;
            }
        }
    }
    if (!replaced && group)
    {
        inArgs.clear(); outArgs.clear();
        for (unsigned int i = 0; i < group->getNumChildren(); ++i)
        {
            if (group->getChild(i) == obj.get())
            {
                inArgs.push_back(new osg::UIntValueObject(std::string(), i)); inArgs.push_back(clone.get());
                serializedParents = _entries["osg"]->callMethod(
                    parentObj.get(), "setChild", inArgs, outArgs);
                replaced = serializedParents; break;
            }
        }
    }

    if (replaced && parentItem)
    {
        removeTreeSubtree(parentItem, item);
        TreeView::TreeData* newItem = addItem(parentItem, clone.get(), true);
        if (newItem) selectItem(newItem, true, true);
        return newItem != NULL;
    }
    return false;
}

bool SceneHierarchy::renameOperation(TreeView::TreeData* item, const std::string& newName)
{
    osg::ref_ptr<osg::Object> obj = getObject(item);
    if (!obj.valid() || !_entries["osg"].valid()) return false;
    if (!_entries["osg"]->setProperty(obj.get(), "Name", newName)) return false;
    updateStateInformation(item, obj.get(), 0xffffffff);
    return true;
}

bool SceneHierarchy::requestRenameOperation(TreeView::TreeData* item)
{
    osg::ref_ptr<osg::Object> obj = getObject(item);
    if (!obj.valid() || !item) return false;

    std::string id = item->id, oldName = obj->getName();
    std::string dialogName = "RenameNodeDialog" + _postfix;
    ImGuiComponentBase::registerInputDialog(
        [this, id](const std::string& value, bool confirmed)
        {
            if (!confirmed) return;
            TreeView::TreeData* target = _treeView.valid() ? _treeView->findByID(id) : NULL;
            if (target) renameOperation(target, value);
        },
        dialogName, TR("Rename Node"), oldName, true, TR("OK"), TR("Cancel"));
    return true;
}

bool SceneHierarchy::setVisibleOperation(TreeView::TreeData* item, bool visible)
{
    osg::ref_ptr<osg::Object> obj = getObject(item);
    if (!obj.valid()) return false;
    setObjectVisible(obj.get(), visible);
    updateStateInformation(item, obj.get(), visible ? 0xffffffff : 0);
    if (_visAction) _visAction(_treeView.get(), item, visible);
    return true;
}

bool SceneHierarchy::toggleVisibleOperation(TreeView::TreeData* item)
{
    osg::ref_ptr<osg::Object> obj = getObject(item);
    if (!obj.valid()) return false;
    osg::Node* node = asNodeObject(obj);
    osg::Drawable* drawable = asDrawableObject(obj);
    unsigned int mask = getNodeMaskSafe(node, drawable);
    return setVisibleOperation(item, mask == 0);
}

TreeView::TreeData* SceneHierarchy::findItemByName(const std::string& name) const
{
    std::string query = name;
    query.erase(std::remove_if(query.begin(), query.end(),
                               [](char c) { return std::isspace((unsigned char)c) != 0; }),
                query.end());
    std::transform(query.begin(), query.end(), query.begin(),
                   [](char c) { return (char)std::tolower((unsigned char)c); });
    if (query.empty()) return NULL;

    struct Finder
    {
        const SceneHierarchy* self; const std::string* query;
        TreeView::TreeData* find(TreeView::TreeData* parent) const
        {
            if (!parent) return NULL;
            for (size_t i = 0; i < parent->children.size(); ++i)
            {
                TreeView::TreeData* child = parent->children[i].get();
                osg::Object* obj = self->getItemObject(child);
                if (obj)
                {
                    std::string n = obj->getName().empty() ? obj->className() : obj->getName();
                    n.erase(std::remove_if(n.begin(), n.end(),
                                           [](char c) { return std::isspace((unsigned char)c) != 0; }),
                            n.end());
                    std::transform(n.begin(), n.end(), n.begin(),
                                   [](char c) { return (char)std::tolower((unsigned char)c); });
                    if (n.find(*query) != std::string::npos) return child;
                }
                TreeView::TreeData* found = find(child);
                if (found) return found;
            }
            return NULL;
        }
    };
    Finder finder = { this, &query };
    return finder.find(_sceneTreeData.get());
}

bool SceneHierarchy::moveOperation(TreeView::TreeData* item, bool moveUp)
{
    TreeView::TreeData* parentItem = getParentItem(item);
    if (!parentItem) return false;

    int index = -1, count = (int)parentItem->children.size();
    for (int i = 0; i < count; ++i)
        if (parentItem->children[i].get() == item) { index = i; break; }
    int newIndex = index + (moveUp ? -1 : 1);
    if (index < 0 || newIndex < 0 || newIndex >= count) return false;

    osg::ref_ptr<osg::Object> parentObj = getObject(parentItem);
    if (!parentObj.valid()) return false;

    // Gather the child objects in their current order; the strong references keep them alive while
    // they are temporarily detached from the scene graph during the rebuild below.
    std::vector<osg::ref_ptr<osg::Object>> objects;
    for (int i = 0; i < count; ++i)
    {
        osg::ref_ptr<osg::Object> obj = getObject(parentItem->children[i].get());
        if (!obj.valid()) return false;
        objects.push_back(obj);
    }
    std::swap(objects[index], objects[newIndex]);

    // Reorder through the serializer method layer only. The OSG wrappers expose no "insertChild",
    // and setChild/setDrawable *replace* the node at the given index (they do not move it), so the
    // only safe reorder is to remove every child and add them back in the requested order, which
    // also keeps every node's parent list consistent.
    bool isGeode = (dynamic_cast<osg::Geode*>(parentObj.get()) != NULL);
    const std::string adder = isGeode ? "addDrawable" : "addChild";
    const std::string remover = isGeode ? "removeDrawable" : "removeChild";
    for (int i = 0; i < count; ++i)
        _entries["osg"]->callMethod(parentObj.get(), remover, objects[i].get());

    bool ok = true;
    for (int i = 0; i < count; ++i)
        ok = _entries["osg"]->callMethod(parentObj.get(), adder, objects[i].get()) && ok;

    if (ok) std::swap(parentItem->children[index], parentItem->children[newIndex]);
    return ok;
}

bool SceneHierarchy::addGeometryOperation(TreeView::TreeData* item, const std::string& primitive)
{
    osg::ref_ptr<osg::Geometry> geometry = createPrimitiveGeometry(primitive);
    if (!geometry.valid()) return false;
    if (_entries["osg"].valid())
        _entries["osg"]->setProperty(geometry.get(), "Name", primitive);
    return addObjectOperation(item ? item : getSceneRootItem(), geometry.get(), true);
}
