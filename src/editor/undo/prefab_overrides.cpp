#include "undo/prefab_overrides.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/frame_context.h"
#include "ecs/component/prefab/prefab_entity.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/prefab_instances.h"
#include "ecs/references.h"
#include "ecs/scene.h"
#include "editor_core_context.h"
#include "editor_state.h"
#include "io/scene/component_serializer.h"
#include "io/scene/prefab.h"
#include "io/scene/scene_component_types.h"
#include "undo/component_edit.h"
#include "undo/composite_command.h"

namespace Vkm::Engine::PrefabOverrides {

namespace {

using nlohmann::json;

struct InstanceComponent {
    EntityId    root;       ///< It holds the overrides.
    uint32_t    uid = 0;    ///< The entity's uid in its prefab, the same each time the instance is built.
    std::string component;  ///< The component's key, as SceneSerializer writes it.
};

bool operator==(const InstanceComponent& a, const InstanceComponent& b) {
    return a.root == b.root && a.uid == b.uid && a.component == b.component;
}

// None for the Transform of the instance's root, which is the instance's own pose.
std::optional<InstanceComponent> instanceComponent(
    const Scene& scene,
    EntityId id,
    const std::string& component
) {
    const EntityId root = Prefab::instanceRootOf(scene, id);
    const PrefabEntity* stamped = root ? scene.tryGet<PrefabEntity>(id) : nullptr;
    if (!stamped) return std::nullopt;
    if (stamped->uid == PrefabEntity::ROOT && component == sceneKey<Transform>()) return std::nullopt;
    return InstanceComponent{root, stamped->uid, component};
}

bool prefabDefines(const Scene& scene, const InstanceComponent& target) {
    const std::string& source = scene.get<PrefabInstance>(target.root).source;
    return Prefab::definesComponent(source, target.uid, target.component);
}

bool addresses(const PrefabOverride& entry, const InstanceComponent& target) {
    return entry.uid == target.uid && entry.component == target.component;
}

std::vector<PrefabOverride> entriesOf(const Scene& scene, const InstanceComponent& target) {
    std::vector<PrefabOverride> entries;
    for (const PrefabOverride& entry : scene.get<PrefabInstance>(target.root).overrides) {
        if (addresses(entry, target)) entries.push_back(entry);
    }
    return entries;
}

void replaceEntries(
    std::vector<PrefabOverride>& list,
    const InstanceComponent& target,
    const std::vector<PrefabOverride>& entries
) {
    const auto addressed = [&](const PrefabOverride& entry) { return addresses(entry, target); };
    list.erase(std::remove_if(list.begin(), list.end(), addressed), list.end());
    list.insert(list.end(), entries.begin(), entries.end());
}

// An entry is changed in place, so that the list keeps its order.
void setEntry(
    std::vector<PrefabOverride>& entries,
    const InstanceComponent& target,
    const std::string& field,
    std::string value
) {
    for (PrefabOverride& entry : entries) {
        if (entry.field != field) continue;
        entry.value = std::move(value);
        return;
    }
    entries.push_back(PrefabOverride{target.uid, target.component, field, std::move(value)});
}

EntityId entityWithUid(const Scene& scene, EntityId root, uint32_t uid) {
    return HierarchyOperations::findInSelfOrDescendantsIf(scene, root, [&](EntityId id) {
        const PrefabEntity* stamped = scene.tryGet<PrefabEntity>(id);
        return stamped && stamped->uid == uid;
    });
}

enum class Applied {
    Read,       ///< The entries are set, and the component was read again with them.
    Gone,       ///< The instance or its entity is not there any more, and nothing was changed.
    Undefined,  ///< The entries are set, but the prefab does not have the component any more, so the value on screen is old.
};

Applied apply(
    Scene& scene,
    ResourceManager& resources,
    const InstanceComponent& target,
    const std::vector<PrefabOverride>& entries
) {
    if (!scene.isAlive(target.root) || !scene.has<PrefabInstance>(target.root)) return Applied::Gone;

    const EntityId entity = entityWithUid(scene, target.root, target.uid);
    if (!entity) return Applied::Gone;

    PrefabInstance& instance = scene.get<PrefabInstance>(target.root);
    replaceEntries(instance.overrides, target, entries);

    const bool read = Prefab::reloadComponent(scene, resources, instance, entity, target.component);
    return read ? Applied::Read : Applied::Undefined;
}

// It holds all overrides of one component of one entity.
class PrefabOverrideCommand : public Command {
    public:
        PrefabOverrideCommand(
            ResourceManager& resources,
            InstanceComponent target,
            std::vector<PrefabOverride> before,
            std::vector<PrefabOverride> after,
            const char* label
        )
            : m_resources(&resources)
            , m_target(std::move(target))
            , m_before(std::move(before))
            , m_after(std::move(after))
            , m_label(label)
        {}
        ~PrefabOverrideCommand() override = default;

        PrefabOverrideCommand(const PrefabOverrideCommand& other) = delete;
        PrefabOverrideCommand& operator=(const PrefabOverrideCommand& other) = delete;

        PrefabOverrideCommand(PrefabOverrideCommand && other) = delete;
        PrefabOverrideCommand& operator=(PrefabOverrideCommand && other) = delete;

    public:
        void redo(Scene& scene, EditorState& state) override { install(scene, state, m_after); }
        void undo(Scene& scene, EditorState& state) override { install(scene, state, m_before); }
        const char* label() const override { return m_label; }
        size_t bytes() const override {
            return sizeof(*this) + capacityBytes(m_before) + capacityBytes(m_after);
        }
        bool tryMerge(Command& incoming) override;
        bool addresses(EntityId entity) const override { return m_target.root == entity; }

    private:
        void install(Scene& scene, EditorState& state, const std::vector<PrefabOverride>& entries);

    private:
        ResourceManager*            m_resources;
        InstanceComponent           m_target;
        std::vector<PrefabOverride> m_before;
        std::vector<PrefabOverride> m_after;
        const char*                 m_label;
};

void PrefabOverrideCommand::install(
    Scene& scene,
    EditorState& state,
    const std::vector<PrefabOverride>& entries
) {
    const Applied applied = apply(scene, *m_resources, m_target, entries);
    if (applied == Applied::Read) return;
    const std::string message = applied == Applied::Gone
        ? "The entity whose " + m_target.component + " this edit was on is gone - nothing was changed"
        : "The prefab no longer defines " + m_target.component
            + " - the value here is stale until the scene is loaded again";
    state.shell.toasts.push(ToastKind::Warning, message);
}

bool PrefabOverrideCommand::tryMerge(Command& incoming) {
    auto* p = dynamic_cast<PrefabOverrideCommand*>(&incoming);
    if (!p || !(p->m_target == m_target)) return false;
    m_after = p->m_after;
    return true;
}

// Entities are written by slot, which is never read back: a field that names one is not an override.
template <typename T>
json serialize(const T& component, const ResourceManager& resources) {
    auto bySlot = [](EntityId e) { return e.slot(); };
    const EntityNamer name(bySlot);
    return ComponentSerializer::save(component, ComponentSerializer::Namer{resources, name});
}

template <typename T>
std::vector<std::string> entityFields() {
    std::vector<std::string> fields;
    if constexpr (NAMES_ENTITIES<T>) {
        const auto take = [&](const auto& field) {
            using Member = std::decay_t<decltype(std::declval<const T&>().*(field.ptr))>;
            if constexpr (References::contains<IsEntityId, Member>()) fields.emplace_back(field.name);
        };
        std::apply([&](const auto&... field) { (take(field), ...); }, Reflect::Traits<T>::fields());
    }
    return fields;
}

// A comparison with the prefab's value would also take the name of an asset that failed to load.
template <typename T>
std::vector<PrefabOverride> changedFields(const InstanceComponent& target, const ComponentEdit<T>& edit) {
    const json was = serialize(edit.before, edit.resources);
    const json is  = serialize(edit.after, edit.resources);
    const std::vector<std::string> entities = entityFields<T>();

    std::vector<PrefabOverride> changed;
    for (auto field = is.begin(); field != is.end(); ++field) {
        const auto old = was.find(field.key());
        if (old != was.end() && *old == field.value()) continue;
        if (std::find(entities.begin(), entities.end(), field.key()) != entities.end()) continue;
        setEntry(changed, target, field.key(), field.value().dump());
    }
    return changed;
}

std::unique_ptr<Command> recordChanged(
    Scene& scene,
    ResourceManager& resources,
    const InstanceComponent& target,
    const std::vector<PrefabOverride>& changed,
    const char* label
) {
    if (changed.empty()) return nullptr;
    std::vector<PrefabOverride> entries = entriesOf(scene, target);
    // This reads the prefab's file, so a drag asks only for its first override.
    if (entries.empty() && !prefabDefines(scene, target)) return nullptr;

    std::vector<PrefabOverride> restore = entries;
    for (const PrefabOverride& entry : changed) setEntry(entries, target, entry.field, entry.value);
    replaceEntries(scene.get<PrefabInstance>(target.root).overrides, target, entries);
    return std::make_unique<PrefabOverrideCommand>(
        resources,
        target,
        std::move(restore),
        std::move(entries),
        label
    );
}

template <typename Dropped>
void revertWhere(EditorCoreContext& ec, const std::optional<InstanceComponent>& target, Dropped&& dropped) {
    if (!target) return;
    Scene& scene = ec.frame.scene;
    ResourceManager& resources = ec.frame.resources;
    const std::vector<PrefabOverride> restore = entriesOf(scene, *target);
    std::vector<PrefabOverride> entries = restore;
    entries.erase(std::remove_if(entries.begin(), entries.end(), dropped), entries.end());
    if (entries.size() == restore.size()) return;

    if (!prefabDefines(scene, *target)) {
        const std::string message = "The prefab no longer defines " + target->component
            + " - the override is kept";
        ec.state.shell.toasts.push(ToastKind::Warning, message);
        return;
    }

    apply(scene, resources, *target, entries);
    ec.state.document.commands.push(std::make_unique<PrefabOverrideCommand>(
        resources,
        *target,
        restore,
        std::move(entries),
        "Revert Override"
    ));
}

} // namespace

std::vector<std::string> overriddenFields(const Scene& scene, EntityId id, const char* component) {
    std::vector<std::string> fields;
    const std::optional<InstanceComponent> target = instanceComponent(scene, id, component);
    if (!target) return fields;
    for (const PrefabOverride& entry : entriesOf(scene, *target)) fields.push_back(entry.field);
    return fields;
}

template <typename T>
std::unique_ptr<Command> record(const ComponentEdit<T>& edit) {
    const std::optional<InstanceComponent> target = instanceComponent(edit.scene, edit.entity, sceneKey<T>());
    if (!target) return nullptr;
    return recordChanged(edit.scene, edit.resources, *target, changedFields(*target, edit), edit.label);
}

#define VKM_OVERRIDE_RECORD(Type, Key) \
    template std::unique_ptr<Command> record<Type>(const ComponentEdit<Type>&);
VKM_SCENE_VALUE_COMPONENTS(VKM_OVERRIDE_RECORD)
#undef VKM_OVERRIDE_RECORD

void warnComponentIsPrefabs(
    const Scene& scene,
    EditorState& state,
    EntityId id,
    const char* component,
    const char* fate
) {
    if (!Prefab::instanceRootOf(scene, id)) return;
    const std::string message = std::string("'") + component + "' " + fate
        + " - use Apply to Prefab to keep the change";
    state.shell.toasts.push(ToastKind::Warning, message);
}

void revert(EditorCoreContext& ec, EntityId id, const char* component, const std::string& field) {
    const auto onField = [&](const PrefabOverride& entry) { return entry.field == field; };
    revertWhere(ec, instanceComponent(ec.frame.scene, id, component), onField);
}

void revertComponent(EditorCoreContext& ec, EntityId id, const char* component) {
    const auto every = [](const PrefabOverride&) { return true; };
    revertWhere(ec, instanceComponent(ec.frame.scene, id, component), every);
}

void revertAll(EditorCoreContext& ec, EntityId root) {
    Scene& scene = ec.frame.scene;
    ResourceManager& resources = ec.frame.resources;
    EditorState& state = ec.state;
    const PrefabInstance* instance = scene.tryGet<PrefabInstance>(root);
    if (!instance || instance->overrides.empty()) return;

    std::vector<InstanceComponent> targets;
    for (const PrefabOverride& entry : instance->overrides) {
        const InstanceComponent target{root, entry.uid, entry.component};
        if (std::find(targets.begin(), targets.end(), target) == targets.end()) targets.push_back(target);
    }

    auto step   = std::make_unique<CompositeCommand>("Revert All Overrides");
    size_t kept = 0;
    for (const InstanceComponent& target : targets) {
        if (!prefabDefines(scene, target)) {
            ++kept;
            continue;
        }
        std::vector<PrefabOverride> restore = entriesOf(scene, target);
        apply(scene, resources, target, {});
        step->add(std::make_unique<PrefabOverrideCommand>(
            resources,
            target,
            std::move(restore),
            std::vector<PrefabOverride>{},
            "Revert Override"
        ));
    }
    if (!step->empty()) state.document.commands.push(std::move(step));
    if (kept > 0) {
        state.shell.toasts.push(
            ToastKind::Warning,
            std::to_string(kept) + " override(s) are on components the prefab no longer defines - kept"
        );
    }
}

} // namespace Vkm::Engine::PrefabOverrides
