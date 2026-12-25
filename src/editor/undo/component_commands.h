#pragma once

#include <string>
#include <type_traits>
#include <utility>

#include "ecs/entity.h"

#include "undo/command.h"

namespace Vkm::Engine {

class Scene;
struct EditorState;
struct Transform;
class ResourceManager;

/// The scene's Environment or PhysicsSettings.
template <typename T>
T& sceneValue(Scene& scene);

/**
 * @brief An edit of the scene's Environment or PhysicsSettings.
 *
 * Edits of the same value in one gesture merge.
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

/**
 * @brief Adds a T to an entity.
 *
 * Redo skips an entity that already has one.
 */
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

/**
 * @brief Removes the T of an entity.
 *
 * Undo adds the copy from before the removal.
 */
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

/**
 * @brief An edit of a whole component.
 *
 * Make it with editStep().
 */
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
        /// Not for a Transform, because the pose of an instance is its own and outlives a build.
        bool restoresBuild(EntityId entity) const override {
            return m_entity == entity && !std::is_same_v<T, Transform>;
        }

    private:
        EntityId    m_entity;
        T           m_before;
        T           m_after;
        const char* m_label;
};

} // namespace Vkm::Engine
