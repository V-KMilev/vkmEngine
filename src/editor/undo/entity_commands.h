#pragma once

#include <utility>

#include "ecs/entity.h"
#include "ecs/component/scene/transform.h"

#include "undo/command.h"
#include "undo/entity_snapshot.h"

namespace Vkm::Engine {

class Scene;
struct EditorState;

/**
 * @brief Destroys an entity with everything under it.
 *
 * Undo brings them back with the same ids.
 */
class DestroySubtreeCommand : public Command {
    public:
        DestroySubtreeCommand(SubtreeSnapshot snap, EntityId priorSelection, const char* label)
            : m_snap(std::move(snap))
            , m_priorSelection(priorSelection)
            , m_label(label)
        {}
        ~DestroySubtreeCommand() override = default;

        DestroySubtreeCommand(const DestroySubtreeCommand& other) = delete;
        DestroySubtreeCommand& operator=(const DestroySubtreeCommand& other) = delete;

        DestroySubtreeCommand(DestroySubtreeCommand && other) = delete;
        DestroySubtreeCommand& operator=(DestroySubtreeCommand && other) = delete;

    public:
        void redo(Scene&, EditorState&) override;
        void undo(Scene&, EditorState&) override;
        const char* label() const override { return m_label; }
        size_t bytes() const override { return sizeof(*this) + m_snap.heapBytes(); }
        bool addresses(EntityId entity) const override { return m_snap.contains(entity); }
        void forEachScript(const std::function<void(ScriptComponent&)>& fn) override {
            m_snap.forEachScript(fn);
        }

    private:
        SubtreeSnapshot m_snap;
        EntityId        m_priorSelection;
        const char*     m_label;
};

/**
 * @brief Creates an entity with everything under it.
 *
 * Redo brings them back with the same ids.
 */
class CreateSubtreeCommand : public Command {
    public:
        CreateSubtreeCommand(SubtreeSnapshot snap, const char* label)
            : m_snap(std::move(snap))
            , m_label(label)
        {}
        ~CreateSubtreeCommand() override = default;

        CreateSubtreeCommand(const CreateSubtreeCommand& other) = delete;
        CreateSubtreeCommand& operator=(const CreateSubtreeCommand& other) = delete;

        CreateSubtreeCommand(CreateSubtreeCommand && other) = delete;
        CreateSubtreeCommand& operator=(CreateSubtreeCommand && other) = delete;

    public:
        void redo(Scene&, EditorState&) override;
        void undo(Scene&, EditorState&) override;
        const char* label() const override { return m_label; }
        size_t bytes() const override { return sizeof(*this) + m_snap.heapBytes(); }
        bool addresses(EntityId entity) const override { return m_snap.contains(entity); }
        void forEachScript(const std::function<void(ScriptComponent&)>& fn) override {
            m_snap.forEachScript(fn);
        }

    private:
        SubtreeSnapshot m_snap;
        const char*     m_label;
};

/**
 * @brief Replaces an entity and everything under it by another version.
 *
 * It holds both, because the assets may have changed since.
 */
class SubtreeReplaceCommand : public Command {
    public:
        SubtreeReplaceCommand(SubtreeSnapshot before, SubtreeSnapshot after, const char* label)
            : m_before(std::move(before))
            , m_after(std::move(after))
            , m_label(label)
        {}
        ~SubtreeReplaceCommand() override = default;

        SubtreeReplaceCommand(const SubtreeReplaceCommand& other) = delete;
        SubtreeReplaceCommand& operator=(const SubtreeReplaceCommand& other) = delete;

        SubtreeReplaceCommand(SubtreeReplaceCommand && other) = delete;
        SubtreeReplaceCommand& operator=(SubtreeReplaceCommand && other) = delete;

    public:
        void redo(Scene& scene, EditorState& state) override { swap(scene, state, m_before, m_after); }
        void undo(Scene& scene, EditorState& state) override { swap(scene, state, m_after, m_before); }
        const char* label() const override { return m_label; }
        size_t bytes() const override { return sizeof(*this) + m_before.heapBytes() + m_after.heapBytes(); }
        bool addresses(EntityId entity) const override {
            return m_before.contains(entity) || m_after.contains(entity);
        }
        /// Not when it holds the whole instance, which is built again when it comes back.
        bool restoresBuild(EntityId entity) const override;
        void forEachScript(const std::function<void(ScriptComponent&)>& fn) override {
            m_before.forEachScript(fn);
            m_after.forEachScript(fn);
        }

    private:
        /// Destroy the version @p from, which is in the scene, and bring back @p to.
        void swap(Scene& scene, EditorState& state, SubtreeSnapshot& from, SubtreeSnapshot& to);

    private:
        SubtreeSnapshot m_before;
        SubtreeSnapshot m_after;
        const char*     m_label;
};

/// Where an entity is in the hierarchy.
struct HierarchyPlace {
    EntityId parent = {};  ///< Null at the top of the scene.
    EntityId next   = {};  ///< The sibling after it, or null when it is the last.
};

/// Where an entity is in the hierarchy, and its pose there.
struct Placement {
    HierarchyPlace place;
    Transform      local;  ///< Under that parent.
};

/**
 * @brief Moves an entity to another parent, or to none.
 *
 * Its pose in the world stays.
 */
class ReparentCommand : public Command {
    public:
        ReparentCommand(EntityId child, const Placement& before, const Placement& after, const char* label)
            : m_child(child)
            , m_before(before)
            , m_after(after)
            , m_label(label)
        {}
        ~ReparentCommand() override = default;

        ReparentCommand(const ReparentCommand& other) = delete;
        ReparentCommand& operator=(const ReparentCommand& other) = delete;

        ReparentCommand(ReparentCommand && other) = delete;
        ReparentCommand& operator=(ReparentCommand && other) = delete;

    public:
        void redo(Scene&, EditorState&) override;
        void undo(Scene&, EditorState&) override;
        const char* label() const override { return m_label; }
        size_t bytes() const override { return sizeof(*this); }
        /// Undo or redo could put the child under either parent.
        bool addresses(EntityId entity) const override {
            return m_child == entity || m_before.place.parent == entity || m_after.place.parent == entity;
        }

    private:
        EntityId    m_child;
        Placement   m_before;
        Placement   m_after;
        const char* m_label;
};

} // namespace Vkm::Engine
