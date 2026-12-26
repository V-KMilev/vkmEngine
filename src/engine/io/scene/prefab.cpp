#define VKM_LOG_CATEGORY "IO"

#include "io/scene/prefab.h"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <initializer_list>
#include <ios>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"

#include "base/fnv1a.h"
#include "ecs/scene.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/prefab/prefab_entity.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/prefab_instances.h"
#include "io/asset/asset_folder.h"
#include "io/project/roots.h"
#include "io/json/json_file.h"
#include "io/json/json_number.h"
#include "io/json/reflect_json.h"
#include "io/scene/scene_components.h"
#include "io/scene/scene_serializer.h"
#include "io/scene/unread_keys.h"
#include "io/whole_file_write.h"

namespace Vkm::Engine::Prefab {

namespace {

using nlohmann::json;

constexpr int PREFAB_FORMAT_VERSION = 6;  ///< A prefab of a newer version is refused.

constexpr int PARENTS_FROM_ONE_VERSION = 4;  ///< The first version whose entries count their parents from 1. An older file counts them from 0.

constexpr std::initializer_list<const char*> DOCUMENT_KEYS = {"version", "entities", "nextUid"};  ///< The top-level keys. Any other gets a warning.

// json::value would throw for a wrong type.
uint32_t numberOr(const json& from, const char* key, uint32_t fallback) {
    const auto it   = from.find(key);
    const bool held = it != from.end() && it->is_number_unsigned() && fitsIn<uint32_t>(*it);
    return held ? it->get<uint32_t>() : fallback;
}

// The file stores no uid for the root.
uint32_t uidAt(const json& entities, size_t index) {
    if (index == 0) return PrefabEntity::ROOT;
    return entities[index]["uid"].get<uint32_t>();
}

// The parent's number counts from 1, so the entry before this one has the number place.
bool namesEarlierParent(const json& entry, size_t place) {
    const auto parent = entry.find("parent");
    if (parent == entry.end() || !parent->is_number_unsigned()) return false;
    const auto named = parent->get<uint64_t>();
    return named >= 1 && named <= place;
}

bool acceptsPrefab(const std::string& path, const json& doc) {
    if (!readsFormatVersion(doc, PREFAB_FORMAT_VERSION, "Prefab", path.c_str())) return false;
    if (!doc.contains("entities") || !doc["entities"].is_array() || doc["entities"].empty()) {
        LOG_ERROR("Prefab '%s' has no entities", path.c_str());
        return false;
    }
    const json& entities = doc.at("entities");
    const int version    = doc.at("version").get<int>();
    if (entities.size() > 1 && version < PARENTS_FROM_ONE_VERSION) {
        LOG_ERROR(
            "Prefab '%s' is version %d, and a prefab with children is read from version %d on; make it again",
            path.c_str(),
            version,
            PARENTS_FROM_ONE_VERSION
        );
        return false;
    }
    std::set<uint32_t> seen;
    for (size_t i = 0; i < entities.size(); ++i) {
        const auto components = entities[i].find("components");
        if (!entities[i].is_object() || (components != entities[i].end() && !components->is_object())) {
            LOG_ERROR("Prefab '%s' entry %zu does not describe an entity", path.c_str(), i);
            return false;
        }
        const auto stored = entities[i].find("uid");
        const bool named  = stored != entities[i].end() && stored->is_number_unsigned()
            && fitsIn<uint32_t>(*stored);
        if (i > 0 && !named) {
            LOG_ERROR("Prefab '%s' entry %zu carries no uid", path.c_str(), i);
            return false;
        }
        // One of them could even be of the file itself.
        if (entities[i].contains("prefab")) {
            LOG_ERROR("Prefab '%s' entry %zu is an instance; a prefab holds none", path.c_str(), i);
            return false;
        }
        // An override would change both, and reading it again would stop at the first.
        const uint32_t uid = uidAt(entities, i);
        if (!seen.insert(uid).second) {
            LOG_ERROR(
                "Prefab '%s' gives uid %u to two entities; an override addresses one",
                path.c_str(),
                uid
            );
            return false;
        }

        // buildEntities links each entry without a check.
        if (i > 0 && !namesEarlierParent(entities[i], i)) {
            LOG_ERROR("Prefab '%s' entry %zu does not name an earlier entry as its parent", path.c_str(), i);
            return false;
        }
    }
    return true;
}

struct ReadPrefab {
    std::optional<FileStamp>    stamp;
    std::shared_ptr<const json> doc;              ///< Null when the file could not be read or was refused.
    uint32_t                    fingerprint = 0;  ///< See Prefab::fingerprint().
};

// By resolved path. g_readLock protects them, because a scene's load reads prefabs off the frame.
std::unordered_map<std::string, ReadPrefab> g_read;
std::mutex                                  g_readLock;

// Before a write. Some file systems store the time of a write so coarsely that the change would not be noticed.
void forgetRead(const std::filesystem::path& file) {
    const std::lock_guard<std::mutex> lock(g_readLock);
    g_read.erase(file.string());
}

ReadPrefab readPrefab(const std::string& path) {
    if (path.empty()) {
        LOG_ERROR("A prefab was asked for without a name, so none is made. Is a behavior's PrefabRef field still empty?");
        return {};
    }
    const std::string resolved = Roots::resolveProjectPath(path).string();
    ReadPrefab held;
    {
        const std::lock_guard<std::mutex> lock(g_readLock);
        if (const auto found = g_read.find(resolved); found != g_read.end()) held = found->second;
    }
    // Nothing writes into a packaged game's folder while it runs, so a spawn there asks the disk nothing.
    if (held.doc && (Roots::isPackagedGame() || isAsStamped(resolved, held.stamp))) return held;

    // Before the file is read, so that a change in between is read the next time.
    const std::optional<FileStamp> stamp = FileStamp::of(resolved);
    json doc;
    if (!readJsonFile(resolved, doc, "Prefab") || !acceptsPrefab(path, doc)) return {};

    // Once for each read of the file, not for each instance.
    SceneSerializer::UnreadKeys unread;
    SceneSerializer::collectUnreadBlocks(doc, DOCUMENT_KEYS, unread);
    const json& entities = doc.at("entities");
    for (size_t i = 0; i < entities.size(); ++i) {
        const auto components = entities[i].find("components");
        if (components != entities[i].end()) SceneSerializer::collectUnread(*components, uidAt(entities, i), unread);
    }
    SceneSerializer::warnUnread(unread, path.c_str());

    const uint32_t fingerprint = fnv1a32(doc.dump());
    ReadPrefab accepted{stamp, std::make_shared<const json>(std::move(doc)), fingerprint};
    if (stamp) {
        const std::lock_guard<std::mutex> lock(g_readLock);
        g_read[resolved] = accepted;
    }
    return accepted;
}

std::string driftMessage(const std::string& what, const PrefabOverride& o, const char* reason) {
    return "Override in '" + what + "' on entity " + std::to_string(o.uid)
        + " (" + o.component + "." + o.field + "): " + reason;
}

// Whether the loader reads the value as a field of this shape (componentShape).
bool fitsShape(const json& shape, const json& value) {
    if (const json* names = ReflectJson::enumNames(shape)) return ReflectJson::isOneOf(*names, value);
    if (shape.is_number()) return value.is_number();
    if (shape.type() != value.type()) return false;

    if (shape.is_array()) {
        // Only arrays of numbers (vec3, quat) must have the same length, because an array of objects is a list.
        if (shape.front().is_number() && shape.size() != value.size()) return false;
        for (const json& element : value) {
            if (!fitsShape(shape.front(), element)) return false;
        }
    } else if (shape.is_object()) {
        // The loader keeps the default of a key that is missing, and skips one that it does not know.
        for (const auto& [key, sub] : value.items()) {
            const auto it = shape.find(key);
            if (it != shape.end() && !fitsShape(*it, sub)) return false;
        }
    }
    return true;
}

// Merged as JSON, because a loader replaces the whole of what it reads, such as a list, and would lose the rest.
json applyOverrides(
    const json& base,
    uint32_t uid,
    const std::vector<PrefabOverride>& overrides,
    const std::string& what,
    std::set<std::string>* drift
) {
    json out = base;

    for (const PrefabOverride& o : overrides) {
        if (o.uid != uid) continue;

        const auto report = [&](const char* reason) {
            if (drift) drift->insert(driftMessage(what, o, reason));
        };

        // The instance's pose is set again after the load, so such an override would have no effect.
        if (uid == PrefabEntity::ROOT && o.component == sceneKey<Transform>()) {
            report("the root Transform is the instance's own pose");
            continue;
        }
        // It would work, but the component is one field with the whole list of behaviors, and the override would replace all of them.
        if (o.component == sceneKey<ScriptComponent>()) {
            report("behavior fields are the prefab's, not per-instance");
            continue;
        }
        // The fields are this build's, because an older file lacks those that came after it.
        const json* shape = SceneSerializer::componentShape(o.component);
        const auto held   = out.find(o.component);
        if (!shape || held == out.end() || !held->is_object()) {
            report("no such component");
            continue;
        }
        if (!shape->contains(o.field)) {
            report("no such field");
            continue;
        }

        json value;
        try {
            value = parseJson(o.value);
        } catch (const std::exception&) {
            report("value is not valid JSON");
            continue;
        }

        // A field whose type has changed would throw in the loader, and the whole instance would be lost. An unknown name would read as the default, and hide the prefab's own value.
        if (!fitsShape(shape->at(o.field), value)) {
            report("the field cannot hold this value");
            continue;
        }

        (*held)[o.field] = std::move(value);
    }

    return out;
}

} // namespace

nlohmann::json overridesToJson(const std::vector<PrefabOverride>& overrides) {
    json out = json::object();
    for (const PrefabOverride& o : overrides) {
        json value;
        try {
            value = parseJson(o.value);
        } catch (const json::parse_error& e) {
            LOG_ERROR(
                "Prefab override %s.%s is not JSON, so it is not written: %s",
                o.component.c_str(),
                o.field.c_str(),
                e.what()
            );
            continue;
        }
        out[std::to_string(o.uid)][o.component][o.field] = std::move(value);
    }
    return out;
}

std::vector<PrefabOverride> overridesFromJson(const nlohmann::json& overrides, const char* source) {
    std::vector<PrefabOverride> out;
    for (const auto& [uidKey, components] : overrides.get_ref<const json::object_t&>()) {
        // The whole key must be a number. strtoul would read "head" as 0, which is the root.
        uint32_t uid = 0;
        const char* last = uidKey.data() + uidKey.size();
        const auto [stop, ec] = std::from_chars(uidKey.data(), last, uid);
        if (ec != std::errc{} || stop != last) {
            LOG_WARNING("Override key '%s' in '%s' is not an entity uid; dropped", uidKey.c_str(), source);
            continue;
        }
        for (const auto& [component, fields] : components.get_ref<const json::object_t&>()) {
            for (const auto& [field, value] : fields.get_ref<const json::object_t&>()) {
                out.push_back(PrefabOverride{uid, component, field, value.dump()});
            }
        }
    }
    return out;
}

nlohmann::json writeEntities(
    const Scene& scene,
    const std::vector<EntityId>& entities,
    const ResourceManager& resources,
    EntityId whole,
    std::vector<EntityId>* outside
) {
    // The number is the place in the list, plus 1. Zero means none.
    std::unordered_map<uint32_t, size_t> placeOf;
    for (size_t i = 0; i < entities.size(); ++i) placeOf[entities[i].slot()] = i;
    const auto byPlace = [&](EntityId e) -> uint32_t {
        const auto it = placeOf.find(e.slot());
        return it != placeOf.end() && entities[it->second] == e ? static_cast<uint32_t>(it->second) + 1 : 0u;
    };
    auto byPlaceOrOutside = [&](EntityId e) -> uint32_t {
        const uint32_t place = byPlace(e);
        if (place || !outside) return place;
        outside->push_back(e);
        return static_cast<uint32_t>(entities.size() + outside->size());
    };
    const EntityNamer name(byPlaceOrOutside);

    json out = json::array();
    for (const EntityId id : entities) {
        json components = json::object();
        SceneSerializer::saveComponents(scene, id, components, resources, name);
        // Hierarchy has the parent as a slot. The entry gets it below, as a number.
        components.erase(sceneKey<Hierarchy>());

        json entry;
        // An instance is written as a reference, as in a scene.
        const PrefabInstance* instance = id != whole ? scene.tryGet<PrefabInstance>(id) : nullptr;
        if (instance) {
            json pose = std::move(components[sceneKey<Transform>()]);
            components = json::object();
            if (!pose.is_null()) components[sceneKey<Transform>()] = std::move(pose);
            entry["prefab"] = instance->source;
            if (!instance->overrides.empty()) entry["overrides"] = overridesToJson(instance->overrides);
        }
        entry["components"] = std::move(components);
        if (const uint32_t parent = byPlace(HierarchyOperations::parentOf(scene, id))) entry["parent"] = parent;
        out.push_back(std::move(entry));
    }
    return out;
}

bool buildEntities(
    Scene& scene,
    const Loader& loader,
    const nlohmann::json& entities,
    const std::vector<EntityId>& made,
    const std::string& source
) {
    auto byPlace = [&](uint32_t place) -> EntityId {
        return place <= made.size() ? made[place - 1] : EntityId{};
    };
    const EntityResolver resolve(byPlace);

    for (size_t i = 0; i < entities.size(); ++i) {
        const json& entry     = entities[i];
        const EntityId entity = made[i];
        // A malformed entry throws, which fails this build only.
        try {
            if (const auto components = entry.find("components"); components != entry.end()) {
                SceneSerializer::loadComponents(*components, scene, entity, loader, resolve);
            }
            if (const auto prefab = entry.find("prefab"); prefab != entry.end()) {
                PrefabInstance instance;
                instance.source = prefab->get<std::string>();
                if (const auto held = entry.find("overrides"); held != entry.end()) {
                    instance.overrides = overridesFromJson(*held, source.c_str());
                }
                scene.add(entity, PrefabInstance{instance});
                if (!instantiateInto(scene, loader, instance, entity)) return false;
            }
        } catch (const std::exception& e) {
            LOG_ERROR("'%s' entry %zu could not be built: %s", source.c_str(), i, e.what());
            return false;
        }
        if (const EntityId parent = resolve(numberOr(entry, "parent", 0u))) {
            HierarchyOperations::setParent(scene, entity, parent);
        }
    }
    return true;
}

namespace {

// Prefabs do not nest.
bool isSavable(
    const Scene& scene,
    EntityId root,
    const std::vector<EntityId>& subtree,
    const std::string& path
) {
    // It would be written as a reference, which acceptsPrefab refuses.
    const auto inside = std::find_if(subtree.begin() + 1, subtree.end(), [&](EntityId id) {
        return scene.has<PrefabInstance>(id);
    });
    if (inside != subtree.end()) {
        LOG_ERROR(
            "Prefab::save: '%s' contains a prefab instance; nested prefabs are not supported",
            path.c_str()
        );
        return false;
    }
    // An entity inside another instance belongs to that instance's prefab.
    if (isInsideInstance(scene, root)) {
        LOG_ERROR(
            "Prefab::save: '%s' is part of a prefab instance; nested prefabs are not supported",
            path.c_str()
        );
        return false;
    }
    // Its empty entities would replace the prefab's own.
    if (isUnbuiltInstance(scene, root)) {
        LOG_ERROR("Prefab::save: this instance of '%s' was not built, so it has nothing to save", path.c_str());
        return false;
    }
    return true;
}

// Above all uids that were ever given out for this file. If the entity with the highest one was deleted, only the old file still knows that number.
uint32_t firstFreeUid(
    const Scene& scene,
    const std::vector<EntityId>& subtree,
    const std::filesystem::path& file
) {
    json            existing;
    std::error_code ec;
    const bool read = std::filesystem::exists(file, ec) && readJsonFile(file, existing, "Prefab");

    uint32_t next = read ? std::max(1u, numberOr(existing, "nextUid", 0)) : 1u;
    for (const EntityId id : subtree) {
        const PrefabEntity* stamped = scene.tryGet<PrefabEntity>(id);
        if (stamped) next = std::max(next, stamped->uid + 1);
    }
    return next;
}

struct Numbering {
    std::vector<uint32_t> uids;
    uint32_t              next = 1;
};

Numbering numberSubtree(const Scene& scene, const std::vector<EntityId>& subtree, uint32_t next) {
    Numbering          numbering{std::vector<uint32_t>(subtree.size(), PrefabEntity::ROOT), next};
    std::set<uint32_t> taken{PrefabEntity::ROOT};
    for (size_t i = 1; i < subtree.size(); ++i) {
        const PrefabEntity* stamped = scene.tryGet<PrefabEntity>(subtree[i]);
        const bool keep = stamped && stamped->uid != PrefabEntity::ROOT && taken.insert(stamped->uid).second;
        numbering.uids[i] = keep ? stamped->uid : numbering.next++;
    }
    return numbering;
}

// Only after the file is written, so that no entity gets the uid of a file that does not exist.
void makeInstance(
    Scene& scene,
    const std::vector<EntityId>& subtree,
    const std::vector<uint32_t>& uids,
    const std::string& path
) {
    const std::optional<FileStamp> written = FileStamp::of(Roots::resolveProjectPath(path));
    for (size_t i = 0; i < subtree.size(); ++i) {
        PrefabEntity* stamped = scene.tryGet<PrefabEntity>(subtree[i]);
        if (!stamped) stamped = &scene.add(subtree[i], PrefabEntity{});
        stamped->uid = uids[i];
    }
    PrefabInstance* instance = scene.tryGet<PrefabInstance>(subtree.front());
    if (!instance) instance = &scene.add(subtree.front(), PrefabInstance{});
    instance->source = path;
    instance->overrides.clear();
    instance->fileHash = written ? written->hash : 0;
}

// The slot of an earlier build if it is free, so that whatever refers to the entity by its slot still finds it.
EntityId makeEntityFor(Scene& scene, uint32_t uid, const BuiltSlots* slots) {
    if (slots) {
        const auto earlier = slots->find(uid);
        if (earlier != slots->end() && !scene.liveAt(earlier->second)) {
            return scene.createEntityAt(earlier->second);
        }
    }
    return scene.createEntity();
}

json withOverrides(const json& entities, const PrefabInstance& instance, std::set<std::string>* drift) {
    json patched = entities;
    for (size_t i = 0; i < patched.size(); ++i) {
        const auto components = patched[i].find("components");
        if (components == patched[i].end()) continue;
        *components = applyOverrides(
            *components,
            uidAt(entities, i),
            instance.overrides,
            instance.source,
            drift
        );
    }
    return patched;
}

} // namespace

bool save(Scene& scene, EntityId root, const std::string& path, const ResourceManager& resources) {
    if (!scene.isAlive(root)) {
        LOG_ERROR("Prefab::save: entity is not alive");
        return false;
    }
    const std::vector<EntityId> subtree = HierarchyOperations::collectSubtree(scene, root);
    if (!isSavable(scene, root, subtree, path)) return false;

    const std::filesystem::path file = Roots::resolveProjectPath(path);
    const Numbering numbering = numberSubtree(scene, subtree, firstFreeUid(scene, subtree, file));
    json doc;
    doc["version"]  = PREFAB_FORMAT_VERSION;
    doc["entities"] = writeEntities(scene, subtree, resources, root);
    // The root has its uid by its place in the list.
    for (size_t i = 1; i < subtree.size(); ++i) doc["entities"][i]["uid"] = numbering.uids[i];
    doc["nextUid"] = numbering.next;

    forgetRead(file);
    if (!writeJsonFile(file, doc, "Prefab")) return false;

    makeInstance(scene, subtree, numbering.uids, path);
    LOG_INFO("Saved prefab '%s' (%zu entities)", path.c_str(), subtree.size());
    return true;
}

bool writeText(const std::string& path, const std::string& text) {
    const std::filesystem::path file = Roots::resolveProjectPath(path);
    forgetRead(file);
    WholeFileWrite out(file, std::ios::binary, "Prefab");
    out.stream() << text;
    if (!out.commit()) return false;
    WholeFileWrite::flushBehind(file);
    return true;
}

EntityId instantiate(Scene& scene, const Loader& loader, const std::string& path, const Transform& at) {
    const EntityId root = instantiate(scene, loader, path);
    if (!scene.isAlive(root)) return {};

    // The build adds a Transform when the prefab has none.
    scene.get<Transform>(root) = at;
    return root;
}

EntityId instantiate(Scene& scene, const Loader& loader, const std::string& path) {
    const EntityId root = scene.createEntity();
    const PrefabInstance& instance = scene.add(root, PrefabInstance{path, {}});
    if (!instantiateInto(scene, loader, instance, root)) {
        // With the entities that an unfinished build has put under it.
        scene.destroyEntity(root);
        return {};
    }
    return root;
}

namespace {

struct Preloaded {
    std::set<std::string> prefabs;
};

} // namespace

void preload(Scene& scene, const Loader& loader, const std::string& path) {
    Preloaded& loaded = scene.state<Preloaded>();
    if (path.empty() || !loaded.prefabs.insert(path).second) return;
    // Built whole and let go, because only a build loads each texture as its field asks. It takes the list along, so that prefabs that name each other end.
    Scene trial;
    Preloaded& taken = trial.state<Preloaded>();
    taken.prefabs.swap(loaded.prefabs);
    const bool built = static_cast<bool>(instantiate(trial, loader, path));
    taken.prefabs.swap(loaded.prefabs);
    if (built) return;
    loader.reportFailure("Scene", "prefab '" + path + "'", "could not be built, so a spawn of it makes nothing");
}

namespace {

// Each entry on its entity in made, the root first.
bool buildInstance(
    Scene& scene,
    const Loader& loader,
    const PrefabInstance& instance,
    const ReadPrefab& read,
    const std::vector<EntityId>& made,
    std::set<std::string>* drift
) {
    const EntityId root  = made.front();
    const json& entities = read.doc->at("entities");
    std::set<uint32_t> uids;
    for (size_t i = 0; i < entities.size(); ++i) {
        PrefabEntity* stamped = scene.tryGet<PrefabEntity>(made[i]);
        if (!stamped) stamped = &scene.add(made[i], PrefabEntity{});
        stamped->uid = uidAt(entities, i);
        uids.insert(stamped->uid);
    }

    // The root keeps the pose that it was placed at.
    const Transform* at = scene.tryGet<Transform>(root);
    const std::optional<Transform> placed = at ? std::optional<Transform>(*at) : std::nullopt;
    const bool plain = instance.overrides.empty();
    const json patched = plain ? json() : withOverrides(entities, instance, drift);
    if (!buildEntities(scene, loader, plain ? entities : patched, made, instance.source)) {
        // The root stays, because it belongs to the caller, but as isUnbuiltInstance() knows it.
        scene.remove<PrefabEntity>(root);
        for (size_t i = made.size(); i-- > 1;) {
            if (scene.isAlive(made[i])) scene.destroyEntity(made[i]);
        }
        return false;
    }
    for (const EntityId entity : made) {
        if (!scene.has<Transform>(entity)) scene.add(entity, Transform{});
    }
    if (placed) scene.get<Transform>(root) = *placed;
    if (PrefabInstance* built = scene.tryGet<PrefabInstance>(root)) {
        built->fileHash = read.stamp ? read.stamp->hash : 0;
    }

    // applyOverrides never sees an override whose entity is not in the file.
    if (!drift) return true;
    for (const PrefabOverride& o : instance.overrides) {
        if (uids.count(o.uid) > 0) continue;
        drift->insert(driftMessage(instance.source, o, "no such entity in the prefab"));
    }
    return true;
}

} // namespace

bool instantiateInto(
    Scene& scene,
    const Loader& loader,
    const PrefabInstance& instance,
    EntityId root,
    const Rebuild& rebuild
) {
    const ReadPrefab read = readPrefab(instance.source);
    if (!read.doc) return false;
    const json& entities = read.doc->at("entities");

    // All of them first, because a reference can point to a later one.
    std::vector<EntityId> made{root};
    for (size_t i = 1; i < entities.size(); ++i) {
        made.push_back(makeEntityFor(scene, uidAt(entities, i), rebuild.slots));
    }
    return buildInstance(scene, loader, instance, read, made, rebuild.drift);
}

bool refresh(Scene& scene, const Loader& loader, EntityId root) {
    const PrefabInstance* old = scene.tryGet<PrefabInstance>(root);
    const ReadPrefab read     = old ? readPrefab(old->source) : ReadPrefab{};
    if (!read.doc || !read.stamp || read.stamp->hash == old->fileHash) return false;
    // A file can read well and still not build, and then the last build is all there is of the instance.
    Scene trial;
    if (!instantiate(trial, loader, old->source)) return false;

    const PrefabInstance instance = *old;
    const Transform* at = scene.tryGet<Transform>(root);
    const Transform pose = at ? *at : Transform{};
    const Hierarchy* node = scene.tryGet<Hierarchy>(root);
    const EntityId next   = node ? node->nextSibling() : EntityId{};
    const EntityId parent = HierarchyOperations::parentOf(scene, root);
    std::map<uint32_t, EntityId> held;
    for (const EntityId id : HierarchyOperations::collectSubtree(scene, root)) {
        if (const PrefabEntity* stamped = scene.tryGet<PrefabEntity>(id)) held.emplace(stamped->uid, id);
    }

    // Shelved, because the editor's undo may bring back a part that the file no longer has.
    scene.shelve(root);
    scene.revive(root);
    scene.add(root, Transform{pose});
    scene.add(root, PrefabInstance{instance});

    const json& entities = read.doc->at("entities");
    std::vector<EntityId> made{root};
    for (size_t i = 1; i < entities.size(); ++i) {
        const auto had  = held.find(uidAt(entities, i));
        const bool back = had != held.end() && scene.revive(had->second);
        made.push_back(back ? had->second : scene.createEntity());
    }

    std::set<std::string> drift;
    buildInstance(scene, loader, instance, read, made, &drift);
    for (const std::string& message : drift) LOG_WARNING("%s (kept, not applied)", message.c_str());
    if (parent) HierarchyOperations::setParent(scene, root, parent, next);
    return true;
}

bool reloadComponent(
    Scene& scene,
    const Loader& loader,
    const PrefabInstance& instance,
    EntityId entity,
    const std::string& component
) {
    const PrefabEntity* stamped = scene.isAlive(entity) ? scene.tryGet<PrefabEntity>(entity) : nullptr;
    if (!stamped) return false;
    const uint32_t uid = stamped->uid;
    const std::string& path = instance.source;

    // The prefab's value would move the instance.
    if (uid == PrefabEntity::ROOT && component == sceneKey<Transform>()) return false;

    const std::shared_ptr<const json> doc = readPrefab(path).doc;
    if (!doc) return false;

    const json& entities = doc->at("entities");
    for (size_t i = 0; i < entities.size(); ++i) {
        if (uidAt(entities, i) != uid) continue;
        if (!entities[i].contains("components")) return false;

        const json patched = applyOverrides(
            entities[i].at("components"),
            uid,
            instance.overrides,
            path,
            nullptr
        );
        if (!patched.contains(component)) return false;

        // Looked up inside this instance, because the scene has an unrelated entity at that position.
        const EntityId instanceRoot = instanceRootOf(scene, entity);
        const std::vector<EntityId> subtree =
            instanceRoot ? HierarchyOperations::collectSubtree(scene, instanceRoot) : std::vector<EntityId>{};
        auto byFileUid = [&](uint32_t local) -> EntityId {
            if (local > entities.size()) return {};
            const uint32_t wanted = uidAt(entities, local - 1);
            for (EntityId id : subtree) {
                const PrefabEntity* held = scene.tryGet<PrefabEntity>(id);
                if (held && held->uid == wanted) return id;
            }
            return {};
        };
        const EntityResolver resolve(byFileUid);

        // With only one key, loadComponents reads no other component.
        json one = json::object();
        one[component] = patched[component];
        try {
            SceneSerializer::loadComponents(one, scene, entity, loader, resolve);
        } catch (const std::exception& e) {
            LOG_ERROR(
                "Prefab '%s' entity %u: %s could not be re-read: %s",
                path.c_str(),
                uid,
                component.c_str(),
                e.what()
            );
            return false;
        }

        return true;
    }
    return false;
}

std::shared_ptr<const json> document(const std::string& path) {
    return readPrefab(path).doc;
}

uint32_t fingerprint(const std::string& path) {
    return readPrefab(path).fingerprint;
}

namespace {

// Null when the prefab has no entity of that uid.
const json* entryOf(const json& prefab, uint32_t uid) {
    const json& entities = prefab.at("entities");
    for (size_t i = 0; i < entities.size(); ++i) {
        if (uidAt(entities, i) == uid) return &entities[i];
    }
    return nullptr;
}

} // namespace

bool definesEntity(const std::string& path, uint32_t uid) {
    const std::shared_ptr<const json> doc = readPrefab(path).doc;
    return doc && entryOf(*doc, uid);
}

bool definesComponent(const std::string& path, uint32_t uid, const std::string& component) {
    const std::shared_ptr<const json> doc = readPrefab(path).doc;
    const json* entry = doc ? entryOf(*doc, uid) : nullptr;
    if (!entry) return false;
    const auto it = entry->find("components");
    return it != entry->end() && it->contains(component);
}

} // namespace Vkm::Engine::Prefab
