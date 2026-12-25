#pragma once

#include <cstddef>

#include "undo/command.h"

namespace Vkm::Engine {

struct FrameContext;
struct Project;

/**
 * @brief An edit of the open project, or of the look of a game in play (Graphics::settings).
 *
 * Make it with editSettings(). Edits in one gesture merge.
 *
 * Undo and redo write only the fields that the edit changed, so a change that no step holds stays: the entry scene that Save As names, or an edit made in play.
 *
 * @tparam T Project, or RenderSettings for the look.
 */
template <typename T>
class SettingsEditCommand : public Command {
    public:
        SettingsEditCommand(FrameContext& frame, const T& before, const T& after, const char* label)
            : m_frame(&frame)
            , m_before(before)
            , m_after(after)
            , m_label(label)
        {}
        ~SettingsEditCommand() override = default;

        SettingsEditCommand(const SettingsEditCommand& other) = delete;
        SettingsEditCommand& operator=(const SettingsEditCommand& other) = delete;

        SettingsEditCommand(SettingsEditCommand && other) = delete;
        SettingsEditCommand& operator=(SettingsEditCommand && other) = delete;

    public:
        void redo(Scene&, EditorState&) override;
        void undo(Scene&, EditorState&) override;
        const char* label() const override { return m_label; }
        size_t bytes() const override { return sizeof(*this); }
        bool tryMerge(Command& incoming) override;
        bool changesScene() const override { return false; }

    private:
        FrameContext* m_frame;  ///< The session, which outlives the history.
        T             m_before;
        T             m_after;
        const char*   m_label;
};

/**
 * @brief Give the session the edit from @p before to @p after, as one undo step, which merges while its gesture is open.
 *
 * Does nothing when the two are the same.
 *
 * @tparam T Project, or RenderSettings for the look of a game in play.
 * @param frame  Its project may hold the edit already.
 * @param state  Its history gets the step.
 * @param before The settings before.
 * @param after  The settings after.
 * @param label  The text of the history entry. The command keeps the pointer.
 */
template <typename T>
void editSettings(
    FrameContext& frame,
    EditorState& state,
    const T& before,
    const T& after,
    const char* label
);

/**
 * @brief Carry an edit over to other settings.
 *
 * @param settings The settings that get it.
 * @param before   The settings that were edited, before the edit.
 * @param after    The same after it.
 * @return @p settings, with the fields that the edit changed as @p after has them.
 */
Project withEdit(Project settings, const Project& before, const Project& after);

} // namespace Vkm::Engine
