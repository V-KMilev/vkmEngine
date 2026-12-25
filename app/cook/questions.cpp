#define VKM_LOG_CATEGORY "COOK"

#include "cook/questions.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"

#include "base/utf8.h"
#include "cook/package_list.h"
#include "io/asset/asset_folder.h"
#include "io/project/project.h"
#include "io/project/roots.h"

namespace Vkm::App {

namespace {

namespace fs    = std::filesystem;
namespace Roots = Engine::Roots;

constexpr std::string_view DESCRIBE_FLAG = "--describe";
constexpr std::string_view UPDATE_FLAG   = "--update";
constexpr std::string_view NAME_FLAG     = "--name";

std::optional<Engine::Project> projectAt(const char* path) {
    std::error_code ec;
    const fs::path asked = fs::absolute(path, ec);
    const auto refuse = [](const std::string& why) {
        std::printf("%s\n", nlohmann::json{{"error", Engine::Utf8::mended(why)}}.dump().c_str());
        return std::nullopt;
    };
    if (!fs::exists(asked, ec)) return refuse("none", "'" + asked.string() + "' does not exist");
    const fs::path root = Engine::findProjectRoot(asked);
    if (root.empty()) {
        const std::string file = Engine::Project::FILE;
        return refuse("no " + file + " in '" + asked.string() + "' or any directory above it");
    }
    // The answers are JSON, which must be UTF-8.
    if (!Engine::Utf8::isValid(root.string())) {
        return refuse("the project's folder '" + root.string() + "' is not named in UTF-8; rename it");
    }
    Roots::setProjectRoot(root);
    std::optional<Engine::Project> project = Engine::loadProject(root);
    if (!project) return refuse((root / Engine::Project::FILE).string() + " does not read; mend it by hand");
    return project;
}

int describe(const char* path) {
    const std::optional<Engine::Project> project = projectAt(path);
    if (!project) return EXIT_FAILURE;

    const auto file = [](const std::string& named) {
        return named.empty() ? std::string() : Roots::resolveProjectPath(named).generic_string();
    };
    nlohmann::json folders   = nlohmann::json::object();
    nlohmann::json generated = nlohmann::json::array();
    for (const Roots::ProjectFolder& folder : Roots::PROJECT_FOLDERS) {
        folders[std::string(folder.role)] = Roots::projectFolder(folder.name).generic_string();
        if (folder.made) generated.push_back(std::string(folder.name));
    }
    const Engine::AssetFolder& cooked = Engine::AssetFolder::project();
    const nlohmann::json said = {
        {"root", Roots::projectRoot().generic_string()},
        {"name", project->name},
        {"version", project->version},
        // The files of a package are named after these.
        {"fileName", Roots::fileNameOf(project->name)},
        {"fileVersion", Roots::fileNameOf(project->version)},
        {"iconFile", file(project->icon)},
        {"madeFor", project->engineVersion},
        {"fits", Engine::compatibleEngine(project->engineVersion)},
        {"entry", project->entryScene},
        {"entryFile", file(project->entryScene)},
        {"folders", std::move(folders)},
        {"generated", std::move(generated)},
        {"module", Roots::gameplayModule().generic_string()},
        {"table", cooked.tableFile().generic_string()},
        {"packageList", Engine::Cook::packageListFile(cooked).generic_string()},
        {"enginePackageList", Engine::Cook::packageListFile(Engine::AssetFolder::engine()).generic_string()},
    };
    std::printf("%s\n", said.dump().c_str());
    return EXIT_SUCCESS;
}

int update(const char* path, const char* name) {
    std::optional<Engine::Project> project = projectAt(path);
    if (!project) return EXIT_FAILURE;
    project->engineVersion = VKM_ENGINE_VERSION;
    if (name) project->name = name;
    if (!Engine::saveProject(Roots::projectRoot(), *project)) return EXIT_FAILURE;
    LOG_INFO("'%s' is made for engine %s", project->name.c_str(), VKM_ENGINE_VERSION);
    return EXIT_SUCCESS;
}

} // namespace

std::function<int()> questionIn(int argc, char** argv) {
    if (argc == 3 && argv[2] == DESCRIBE_FLAG)                       return [=] { return describe(argv[1]); };
    if (argc == 3 && argv[2] == UPDATE_FLAG)                         return [=] { return update(argv[1], nullptr); };
    if (argc == 5 && argv[2] == UPDATE_FLAG && argv[3] == NAME_FLAG) return [=] { return update(argv[1], argv[4]); };
    return {};
}

} // namespace Vkm::App
