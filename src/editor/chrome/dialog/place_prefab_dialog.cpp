#include "chrome/dialog/place_prefab_dialog.h"

#include <string>

#include <glm/glm.hpp>

#include "actions/prefab_actions.h"
#include "core/frame_context.h"
#include "editor_state.h"
#include "io/project/roots.h"
#include "io/scene/scene_file.h"
#include "preview/asset_pictures.h"
#include "ui/editor_context.h"
#include "ui/style/editor_icons.h"
#include "view/view_placement.h"

namespace Vkm::Engine {

void PlacePrefabDialog::draw(EditorContext& ec) {
    EditorState& state = ec.state;
    if (state.shell.requests.consume(Request::PlacePrefab)) {
        if (!EditorActions::listPrefabs().empty()) {
            FilePicker::Options options;
            options.title      = "Place Prefab";
            options.root       = Roots::prefabs();
            options.recursive  = true;
            options.extensions = {SCENE_EXTENSION};
            options.glyph      = EditorIcon::Prefab;
            options.confirm    = "Place";
            m_picker.open(options);
            // A prefab may have been saved since the last opening.
            m_figures.clear();
        } else {
            state.shell.toasts.push(
                ToastKind::Info,
                "No prefabs yet - right-click an entity and Save as Prefab"
            );
        }
    }

    std::string picked;
    const auto  pictureOf = [&](const std::string& path) { return picture(ec, path); };
    if (m_picker.draw(picked, pictureOf)) {
        const Scene& scene = ec.world();
        ResourceManager& resources = ec.frame.resources;
        const glm::vec3 at = ViewPlacement::placeInView(scene, resources, state.shell.viewAim, 0.0f);
        EditorActions::placePrefab(ec, picked, at);
    }
}

GpuTextureId PlacePrefabDialog::picture(EditorContext& ec, const std::string& path) {
    ResourceManager& resources = ec.frame.resources;
    auto figure = m_figures.find(path);
    // Loading a world drops the assets that world does not use.
    if (figure == m_figures.end() || !figureStands(resources, figure->second)) {
        figure = m_figures.insert_or_assign(path, prefabFigure(resources, path)).first;
    }
    return prefabPicture(ec.previews, resources, path, figure->second);
}

} // namespace Vkm::Engine
