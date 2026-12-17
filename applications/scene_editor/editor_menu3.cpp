#include <osgGA/StateSetManipulator>
#include <osgGA/TrackballManipulator>
#include <osgUtil/CullVisitor>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>

#include "defines.h"

#define MENU_CB(body) [this](osgVerse::ImGuiManager*, osgVerse::ImGuiContentHandler*, \
                             osgVerse::ImGuiComponentBase*) body

void EditorContentHandler::createEditorMenu3()
{
    osgVerse::MenuBar::MenuData utilityMenu(osgVerse::MenuBar::TR("Utility##menu06"));
    {
        osgVerse::MenuBar::MenuItemData skyboxesItem(osgVerse::MenuBar::TR("Skybox Manager##menu0601"));
        skyboxesItem.enabled = false; skyboxesItem.tooltip = TR0("Skybox manager is not available yet");
        utilityMenu.items.push_back(skyboxesItem);

        osgVerse::MenuBar::MenuItemData maskItem(osgVerse::MenuBar::TR("Node Mask Manager##menu0602"));
        maskItem.enabled = false; maskItem.tooltip = TR0("Node mask manager is not available yet");
        utilityMenu.items.push_back(maskItem);

        osgVerse::MenuBar::MenuItemData pluginsItem(osgVerse::MenuBar::TR("Plugin Manager##menu0603"));
        pluginsItem.enabled = false; pluginsItem.tooltip = TR0("Plugin manager is not available yet");
        utilityMenu.items.push_back(pluginsItem);
    }
    _mainMenu->menuDataList.push_back(utilityMenu);

    osgVerse::MenuBar::MenuData windowMenu(osgVerse::MenuBar::TR("Window##menu07"));
    {
        osgVerse::MenuBar::MenuItemData showHieItem(osgVerse::MenuBar::TR("Show Hierarchy##menu0701"));
        showHieItem.checkable = true; showHieItem.selected = true;
        showHieItem.callback = MENU_CB({
            if (_hierarchy.valid()) _hierarchy->isOpen = !_hierarchy->isOpen;
        });
        windowMenu.items.push_back(showHieItem);

        osgVerse::MenuBar::MenuItemData showPropItem(osgVerse::MenuBar::TR("Show Properties##menu0702"));
        showPropItem.checkable = true; showPropItem.selected = true;
        showPropItem.callback = MENU_CB({
            if (_properties.valid()) _properties->isOpen = !_properties->isOpen;
        });
        windowMenu.items.push_back(showPropItem);

        osgVerse::MenuBar::MenuItemData showNavItem(osgVerse::MenuBar::TR("Show Navigation##menu0708"));
        showNavItem.checkable = true; showNavItem.selected = true;
        showNavItem.callback = MENU_CB({
            if (_navigation.valid()) _navigation->isOpen = !_navigation->isOpen;
        });
        windowMenu.items.push_back(showNavItem);

        osgVerse::MenuBar::MenuItemData showLogicItem(osgVerse::MenuBar::TR("Show Scene Logic##menu0703"));
        showLogicItem.enabled = false; showLogicItem.tooltip = TR0("Scene logic panels are not available yet");
        windowMenu.items.push_back(showLogicItem);

        osgVerse::MenuBar::MenuItemData showPanelsItem(osgVerse::MenuBar::TR("Logic Panels##menu0704"));
        {
            osgVerse::MenuBar::MenuItemData showResItem(osgVerse::MenuBar::TR("Show Resources##menu070401"));
            showResItem.enabled = false; showResItem.tooltip = TR0("Scene logic panels are not available yet");
            showPanelsItem.subItems.push_back(showResItem);

            osgVerse::MenuBar::MenuItemData showTlItem(osgVerse::MenuBar::TR("Show Timeline##menu070402"));
            showTlItem.enabled = false; showTlItem.tooltip = TR0("Scene logic panels are not available yet");
            showPanelsItem.subItems.push_back(showTlItem);

            osgVerse::MenuBar::MenuItemData showSpiItem(osgVerse::MenuBar::TR("Show Spider##menu070403"));
            showSpiItem.enabled = false; showSpiItem.tooltip = TR0("Scene logic panels are not available yet");
            showPanelsItem.subItems.push_back(showSpiItem);

            osgVerse::MenuBar::MenuItemData showConItem(osgVerse::MenuBar::TR("Show Console##menu070404"));
            showConItem.enabled = false; showConItem.tooltip = TR0("Scene logic panels are not available yet");
            showPanelsItem.subItems.push_back(showConItem);
        }
        windowMenu.items.push_back(showPanelsItem);

        windowMenu.items.push_back(osgVerse::MenuBar::MenuItemData::separator);

        osgVerse::MenuBar::MenuItemData defWinItem(osgVerse::MenuBar::TR("Default Layout##menu0705"));
        defWinItem.callback = MENU_CB({ setLayoutPreset(0); });
        windowMenu.items.push_back(defWinItem);

        osgVerse::MenuBar::MenuItemData tallWinItem(osgVerse::MenuBar::TR("Tall Layout##menu0706"));
        tallWinItem.callback = MENU_CB({ setLayoutPreset(1); });
        windowMenu.items.push_back(tallWinItem);

        osgVerse::MenuBar::MenuItemData noWinItem(osgVerse::MenuBar::TR("Clean Layout##menu0707"));
        noWinItem.callback = MENU_CB({ setLayoutPreset(2); });
        windowMenu.items.push_back(noWinItem);

        windowMenu.items.push_back(osgVerse::MenuBar::MenuItemData::separator);

        osgVerse::MenuBar::MenuItemData fullScrItem(osgVerse::MenuBar::TR("Full Screen##menu0709"));
        fullScrItem.checkable = true; fullScrItem.selected = false;
        fullScrItem.callback = MENU_CB({ toggleFullScreen(); });
        windowMenu.items.push_back(fullScrItem);
    }
    _mainMenu->menuDataList.push_back(windowMenu);

    osgVerse::MenuBar::MenuData helpMenu(osgVerse::MenuBar::TR("Help##menu08"));
    {
        osgVerse::MenuBar::MenuItemData aboutItem(osgVerse::MenuBar::TR("About...##menu0801"));
        aboutItem.callback = MENU_CB({
            notifyInfo(TR0("About Scene Editor"),
                       "osgVerse Scene Editor\nA forward-looking editor for osgVerse scenes and components.");
        });
        helpMenu.items.push_back(aboutItem);
    }
    _mainMenu->menuDataList.push_back(helpMenu);
}
