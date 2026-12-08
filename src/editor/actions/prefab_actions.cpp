#include "actions/prefab_actions.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "actions/asset_actions.h"
#include "actions/entity_copy.h"
#include "base/free_name.h"
#include "io/list_files.h"
#include "io/project/roots.h"
#include "undo/command.h"
#include "undo/entity_commands.h"
#include "undo/entity_snapshot.h"
#include "core/frame_context.h"
#include "editor_core_context.h"
#include "editor_state.h"
#include "undo/prefab_overrides.h"
#include "ecs/scene.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/prefab/prefab_entity.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/script/script_component.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/hierarchy_operations.h"
#include "io/scene/asset_refs.h"
#include "io/scene/prefab.h"
#include "io/scene/scene_file.h"
#include "ecs/prefab_instances.h"
#include "resource/resource_manager.h"
#include "session/asset/asset_files.h"
#include "session/asset/asset_writes.h"
#include "session/play_session.h"
#include "entity_labels.h"

namespace Vkm::Engine::EditorActions {

namespace {

std::string prefabStem(const Scene& scene, EntityId entity) {
    const Name* named = scene.tryGet<Name>(entity);
    std::string stem  = named ? named->value : "";
    for (char& c : stem) {
        if (static_cast<unsigned char>(c) < 32 || std::strchr("<>:\"/\\|?*", c)) c = '_';
    }
    return stem.empty() ? "prefab" : stem;
}

std::string freePrefabStem(const std::string& base) {
    return firstFreeName(base, [](const std::string& stem) {
        std::error_code ec;
        return std::filesystem::exists(Roots::prefabs() / (stem + SCENE_EXTENSION), ec);
    });
}

void refreshInstances(EditorCoreContext& ec, const std::vector<EntityId>& roots) {
    Scene& scene = ec.frame.scene;
    std::vector<EntityId> rebuilt;
    for (const EntityId root : roots) {
        if (!Prefab::refresh(scene, ec.frame.resources, root)) continue;
        const std::vector<EntityId> parts = HierarchyOperations::collectSubtree(scene, root);
        rebuilt.insert(rebuilt.end(), parts.begin(), parts.end());
    }
    if (!rebuilt.empty()) ec.state.document.commands.forget(rebuilt, &Command::restoresBuild);
}

// Each instance's slot, with the hash of the file that it was built from.
std::set<std::pair<uint32_t, uint64_t>> builtInstances(const Scene& scene) {
    std::set<std::pair<uint32_t, uint64_t>> built;
    scene.forEach<PrefabInstance>([&](EntityId root, const PrefabInstance& instance) {
        built.emplace(root.slot(), instance.fileHash);
    });
    return built;
}

} // namespace

std::vector<std::string> listPrefabs() {
    std::vector<std::string> prefabs;
    const auto files = listFiles(Roots::prefabs(), Walk::Tree);
    for (const std::filesystem::path& file : files.value_or(std::vector<std::filesystem::path>{})) {
        if (file.extension() == SCENE_EXTENSION) prefabs.push_back(Roots::toProjectRelative(file.string()));
    }
    std::sort(prefabs.begin(), prefabs.end());
    return prefabs;
}

bool isPrefabUsed(const Scene& scene, const std::string& path) {
    bool used = false;
    const auto ask = [&](const std::string& name) { used = used || name == path; };
    scene.forEach<PrefabInstance>([&](EntityId, const PrefabInstance& instance) { ask(instance.source); });
    scene.forEach<ScriptComponent>([&](EntityId, const ScriptComponent& script) {
        SceneAssets::forEachPrefabRef(script, ask);
    });
    return used;
}

bool renamePrefab(EditorCoreContext& ec, const std::string& path, const std::string& typed) {
    const AssetFiles::Target target = AssetFiles::targetOf(path, typed);
    std::string refused = target.refused;
    if (refused.empty() && Roots::below(Roots::resolveProjectPath(target.name), Roots::prefabs()).empty()) {
        refused = "A prefab stays in " + Roots::toProjectRelative(Roots::prefabs().string());
    }
    if (!refused.empty()) {
        ec.state.shell.toasts.push(ToastKind::Error, refused);
        return false;
    }
    return target.name != path && moveFile(ec, path, target.name);
}

bool deletePrefab(EditorCoreContext& ec, const std::string& path) {
    EditorState& state = ec.state;
    std::string refused;
    if (ec.play.isPlaying()) {
        refused = "Stop the session to delete a prefab";
    } else if (isPrefabUsed(ec.frame.scene, path)) {
        refused = "The open scene uses " + path;
    } else {
        refused = AssetFiles::remove(path, ec.frame.resources).refused;
    }
    if (!refused.empty()) {
        state.shell.toasts.push(ToastKind::Error, refused + ": not deleted");
        return false;
    }
    // Each may still hold an instance of it, or a behavior that names it.
    state.document.commands.clear();
    state.document.componentClipboard.reset();
    state.shell.entityClipboard.reset();
    return true;
}

void unpackPrefab(EditorCoreContext& ec, EntityId root) {
    Scene& scene = ec.frame.scene;
    if (!scene.has<PrefabInstance>(root)) return;
    SubtreeSnapshot before = SubtreeSnapshot::capture(scene, root);
    for (const EntityId id : HierarchyOperations::collectSubtree(scene, root)) scene.remove<PrefabEntity>(id);
    scene.remove<PrefabInstance>(root);

    SubtreeSnapshot after = SubtreeSnapshot::capture(scene, root);
    auto step = std::make_unique<SubtreeReplaceCommand>(std::move(before), std::move(after), "Unpack Prefab");
    ec.state.document.commands.push(std::move(step));
}

bool saveAsPrefab(EditorCoreContext& ec, EntityId entity) {
    Scene& scene = ec.frame.scene;
    ResourceManager& resources = ec.frame.resources;
    EditorState& state = ec.state;
    if (!scene.isAlive(entity)) return false;

    // Prefab::save refuses this too, but here the message can name the root.
    const EntityId owner = Prefab::instanceRootOf(scene, entity);
    if (owner && owner != entity) {
        const std::string message = std::string("This entity belongs to a prefab - Save as Prefab on '")
            + entityName(scene, owner).buf + "', the instance root, writes it with the rest";
        state.shell.toasts.push(ToastKind::Warning, message);
        return false;
    }
    if (Prefab::isUnbuiltInstance(scene, entity)) {
        const char* empty = "This instance's prefab could not be opened - saving it would leave the prefab empty";
        state.shell.toasts.push(ToastKind::Warning, empty);
        return false;
    }

    // Relative to the project, because the instance stores it.
    PrefabInstance* instance = scene.tryGet<PrefabInstance>(entity);
    const bool editsItsOwn = instance && !instance->source.empty();
    std::string path = editsItsOwn ? instance->source : std::string{};
    if (editsItsOwn) {
        const std::filesystem::path file = Roots::resolveProjectPath(path);
        if (!mayWriteOver(file, instance->fileHash, state.shell.toasts)) return false;
    } else {
        const std::string file = freePrefabStem(prefabStem(scene, entity)) + SCENE_EXTENSION;
        path = Roots::toProjectRelative((Roots::prefabs() / file).string());
    }

    // Written too, so that a later session finds the assets that the prefab names.
    const AssetWrites writes = writeAssets(resources);

    const std::string shown = std::filesystem::path(path).stem().string();
    if (!Prefab::save(scene, entity, path, resources)) {
        state.shell.toasts.push(ToastKind::Error, "Could not save prefab '" + shown + "'");
        return false;
    }

    // The scene no longer saves these components one by one, so no undo step may refer to them.
    state.document.commands.forget(HierarchyOperations::collectSubtree(scene, entity));
    state.document.commands.markChanged();
    std::vector<EntityId> instances;
    scene.forEach<PrefabInstance>([&](EntityId root, const PrefabInstance& of) {
        if (of.source == path) instances.push_back(root);
    });
    refreshInstances(ec, instances);
    const std::string missed = writes.missed();
    const std::string saved  = "Saved prefab '" + shown + "'";
    if (missed.empty()) state.shell.toasts.push(ToastKind::Done, saved);
    else                state.shell.toasts.push(ToastKind::Error, saved + ", but " + missed);
    return true;
}

void stepHistory(EditorCoreContext& ec, void (*step)(Scene&, EditorState&)) {
    Scene& scene = ec.frame.scene;
    const std::set<std::pair<uint32_t, uint64_t>> before = builtInstances(scene);
    step(scene, ec.state);
    std::vector<EntityId> back;
    for (const auto& [slot, fileHash] : builtInstances(scene)) {
        if (before.count({slot, fileHash}) == 0) back.push_back(scene.liveAt(slot));
    }
    refreshInstances(ec, back);
}

EntityId placePrefab(EditorCoreContext& ec, const std::string& path, const glm::vec3& at) {
    Transform pose;
    pose.position = at;
    PrefabInstance instance;
    instance.source = path;
    Duplicate placed = placeInstance(ec, instance, pose, {}, "Place Prefab");
    if (!placed.entity) return {};
    ec.state.document.commands.push(std::move(placed.step));
    ec.state.document.selection.select(placed.entity);
    return placed.entity;
}

} // namespace Vkm::Engine::EditorActions
