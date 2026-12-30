#define VKM_LOG_CATEGORY "COOK"

#include "cook/package_list.h"

#include <iterator>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"

#include "cook/game_cook.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_names.h"
#include "io/asset/engine_assets.h"
#include "io/json/json_file.h"
#include "io/list_files.h"
#include "io/project/project.h"
#include "io/project/roots.h"

namespace Vkm::Engine::Cook {

namespace {

namespace fs = std::filesystem;

constexpr const char* PACKAGE_LIST  = "package.json";
constexpr const char* PACKAGE_TABLE = "package.table";  ///< Beside the list, with only the rows that a package takes. In the package it has the usual name of a table.

std::string inFolder(const AssetFolder& folder, const fs::path& file) {
    return file.lexically_normal().lexically_relative(folder.root().lexically_normal()).generic_string();
}

bool writeList(const AssetFolder& folder, nlohmann::json files, const std::vector<TableRow>& rows) {
    const fs::path inPackage(Roots::Folder::cooked);
    nlohmann::json cook = nlohmann::json::object();
    for (const TableRow& row : rows) {
        const std::string file = folder.cookedFile(row.cooked).filename().generic_string();
        cook[(inPackage / file).generic_string()] = file;
    }
    const fs::path table = folder.cookedDir() / PACKAGE_TABLE;
    if (!AssetFolder::writeTable(rows, table)) return false;
    cook[(inPackage / folder.tableFile().filename()).generic_string()] = PACKAGE_TABLE;

    nlohmann::json list = {{"files", std::move(files)}, {"cook", std::move(cook)}};
    return writeJsonFileIfChanged(packageListFile(folder), list, "Package list");
}

bool listEngineFiles(const AssetFolder& engine, nlohmann::json& files) {
    const auto carry = [&](const fs::path& file) {
        const std::string named = inFolder(engine, file);
        files[named] = named;
    };
    const fs::path shaders = engine.resolve(std::string(Roots::SHADERS_FOLDER));
    const std::optional<std::vector<fs::path>> programs = listFiles(shaders, Walk::Tree);
    if (!programs) return false;
    for (const fs::path& program : *programs) {
        // The first part of the path is the backend's folder, and the second may be the folder of the editor's shaders.
        const fs::path inShaders = program.lexically_relative(shaders);
        const auto     inBackend = std::next(inShaders.begin());
        if (inBackend == inShaders.end() || *inBackend != fs::path(Roots::EDITOR_PROGRAMS)) carry(program);
    }
    bool listed = !programs->empty();
    if (!listed) {
        LOG_ERROR(
            "The engine's folder holds no programs in %s, which every game reads",
            shaders.string().c_str()
        );
    }
    for (const char* file : {ENGINE_ICON, ENGINE_UI_FONT_LICENSE}) {
        std::error_code ec;
        if (fs::is_regular_file(engine.resolve(file), ec)) {
            carry(engine.resolve(file));
            continue;
        }
        LOG_ERROR("'%s', which every game reads, is not in the engine's folder", file);
        listed = false;
    }
    return listed;
}

} // namespace

fs::path packageListFile(const AssetFolder& folder) {
    return folder.cookedDir() / PACKAGE_LIST;
}

bool writeGameList(const Project& project, const CookedGame& game) {
    const AssetFolder& folder = AssetFolder::project();
    nlohmann::json files = nlohmann::json::object();
    const auto         carry  = [&](const std::string& file) { files[file] = file; };
    carry(Project::FILE);
    for (const fs::path& scene : game.scenes) carry(inFolder(folder, scene));
    for (const fs::path& prefab : game.prefabs) carry(inFolder(folder, prefab));

    // The window opens the icon by its path. One outside the project is left out.
    if (!project.icon.empty()) {
        std::error_code   ec;
        const std::string icon = inFolder(folder, folder.resolve(project.icon));
        if (icon.rfind("..", 0) != 0 && fs::is_regular_file(folder.resolve(icon), ec)) carry(icon);
    }
    return writeList(folder, std::move(files), game.rows);
}

bool writeEngineList(const AssetFolder& engine) {
    std::vector<TableRow> rows;
    bool listed = true;
    const auto add = [&](const std::string& name, const std::string& use) {
        const std::optional<TableRow> row = engine.find(name, use);
        if (row) {
            rows.push_back(*row);
            return;
        }
        LOG_ERROR("'%s', which every game reads, is not in the engine's table", name.c_str());
        listed = false;
    };
    for (const EngineImage& image : EngineImages::ALL) {
        if (image.reader != EngineReader::Game) continue;
        add(std::string(image.name), rowUse(AssetType::Texture, image.use()));
    }
    add(ENGINE_UI_FONT, rowUse(AssetType::Font, {}));
    const auto addSounds = [&](const auto& names) {
        for (const char* name : names) add(name, rowUse(AssetType::AudioClip, {}));
    };
    addSounds(EngineSounds::LOOPS);
    addSounds(EngineSounds::THUNDER_NEAR);
    addSounds(EngineSounds::THUNDER_FAR);
    addSounds(EngineSounds::STEPS_SNOW);
    for (int mesh = 0; mesh < EngineStandIns::MESHES; ++mesh) add(AssetName::mesh(EngineStandIns::MODEL, mesh), rowUse(AssetType::Mesh, {}));
    for (const char* material : EngineStandIns::MATERIALS) add(material, rowUse(AssetType::Material, {}));
    nlohmann::json files = nlohmann::json::object();
    const bool read = listEngineFiles(engine, files);
    return writeList(engine, std::move(files), rows) && listed && read;
}

} // namespace Vkm::Engine::Cook
