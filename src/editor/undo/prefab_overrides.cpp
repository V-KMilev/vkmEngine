#include "undo/prefab_overrides.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/frame_context.h"
#include "ecs/component/prefab/prefab_entity.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/prefab_instances.h"
#include "ecs/scene.h"
#include "editor_core_context.h"
#include "editor_state.h"
#include "io/scene/component_serializer.h"
#include "io/scene/entity_places.h"
#include "io/scene/held_json.h"
#include "io/scene/prefab.h"
#include "io/scene/scene_component_types.h"
#include "undo/component_edit.h"
#include "undo/composite_command.h"

namespace Vkm::Engine::PrefabOverrides {

namespace {

using nlohmann::json;

constexpr const char* REVERT = "Revert Override";

struct InstanceComponent {
    EntityId    root;       ///< It holds the overrides.
    EntityId    part;       ///< Null when the instance no longer has it.
    uint32_t    uid = 0;    ///< The part's uid in its prefab, the same each time the instance is built.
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
    return InstanceComponent{root, id, stamped->uid, component};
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

// All overrides of one component of one part. The step of the component's value goes beside it.
class PrefabOverrideCommand : public Command {
    public:
        PrefabOverrideCommand(
            InstanceComponent target,
            std::vector<PrefabOverride> before,
            std::vector<PrefabOverride> after,
            const char* label
        )
            : m_target(std::move(target))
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
        // The value beside it is of the last build, a part's Transform too.
        bool restoresBuild(EntityId entity) const override { return m_target.part == entity; }

    private:
        void install(Scene& scene, EditorState& state, const std::vector<PrefabOverride>& entries);

    private:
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
    PrefabInstance* instance = scene.tryGet<PrefabInstance>(m_target.root);
    if (!instance) return skipStep(state, m_label, "its prefab instance is gone");
    replaceEntries(instance->overrides, m_target, entries);
}

bool PrefabOverrideCommand::tryMerge(Command& incoming) {
    auto* p = dynamic_cast<PrefabOverrideCommand*>(&incoming);
    if (!p || !(p->m_target == m_target)) return false;
    m_after = std::move(p->m_after);
    return true;
}

template <typename T>
json savedFields(const T& component, const ResourceManager& resources, EntityPlaces& places) {
    const EntityNamer name(places);
    const ComponentSerializer::Namer namer{resources, name, true};
    return ComponentSerializer::overrideFields(sceneKey<T>(), ComponentSerializer::save(component, namer));
}

// A comparison with the prefab's value would also take the name of an asset that failed to load.
template <typename T>
std::vector<PrefabOverride> changedFields(const InstanceComponent& target, const ComponentEdit<T>& edit) {
    EntityPlaces places;
    const json was = savedFields(edit.before, edit.resources, places);
    const json is  = savedFields(edit.after, edit.resources, places);
    // The names are others when a behavior was added or removed, and no override can say that.
    if (is.size() != was.size()) return {};

    const EntityResolver entities(places);
    std::vector<PrefabOverride> changed;
    for (const auto& [field, value] : is.items()) {
        const auto old = was.find(field);
        if (old == was.end()) return {};
        if (*old == value) continue;
        changed.push_back({target.uid, target.component, field, jsonToText(value, entities)});
    }
    return changed;
}

std::unique_ptr<Command> recordChanged(
    Scene& scene,
    const InstanceComponent& target,
    std::vector<PrefabOverride> changed,
    const char* label
) {
    if (changed.empty()) return nullptr;
    const std::string& source = scene.get<PrefabInstance>(target.root).source;
    std::vector<PrefabOverride> restore = entriesOf(scene, target);
    std::vector<PrefabOverride> entries = restore;
    for (PrefabOverride& entry : changed) {
        const auto ofField = [&](const PrefabOverride& held) { return held.field == entry.field; };
        const auto held = std::find_if(entries.begin(), entries.end(), ofField);
        if (held != entries.end()) {
            held->value = std::move(entry.value);
            continue;
        }
        // This reads the prefab's file, so a drag asks only for its first override.
        if (!Prefab::overrideApplies(source, entry)) return nullptr;
        entries.push_back(std::move(entry));
    }
    replaceEntries(scene.get<PrefabInstance>(target.root).overrides, target, entries);
    return std::make_unique<PrefabOverrideCommand>(target, std::move(restore), std::move(entries), label);
}

template <typename T>
std::unique_ptr<Command> rereadStep(EditorCoreContext& ec, const InstanceComponent& target) {
    Scene& scene = ec.frame.scene;
    if (!scene.has<T>(target.part)) return nullptr;
    ResourceManager& resources = ec.frame.resources;
    const PrefabInstance& instance = scene.get<PrefabInstance>(target.root);
    const T before = scene.get<T>(target.part);
    Prefab::reloadComponent(scene, resources, instance, target.part, target.component);
    return valueStep(ComponentEdit<T>{scene, resources, target.part, before, scene.get<T>(target.part), REVERT});
}

// Reads the component again from the prefab's file, with the overrides that are left. Null when the instance no longer has it.
std::unique_ptr<Command> rereadStep(EditorCoreContext& ec, const InstanceComponent& target) {
#define VKM_OVERRIDE_REREAD(Type, Key) if (target.component == Key) return rereadStep<Type>(ec, target);
    VKM_SCENE_COMPONENTS(VKM_OVERRIDE_REREAD)
#undef VKM_OVERRIDE_REREAD
    return nullptr;
}

std::unique_ptr<Command> revertStep(
    EditorCoreContext& ec,
    const InstanceComponent& target,
    std::vector<PrefabOverride> left
) {
    Scene& scene = ec.frame.scene;
    std::vector<PrefabOverride> restore = entriesOf(scene, target);
    replaceEntries(scene.get<PrefabInstance>(target.root).overrides, target, left);

    auto step = std::make_unique<CompositeCommand>(REVERT);
    if (std::unique_ptr<Command> value = rereadStep(ec, target)) step->add(std::move(value));
    step->add(std::make_unique<PrefabOverrideCommand>(target, std::move(restore), std::move(left), REVERT));
    return step;
}

template <typename Dropped>
void revertWhere(EditorCoreContext& ec, const std::optional<InstanceComponent>& target, Dropped&& dropped) {
    if (!target) return;
    const Scene& scene = ec.frame.scene;
    std::vector<PrefabOverride> left = entriesOf(scene, *target);
    const size_t held = left.size();
    left.erase(std::remove_if(left.begin(), left.end(), dropped), left.end());
    if (left.size() == held) return;

    if (!prefabDefines(scene, *target)) {
        const std::string message = "The prefab no longer defines " + target->component
            + " - the override is kept";
        ec.state.shell.toasts.push(ToastKind::Warning, message);
        return;
    }
    ec.state.document.commands.push(revertStep(ec, *target, std::move(left)));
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
    return recordChanged(edit.scene, *target, changedFields(*target, edit), edit.label);
}

#define VKM_OVERRIDE_RECORD(Type, Key) \
    template std::unique_ptr<Command> record<Type>(const ComponentEdit<Type>&);
VKM_SCENE_COMPONENTS(VKM_OVERRIDE_RECORD)
#undef VKM_OVERRIDE_RECORD

void warnComponentIsPrefabs(
    const Scene& scene,
    EditorState& state,
    EntityId id,
    const char* component,
    const char* fate
) {
    if (!Prefab::isPrefabOwned(scene, id)) return;
    const std::string message = std::string("'") + component + "' " + fate
        + " - use Apply to Prefab to keep the change";
    state.shell.toasts.push(ToastKind::Warning, message);
}

void revert(EditorCoreContext& ec, EntityId id, const char* component, const std::string& field) {
    const auto onField = [&](const PrefabOverride& entry) { return entry.field == field; };
    revertWhere(ec, instanceComponent(ec.frame.scene, id, component), onField);
}

void revertComponent(EditorCoreContext& ec, EntityId id, const char* component, const std::string& prefix) {
    const auto begins = [&](const PrefabOverride& entry) {
        return entry.field.compare(0, prefix.size(), prefix) == 0;
    };
    revertWhere(ec, instanceComponent(ec.frame.scene, id, component), begins);
}

void revertAll(EditorCoreContext& ec, EntityId root) {
    const Scene& scene = ec.frame.scene;
    const PrefabInstance* instance = scene.tryGet<PrefabInstance>(root);
    if (!instance || instance->overrides.empty()) return;

    const std::map<uint32_t, EntityId> parts = Prefab::instanceEntities(scene, root).parts;
    std::vector<InstanceComponent> targets;
    for (const PrefabOverride& entry : instance->overrides) {
        const auto held     = parts.find(entry.uid);
        const EntityId part = held != parts.end() ? held->second : EntityId{};
        const InstanceComponent target{root, part, entry.uid, entry.component};
        if (std::find(targets.begin(), targets.end(), target) == targets.end()) targets.push_back(target);
    }

    auto step = std::make_unique<CompositeCommand>("Revert All Overrides");
    for (const InstanceComponent& target : targets) step->add(revertStep(ec, target, {}));
    ec.state.document.commands.push(std::move(step));
}

} // namespace Vkm::Engine::PrefabOverrides
