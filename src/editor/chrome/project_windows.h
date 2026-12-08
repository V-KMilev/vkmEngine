#pragma once

#include <memory>

#include "asset_editors/asset_editors.h"
#include "chrome/dialog/model_import_dialog.h"
#include "chrome/dialog/open_scene_dialog.h"
#include "chrome/dialog/package_game_dialog.h"
#include "chrome/dialog/place_prefab_dialog.h"
#include "chrome/dialog/recover_scene_dialog.h"
#include "chrome/dialog/save_scene_as_dialog.h"
#include "panels/animation_panel.h"
#include "panels/asset_browser/asset_browser_panel.h"
#include "panels/hierarchy_panel.h"
#include "panels/inspector/inspector_panel.h"
#include "panels/project_settings_panel.h"
#include "panels/render_settings_panel.h"
#include "panels/terrain_editor_panel.h"
#include "project_view.h"

namespace Vkm::Engine {

/**
 * @brief The windows of the open project, which end with it (ProjectView::windows).
 *
 * A window that names something of a project belongs here.
 */
struct ProjectWindows {
    ModelImportDialog  modelImport;
    PlacePrefabDialog  placePrefab;
    PackageGameDialog  packageGame;
    SaveSceneAsDialog  saveSceneAs;
    RecoverSceneDialog recoverScene;
    OpenSceneDialog    openScene;

    HierarchyPanel       hierarchy;
    InspectorPanel       inspector;
    AssetBrowserPanel    assetBrowser;
    AnimationPanel       animation;
    TerrainEditorPanel   terrainEditor;
    RenderSettingsPanel  renderSettings;
    ProjectSettingsPanel projectSettings;
    AssetEditors         assetEditors;

    /// The windows of @p project, made at the first call.
    static ProjectWindows& of(ProjectView& project) {
        if (!project.windows) project.windows = std::make_shared<ProjectWindows>();
        return *project.windows;
    }
};

} // namespace Vkm::Engine
