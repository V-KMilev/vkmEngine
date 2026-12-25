#pragma once

#include <functional>

namespace Vkm::App {

/**
 * @brief The question that vkm asks with the arguments of vkm_cook: a project's folder, then `--describe`, or `--update` with an optional `--name <name>`.
 *
 * `--describe` prints the project as one line of JSON, and nothing else goes to stdout. Where there is no project it prints `{"none": why}`, and for one that the engine cannot use `{"error": why}`. `--update` marks the project as made for this engine. An answer opens no log file, because the project may be read-only. Its log goes to stderr.
 *
 * @param argc The argc of main.
 * @param argv The argv of main.
 * @return A function that answers and returns the exit status. Empty when @p argv is no question.
 */
std::function<int()> questionIn(int argc, char** argv);

} // namespace Vkm::App
