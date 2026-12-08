#pragma once

#include <functional>
#include <optional>
#include <utility>

#include "ecs/entity.h"
#include "ecs/component/script/script_component.h"

#include "undo/command.h"

namespace Vkm::Engine {

class Scene;
struct EditorState;

/**
 * @brief An edit of an entity's whole ScriptComponent: adding, changing or removing it.
 *
 * The behaviors it holds are new ones, made from the authored fields.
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
        bool restoresBuild(EntityId entity) const override { return m_entity == entity; }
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

} // namespace Vkm::Engine
