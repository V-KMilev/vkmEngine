#include "system/ui/canvas_toggle_system.h"

#include "base/profiler.h"
#include "core/clock.h"
#include "core/input_map.h"
#include "core/frame/scene_change.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/ui/ui_canvas.h"

namespace Vkm::Engine {

void CanvasToggleSystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("CanvasToggleSystem");
    if (ctx.clock.isPaused() || ctx.sceneChange.covered()) return;
    Scene& scene = ctx.scene;
    scene.forEach<UICanvas>([&](EntityId entity, const UICanvas& canvas) {
        if (canvas.toggleAction.empty() || !ctx.input.pressed(canvas.toggleAction)) return;
        if (isHidden(scene, HierarchyOperations::parentOf(scene, entity))) return;
        setHidden(scene, entity, !scene.has<Hidden>(entity));
    });
}

} // namespace Vkm::Engine
