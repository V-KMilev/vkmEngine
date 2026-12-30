#pragma once

#include <memory>
#include <vector>

#include "undo/command.h"

namespace Vkm::Engine {

/**
 * @brief Several commands that are undone and redone as one step.
 *
 * Groups with the same label merge within a gesture. In a group that may merge, no two commands may edit the same component of the same entity.
 */
class CompositeCommand : public Command {
    public:
        explicit CompositeCommand(const char* label) : m_label(label) {}
        ~CompositeCommand() override = default;

        CompositeCommand(const CompositeCommand& other) = delete;
        CompositeCommand& operator=(const CompositeCommand& other) = delete;

        CompositeCommand(CompositeCommand && other) = delete;
        CompositeCommand& operator=(CompositeCommand && other) = delete;

    public:
        /**
         * @brief Add a command whose change was already made.
         *
         * @param cmd The command. Undo runs them in reverse order.
         */
        void add(std::unique_ptr<Command> cmd) { m_commands.push_back(std::move(cmd)); }

        bool empty() const { return m_commands.empty(); }

        void redo(Scene& scene, EditorState& state) override {
            for (auto& c : m_commands) c->redo(scene, state);
        }
        void undo(Scene& scene, EditorState& state) override {
            for (auto it = m_commands.rbegin(); it != m_commands.rend(); ++it)
                (*it)->undo(scene, state);
        }
        const char* label() const override { return m_label; }
        size_t bytes() const override {
            size_t held = sizeof(*this) + capacityBytes(m_commands);
            for (const auto& c : m_commands) held += c->bytes();
            return held;
        }
        bool changesScene() const override {
            for (const auto& c : m_commands) {
                if (c->changesScene()) return true;
            }
            return false;
        }

        bool changesAsset(AssetType type, StorageIndex key) const override {
            for (const auto& c : m_commands) {
                if (c->changesAsset(type, key)) return true;
            }
            return false;
        }
        bool tryMerge(Command& incoming) override;
        bool restoresBuild(EntityId entity) const override {
            for (const auto& c : m_commands) {
                if (c->restoresBuild(entity)) return true;
            }
            return false;
        }
        void forEachScript(const std::function<void(ScriptComponent&)>& fn) override {
            for (auto& c : m_commands) c->forEachScript(fn);
        }

    private:
        std::vector<std::unique_ptr<Command>> m_commands;
        const char*                           m_label;
};

} // namespace Vkm::Engine
