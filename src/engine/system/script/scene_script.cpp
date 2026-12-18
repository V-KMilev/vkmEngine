#define VKM_LOG_CATEGORY "IO"

// Saves and loads the Script component in scene files. Only the script system can read behaviors.

#include "io/scene/component_serializer.h"
#include "io/scene/asset_refs.h"

#include <algorithm>
#include <cstddef>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <glm/gtc/type_ptr.hpp>

#include "vkm_log/logger.h"

#include "base/reflect/field_info.h"
#include "io/asset/asset_loader.h"
#include "io/json/reflect_json.h"
#include "resource/resource_manager.h"
#include "system/script/behavior_base.h"
#include "system/script/behavior_field_visitor.h"
#include "system/script/behavior_registry.h"
#include "system/script/behaviors.h"

namespace Vkm::Engine::ComponentSerializer {

namespace {

using ReflectJson::leafFromJson;
using ReflectJson::leafToJson;

// Does not change the behavior (see the const_cast in save()).
class BehaviorJsonWriter : public BehaviorFieldVisitor {
    public:
        BehaviorJsonWriter(nlohmann::json& out, const ResourceManager& resources) : m_resources(resources) {
            m_scopes.push_back(&out);
        }
        ~BehaviorJsonWriter() override = default;

        BehaviorJsonWriter(const BehaviorJsonWriter& other) = delete;
        BehaviorJsonWriter& operator=(const BehaviorJsonWriter& other) = delete;

        BehaviorJsonWriter(BehaviorJsonWriter && other) = delete;
        BehaviorJsonWriter& operator=(BehaviorJsonWriter && other) = delete;

    public:
        void field(const FieldInfo& info, float& v)       override { cur()[info.name] = leafToJson(v); }
        void field(const FieldInfo& info, int& v)         override { cur()[info.name] = leafToJson(v); }
        void field(const FieldInfo& info, bool& v)        override { cur()[info.name] = leafToJson(v); }
        void field(const FieldInfo& info, glm::vec2& v)   override { cur()[info.name] = leafToJson(v); }
        void field(const FieldInfo& info, glm::vec3& v)   override { cur()[info.name] = leafToJson(v); }
        void field(const FieldInfo& info, glm::vec4& v)   override { cur()[info.name] = leafToJson(v); }
        void field(const FieldInfo& info, glm::quat& v)   override { cur()[info.name] = leafToJson(v); }
        void field(const FieldInfo& info, std::string& v) override { cur()[info.name] = leafToJson(v); }

        void enumField(
            const FieldInfo& info,
            int& index,
            const char* const* names,
            std::size_t count
        ) override {
            // The name, so that a scene stays valid when the enum's values change their order.
            if (index >= 0 && static_cast<std::size_t>(index) < count) cur()[info.name] = names[index];
        }

        // The kind of asset is not written, because the field's type gives it.
        void assetField(const FieldInfo& info, AssetField asset) override {
            cur()[info.name] = asset.key
                ? m_resources.nameOf(asset.type, asset.key)
                : asset.missingName.str();
        }

        void prefabField(const FieldInfo& info, std::string& path) override { field(info, path); }

        bool beginStruct(const FieldInfo& info) override {
            m_scopes.push_back(&(cur()[info.name] = nlohmann::json::object()));
            return true;
        }
        void endStruct() override { m_scopes.pop_back(); }

    private:
        // These pointers stay valid when a sibling is inserted, because a JSON object is a std::map.
        nlohmann::json& cur() { return *m_scopes.back(); }

    private:
        const ResourceManager&       m_resources;
        std::vector<nlohmann::json*> m_scopes;
};

class BehaviorJsonReader : public BehaviorFieldVisitor {
    public:
        BehaviorJsonReader(const nlohmann::json& in, const Loader& loader) : m_loader(loader) {
            m_scopes.push_back(&in);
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

        // When the load fails, the name is kept in the field.
        void assetField(const FieldInfo& info, AssetField asset) override {
            const nlohmann::json* node = present(info.name);
            if (!node) return;
            if (!node->is_string()) {
                warnUnreadable(info.name, *node, "not an asset's name");
                return;
            }
            const std::string& name = node->get_ref<const std::string&>();
            asset.key         = name.empty() ? StorageIndex{} : loadAsset(asset.type, name, m_loader);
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
            // The value was removed or renamed.
            warnUnreadable(info.name, *node, "no value this build has");
        }

        bool beginStruct(const FieldInfo& info) override {
            if (!cur().contains(info.name) || !cur()[info.name].is_object()) return false;   // The struct keeps its values.
            m_scopes.push_back(&cur()[info.name]);
            return true;
        }
        void endStruct() override { m_scopes.pop_back(); }

    private:
        const nlohmann::json& cur() { return *m_scopes.back(); }

        // What the current object holds under the name, or null. The field then keeps its value.
        const nlohmann::json* present(const char* name) {
            const auto it = cur().find(name);
            return it == cur().end() ? nullptr : &*it;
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
        Loader                             m_loader;
        std::vector<const nlohmann::json*> m_scopes;
};

} // namespace

nlohmann::json save(const ScriptComponent& sc, const ResourceManager& resources) {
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
        nlohmann::json props = nlohmann::json::parse(kept.properties, nullptr, false);
        if (props.is_discarded()) props = nlohmann::json::object();
        behaviors.push_back({{"type", kept.type}, {"properties", std::move(props)}});
    };

    for (size_t at = 0; at < sc.behaviors.size(); ++at) {
        while (next < held.size() && held[next]->constructedBefore <= at) emitHeld(*held[next++]);
        const std::unique_ptr<BehaviorBase>& behavior = sc.behaviors[at];
        if (!behavior) continue;
        nlohmann::json props = nlohmann::json::object();
        BehaviorJsonWriter writer(props, resources);
        // The writer only reads, so the cast is safe.
        const_cast<BehaviorBase&>(*behavior).visitFields(writer);
        behaviors.push_back({{"type", behavior->typeName()}, {"properties", std::move(props)}});
    }
    while (next < held.size()) emitHeld(*held[next++]);
    return {{"behaviors", std::move(behaviors)}};
}

void load(const nlohmann::json& j, ScriptComponent& sc, const Loader& loader) {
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
            std::string properties = props ? props->dump() : std::string{"{}"};
            sc.unknown.push_back({type, std::move(properties), sc.behaviors.size()});
            continue;
        }
        if (props) {
            BehaviorJsonReader reader(*props, loader);
            behavior->visitFields(reader);
        }
        sc.behaviors.push_back(std::move(behavior));
    }
}

void unreadBehaviorFields(const nlohmann::json& script, std::set<std::string>& out) {
    const auto behaviors = script.find("behaviors");
    if (behaviors == script.end() || !behaviors->is_array()) return;
    // A new behavior names no asset, so an empty manager will do.
    const ResourceManager noAssets;
    for (const nlohmann::json& entry : *behaviors) {
        const auto type       = entry.find("type");
        const auto properties = entry.find("properties");
        if (type == entry.end() || !type->is_string() || properties == entry.end()) continue;

        // Kept as text with every key, and load() has already reported it.
        const std::string name = type->get<std::string>();
        if (!BehaviorRegistry::contains(name)) continue;
        nlohmann::json written = nlohmann::json::object();
        BehaviorJsonWriter writer(written, noAssets);
        BehaviorRegistry::create(name)->visitFields(writer);
        ReflectJson::unreadKeys(*properties, written, "Script." + name, out);
    }
}

} // namespace Vkm::Engine::ComponentSerializer

namespace Vkm::Engine::SceneAssets {

namespace {

class BehaviorAssetRefs : public BehaviorFieldVisitor {
    public:
        BehaviorAssetRefs(
            std::vector<std::pair<AssetType, std::string>>& refs,
            const ResourceManager& resources
        )
            : m_refs(refs)
            , m_resources(resources)
        {}
        ~BehaviorAssetRefs() override = default;

        BehaviorAssetRefs(const BehaviorAssetRefs& other) = delete;
        BehaviorAssetRefs& operator=(const BehaviorAssetRefs& other) = delete;

        BehaviorAssetRefs(BehaviorAssetRefs && other) = delete;
        BehaviorAssetRefs& operator=(BehaviorAssetRefs && other) = delete;

    public:
        void field(const FieldInfo& info, float& value)       override {}
        void field(const FieldInfo& info, int& value)         override {}
        void field(const FieldInfo& info, bool& value)        override {}
        void field(const FieldInfo& info, glm::vec2& value)   override {}
        void field(const FieldInfo& info, glm::vec3& value)   override {}
        void field(const FieldInfo& info, glm::vec4& value)   override {}
        void field(const FieldInfo& info, glm::quat& value)   override {}
        void field(const FieldInfo& info, std::string& value) override {}

        void enumField(
            const FieldInfo& info,
            int& index,
            const char* const* names,
            std::size_t count
        ) override {}

        void assetField(const FieldInfo& info, AssetField asset) override {
            std::string name = asset.key
                ? m_resources.nameOf(asset.type, asset.key)
                : asset.missingName.str();
            if (!name.empty()) m_refs.emplace_back(asset.type, std::move(name));
        }

        // The assets of a prefab are named in the prefab's own file.
        void prefabField(const FieldInfo& info, std::string& path) override {}

        bool beginStruct(const FieldInfo& info) override { return true; }
        void endStruct() override {}

    private:
        std::vector<std::pair<AssetType, std::string>>& m_refs;
        const ResourceManager&                          m_resources;
};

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
#define VKM_NAMED_ASSET(tag, Asset, label, dir, cooked) \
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
    BehaviorAssetRefs behaviorRefs(names, resources);
    for (const auto& behavior : script.behaviors) {
        if (!behavior) continue;
        // This visitor only reads.
        behavior->visitFields(behaviorRefs);
    }
    // A behavior that is kept as text names assets too.
    for (const UnknownBehavior& held : script.unknown) {
        collectAssetNames(nlohmann::json::parse(held.properties, nullptr, false), resources, names);
    }
}

} // namespace Vkm::Engine::SceneAssets
