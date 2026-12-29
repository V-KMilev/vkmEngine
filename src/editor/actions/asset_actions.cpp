#define VKM_LOG_CATEGORY "EDITOR"

#include "actions/asset_actions.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "vkm_log/logger.h"

#include "actions/asset_use.h"
#include "session/asset/asset_files.h"
#include "session/asset/asset_writes.h"
#include "undo/asset_commands.h"
#include "undo/command.h"
#include "base/free_name.h"
#include "io/asset/asset_names.h"
#include "io/project/roots.h"
#include "undo/component_edit.h"
#include "editor_state.h"
#include "entity_clipboard.h"
#include "ecs/scene.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/audio/audio_source.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/script/script_component.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/settings/environment.h"
#include "io/scene/asset_refs.h"
#include "resource/resource_manager.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/terrain_asset.h"
#include "io/asset/asset_loader.h"
#include "engine_defaults.h"
#include "editor_core_context.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/font_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset/texture_asset.h"
#include "session/play_session.h"
#include "system/audio/audio_system.h"

namespace Vkm::Engine::EditorActions {

namespace {

std::string homeFileName(std::string_view folder, const std::string& stem, std::string_view extension) {
    const std::filesystem::path file = Roots::assets() / folder / (stem + std::string(extension));
    return Roots::toProjectRelative(file.string());
}

// A file on disk takes a name too, because a save would write over it.
std::string freeMaterialName(ResourceManager& resources, const std::string& base) {
    const auto fileOf = [](const std::string& stem) {
        return homeFileName(Roots::MATERIALS_FOLDER, stem, MATERIAL_EXTENSION);
    };
    const std::string stem = firstFreeName(base, [&](const std::string& candidate) {
        std::error_code ec;
        return static_cast<bool>(resources.findByName<MaterialAsset>(fileOf(candidate)))
            || std::filesystem::exists(Roots::resolveProjectPath(fileOf(candidate)), ec);
    });
    return fileOf(stem);
}

bool isFreeSuffix(const std::string& tail) {
    if (tail.size() < 4 || tail.rfind(" (", 0) != 0 || tail.back() != ')') return false;
    const auto digit = [](unsigned char c) { return std::isdigit(c) != 0; };
    return std::all_of(tail.begin() + 2, tail.end() - 1, digit);
}

// A copy of "Brick copy" is "Brick copy (2)", not "Brick copy copy".
std::string copyNameOf(const std::string& name) {
    if (name == EngineDefaults::MATERIAL) return "Material";
    const std::string stem = std::filesystem::path(AssetName::fileOf(name)).stem().string();
    if (!AssetName::partOf(name).empty()) return stem + " " + AssetName::partOf(name) + " copy";
    const std::string& base = stem;
    const size_t at = base.rfind(" copy");
    const bool marked = at != std::string::npos;
    const bool copied = marked && (at + 5 == base.size() || isFreeSuffix(base.substr(at + 5)));
    return (copied ? base.substr(0, at) : base) + " copy";
}

template<typename Fn>
void eachOf(const ResourceManager& resources, const std::string& file, Fn&& fn) {
    forEachAssetKind([&](auto kind) {
        using Asset = typename decltype(kind)::Type;
        resources.forEachOfType<Asset>([&](Handle<Asset> handle, const Asset& asset) {
            if (asset.isHidden() || !AssetFiles::isOf(asset.name(), file)) return;
            fn(ASSET_TYPE<Asset>, handle.key, asset.name());
        });
    });
}

// The instances whose prefab's file is still the one that they were built from.
std::vector<EntityId> instancesAsBuilt(const Scene& scene) {
    std::vector<EntityId> asBuilt;
    scene.forEach<PrefabInstance>([&](EntityId root, const PrefabInstance& instance) {
        if (hashNow(Roots::resolveProjectPath(instance.source)) == instance.fileHash) asBuilt.push_back(root);
    });
    return asBuilt;
}

// The open world and the clipboards hold some names as text, which the new name of a loaded asset does not reach.
void renameInOpen(Scene& scene, EditorState& state, const std::string& from, const std::string& to) {
    const auto follow = [&](std::string& name) {
        if (name == from) name = to;
    };
    follow(scene.environment().sky.hdrPath);
    scene.forEach<UIText>([&](EntityId, UIText& text) { follow(text.font); });
    scene.forEach<PrefabInstance>([&](EntityId, PrefabInstance& instance) {
        follow(instance.source);
        for (PrefabOverride& entry : instance.overrides) AssetFiles::renameIn(entry.value.text, from, to);
    });
    scene.forEach<ScriptComponent>([&](EntityId, ScriptComponent& script) {
        SceneAssets::forEachPrefabRef(script, follow);
        for (UnknownBehavior& held : script.unknown) AssetFiles::renameIn(held.properties.text, from, to);
    });
    // Only the card that a component was copied from can read it.
    state.document.componentClipboard.reset();
    if (!state.shell.entityClipboard) return;
    auto clip = std::make_shared<EntityClipboard>(*state.shell.entityClipboard);
    AssetFiles::renameIn(clip->entities, from, to);
    state.shell.entityClipboard = std::move(clip);
}

class MoveFileCommand : public Command {
    public:
        MoveFileCommand(FrameContext& frame, std::string from, std::string to)
            : m_frame(&frame)
            , m_from(std::move(from))
            , m_to(std::move(to))
        {}
        ~MoveFileCommand() override = default;

        MoveFileCommand(const MoveFileCommand& other) = delete;
        MoveFileCommand& operator=(const MoveFileCommand& other) = delete;

        MoveFileCommand(MoveFileCommand && other) = delete;
        MoveFileCommand& operator=(MoveFileCommand && other) = delete;

    public:
        bool moveFile(Scene& scene, EditorState& state, const std::string& from, const std::string& to) {
            // The move may write the open scene's file and those of its prefabs again, and that is no change from outside.
            Document& document = state.document;
            const bool asRead = !document.path.empty() && hashNow(document.path) == document.fileHash;
            const std::vector<EntityId> asBuilt = instancesAsBuilt(scene);
            const AssetFiles::Outcome outcome = AssetFiles::move(
                from,
                to,
                m_frame->project,
                m_frame->resources,
                *state.project.cook
            );
            if (!outcome.refused.empty()) {
                state.shell.toasts.push(ToastKind::Error, outcome.refused);
                return false;
            }
            if (asRead) document.fileHash = hashNow(document.path);
            renameInOpen(scene, state, from, to);
            for (const EntityId root : asBuilt) {
                PrefabInstance& instance = scene.get<PrefabInstance>(root);
                instance.fileHash = hashNow(Roots::resolveProjectPath(instance.source));
            }
            std::string said = "Moved " + from + " to " + to;
            if (!outcome.unwritten.empty()) {
                const std::string count = std::to_string(outcome.unwritten.size());
                said += "; " + count + " file(s) may still name the old path: the Console says why";
            }
            if (!outcome.code.empty()) {
                const size_t more = outcome.code.size() - 1;
                said += "; your code spells the old path in " + outcome.code.front();
                if (more > 0) said += " and " + std::to_string(more) + " more";
            }
            state.shell.toasts.push(outcome.unwritten.empty() ? ToastKind::Done : ToastKind::Error, said);
            return true;
        }

        void redo(Scene& scene, EditorState& state) override {
            m_refused = !moveFile(scene, state, m_from, m_to);
        }
        void undo(Scene& scene, EditorState& state) override {
            m_refused = !moveFile(scene, state, m_to, m_from);
        }
        bool refused() const override { return m_refused; }
        const char* label() const override { return "Rename File"; }
        size_t bytes() const override { return sizeof(*this); }

    private:
        FrameContext* m_frame;  ///< The session, which outlives the history.
        std::string   m_from;
        std::string   m_to;
        bool          m_refused = false;
};

template<typename Asset>
bool renameUnsaved(
    ResourceManager& resources,
    EditorState& state,
    Handle<Asset> handle,
    const std::string& to
) {
    std::error_code fsError;
    if (std::filesystem::exists(Roots::resolveProjectPath(to), fsError) || resources.findByName<Asset>(to)) {
        state.shell.toasts.push(ToastKind::Error, to + " is taken");
        return false;
    }
    const std::string from = resources.get(handle).name();
    resources.rename(handle, to);
    state.document.commands.push(
        std::make_unique<RenameAssetCommand<Handle<Asset>>>(resources, handle, from, to, "Rename Asset")
    );
    return true;
}

bool meshTarget(const Scene& scene, EntityId id) { return scene.has<Mesh>(id); }

void assignMaterial(EditorCoreContext& ec, EntityId id, StorageIndex key) {
    EditScope<Mesh>(ec, id, "Assign Material")->material = MaterialHandle{key};
}

void assignMesh(EditorCoreContext& ec, EntityId id, StorageIndex key) {
    EditScope<Mesh>(ec, id, "Assign Mesh")->mesh = MeshHandle{key};
}

bool animatorTarget(const Scene& scene, EntityId id) { return scene.has<Animator>(id); }

void assignSkeleton(EditorCoreContext& ec, EntityId id, StorageIndex key) {
    EditScope<Animator>(ec, id, "Assign Skeleton")->skeleton = SkeletonHandle{key};
}

void assignClip(EditorCoreContext& ec, EntityId id, StorageIndex key) {
    EditScope<Animator> animator(ec, id, "Assign Clip");
    animator->clip = AnimationClipHandle{key};
    // Not with crossFadeTo(), because the editor does not advance the clock that a blend runs on.
    animator->time = 0.0f;
}

bool audioTarget(const Scene& scene, EntityId id) { return scene.has<AudioSource>(id); }

bool terrainTarget(const Scene& scene, EntityId id) { return scene.has<Terrain>(id); }

void assignTerrain(EditorCoreContext& ec, EntityId id, StorageIndex key) {
    EditScope<Terrain>(ec, id, "Assign Terrain")->terrain = TerrainHandle{key};
}

void assignSound(EditorCoreContext& ec, EntityId id, StorageIndex key) {
    EditScope<AudioSource>(ec, id, "Assign Sound")->clip = AudioClipHandle{key};
}

struct Assignment {
    AssetType type;
    bool (*target)(const Scene&, EntityId);
    void (*assign)(EditorCoreContext&, EntityId, StorageIndex);
};

constexpr Assignment ASSIGNMENTS[] = {
    {AssetType::Material,      &meshTarget,     &assignMaterial},
    {AssetType::Mesh,          &meshTarget,     &assignMesh},
    {AssetType::Skeleton,      &animatorTarget, &assignSkeleton},
    {AssetType::AnimationClip, &animatorTarget, &assignClip},
    {AssetType::AudioClip,     &audioTarget,    &assignSound},
    {AssetType::Terrain,       &terrainTarget,  &assignTerrain},
};

const Assignment* assignmentOf(AssetType type) {
    for (const Assignment& given : ASSIGNMENTS) {
        if (given.type == type) return &given;
    }
    return nullptr;
}

} // namespace

MaterialHandle copyMaterial(ResourceManager& resources, MaterialHandle base, const std::string& name) {
    // Only the values are copied, because a copy of a hidden asset would be hidden too.
    const MaterialHandle copy = resources.add(MaterialAsset{}, freeMaterialName(resources, name));
    MaterialAsset values = resources.get(base);
    resources.swapValue(copy, values);
    return copy;
}

bool isOfModel(const ResourceManager& resources, MaterialHandle material) {
    const MaterialAsset* held = resources.tryGet(material);
    return held && !AssetName::partOf(held->name()).empty();
}

MaterialHandle forkMaterial(EditorCoreContext& ec, EntityId entity, MaterialHandle material) {
    ResourceManager& resources = ec.frame.resources;
    if (!material) return MaterialHandle{};
    const MaterialHandle fork = copyMaterial(resources, material, copyNameOf(resources.get(material).name()));
    if (!fork) return fork;

    const Scene& scene = ec.world();
    const Mesh* mesh   = scene.isAlive(entity) ? scene.tryGet<Mesh>(entity) : nullptr;
    if (mesh && mesh->material == material) {
        EditScope<Mesh> edit(ec, entity, "Duplicate Material");
        edit->material = fork;
    }
    ec.state.shell.openAssetEditor(AssetType::Material, fork.key);
    return fork;
}

MaterialHandle copyMaterialToEdit(ResourceManager& resources, EditorState& state, MaterialHandle material) {
    const MaterialHandle copy = copyMaterial(resources, material, copyNameOf(resources.get(material).name()));
    if (!copy) return copy;
    state.document.commands.markChanged();
    state.shell.openAssetEditor(AssetType::Material, copy.key);
    return copy;
}

MaterialHandle createNewMaterial(ResourceManager& resources, EditorState& state) {
    // Read from the engine's folder, so that the project gets no copy of the default.
    const Loader engine = Loader::engine(resources).readingNow();
    const MaterialHandle base = loadAsset<MaterialAsset>(EngineDefaults::MATERIAL, engine);
    if (!base) return MaterialHandle{};

    const MaterialHandle h = copyMaterial(resources, base, "Material");
    if (!h) return MaterialHandle{};

    state.document.commands.markChanged();
    return h;
}

TerrainHandle createNewTerrain(ResourceManager& resources) {
    const auto fileOf = [](const std::string& stem) {
        return homeFileName(Roots::TERRAINS_FOLDER, stem, TERRAIN_EXTENSION);
    };
    const auto taken = [&](const std::string& stem) {
        const std::string path = fileOf(stem);
        if (resources.findByName<TerrainAsset>(path)) return true;
        std::error_code ec;
        return std::filesystem::exists(Roots::resolveProjectPath(path), ec);
    };
    const std::string name = fileOf(firstFreeName("terrain", taken));
    TerrainAsset terrain;
    const size_t vertices = static_cast<size_t>(terrain.resolution) * terrain.resolution;
    terrain.heights.assign(vertices, 0.0f);
    terrain.weights.assign(vertices * TerrainAsset::WEIGHTS_PER_VERTEX, 0);
    for (size_t v = 0; v < vertices; ++v) terrain.weights[v * TerrainAsset::WEIGHTS_PER_VERTEX] = 255;
    terrain.layers[0] = EngineDefaults::load<MaterialAsset>(EngineDefaults::MATERIAL, resources);
    return resources.add(std::move(terrain), name);
}

bool deleteAsset(EditorCoreContext& ec, AssetType type, StorageIndex key) {
    EditorState& state = ec.state;
    ResourceManager& resources = ec.frame.resources;
    const bool used    = AssetUse::isUsed(type, key, ec.frame.scene, resources);
    const bool playing = ec.play.isPlaying();
    VKM_ASSERT(!used && !playing, "an asset is deleted only while nothing uses it, outside a play session");
    const std::string name = resources.nameOf(type, key);
    const std::string file = AssetName::fileOf(name);
    std::error_code fsError;
    // An asset that was never saved has no file.
    const bool onDisk = std::filesystem::exists(Roots::resolveProjectPath(file), fsError);
    std::string user  = used ? name : std::string();
    if (onDisk) {
        eachOf(resources, file, [&](AssetType part, StorageIndex slot, const std::string& partName) {
            if (user.empty() && AssetUse::isUsed(part, slot, ec.frame.scene, resources)) user = partName;
        });
    }
    if (playing || !user.empty()) {
        LOG_WARNING("Refused to delete %s: %s", file.c_str(), playing ? "a play session runs" : "in use");
        state.shell.toasts.push(
            ToastKind::Error,
            playing ? "Stop the session to delete an asset" : "In use: not deleted (" + user + ")"
        );
        return false;
    }
    // A voice keeps its samples, so a removed clip would play on.
    const auto stopHeard = [&](AssetType part, StorageIndex slot, const std::string&) {
        if (part == AssetType::AudioClip && state.document.audition.owner.clip.key == slot) {
            state.document.audition.stop(ec.audioSystem.device());
        }
    };
    if (onDisk) {
        eachOf(resources, file, stopHeard);
        const AssetFiles::Outcome outcome = AssetFiles::remove(file, ec.frame.project, resources);
        if (!outcome.refused.empty()) {
            state.shell.toasts.push(ToastKind::Error, outcome.refused + ": not deleted");
            return false;
        }
    } else {
        stopHeard(type, key, name);
        withAssetKind(type, [&](auto kind) { resources.remove(Handle<typename decltype(kind)::Type>{key}); });
    }
    // Both may still hold a handle of a deleted asset.
    state.document.commands.clear();
    state.document.componentClipboard.reset();
    state.document.commands.markChanged();
    return true;
}

bool moveFile(EditorCoreContext& ec, const std::string& from, const std::string& to) {
    // Stop brings back a world and an undo history that hold the old name.
    if (ec.play.isPlaying()) {
        ec.state.shell.toasts.push(ToastKind::Error, "Stop the session to rename a file");
        return false;
    }
    auto step = std::make_unique<MoveFileCommand>(ec.frame, from, to);
    if (!step->moveFile(ec.frame.scene, ec.state, from, to)) return false;
    ec.state.document.commands.push(std::move(step));
    return true;
}

bool renameAsset(EditorCoreContext& ec, AssetType type, StorageIndex key, const std::string& typed) {
    EditorState& state = ec.state;
    ResourceManager& resources = ec.frame.resources;
    const std::string name = resources.nameOf(type, key);
    const std::string file = AssetName::fileOf(name);
    const AssetFiles::Target target = AssetFiles::targetOf(file, typed);
    if (!target.refused.empty()) {
        state.shell.toasts.push(ToastKind::Error, target.refused);
        return false;
    }
    const std::string& to = target.name;
    if (to == file) return false;
    std::error_code fsError;
    if (std::filesystem::exists(Roots::resolveProjectPath(file), fsError)) return moveFile(ec, file, to);
    // Only these two are made in the editor, and have no file before the first save.
    if (type == AssetType::Material) return renameUnsaved(resources, state, MaterialHandle{key}, to);
    if (type == AssetType::Terrain)  return renameUnsaved(resources, state, TerrainHandle{key}, to);
    state.shell.toasts.push(ToastKind::Error, file + " is not there to rename");
    return false;
}

bool assignsTo(AssetType type, const Scene& scene, EntityId entity) {
    const Assignment* given = assignmentOf(type);
    return given && given->target(scene, entity);
}

void assignAsset(EditorCoreContext& ec, EntityId entity, AssetType type, StorageIndex key) {
    if (const Assignment* given = assignmentOf(type)) given->assign(ec, entity, key);
}

} // namespace Vkm::Engine::EditorActions
