#define VKM_LOG_CATEGORY "IMPORT"

#include "import/material_import.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"

#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "io/asset/material_file.h"
#include "io/json/reflect_json.h"
#include "io/list_files.h"
#include "io/project/roots.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

namespace {

struct FolderMaps {
    std::string albedo;
    std::string normal;
    std::string metallic;
    std::string roughness;
    std::string orm;                ///< Occlusion in R, roughness in G and metallic in B.
    std::string metallicRoughness;  ///< As in glTF: roughness in G and metallic in B. Its R has no meaning.
    std::string ao;
    std::string emission;
};

struct MapWord {
    std::string_view          word;
    std::string FolderMaps::* map;       ///< Null for an image that no material reads.
    const char*               why = "";  ///< Why none does.
};

constexpr const char* NO_SLOT = "a material has no such map";
constexpr const char* FOR_DX  = "a normal map for DirectX, whose green points the other way";
constexpr const char* RMA     = "packed as RMA; repack it as ORM, or split its channels";

// Of two images for one map, the one with the earlier word is taken.
constexpr MapWord MAP_WORDS[] = {
    {"color",                        &FolderMaps::albedo},
    {"albedo",                       &FolderMaps::albedo},
    {"diffuse",                      &FolderMaps::albedo},
    {"diff",                         &FolderMaps::albedo},
    {"normal",                       &FolderMaps::normal},
    {"norm",                         &FolderMaps::normal},
    {"nor",                          &FolderMaps::normal},
    {"metallic",                     &FolderMaps::metallic},
    {"metalness",                    &FolderMaps::metallic},
    {"metal",                        &FolderMaps::metallic},
    {"roughness",                    &FolderMaps::roughness},
    {"rough",                        &FolderMaps::roughness},
    {"orm",                          &FolderMaps::orm},
    {"arm",                          &FolderMaps::orm},
    {"occlusionroughnessmetallic",   &FolderMaps::orm},
    {"occlusion_roughness_metallic", &FolderMaps::orm},
    {"metallicroughness",            &FolderMaps::metallicRoughness},
    {"metallic_roughness",           &FolderMaps::metallicRoughness},
    {"ao",                           &FolderMaps::ao},
    {"occlusion",                    &FolderMaps::ao},
    {"emission",                     &FolderMaps::emission},
    {"emissive",                     &FolderMaps::emission},
    {"emit",                         &FolderMaps::emission},
    {"glow",                         &FolderMaps::emission},
    {"dx",                           nullptr, FOR_DX},
    {"directx",                      nullptr, FOR_DX},
    {"normaldx",                     nullptr, FOR_DX},
    {"rma",                          nullptr, RMA},
    {"disp",                         nullptr, NO_SLOT},
    {"height",                       nullptr, NO_SLOT},
    {"bump",                         nullptr, NO_SLOT},
    {"opacity",                      nullptr, NO_SLOT},
    {"mask",                         nullptr, NO_SLOT},
    {"spec",                         nullptr, NO_SLOT},
    {"gloss",                        nullptr, NO_SLOT},
};

struct FolderImage {
    std::string    file;                 ///< Relative to the project.
    const MapWord* says      = nullptr;  ///< Null when its name has none of the words.
    size_t         setLength = 0;        ///< Of what stands before that word: the name of its set.
};

// Where the word ends the last time that a name has it, or 0. A word of up to three letters must stand alone, because "orm" and "rma" are also inside "normal".
size_t endOf(std::string_view word, std::string_view name) {
    constexpr size_t ACRONYM_MAX = 3;
    const auto isWordChar = [&](size_t at) {
        return at < name.size() && std::isalnum(static_cast<unsigned char>(name[at])) != 0;
    };
    for (size_t at = name.rfind(word); at != std::string_view::npos; at = name.rfind(word, at - 1)) {
        const size_t end = at + word.size();
        if (word.size() > ACRONYM_MAX || (!isWordChar(at - 1) && !isWordChar(end))) return end;
        if (at == 0) break;
    }
    return 0;
}

// The last word counts, because the name of the material comes before it and can hold one too, such as "rough_wood_diff".
const MapWord* wordIn(const std::string& name) {
    const MapWord* last = nullptr;
    size_t lastEnd = 0;
    for (const MapWord& each : MAP_WORDS) {
        const size_t end = endOf(each.word, name);
        // "metallicroughness" ends where "roughness" does.
        const bool longer = last && end == lastEnd && each.word.size() > last->word.size();
        if (end <= lastEnd && !longer) continue;
        last    = &each;
        lastEnd = end;
    }
    return last;
}

// Sorted, so that the result does not depend on the order in which the folder returns its files.
std::vector<FolderImage> imagesIn(const std::string& folderRef) {
    const std::filesystem::path folder = Roots::resolveProjectPath(folderRef);
    std::vector<FolderImage> images;
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec)) return images;
    const std::optional<std::vector<std::filesystem::path>> files = listFiles(folder, Walk::Folder);
    if (!files) return images;
    for (const std::filesystem::path& file : *files) {
        const std::string extension = lowercaseExtension(file);
        const auto image = std::find(IMAGE_EXTENSIONS.begin(), IMAGE_EXTENSIONS.end(), extension);
        if (image == IMAGE_EXTENSIONS.end()) continue;
        const std::string name = lowercase(file.stem().string());
        const MapWord*    says = wordIn(name);
        const size_t setLength = says ? endOf(says->word, name) - says->word.size() : 0;
        images.push_back({Roots::toProjectRelative(file.string()), says, setLength});
    }
    // A folder can hold two sets, such as "lamp" and "lamp_glass". The one with the shorter name goes first, so that each map that both have comes from it.
    std::stable_sort(images.begin(), images.end(), [](const FolderImage& a, const FolderImage& b) {
        return a.setLength < b.setLength;
    });
    return images;
}

FolderMaps findMaps(const std::vector<FolderImage>& images) {
    FolderMaps maps;
    for (const MapWord& each : MAP_WORDS) {
        if (!each.map || !(maps.*each.map).empty()) continue;
        const auto image = std::find_if(images.begin(), images.end(), [&](const FolderImage& i) {
            return i.says == &each;
        });
        if (image != images.end()) maps.*each.map = image->file;
    }
    return maps;
}

// The shader multiplies each factor by its map, so the factor is 1 where a map was found. Without maps a material is not metallic and fully rough.
nlohmann::json documentOf(const FolderMaps& maps) {
    MaterialAsset values;
    values.roughness = 1.0f;
    const bool metal = !maps.orm.empty() || !maps.metallicRoughness.empty() || !maps.metallic.empty();
    if (metal) values.metallic = 1.0f;
    if (!maps.emission.empty()) values.emission = glm::vec3(1.0f);

    nlohmann::json document = ReflectJson::toJson(values);
    const auto map = [&](MaterialMapMember member, const std::string& path) {
        for (const TexField& field : MATERIAL_TEXTURE_FIELDS) {
            if (field.member == member && !path.empty()) document[MATERIAL_MAPS_KEY][field.key] = path;
        }
    };
    map(&MaterialAsset::albedoTexture, maps.albedo);
    map(&MaterialAsset::normalTexture, maps.normal);
    if (!maps.orm.empty()) {
        map(&MaterialAsset::aoMetallicRoughnessTexture, maps.orm);
    } else if (!maps.metallicRoughness.empty()) {
        map(&MaterialAsset::metallicRoughnessTexture, maps.metallicRoughness);
    } else {
        map(&MaterialAsset::metallicTexture, maps.metallic);
        map(&MaterialAsset::roughnessTexture, maps.roughness);
    }
    if (maps.orm.empty()) map(&MaterialAsset::aoTexture, maps.ao);
    map(&MaterialAsset::emissionTexture, maps.emission);
    return document;
}

std::string materialFileOf(const std::string& folderRef) {
    return folderRef + std::string(MATERIAL_EXTENSION);
}

// Each image that no map of the material names, with the reason.
std::string leftOutOf(const nlohmann::json& document, const std::vector<FolderImage>& images) {
    const auto named = materialMaps(document);
    std::string leftOut;
    for (const FolderImage& image : images) {
        const auto isIts = [&](const auto& map) { return map.first == image.file; };
        if (std::any_of(named.begin(), named.end(), isIts)) continue;
        const char* why = !image.says ? "its name says no map"
            : !image.says->map ? image.says->why
            : "another image has its map";
        if (!leftOut.empty()) leftOut += ", ";
        leftOut += image.file.substr(image.file.rfind('/') + 1) + " (" + why + ")";
    }
    return leftOut;
}

MaterialHandle buildFolderMaterial(const std::string& folderRef, ResourceManager& resourceManager) {
    const std::string name = materialFileOf(folderRef);
    const std::vector<FolderImage> images = imagesIn(folderRef);
    const nlohmann::json document = documentOf(findMaps(images));

    const std::string leftOut = leftOutOf(document, images);
    if (!leftOut.empty()) LOG_WARNING("Left out of material '%s': %s", name.c_str(), leftOut.c_str());
    if (!document.contains(MATERIAL_MAPS_KEY)) {
        LOG_ERROR("No image in '%s' is named for a map, such as color, normal or roughness", folderRef.c_str());
        return MaterialHandle{};
    }

    std::array<TextureHandle, MATERIAL_MAP_COUNT> loaded{};
    const auto named = materialMaps(document);
    for (size_t i = 0; i < loaded.size(); ++i) {
        if (named[i].first.empty()) continue;
        loaded[i] = loadTexture(named[i].first, named[i].second, resourceManager);
    }
    return resourceManager.add(materialFromJson(document, name, loaded, resourceManager), name);
}

} // namespace

MaterialHandle loadMaterialFromFolder(const std::string& folderPath, ResourceManager& resourceManager) {
    // Relative to the project first, so that one folder never becomes two materials.
    const std::string ref = Roots::toProjectRelative(folderPath);
    if (MaterialHandle loaded = resourceManager.findByName<MaterialAsset>(materialFileOf(ref))) return loaded;

    std::error_code ec;
    if (!std::filesystem::exists(Roots::resolveProjectPath(ref), ec)) {
        LOG_ERROR("Material folder not found: '%s'", ref.c_str());
        return MaterialHandle{};
    }

    LOG_INFO("Loading material from folder: '%s'", ref.c_str());

    return buildFolderMaterial(ref, resourceManager);
}

} // namespace Vkm::Engine
