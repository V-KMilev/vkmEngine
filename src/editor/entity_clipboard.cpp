#include "entity_clipboard.h"

#include <memory>
#include <utility>

#include "ecs/scene.h"
#include "editor_state.h"

namespace Vkm::Engine {

void carryClipboard(EditorState& state, uint64_t from, const Scene& scene) {
    const std::shared_ptr<const EntityClipboard> held = state.shell.entityClipboard;
    if (!held || held->world != from) return;
    auto carried = std::make_shared<EntityClipboard>(*held);
    carried->world = scene.epoch();
    for (auto& [place, parent] : carried->roots) {
        if (!scene.isAlive(parent)) parent = {};
    }
    for (EntityId& outside : carried->outside) {
        if (!scene.isAlive(outside)) outside = {};
    }
    state.shell.entityClipboard = std::move(carried);
}

} // namespace Vkm::Engine
