#pragma once

#include <functional>
#include <optional>
#include <string>
#include <utility>

#include "ecs/entity.h"
#include "ecs/component/script/script_component.h"
#include "ecs/settings/environment.h"
#include "ecs/settings/physics_settings.h"
#include "io/scene/scene_components.h"

#include "undo/command.h"

namespace Vkm::Engine {

class Scene;
struct EditorState;
class ResourceManager;

/// The scene's Environment or PhysicsSettings.
template <typename T>
T& sceneValue(Scene& scene);

/**
 * @brief An edit of the scene's Environment or PhysicsSettings. Edits of the same value in one gesture merge.
 *
 * @tparam T Environment or PhysicsSettings.
 */
template <typename T>
class SceneValueEditCommand : public Command {
    public:
        SceneValueEditCommand(const T& before, const T& after, const char* label)
            : m_before(before)
            , m_after(after)
            , m_label(label)
        {}
        ~SceneValueEditCommand() override = default;

        SceneValueEditCommand(const SceneValueEditCommand& other) = delete;
        SceneValueEditCommand& operator=(const SceneValueEditCommand& other) = delete;

        SceneValueEditCommand(SceneValueEditCommand && other) = delete;
        SceneValueEditCommand& operator=(SceneValueEditCommand && other) = delete;

    public:
        void redo(Scene& scene, EditorState&) override;
        void undo(Scene& scene, EditorState&) override;
        const char* label() const override { return m_label; }
        size_t bytes() const override { return sizeof(*this); }
        bool tryMerge(Command& incoming) override;

    private:
        T           m_before;
        T           m_after;
        const char* m_label;
};

/// Adds a T to an entity. Redo skips an entity that already has one.
template <typename T>
class AddComponentCommand : public Command {
    public:
        AddComponentCommand(EntityId e, T value, const char* label)
            : m_entity(e)
            , m_value(std::move(value))
            , m_label(label)
        {}
        ~AddComponentCommand() override = default;

        AddComponentCommand(const AddComponentCommand& other) = delete;
        AddComponentCommand& operator=(const AddComponentCommand& other) = delete;

        AddComponentCommand(AddComponentCommand && other) = delete;
        AddComponentCommand& operator=(AddComponentCommand && other) = delete;

    public:
        void redo(Scene&, EditorState&) override;
        void undo(Scene&, EditorState&) override;
        const char* label() const override { return m_label; }
        size_t bytes() const override { return sizeof(*this); }
        bool addresses(EntityId entity) const override { return m_entity == entity; }

    private:
        EntityId    m_entity;
        T           m_value;
        const char* m_label;
};

/// Removes the T of an entity. Undo adds the copy from before the removal.
template <typename T>
class RemoveComponentCommand : public Command {
    public:
        RemoveComponentCommand(EntityId e, T snapshot, const char* label)
            : m_entity(e)
            , m_snapshot(std::move(snapshot))
            , m_label(label)
        {}
        ~RemoveComponentCommand() override = default;

        RemoveComponentCommand(const RemoveComponentCommand& other) = delete;
        RemoveComponentCommand& operator=(const RemoveComponentCommand& other) = delete;

        RemoveComponentCommand(RemoveComponentCommand && other) = delete;
        RemoveComponentCommand& operator=(RemoveComponentCommand && other) = delete;

    public:
        void redo(Scene&, EditorState&) override;
        void undo(Scene&, EditorState&) override;
        const char* label() const override { return m_label; }
        size_t bytes() const override { return sizeof(*this); }
        bool addresses(EntityId entity) const override { return m_entity == entity; }

    private:
        EntityId    m_entity;
        T           m_snapshot;
        const char* m_label;
};

/// An edit of a whole component. Make it with editStep().
template <typename T>
class ComponentEditCommand : public Command {
    public:
        ComponentEditCommand(EntityId e, const T& before, const T& after, const char* label)
            : m_entity(e)
            , m_before(before)
            , m_after(after)
            , m_label(label)
        {}
        ~ComponentEditCommand() override = default;

        ComponentEditCommand(const ComponentEditCommand& other) = delete;
        ComponentEditCommand& operator=(const ComponentEditCommand& other) = delete;

        ComponentEditCommand(ComponentEditCommand && other) = delete;
        ComponentEditCommand& operator=(ComponentEditCommand && other) = delete;

    public:
        void redo(Scene&, EditorState&) override;
        void undo(Scene&, EditorState&) override;
        const char* label() const override { return m_label; }
        size_t bytes() const override { return sizeof(*this); }
        bool tryMerge(Command& incoming) override;
        bool addresses(EntityId entity) const override { return m_entity == entity; }

    private:
        EntityId    m_entity;
        T           m_before;
        T           m_after;
        const char* m_label;
};

/**
 * @brief An edit of an entity's whole ScriptComponent: adding, changing or removing it. The behaviors it holds are new ones, made from the authored fields.
 */
class ScriptEditCommand : public Command {
    public:
        ScriptEditCommand(
            EntityId e,
            std::optional<ScriptComponent> before,
            std::optional<ScriptComponent> after,
            const char* label
        )
            : m_entity(e)
            , m_before(std::move(before))
            , m_after(std::move(after))
            , m_label(label)
        {}
        ~ScriptEditCommand() override = default;

        ScriptEditCommand(const ScriptEditCommand& other) = delete;
        ScriptEditCommand& operator=(const ScriptEditCommand& other) = delete;

        ScriptEditCommand(ScriptEditCommand && other) = delete;
        ScriptEditCommand& operator=(ScriptEditCommand && other) = delete;

    public:
        void redo(Scene& scene, EditorState& state) override;
        void undo(Scene& scene, EditorState& state) override;
        const char* label() const override { return m_label; }
        size_t bytes() const override { return sizeof(*this); }
        bool tryMerge(Command& incoming) override;
        bool addresses(EntityId entity) const override { return m_entity == entity; }
        void forEachScript(const std::function<void(ScriptComponent&)>& fn) override;

        /**
         * @brief Copy the entity's ScriptComponent.
         *
         * @param id The entity.
         * @return The copy, or none when it has no such component.
         */
        static std::optional<ScriptComponent> capture(const Scene& scene, EntityId id);

    private:
        /**
         * @brief Put a copy of @p script on the entity @p id, in place of its own.
         *
         * @param id     The entity to change.
         * @param script None removes the component.
         */
        static void restore(Scene& scene, EntityId id, const std::optional<ScriptComponent>& script);

    private:
        EntityId                       m_entity;
        std::optional<ScriptComponent> m_before;
        std::optional<ScriptComponent> m_after;
        const char*                    m_label;
};

#define VKM_EDITOR_EXTERN_COMMAND(Type, Key)            \
    extern template class AddComponentCommand<Type>;    \
    extern template class RemoveComponentCommand<Type>; \
    extern template class ComponentEditCommand<Type>;
VKM_SCENE_VALUE_COMPONENTS(VKM_EDITOR_EXTERN_COMMAND)
#undef VKM_EDITOR_EXTERN_COMMAND

extern template class SceneValueEditCommand<Environment>;
extern template class SceneValueEditCommand<PhysicsSettings>;

} // namespace Vkm::Engine
