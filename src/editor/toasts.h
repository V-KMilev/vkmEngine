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
    Error,  ///< It shows until it is dismissed.
};

/// One short message to the author.
struct Toast {
    ToastKind                  kind      = ToastKind::Info;
    std::string                message;
    float                      remaining = 0.0f;  ///< Seconds it still shows.
    std::optional<ConsoleView> view;              ///< The Console view that the message points to, if any.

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
        static constexpr size_t MAX_SHOWN       = 3;  ///< Past it the oldest that is no error goes, and the oldest error only for a newer error.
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
         * A repeat of the newest one only starts its time again.
         *
         * @param kind    The kind of message.
         * @param message What to say. With a @p view, the Console's tab is named after it.
         * @param view    The Console view that a click opens. With none, Toast::opens decides.
         * @param seconds 0 or less takes the time from @p kind.
         */
        void push(
            ToastKind kind,
            std::string message,
            std::optional<ConsoleView> view = std::nullopt,
            float seconds = 0.0f
        ) {
            if (view) message += std::string(" - see the Console's ") + consoleViewName(*view);
            if (m_heard) *m_heard += message + "\n";
            if (seconds <= 0.0f) {
                seconds = kind == ToastKind::Error ? ERROR_SECONDS
                    : kind == ToastKind::Warning   ? WARNING_SECONDS
                                                   : INFO_SECONDS;
            }
            if (!m_shown.empty() && m_shown.back().kind == kind && m_shown.back().message == message) {
                m_shown.back().remaining = seconds;
                m_shown.back().view      = view;
                return;
            }
            m_shown.push_back({kind, std::move(message), seconds, view});
            if (m_shown.size() <= MAX_SHOWN) return;
            m_shown.erase(std::min_element(m_shown.begin(), m_shown.end(), [](const Toast& a, const Toast& b) {
                return a.kind != ToastKind::Error && b.kind == ToastKind::Error;
            }));
        }

        /**
         * @brief Add every message from now on to @p heard too, a line each, for one who does not see them.
         *
         * @param heard Null ends it.
         */
        void repeatTo(std::string* heard) { m_heard = heard; }

        /**
         * @brief Count the messages down, unless they are paused, and drop those whose time has passed.
         *
         * @param deltaTime Real seconds since the last count.
         */
        void countDown(float deltaTime) {
            if (!m_paused) {
                for (Toast& toast : m_shown) toast.remaining -= deltaTime;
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

        /// Stop the countdown, or let it go on.
        void setPaused(bool paused) { m_paused = paused; }

        const std::vector<Toast>& shown() const { return m_shown; }

    private:
        std::vector<Toast> m_shown;
        bool               m_paused = false;    ///< The pointer was over the messages when they were last drawn.
        std::string*       m_heard  = nullptr;  ///< As repeatTo() was given it.
};

} // namespace Vkm::Engine
