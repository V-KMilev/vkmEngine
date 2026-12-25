#include "undo/script_edit_command.h"

#include <functional>
#include <optional>
#include <utility>

#include "ecs/scene.h"

namespace Vkm::Engine {

namespace {

constexpr const char* GONE = "its entity is gone";

} // namespace

std::optional<ScriptComponent> ScriptEditCommand::capture(const Scene& scene, EntityId id) {
    const ScriptComponent* script = scene.tryGet<ScriptComponent>(id);
    return script ? std::optional<ScriptComponent>(*script) : std::nullopt;
}

void ScriptEditCommand::restore(Scene& scene, EntityId id, const std::optional<ScriptComponent>& script) {
    // SparseSet::add does nothing for a key it already holds.
    if (scene.has<ScriptComponent>(id)) scene.remove<ScriptComponent>(id);
    if (script) scene.add(id, ScriptComponent(*script));
}

void ScriptEditCommand::forEachScript(const std::function<void(ScriptComponent&)>& fn) {
    if (m_before) fn(*m_before);
    if (m_after) fn(*m_after);
}

void ScriptEditCommand::redo(Scene& scene, EditorState& state) {
    if (!scene.isAlive(m_entity)) return skipStep(state, m_label, GONE);
    restore(scene, m_entity, m_after);
}

void ScriptEditCommand::undo(Scene& scene, EditorState& state) {
    if (!scene.isAlive(m_entity)) return skipStep(state, m_label, GONE);
    restore(scene, m_entity, m_before);
}

bool ScriptEditCommand::tryMerge(Command& incoming) {
    auto* p = dynamic_cast<ScriptEditCommand*>(&incoming);
    if (!p || p->m_entity != m_entity) return false;
    m_after = std::move(p->m_after);
    m_label = p->m_label;
    return true;
}

} // namespace Vkm::Engine
