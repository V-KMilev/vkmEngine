#define VKM_LOG_CATEGORY "COOK"

#include "cook/import_settings.h"

#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"
#include "vkm_platform/process/file_remove.h"

#include "debug/error/engine_error_log.h"
#include "io/asset/asset_names.h"
#include "io/json/json_file.h"
#include "io/json/json_number.h"

namespace Vkm::Engine {

namespace {

struct WrapName {
    TextureWrapMode mode;
    const char*     name;
};
constexpr WrapName WRAP_NAMES[] = {
    {TextureWrapMode::Repeat,         "repeat"},
    {TextureWrapMode::MirroredRepeat, "mirror"},
    {TextureWrapMode::ClampToEdge,    "clamp"},
    {TextureWrapMode::ClampToBorder,  "border"},
};
static_assert(
    std::size(WRAP_NAMES) == static_cast<size_t>(TextureWrapMode::Count),
    "a wrap mode has no name"
);

constexpr const char* WRAP     = "wrap";
constexpr const char* FILTER   = "filter";
constexpr const char* MIPS     = "mips";
constexpr const char* COMPRESS = "compress";
constexpr const char* LODS     = "lods";
constexpr const char* CLIPS    = "clips";
constexpr const char* RIG      = "rig";
constexpr const char* MARKERS  = "markers";
constexpr const char* NAME     = "name";
constexpr const char* TIME     = "time";
constexpr const char* NEAREST  = "nearest";

void refuse(const std::string& file, const std::string& what) {
    if (file.empty()) return;
    reportError("Asset", AssetName::settingsOf(file), what + "; read as its default");
}

TextureWrapMode wrapFrom(const nlohmann::json& value, const std::string& file) {
    if (value.is_string()) {
        for (const WrapName& each : WRAP_NAMES) {
            if (value.get<std::string>() == each.name) return each.mode;
        }
    }
    refuse(file, "its wrap " + value.dump() + " is none of repeat, mirror, clamp, border");
    return TextureWrapMode::Repeat;
}

const char* wrapName(TextureWrapMode mode) {
    for (const WrapName& each : WRAP_NAMES) {
        if (each.mode == mode) return each.name;
    }
    return "";
}

std::vector<float> sharesFrom(const nlohmann::json& value, const std::string& file, const std::string& part) {
    std::vector<float> shares;
    if (value.is_array()) {
        for (const nlohmann::json& share : value) {
            if (!fitsIn<float>(share) || share.get<float>() <= 0.0f || share.get<float>() >= 1.0f) break;
            shares.push_back(share.get<float>());
        }
        if (shares.size() == value.size()) return shares;
    }
    refuse(file, "the levels of " + part + " " + value.dump() + " are not shares between 0 and 1");
    return {};
}

std::vector<ClipMarker> markersFrom(
    const nlohmann::json& value,
    const std::string& file,
    const std::string& part
) {
    std::vector<ClipMarker> markers;
    if (!value.is_array()) {
        refuse(file, "the markers of " + part + " are " + value.dump() + ", not a list");
        return markers;
    }
    for (const nlohmann::json& marker : value) {
        const auto name = marker.find(NAME);
        const auto time = marker.find(TIME);
        if (!marker.is_object() || name == marker.end() || !name->is_string() || time == marker.end()
            || !fitsIn<float>(*time)) {
            refuse(file, "a marker of " + part + " is " + marker.dump() + ", not a name and a time");
            continue;
        }
        markers.push_back({name->get<std::string>(), time->get<float>()});
    }
    return markers;
}

ImportSettings::Clip clipFrom(const nlohmann::json& value, const std::string& file, const std::string& part) {
    ImportSettings::Clip clip;
    if (!value.is_object()) {
        refuse(file, "clip " + part + " is " + value.dump() + ", not an object");
        return clip;
    }
    for (const auto& [key, setting] : value.items()) {
        if (key == RIG) {
            if (setting.is_string()) clip.rig = setting.get<std::string>();
            else                     refuse(file, "the rig of " + part + " is " + setting.dump() + ", not a name");
        } else if (key == MARKERS) {
            clip.markers = markersFrom(setting, file, part);
        } else {
            refuse(file, "'" + key + "' of " + part + " is no setting");
        }
    }
    return clip;
}

} // namespace

ImportSettings ImportSettings::of(const std::filesystem::path& file, bool said) {
    const std::filesystem::path path = file.string() + std::string(IMPORT_EXTENSION);
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return {};
    if (!said) {
        std::ifstream in(path);
        const nlohmann::json json = nlohmann::json::parse(in, nullptr, false);
        return json.is_discarded() ? ImportSettings{} : fromJson(json, {});
    }
    nlohmann::json json;
    if (!readJsonFile(path, json, "Import settings")) return {};
    return fromJson(json, file.generic_string());
}

ImportSettings ImportSettings::fromJson(const nlohmann::json& json, const std::string& file) {
    ImportSettings settings;
    if (!json.is_object()) {
        refuse(file, "it is no JSON object");
        return settings;
    }
    for (const auto& [key, value] : json.items()) {
        if (key == WRAP) {
            settings.wrap = wrapFrom(value, file);
        } else if (key == FILTER) {
            if (value == NEAREST) settings.filter = TextureFilterOverride::Nearest;
            else                  refuse(file, "its filter " + value.dump() + " is not nearest");
        } else if (key == MIPS) {
            if (value.is_boolean()) settings.mips = value.get<bool>();
            else                    refuse(file, "its mips " + value.dump() + " is not true or false");
        } else if (key == COMPRESS) {
            if (value.is_boolean()) settings.compress = value.get<bool>();
            else                    refuse(file, "its compress " + value.dump() + " is not true or false");
        } else if (key == LODS || key == CLIPS) {
            if (!value.is_object()) {
                refuse(file, "its " + key + " " + value.dump() + " is not an object of parts");
                continue;
            }
            for (const auto& [part, setting] : value.items()) {
                if (key == CLIPS) {
                    settings.clips[part] = clipFrom(setting, file, part);
                    continue;
                }
                std::vector<float> read = sharesFrom(setting, file, part);
                if (!read.empty()) settings.lods[part] = std::move(read);
            }
        } else {
            refuse(file, "'" + key + "' is no setting");
        }
    }
    return settings;
}

nlohmann::json ImportSettings::toJson() const {
    const ImportSettings defaults;
    nlohmann::json json = nlohmann::json::object();
    if (wrap != defaults.wrap) json[WRAP] = wrapName(wrap);
    if (filter == TextureFilterOverride::Nearest) json[FILTER] = NEAREST;
    if (mips != defaults.mips) json[MIPS] = mips;
    if (compress != defaults.compress) json[COMPRESS] = compress;
    for (const auto& [part, shares] : lods) {
        if (!shares.empty()) json[LODS][part] = shares;
    }
    for (const auto& [part, clip] : clips) {
        nlohmann::json written = nlohmann::json::object();
        if (!clip.rig.empty()) written[RIG] = clip.rig;
        for (const ClipMarker& marker : clip.markers) {
            written[MARKERS].push_back({{NAME, marker.name}, {TIME, marker.time}});
        }
        if (!written.empty()) json[CLIPS][part] = std::move(written);
    }
    return json;
}

bool ImportSettings::writeFor(const std::filesystem::path& file) const {
    const std::filesystem::path path = file.string() + std::string(IMPORT_EXTENSION);
    nlohmann::json held;
    if (!readForWrite(path, held, "Import settings")) return false;
    nlohmann::json json = toJson();
    if (json.empty()) {
        std::error_code ec;
        Platform::removeFile(path, ec);
        if (ec) LOG_ERROR("Could not remove '%s': %s", path.string().c_str(), ec.message().c_str());
        return !ec;
    }
    return writeJsonFile(path, json, "Import settings");
}

} // namespace Vkm::Engine
