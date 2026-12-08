#include "system/ui/canvas_toggle_system.h"

#include <string>

#include "base/profiler.h"
#include "core/clock.h"
#include "core/input_map.h"
#include "core/frame/arrival/scene_change.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/ui/ui_canvas.h"

namespace Vkm::Engine {

namespace {

bool pressed(const InputMap& input, const std::string& action) {
    return !action.empty() && input.pressed(action);
}

} // namespace

void CanvasToggleSystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("CanvasToggleSystem");
    if (ctx.clock.isPaused() || ctx.sceneChange.covered()) return;
    Scene& scene = ctx.scene;

    if (const EntityId top = topMenu(scene)) {
        const UICanvas& menu = scene.get<UICanvas>(top);
        const bool closes    = pressed(ctx.input, menu.toggleAction) || pressed(ctx.input, menu.backAction);
        if (closes) closeMenu(scene, top);
        return;
    }
    // Back in the game, no hidden menu goes back to another any more.
    scene.forEach<UICanvas>([&](EntityId entity, UICanvas& canvas) {
        if (isHidden(scene, entity)) canvas.openedOver = {};
        if (!pressed(ctx.input, canvas.toggleAction)) return;
        if (isHidden(scene, HierarchyOperations::parentOf(scene, entity))) return;
        setHidden(scene, entity, !scene.has<Hidden>(entity));
    });
}

} // namespace Vkm::Engine
