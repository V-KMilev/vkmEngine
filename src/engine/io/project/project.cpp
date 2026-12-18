#define VKM_LOG_CATEGORY "IO"

#include "io/project/project.h"

#include <algorithm>
#include <system_error>
#include <tuple>
#include <type_traits>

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

    Project out;
    const std::string folder = normalDirectory(projectRoot).filename().string();
    ReflectJson::fromJson(doc, out, file.string());
    if (out.name.empty()) out.name = folder;
    const uint32_t askedTick = out.tickRate;
    out.tickRate = Config::clampTickRate(askedTick);
    if (out.tickRate != askedTick) {
        LOG_WARNING("Project asks for %u ticks a second; running at %u", askedTick, out.tickRate);
    }
    const uint32_t askedSeats = out.maxPlayers;
    out.maxPlayers = Config::clampSeats(askedSeats);
    if (out.maxPlayers != askedSeats) {
        LOG_WARNING("Project asks for %u seats; serving %u", askedSeats, out.maxPlayers);
    }
    const float askedLag = out.maxLag;
    out.maxLag = std::clamp(askedLag, 0.0f, Config::MAX_LAG);
    if (out.maxLag != askedLag) {
        LOG_WARNING(
            "Project asks to make up for %g s of lag; making up for %g",
            static_cast<double>(askedLag),
            static_cast<double>(out.maxLag)
        );
    }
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

namespace {

// Read the file before a write, so that keys the write does not set are kept. False when it does not parse, because the write would wipe it.
bool readForWrite(const fs::path& file, nlohmann::json& doc) {
    std::error_code ec;
    doc = nlohmann::json::object();
    if (!fs::exists(file, ec)) return true;
    if (readJsonFile(file, doc, "project") && doc.is_object()) return true;
    LOG_ERROR("'%s' does not parse; not written over, so mend it by hand", file.string().c_str());
    return false;
}

nlohmann::json changedFrom(const nlohmann::json& value, const nlohmann::json& defaults) {
    nlohmann::json changed = nlohmann::json::object();
    for (auto it = value.begin(); it != value.end(); ++it) {
        const auto base = defaults.find(it.key());
        if (base != defaults.end() && it->is_object() && base->is_object()) {
            nlohmann::json inner = changedFrom(*it, *base);
            if (!inner.empty()) changed[it.key()] = std::move(inner);
        } else if (base == defaults.end() || *it != *base) {
            changed[it.key()] = *it;
        }
    }
    return changed;
}

} // namespace

bool saveProject(const fs::path& projectRoot, const Project& project) {
    const fs::path file = projectRoot / Project::FILE;
    nlohmann::json doc;
    if (!readForWrite(file, doc)) return false;

    const nlohmann::json fields  = ReflectJson::toJson(project);
    const nlohmann::json changed = changedFrom(fields, ReflectJson::toJson(Project{}));
    for (auto it = fields.begin(); it != fields.end(); ++it) {
        if (changed.contains(it.key())) doc[it.key()] = changed[it.key()];
        else                           doc.erase(it.key());
    }
    if (project.actions.empty()) doc.erase("actions");
    else                         doc["actions"] = actionsToJson(project.actions);

    return writeJsonFile(file, doc, "project");
}

bool isProjectRoot(const fs::path& directory) {
    std::error_code ec;
    return fs::exists(directory / Project::FILE, ec);
}

namespace {

template <typename T>
bool sameFields(const T& a, const T& b) {
    const auto same = [&](const auto& field) {
        const auto& left  = a.*(field.ptr);
        const auto& right = b.*(field.ptr);
        if constexpr (Reflect::IS_REFLECTED<std::decay_t<decltype(left)>>) return sameFields(left, right);
        else return left == right;
    };
    const auto all = [&](const auto&... field) { return (same(field) && ...); };
    return std::apply(all, Reflect::Traits<T>::fields());
}

bool sameActions(const std::vector<InputAction>& a, const std::vector<InputAction>& b) {
    const auto sameBinding = [](const InputBinding& x, const InputBinding& y) {
        return x.control == y.control && x.scale == y.scale;
    };
    const auto sameAction = [&](const InputAction& x, const InputAction& y) {
        const std::vector<InputBinding>& xs = x.bindings;
        const std::vector<InputBinding>& ys = y.bindings;
        return x.name == y.name && std::equal(xs.begin(), xs.end(), ys.begin(), ys.end(), sameBinding);
    };
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), sameAction);
}

} // namespace

bool RenderSettings::operator==(const RenderSettings& other) const {
    return sameFields(*this, other);
}

bool Project::operator==(const Project& other) const {
    return sameFields(*this, other) && sameActions(actions, other.actions);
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
    fs::path dir        = normalDirectory(fs::is_directory(from, ec) ? from : from.parent_path());

    while (!dir.empty()) {
        if (isProjectRoot(dir)) return dir;
        const fs::path parent = dir.parent_path();
        if (parent == dir) break;  // The root of the file system.
        dir = parent;
    }
    return {};
}

} // namespace Vkm::Engine
