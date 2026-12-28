#pragma once

// The definitions of what the scene files do with one component, for the .cpp files of this folder alone. Each of them instantiates these for the components of one folder of ecs/component/, so a change to one component rebuilds one of them.

#include <exception>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "ecs/references.h"
#include "ecs/scene.h"
#include "io/asset/asset_loader.h"
#include "io/asset/texture_uses.h"
#include "io/json/json_number.h"
#include "io/json/reflect_json.h"
#include "io/scene/asset_refs.h"
#include "io/scene/component_serializer.h"
#include "io/scene/entity_places.h"
#include "io/scene/held_json.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine::ComponentSerializer {

namespace Detail {

struct RowNames {
    const Namer& namer;

    template<typename A>
    nlohmann::json assetToJson(const AssetRef<A>& ref) const {
        return ref ? namer.assets.get(ref).name() : ref.missingName.str();
    }

    nlohmann::json entityToJson(EntityId entity) const {
        const uint32_t number = namer.entities(entity);
        return namer.overrides ? Engine::entityToJson(number) : nlohmann::json(number);
    }
};

// A texture that is loaded after its whole component is read, because other fields can decide how it is read (textureUseOf).
struct PendingTexture {
    AssetRef<TextureAsset>* slot = nullptr;
    std::string             name;
    std::string             field;
};

struct RowLookup {
    static constexpr bool KEEPS_WRONG_FIELDS = false;  ///< A field of the wrong type fails the load.

    const Resolver&              resolver;
    std::vector<PendingTexture>& textures;  ///< Of the component's own fields. One inside a list is loaded at once, because its place in memory moves with its element.

    template<typename A>
    void assetFromJson(const nlohmann::json& j, AssetRef<A>& ref, const char* field) const {
        const std::string name = j.get<std::string>();
        if constexpr (std::is_same_v<A, TextureAsset>) {
            if (std::string_view(field).find('.') == std::string_view::npos) {
                ref = {};
                if (!name.empty()) textures.push_back({&ref, name, field});
                return;
            }
        }
        ref = {loadAsset<A>(name, resolver.assets), name};
    }

    void entityFromJson(const nlohmann::json& j, EntityId& entity) const {
        entity = resolver.entities(jsonToNumber<uint32_t>(j));
    }

    // Said once for the whole file (SceneSerializer::UnreadKeys).
    void unknownName(const char*, const std::string&) const {}
};

struct NameGathering {
    static constexpr bool KEEPS_WRONG_FIELDS = false;  ///< As in RowLookup, so that a field of the wrong type throws here too.

    AssetNames& names;

    // How a texture is read is known only once the whole component is read (textureUseOf).
    template<typename A>
    void assetFromJson(const nlohmann::json& j, AssetRef<A>&, const char*) const {
        std::string name = j.get<std::string>();
        if constexpr (!std::is_same_v<A, TextureAsset>) {
            if (!name.empty()) names.emplace_back(ASSET_TYPE<A>, std::move(name));
        }
    }

    void entityFromJson(const nlohmann::json&, EntityId&) const {}

    void unknownName(const char*, const std::string&) const {}
};

template <typename T>
inline constexpr bool WRITES_ITSELF = std::is_same_v<T, ScriptComponent>;  ///< Whether a component has a save of its own, because its reflect block does not describe all that it saves.

} // namespace Detail

template <typename T>
nlohmann::json save(const T& value, const Namer& namer) {
    if constexpr (Detail::WRITES_ITSELF<T>) return save(value, namer);
    else                                    return ReflectJson::saveFields(value, Detail::RowNames{namer});
}

template <typename T>
void load(const nlohmann::json& json, T& value, const Resolver& resolver) {
    if constexpr (Detail::WRITES_ITSELF<T>) {
        load(json, value, resolver);
    } else {
        std::vector<Detail::PendingTexture> textures;
        const Detail::RowLookup lookup{resolver, textures};
        ReflectJson::loadFields(json, value, lookup);
        for (const Detail::PendingTexture& texture : textures) {
            const TextureHandle loaded = loadTexture(
                texture.name,
                textureUseOf(value, texture.field),
                resolver.assets
            );
            *texture.slot = {loaded, texture.name};
        }
    }
}

template <typename T>
void assetNames(const nlohmann::json& json, AssetNames& names) {
    if constexpr (NAMES_ASSETS<T>) {
        T read;
        ReflectJson::loadFields(json, read, Detail::NameGathering{names});
    }
}

template <typename T>
void saveFrom(const Scene& scene, EntityId id, const char* key, nlohmann::json& out, const Namer& namer) {
    if (const T* held = scene.tryGet<T>(id)) out[key] = save(*held, namer);
}

template <typename T>
void loadInto(
    const nlohmann::json& src,
    const char* key,
    Scene& scene,
    EntityId id,
    const Resolver& resolver
) {
    const auto it = src.find(key);
    if (it == src.end()) return;

    T component;
    try {
        load(*it, component, resolver);
    } catch (const std::exception& error) {
        // nlohmann's message does not say where the error is. The caller adds the entity.
        throw std::runtime_error(std::string("component '") + key + "': " + error.what());
    }
    if (T* existing = scene.tryGet<T>(id)) *existing = std::move(component);
    else                                   scene.add(id, std::move(component));
}

template <typename T>
nlohmann::json shape() {
    const ResourceManager noAssets;
    EntityPlaces          noEntities;
    const EntityNamer     name(noEntities);
    const Namer           namer{noAssets, name, true};
    if constexpr (Detail::WRITES_ITSELF<T>) return save(T{}, namer);
    else                                    return ReflectJson::shapeOf<T>(Detail::RowNames{namer});
}

template <typename T>
void addAssetRefs(const Scene& scene, EntityId id, SceneAssets::EntityAssetRefs& refs) {
    if constexpr (NAMES_ASSETS<T>) {
        const T* held = scene.tryGet<T>(id);
        if (!held) return;
        References::forEach<IsAssetRef>(*held, [&](const auto& ref) {
            using Asset = typename std::decay_t<decltype(ref)>::Asset;
            if (ref) {
                refs.handles.emplace_back(ASSET_TYPE<Asset>, ref.key);
            } else if (!ref.missingName.empty()) {
                refs.names.emplace_back(ASSET_TYPE<Asset>, ref.missingName.str());
            }
        });
    }
}

template <typename T>
void addMissingNames(
    const Scene& scene,
    EntityId id,
    const char* key,
    std::vector<std::pair<const char*, std::string>>& out
) {
    if constexpr (NAMES_ASSETS<T>) {
        const T* held = scene.tryGet<T>(id);
        if (!held) return;
        References::forEach<IsAssetRef>(*held, [&](const auto& ref) {
            if (!ref && !ref.missingName.empty()) out.emplace_back(key, ref.missingName.str());
        });
    }
}

// Every template above for one component. A .cpp file here writes one for each component of its folder, inside this namespace.
#define VKM_COMPONENT_ROW(Type)                                                                             \
    template nlohmann::json save<Type>(const Type&, const Namer&);                                          \
    template void load<Type>(const nlohmann::json&, Type&, const Resolver&);                                \
    template void assetNames<Type>(const nlohmann::json&, AssetNames&);                                     \
    template void saveFrom<Type>(const Scene&, EntityId, const char*, nlohmann::json&, const Namer&);       \
    template void loadInto<Type>(const nlohmann::json&, const char*, Scene&, EntityId, const Resolver&);    \
    template nlohmann::json shape<Type>();                                                                  \
    template void addAssetRefs<Type>(const Scene&, EntityId, SceneAssets::EntityAssetRefs&);                \
    template void addMissingNames<Type>(const Scene&, EntityId, const char*, std::vector<std::pair<const char*, std::string>>&);

} // namespace Vkm::Engine::ComponentSerializer
