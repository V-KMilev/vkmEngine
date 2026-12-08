#pragma once

namespace Vkm::Engine {

/// What the Console shows.
enum class ConsoleView {
    Log,
    Errors,  ///< The failures that the project caused.
    Build,   ///< The output of the last vkm command.
    Count
};

/**
 * @brief The word on the Console's tab for @p view.
 *
 * @param view The view to name.
 * @return The word.
 */
inline const char* consoleViewName(ConsoleView view) {
    switch (view) {
        case ConsoleView::Log:    return "Log";
        case ConsoleView::Errors: return "Errors";
        case ConsoleView::Build:  return "Build";
        case ConsoleView::Count:  break;
    }
    return "Log";
}

} // namespace Vkm::Engine
