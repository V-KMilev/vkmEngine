#include "io/scene/component_serializer.h"

#include <limits>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "ecs/references.h"
#include "ecs/settings/environment.h"
#include "io/asset/asset_loader.h"
#include "io/asset/texture_uses.h"
#include "io/json/json_number.h"
#include "io/json/reflect_json.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine::ComponentSerializer {

namespace {

struct RowNames {
    const Namer& namer;

    template<typename A>
    nlohmann::json assetToJson(const AssetRef<A>& ref) const {
        return ref ? namer.assets.get(ref).name() : ref.missingName.str();
    }

    nlohmann::json entityToJson(EntityId entity) const { return namer.entities(entity); }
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
        resolve(ref, loadAsset<A>(name, resolver.assets), name);
    }

    template<typename A>
    void resolve(AssetRef<A>& ref, Handle<A> loaded, const std::string& name) const {
        ref = loaded;
        if (!ref) ref.missingName = name;
    }

    void entityFromJson(const nlohmann::json& j, EntityId& entity) const {
        entity = resolver.entities(jsonToNumber<uint32_t>(j));
    }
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
};

template <typename T>
constexpr bool WRITES_ITSELF = std::is_same_v<T, ScriptComponent>;  ///< Whether a component has a save of its own, because its reflect block does not describe all that it saves.

} // namespace

template <typename T>
nlohmann::json save(const T& value, const Namer& namer) {
    if constexpr (WRITES_ITSELF<T>) return save(value, namer.assets);
    else                            return ReflectJson::saveFields(value, RowNames{namer});
}

template <typename T>
void load(const nlohmann::json& json, T& value, const Resolver& resolver) {
    if constexpr (WRITES_ITSELF<T>) {
        load(json, value, resolver.assets);
    } else {
        std::vector<PendingTexture> textures;
        const RowLookup lookup{resolver, textures};
        ReflectJson::loadFields(json, value, lookup);
        for (const PendingTexture& texture : textures) {
            const TextureHandle loaded = loadTexture(
                texture.name,
                textureUseOf(value, texture.field),
                resolver.assets
            );
            lookup.resolve(*texture.slot, loaded, texture.name);
        }
    }
}

template <typename T>
void assetNames(const nlohmann::json& json, AssetNames& names) {
    if constexpr (NAMES_ASSETS<T>) {
        T read;
        ReflectJson::loadFields(json, read, NameGathering{names});
    }
}

#define VKM_SERIALIZER_ROW(Type, Key)                                                     \
    template nlohmann::json save<Type>(const Type&, const Namer&);                         \
    template void load<Type>(const nlohmann::json&, Type&, const Resolver&);               \
    template void assetNames<Type>(const nlohmann::json&, AssetNames&);
VKM_SCENE_COMPONENTS(VKM_SERIALIZER_ROW)
#undef VKM_SERIALIZER_ROW

nlohmann::json save(const Hierarchy& h) {
    return nlohmann::json{{"parent", h.parent().slot()}};
}
uint32_t loadParentIndex(const nlohmann::json& j) {
    return numberAt(j, "parent", std::numeric_limits<uint32_t>::max());
}

} // namespace Vkm::Engine::ComponentSerializer
