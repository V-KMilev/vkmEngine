#define VKM_LOG_CATEGORY "IO"

#include "io/scene/scene_serializer.h"

#include <algorithm>
#include <array>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_log/assert.h"
#include "vkm_log/logger.h"

#include "base/container/slot_allocator.h"
#include "base/profiler.h"
#include "ecs/component/prefab/prefab_entity.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/script/script_component.h"
#include "ecs/entity.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/prefab_instances.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "ecs/settings/physics_settings.h"
#include "io/asset/asset_loader.h"
#include "io/asset/texture_uses.h"
#include "io/json/json_file.h"
#include "io/json/json_number.h"
#include "io/json/reflect_json.h"
#include "io/scene/asset_refs.h"
#include "io/scene/component_serializer.h"
#include "io/scene/prefab.h"
#include "io/scene/scene_components.h"
#include "io/scene/scene_load.h"
#include "io/scene/scene_names.h"
#include "io/scene/unread_keys.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine::SceneSerializer {

namespace {

using nlohmann::json;
namespace CS = ComponentSerializer;

constexpr int FILE_FORMAT_VERSION = 6;  ///< A file of a newer version is refused.

constexpr std::initializer_list<const char*> DOCUMENT_KEYS = {
    "version",
    "entities",
    "environment",
    "physics"
};  ///< The top-level keys. Any other gets a warning.

} // namespace

void saveComponents(const Scene& s, EntityId id, json& c, const CS::Namer& namer) {
#define VKM_SCENE_SAVE(Type, Key) CS::saveFrom<Type>(s, id, Key, c, namer);
    VKM_SCENE_COMPONENTS(VKM_SCENE_SAVE)
#undef VKM_SCENE_SAVE

    // Read by the caller in a second pass, because the parent may not exist yet during a load.
    if (const Hierarchy* h = s.tryGet<Hierarchy>(id)) c[sceneKey<Hierarchy>()] = CS::save(*h);
}

void loadComponents(
    const json& src,
    Scene& s,
    EntityId e,
    const Loader& loader,
    const EntityResolver& resolve
) {
    const CS::Resolver resolver{loader, resolve};
#define VKM_SCENE_LOAD(Type, Key) CS::loadInto<Type>(src, Key, s, e, resolver);
    VKM_SCENE_COMPONENTS(VKM_SCENE_LOAD)
#undef VKM_SCENE_LOAD

    if (!src.contains(sceneKey<ScriptComponent>())) return;
    const ScriptComponent& script = s.get<ScriptComponent>(e);
    for (const auto& [type, name] : unknownBehaviorNames(script)) loadAsset(type, name, loader);
    SceneAssets::forEachPrefabRef(script, [&](const std::string& path) { Prefab::preload(s, loader, path); });
}

namespace {

void instanceToJson(const Scene& scene, EntityId root, const EntityNamer& name, json& entry) {
    const PrefabInstance& instance = scene.get<PrefabInstance>(root);
    entry["prefab"] = instance.source;
    json overrides = Prefab::overridesToJson(instance.overrides, name);
    if (!overrides.empty()) entry["overrides"] = std::move(overrides);

    // So that a reference to an entity inside the instance still finds it after a load.
    json slots = json::object();
    for (const auto& [uid, slot] : Prefab::builtSlotsOf(scene, root)) slots[std::to_string(uid)] = slot;
    if (!slots.empty()) entry["slots"] = std::move(slots);
}

Prefab::BuiltSlots slotsFromJson(const json& entry, size_t& unusable) {
    Prefab::BuiltSlots built;
    const auto slots = entry.find("slots");
    if (slots == entry.end()) return built;
    if (!slots->is_object()) {
        ++unusable;
        return built;
    }
    for (const auto& [key, slot] : slots->items()) {
        const std::optional<uint32_t> uid = Prefab::uidOfKey(key);
        const uint64_t at = slot.is_number_unsigned() ? slot.get<uint64_t>() : 0;
        const bool holdable = at != 0 && at <= SlotAllocator::MAX_CLAIMED_INDEX;
        if (!uid || *uid == PrefabEntity::ROOT || !holdable) {
            ++unusable;
            continue;
        }
        built[*uid] = static_cast<uint32_t>(at);
    }
    return built;
}

// A load links the children in file order, so this order keeps the order of the siblings.
std::vector<EntityId> entitiesInWalkOrder(const Scene& scene) {
    std::vector<EntityId> order;
    order.reserve(scene.entityCount());
    scene.forEachEntity([&](EntityId id) {
        const Hierarchy* node = scene.tryGet<Hierarchy>(id);
        if (node && scene.isAlive(node->parent())) return;

        const size_t first = order.size();
        order.push_back(id);
        for (size_t i = first; i < order.size(); ++i) {
            HierarchyOperations::forEachChild(
                scene,
                order[i],
                [&](EntityId child) { order.push_back(child); }
            );
        }
    });
    return order;
}

json buildSceneJson(const Scene& scene, const ResourceManager& resources) {
    json doc;
    doc["version"]  = FILE_FORMAT_VERSION;
    doc["entities"] = json::array();

    // The slot of a deleted entity goes to the next one that is made, which the reference would then point to.
    auto bySlot = [&](EntityId e) { return scene.isAlive(e) ? e.slot() : 0u; };
    const EntityNamer name(bySlot);
    for (const EntityId id : entitiesInWalkOrder(scene)) {
        // The prefab's file has them.
        if (Prefab::isPrefabPart(scene, id)) continue;

        json entity;
        entity["id"] = id.slot();
        json components = json::object();
        saveComponents(scene, id, components, {resources, name});

        // The root's Transform and Hierarchy are still data of the scene.
        if (scene.has<PrefabInstance>(id)) {
            json transform = std::move(components[sceneKey<Transform>()]);
            json hierarchy = std::move(components[sceneKey<Hierarchy>()]);
            components = json::object();
            if (!transform.is_null()) components[sceneKey<Transform>()] = std::move(transform);
            if (!hierarchy.is_null()) components[sceneKey<Hierarchy>()] = std::move(hierarchy);
            instanceToJson(scene, id, name, entity);
        }

        entity["components"] = std::move(components);
        doc["entities"].push_back(std::move(entity));
    }

    doc["environment"] = ReflectJson::toJson(scene.environment());
    doc["physics"]     = ReflectJson::toJson(scene.physics());
    return doc;
}

struct ReadPlace {
    uint32_t    entity = 0;           ///< Being read, or 0 outside the entities.
    const char* block  = "entities";  ///< Being read while no entity is.
};

struct Unmade {
    size_t unusable  = 0;  ///< Entries with the id 0, or with one above the highest slot that createEntityAt() makes.
    size_t duplicate = 0;  ///< Entries with an id that an earlier entry already has.
};

// Before any component is read, so that every reference finds its entity.
EntityId makeEntity(const json& entry, Scene& staging, Unmade& unmade) {
    const uint32_t id = numberAt(entry, "id", 0u);
    // Counted apart, so that the warning can say what was wrong.
    if (staging.liveAt(id)) {
        ++unmade.duplicate;
        return {};
    }
    const EntityId entity = staging.createEntityAt(id);
    if (!entity) ++unmade.unusable;
    return entity;
}

void sayUnmade(const Unmade& unmade, const char* source) {
    if (unmade.unusable > 0) {
        LOG_WARNING(
            "%zu entity record(s) in '%s' skipped: id 0 is the reserved slot and "
                "an id above %u is not one this build will size the slot table to",
            unmade.unusable,
            source,
            SlotAllocator::MAX_CLAIMED_INDEX
        );
    }
    if (unmade.duplicate > 0) {
        LOG_WARNING(
            "%zu entity record(s) in '%s' skipped: the id was already taken by an earlier record",
            unmade.duplicate,
            source
        );
    }
}

struct PlacedInstance {
    EntityId           root;
    const json*        entry = nullptr;
    Prefab::BuiltSlots slots;            ///< Of its parts in the file, by uid.
    Prefab::Parts      parts;
};

struct Instances {
    std::vector<PlacedInstance> placed;
    uint32_t                    placedPast = 0;  ///< One more than the highest slot that the file gives to an entity of an instance.
    size_t                      unplaced   = 0;  ///< How many slots in the file no entity of its instance could get.
    std::set<std::string>       drift;           ///< The overrides that no longer fit their prefabs.
};

// The root of the instance whose prefab no longer has the part of this slot.
EntityId rootWithoutPart(const Instances& instances, uint32_t slot) {
    for (const PlacedInstance& placed : instances.placed) {
        for (const auto& part : placed.slots) {
            if (part.second == slot) return placed.root;
        }
    }
    return {};
}

void linkParents(
    Scene& staging,
    const std::vector<std::pair<uint32_t, uint32_t>>& parentLinks,
    const Instances& instances,
    const char* source
) {
    for (const auto& [child, slot] : parentLinks) {
        const EntityId entity = staging.liveAt(child);
        if (const EntityId parent = staging.liveAt(slot)) {
            HierarchyOperations::setParent(staging, entity, parent);
        } else if (const EntityId root = rootWithoutPart(instances, slot)) {
            Prefab::hangOnRoot(staging, entity, root);
        } else {
            LOG_WARNING("Parent slot %u not found in '%s'; entity %u left as root", slot, source, child);
        }
    }
}

// The world is ready only when the image of the sky is, and a cook finds it here.
void loadSkyImage(const SkySettings& sky, const Loader& loader) {
    loadTexture(sky.hdrPath, textureUseOf(sky, "hdrPath"), loader);
}

void readSettings(const json& doc, Scene& staging, UnreadKeys& unread, ReadPlace& place) {
    place.block = "environment";
    if (auto it = doc.find("environment"); it != doc.end()) {
        ReflectJson::loadFields(*it, staging.environment(), ReflectJson::PlainData{});
        collectUnreadSettings<Environment>(*it, place.block, unread);
    }
    place.block = "physics";
    if (auto it = doc.find("physics"); it != doc.end()) {
        ReflectJson::loadFields(*it, staging.physics(), ReflectJson::PlainData{});
        collectUnreadSettings<PhysicsSettings>(*it, place.block, unread);
    }
}

} // namespace

struct SceneBuild::State {
    struct Phase {
        size_t (State::*count)() const;
        void (State::*step)(size_t);
        void (State::*end)();
    };

    static const std::array<Phase, 6> PHASES;

    State(const json& document, const Loader& load, std::string from)
        : doc(document)
        , loader(load)
        , source(std::move(from)) {}

    const json& doc;
    Loader      loader;
    std::string source;
    Scene       staging;

    size_t phase  = 0;      ///< An index into PHASES. Past the last one when the scene is built.
    size_t next   = 0;      ///< The next entry or instance in this phase.
    bool   failed = false;

    std::vector<EntityId>                      byEntry;  ///< Null for an entry that was skipped.
    Unmade                                     unmade;
    Instances                                  instances;
    std::vector<std::pair<uint32_t, uint32_t>> parentLinks;
    size_t                                     entities = 0;
    ReadPlace                                  place;
    UnreadKeys                                 unread;   ///< Of the whole file, so that each gets one warning and not one for each entity.

    bool isDone() const { return failed || phase == PHASES.size(); }

    void step() {
        const Phase& now = PHASES[phase];
        if (next < (this->*now.count)()) {
            (this->*now.step)(next++);
            return;
        }
        (this->*now.end)();
        ++phase;
        next = 0;
    }

    const json& entries() const { return doc["entities"]; }

    size_t entryCount() const { return entries().size(); }

    size_t instanceCount() const { return instances.placed.size(); }

    size_t noSteps() const { return 0; }

    void makeEntityOf(size_t entry) {
        byEntry.push_back(makeEntity(entries()[entry], staging, unmade));
    }

    void endEntities() {
        sayUnmade(unmade, source.c_str());
        entities = staging.entityCount();
    }

    void recordInstanceOf(size_t entry) {
        const EntityId root = byEntry[entry];
        const json& record  = entries()[entry];
        if (!root || !record.contains("prefab")) return;
        place.entity = root.slot();
        staging.add(root, PrefabInstance{record.value("prefab", std::string{}), {}});
        instances.placed.push_back({root, &record, slotsFromJson(record, instances.unplaced), {}});
        for (const auto& part : instances.placed.back().slots) {
            instances.placedPast = std::max(instances.placedPast, part.second + 1);
        }
    }

    void endRecords() {
        // An entity without a slot in the file then never takes one that another is waiting for.
        staging.reserveSlotsBelow(instances.placedPast);
    }

    // Of all instances before any is built, because an override can name a part of a later one.
    void makePartsOf(size_t index) {
        PlacedInstance& placed = instances.placed[index];
        place.entity = placed.root.slot();
        std::set<uint32_t> named;  // The second of two uids with the same slot cannot get it.
        for (const auto& part : placed.slots) {
            const bool taken = staging.liveAt(part.second) || !named.insert(part.second).second;
            instances.unplaced += taken ? 1 : 0;
        }
        const std::string& prefab = staging.get<PrefabInstance>(placed.root).source;
        placed.parts = Prefab::makeParts(staging, prefab, placed.root, &placed.slots);
    }

    void endParts() {
        staging.reserveSlotsBelow(0);
    }

    // The parts of one that cannot be built stand empty in their slots, so that references stay valid and the next save writes the slots back.
    void buildInstanceAt(size_t index) {
        const PlacedInstance& placed = instances.placed[index];
        place.entity = placed.root.slot();
        // The reference stays valid, because a prefab file holds no instances.
        PrefabInstance& instance = staging.get<PrefabInstance>(placed.root);
        if (const auto overrides = placed.entry->find("overrides"); overrides != placed.entry->end()) {
            auto bySavedSlot   = [this](uint32_t slot) { return savedSlot(slot); };
            instance.overrides = Prefab::overridesFromJson(*overrides, EntityResolver(bySavedSlot), source.c_str());
        }
        if (Prefab::buildParts(staging, loader, instance, placed.parts, &instances.drift)) return;
        loader.reportFailure(
            "Scene",
            "prefab '" + instance.source + "'",
            "could not be opened, so the instance's entities stand empty - the reference, its overrides and "
                "slots are kept, so restoring the file and loading again brings the subtree back"
        );
    }

    void endInstances() {
        for (const std::string& message : instances.drift) LOG_WARNING(
            "%s (kept, not applied)",
            message.c_str()
        );
        if (instances.unplaced == 0) return;
        LOG_WARNING(
            "%zu prefab instance slot(s) in '%s' name no slot or one another entity holds; those "
                "entities were built elsewhere, or not at all where the prefab would not open, so what "
                "named them by slot may name another",
            instances.unplaced,
            source.c_str()
        );
    }

    void readEntryOf(size_t entry) {
        const EntityId entity = byEntry[entry];
        if (!entity) return;
        place.entity = entity.slot();
        static const json noComponents = json::object();
        // value() would copy the whole block of components.
        const auto it = entries()[entry].find("components");
        const json& components = (it != entries()[entry].end()) ? *it : noComponents;
        if (!components.is_object()) throw std::runtime_error("its 'components' is no object");

        auto bySavedSlot = [this](uint32_t slot) { return savedSlot(slot); };
        loadComponents(components, staging, entity, loader, EntityResolver(bySavedSlot));
        if (const auto hierarchy = components.find(sceneKey<Hierarchy>()); hierarchy != components.end()) {
            const uint32_t parent = CS::loadParentIndex(*hierarchy);
            const bool     linked = parent != std::numeric_limits<uint32_t>::max() && parent != 0;
            if (linked) parentLinks.emplace_back(entity.slot(), parent);
        }
        collectUnread(components, entity.slot(), unread);
    }

    EntityId savedSlot(uint32_t slot) const {
        const EntityId entity = staging.liveAt(slot);
        if (!entity) {
            LOG_WARNING(
                "'%s' names entity slot %u, which it does not hold; that reference is left empty",
                source.c_str(),
                slot
            );
        }
        return entity;
    }

    void endEntries() {
        place.entity = 0;
    }

    void linkAndSettle() {
        linkParents(staging, parentLinks, instances, source.c_str());
        readSettings(doc, staging, unread, place);
        loadSkyImage(staging.environment().sky, loader);
    }
};

const std::array<SceneBuild::State::Phase, 6> SceneBuild::State::PHASES = {{
    {&State::entryCount,    &State::makeEntityOf,     &State::endEntities},
    {&State::entryCount,    &State::recordInstanceOf, &State::endRecords},
    {&State::instanceCount, &State::makePartsOf,      &State::endParts},
    {&State::instanceCount, &State::buildInstanceAt,  &State::endInstances},
    {&State::entryCount,    &State::readEntryOf,      &State::endEntries},
    {&State::noSteps,       nullptr,                  &State::linkAndSettle},
}};

SceneBuild::SceneBuild(const json& doc, const Loader& loader, std::string source)
    : m_state(std::make_unique<State>(doc, loader, std::move(source)))
{
    State& build = *m_state;
    if (!readsFormatVersion(doc, FILE_FORMAT_VERSION, "Scene", build.source.c_str())) {
        build.failed = true;
        return;
    }
    if (!doc.contains("entities") || !doc["entities"].is_array()) {
        LOG_ERROR("Missing or invalid 'entities' array in '%s'", build.source.c_str());
        build.failed = true;
        return;
    }
    collectUnreadBlocks(doc, DOCUMENT_KEYS, build.unread);
    build.byEntry.reserve(doc["entities"].size());
}

SceneBuild::~SceneBuild() = default;

bool SceneBuild::done() const {
    VKM_ASSERT(m_state, "a scene build is asked after its finish()");
    return m_state->isDone();
}

void SceneBuild::step() {
    VKM_ASSERT(m_state, "a scene build goes on after its finish()");
    State& build = *m_state;
    if (build.isDone()) return;
    try {
        build.step();
    } catch (const std::exception& e) {
        if (build.place.entity != 0) {
            LOG_ERROR(
                "Aborted while reading entity %u of '%s': %s (live scene unchanged)",
                build.place.entity,
                build.source.c_str(),
                e.what()
            );
        } else {
            LOG_ERROR(
                "Aborted while reading the %s block of '%s': %s (live scene unchanged)",
                build.place.block,
                build.source.c_str(),
                e.what()
            );
        }
        build.failed = true;
    }
}

bool SceneBuild::build() {
    while (!done()) step();
    return !m_state->failed;
}

bool SceneBuild::finish(Scene& scene) {
    if (!build()) return false;
    State& build = *m_state;
    warnUnread(build.unread, build.source.c_str());

    scene.swap(build.staging);
    scene.compact();
    LOG_INFO(
        "Loaded scene from '%s' (%zu entities, %zu hierarchy links)",
        build.source.c_str(),
        build.entities,
        build.parentLinks.size()
    );

    // Now and on this thread, because the destructors of its behaviors are the game's code.
    m_state.reset();
    return true;
}

bool save(const Scene& scene, const ResourceManager& resources, const std::string& path) {
    PROFILE_SCOPE("SceneSerializer::save");
    json doc = buildSceneJson(scene, resources);

    if (!writeJsonFile(path, doc, "Scene")) return false;

    LOG_INFO("Saved scene to '%s' (%zu entities)", path.c_str(), doc["entities"].size());
    return true;
}

bool load(Scene& scene, const Loader& loader, const std::string& path) {
    PROFILE_SCOPE("SceneSerializer::load");
    SceneLoad load(path, loader);
    return load.finish(scene);
}

std::string saveToString(const Scene& scene, const ResourceManager& resources) {
    PROFILE_SCOPE("SceneSerializer::saveToString");
    // A number that is not finite would be written as null, which a load refuses.
    json doc = buildSceneJson(scene, resources);
    tidyNumbers(doc, "Scene");
    return doc.dump();
}

bool loadFromString(const std::string& text, Scene& scene, ResourceManager& resources) {
    PROFILE_SCOPE("SceneSerializer::loadFromString");
    json doc;
    try {
        doc = parseJson(text);
    } catch (const std::exception& e) {
        LOG_ERROR("SceneSerializer::loadFromString JSON parse error: %s", e.what());
        return false;
    }

    SceneBuild build(doc, resources, "<memory>");
    return build.finish(scene);
}

} // namespace Vkm::Engine::SceneSerializer
