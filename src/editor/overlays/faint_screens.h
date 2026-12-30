#pragma once

#include <vector>

#include "actions/edit_actions.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/entity.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "editor_state.h"

namespace Vkm::Engine {

/**
 * @brief The screens of the game that nobody works on, for HostChrome::faintScreens.
 *
 * @param scene Holds the canvases.
 * @param state Its selection is what is worked on.
 * @return Each canvas that is not selected, holds nothing that is, and lies under nothing that is.
 */
inline std::vector<EntityId> faintScreens(const Scene& scene, const EditorState& state) {
    const auto selected = [&](EntityId id) { return state.document.selection.contains(id); };
    std::vector<EntityId> faint;
    scene.forEach<UICanvas>([&](EntityId canvas, const UICanvas&) {
        const bool workedOn = EditorActions::hasSelectedAncestor(scene, state, canvas)
            || HierarchyOperations::findInSelfOrDescendantsIf(scene, canvas, selected);
        if (!workedOn) faint.push_back(canvas);
    });
    return faint;
}

} // namespace Vkm::Engine
