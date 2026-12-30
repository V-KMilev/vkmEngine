#pragma once

// Helpers for the tests of the cook.

#include <chrono>
#include <filesystem>
#include <string>

#include "cook/cook.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/engine_assets.h"

#include "harness/projects.h"
#include "harness/scratch.h"

namespace Vkm::Test {

/**
 * @brief Open a project as the editor and vkm_cook do, with the cook installed.
 *
 * @param name The project folder's name.
 * @return Its path.
 */
inline std::filesystem::path openCookingProject(const std::string& name = "project") {
    const std::filesystem::path root = openProject(name);
    Engine::setCooker(&Engine::Cook::cookAsset);
    Engine::AssetFolder::project().open();
    return root;
}

/// Reopen the project as the runtime and the server do: no cook, and its table read again from disk.
inline void openAsRuntime() {
    Engine::setCooker(nullptr);
    Engine::AssetFolder::project().saveChanges();
    Engine::AssetFolder::project().open();
}

/// @return The engine's UI font file (ENGINE_UI_FONT).
inline std::filesystem::path engineFont() {
    return Engine::AssetFolder::engine().resolve(Engine::ENGINE_UI_FONT);
}

/// Copy the engine's UI font into the project at @p root as its font @p name.
inline void addProjectFont(const std::filesystem::path& root, const std::string& name) {
    writeText(root / name, readText(engineFont()));
}

/// How many cooked files of the open project are being written, or are whole and not in place yet.
inline int filesBeingCooked() {
    const Engine::AssetFolder& folder = Engine::AssetFolder::project();
    const std::string extension = folder.cookedFile(0).extension().string();
    int count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(folder.cookedDir())) {
        const std::string name = entry.path().filename().string();
        if (entry.path().extension() == ".tmp" && name.find(extension + ".") != std::string::npos) ++count;
    }
    return count;
}

/// Cook a mesh of the open project with its lightmap coordinates, to the end, and save the table, as an editor's look does.
inline bool unwrapped(const std::string& mesh) {
    Engine::AssetFolder& folder = Engine::AssetFolder::project();
    const bool made = Engine::Cook::cookUnwrapped(folder, mesh, [] { return true; });
    folder.saveChanges();
    return made;
}

/**
 * @brief Write @p path again, with its write time moved on two seconds, so two writes within one tick of the clock still differ.
 *
 * @param path  A file that exists.
 * @param write Writes it.
 */
template<typename Write>
void saveAgain(const std::filesystem::path& path, Write&& write) {
    const std::filesystem::file_time_type before = std::filesystem::last_write_time(path);
    write();
    std::filesystem::last_write_time(path, before + std::chrono::seconds(2));
}

} // namespace Vkm::Test
