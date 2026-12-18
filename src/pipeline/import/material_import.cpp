#define VKM_LOG_CATEGORY "IMPORT"

#include "import/material_import.h"

#include <algorithm>
#include <array>
#include <cctype>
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
#include "io/json/reflect_json.h"
#include "io/list_files.h"
#include "io/project/roots.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

namespace {

// A pattern of up to three letters must be a word of its own, because "orm" and "rma" are also inside "normal".
bool nameMatchesPattern(const std::string& filename, const std::string& pattern) {
    constexpr size_t ACRONYM_MAX = 3;
    if (pattern.size() > ACRONYM_MAX) return filename.find(pattern) != std::string::npos;

    const auto isWordChar = [](unsigned char c) { return std::isalnum(c) != 0; };
    for (size_t at = filename.find(pattern); at != std::string::npos; at = filename.find(pattern, at + 1)) {
        const bool leftOk  = at == 0 || !isWordChar(static_cast<unsigned char>(filename[at - 1]));
        const size_t after = at + pattern.size();
        const bool rightOk = after >= filename.size()
            || !isWordChar(static_cast<unsigned char>(filename[after]));
        if (leftOk && rightOk) return true;
    }
    return false;
}

// Sorted, so that the result does not depend on the order in which the folder returns its files.
std::vector<std::filesystem::path> imagesIn(const std::string& folderRef) {
    const std::filesystem::path folder = Roots::resolveProjectPath(folderRef);
    std::vector<std::filesystem::path> images;
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec)) return images;
    const std::optional<std::vector<std::filesystem::path>> files = listFiles(folder, Walk::Folder);
    if (!files) return images;
    for (const std::filesystem::path& file : *files) {
        const std::string extension = lowercaseExtension(file);
        const auto image = std::find(IMAGE_EXTENSIONS.begin(), IMAGE_EXTENSIONS.end(), extension);
        if (image != IMAGE_EXTENSIONS.end()) images.push_back(file);
    }
    return images;
}

std::string findMap(
    const std::vector<std::filesystem::path>& images,
    const std::vector<std::string>& patterns
) {
    for (const std::string& pattern : patterns) {
        for (const std::filesystem::path& image : images) {
            if (nameMatchesPattern(lowercase(image.filename().string()), pattern)) {
                return Roots::toProjectRelative(image.string());
            }
        }
    }
    return {};
}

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

FolderMaps findMaps(const std::string& folderRef) {
    const std::vector<std::filesystem::path> images = imagesIn(folderRef);
    FolderMaps maps;
    maps.albedo            = findMap(images, {"color", "albedo", "diffuse"});
    maps.normal            = findMap(images, {"normal", "norm"});
    maps.metallic          = findMap(images, {"metallic", "metalness", "metal"});
    maps.roughness         = findMap(images, {"roughness", "rough"});
    maps.orm               = findMap(images, {"orm", "occlusionroughnessmetallic", "occlusion_roughness_metallic"});
    maps.metallicRoughness = findMap(images, {"metallicroughness", "metallic_roughness"});
    maps.ao                = findMap(images, {"ao", "ambientocclusion", "ambient_occlusion", "occlusion"});
    maps.emission          = findMap(images, {"emission", "emissive", "emit", "glow"});
    // No slot of a material can read an RMA map (roughness, metallic, occlusion). It is only looked for to warn about it.
    const bool packed     = !maps.orm.empty() || !maps.metallicRoughness.empty();
    const std::string rma = packed ? std::string{} : findMap(images, {"rma"});
    if (!rma.empty()) {
        LOG_WARNING(
            "'%s' is packed RMA, which this engine does not read - it reads ORM and the glTF "
            "metallic-roughness layout. The material is built without it; repack it as ORM or "
            "split the channels.",
            rma.c_str()
        );
    }
    return maps;
}

void logMaps(const FolderMaps& maps) {
    const char* metalRough = !maps.orm.empty() ? "orm"
        : !maps.metallicRoughness.empty() ? "packed"
        : (!maps.metallic.empty() || !maps.roughness.empty()) ? "separate"
        : "none";
    LOG_DEBUG(
        "Material created: albedo=%s, normal=%s, metal/rough=%s, ao=%s, emission=%s",
        !maps.albedo.empty() ? "custom" : "none",
        !maps.normal.empty() ? "custom" : "none",
        metalRough,
        !maps.orm.empty() ? "orm" : !maps.ao.empty() ? "custom" : "none",
        !maps.emission.empty() ? "custom" : "none"
    );
}

// The shader multiplies each factor by its map, so the factor is 1 where a map was found. Without maps a material is not metallic and fully rough.
nlohmann::json documentOf(const FolderMaps& maps) {
    MaterialAsset values;
    values.roughness = 1.0f;
    const bool metal = !maps.orm.empty() || !maps.metallicRoughness.empty() || !maps.metallic.empty();
    if (metal) values.metallic = 1.0f;
    if (!maps.emission.empty()) values.emission = glm::vec3(1.0f);

    nlohmann::json document = ReflectJson::saveFields(values, ReflectJson::PlainData{});
    const auto map = [&](TextureHandle MaterialAsset::* member, const std::string& path) {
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

MaterialHandle buildFolderMaterial(const std::string& folderRef, ResourceManager& resourceManager) {
    const FolderMaps maps = findMaps(folderRef);
    logMaps(maps);
    const nlohmann::json document = documentOf(maps);

    std::array<TextureHandle, MATERIAL_MAP_COUNT> loaded{};
    const auto named = materialMaps(document);
    for (size_t i = 0; i < loaded.size(); ++i) {
        if (named[i].first.empty()) continue;
        loaded[i] = loadTexture(named[i].first, named[i].second, resourceManager);
    }
    const std::string name = materialFileOf(folderRef);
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
