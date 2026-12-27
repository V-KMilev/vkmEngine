#define VKM_LOG_CATEGORY "IO"

// Saves and loads the Script component in scene files. Only the script system can read behaviors.

#include "io/scene/component_serializer.h"
#include "io/scene/asset_refs.h"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <glm/gtc/type_ptr.hpp>

#include "vkm_log/logger.h"

#include "base/reflect/field_info.h"
#include "io/asset/asset_loader.h"
#include "io/json/json_file.h"
#include "io/json/reflect_json.h"
#include "io/scene/entity_places.h"
#include "io/scene/held_json.h"
#include "io/scene/scene_components.h"
#include "resource/resource_manager.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/font_asset.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset/texture_asset.h"
#include "system/script/behavior_base.h"
#include "system/script/behavior_field_visitor.h"
#include "system/script/behavior_registry.h"
#include "system/script/behaviors.h"

namespace Vkm::Engine::ComponentSerializer {

namespace {

using ReflectJson::leafFromJson;
using ReflectJson::leafToJson;

enum class Writes {
    Values,  ///< What the behavior holds. The behavior is not changed (see the const_cast in save()).
    Shape,   ///< As ReflectJson::shapeOf(): a list has one element, and an enum gives all its names.
};

class BehaviorJsonWriter : public BehaviorFieldVisitor {
    public:
        BehaviorJsonWriter(nlohmann::json& out, const Namer& namer, Writes writes)
            : m_namer(namer)
            , m_writes(writes)
        {
            m_scopes.push_back(&out);
        }
        ~BehaviorJsonWriter() override = default;

        BehaviorJsonWriter(const BehaviorJsonWriter& other) = delete;
        BehaviorJsonWriter& operator=(const BehaviorJsonWriter& other) = delete;

        BehaviorJsonWriter(BehaviorJsonWriter && other) = delete;
        BehaviorJsonWriter& operator=(BehaviorJsonWriter && other) = delete;

    public:
        void field(const FieldInfo& info, float& v)       override { slot(info) = leafToJson(v); }
        void field(const FieldInfo& info, int& v)         override { slot(info) = leafToJson(v); }
        void field(const FieldInfo& info, bool& v)        override { slot(info) = leafToJson(v); }
        void field(const FieldInfo& info, glm::vec2& v)   override { slot(info) = leafToJson(v); }
        void field(const FieldInfo& info, glm::vec3& v)   override { slot(info) = leafToJson(v); }
        void field(const FieldInfo& info, glm::vec4& v)   override { slot(info) = leafToJson(v); }
        void field(const FieldInfo& info, glm::quat& v)   override { slot(info) = leafToJson(v); }
        void field(const FieldInfo& info, std::string& v) override { slot(info) = leafToJson(v); }
        void field(const FieldInfo& info, EntityId& v)    override { slot(info) = entityToJson(m_namer.entities(v)); }

        void enumField(
            const FieldInfo& info,
            int& index,
            const char* const* names,
            std::size_t count
        ) override {
            // The name, so that a scene stays valid when the enum's values change their order. A value with none is null, so a list keeps its length.
            nlohmann::json& name = slot(info);
            if (m_writes == Writes::Shape) name = {{ReflectJson::ENUM_NAMES, std::vector<std::string>(names, names + count)}};
            else if (index >= 0 && static_cast<std::size_t>(index) < count) name = names[index];
        }

        // The kind of asset is not written, because the field's type gives it.
        void assetField(const FieldInfo& info, AssetField asset) override {
            slot(info) = asset.key
                ? m_namer.assets.nameOf(asset.type, asset.key)
                : asset.missingName.str();
        }

        void prefabField(const FieldInfo& info, std::string& path) override { field(info, path); }

        bool beginStruct(const FieldInfo& info) override {
            m_scopes.push_back(&(slot(info) = nlohmann::json::object()));
            return true;
        }
        void endStruct() override { m_scopes.pop_back(); }

        bool beginList(const FieldInfo& info, ListField list) override {
            if (m_writes == Writes::Shape) list.resize(1);
            m_scopes.push_back(&(slot(info) = nlohmann::json::array()));
            return true;
        }
        void endList() override { m_scopes.pop_back(); }

    private:
        // Under the field's name in the object being written, or the next element of the list being written. A scope in an object stays valid as keys are added, because a JSON object is a std::map. One in a list is popped before the list grows.
        nlohmann::json& slot(const FieldInfo& info) {
            nlohmann::json& scope = *m_scopes.back();
            return scope.is_array() ? scope.emplace_back() : scope[info.name];
        }

    private:
        const Namer&                 m_namer;
        Writes                       m_writes;
        std::vector<nlohmann::json*> m_scopes;
};

class BehaviorJsonReader : public BehaviorFieldVisitor {
    public:
        BehaviorJsonReader(const nlohmann::json& in, const Resolver& resolver) : m_resolver(resolver) {
            m_scopes.push_back({&in});
        }
        ~BehaviorJsonReader() override = default;

        BehaviorJsonReader(const BehaviorJsonReader& other) = delete;
        BehaviorJsonReader& operator=(const BehaviorJsonReader& other) = delete;

        BehaviorJsonReader(BehaviorJsonReader && other) = delete;
        BehaviorJsonReader& operator=(BehaviorJsonReader && other) = delete;

    public:
        void field(const FieldInfo& info, float& v)       override { read(info.name, v); }
        void field(const FieldInfo& info, int& v)         override { read(info.name, v); }
        void field(const FieldInfo& info, bool& v)        override { read(info.name, v); }
        void field(const FieldInfo& info, glm::vec2& v)   override { read(info.name, v); }
        void field(const FieldInfo& info, glm::vec3& v)   override { read(info.name, v); }
        void field(const FieldInfo& info, glm::vec4& v)   override { read(info.name, v); }
        void field(const FieldInfo& info, glm::quat& v)   override { read(info.name, v); }
        void field(const FieldInfo& info, std::string& v) override { read(info.name, v); }

        void field(const FieldInfo& info, EntityId& v) override {
            const nlohmann::json* node = present(info.name);
            if (!node) return;
            const std::optional<uint32_t> number = entityNumber(*node);
            if (number) v = m_resolver.entities(*number);
            else        warnUnreadable(info.name, *node, "not an entity");
        }

        // When the load fails, the name is kept in the field.
        void assetField(const FieldInfo& info, AssetField asset) override {
            const nlohmann::json* node = present(info.name);
            if (!node) return;
            if (!node->is_string()) {
                warnUnreadable(info.name, *node, "not an asset's name");
                return;
            }
            const std::string& name = node->get_ref<const std::string&>();
            asset.key         = name.empty() ? StorageIndex{} : loadAsset(asset.type, name, m_resolver.assets);
            asset.missingName = asset.key ? std::string() : name;
        }

        void prefabField(const FieldInfo& info, std::string& path) override { field(info, path); }

        void enumField(
            const FieldInfo& info,
            int& index,
            const char* const* names,
            std::size_t count
        ) override {
            const nlohmann::json* node = present(info.name);
            if (!node) return;
            if (!node->is_string()) {
                warnUnreadable(info.name, *node, "not a value's name");
                return;
            }
            const std::string picked = node->get<std::string>();
            for (std::size_t i = 0; i < count; ++i) {
                if (picked == names[i]) {
                    index = static_cast<int>(i);
                    return;
                }
            }
            // The value was removed or renamed, which unreadBehaviors() gathers for the whole file.
        }

        bool beginStruct(const FieldInfo& info) override {
            const nlohmann::json* node = present(info.name);
            if (!node) return false;
            if (!node->is_object()) {
                warnUnreadable(info.name, *node, "not an object");
                return false;
            }
            m_scopes.push_back({node});
            return true;
        }
        void endStruct() override { m_scopes.pop_back(); }

        // A list read replaces all that it held, as a component's does.
        bool beginList(const FieldInfo& info, ListField list) override {
            const nlohmann::json* node = present(info.name);
            if (!node) return false;
            if (!node->is_array()) {
                warnUnreadable(info.name, *node, "not a list");
                return false;
            }
            list.resize(0);
            list.resize(node->size());
            m_scopes.push_back({node});
            return true;
        }
        void endList() override { m_scopes.pop_back(); }

    private:
        // An object or a list being read, with the index of the list's next element.
        struct Scope {
            const nlohmann::json* node;
            std::size_t           next = 0;
        };

        // What the object being read holds under the name, or the next element of the list being read, or null. The field then keeps its value.
        const nlohmann::json* present(const char* name) {
            Scope& scope = m_scopes.back();
            if (scope.node->is_array()) {
                return scope.next < scope.node->size() ? &(*scope.node)[scope.next++] : nullptr;
            }
            const auto it = scope.node->find(name);
            return it == scope.node->end() ? nullptr : &*it;
        }

        // A value of the wrong type leaves the field as it is. A throw here would fail the whole load.
        template<typename T>
        void read(const char* name, T& v) {
            const nlohmann::json* node = present(name);
            if (!node) return;
            try {
                leafFromJson(*node, v);
            } catch (const nlohmann::json::exception& e) {
                warnUnreadable(name, *node, e.what());
            }
        }

        static void warnUnreadable(const char* name, const nlohmann::json& got, const char* why) {
            LOG_WARNING(
                "Behavior field '%s' holds '%s' (%s); keeping its current value",
                name,
                got.dump().c_str(),
                why
            );
        }

    private:
        const Resolver&    m_resolver;
        std::vector<Scope> m_scopes;
};

} // namespace

nlohmann::json save(const ScriptComponent& sc, const Namer& namer) {
    nlohmann::json behaviors = nlohmann::json::array();

    // A behavior that was kept as text is written back as it was read, after as many real ones as were before it in the file. Behaviors run in this order.
    std::vector<const UnknownBehavior*> held;
    held.reserve(sc.unknown.size());
    for (const UnknownBehavior& kept : sc.unknown) held.push_back(&kept);
    const auto runsEarlier = [](const UnknownBehavior* a, const UnknownBehavior* b) {
        return a->constructedBefore < b->constructedBefore;
    };
    std::stable_sort(held.begin(), held.end(), runsEarlier);
    size_t next = 0;
    const auto emitHeld = [&](const UnknownBehavior& kept) {
        nlohmann::json props = nlohmann::json::object();
        try {
            props = textToJson(kept.properties, namer.entities);
        } catch (const nlohmann::json::parse_error& e) {
            LOG_ERROR(
                "Behavior '%s', kept as text, holds no JSON, so it is written without properties: %s",
                kept.type.c_str(),
                e.what()
            );
        }
        behaviors.push_back({{"type", kept.type}, {"properties", std::move(props)}});
    };

    for (size_t at = 0; at < sc.behaviors.size(); ++at) {
        while (next < held.size() && held[next]->constructedBefore <= at) emitHeld(*held[next++]);
        const std::unique_ptr<BehaviorBase>& behavior = sc.behaviors[at];
        if (!behavior) continue;
        nlohmann::json props = nlohmann::json::object();
        BehaviorJsonWriter writer(props, namer, Writes::Values);
        // The writer only reads, so the cast is safe.
        const_cast<BehaviorBase&>(*behavior).visitFields(writer);
        behaviors.push_back({{"type", behavior->typeName()}, {"properties", std::move(props)}});
    }
    while (next < held.size()) emitHeld(*held[next++]);
    return {{"behaviors", std::move(behaviors)}};
}

void load(const nlohmann::json& j, ScriptComponent& sc, const Resolver& resolver) {
    sc.behaviors.clear();
    sc.unknown.clear();
    if (!j.contains("behaviors") || !j["behaviors"].is_array()) return;
    for (const auto& entry : j["behaviors"]) {
        const std::string type = entry.value("type", std::string{});
        if (type.empty()) continue;

        const bool hasProperties    = entry.contains("properties") && entry["properties"].is_object();
        const nlohmann::json* props = hasProperties ? &entry["properties"] : nullptr;

        auto behavior = BehaviorRegistry::create(type);
        if (!behavior) {
            // Its module is not loaded (UnknownBehavior).
            HeldJson properties = jsonToText(props ? *props : nlohmann::json::object(), resolver.entities);
            sc.unknown.push_back({type, std::move(properties), sc.behaviors.size()});
            continue;
        }
        if (props) loadBehavior(*props, *behavior, resolver);
        sc.behaviors.push_back(std::move(behavior));
    }
}

std::string behaviorPrefix(const std::string& type, size_t before) {
    return before == 0 ? type + "." : type + "#" + std::to_string(before + 1) + ".";
}

namespace {

// Calls visit with each behavior of a saved ScriptComponent and the prefix of its fields.
template<typename Json, typename Visit>
void forEachPrefixed(Json& script, Visit&& visit) {
    const auto behaviors = script.find("behaviors");
    if (behaviors == script.end() || !behaviors->is_array()) return;
    std::map<std::string, size_t> seen;
    for (auto& entry : *behaviors) {
        const auto type = entry.find("type");
        if (type == entry.end() || !type->is_string()) continue;
        const std::string name = type->template get<std::string>();
        visit(entry, name, behaviorPrefix(name, seen[name]++));
    }
}

} // namespace

nlohmann::json overrideFields(const std::string& component, const nlohmann::json& saved) {
    if (component != sceneKey<ScriptComponent>()) return saved;
    nlohmann::json fields = nlohmann::json::object();
    forEachPrefixed(saved, [&](const nlohmann::json& entry, const std::string&, const std::string& prefix) {
        const auto properties = entry.find("properties");
        if (properties == entry.end() || !properties->is_object()) return;
        for (const auto& [name, value] : properties->items()) fields[prefix + name] = value;
    });
    return fields;
}

BehaviorField findBehaviorField(nlohmann::json& script, const std::string& field) {
    BehaviorField found;
    forEachPrefixed(script, [&](nlohmann::json& entry, const std::string& type, const std::string& prefix) {
        if (field.compare(0, prefix.size(), prefix) != 0) return;
        nlohmann::json& properties = entry["properties"];
        if (properties.is_null()) properties = nlohmann::json::object();
        if (properties.is_object()) found = {&properties, type, field.substr(prefix.size())};
    });
    return found;
}

void copyProperties(const nlohmann::json& from, nlohmann::json& to) {
    std::map<std::string, nlohmann::json> held;
    forEachPrefixed(from, [&](const nlohmann::json& entry, const std::string&, const std::string& prefix) {
        held[prefix] = entry.value("properties", nlohmann::json::object());
    });
    forEachPrefixed(to, [&](nlohmann::json& entry, const std::string&, const std::string& prefix) {
        const auto same = held.find(prefix);
        if (same != held.end()) entry["properties"] = same->second;
    });
}

nlohmann::json behaviorShape(const std::string& type) {
    const std::unique_ptr<BehaviorBase> behavior = BehaviorRegistry::create(type);
    if (!behavior) return nullptr;
    // A new behavior names nothing.
    const ResourceManager noAssets;
    EntityPlaces          noEntities;
    const EntityNamer     name(noEntities);
    const Namer           namer{noAssets, name};
    nlohmann::json shape = nlohmann::json::object();
    BehaviorJsonWriter writer(shape, namer, Writes::Shape);
    behavior->visitFields(writer);
    return shape;
}

void loadBehavior(const nlohmann::json& properties, BehaviorBase& behavior, const Resolver& resolver) {
    BehaviorJsonReader reader(properties, resolver);
    behavior.visitFields(reader);
}

void unreadBehaviors(
    const nlohmann::json& script,
    std::set<std::string>& missing,
    std::set<std::string>& fields,
    ReflectJson::UnknownNames& names
) {
    const auto behaviors = script.find("behaviors");
    if (behaviors == script.end() || !behaviors->is_array()) return;
    for (const nlohmann::json& entry : *behaviors) {
        const auto type       = entry.find("type");
        const auto properties = entry.find("properties");
        if (type == entry.end() || !type->is_string()) continue;

        const std::string name     = type->get<std::string>();
        const nlohmann::json shape = behaviorShape(name);
        if (shape.is_null()) {
            // It is kept as text, with every key.
            if (!BehaviorRegistry::names().empty()) missing.insert(name);
            continue;
        }
        if (properties != entry.end()) ReflectJson::unreadKeys(*properties, shape, "Script." + name, fields, &names);
    }
}

} // namespace Vkm::Engine::ComponentSerializer

namespace Vkm::Engine {

namespace {

class BehaviorRefs : public BehaviorFieldVisitor {
    public:
        using OnAsset  = std::function<void(AssetField)>;
        using OnPrefab = std::function<void(std::string&)>;
        using OnEntity = std::function<void(EntityId&)>;

        // Each can be null.
        BehaviorRefs(OnAsset onAsset, OnPrefab onPrefab, OnEntity onEntity)
            : m_onAsset(std::move(onAsset))
            , m_onPrefab(std::move(onPrefab))
            , m_onEntity(std::move(onEntity))
        {}
        ~BehaviorRefs() override = default;

        BehaviorRefs(const BehaviorRefs& other) = delete;
        BehaviorRefs& operator=(const BehaviorRefs& other) = delete;

        BehaviorRefs(BehaviorRefs && other) = delete;
        BehaviorRefs& operator=(BehaviorRefs && other) = delete;

    public:
        void field(const FieldInfo& info, float& value)       override {}
        void field(const FieldInfo& info, int& value)         override {}
        void field(const FieldInfo& info, bool& value)        override {}
        void field(const FieldInfo& info, glm::vec2& value)   override {}
        void field(const FieldInfo& info, glm::vec3& value)   override {}
        void field(const FieldInfo& info, glm::vec4& value)   override {}
        void field(const FieldInfo& info, glm::quat& value)   override {}
        void field(const FieldInfo& info, std::string& value) override {}

        void field(const FieldInfo& info, EntityId& value) override {
            if (m_onEntity) m_onEntity(value);
        }

        void enumField(
            const FieldInfo& info,
            int& index,
            const char* const* names,
            std::size_t count
        ) override {}

        void assetField(const FieldInfo& info, AssetField asset) override {
            if (m_onAsset) m_onAsset(asset);
        }

        void prefabField(const FieldInfo& info, std::string& path) override {
            if (m_onPrefab) m_onPrefab(path);
        }

        bool beginStruct(const FieldInfo& info) override { return true; }
        void endStruct() override {}

        bool beginList(const FieldInfo& info, ListField list) override { return true; }
        void endList() override {}

    private:
        OnAsset  m_onAsset;
        OnPrefab m_onPrefab;
        OnEntity m_onEntity;
};

} // namespace

void forEachEntityRef(ScriptComponent& script, const std::function<void(EntityId&)>& visit) {
    BehaviorRefs behaviorRefs(nullptr, nullptr, visit);
    for (const auto& behavior : script.behaviors) {
        if (behavior) behavior->visitFields(behaviorRefs);
    }
    for (UnknownBehavior& held : script.unknown) {
        for (EntityId& entity : held.properties.entities) visit(entity);
    }
}

} // namespace Vkm::Engine

namespace Vkm::Engine::SceneAssets {

namespace {

void collectAssetNames(
    const nlohmann::json& node,
    const ResourceManager& resources,
    std::vector<std::pair<AssetType, std::string>>& names
) {
    if (node.is_object() || node.is_array()) {
        for (const nlohmann::json& item : node) collectAssetNames(item, resources, names);
        return;
    }
    if (!node.is_string()) return;
    const std::string& name = node.get_ref<const std::string&>();
#define VKM_NAMED_ASSET(tag, Asset, label, cooked) \
    if (resources.findByName<Asset>(name)) names.emplace_back(AssetType::tag, name);
    VKM_ASSET_KINDS(VKM_NAMED_ASSET)
#undef VKM_NAMED_ASSET
}

} // namespace

void collectBehaviorAssetRefs(
    const ScriptComponent& script,
    const ResourceManager& resources,
    std::vector<std::pair<AssetType, std::string>>& names
) {
    const auto addName = [&](AssetField asset) {
        std::string name = asset.key ? resources.nameOf(asset.type, asset.key) : asset.missingName.str();
        if (!name.empty()) names.emplace_back(asset.type, std::move(name));
    };
    // The assets of a prefab are named in the prefab's own file.
    BehaviorRefs behaviorRefs(addName, nullptr, nullptr);
    for (const auto& behavior : script.behaviors) {
        if (!behavior) continue;
        // This visitor only reads.
        behavior->visitFields(behaviorRefs);
    }
    // A behavior that is kept as text names assets too.
    for (const UnknownBehavior& held : script.unknown) {
        try {
            collectAssetNames(parseJson(held.properties.text), resources, names);
        } catch (const nlohmann::json::parse_error& e) {
            LOG_ERROR("Behavior '%s', kept as text, holds no JSON: %s", held.type.c_str(), e.what());
        }
    }
}

void forEachPrefabRef(const ScriptComponent& script, const std::function<void(std::string&)>& visit) {
    BehaviorRefs behaviorRefs(nullptr, visit, nullptr);
    for (const auto& behavior : script.behaviors) {
        if (behavior) behavior->visitFields(behaviorRefs);
    }
}

} // namespace Vkm::Engine::SceneAssets
