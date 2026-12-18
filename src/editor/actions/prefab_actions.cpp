#include "actions/prefab_actions.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

#include "actions/entity_copy.h"
#include "base/free_name.h"
#include "io/list_files.h"
#include "io/project/roots.h"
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
#include "ecs/component/ui/ui_element.h"
#include "ecs/hierarchy_operations.h"
#include "io/scene/prefab.h"
#include "io/scene/scene_file.h"
#include "ecs/prefab_instances.h"
#include "resource/resource_manager.h"
#include "session/asset/asset_writes.h"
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

    // Relative to the project, because the instance stores it.
    const PrefabInstance* instance = scene.tryGet<PrefabInstance>(entity);
    const bool editsItsOwn = instance && !instance->source.empty();
    std::string path = editsItsOwn ? instance->source : std::string{};
    if (!editsItsOwn) {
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
    const std::string missed = writes.missed();
    const std::string saved  = "Saved prefab '" + shown + "'";
    if (missed.empty()) state.shell.toasts.push(ToastKind::Done, saved);
    else                state.shell.toasts.push(ToastKind::Error, saved + ", but " + missed);
    return true;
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
