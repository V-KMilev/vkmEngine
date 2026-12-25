#define VKM_LOG_CATEGORY "EDITOR"

#include "editor_settings.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <string>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"

#include "base/fnv1a.h"
#include "core/host_chrome.h"
#include "base/reflect/reflect.h"
#include "editor_state.h"
#include "input/input_binding.h"
#include "io/json/json_file.h"
#include "io/json/json_number.h"
#include "io/project/roots.h"
#include "io/json/reflect_json.h"
#include "vkm_platform/process/this_process.h"

VKM_REFLECT_BEGIN(::Vkm::Engine::HostChrome::Display)
    VKM_F(mode)
    VKM_F(gridAxisX)
    VKM_F(gridAxisY)
    VKM_F(gridAxisZ)
VKM_REFLECT_END()

namespace Vkm::Engine::EditorSettings {

namespace {
using nlohmann::json;

// Raise a version when an older file would be read with another meaning.
constexpr int FILE_VERSION      = 7;  ///< projects/<hash>.json.
constexpr int USER_FILE_VERSION = 4;  ///< editor_user.json.

// The key is written by name, and not as its enum value.
json keybindToJson(const KeyBind& k) {
    return json{ {"key", std::string(Platform::name(k.key))}, {"mods", k.mods} };
}

// An unknown word keeps the default key.
void keybindFromJson(const json& j, KeyBind& k) {
    if (const auto key = Platform::keyNamed(j.value("key", std::string{}))) k.key = *key;
    k.mods = numberAt<uint8_t>(j, "mods", 0);
}

// The names in folder().
constexpr const char* USER_FILE       = "editor_user.json";
constexpr const char* LAYOUT_FILE     = "imgui.ini";         ///< ImGui's dock layout.
constexpr const char* PROJECTS_FOLDER = "projects";
constexpr const char* RECOVERY_FOLDER = "recovery";

std::filesystem::path inFolder(const char* name) {
    const std::filesystem::path kept = folder();
    return kept.empty() ? kept : kept / name;
}

std::filesystem::path userPath() {
    return inFolder(USER_FILE);
}

// A file of another version is refused, because its fields may have had another meaning.
bool readVersioned(const std::filesystem::path& file, const char* label, int version, json& out) {
    std::error_code missing;
    if (!std::filesystem::exists(file, missing)) return false;
    json read;
    if (!readJsonFile(file, read, label)) return false;
    int found = 0;
    try {
        found = read.is_object() ? numberAt<int>(read, "version", 0) : 0;
    } catch (const json::exception&) {
        found = 0;
    }
    if (found != version) {
        LOG_WARNING("%s is version %d, this editor reads %d; using defaults", label, found, version);
        return false;
    }
    out = std::move(read);
    return true;
}

// A settings file can be edited by hand. A field whose min equals its max has no bounds.
template <typename T>
void clampToRanges(T& value) {
    const auto clampField = [](auto& member, float lo, float hi) {
        using M = std::decay_t<decltype(member)>;
        if constexpr (Reflect::IS_REFLECTED<M>) {
            clampToRanges(member);
        } else if constexpr (std::is_arithmetic_v<M> && !std::is_same_v<M, bool>) {
            if (lo < hi) member = static_cast<M>(std::clamp(static_cast<float>(member), lo, hi));
        }
    };
    std::apply(
        [&](const auto&... field) { (clampField(value.*(field.ptr), field.min, field.max), ...); },
        Reflect::Traits<T>::fields()
    );
}

std::filesystem::path projectFile() {
    return pathFor(Roots::projectRoot());
}

const json& objectAt(const json& j, const char* key) {
    static const json s_none = json::object();
    const auto found = j.find(key);
    return found != j.end() && found->is_object() ? *found : s_none;
}

template <typename E>
void readEnum(const json& j, const char* key, E& value) {
    const auto found = j.find(key);
    if (found != j.end() && found->is_string()) ReflectJson::leafFromJson(*found, value);
}

void readNames(const json& j, const char* key, std::vector<std::string>& names, size_t keep) {
    const auto found = j.find(key);
    if (found == j.end() || !found->is_array()) return;
    for (const json& name : *found) {
        if (name.is_string() && names.size() < keep) names.push_back(name.get<std::string>());
    }
}

} // namespace

void loadUser(Person& person) {
    json j;
    if (!readVersioned(userPath(), "Per-user editor settings", USER_FILE_VERSION, j)) return;

    const json& prefs = objectAt(j, "preferences");
    ReflectJson::fromJson(prefs, person.prefs, userPath().string());
    clampToRanges(person.prefs);
    const json& binds = objectAt(prefs, "keybinds");
    for (const KeybindEntry& e : KEYBINDS) {
        if (!binds.contains(e.jsonName)) continue;
        try {
            keybindFromJson(binds[e.jsonName], person.prefs.keybinds.*e.field);
        } catch (const nlohmann::json::exception&) {
            LOG_WARNING("Keybind '%s' is not a key and modifiers; keeping its default", e.jsonName);
        }
    }

    ReflectJson::fromJson(objectAt(j, "panels"), person.panels, userPath().string());
    readEnum(j, "tool", person.tool);
    readEnum(j, "gizmoMode", person.gizmoMode);
    readNames(j, "recentProjects", person.recentProjects, MAX_RECENT_ENTRIES);
    readNames(j, "recentCreated", person.recentCreated, RECENT_CREATED);
}

bool saveUser(const Person& person) {
    json prefs = ReflectJson::toJson(person.prefs);
    json binds;
    for (const KeybindEntry& e : KEYBINDS) binds[e.jsonName] = keybindToJson(person.prefs.keybinds.*e.field);
    prefs["keybinds"] = std::move(binds);

    json j;
    j["version"]        = USER_FILE_VERSION;
    j["panels"]         = ReflectJson::toJson(person.panels);
    j["tool"]           = ReflectJson::leafToJson(person.tool);
    j["gizmoMode"]      = ReflectJson::leafToJson(person.gizmoMode);
    j["recentProjects"] = person.recentProjects;
    j["recentCreated"]  = person.recentCreated;
    j["preferences"]    = std::move(prefs);
    return !userPath().empty() && writeJsonFile(userPath(), j, "Per-user editor settings");
}

std::filesystem::path folder() {
    static const std::filesystem::path s_folder = [] {
        const std::filesystem::path base = Platform::userConfigDir();
        std::error_code ec;
        if (!base.empty()) std::filesystem::create_directories(base / VKM_ENGINE_NAME, ec);
        if (base.empty() || ec) {
            LOG_WARNING(
                "No folder for the editor's files of this person: the preferences, the layout, the recent "
                "projects and the crash copies are not kept"
            );
            return std::filesystem::path();
        }
        return base / VKM_ENGINE_NAME;
    }();
    return s_folder;
}

std::filesystem::path layoutFile() {
    return inFolder(LAYOUT_FILE);
}

std::filesystem::path recoveryFolder() {
    return inFolder(RECOVERY_FOLDER);
}

std::string fileFor(const std::filesystem::path& place) {
    // "proj/" and "proj" give the same file.
    std::error_code ec;
    std::filesystem::path whole = std::filesystem::absolute(place, ec).lexically_normal();
    if (!whole.has_filename()) whole = whole.parent_path();
    const unsigned long long hash = fnv1a64(whole.generic_string());
    char file[32];
    std::snprintf(file, sizeof(file), "%016llx.json", hash);
    return file;
}

std::filesystem::path pathFor(const std::filesystem::path& projectRoot) {
    const std::filesystem::path projects = inFolder(PROJECTS_FOLDER);
    return projects.empty() ? projects : projects / fileFor(projectRoot);
}

bool load(ProjectView& view) {
    json j;
    if (!readVersioned(projectFile(), "Editor settings", FILE_VERSION, j)) return false;

    ReflectJson::fromJson(objectAt(j, "display"), view.display, projectFile().string());
    ReflectJson::fromJson(objectAt(j, "gizmos"), view.gizmos, projectFile().string());
    const auto hidden = j.find("hiddenGrid");
    if (hidden != j.end() && fitsIn<int>(*hidden)) view.hiddenGrid = hidden->get<int>();

    // The paths are relative to the project, so the list still works when the project moves.
    if (j.contains("recentScenes") && j["recentScenes"].is_array()) {
        for (const auto& p : j["recentScenes"]) {
            if (!p.is_string()) continue;
            std::string scenePath = Roots::resolveProjectPath(p.get<std::string>()).string();
            std::error_code existsEc;
            if (!std::filesystem::exists(scenePath, existsEc)) continue;
            view.recentScenes.push_back(std::move(scenePath));
            if (view.recentScenes.size() >= MAX_RECENT_ENTRIES) break;
        }
    }

    for (const auto& [scene, seen] : objectAt(j, "sceneViews").items()) {
        std::error_code existsEc;
        if (!std::filesystem::exists(Roots::resolveProjectPath(scene), existsEc)) continue;
        EditorViewpoint read;
        ReflectJson::fromJson(seen, read, projectFile().string());
        clampToRanges(read);
        view.sceneViews[scene] = read;
    }
    return true;
}

bool save(const EditorState& state) {
    json j;
    const ProjectView& view = state.project;
    j["version"]    = FILE_VERSION;
    j["display"]    = ReflectJson::toJson(view.display);
    j["hiddenGrid"] = view.hiddenGrid;
    j["gizmos"]     = ReflectJson::toJson(view.gizmos);

    json recents = json::array();
    for (const std::string& scenePath : view.recentScenes) {
        recents.push_back(Roots::toProjectRelative(scenePath));
    }
    j["recentScenes"] = std::move(recents);

    json views = json::object();
    for (const auto& [scenePath, seen] : view.sceneViews) views[scenePath] = ReflectJson::toJson(seen);
    j["sceneViews"] = std::move(views);

    const bool user    = saveUser(state.person);
    const bool project = !projectFile().empty() && writeJsonFile(projectFile(), j, "Editor settings");
    return user && project;
}

} // namespace Vkm::Engine::EditorSettings
