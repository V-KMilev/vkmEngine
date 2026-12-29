#define VKM_LOG_CATEGORY "IMPORT"

#include "import/material_import.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"

#include "io/asset/asset_folder.h"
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

// Of two images of a set for one map, the one with the earlier word is taken.
constexpr MapWord MAP_WORDS[] = {
    {"color",                        &FolderMaps::albedo},
    {"basecolor",                    &FolderMaps::albedo},
    {"base_color",                   &FolderMaps::albedo},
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
    {"ambientocclusion",             &FolderMaps::ao},
    {"ambient_occlusion",            &FolderMaps::ao},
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
    std::string    file;            ///< Relative to the project.
    std::string    stem;            ///< Of the file's name, in lower case.
    const MapWord* says = nullptr;  ///< Null when its name has none of the words.
    std::string    set;             ///< What stands before that word, such as "lamp_glass".
};

using ImageSets = std::map<std::string, std::vector<FolderImage>>;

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

std::string setIn(const std::string& name, const MapWord& says) {
    const std::string before = name.substr(0, endOf(says.word, name) - says.word.size());
    return before.substr(0, before.find_last_not_of(" _-.") + 1);
}

bool areForOneMap(const FolderImage& a, const FolderImage& b) {
    return a.says && b.says && a.says->map && a.says->map == b.says->map;
}

// A picture of the whole material is called as its set is, and that name can hold a word too: "metal01" beside "metal01_metalness".
void forgetPicturesOfSets(std::vector<FolderImage>& images) {
    for (FolderImage& image : images) {
        const bool isOfSet = std::any_of(images.begin(), images.end(), [&](const FolderImage& other) {
            return areForOneMap(image, other) && other.set.rfind(image.stem, 0) == 0;
        });
        if (isOfSet) image.says = nullptr;
    }
}

// Sorted, so that the result does not depend on the order in which the folder returns its files.
std::vector<FolderImage> imagesIn(const std::string& folderRef) {
    const std::filesystem::path folder = Roots::resolveProjectPath(folderRef);
    std::vector<FolderImage> images;
    const std::optional<std::vector<std::filesystem::path>> files = listFiles(folder, Walk::Folder);
    if (!files) return images;
    for (const std::filesystem::path& file : *files) {
        const std::string extension = lowercaseExtension(file);
        const auto image = std::find(IMAGE_EXTENSIONS.begin(), IMAGE_EXTENSIONS.end(), extension);
        if (image == IMAGE_EXTENSIONS.end()) continue;
        const std::string stem = lowercase(file.stem().string());
        const MapWord*    says = wordIn(stem);
        images.push_back({Roots::toProjectRelative(file.string()), stem, says, says ? setIn(stem, *says) : ""});
    }
    forgetPicturesOfSets(images);
    return images;
}

bool hasSeveralSets(const std::vector<FolderImage>& images) {
    return std::any_of(images.begin(), images.end(), [&](const FolderImage& image) {
        return std::any_of(images.begin(), images.end(), [&](const FolderImage& other) {
            return areForOneMap(image, other) && image.set != other.set;
        });
    });
}

// Each image that is for a map, under the name of its set. A folder of one set has it under no name, because what stands before the words can vary within a set.
ImageSets setsOf(const std::vector<FolderImage>& images) {
    const bool several = hasSeveralSets(images);
    ImageSets sets;
    for (const FolderImage& image : images) {
        if (image.says && image.says->map) sets[several ? image.set : ""].push_back(image);
    }
    return sets;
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

// Beside the folder for the set without a name, and in it for the others.
std::string materialFileOf(const std::string& folderRef, const std::string& set) {
    return folderRef + (set.empty() ? "" : "/" + set) + std::string(MATERIAL_EXTENSION);
}

// Each image that none of the materials has as a map, with the reason.
std::string leftOutOf(const std::vector<nlohmann::json>& documents, const std::vector<FolderImage>& images) {
    std::set<std::string> taken;
    for (const nlohmann::json& document : documents) {
        for (const auto& map : materialMaps(document)) taken.insert(map.first);
    }
    std::string leftOut;
    for (const FolderImage& image : images) {
        if (taken.count(image.file) > 0) continue;
        const char* why = !image.says ? "its name says no map"
            : !image.says->map ? image.says->why
            : "another image has its map";
        if (!leftOut.empty()) leftOut += ", ";
        leftOut += image.file.substr(image.file.rfind('/') + 1) + " (" + why + ")";
    }
    return leftOut;
}

MaterialHandle addMaterial(
    const nlohmann::json& document,
    const std::string& name,
    ResourceManager& resourceManager
) {
    if (const MaterialHandle loaded = resourceManager.findByName<MaterialAsset>(name)) return loaded;
    // A second version beside the file would only be refused by Save.
    if (canRead(AssetFolder::project(), name)) return loadAsset<MaterialAsset>(name, resourceManager);
    std::array<TextureHandle, MATERIAL_MAP_COUNT> maps{};
    const auto named = materialMaps(document);
    for (size_t i = 0; i < maps.size(); ++i) {
        if (named[i].first.empty()) continue;
        maps[i] = loadTexture(named[i].first, named[i].second, resourceManager);
    }
    return resourceManager.add(materialFromJson(document, name, maps, resourceManager), name);
}

} // namespace

std::vector<MaterialHandle> loadMaterialsFromFolder(const std::string& folderPath, ResourceManager& resourceManager) {
    // Relative to the project first, so that one folder never becomes two materials.
    const std::string ref = Roots::toProjectRelative(folderPath);
    std::error_code ec;
    if (!std::filesystem::is_directory(Roots::resolveProjectPath(ref), ec)) {
        LOG_ERROR("Material folder not found: '%s'", ref.c_str());
        return {};
    }

    const std::vector<FolderImage> images = imagesIn(ref);
    std::vector<nlohmann::json> documents;
    std::vector<MaterialHandle> materials;
    for (const auto& [set, setImages] : setsOf(images)) {
        const std::string name = materialFileOf(ref, set);
        LOG_INFO("Loading material '%s' from the images in '%s'", name.c_str(), ref.c_str());
        documents.push_back(documentOf(findMaps(setImages)));
        if (const MaterialHandle material = addMaterial(documents.back(), name, resourceManager)) materials.push_back(material);
    }

    const std::string leftOut = leftOutOf(documents, images);
    if (!leftOut.empty()) LOG_WARNING("Images of '%s' that no material has: %s", ref.c_str(), leftOut.c_str());
    if (documents.empty()) {
        LOG_ERROR("No image in '%s' is named for a map, such as color, normal or roughness", ref.c_str());
    }
    return materials;
}

} // namespace Vkm::Engine
