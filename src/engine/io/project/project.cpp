#define VKM_LOG_CATEGORY "IO"

#include "io/project/project.h"

#include <algorithm>
#include <set>
#include <system_error>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"

#include "io/json/json_file.h"
#include "io/project/actions_json.h"
#include "io/json/reflect_json.h"

namespace fs = std::filesystem;

namespace Vkm::Engine {

namespace {

// Ending in the directory's own name, which "proj/" and "proj/." do not.
fs::path normalDirectory(const fs::path& dir) {
    std::error_code ec;
    fs::path normal = fs::absolute(dir, ec).lexically_normal();
    if (ec) normal = dir.lexically_normal();
    if (!normal.has_filename()) normal = normal.parent_path();
    return normal;
}

// A mistyped key leaves its setting at the default, which nothing else would tell.
void warnUnread(const nlohmann::json& doc, const std::string& file) {
    std::set<std::string> unread;
    ReflectJson::unreadKeys(doc, ReflectJson::shapeOf<Project>(ReflectJson::PlainData{}), "", unread);
    unread.erase("actions");  // Read by actionsFromJson.
    for (const std::string& key : unread) {
        LOG_WARNING("%s: '%s' is no key that this engine reads", file.c_str(), key.c_str());
    }
}

Project inRange(Project project) {
    project.tickRate   = Config::clampTickRate(project.tickRate);
    project.maxPlayers = Config::clampSeats(project.maxPlayers);
    project.maxLag     = std::clamp(project.maxLag, 0.0f, Config::MAX_LAG);
    return project;
}

void warnOutOfRange(const Project& asked, const Project& given) {
    if (given.tickRate != asked.tickRate) {
        LOG_WARNING("Project asks for %u ticks a second; running at %u", asked.tickRate, given.tickRate);
    }
    if (given.maxPlayers != asked.maxPlayers) {
        LOG_WARNING("Project asks for %u seats; serving %u", asked.maxPlayers, given.maxPlayers);
    }
    if (given.maxLag != asked.maxLag) {
        LOG_WARNING(
            "Project asks to make up for %g s of lag; making up for %g",
            static_cast<double>(asked.maxLag),
            static_cast<double>(given.maxLag)
        );
    }
}

} // namespace

std::optional<Project> loadProject(const fs::path& projectRoot) {
    const fs::path file = projectRoot / Project::FILE;
    std::error_code ec;
    if (!fs::exists(file, ec)) {
        LOG_INFO("No %s in '%s'", Project::FILE, projectRoot.string().c_str());
        return std::nullopt;
    }

    nlohmann::json doc;
    if (!readJsonFile(file, doc, "project")) return std::nullopt;

    Project asked;
    ReflectJson::fromJson(doc, asked, file.string());
    warnUnread(doc, file.string());
    Project out = inRange(asked);
    warnOutOfRange(asked, out);
    if (out.name.empty()) out.name = normalDirectory(projectRoot).filename().string();
    if (doc.contains("actions")) out.actions = actionsFromJson(doc["actions"]);

    if (out.engineVersion.empty()) {
        LOG_INFO("Project '%s' (engine version unrecorded)", out.name.c_str());
    } else if (compatibleEngine(out.engineVersion)) {
        LOG_INFO("Project '%s' (engine %s)", out.name.c_str(), out.engineVersion.c_str());
    } else {
        LOG_WARNING(
            "Project '%s' was authored against engine %s; this is %s",
            out.name.c_str(),
            out.engineVersion.c_str(),
            VKM_ENGINE_VERSION
        );
    }
    return out;
}

nlohmann::json projectToJson(const Project& project) {
    nlohmann::json doc = ReflectJson::toJson(project);
    doc["actions"] = actionsToJson(project.actions);
    return doc;
}

namespace {

// As loadProject() reads it, which has given the warnings. A missing name stays missing, so that a save writes the one that the project got from its folder.
Project readAgain(const nlohmann::json& doc) {
    Project project;
    ReflectJson::fromJsonAgain(doc, project);
    if (const auto actions = doc.find("actions"); actions != doc.end()) project.actions = readableActions(*actions);
    return inRange(project);
}

// What reads as it should already is left as written, with all that this engine does not read beside it.
void writeChanges(
    nlohmann::json& doc,
    const nlohmann::json& read,
    const nlohmann::json& wanted,
    const nlohmann::json& defaults
) {
    for (const auto& [key, value] : wanted.items()) {
        const auto held = read.find(key);
        if (held != read.end() && *held == value) continue;
        const auto usual = defaults.find(key);
        if (value.is_object()) {
            nlohmann::json& block = doc[key];
            if (!block.is_object()) block = nlohmann::json::object();
            writeChanges(block, *held, value, *usual);
            if (block.empty()) doc.erase(key);
        } else if (usual != defaults.end() && *usual == value) {
            doc.erase(key);
        } else {
            doc[key] = value;
        }
    }
    // Of all that is read, only an action can be gone.
    for (const auto& item : read.items()) {
        if (!wanted.contains(item.key())) doc.erase(item.key());
    }
}

} // namespace

bool saveProject(const fs::path& projectRoot, const Project& project) {
    const fs::path file = projectRoot / Project::FILE;
    nlohmann::json doc;
    if (!readForWrite(file, doc, "project")) return false;
    writeChanges(doc, projectToJson(readAgain(doc)), projectToJson(project), projectToJson(Project{}));
    return writeJsonFile(file, doc, "project");
}

bool updateProject(const fs::path& projectRoot, const std::string& name) {
    const fs::path file = projectRoot / Project::FILE;
    nlohmann::json doc;
    if (!readForWrite(file, doc, "project")) return false;

    doc["engineVersion"] = VKM_ENGINE_VERSION;
    if (!name.empty()) {
        doc["name"] = name;
        doc.erase("playerFolder");
    }
    return writeJsonFile(file, doc, "project");
}

bool isProjectRoot(const fs::path& directory) {
    std::error_code ec;
    return fs::exists(directory / Project::FILE, ec);
}

const std::string& LoadingScreen::pictureFor(const std::string& scene) const {
    if (scene.empty()) return picture;
    const auto plain = [](const std::string& path) {
        return fs::path(path).lexically_normal().generic_string();
    };
    const std::string wanted = plain(scene);
    for (const ScenePicture& own : scenes) {
        if (plain(own.scene) == wanted) return own.picture;
    }
    return picture;
}

bool RenderSettings::operator==(const RenderSettings& other) const {
    return Reflect::same(*this, other);
}

bool Project::operator==(const Project& other) const {
    return Reflect::same(*this, other) && actions == other.actions;
}

bool compatibleEngine(const std::string& engineVersion) {
    if (engineVersion.empty()) return true;
    // Up to the second dot: "1.0" for "1.0.3".
    const auto release = [](const std::string& version) {
        const size_t first = version.find('.');
        return first == std::string::npos ? version : version.substr(0, version.find('.', first + 1));
    };
    return release(engineVersion) == release(VKM_ENGINE_VERSION);
}

fs::path findProjectRoot(const fs::path& start) {
    // An empty path made absolute is the working directory.
    if (start.empty()) return {};

    // Absolute first, because the name of a file alone has no parent.
    std::error_code ec;
    const fs::path from = fs::absolute(start, ec);
    // Not the project around it: the path is mistyped, and that project is another one than was asked for.
    if (!fs::exists(from, ec)) return {};
    fs::path dir = normalDirectory(fs::is_directory(from, ec) ? from : from.parent_path());

    while (!dir.empty()) {
        if (isProjectRoot(dir)) return dir;
        const fs::path parent = dir.parent_path();
        if (parent == dir) break;  // The root of the file system.
        dir = parent;
    }
    return {};
}

} // namespace Vkm::Engine
