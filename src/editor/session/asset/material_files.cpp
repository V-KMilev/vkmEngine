#define VKM_LOG_CATEGORY "EDITOR"

#include "session/asset/material_files.h"

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"

#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "io/asset/material_file.h"
#include "io/json/json_file.h"
#include "io/json/reflect_json.h"
#include "io/list_files.h"
#include "io/project/roots.h"
#include "resource/asset/material_asset.h"
#include "resource/asset_set.h"
#include "resource/resource_manager.h"
#include "session/asset/asset_writes.h"
#include "session/asset/editor_cook.h"

namespace Vkm::Engine {

namespace {

// Collected first, so that a caller can change the materials.
std::vector<MaterialHandle> fileMaterials(const ResourceManager& resources) {
    std::vector<MaterialHandle> materials;
    resources.forEachOfType<MaterialAsset>([&](MaterialHandle handle, const MaterialAsset& material) {
        const std::string& name   = material.name();
        const bool isMaterialFile = !material.isHidden() && AssetName::partOf(name).empty()
            && lowercaseExtension(name) == MATERIAL_EXTENSION;
        if (isMaterialFile) {
            materials.push_back(handle);
        }
    });
    return materials;
}

nlohmann::json documentOf(const MaterialAsset& material, const ResourceManager& resources) {
    nlohmann::json document = materialToJson(material, resources);
    tidyNumbers(document, "Material");
    return document;
}

// The numbers are tidied, so that the same values give the same text.
nlohmann::json valuesOf(const nlohmann::json& document) {
    MaterialAsset values;
    ReflectJson::PlainData quiet;
    quiet.silent = true;  // materialFromJson() says what does not read.
    ReflectJson::loadFields(document, values, quiet);
    nlohmann::json read = ReflectJson::toJson(values);
    if (const auto maps = document.find(MATERIAL_MAPS_KEY); maps != document.end() && maps->is_object()) {
        for (const auto& [slot, name] : maps->items()) {
            if (name.is_string() && !name.get<std::string>().empty()) read[MATERIAL_MAPS_KEY][slot] = name;
        }
    }
    tidyNumbers(read, "Material");
    return read;
}

std::optional<bool> fileMatches(const std::filesystem::path& file, const nlohmann::json& document) {
    std::error_code ec;
    nlohmann::json onDisk;
    if (!std::filesystem::exists(file, ec) || !readMaterialFile(file, onDisk)) return std::nullopt;
    try {
        return valuesOf(onDisk).dump() == valuesOf(document).dump();
    } catch (const nlohmann::json::exception&) {
        return std::nullopt;
    }
}

} // namespace

bool writeMaterialFiles(ResourceManager& resources, const AssetSet* only, std::vector<FileLeft>& left) {
    bool written = true;
    for (const MaterialHandle handle : fileMaterials(resources)) {
        if (only && !only->has(handle)) continue;
        const MaterialAsset& material = resources.get(handle);
        const nlohmann::json document = documentOf(material, resources);
        const std::filesystem::path file = Roots::resolveProjectPath(material.name());
        const FileState state = fileStateOf(material, fileMatches(file, document));
        if (state == FileState::Same) continue;
        if (state != FileState::Behind) {
            left.push_back({material.name(), state});
            continue;
        }
        if (!writeMaterialFile(file, document)) {
            written = false;
            continue;
        }
        cookWritten(resources, material.name());
        resources.markRead(handle);
    }
    return written;
}

bool writeMaterialCopies(
    const ResourceManager& resources,
    const std::filesystem::path& dir,
    std::map<std::string, uint64_t>& unsaved
) {
    bool kept = true;
    for (const MaterialHandle handle : fileMaterials(resources)) {
        const MaterialAsset& material  = resources.get(handle);
        const nlohmann::json document  = documentOf(material, resources);
        const std::optional<bool> same = fileMatches(Roots::resolveProjectPath(material.name()), document);
        if (fileStateOf(material, same) == FileState::Same) continue;
        unsaved[material.name()] = material.cooked();
        kept = writeMaterialFile(dir / material.name(), document) && kept;
    }
    return kept;
}

bool readMaterialCopy(
    ResourceManager& resources,
    const std::string& name,
    const std::filesystem::path& copy
) {
    nlohmann::json document;
    if (!readMaterialFile(copy, document)) {
        LOG_ERROR("Material '%s' is not brought back: its kept copy does not read", name.c_str());
        return false;
    }
    const MaterialHandle handle = loadAsset<MaterialAsset>(name, resources);
    if (!handle) {
        LOG_ERROR("Material '%s' is not brought back: no file serves its name", name.c_str());
        return false;
    }
    std::array<TextureHandle, MATERIAL_MAP_COUNT> maps{};
    const auto named = materialMaps(document);
    for (size_t i = 0; i < maps.size(); ++i) {
        if (!named[i].first.empty()) maps[i] = loadTexture(named[i].first, named[i].second, resources);
    }
    MaterialAsset kept = materialFromJson(document, name, maps, resources);
    resources.swapValue(handle, kept);
    return true;
}

} // namespace Vkm::Engine
