#include "io/project/roots.h"

#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_platform/process/this_process.h"

#include "io/asset/asset_names.h"
#include "io/json/json_file.h"

namespace Vkm::Engine::Roots {

namespace {

// A project whose module a build tree keeps beside its programs, because in the project's bin/ two trees would overwrite each other's.
struct TreeProject {
    std::filesystem::path project;
    std::filesystem::path modules;
};

struct Layout {
    std::filesystem::path    engine;
    std::filesystem::path    engineCooked;
    std::filesystem::path    templates;
    std::filesystem::path    examples;
    std::filesystem::path    tool;          ///< The `vkm` launcher.
    std::filesystem::path    server;        ///< The game's server.
    std::filesystem::path    project;       ///< The folder of a packaged game.
    std::vector<TreeProject> treeProjects;
    std::string              module;        ///< The file name of a gameplay module.
    std::string              moduleStamp;
};

const Layout& layout() {
    static const Layout s_layout = [] {
        Layout read;
        const std::filesystem::path folder = Platform::executableDir();
        nlohmann::json said;
        std::error_code ec;
        if (folder.empty() || !std::filesystem::exists(folder / VKM_ENGINE_FILE, ec)) return read;
        if (!readJsonFile(folder / VKM_ENGINE_FILE, said, "engine layout") || !said.is_object()) return read;
        const auto resolve = [&](const std::string& relative) {
            // The path has to end in the folder's own name, which "bin/.." does not.
            std::filesystem::path found = (folder / relative).lexically_normal();
            if (!found.has_filename()) found = found.parent_path();
            return found;
        };
        const auto path = [&](const char* key) {
            const auto it = said.find(key);
            return it != said.end() && it->is_string()
                ? resolve(it->get<std::string>())
                : std::filesystem::path();
        };
        const auto text = [&](const char* key) {
            const auto it = said.find(key);
            return it != said.end() && it->is_string() ? it->get<std::string>() : std::string();
        };
        read.engine       = path("engine");
        read.engineCooked = path("engineCooked");
        read.templates    = path("templates");
        read.examples     = path("examples");
        read.tool         = path("tool");
        read.project      = path("project");
        read.module       = text("module");
        read.moduleStamp  = text("moduleStamp");

        // A program's file name, beside this one.
        const auto hosts = said.find("hosts");
        if (hosts != said.end() && hosts->is_object()) {
            const auto server = hosts->find("server");
            if (server != hosts->end() && server->is_string()) read.server = folder / server->get<std::string>();
        }

        const auto built = said.find("projectModules");
        if (built != said.end() && built->is_object()) {
            for (const auto& entry : built->items()) {
                if (entry.value().is_string()) {
                    read.treeProjects.push_back(
                        {resolve(entry.key()), resolve(entry.value().get<std::string>())}
                    );
                }
            }
        }
        return read;
    }();
    return s_layout;
}

// Empty while no project is open.
std::filesystem::path& projectOverride() {
    static std::filesystem::path s_path;
    return s_path;
}

// Whether Windows takes the name for a device, as it does whatever extension follows.
bool namesDevice(const std::string& name) {
    const std::string stem = lowercase(name.substr(0, name.find('.')));
    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul") return true;
    const std::string port = stem.substr(0, 3);
    return stem.size() == 4 && (port == "com" || port == "lpt") && stem[3] >= '0' && stem[3] <= '9';
}

std::filesystem::path gameFolder(const std::filesystem::path& base, const std::string& game) {
    const std::string name = fileNameOf(game);
    return base.empty() || name.empty() ? std::filesystem::path() : base / name;
}

} // namespace

std::filesystem::path engineRoot() { return layout().engine; }
std::filesystem::path engineCooked() { return layout().engineCooked; }
std::filesystem::path templates() { return layout().templates; }
std::filesystem::path examples() { return layout().examples; }
std::filesystem::path vkmTool() { return layout().tool; }
std::filesystem::path serverProgram() { return layout().server; }
std::filesystem::path packagedGame() { return layout().project; }

void setProjectRoot(const std::filesystem::path& path) {
    // absolute() would turn an empty path into the working directory.
    std::error_code ec;
    projectOverride() = path.empty() ? path : std::filesystem::absolute(path, ec);
}

std::filesystem::path projectRoot() { return projectOverride(); }

std::string fileNameOf(const std::string& title) {
    constexpr std::string_view refused = "<>:\"/\\|?*";
    std::string name;
    for (const char c : title) {
        const bool control = static_cast<unsigned char>(c) < 0x20 || c == 0x7F;
        if (!control && refused.find(c) == std::string_view::npos) name += c;
    }
    const size_t first = name.find_first_not_of(". ");
    if (first == std::string::npos) return {};
    name = name.substr(first, name.find_last_not_of(". ") - first + 1);
    return namesDevice(name) ? "_" + name : name;
}

std::filesystem::path pathOf(const std::string& typed) {
    std::filesystem::path path;
    for (const std::filesystem::path& part : std::filesystem::path(typed)) {
        const std::string name = fileNameOf(part.string());
        if (!name.empty()) path /= name;
    }
    return path;
}

std::filesystem::path playerRoot(const std::string& game) {
    return gameFolder(Platform::userConfigDir(), game);
}

std::filesystem::path playerLogs(const std::string& game) {
    const std::filesystem::path folder = gameFolder(Platform::userStateDir(), game);
    return folder.empty() ? folder : folder / Folder::logs;
}

std::filesystem::path playerFile(const std::string& game, std::string_view name) {
    const std::filesystem::path folder = playerRoot(game);
    return folder.empty() ? folder : folder / std::filesystem::path(name);
}

std::filesystem::path resolveProjectPath(const std::string& path) {
    return resolveProjectPath(projectRoot(), path);
}

std::filesystem::path resolveProjectPath(const std::filesystem::path& root, const std::string& path) {
    const std::filesystem::path given(path);
    if (given.is_absolute()) return given;
    return root.empty() ? root : (root / given).lexically_normal();
}

std::string toProjectRelative(const std::string& path) {
    const std::filesystem::path given = std::filesystem::path(path).lexically_normal();
    if (given.is_relative()) return given.generic_string();
    const std::filesystem::path inside = below(given, projectRoot());
    return (inside.empty() ? given : inside).generic_string();
}

std::filesystem::path below(const std::filesystem::path& path, const std::filesystem::path& folder) {
    const auto left = [](const std::filesystem::path& from, const std::filesystem::path& in) {
        const std::filesystem::path relative = from.lexically_relative(in);
        // Outside when it is on another drive (empty) or begins with a ".." part. "..cache" is inside.
        return relative.empty() || *relative.begin() == ".." ? std::filesystem::path() : relative;
    };
    // As written first: a link in the folder leads out of it, and is still a file of it.
    const std::filesystem::path written = left(path.lexically_normal(), folder.lexically_normal());
    if (!written.empty()) return written;
    std::error_code ec;
    return left(std::filesystem::weakly_canonical(path, ec), std::filesystem::weakly_canonical(folder, ec));
}

std::filesystem::path gameplayModule() {
    const std::filesystem::path root = projectRoot();
    if (root.empty()) return root;
    for (const TreeProject& built : layout().treeProjects) {
        std::error_code ec;
        if (std::filesystem::equivalent(root, built.project, ec)) return built.modules / layout().module;
    }
    return bin() / layout().module;
}

std::filesystem::path moduleStamp(const std::filesystem::path& module) {
    return module.parent_path() / layout().moduleStamp;
}

} // namespace Vkm::Engine::Roots
