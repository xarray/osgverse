#include <osgGA/StateSetManipulator>
#include <osgGA/TrackballManipulator>
#include <osgUtil/CullVisitor>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>

#include "defines.h"

#define MENU_CB(body) [this](osgVerse::ImGuiManager*, osgVerse::ImGuiContentHandler*, \
                             osgVerse::ImGuiComponentBase*) body

void EditorContentHandler::createEditorMenu1()
{
    osgVerse::MenuBar::MenuData projMenu(osgVerse::MenuBar::TR("File##menu01"));
    {
        osgVerse::MenuBar::MenuItemData newItem(osgVerse::MenuBar::TR("New Scene##menu0101"));
        newItem.callback = MENU_CB({ newScene(); });
        projMenu.items.push_back(newItem);

        osgVerse::MenuBar::MenuItemData openItem(osgVerse::MenuBar::TR("Open Scene##menu0102"));
        openItem.callback = MENU_CB({
            std::string file = osgVerse::FileDialog::selectFile(
                TR0("Open Scene"), defaultDialogDirectory(),
                "*.osgb;*.osgt;*.osg;*.ive;*.osgx;*.gltf;*.glb;*.fbx;*.obj|3D scene files");
            if (!file.empty()) openScene(file);
        });
        projMenu.items.push_back(openItem);

        osgVerse::MenuBar::MenuItemData openRecentItem(osgVerse::MenuBar::TR("Open Recently##menu0103"));
        {
            osgVerse::MenuBar::MenuItemData clearRecentItem(osgVerse::MenuBar::TR("Clear All##menu010301"));
            clearRecentItem.callback = MENU_CB({ _recentFiles.clear(); updateRecentMenu(); });
            openRecentItem.subItems.push_back(clearRecentItem);
        }
        projMenu.items.push_back(openRecentItem);

        osgVerse::MenuBar::MenuItemData saveItem(osgVerse::MenuBar::TR("Save Scene##menu0104"));
        saveItem.callback = MENU_CB({
            if (_currentSceneFile.empty()) saveSceneAs(); else saveScene(_currentSceneFile);
        });
        projMenu.items.push_back(saveItem);

        osgVerse::MenuBar::MenuItemData saveAsItem(osgVerse::MenuBar::TR("Save Scene As##menu0105"));
        saveAsItem.callback = MENU_CB({ saveSceneAs(); });
        projMenu.items.push_back(saveAsItem);

        projMenu.items.push_back(osgVerse::MenuBar::MenuItemData::separator);

        osgVerse::MenuBar::MenuItemData workspaceItem(osgVerse::MenuBar::TR("Open Workspace##menu0106"));
        workspaceItem.callback = MENU_CB({
            std::string dir = osgVerse::FileDialog::selectFolder(
                TR0("Open Workspace"), defaultDialogDirectory());
            if (!dir.empty())
            {
                _workspaceDir = dir;
                OSG_NOTICE << "[SceneEditor] Workspace directory: " << dir << std::endl;
            }
        });
        projMenu.items.push_back(workspaceItem);

        osgVerse::MenuBar::MenuItemData settingItem(osgVerse::MenuBar::TR("Build Settings##menu0107"));
        settingItem.enabled = false; settingItem.tooltip = TR0("Build workflow is not available yet");
        projMenu.items.push_back(settingItem);

        osgVerse::MenuBar::MenuItemData buildItem(osgVerse::MenuBar::TR("Build App##menu0108"));
        buildItem.enabled = false; buildItem.tooltip = TR0("Build workflow is not available yet");
        projMenu.items.push_back(buildItem);

        projMenu.items.push_back(osgVerse::MenuBar::MenuItemData::separator);

        osgVerse::MenuBar::MenuItemData quitItem(osgVerse::MenuBar::TR("Exit##menu0109"));
        quitItem.callback = [](osgVerse::ImGuiManager*, osgVerse::ImGuiContentHandler*,
                               osgVerse::ImGuiComponentBase*)
        {
            osgVerse::ImGuiComponentBase::registerConfirmDialog(
                [](bool result) { if (result && g_data.view.valid()) g_data.view->getEventQueue()->quitApplication(); },
                "ConfirmQuitDialog##ed00", osgVerse::ImGuiComponentBase::TR("Quit the application now?"),
                true, osgVerse::ImGuiComponentBase::TR("Yes"), osgVerse::ImGuiComponentBase::TR("No"));
        };
        projMenu.items.push_back(quitItem);
    }
    _mainMenu->menuDataList.push_back(projMenu);

    osgVerse::MenuBar::MenuData editMenu(osgVerse::MenuBar::TR("Edit##menu02"));
    {
        osgVerse::MenuBar::MenuItemData undoItem(osgVerse::MenuBar::TR("Undo##menu0201"));
        undoItem.enabled = false; undoItem.tooltip = TR0("Undo/Redo is not available yet");
        editMenu.items.push_back(undoItem);

        osgVerse::MenuBar::MenuItemData redoItem(osgVerse::MenuBar::TR("Redo##menu0202"));
        redoItem.enabled = false; redoItem.tooltip = TR0("Undo/Redo is not available yet");
        editMenu.items.push_back(redoItem);

        osgVerse::MenuBar::MenuItemData undoListItem(osgVerse::MenuBar::TR("Undo List##menu0203"));
        undoListItem.enabled = false; undoListItem.tooltip = TR0("Undo/Redo is not available yet");
        editMenu.items.push_back(undoListItem);

        editMenu.items.push_back(osgVerse::MenuBar::MenuItemData::separator);

        osgVerse::MenuBar::MenuItemData multiSelItem(osgVerse::MenuBar::TR("Multi-Select Mode##menu0204"));
        multiSelItem.enabled = false; multiSelItem.tooltip = TR0("Multi-selection is not available yet");
        editMenu.items.push_back(multiSelItem);

        osgVerse::MenuBar::MenuItemData selAllItem(osgVerse::MenuBar::TR("Select All##menu0205"));
        selAllItem.enabled = false; selAllItem.tooltip = TR0("Multi-selection is not available yet");
        editMenu.items.push_back(selAllItem);

        osgVerse::MenuBar::MenuItemData deselAllItem(osgVerse::MenuBar::TR("Deselect All##menu0206"));
        deselAllItem.callback = MENU_CB({
            if (_hierarchyData.valid()) _hierarchyData->clearSelection(true);
        });
        editMenu.items.push_back(deselAllItem);

        osgVerse::MenuBar::MenuItemData invSelItem(osgVerse::MenuBar::TR("Select Inverted##menu0207"));
        invSelItem.enabled = false; invSelItem.tooltip = TR0("Multi-selection is not available yet");
        editMenu.items.push_back(invSelItem);

        editMenu.items.push_back(osgVerse::MenuBar::MenuItemData::separator);

        osgVerse::MenuBar::MenuItemData cutItem(osgVerse::MenuBar::TR("Cut##menu0208"));
        cutItem.callback = MENU_CB({ cutSelected(); });
        editMenu.items.push_back(cutItem);

        osgVerse::MenuBar::MenuItemData copyItem(osgVerse::MenuBar::TR("Copy##menu0209"));
        copyItem.callback = MENU_CB({ copySelected(false); });
        editMenu.items.push_back(copyItem);

        osgVerse::MenuBar::MenuItemData shareItem(osgVerse::MenuBar::TR("Copy As Share##menu0210"));
        shareItem.callback = MENU_CB({ copySelected(true); });
        editMenu.items.push_back(shareItem);

        osgVerse::MenuBar::MenuItemData pasteItem(osgVerse::MenuBar::TR("Paste##menu0211"));
        pasteItem.callback = MENU_CB({ pasteClipboard(); });
        editMenu.items.push_back(pasteItem);

        osgVerse::MenuBar::MenuItemData unshareItem(osgVerse::MenuBar::TR("Unshare##menu0212"));
        unshareItem.callback = MENU_CB({ unshareSelected(); });
        editMenu.items.push_back(unshareItem);

        editMenu.items.push_back(osgVerse::MenuBar::MenuItemData::separator);

        osgVerse::MenuBar::MenuItemData playItem(osgVerse::MenuBar::TR("Play##menu0213"));
        playItem.enabled = false; playItem.tooltip = TR0("Timeline playback is not available yet");
        editMenu.items.push_back(playItem);

        osgVerse::MenuBar::MenuItemData pauseItem(osgVerse::MenuBar::TR("Pause##menu0214"));
        pauseItem.enabled = false; pauseItem.tooltip = TR0("Timeline playback is not available yet");
        editMenu.items.push_back(pauseItem);

        osgVerse::MenuBar::MenuItemData stopItem(osgVerse::MenuBar::TR("Stop##menu0215"));
        stopItem.enabled = false; stopItem.tooltip = TR0("Timeline playback is not available yet");
        editMenu.items.push_back(stopItem);

        editMenu.items.push_back(osgVerse::MenuBar::MenuItemData::separator);

        osgVerse::MenuBar::MenuItemData findItem(osgVerse::MenuBar::TR("Find##menu0216"));
        findItem.callback = MENU_CB({ findNode(); });
        editMenu.items.push_back(findItem);

        editMenu.items.push_back(osgVerse::MenuBar::MenuItemData::separator);

        osgVerse::MenuBar::MenuItemData perfItem(osgVerse::MenuBar::TR("Preferences##menu0217"));
        perfItem.enabled = false; perfItem.tooltip = TR0("Preferences are not available yet");
        editMenu.items.push_back(perfItem);
    }
    _mainMenu->menuDataList.push_back(editMenu);
}
