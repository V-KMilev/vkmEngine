#pragma once

#include <algorithm>
#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "vkm_log/assert.h"

#include "console_view.h"

namespace Vkm::Engine {

/// The kind of a message, which decides its look and how long it shows.
enum class ToastKind {
    Info,
    Done,  ///< Something the author asked for or waited for has finished.
    Warning,
    Error,  ///< It shows until it is dismissed, and as long as a warning when an agent caused it.
};

/// One short message to the author.
struct Toast {
    ToastKind                  kind      = ToastKind::Info;
    std::string                message;
    float                      remaining = 0.0f;   ///< Seconds it still shows.
    std::optional<ConsoleView> view;               ///< The Console view that the message points to, if any.
    bool                       stayed    = false;  ///< Whether the person has seen it as an error that stays.
    bool                       collected = false;  ///< Whether an agent has it since the last Toasts::countDown().

    /**
     * @brief The Console view that a click on the toast opens.
     *
     * @return The view, or nothing for a toast that a click only dismisses.
     */
    std::optional<ConsoleView> opens() const {
        if (view) return view;
        if (kind == ToastKind::Error || kind == ToastKind::Warning) return ConsoleView::Log;
        return std::nullopt;
    }
};

/**
 * @brief The messages the editor showed lately, oldest first.
 */
class Toasts {
    public:
        static constexpr size_t MAX_SHOWN       = 3;  ///< Past it the oldest that goes by itself makes way, and one that stays only for a newer one that stays.
        static constexpr float  ERROR_SECONDS   = std::numeric_limits<float>::infinity();
        static constexpr float  WARNING_SECONDS = 4.0f;
        static constexpr float  INFO_SECONDS    = 2.5f;

        Toasts() = default;
        ~Toasts() = default;

        Toasts(const Toasts& other) = delete;
        Toasts& operator=(const Toasts& other) = delete;

        Toasts(Toasts && other) = delete;
        Toasts& operator=(Toasts && other) = delete;

    public:
        /**
         * @brief Show @p message.
         *
         * A repeat of the newest one only starts its time again, and does not cut short an error that stays.
         *
         * @param kind    The kind of message.
         * @param message What to say. With a @p view, the Console's tab is named after it.
         * @param view    The Console view that a click opens. With none, Toast::opens decides.
         */
        void push(ToastKind kind, std::string message, std::optional<ConsoleView> view = std::nullopt) {
            if (view) message += std::string(" - see the Console's ") + consoleViewName(*view);
            if (m_heard) *m_heard += message + "\n";
            float seconds = INFO_SECONDS;
            if (kind == ToastKind::Warning || kind == ToastKind::Error) seconds = WARNING_SECONDS;
            if (kind == ToastKind::Error && !m_heard) seconds = ERROR_SECONDS;
            if (!m_shown.empty() && m_shown.back().kind == kind && m_shown.back().message == message) {
                m_shown.back().remaining = std::max(m_shown.back().remaining, seconds);
                m_shown.back().view      = view;
                return;
            }
            m_shown.push_back({kind, std::move(message), seconds, view});
            if (m_shown.size() <= MAX_SHOWN) return;
            m_shown.erase(std::min_element(m_shown.begin(), m_shown.end(), [](const Toast& a, const Toast& b) {
                return !stays(a) && stays(b);
            }));
        }

        /**
         * @brief Add every message from now on to @p heard too, a line each, for an agent whose work causes them and who does not see them.
         *
         * @param heard Null ends it.
         */
        void repeatTo(std::string* heard) { m_heard = heard; }

        /**
         * @brief Collect the errors that came since the last countDown() as those of an agent, so that they do not stay.
         *
         * An error of the engine becomes a message only in the frame after the work that caused it. Of several agents that worked in that frame each gets it, as nothing tells whose it is. What a run of `vkm` says is left as it is, as the run knows who waits for it (VkmRun::quiet).
         *
         * @return What they say, a line each.
         */
        std::string collectNewErrors() {
            std::string said;
            for (Toast& toast : m_shown) {
                if (toast.stayed || !(stays(toast) || toast.collected) || toast.view == ConsoleView::Build) continue;
                said += toast.message + "\n";
                toast.remaining = WARNING_SECONDS;
                toast.collected = true;
            }
            return said;
        }

        /**
         * @brief Count the messages down, unless they are paused, and drop those whose time has passed.
         *
         * @param deltaTime Real seconds since the last count.
         */
        void countDown(float deltaTime) {
            for (Toast& toast : m_shown) {
                if (!m_paused) toast.remaining -= deltaTime;
                toast.stayed    = stays(toast);
                toast.collected = false;
            }
            const auto spent = [](const Toast& toast) { return toast.remaining <= 0.0f; };
            m_shown.erase(std::remove_if(m_shown.begin(), m_shown.end(), spent), m_shown.end());
            if (m_shown.empty()) m_paused = false;
        }

        /// Dismiss the message at @p index of shown().
        void dismiss(size_t index) {
            VKM_ASSERT(index < m_shown.size(), "toast %zu of %zu shown", index, m_shown.size());
            if (index < m_shown.size()) m_shown.erase(m_shown.begin() + static_cast<std::ptrdiff_t>(index));
        }

        /// Dismiss every message that says @p message, as once it is no longer true.
        void dismiss(const std::string& message) {
            const auto says = [&message](const Toast& toast) { return toast.message == message; };
            m_shown.erase(std::remove_if(m_shown.begin(), m_shown.end(), says), m_shown.end());
        }

        /// Dismiss every message that points to @p view, as when what is there is written anew.
        void dismiss(ConsoleView view) {
            const auto points = [view](const Toast& toast) { return toast.view == view; };
            m_shown.erase(std::remove_if(m_shown.begin(), m_shown.end(), points), m_shown.end());
        }

        /// Stop the countdown, or let it go on.
        void setPaused(bool paused) { m_paused = paused; }

        const std::vector<Toast>& shown() const { return m_shown; }

    private:
        static bool stays(const Toast& toast) { return toast.remaining == ERROR_SECONDS; }

    private:
        std::vector<Toast> m_shown;
        bool               m_paused = false;    ///< The pointer was over the messages when they were last drawn.
        std::string*       m_heard  = nullptr;  ///< As repeatTo() was given it.
};

} // namespace Vkm::Engine
