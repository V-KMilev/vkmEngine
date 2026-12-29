#define VKM_LOG_CATEGORY "IO"

#include "io/scene/prefab.h"

#include <algorithm>
#include <charconv>
#include <cstddef>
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
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"

#include "base/fnv1a.h"
#include "ecs/scene.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/prefab/prefab_entity.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/script/script_component.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/prefab_instances.h"
#include "io/asset/asset_folder.h"
#include "io/project/roots.h"
#include "io/json/json_file.h"
#include "io/json/json_number.h"
#include "io/json/reflect_json.h"
#include "io/scene/component_serializer.h"
#include "io/scene/entity_places.h"
#include "io/scene/held_json.h"
#include "io/scene/scene_components.h"
#include "io/scene/scene_serializer.h"
#include "io/scene/unread_keys.h"
#include "io/whole_file_write.h"

namespace Vkm::Engine::Prefab {

namespace {

using nlohmann::json;
namespace CS = ComponentSerializer;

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

// Null when the prefab has no entity of that uid.
const json* entryOf(const json& prefab, uint32_t uid) {
    const json& entities = prefab.at("entities");
    for (size_t i = 0; i < entities.size(); ++i) {
        if (uidAt(entities, i) == uid) return &entities[i];
    }
    return nullptr;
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

// A component's own record has an entity as a plain number. It gets the form of an override wherever held, the same field of one or its shape, has an entity.
void markEntities(json& value, const json& held) {
    if (entityNumber(held)) {
        if (value.is_number_unsigned() && fitsIn<uint32_t>(value)) value = entityToJson(value.get<uint32_t>());
    } else if (value.is_array() && held.is_array() && !held.empty()) {
        for (json& element : value) markEntities(element, held.front());
    } else if (value.is_object() && held.is_object()) {
        for (const auto& [key, inner] : value.items()) {
            if (held.contains(key)) markEntities(inner, held.at(key));
        }
    }
}

// The numbers in the components that no entry of the file has.
std::set<uint32_t> strayNumbers(const json& entities) {
    std::set<uint32_t> stray;
    const auto note = [&](uint32_t number) {
        if (number > entities.size()) stray.insert(number);
        return entityToJson(number);
    };
    for (const json& entry : entities) {
        json components = entry.value("components", json::object());
        for (const auto& [key, block] : components.items()) {
            if (const json* shape = SceneSerializer::componentShape(key)) markEntities(block, *shape);
            replaceEntities(block, note);
        }
    }
    return stray;
}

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
    for (const uint32_t number : strayNumbers(entities)) {
        LOG_WARNING("'%s' names entity %u, which it does not hold; that reference is left empty", path.c_str(), number);
    }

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
    if (entityNumber(shape)) return entityNumber(value).has_value();
    if (const json* names = ReflectJson::enumNames(shape)) return ReflectJson::isOneOf(*names, value);
    if (shape.is_number()) return value.is_number();
    if (shape.type() != value.type()) return false;

    if (shape.is_array()) {
        // The numbers of a vec3 or a quat are of a set length. A list has one element in its shape.
        if (shape.size() > 1 && shape.size() != value.size()) return false;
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

// Null, or why a component of this shape cannot take the value. The fields are this build's, because an older file lacks those that came after it.
const char* misfitOf(const json& shape, const std::string& field, const json& value) {
    if (!shape.contains(field)) return "no such field";
    // A field whose type has changed would throw in the loader, and the whole instance would be lost. An unknown name would read as the default, and hide the prefab's own value.
    return fitsShape(shape.at(field), value) ? nullptr : "the field cannot hold this value";
}

// Returns null, or why the override has no effect on these components.
const char* applyOverride(json& components, const PrefabOverride& o, const EntityNamer& entities) {
    // The instance's pose is set again after the load.
    if (o.uid == PrefabEntity::ROOT && o.component == sceneKey<Transform>()) {
        return "the root Transform is the instance's own pose";
    }
    const auto held = components.find(o.component);
    if (held == components.end() || !held->is_object()) return "no such component";

    json value;
    try {
        value = textToJson(o.value, entities);
    } catch (const std::exception&) {
        return "value is not valid JSON";
    }

    if (o.component == sceneKey<ScriptComponent>()) {
        const CS::BehaviorField place = CS::findBehaviorField(*held, o.field);
        if (!place.properties) return "no such behavior";
        // One whose type is not registered stays text, which takes any value.
        const json shape = CS::behaviorShape(place.type);
        if (const char* misfit = shape.is_null() ? nullptr : misfitOf(shape, place.name, value)) return misfit;
        (*place.properties)[place.name] = std::move(value);
        return nullptr;
    }

    const json* shape = SceneSerializer::componentShape(o.component);
    if (!shape) return "no such component";
    if (const char* misfit = misfitOf(*shape, o.field, value)) return misfit;
    // A component's own record has the plain number of an entity.
    replaceEntities(value, [](uint32_t number) { return number; });
    (*held)[o.field] = std::move(value);
    return nullptr;
}

// Merged as JSON, because a loader replaces the whole of what it reads, such as a list, and would lose the rest.
void applyOverrides(
    json& components,
    uint32_t uid,
    const PrefabInstance& instance,
    const EntityNamer& entities,
    std::set<std::string>* drift
) {
    for (const PrefabOverride& o : instance.overrides) {
        if (o.uid != uid) continue;
        const char* problem = applyOverride(components, o, entities);
        if (problem && drift) drift->insert(driftMessage(instance.source, o, problem));
    }
}

} // namespace

void hangOnRoot(Scene& scene, EntityId entity, EntityId root) {
    const EntityId part = HierarchyOperations::parentOf(scene, entity);
    Transform* pose     = scene.tryGet<Transform>(entity);
    if (part && pose) *pose = HierarchyOperations::localTransformUnder(scene, root, *pose, part);
    HierarchyOperations::setParent(scene, entity, root);
    LOG_WARNING(
        "%s hung on a part that '%s' no longer has, so it hangs on the root of the instance now, %s",
        described(scene, entity).c_str(),
        scene.get<PrefabInstance>(root).source.c_str(),
        described(scene, root).c_str()
    );
}

std::optional<uint32_t> uidOfKey(const std::string& key) {
    uint32_t uid = 0;
    const char* last = key.data() + key.size();
    const auto [stop, ec] = std::from_chars(key.data(), last, uid);
    // The whole key must be a number. strtoul would read "head" as 0, which is the root.
    if (ec != std::errc{} || stop != last) return std::nullopt;
    return uid;
}

nlohmann::json overridesToJson(const std::vector<PrefabOverride>& overrides, const EntityNamer& entities) {
    json out = json::object();
    for (const PrefabOverride& o : overrides) {
        json value;
        try {
            value = textToJson(o.value, entities);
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

std::vector<PrefabOverride> overridesFromJson(
    const nlohmann::json& overrides,
    const EntityResolver& entities,
    const char* source
) {
    std::vector<PrefabOverride> out;
    for (const auto& [uidKey, components] : overrides.get_ref<const json::object_t&>()) {
        const std::optional<uint32_t> uid = uidOfKey(uidKey);
        if (!uid) {
            LOG_WARNING("Override key '%s' in '%s' is not an entity uid; dropped", uidKey.c_str(), source);
            continue;
        }
        for (const auto& [component, fields] : components.get_ref<const json::object_t&>()) {
            for (const auto& [field, value] : fields.get_ref<const json::object_t&>()) {
                out.push_back(PrefabOverride{*uid, component, field, jsonToText(value, entities)});
            }
        }
    }
    return out;
}

namespace {

// The number of the instance that an entity is a part of, or 0 when that is not in the list.
uint32_t instanceOfPart(const Scene& scene, EntityId part, const EntityPlaces& list) {
    return isPrefabPart(scene, part) ? list.find(instanceRootOf(scene, part)) : 0;
}

// A part of an instance has no number, so what hangs on one names the instance and the uid.
void writeParent(const Scene& scene, EntityId id, const EntityPlaces& list, json& entry) {
    const EntityId parent = HierarchyOperations::parentOf(scene, id);
    if (const uint32_t number = list.find(parent)) {
        entry["parent"] = number;
    } else if (const uint32_t instance = instanceOfPart(scene, parent, list)) {
        entry["parent"] = instance;
        entry["part"]   = scene.get<PrefabEntity>(parent).uid;
    }
}

} // namespace

nlohmann::json writeEntities(
    const Scene& scene,
    const std::vector<EntityId>& entities,
    const ResourceManager& resources,
    EntityId whole,
    std::vector<EntityId>* outside
) {
    const EntityPlaces list(entities);
    EntityPlaces named(entities);
    auto numberOf = [&](EntityId e) { return outside ? named(e) : list.find(e); };
    const EntityNamer name(numberOf);

    json out = json::array();
    for (const EntityId id : entities) {
        json components = json::object();
        SceneSerializer::saveComponents(scene, id, components, {resources, name});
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
            if (!instance->overrides.empty()) entry["overrides"] = overridesToJson(instance->overrides, name);
        }
        entry["components"] = std::move(components);
        writeParent(scene, id, list, entry);
        out.push_back(std::move(entry));
    }

    for (size_t i = entities.size(); i < named.entities().size(); ++i) {
        const EntityId other    = named.entities()[i];
        const uint32_t instance = instanceOfPart(scene, other, list);
        outside->push_back(instance ? EntityId{} : other);
        if (instance) out[instance - 1]["slots"][std::to_string(scene.get<PrefabEntity>(other).uid)] = i + 1;
    }
    return out;
}

namespace {

using PlacedInstances = std::map<uint32_t, Parts>;  ///< By the number of the entry.

// The parts of all instances are made first, because any entry can name one. An entry's "slots" say which numbers stand for them.
PlacedInstances placeInstances(Scene& scene, const json& entities, std::vector<EntityId>& named) {
    PlacedInstances instances;
    for (size_t i = 0; i < entities.size(); ++i) {
        const auto prefab = entities[i].find("prefab");
        if (prefab == entities[i].end()) continue;
        Parts parts = makeParts(scene, prefab->get<std::string>(), named[i], nullptr);
        if (const auto slots = entities[i].find("slots"); slots != entities[i].end()) {
            for (size_t part = 1; part < parts.made.size(); ++part) {
                const uint32_t number = numberOr(*slots, std::to_string(parts.uids[part]).c_str(), 0);
                if (number > 0 && number <= named.size()) named[number - 1] = parts.made[part];
            }
        }
        instances.emplace(static_cast<uint32_t>(i + 1), std::move(parts));
    }
    return instances;
}

// Null when the prefab does not have the part.
EntityId partOf(const Parts& parts, uint32_t uid) {
    const auto part = std::find(parts.uids.begin(), parts.uids.end(), uid);
    return part != parts.uids.end() ? parts.made[part - parts.uids.begin()] : EntityId{};
}

void linkToParent(
    Scene& scene,
    EntityId entity,
    const json& entry,
    const PlacedInstances& instances,
    const EntityResolver& resolve
) {
    const uint32_t number = numberOr(entry, "parent", 0u);
    const auto instance   = instances.find(number);
    if (instance == instances.end()) {
        if (const EntityId parent = resolve(number)) HierarchyOperations::setParent(scene, entity, parent);
        return;
    }
    const EntityId part = partOf(instance->second, numberOr(entry, "part", PrefabEntity::ROOT));
    if (part) HierarchyOperations::setParent(scene, entity, part);
    else      hangOnRoot(scene, entity, instance->second.made.front());
}

} // namespace

bool buildEntities(
    Scene& scene,
    const Loader& loader,
    const nlohmann::json& entities,
    const std::vector<EntityId>& made,
    const std::string& source
) {
    std::vector<EntityId> named     = made;
    const PlacedInstances instances = placeInstances(scene, entities, named);
    auto byNumber = [&](uint32_t number) -> EntityId {
        return number <= named.size() ? named[number - 1] : EntityId{};
    };
    const EntityResolver resolve(byNumber);

    for (size_t i = 0; i < entities.size(); ++i) {
        const json& entry     = entities[i];
        const EntityId entity = made[i];
        // A malformed entry throws, which fails this build only.
        try {
            if (const auto components = entry.find("components"); components != entry.end()) {
                SceneSerializer::loadComponents(*components, scene, entity, loader, resolve);
            }
            if (const auto parts = instances.find(i + 1); parts != instances.end()) {
                PrefabInstance instance;
                instance.source = entry.at("prefab").get<std::string>();
                if (const auto held = entry.find("overrides"); held != entry.end()) {
                    instance.overrides = overridesFromJson(*held, resolve, source.c_str());
                }
                scene.add(entity, PrefabInstance{instance});
                if (!buildParts(scene, loader, instance, parts->second, nullptr)) return false;
            }
        } catch (const std::exception& e) {
            LOG_ERROR("'%s' entry %zu could not be built: %s", source.c_str(), i, e.what());
            return false;
        }
        linkToParent(scene, entity, entry, instances, resolve);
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
    // It belongs to the prefab of another instance.
    if (isPrefabPart(scene, root)) {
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
    PrefabInstance instance
) {
    const std::optional<FileStamp> written = FileStamp::of(Roots::resolveProjectPath(instance.source));
    instance.fileHash = written ? written->hash : 0;
    for (size_t i = 0; i < subtree.size(); ++i) scene.getOrAdd<PrefabEntity>(subtree[i]).uid = uids[i];
    scene.getOrAdd<PrefabInstance>(subtree.front()) = std::move(instance);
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

json withOverrides(
    const json& entities,
    const PrefabInstance& instance,
    const EntityNamer& name,
    std::set<std::string>* drift
) {
    json patched = entities;
    for (size_t i = 0; i < patched.size(); ++i) {
        const auto components = patched[i].find("components");
        if (components == patched[i].end()) continue;
        applyOverrides(*components, uidAt(entities, i), instance, name, drift);
    }
    return patched;
}

bool isOverridden(const Scene& scene, EntityId root, const PrefabOverride& field) {
    const PrefabInstance* instance = scene.tryGet<PrefabInstance>(root);
    if (!instance) return false;
    const std::vector<PrefabOverride>& held = instance->overrides;
    return std::any_of(held.begin(), held.end(), [&](const PrefabOverride& o) {
        return o.uid == field.uid && o.component == field.component && o.field == field.field;
    });
}

// The fields that name an entity outside the subtree. They are the instance's own, because no other one has that entity.
std::vector<PrefabOverride> outwardFields(
    const Scene& scene,
    const std::vector<EntityId>& subtree,
    const std::vector<uint32_t>& uids,
    const ResourceManager& resources
) {
    EntityPlaces places(subtree);
    const EntityNamer name(places);
    const EntityResolver entityAt(places);

    std::vector<PrefabOverride> outward;
    for (size_t i = 0; i < subtree.size(); ++i) {
        json components = json::object();
        SceneSerializer::saveComponents(scene, subtree[i], components, {resources, name, true});
        for (const auto& [component, block] : components.items()) {
            const json fields = CS::overrideFields(component, block);
            for (const auto& [field, value] : fields.items()) {
                PrefabOverride link{uids[i], component, field, jsonToText(value, entityAt)};
                // A deleted entity can have been a part. It counts as outside only in a field that the instance overrides, whose link in the prefab must stay.
                const bool overridden = isOverridden(scene, subtree.front(), link);
                const auto isOutside = [&](EntityId entity) {
                    return places.find(entity) > subtree.size() && (overridden || scene.isAlive(entity));
                };
                const std::vector<EntityId>& named = link.value.entities;
                if (std::any_of(named.begin(), named.end(), isOutside)) outward.push_back(std::move(link));
            }
        }
    }
    return outward;
}

// The entity of an instance for each entry of its prefab, null where it has none.
std::vector<EntityId> partsInOrder(const Scene& scene, EntityId root, const json& entities) {
    const std::map<uint32_t, EntityId> parts = instanceEntities(scene, root).parts;
    std::vector<EntityId> inOrder;
    for (size_t i = 0; i < entities.size(); ++i) {
        const auto part = parts.find(uidAt(entities, i));
        inOrder.push_back(part != parts.end() ? part->second : EntityId{});
    }
    return inOrder;
}

// What the instance's prefab says of the outward fields, because a save must not change them for the other instances.
std::vector<PrefabOverride> formerFields(
    const Scene& scene,
    EntityId root,
    const std::vector<PrefabOverride>& outward
) {
    const PrefabInstance* instance = outward.empty() ? nullptr : scene.tryGet<PrefabInstance>(root);
    const std::shared_ptr<const json> prefab = instance ? readPrefab(instance->source).doc : nullptr;
    if (!prefab) return {};

    EntityPlaces parts(partsInOrder(scene, root, prefab->at("entities")));
    const EntityResolver partAt(parts);
    std::vector<PrefabOverride> former;
    for (const PrefabOverride& o : outward) {
        const json* entry = entryOf(*prefab, o.uid);
        if (!entry) continue;
        const json none = json::object();
        json fields = CS::overrideFields(o.component, entry->value("components", none).value(o.component, none));
        const auto value = fields.find(o.field);
        if (value == fields.end()) continue;
        markEntities(*value, parseJson(o.value.text));
        former.push_back(PrefabOverride{o.uid, o.component, o.field, jsonToText(*value, partAt)});
    }
    return former;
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
    json entities = writeEntities(scene, subtree, resources, root);
    // The root has its uid by its place in the list.
    for (size_t i = 1; i < subtree.size(); ++i) entities[i]["uid"] = numbering.uids[i];

    std::vector<PrefabOverride> outward = outwardFields(scene, subtree, numbering.uids, resources);
    const PrefabInstance kept{path, formerFields(scene, root, outward)};
    EntityPlaces places(subtree);
    json doc;
    doc["version"]  = PREFAB_FORMAT_VERSION;
    doc["entities"] = withOverrides(entities, kept, EntityNamer(places), nullptr);
    doc["nextUid"]  = numbering.next;

    forgetRead(file);
    if (!writeJsonFile(file, doc, "Prefab")) return false;

    makeInstance(scene, subtree, numbering.uids, PrefabInstance{path, std::move(outward)});
    LOG_INFO("Saved prefab '%s' (%zu entities)", path.c_str(), subtree.size());
    return true;
}

void adopt(Scene& scene, EntityId entity) {
    const EntityId root = instanceRootOf(scene, entity);
    const std::filesystem::path file = Roots::resolveProjectPath(scene.get<PrefabInstance>(root).source);
    uint32_t uid = firstFreeUid(scene, HierarchyOperations::collectSubtree(scene, root), file);
    for (const EntityId part : HierarchyOperations::collectSubtree(scene, entity)) {
        scene.add(part, PrefabEntity{uid++});
    }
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

// In the order of the file. When that could not be read, those that have a slot.
std::vector<uint32_t> uidsOf(const ReadPrefab& read, const BuiltSlots* slots) {
    std::vector<uint32_t> uids{PrefabEntity::ROOT};
    if (read.doc) {
        const json& entities = read.doc->at("entities");
        for (size_t i = 1; i < entities.size(); ++i) uids.push_back(uidAt(entities, i));
    } else if (slots) {
        for (const auto& [uid, slot] : *slots) uids.push_back(uid);
    }
    return uids;
}

// It hangs on the root until the build puts it at its place.
void addPart(Scene& scene, EntityId part, uint32_t uid, EntityId root) {
    scene.add(part, PrefabEntity{uid});
    HierarchyOperations::setParent(scene, part, root);
}

template<typename EntityFor>
Parts placeParts(
    Scene& scene,
    EntityId root,
    const ReadPrefab& read,
    std::vector<uint32_t> uids,
    EntityFor&& entityFor
) {
    Parts parts{read.doc, read.stamp ? read.stamp->hash : 0, std::move(uids), {root}};
    for (size_t i = 1; i < parts.uids.size(); ++i) {
        const EntityId part = entityFor(parts.uids[i]);
        addPart(scene, part, parts.uids[i], root);
        parts.made.push_back(part);
    }
    return parts;
}

// Each keeps its id, because an override of another instance may name it.
void emptyParts(Scene& scene, const Parts& parts) {
    for (size_t i = parts.made.size(); i-- > 1;) {
        if (scene.isAlive(parts.made[i])) scene.destroyEntity(parts.made[i]);
    }
    for (size_t i = 1; i < parts.made.size(); ++i) {
        scene.revive(parts.made[i]);
        addPart(scene, parts.made[i], parts.uids[i], parts.made.front());
        scene.add(parts.made[i], Transform{});
    }
}

bool buildEntries(
    Scene& scene,
    const Loader& loader,
    const PrefabInstance& instance,
    const Parts& parts,
    std::set<std::string>* drift
) {
    if (!parts.prefab) return false;
    const json& entities = parts.prefab->at("entities");
    if (instance.overrides.empty()) return buildEntities(scene, loader, entities, parts.made, instance.source);

    // An entity outside the instance is numbered after the parts.
    EntityPlaces places(parts.made);
    const json patched = withOverrides(entities, instance, EntityNamer(places), drift);
    return buildEntities(scene, loader, patched, places.entities(), instance.source);
}

} // namespace

Parts makeParts(Scene& scene, const std::string& source, EntityId root, const BuiltSlots* slots) {
    const ReadPrefab read = readPrefab(source);
    return placeParts(scene, root, read, uidsOf(read, slots), [&](uint32_t uid) {
        return makeEntityFor(scene, uid, slots);
    });
}

bool buildParts(
    Scene& scene,
    const Loader& loader,
    const PrefabInstance& instance,
    const Parts& parts,
    std::set<std::string>* drift
) {
    const EntityId root = parts.made.front();
    // The root keeps the pose that it was placed at.
    const Transform* at = scene.tryGet<Transform>(root);
    const std::optional<Transform> placed = at ? std::optional<Transform>(*at) : std::nullopt;
    if (!buildEntries(scene, loader, instance, parts, drift)) {
        emptyParts(scene, parts);
        return false;
    }

    scene.getOrAdd<PrefabEntity>(root).uid = PrefabEntity::ROOT;
    for (const EntityId entity : parts.made) {
        if (!scene.has<Transform>(entity)) scene.add(entity, Transform{});
    }
    if (placed) scene.get<Transform>(root) = *placed;
    if (PrefabInstance* built = scene.tryGet<PrefabInstance>(root)) built->fileHash = parts.hash;

    // applyOverrides never sees an override whose entity is not in the file.
    if (!drift) return true;
    for (const PrefabOverride& o : instance.overrides) {
        if (std::find(parts.uids.begin(), parts.uids.end(), o.uid) != parts.uids.end()) continue;
        drift->insert(driftMessage(instance.source, o, "no such entity in the prefab"));
    }
    return true;
}

bool instantiateInto(
    Scene& scene,
    const Loader& loader,
    const PrefabInstance& instance,
    EntityId root,
    const BuiltSlots* slots
) {
    const Parts parts = makeParts(scene, instance.source, root, slots);
    if (buildParts(scene, loader, instance, parts, nullptr)) return true;
    // The root stays, because it belongs to the caller.
    for (size_t i = 1; i < parts.made.size(); ++i) scene.destroyEntity(parts.made[i]);
    return false;
}

namespace {

struct Added {
    EntityId entity;
    uint32_t part = PrefabEntity::ROOT;  ///< The uid of its parent in the instance.
};

// One whose part the file no longer has goes to the root first.
std::vector<Added> detachAdded(
    Scene& scene,
    EntityId root,
    const std::vector<EntityId>& added,
    const json& prefab
) {
    std::vector<Added> detached;
    for (const EntityId entity : added) {
        const PrefabEntity* part = scene.tryGet<PrefabEntity>(HierarchyOperations::parentOf(scene, entity));
        uint32_t uid = part ? part->uid : PrefabEntity::ROOT;
        if (!entryOf(prefab, uid)) {
            hangOnRoot(scene, entity, root);
            uid = PrefabEntity::ROOT;
        }
        detached.push_back({entity, uid});
        HierarchyOperations::removeFromParent(scene, entity);
    }
    return detached;
}

} // namespace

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
    const InstanceEntities held = instanceEntities(scene, root);
    const std::vector<Added> added = detachAdded(scene, root, held.added, *read.doc);

    // Shelved, because the editor's undo may bring back a part that the file no longer has.
    scene.shelve(root);
    scene.revive(root);
    scene.add(root, Transform{pose});
    scene.add(root, PrefabInstance{instance});
    const Parts parts = placeParts(scene, root, read, uidsOf(read, nullptr), [&](uint32_t uid) {
        const auto had  = held.parts.find(uid);
        const bool back = had != held.parts.end() && scene.revive(had->second);
        return back ? had->second : scene.createEntity();
    });

    std::set<std::string> drift;
    buildParts(scene, loader, instance, parts, &drift);
    for (const std::string& message : drift) LOG_WARNING("%s (kept, not applied)", message.c_str());
    for (const Added& own : added) HierarchyOperations::setParent(scene, own.entity, partOf(parts, own.part));
    if (parent) HierarchyOperations::setParent(scene, root, parent, next);
    return true;
}

void reloadComponent(
    Scene& scene,
    const Loader& loader,
    const PrefabInstance& instance,
    EntityId entity,
    const std::string& component
) {
    const PrefabEntity* stamped = scene.tryGet<PrefabEntity>(entity);
    if (!stamped) return;
    const uint32_t uid = stamped->uid;

    // The prefab's value would move the instance.
    if (uid == PrefabEntity::ROOT && component == sceneKey<Transform>()) return;

    const std::shared_ptr<const json> doc = readPrefab(instance.source).doc;
    const json* entry = doc ? entryOf(*doc, uid) : nullptr;
    if (!entry || !entry->contains("components")) return;

    // Looked up inside this instance, because the scene has an unrelated entity at that position.
    EntityPlaces places(partsInOrder(scene, instanceRootOf(scene, entity), doc->at("entities")));
    const EntityNamer name(places);
    json patched = entry->at("components");
    applyOverrides(patched, uid, instance, name, nullptr);
    if (!patched.contains(component)) return;

    // With only one key, loadComponents reads no other component.
    json one = json::object();
    one[component] = patched[component];
    const bool scripted = component == sceneKey<ScriptComponent>();
    if (const ScriptComponent* script = scripted ? scene.tryGet<ScriptComponent>(entity) : nullptr) {
        // The list of behaviors stays the entity's own, because one that was added here is in no prefab.
        one[component] = CS::save(*script, {loader.resources(), name});
        CS::copyProperties(patched[component], one[component]);
    }
    try {
        SceneSerializer::loadComponents(one, scene, entity, loader, EntityResolver(places));
    } catch (const std::exception& e) {
        LOG_ERROR(
            "Prefab '%s' entity %u: %s could not be re-read: %s",
            instance.source.c_str(),
            uid,
            component.c_str(),
            e.what()
        );
    }
}

std::shared_ptr<const json> document(const std::string& path) {
    return readPrefab(path).doc;
}

uint32_t fingerprint(const std::string& path) {
    return readPrefab(path).fingerprint;
}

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

bool overrideApplies(const std::string& path, const PrefabOverride& o) {
    const std::shared_ptr<const json> doc = readPrefab(path).doc;
    const json* entry = doc ? entryOf(*doc, o.uid) : nullptr;
    if (!entry || !entry->contains("components")) return false;
    json components = entry->at("components");
    auto anyNumber  = [](EntityId) { return uint32_t(1); };
    return !applyOverride(components, o, EntityNamer(anyNumber));
}

} // namespace Vkm::Engine::Prefab
