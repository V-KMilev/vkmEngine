#pragma once

// The games in examples/, opened as the hosts open them.

#include <filesystem>
#include <optional>
#include <string>
#include <utility>

#include "cook/cook.h"
#include "core/host_chrome.h"
#include "host.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "system/script/module/script_module.h"
#include "system/ui/ui_fonts.h"

#include "harness/check.h"
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/scratch.h"

namespace Vkm::Test {

/**
 * @brief Make the example at @p root the open project, with its gameplay module.
 *
 * @param root   The example's folder.
 * @param module Holds the module's code, so it outlives every game that plays the example.
 * @return The project, or nothing when it does not load; the log says why.
 */
inline std::optional<Engine::Project> openExample(
    const std::filesystem::path& root,
    Engine::ScriptModule& module
) {
    openTreeProject(root);
    Engine::setCooker(&Engine::Cook::cookAsset);
    Engine::AssetFolder::engine().open();
    Engine::AssetFolder::project().open();
    std::optional<Engine::Project> project = Engine::loadProject(root);
    if (!project || !App::bootGameplayModule(module)) return std::nullopt;
    return project;
}

/// An example that a test plays, and that fails the test when it does not open.
struct Example {
    Engine::ScriptModule module;
    Engine::Project      project;

    /// Open the example in the folder @p name.
    explicit Example(const std::string& name) {
        std::optional<Engine::Project> opened = openExample(Engine::Roots::examples() / name, module);
        REQUIRE(opened.has_value());
        project = std::move(*opened);
    }
};

/// Give @p game a screen, so that its UI is laid out.
inline void giveScreen(Game& game, const Engine::Project& project) {
    game.engine().chrome().viewport = {0, 0, 1920, 1080};
    Engine::loadFonts(game.resources(), project.fonts);
}

/// Fail the test when anything was logged since it began.
inline void failOnLog() {
    const std::string said = logText();
    if (!said.empty()) fail(__FILE__, __LINE__, "it logged:\n" + said);
}

} // namespace Vkm::Test
