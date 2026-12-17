#include <osg/Version>
#include <osg/Shape>
#include <osgGA/StateSetManipulator>
#include <osgGA/TrackballManipulator>
#include <osgUtil/CullVisitor>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>

#include <modeling/Utilities.h>
#include "defines.h"

#define MENU_CB(body) [this](osgVerse::ImGuiManager*, osgVerse::ImGuiContentHandler*, \
                             osgVerse::ImGuiComponentBase*) body

void EditorContentHandler::createEditorMenu2()
{
    osgVerse::MenuBar::MenuData assetMenu(osgVerse::MenuBar::TR("Assets##menu03"));
    {
        osgVerse::MenuBar::MenuItemData transNodeItem(osgVerse::MenuBar::TR("New Transform##menu0301"));
        transNodeItem.callback = MENU_CB({ addNodeOfType("osg::MatrixTransform"); });
        assetMenu.items.push_back(transNodeItem);

        osgVerse::MenuBar::MenuItemData new3dItem(osgVerse::MenuBar::TR("New Drawable##menu0302"));
        {
            osgVerse::MenuBar::MenuItemData boxItem(osgVerse::MenuBar::TR("Box##menu030201"));
            boxItem.callback = MENU_CB({ addGeometryOfType("Box"); });
            new3dItem.subItems.push_back(boxItem);

            osgVerse::MenuBar::MenuItemData sphereItem(osgVerse::MenuBar::TR("Sphere##menu030202"));
            sphereItem.callback = MENU_CB({ addGeometryOfType("Sphere"); });
            new3dItem.subItems.push_back(sphereItem);

            osgVerse::MenuBar::MenuItemData cylinderItem(osgVerse::MenuBar::TR("Cylinder##menu030203"));
            cylinderItem.callback = MENU_CB({ addGeometryOfType("Cylinder"); });
            new3dItem.subItems.push_back(cylinderItem);

            osgVerse::MenuBar::MenuItemData coneItem(osgVerse::MenuBar::TR("Cone##menu030204"));
            coneItem.callback = MENU_CB({ addGeometryOfType("Cone"); });
            new3dItem.subItems.push_back(coneItem);

            osgVerse::MenuBar::MenuItemData capsuleItem(osgVerse::MenuBar::TR("Capsule##menu030205"));
            capsuleItem.callback = MENU_CB({ addGeometryOfType("Capsule"); });
            new3dItem.subItems.push_back(capsuleItem);

            osgVerse::MenuBar::MenuItemData quadItem(osgVerse::MenuBar::TR("Quad##menu030206"));
            quadItem.callback = MENU_CB({ addGeometryOfType("Quad"); });
            new3dItem.subItems.push_back(quadItem);
        }
        assetMenu.items.push_back(new3dItem);

        osgVerse::MenuBar::MenuItemData newFxItem(osgVerse::MenuBar::TR("New Object##menu0303"));
        {
            osgVerse::MenuBar::MenuItemData camItem(osgVerse::MenuBar::TR("Camera##menu030301"));
            camItem.callback = MENU_CB({ addNodeOfType("osg::Camera"); });
            newFxItem.subItems.push_back(camItem);

            osgVerse::MenuBar::MenuItemData lightItem(osgVerse::MenuBar::TR("Light##menu030302"));
            lightItem.callback = MENU_CB({ addLight(); });
            newFxItem.subItems.push_back(lightItem);
        }
        assetMenu.items.push_back(newFxItem);

        osgVerse::MenuBar::MenuItemData importItem(osgVerse::MenuBar::TR("Import Scene##menu0304"));
        importItem.callback = MENU_CB({ importScene(); });
        assetMenu.items.push_back(importItem);

        assetMenu.items.push_back(osgVerse::MenuBar::MenuItemData::separator);

        osgVerse::MenuBar::MenuItemData enNodeItem(osgVerse::MenuBar::TR("Enable Node##menu0305"));
        enNodeItem.callback = MENU_CB({ setSelectedVisible(true); });
        assetMenu.items.push_back(enNodeItem);

        osgVerse::MenuBar::MenuItemData renNodeItem(osgVerse::MenuBar::TR("Rename Node##menu0306"));
        renNodeItem.callback = MENU_CB({ renameSelectedNode(); });
        assetMenu.items.push_back(renNodeItem);

        osgVerse::MenuBar::MenuItemData delNodeItem(osgVerse::MenuBar::TR("Delete Node##menu0307"));
        delNodeItem.callback = MENU_CB({ removeSelectedNode(); });
        assetMenu.items.push_back(delNodeItem);

        assetMenu.items.push_back(osgVerse::MenuBar::MenuItemData::separator);

        osgVerse::MenuBar::MenuItemData addResItem(osgVerse::MenuBar::TR("Add Resource##menu0308"));
        {
            osgVerse::MenuBar::MenuItemData resModelItem(osgVerse::MenuBar::TR("3D Models##menu030801"));
            resModelItem.callback = MENU_CB({ importScene(); });
            addResItem.subItems.push_back(resModelItem);

            osgVerse::MenuBar::MenuItemData resTexItem(osgVerse::MenuBar::TR("Textures##menu030802"));
            resTexItem.enabled = false; resTexItem.tooltip = TR0("Resource manager is not available yet");
            addResItem.subItems.push_back(resTexItem);

            osgVerse::MenuBar::MenuItemData resMediaItem(osgVerse::MenuBar::TR("Multimedia##menu030803"));
            resMediaItem.enabled = false; resMediaItem.tooltip = TR0("Resource manager is not available yet");
            addResItem.subItems.push_back(resMediaItem);

            osgVerse::MenuBar::MenuItemData resUiItem(osgVerse::MenuBar::TR("UI Page##menu030804"));
            resUiItem.enabled = false; resUiItem.tooltip = TR0("Resource manager is not available yet");
            addResItem.subItems.push_back(resUiItem);
        }
        assetMenu.items.push_back(addResItem);

        osgVerse::MenuBar::MenuItemData delResItem(osgVerse::MenuBar::TR("Delete Resource##menu0309"));
        delResItem.enabled = false; delResItem.tooltip = TR0("Resource manager is not available yet");
        assetMenu.items.push_back(delResItem);

        osgVerse::MenuBar::MenuItemData renResItem(osgVerse::MenuBar::TR("Rename Resource##menu03010"));
        renResItem.enabled = false; renResItem.tooltip = TR0("Resource manager is not available yet");
        assetMenu.items.push_back(renResItem);

        osgVerse::MenuBar::MenuItemData updateResItem(osgVerse::MenuBar::TR("Update Resource##menu0311"));
        updateResItem.enabled = false; updateResItem.tooltip = TR0("Resource manager is not available yet");
        assetMenu.items.push_back(updateResItem);

        osgVerse::MenuBar::MenuItemData findResItem(osgVerse::MenuBar::TR("Find Resource##menu0312"));
        findResItem.enabled = false; findResItem.tooltip = TR0("Resource manager is not available yet");
        assetMenu.items.push_back(findResItem);

        assetMenu.items.push_back(osgVerse::MenuBar::MenuItemData::separator);

        osgVerse::MenuBar::MenuItemData exportItem(osgVerse::MenuBar::TR("Export Scene##menu03010"));
        exportItem.callback = MENU_CB({ saveSceneAs(); });
        assetMenu.items.push_back(exportItem);
    }
    _mainMenu->menuDataList.push_back(assetMenu);

    osgVerse::MenuBar::MenuData compMenu(osgVerse::MenuBar::TR("Components##menu04"));
    {
        osgVerse::MenuBar::MenuItemData addTexItem(osgVerse::MenuBar::TR("Add Texture##menu0401"));
        addTexItem.enabled = false; addTexItem.tooltip = TR0("Component editing is not available yet");
        compMenu.items.push_back(addTexItem);

        osgVerse::MenuBar::MenuItemData addShaderItem(osgVerse::MenuBar::TR("Add Shader##menu0402"));
        addShaderItem.enabled = false; addShaderItem.tooltip = TR0("Component editing is not available yet");
        compMenu.items.push_back(addShaderItem);

        osgVerse::MenuBar::MenuItemData addStateSetItem(osgVerse::MenuBar::TR("Add StateSet##menu0403"));
        addStateSetItem.enabled = false; addStateSetItem.tooltip = TR0("Component editing is not available yet");
        compMenu.items.push_back(addStateSetItem);

        osgVerse::MenuBar::MenuItemData addSpiderItem(osgVerse::MenuBar::TR("Add Spider##menu0403"));
        addSpiderItem.enabled = false; addSpiderItem.tooltip = TR0("Component editing is not available yet");
        compMenu.items.push_back(addSpiderItem);

        osgVerse::MenuBar::MenuItemData addTimelineItem(osgVerse::MenuBar::TR("Add Timeline##menu0403"));
        addTimelineItem.enabled = false; addTimelineItem.tooltip = TR0("Component editing is not available yet");
        compMenu.items.push_back(addTimelineItem);

        osgVerse::MenuBar::MenuItemData addCustomItem(osgVerse::MenuBar::TR("Add Custom##menu0404"));
        {
            osgVerse::MenuBar::MenuItemData addTimelineItem(osgVerse::MenuBar::TR("Lua Coder##menu040401"));
            addTimelineItem.enabled = false; addTimelineItem.tooltip = TR0("Component editing is not available yet");
            addCustomItem.subItems.push_back(addTimelineItem);
        }
        compMenu.items.push_back(addCustomItem);

        compMenu.items.push_back(osgVerse::MenuBar::MenuItemData::separator);

        osgVerse::MenuBar::MenuItemData enableItem(osgVerse::MenuBar::TR("Enable Component##menu0405"));
        enableItem.enabled = false; enableItem.tooltip = TR0("Component editing is not available yet");
        compMenu.items.push_back(enableItem);

        osgVerse::MenuBar::MenuItemData copyItem(osgVerse::MenuBar::TR("Copy Component##menu0406"));
        copyItem.enabled = false; copyItem.tooltip = TR0("Component editing is not available yet");
        compMenu.items.push_back(copyItem);

        osgVerse::MenuBar::MenuItemData pasteItem(osgVerse::MenuBar::TR("Paste Component##menu0407"));
        pasteItem.enabled = false; pasteItem.tooltip = TR0("Component editing is not available yet");
        compMenu.items.push_back(pasteItem);

        osgVerse::MenuBar::MenuItemData deleteItem(osgVerse::MenuBar::TR("Delete Component##menu0408"));
        deleteItem.enabled = false; deleteItem.tooltip = TR0("Component editing is not available yet");
        compMenu.items.push_back(deleteItem);

        compMenu.items.push_back(osgVerse::MenuBar::MenuItemData::separator);

        osgVerse::MenuBar::MenuItemData editCodeItem(osgVerse::MenuBar::TR("Edit Code##menu0409"));
        editCodeItem.enabled = false; editCodeItem.tooltip = TR0("Component editing is not available yet");
        compMenu.items.push_back(editCodeItem);
    }
    _mainMenu->menuDataList.push_back(compMenu);

    osgVerse::MenuBar::MenuData viewMenu(osgVerse::MenuBar::TR("View##menu05"));
    {
        osgVerse::MenuBar::MenuItemData viewportItem(osgVerse::MenuBar::TR("Change View##menu0501"));
        {
            osgVerse::MenuBar::MenuItemData view1Item(osgVerse::MenuBar::TR("Perspective##menu050101"));
            view1Item.callback = MENU_CB({ changeView(0); });
            viewportItem.subItems.push_back(view1Item);

            osgVerse::MenuBar::MenuItemData viewTopItem(osgVerse::MenuBar::TR("Top View##menu050102"));
            viewTopItem.callback = MENU_CB({ changeView(1); });
            viewportItem.subItems.push_back(viewTopItem);

            osgVerse::MenuBar::MenuItemData viewFrontItem(osgVerse::MenuBar::TR("Front View##menu050103"));
            viewFrontItem.callback = MENU_CB({ changeView(2); });
            viewportItem.subItems.push_back(viewFrontItem);

            osgVerse::MenuBar::MenuItemData viewLeftItem(osgVerse::MenuBar::TR("Left View##menu050104"));
            viewLeftItem.callback = MENU_CB({ changeView(3); });
            viewportItem.subItems.push_back(viewLeftItem);

            osgVerse::MenuBar::MenuItemData view4Item(osgVerse::MenuBar::TR("Four View##menu050105"));
            view4Item.enabled = false; view4Item.tooltip = TR0("Multi-view editing is not available yet");
            viewportItem.subItems.push_back(view4Item);
        }
        viewMenu.items.push_back(viewportItem);

        osgVerse::MenuBar::MenuItemData maniItem(osgVerse::MenuBar::TR("Change Manipulator##menu0502"));
        {
            osgVerse::MenuBar::MenuItemData arcballItem(osgVerse::MenuBar::TR("Arcball##menu050201"));
            arcballItem.enabled = false; arcballItem.tooltip = TR0("Manipulator switching is not available yet");
            maniItem.subItems.push_back(arcballItem);

            osgVerse::MenuBar::MenuItemData firstPerItem(osgVerse::MenuBar::TR("First Person##menu050202"));
            firstPerItem.enabled = false; firstPerItem.tooltip = TR0("Manipulator switching is not available yet");
            maniItem.subItems.push_back(firstPerItem);
        }
        viewMenu.items.push_back(maniItem);

        viewMenu.items.push_back(osgVerse::MenuBar::MenuItemData::separator);

        osgVerse::MenuBar::MenuItemData setHomeItem(osgVerse::MenuBar::TR("Home Positions##menu0503"));
        {
            osgVerse::MenuBar::MenuItemData clearHomeItem(osgVerse::MenuBar::TR("Clear All##menu050301"));
            clearHomeItem.callback = MENU_CB({ _hasHome = false; });
            setHomeItem.subItems.push_back(clearHomeItem);
        }
        viewMenu.items.push_back(setHomeItem);

        osgVerse::MenuBar::MenuItemData recHomeItem(osgVerse::MenuBar::TR("Record Home##menu0504"));
        recHomeItem.callback = MENU_CB({
            if (!g_data.view.valid()) return;
            osgGA::OrbitManipulator* manip = dynamic_cast<osgGA::OrbitManipulator*>(
                g_data.view->getCameraManipulator());
            if (!manip) return;
            manip->getTransformation(_homeEye, _homeCenter, _homeUp);
            _hasHome = true;
        });
        viewMenu.items.push_back(recHomeItem);

        osgVerse::MenuBar::MenuItemData goHomeItem(osgVerse::MenuBar::TR("Go Home##menu0505"));
        goHomeItem.callback = MENU_CB({
            if (!g_data.view.valid()) return;
            osgGA::OrbitManipulator* manip = dynamic_cast<osgGA::OrbitManipulator*>(
                g_data.view->getCameraManipulator());
            if (!manip) return;
            if (_hasHome) manip->setTransformation(_homeEye, _homeCenter, _homeUp);
            else manip->home(0.0);
        });
        viewMenu.items.push_back(goHomeItem);

        viewMenu.items.push_back(osgVerse::MenuBar::MenuItemData::separator);

        osgVerse::MenuBar::MenuItemData showWireItem(osgVerse::MenuBar::TR("Show Wireframe##menu0506"));
        showWireItem.checkable = true;
        showWireItem.callback = MENU_CB({ toggleWireframe(!_wireframe); });
        viewMenu.items.push_back(showWireItem);

        osgVerse::MenuBar::MenuItemData showFpsItem(osgVerse::MenuBar::TR("Show FPS##menu0507"));
        showFpsItem.callback = MENU_CB({
            if (!g_data.view.valid()) return;
            osgGA::EventQueue* queue = g_data.view->getEventQueue();
            if (queue) { queue->keyPress('s'); queue->keyRelease('s'); }
        });
        viewMenu.items.push_back(showFpsItem);
    }
    _mainMenu->menuDataList.push_back(viewMenu);
}
