#define VKM_LOG_CATEGORY "EDITOR"

#include "session/scene_recovery.h"

#include <algorithm>
#include <optional>
#include <system_error>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"
#include "vkm_platform/process/file_lock.h"
#include "vkm_platform/process/file_remove.h"

#include "base/free_name.h"
#include "editor_settings.h"
#include "io/asset/asset_folder.h"
#include "io/json/json_file.h"
#include "io/json/reflect_json.h"
#include "io/list_files.h"
#include "io/project/actions_json.h"
#include "io/project/roots.h"
#include "session/asset/asset_writes.h"
#include "undo/settings_edit_command.h"

namespace Vkm::Engine::SceneRecovery {

namespace fs = std::filesystem;

namespace {

constexpr const char* SOURCE_EXTENSION = ".source";  ///< Added to a copy's name, for the file of its Source.

bool sameBytes(const fs::path& a, const fs::path& b) {
    const std::optional<FileStamp> first  = FileStamp::of(a);
    const std::optional<FileStamp> second = FileStamp::of(b);
    return first && second && first->size == second->size && first->hash == second->hash;
}

fs::path sourceOf(const fs::path& copy) {
    return fs::path(copy).concat(SOURCE_EXTENSION);
}

fs::path lockOf(const fs::path& copy) {
    return fs::path(copy).concat(".lock");
}

// Every name of a scene's copies starts with the same hash.
bool isOneOf(const fs::path& copy, const fs::path& first) {
    return copy.extension() == first.extension() && copy.stem().string().rfind(first.stem().string(), 0) == 0;
}

fs::file_time_type writtenAt(const fs::path& file) {
    std::error_code ec;
    const fs::file_time_type at = fs::last_write_time(file, ec);
    return ec ? fs::file_time_type::min() : at;
}

nlohmann::json settingsToJson(const Project& project) {
    nlohmann::json doc = ReflectJson::toJson(project);
    doc["actions"] = actionsToJson(project.actions);
    return doc;
}

Project settingsFromJson(const nlohmann::json& doc, const fs::path& file) {
    Project project;
    ReflectJson::fromJson(doc, project, file.string());
    project.actions = actionsFromJson(doc.at("actions"));
    return project;
}

} // namespace

fs::path pathFor(const fs::path& dir, const fs::path& projectRoot, const std::string& scenePath) {
    const fs::path named = scenePath.empty() ? projectRoot / "(untitled)" : fs::path(scenePath);
    return dir / EditorSettings::fileFor(named);
}

fs::path freePath(const fs::path& first) {
    const auto named = [&](const std::string& stem) {
        return fs::path(first).replace_filename(stem).concat(first.extension().string());
    };
    return named(firstFreeName(first.stem().string(), [&](const std::string& stem) {
        std::error_code ec;
        return fs::exists(named(stem), ec);
    }));
}

std::vector<fs::path> copiesOf(const fs::path& first) {
    std::vector<fs::path> copies = listFiles(first.parent_path(), Walk::Folder).value_or(std::vector<fs::path>{});
    const auto other = [&](const fs::path& file) { return !isOneOf(file, first); };
    copies.erase(std::remove_if(copies.begin(), copies.end(), other), copies.end());
    std::sort(copies.begin(), copies.end(), [](const fs::path& a, const fs::path& b) {
        return writtenAt(a) > writtenAt(b);
    });
    return copies;
}

Platform::FileLock claim(const fs::path& copy) {
    return Platform::FileLock(lockOf(copy));
}

fs::path terrainsOf(const fs::path& copy) {
    return fs::path(copy).concat(".terrains");
}

bool isUnsaved(const fs::path& copy, const std::string& scenePath, const Project& project) {
    std::error_code ec;
    if (!fs::exists(copy, ec)) return false;
    if (scenePath.empty() || !sameBytes(copy, scenePath)) return true;
    const Source source = readSource(copy);
    if (withEdit(project, source.saved, source.edited) != project) return true;
    const fs::path assets = terrainsOf(copy);
    const std::optional<std::vector<fs::path>> files = listFiles(assets, Walk::Tree);
    return !files || std::any_of(files->begin(), files->end(), [&](const fs::path& file) {
        const std::string name = file.lexically_relative(assets).generic_string();
        return !sameBytes(file, Roots::resolveProjectPath(name));
    });
}

void writeSource(const fs::path& copy, const Source& source) {
    nlohmann::json doc{{"scene", source.scene}, {"hash", source.fileHash}, {"assets", source.assets}};
    if (source.edited != source.saved) {
        doc["settings"] = {{"saved", settingsToJson(source.saved)}, {"edited", settingsToJson(source.edited)}};
    }
    writeJsonFile(sourceOf(copy), doc, "The source of a kept copy");
}

Source readSource(const fs::path& copy) {
    const fs::path file = sourceOf(copy);
    nlohmann::json doc;
    if (!readJsonFile(file, doc, "The source of a kept copy")) return {};
    try {
        Source source;
        source.scene    = doc.at("scene").get<std::string>();
        source.fileHash = doc.at("hash").get<uint64_t>();
        source.assets   = doc.at("assets").get<std::map<std::string, uint64_t>>();
        if (const auto settings = doc.find("settings"); settings != doc.end()) {
            source.saved  = settingsFromJson(settings->at("saved"), file);
            source.edited = settingsFromJson(settings->at("edited"), file);
        }
        return source;
    } catch (const nlohmann::json::exception& e) {
        LOG_WARNING("What %s was made from does not read: %s", copy.string().c_str(), e.what());
        return {};
    }
}

std::vector<std::string> changedSince(const Source& source) {
    std::vector<std::string> changed;
    const uint64_t scene = source.scene.empty() ? 0 : hashNow(Roots::resolveProjectPath(source.scene));
    if (scene != 0 && source.fileHash != 0 && scene != source.fileHash) changed.push_back(source.scene);
    for (const auto& [name, cooked] : source.assets) {
        std::error_code ec;
        const bool there = fs::exists(Roots::resolveProjectPath(name), ec);
        if (there && cooked != 0 && !fileIsAsRead(name, cooked)) changed.push_back(name);
    }
    return changed;
}

std::set<std::string> scenesWithCopy(const fs::path& dir) {
    std::set<std::string> scenes;
    for (const fs::path& file : listFiles(dir, Walk::Folder).value_or(std::vector<fs::path>{})) {
        if (file.extension() != SOURCE_EXTENSION) continue;
        const fs::path copy    = fs::path(file).replace_extension();
        const std::string name = readSource(copy).scene;
        if (name.empty() || fs::path(name).is_absolute()) continue;
        const std::string scene = Roots::resolveProjectPath(name).string();
        // The copy belongs to another project.
        if (!isOneOf(copy, pathFor(dir, Roots::projectRoot(), scene))) continue;
        std::error_code ec;
        if (fs::exists(copy, ec)) scenes.insert(scene);
    }
    return scenes;
}

void discard(const fs::path& copy) {
    if (copy.empty()) return;
    const fs::path assets = terrainsOf(copy);
    std::vector<fs::path> gone = listFiles(assets, Walk::Tree).value_or(std::vector<fs::path>{});
    gone.insert(gone.end(), {copy, sourceOf(copy), lockOf(copy)});
    std::error_code ec;
    for (const fs::path& file : gone) {
        Platform::removeFile(file, ec);
        if (ec) LOG_WARNING("Could not remove %s: %s", file.string().c_str(), ec.message().c_str());
    }
    fs::remove_all(assets, ec);
    if (ec) LOG_WARNING("Could not remove %s: %s", assets.string().c_str(), ec.message().c_str());
}

} // namespace Vkm::Engine::SceneRecovery
