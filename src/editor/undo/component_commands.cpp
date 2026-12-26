#include "undo/component_commands.h"

#include <type_traits>
#include <utility>

#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "ecs/settings/physics_settings.h"
#include "ecs/settings/weather_course.h"
#include "io/scene/scene_component_types.h"
#include "editor_state.h"

namespace Vkm::Engine {

template <typename T>
T& sceneValue(Scene& scene) {
    if constexpr (std::is_same_v<T, Environment>) {
        return scene.environment();
    } else {
        static_assert(std::is_same_v<T, PhysicsSettings>, "SceneValueEditCommand: no Scene accessor for T");
        return scene.physics();
    }
}

template Environment& sceneValue<Environment>(Scene& scene);
template PhysicsSettings& sceneValue<PhysicsSettings>(Scene& scene);

namespace {

template <typename T>
void writeSceneValue(Scene& scene, const T& value) {
    T& live = sceneValue<T>(scene);
    if constexpr (std::is_same_v<T, Environment>) {
        if (live.weather != value.weather) scene.state<WeatherForecast>().atOnce = true;
    }
    live = value;
}

} // namespace

template <typename T>
void SceneValueEditCommand<T>::redo(Scene& scene, EditorState&) {
    writeSceneValue(scene, m_after);
}

template <typename T>
void SceneValueEditCommand<T>::undo(Scene& scene, EditorState&) {
    writeSceneValue(scene, m_before);
}

template <typename T>
bool SceneValueEditCommand<T>::tryMerge(Command& incoming) {
    auto* p = dynamic_cast<SceneValueEditCommand<T>*>(&incoming);
    if (!p) return false;
    m_after = p->m_after;
    m_label = p->m_label;
    return true;
}

template class SceneValueEditCommand<Environment>;
template class SceneValueEditCommand<PhysicsSettings>;

namespace {

constexpr const char* GONE     = "its entity is gone";
constexpr const char* PRESENT  = "its entity has that component already";
constexpr const char* ABSENT   = "its entity no longer has that component";

template <typename T>
void addComponent(Scene& scene, EditorState& state, EntityId e, const T& value, const char* label) {
    if (!scene.isAlive(e)) return skipStep(state, label, GONE);
    if (scene.has<T>(e)) return skipStep(state, label, PRESENT);
    T copy = value;
    scene.add(e, std::move(copy));
}

template <typename T>
void removeComponent(Scene& scene, EditorState& state, EntityId e, const char* label) {
    if (!scene.isAlive(e)) return skipStep(state, label, GONE);
    if (!scene.has<T>(e)) return skipStep(state, label, ABSENT);
    scene.remove<T>(e);
}

template <typename T>
void writeComponent(Scene& scene, EditorState& state, EntityId e, const T& value, const char* label) {
    if (!scene.isAlive(e)) return skipStep(state, label, GONE);
    T* live = scene.tryGet<T>(e);
    if (!live) return skipStep(state, label, ABSENT);
    *live = value;
}

} // namespace

template <typename T>
void AddComponentCommand<T>::redo(Scene& scene, EditorState& state) {
    addComponent(scene, state, m_entity, m_value, m_label);
}

template <typename T>
void AddComponentCommand<T>::undo(Scene& scene, EditorState& state) {
    removeComponent<T>(scene, state, m_entity, m_label);
}

template <typename T>
void RemoveComponentCommand<T>::redo(Scene& scene, EditorState& state) {
    removeComponent<T>(scene, state, m_entity, m_label);
}

template <typename T>
void RemoveComponentCommand<T>::undo(Scene& scene, EditorState& state) {
    addComponent(scene, state, m_entity, m_snapshot, m_label);
}

template <typename T>
void ComponentEditCommand<T>::redo(Scene& scene, EditorState& state) {
    writeComponent(scene, state, m_entity, m_after, m_label);
}

template <typename T>
void ComponentEditCommand<T>::undo(Scene& scene, EditorState& state) {
    writeComponent(scene, state, m_entity, m_before, m_label);
}

template <typename T>
bool ComponentEditCommand<T>::tryMerge(Command& incoming) {
    auto* p = dynamic_cast<ComponentEditCommand<T>*>(&incoming);
    if (!p || p->m_entity != m_entity) return false;
    m_after = p->m_after;
    return true;
}

#define VKM_EDITOR_INSTANTIATE_COMMAND(Type, Key) \
    template class AddComponentCommand<Type>;     \
    template class RemoveComponentCommand<Type>;  \
    template class ComponentEditCommand<Type>;
VKM_SCENE_VALUE_COMPONENTS(VKM_EDITOR_INSTANTIATE_COMMAND)
#undef VKM_EDITOR_INSTANTIATE_COMMAND

} // namespace Vkm::Engine
