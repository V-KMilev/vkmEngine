#include "actions/prefab_actions.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "actions/asset_actions.h"
#include "actions/entity_copy.h"
#include "base/free_name.h"
#include "io/asset/byte_stream.h"
#include "io/list_files.h"
#include "io/project/roots.h"
#include "undo/command.h"
#include "undo/composite_command.h"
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
#include "ecs/hierarchy_operations.h"
#include "io/scene/asset_refs.h"
#include "io/scene/prefab.h"
#include "io/scene/scene_file.h"
#include "ecs/prefab_instances.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset_set.h"
#include "resource/resource_manager.h"
#include "session/asset/asset_files.h"
#include "session/asset/asset_writes.h"
#include "session/play_session.h"
#include "entity_labels.h"
#include "view/view_placement.h"

namespace Vkm::Engine::EditorActions {

namespace {

std::string prefabStem(const Scene& scene, EntityId entity) {
    const Name* named = scene.tryGet<Name>(entity);
    const std::string stem = named ? Roots::fileNameOf(named->value) : "";
    return stem.empty() ? "prefab" : stem;
}

std::string freePrefabStem(const std::string& base) {
    return firstFreeName(base, [](const std::string& stem) {
        std::error_code ec;
        return std::filesystem::exists(Roots::prefabs() / (stem + SCENE_EXTENSION), ec);
    });
}

// Each instance's slot, with the hash of the file that it was built from.
std::set<std::pair<uint32_t, uint64_t>> builtInstances(const Scene& scene) {
    std::set<std::pair<uint32_t, uint64_t>> built;
    scene.forEach<PrefabInstance>([&](EntityId root, const PrefabInstance& instance) {
        built.emplace(root.slot(), instance.fileHash);
    });
    return built;
}

// Why the prefab was not deleted, or empty when it was.
std::string deleteUnused(FrameContext& frame, const std::string& path) {
    if (isPrefabUsed(frame.scene, path)) return "The open scene uses " + path;
    return AssetFiles::remove(path, frame.project, frame.resources).refused;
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
    } else {
        refused = deleteUnused(ec.frame, path);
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

namespace {

// Prefab::save refuses these too, but only the log says so.
bool refusedSave(const Scene& scene, EditorState& state, EntityId root) {
    std::string refused;
    const EntityId owner = Prefab::instanceRootOf(scene, root);
    const std::vector<EntityId> subtree = HierarchyOperations::collectSubtree(scene, root);
    const auto inside = std::find_if(subtree.begin() + 1, subtree.end(), [&](EntityId id) {
        return scene.has<PrefabInstance>(id);
    });
    if (owner && owner != root) {
        refused = std::string("This entity belongs to a prefab - select '") + entityName(scene, owner).buf
            + "', the instance root, to save it with the rest";
    } else if (Prefab::isUnbuiltInstance(scene, root)) {
        refused = "This instance's prefab could not be opened, so there is nothing to save";
    } else if (inside != subtree.end()) {
        refused = std::string("'") + entityName(scene, *inside).buf
            + "' is a prefab of its own, and a prefab cannot hold another - unpack it or move it out first";
    }
    if (!refused.empty()) state.shell.toasts.push(ToastKind::Warning, refused);
    return !refused.empty();
}

// Only the kinds that writeAssets writes: materials and terrains.
AssetSet assetsOf(
    const Scene& scene,
    const std::vector<EntityId>& entities,
    const ResourceManager& resources
) {
    SceneAssets::EntityAssetRefs refs;
    for (const EntityId entity : entities) SceneAssets::collectAssetRefs(scene, entity, resources, refs);
    for (const auto& [type, name] : refs.names) {
        if (type != AssetType::Terrain) continue;
        if (const TerrainHandle terrain = resources.findByName<TerrainAsset>(name)) refs.handles.emplace_back(type, terrain.key);
    }

    AssetSet assets;
    for (const auto& [type, key] : refs.handles) {
        if (type == AssetType::Terrain) assets.add(type, key);
    }
    SceneAssets::forEachMaterialOf(refs, resources, [&](MaterialHandle material) { assets.add(material); });
    return assets;
}

// Empty when the prefab keeps every reference of its entities.
std::string lostReferences(
    const Scene& scene,
    const ResourceManager& resources,
    EntityId root,
    const std::vector<EntityId>& subtree
) {
    std::vector<EntityId> outside;
    Prefab::writeEntities(scene, subtree, resources, root, &outside);
    const auto gone = [&](EntityId entity) { return !scene.isAlive(entity); };
    outside.erase(std::remove_if(outside.begin(), outside.end(), gone), outside.end());
    if (outside.empty()) return {};
    const size_t others    = outside.size() - 1;
    const std::string rest = others > 0 ? " and " + std::to_string(others) + " more" : std::string();
    return "its reference to '" + std::string(entityName(scene, outside.front())) + "'" + rest
        + ": a prefab cannot refer to what is outside it";
}

using FileText = std::optional<std::string>;  ///< Empty when there is no file.

FileText textOf(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::string text;
    if (!in || !readRest(in, text)) return std::nullopt;
    return text;
}

// The file's part of a saved prefab's step. It goes first in the group, so that an undo deletes a new file once no instance is left.
class PrefabFileCommand : public Command {
    public:
        PrefabFileCommand(FrameContext& frame, std::string path, FileText before, FileText after)
            : m_frame(&frame)
            , m_path(std::move(path))
            , m_before(std::move(before))
            , m_after(std::move(after))
        {}
        ~PrefabFileCommand() override = default;

        PrefabFileCommand(const PrefabFileCommand& other) = delete;
        PrefabFileCommand& operator=(const PrefabFileCommand& other) = delete;

        PrefabFileCommand(PrefabFileCommand && other) = delete;
        PrefabFileCommand& operator=(PrefabFileCommand && other) = delete;

    public:
        void redo(Scene&, EditorState& state) override { replace(state, m_before, m_after); }
        void undo(Scene&, EditorState& state) override { replace(state, m_after, m_before); }
        const char* label() const override { return "Save Prefab"; }
        size_t bytes() const override {
            size_t held = sizeof(*this) + m_path.capacity();
            for (const FileText* text : {&m_before, &m_after}) held += *text ? (*text)->capacity() : 0;
            return held;
        }

    private:
        void replace(EditorState& state, const FileText& from, const FileText& to) const;

    private:
        FrameContext* m_frame;  ///< The session, which outlives the history.
        std::string   m_path;   ///< Relative to the project.
        FileText      m_before;
        FileText      m_after;
};

void PrefabFileCommand::replace(EditorState& state, const FileText& from, const FileText& to) const {
    const FileText now = textOf(Roots::resolveProjectPath(m_path));
    if (now == to) return;
    std::string why;
    if (now && now != from) {
        why = m_path + " changed outside the editor since";
    } else if (!to) {
        why = deleteUnused(*m_frame, m_path);
    } else if (!Prefab::writeText(m_path, *to)) {
        why = m_path + " could not be written";
    }
    if (!why.empty()) state.shell.toasts.push(ToastKind::Warning, why + ": the file stays as it is");
}

std::vector<SubtreeSnapshot> captureAll(const Scene& scene, const std::vector<EntityId>& roots) {
    std::vector<SubtreeSnapshot> captured;
    for (const EntityId root : roots) captured.push_back(SubtreeSnapshot::capture(scene, root));
    return captured;
}

// The path is relative to the project, because the instance stores it.
bool writePrefab(EditorCoreContext& ec, EntityId root, const std::string& path, const char* label) {
    Scene& scene = ec.frame.scene;
    ResourceManager& resources = ec.frame.resources;
    EditorState& state = ec.state;
    const std::vector<EntityId> subtree = HierarchyOperations::collectSubtree(scene, root);
    const std::string lost = lostReferences(scene, resources, root, subtree);

    // Written too, so that a later session finds the assets that the prefab names.
    const AssetSet named     = assetsOf(scene, subtree, resources);
    const AssetWrites writes = writeAssets(resources, &named);

    std::vector<EntityId> instances{root};
    scene.forEach<PrefabInstance>([&](EntityId id, const PrefabInstance& of) {
        if (id != root && of.source == path) instances.push_back(id);
    });
    const std::filesystem::path file = Roots::resolveProjectPath(path);
    FileText textBefore = textOf(file);
    std::vector<SubtreeSnapshot> before = captureAll(scene, instances);

    const std::string shown = std::filesystem::path(path).stem().string();
    if (!Prefab::save(scene, root, path, resources)) {
        state.shell.toasts.push(ToastKind::Error, "Could not save prefab '" + shown + "': the Console says why");
        return false;
    }

    // The saved instance still has the reference that the file lacks, so it is built again as the others are.
    if (!lost.empty()) scene.get<PrefabInstance>(root).fileHash = 0;
    for (const EntityId instance : instances) Prefab::refresh(scene, resources, instance);

    auto step = std::make_unique<CompositeCommand>(label);
    step->add(std::make_unique<PrefabFileCommand>(ec.frame, path, std::move(textBefore), textOf(file)));
    std::vector<SubtreeSnapshot> after = captureAll(scene, instances);
    for (size_t i = 0; i < instances.size(); ++i) {
        step->add(std::make_unique<SubtreeReplaceCommand>(std::move(before[i]), std::move(after[i]), label));
    }
    state.document.commands.push(std::move(step));

    const std::string missed = writes.missed();
    const std::string saved  = "Saved prefab '" + shown + "'";
    if (!missed.empty())    state.shell.toasts.push(ToastKind::Error, saved + ", but " + missed);
    else if (!lost.empty()) state.shell.toasts.push(ToastKind::Warning, saved + " without " + lost);
    else                    state.shell.toasts.push(ToastKind::Done, saved);
    return true;
}

} // namespace

bool saveAsPrefab(EditorCoreContext& ec, EntityId entity) {
    const Scene& scene = ec.frame.scene;
    if (!scene.isAlive(entity) || refusedSave(scene, ec.state, entity)) return false;
    const std::string file = freePrefabStem(prefabStem(scene, entity)) + SCENE_EXTENSION;
    const std::string path = Roots::toProjectRelative((Roots::prefabs() / file).string());
    return writePrefab(ec, entity, path, "Save as Prefab");
}

bool applyToPrefab(EditorCoreContext& ec, EntityId root) {
    const Scene& scene = ec.frame.scene;
    const PrefabInstance* instance = scene.tryGet<PrefabInstance>(root);
    if (!instance || refusedSave(scene, ec.state, root)) return false;
    const std::string path = instance->source;
    const std::filesystem::path file = Roots::resolveProjectPath(path);
    if (!mayWriteOver(file, instance->fileHash, "use Apply to Prefab", ec.state)) return false;
    return writePrefab(ec, root, path, "Apply to Prefab");
}

void stepHistory(EditorCoreContext& ec, void (CommandStack::*step)(Scene&, EditorState&)) {
    Scene& scene = ec.frame.scene;
    const std::set<std::pair<uint32_t, uint64_t>> before = builtInstances(scene);
    (ec.state.document.commands.*step)(scene, ec.state);
    std::vector<EntityId> rebuilt;
    for (const auto& [slot, fileHash] : builtInstances(scene)) {
        const EntityId root = scene.liveAt(slot);
        const bool same     = before.count({slot, fileHash}) > 0;
        if (same || !Prefab::refresh(scene, ec.frame.resources, root)) continue;
        const std::vector<EntityId> parts = HierarchyOperations::collectSubtree(scene, root);
        rebuilt.insert(rebuilt.end(), parts.begin(), parts.end());
    }
    if (!rebuilt.empty()) ec.state.document.commands.forget(rebuilt);
}

EntityId placePrefab(EditorCoreContext& ec, const std::string& path, const ViewAim& aim) {
    Scene& scene = ec.frame.scene;
    PrefabInstance instance;
    instance.source = path;
    const EntityId root = buildInstance(ec, instance);
    if (!root) return {};
    ViewPlacement::place(scene, ec.frame.resources, root, aim, 0.0f);
    SubtreeSnapshot placed = SubtreeSnapshot::capture(scene, root);
    ec.state.document.commands.push(std::make_unique<CreateSubtreeCommand>(std::move(placed), "Place Prefab"));
    ec.state.document.selection.select(root);
    return root;
}

} // namespace Vkm::Engine::EditorActions
