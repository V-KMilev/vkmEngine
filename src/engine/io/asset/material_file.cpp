#define VKM_LOG_CATEGORY "IO"

#include "io/asset/material_file.h"

#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>

#include "vkm_log/logger.h"

#include "base/reflect/enum_names.h"
#include "base/reflect/reflect.h"
#include "io/json/json_file.h"
#include "io/json/reflect_json.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

namespace {

std::string mapName(const nlohmann::json& document, const TexField& field) {
    const auto maps = document.find(MATERIAL_MAPS_KEY);
    if (maps == document.end() || !maps->is_object()) return {};
    const auto named = maps->find(field.key);
    return named == maps->end() ? std::string{} : named->get<std::string>();
}

const TexField& normalField() {
    for (const TexField& field : MATERIAL_TEXTURE_FIELDS) {
        if (field.member == &MaterialAsset::normalTexture) return field;
    }
    return MATERIAL_TEXTURE_FIELDS.front();
}

// Logs nothing, because materialFromJson reads the same document and says what is wrong with it.
MaterialType typeOf(const nlohmann::json& document) {
    MaterialAsset read;
    // The material has only one MaterialType, so the type finds the field.
    Reflect::forEachField(read, [&](std::string_view key, auto& value) {
        if constexpr (std::is_same_v<std::decay_t<decltype(value)>, MaterialType>) {
            const auto held = document.find(std::string(key));
            if (held != document.end() && held->is_string()) {
                Reflect::enumFromNameChecked(held->get<std::string>(), value);
            }
        }
    });
    return read.type;
}

TextureUse mapUse(const TexField& field, MaterialType type, std::string normal) {
    TextureUse use{field.usage, {}};
    // The cook adds the small bumps that the normal map's mips lose to the roughness (Cook::bakeTexture).
    if (field.member == &MaterialAsset::metallicRoughnessTexture) use.pairedNormal = std::move(normal);
    // The cook keeps the share of texels that pass the alpha test the same at a distance.
    if (field.member == &MaterialAsset::albedoTexture && type == MaterialType::AlphaMask) {
        use.alpha = TextureAlpha::CutOut;
    }
    return use;
}

} // namespace

TextureUse materialMapUse(const TexField& field, const nlohmann::json& document) {
    return mapUse(field, typeOf(document), mapName(document, normalField()));
}

TextureUse materialMapUse(
    TextureHandle MaterialAsset::* member,
    const MaterialAsset& material,
    const ResourceManager& resources
) {
    for (const TexField& field : MATERIAL_TEXTURE_FIELDS) {
        if (field.member != member) continue;
        const TextureAsset* normal = resources.tryGet(material.normalTexture);
        return mapUse(field, material.type, normal ? normal->name() : std::string{});
    }
    return {};
}

std::array<std::pair<std::string, TextureUse>, MATERIAL_MAP_COUNT> materialMaps(
    const nlohmann::json& document
) {
    const MaterialType type   = typeOf(document);
    const std::string  normal = mapName(document, normalField());
    std::array<std::pair<std::string, TextureUse>, MATERIAL_MAP_COUNT> maps;
    for (size_t i = 0; i < MATERIAL_TEXTURE_FIELDS.size(); ++i) {
        const TexField& field = MATERIAL_TEXTURE_FIELDS[i];
        maps[i] = {mapName(document, field), mapUse(field, type, normal)};
    }
    return maps;
}

nlohmann::json materialToJson(const MaterialAsset& m, const ResourceManager& resources) {
    // Every field but the textures, which are written by name below.
    nlohmann::json src = ReflectJson::saveFields(m, ReflectJson::PlainData{});

    nlohmann::json textures = nlohmann::json::object();
    for (size_t i = 0; i < MATERIAL_TEXTURE_FIELDS.size(); ++i) {
        const TexField& f = MATERIAL_TEXTURE_FIELDS[i];
        const TextureHandle& h = m.*f.member;
        if (!h) {
            if (!m.unresolvedMaps[i].empty()) textures[f.key] = m.unresolvedMaps[i];
            continue;
        }
        const auto& tex = resources.get(h);
        // A hidden texture is not a file of the project, so its name could never be found.
        if (tex.isHidden()) {
            LOG_WARNING(
                "Material texture slot '%s' refers to hidden asset '%s' - dropping ref",
                f.key,
                tex.name().c_str()
            );
            continue;
        }
        if (tex.name().empty()) {
            LOG_WARNING("Material texture slot '%s' has no name - dropping ref", f.key);
            continue;
        }
        textures[f.key] = tex.name();
    }
    if (!textures.empty()) src[MATERIAL_MAPS_KEY] = std::move(textures);
    return src;
}

MaterialAsset materialFromJson(
    const nlohmann::json& src,
    const std::string& name,
    const std::array<TextureHandle, MATERIAL_MAP_COUNT>& loaded,
    const ResourceManager& resources
) {
    // An enumerator that this build does not have also reads as the default.
    MaterialAsset m;
    ReflectJson::loadFields(src, m, ReflectJson::PlainData{});

    // What materialToJson writes when every map has a name. Any other key is unknown.
    static const nlohmann::json s_shape = [] {
        nlohmann::json shape = ReflectJson::saveFields(MaterialAsset{}, ReflectJson::PlainData{});
        for (const TexField& f : MATERIAL_TEXTURE_FIELDS) shape[MATERIAL_MAPS_KEY][f.key] = "";
        return shape;
    }();
    std::set<std::string> unread;
    ReflectJson::unreadKeys(src, s_shape, "", unread);
    for (const std::string& key : unread) {
        LOG_WARNING(
            "Material '%s': its '%s' is no field this build has (schema drift; dropped)",
            name.c_str(),
            key.c_str()
        );
    }

    const auto maps = materialMaps(src);
    for (size_t i = 0; i < MATERIAL_TEXTURE_FIELDS.size(); ++i) {
        const TexField& f = MATERIAL_TEXTURE_FIELDS[i];
        const std::string& texName = maps[i].first;
        if (texName.empty()) continue;
        m.*f.member = resources.isAlive(loaded[i]) ? loaded[i] : TextureHandle{};
        if (m.*f.member) continue;
        m.unresolvedMaps[i] = texName;
    }
    return m;
}

bool readMaterialFile(const std::filesystem::path& path, nlohmann::json& document) {
    nlohmann::json read;
    if (!readJsonFile(path, read, "Material")) return false;
    if (!read.is_object()) {
        LOG_ERROR("Material %s is not a JSON object", path.string().c_str());
        return false;
    }
    document = std::move(read);
    return true;
}

bool writeMaterialFile(const std::filesystem::path& path, nlohmann::json document) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    return writeJsonFile(path, document, "Material");
}

} // namespace Vkm::Engine
