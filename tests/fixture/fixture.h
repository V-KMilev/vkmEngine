#pragma once

// Finds the built fixture modules (game.cpp, refused.cpp), and writes a project to put one in.

#include <filesystem>
#include <string>
#include <system_error>

#include "io/project/project.h"
#include "io/project/roots.h"

#include "harness/check.h"
#include "harness/scratch.h"

namespace Vkm::Test {

/**
 * @brief The file of a built fixture module.
 *
 * @param name "game_v1" or "game_v2" for the working module. "game_offline" is played only offline. "game_stale", "game_unversioned" and "game_unregistering" are refused.
 * @return The path of its file.
 */
inline std::filesystem::path fixtureModule(const std::string& name) {
    const std::string file = VKM_TEST_MODULE_PREFIX + name + VKM_TEST_MODULE_SUFFIX;
    return std::filesystem::path(VKM_TEST_MODULE_DIR) / file;
}

/**
 * @brief Copy fixture @p name to where a host looks for the open project's module.
 *
 * @return The path it was copied to.
 */
inline std::filesystem::path installModule(const std::string& name) {
    const std::filesystem::path to = Engine::Roots::gameplayModule();
    std::error_code ec;
    std::filesystem::create_directories(to.parent_path(), ec);
    std::filesystem::copy_file(
        fixtureModule(name),
        to,
        std::filesystem::copy_options::overwrite_existing,
        ec
    );
    REQUIRE(!ec);
    return to;
}

/**
 * @brief Write the open project's project.json: a game at 60 ticks a second.
 *
 * @param entryScene Relative to the project. Empty names none.
 * @param more       More keys, written into the JSON object as they are.
 */
inline void writeProjectFile(const std::string& entryScene, const std::string& more = "") {
    std::string text = "{\n  \"name\": \"fixture\",\n  \"tickRate\": 60,\n  \"maxPlayers\": 4";
    if (!entryScene.empty()) text += ",\n  \"entryScene\": \"" + entryScene + "\"";
    if (!more.empty()) text += ",\n  " + more;
    writeText(Engine::Roots::projectRoot() / Engine::Project::FILE, text + "\n}\n");
}

} // namespace Vkm::Test
