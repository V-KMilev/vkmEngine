#define VKM_LOG_CATEGORY "IO"

#include "io/scene/scene_serializer.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <limits>
#include <memory>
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
#include "ecs/entity.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/prefab_instances.h"
#include "ecs/scene.h"
#include "io/asset/asset_loader.h"
#include "io/asset/texture_uses.h"
#include "io/json/json_file.h"
#include "io/json/json_number.h"
#include "io/scene/component_serializer.h"
#include "io/scene/prefab.h"
#include "io/scene/scene_components.h"
#include "io/scene/scene_load.h"
#include "io/scene/scene_names.h"
#include "io/scene/unread_keys.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine::SceneSerializer {

namespace {

uint32_t sceneSlotName(EntityId e) { return e.slot(); }

using nlohmann::json;
namespace CS = ComponentSerializer;

constexpr int FILE_FORMAT_VERSION = 5;  ///< A file of a newer version is refused.

constexpr std::initializer_list<const char*> DOCUMENT_KEYS = {
    "version",
    "entities",
    "environment",
    "physics"
};  ///< The top-level keys. Any other gets a warning.

template<typename T>
void loadInto(const json& src, const char* key, Scene& s, EntityId e, const CS::Resolver& resolver) {
    const auto it = src.find(key);
    if (it == src.end()) return;

    T component;
    try {
        CS::load(*it, component, resolver);
    } catch (const std::exception& error) {
        // nlohmann's message does not say where the error is. The caller adds the entity.
        throw std::runtime_error(std::string("component '") + key + "': " + error.what());
    }
    // The root of a prefab instance is read twice, from the prefab and then from the scene, and SparseSet::add would keep the first value.
    if (T* existing = s.tryGet<T>(e)) *existing = std::move(component);
    else                               s.add(e, std::move(component));
}

} // namespace

void saveComponents(const Scene& s, EntityId id, json& c, const ResourceManager& r, const EntityNamer& name) {
    const CS::Namer namer{r, name};
#define VKM_SCENE_SAVE(Type, Key) if (const Type* v = s.tryGet<Type>(id)) c[Key] = CS::save(*v, namer);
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
#define VKM_SCENE_LOAD(Type, Key) loadInto<Type>(src, Key, s, e, resolver);
    VKM_SCENE_COMPONENTS(VKM_SCENE_LOAD)
#undef VKM_SCENE_LOAD

    if (!src.contains(sceneKey<ScriptComponent>())) return;
    const auto& unknown = unknownBehaviorNames(s.get<ScriptComponent>(e));
    for (const auto& [type, name] : unknown) loadAsset(type, name, loader);
}

namespace {

bool uidOf(const std::string& key, uint32_t& uid) {
    const char* last = key.data() + key.size();
    const auto [stop, ec] = std::from_chars(key.data(), last, uid);
    // The whole key must be a number. strtoul would read "head" as 0, which is the root.
    return ec == std::errc{} && stop == last;
}

void instanceToJson(const Scene& scene, EntityId root, const PrefabInstance& instance, json& entry) {
    entry["prefab"] = instance.source;
    json overrides = Prefab::overridesToJson(instance.overrides);
    if (!overrides.empty()) entry["overrides"] = std::move(overrides);

    // So that a reference to an entity inside the instance still finds it after a load.
    json slots = json::object();
    for (const auto& [uid, slot] : Prefab::builtSlotsOf(scene, root)) slots[std::to_string(uid)] = slot;
    if (!slots.empty()) entry["slots"] = std::move(slots);
}

struct InstanceRecord {
    PrefabInstance     instance;
    Prefab::BuiltSlots slots;  ///< By uid.
};

InstanceRecord instanceFromJson(const json& entry, const char* source, size_t& unusable) {
    InstanceRecord record;
    record.instance.source = entry.value("prefab", std::string{});

    if (const auto overrides = entry.find("overrides"); overrides != entry.end()) {
        record.instance.overrides = Prefab::overridesFromJson(*overrides, source);
    }

    const auto slots = entry.find("slots");
    if (slots == entry.end()) return record;
    if (!slots->is_object()) {
        ++unusable;
        return record;
    }
    for (const auto& [key, slot] : slots->items()) {
        uint32_t uid = 0;
        const uint64_t at = slot.is_number_unsigned() ? slot.get<uint64_t>() : 0;
        const bool holdable = at != 0 && at <= SlotAllocator::MAX_CLAIMED_INDEX;
        if (!uidOf(key, uid) || uid == PrefabEntity::ROOT || !holdable) {
            ++unusable;
            continue;
        }
        record.slots[uid] = static_cast<uint32_t>(at);
    }
    return record;
}

void saveBySlot(const Scene& s, EntityId id, json& c, const ResourceManager& r) {
    // The slot of a deleted entity goes to the next one that is made, which the reference would then point to.
    auto bySlot = [&s](EntityId e) { return s.isAlive(e) ? sceneSlotName(e) : 0u; };
    const EntityNamer name(bySlot);
    saveComponents(s, id, c, r, name);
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

    for (const EntityId id : entitiesInWalkOrder(scene)) {
        // The entities inside an instance come from the prefab file.
        if (Prefab::isInsideInstance(scene, id)) continue;

        json entity;
        entity["id"] = id.slot();
        json components = json::object();

        saveBySlot(scene, id, components, resources);

        // The root's Transform and Hierarchy are still data of the scene.
        if (const PrefabInstance* instance = scene.tryGet<PrefabInstance>(id)) {
            json transform = std::move(components[sceneKey<Transform>()]);
            json hierarchy = std::move(components[sceneKey<Hierarchy>()]);
            components = json::object();
            if (!transform.is_null()) components[sceneKey<Transform>()] = std::move(transform);
            if (!hierarchy.is_null()) components[sceneKey<Hierarchy>()] = std::move(hierarchy);
            instanceToJson(scene, id, *instance, entity);
        }

        entity["components"] = std::move(components);
        doc["entities"].push_back(std::move(entity));
    }

    doc["environment"] = ComponentSerializer::save(scene.environment());
    doc["physics"]     = ComponentSerializer::save(scene.physics());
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

struct Instances {
    std::vector<std::pair<EntityId, Prefab::BuiltSlots>> roots;           ///< Of each instance, with the slot for each of its uids.
    uint32_t                                             placedPast = 0;  ///< One more than the highest slot that the file gives to an entity of an instance.
    size_t                                               unplaced   = 0;  ///< How many slots in the file no entity of its instance could get.
    std::set<std::string>                                drift;           ///< The overrides that no longer fit their prefabs.
};

void linkParents(
    Scene& staging,
    const std::vector<std::pair<uint32_t, uint32_t>>& parentLinks,
    const char* source
) {
    for (const auto& [child, parent] : parentLinks) {
        if (!staging.liveAt(parent)) {
            LOG_WARNING("Parent slot %u not found in '%s'; entity %u left as root", parent, source, child);
            continue;
        }
        HierarchyOperations::setParent(staging, staging.liveAt(child), staging.liveAt(parent));
    }
}

// The world is ready only when the image of the sky is, and a cook finds it here.
void loadSkyImage(const SkySettings& sky, const Loader& loader) {
    loadTexture(sky.hdrPath, textureUseOf(sky, "hdrPath"), loader);
}

void readSettings(const json& doc, Scene& staging, UnreadKeys& unread, ReadPlace& place) {
    place.block = "environment";
    if (auto it = doc.find("environment"); it != doc.end()) {
        ComponentSerializer::load(*it, staging.environment());
        collectUnreadSettings<Environment>(*it, place.block, unread);
    }
    place.block = "physics";
    if (auto it = doc.find("physics"); it != doc.end()) {
        ComponentSerializer::load(*it, staging.physics());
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

    static const std::array<Phase, 5> PHASES;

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

    size_t instanceCount() const { return instances.roots.size(); }

    size_t noSteps() const { return 0; }

    void makeEntityOf(size_t entry) {
        byEntry.push_back(makeEntity(entries()[entry], staging, unmade));
    }

    void endEntities() {
        sayUnmade(unmade, source.c_str());
        entities = staging.entityCount();
    }

    // Before any instance is built, so that a reference to an entity inside one is found once all are built.
    void recordInstanceOf(size_t entry) {
        const EntityId root = byEntry[entry];
        if (!root || !entries()[entry].contains("prefab")) return;
        place.entity = root.slot();
        InstanceRecord record = instanceFromJson(entries()[entry], source.c_str(), instances.unplaced);
        for (const auto& placed : record.slots) {
            instances.placedPast = std::max(instances.placedPast, placed.second + 1);
        }
        staging.add(root, std::move(record.instance));
        instances.roots.emplace_back(root, std::move(record.slots));
    }

    void endRecords() {
        // An entity without a slot in the file then never takes one that another is waiting for.
        staging.reserveSlotsBelow(instances.placedPast);
    }

    // When the prefab cannot be opened, empty entities stand in its slots, so that references stay valid and the next save writes the slots back.
    void buildInstanceAt(size_t index) {
        const auto& [root, slots] = instances.roots[index];
        place.entity = root.slot();
        std::set<uint32_t> named;  // The second of two uids with the same slot cannot get it.
        for (const auto& placed : slots) {
            const bool taken = staging.liveAt(placed.second) || !named.insert(placed.second).second;
            instances.unplaced += taken ? 1 : 0;
        }
        // The reference stays valid, because a prefab file holds no instances.
        const PrefabInstance& instance = staging.get<PrefabInstance>(root);
        if (Prefab::instantiateInto(staging, loader, instance, root, {&slots, &instances.drift})) return;
        for (const auto& [uid, slot] : slots) {
            if (staging.liveAt(slot)) continue;
            const EntityId stand = staging.createEntityAt(slot);
            staging.add(stand, Transform{});
            staging.add(stand, PrefabEntity{uid});
            HierarchyOperations::setParent(staging, stand, root);
        }
        loader.reportFailure(
            "Scene",
            "prefab '" + instance.source + "'",
            "could not be opened, so the instance's entities stand empty - the reference, its overrides and "
                "slots are kept, so restoring the file and loading again brings the subtree back"
        );
    }

    void endInstances() {
        staging.reserveSlotsBelow(0);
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
        collectUnread(components, unread);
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
        linkParents(staging, parentLinks, source.c_str());
        readSettings(doc, staging, unread, place);
        loadSkyImage(staging.environment().sky, loader);
    }
};

const std::array<SceneBuild::State::Phase, 5> SceneBuild::State::PHASES = {{
    {&State::entryCount,    &State::makeEntityOf,     &State::endEntities},
    {&State::entryCount,    &State::recordInstanceOf, &State::endRecords},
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
        doc = json::parse(text);
    } catch (const std::exception& e) {
        LOG_ERROR("SceneSerializer::loadFromString JSON parse error: %s", e.what());
        return false;
    }

    SceneBuild build(doc, resources, "<memory>");
    return build.finish(scene);
}

} // namespace Vkm::Engine::SceneSerializer
