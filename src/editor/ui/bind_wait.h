#pragma once

#include <optional>

#include <imgui.h>

namespace Vkm::Engine {

/**
 * @brief Which control of a settings window waits for the next key or button to bind, as Preferences' key rows and Project Settings' actions do.
 *
 * A left press on any control is a click on that control: it ends the wait and binds nothing.
 *
 * @tparam Target Says which control waits, such as an index.
 */
template <typename Target>
class BindWait {
    public:
        BindWait() = default;
        ~BindWait() = default;

        BindWait(const BindWait& other) = default;
        BindWait& operator=(const BindWait& other) = default;

        BindWait(BindWait && other) = default;
        BindWait& operator=(BindWait && other) = default;

    public:
        bool waiting() const { return m_target.has_value(); }

        bool waitsFor(const Target& target) const { return m_target == target; }

        const std::optional<Target>& target() const { return m_target; }

        /**
         * @brief End the wait on a left press on a control.
         *
         * Call it each frame before the controls of the window's page.
         */
        void endOnControlPress() {
            if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left)) return;
            m_ended.reset();
            if (m_target && ImGui::IsAnyItemHovered()) {
                m_ended = m_target;
                m_target.reset();
            }
        }

        /// The control of @p target was clicked: it waits, or stops waiting if it waited until this click's press.
        void click(const Target& target) {
            const bool ended = m_ended == target && ImGui::IsMouseReleased(ImGuiMouseButton_Left);
            m_ended.reset();
            if (ended || waitsFor(target)) {
                m_target.reset();
            } else {
                m_target = target;
            }
        }

        void stop() { m_target.reset(); }

    private:
        std::optional<Target> m_target;
        std::optional<Target> m_ended;  ///< The control whose wait the last left press ended, so that the click it makes does not start it again.
};

} // namespace Vkm::Engine
