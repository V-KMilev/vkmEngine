#define VKM_LOG_CATEGORY "EDITOR"

#include "session/scene_session.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "vkm_log/logger.h"

#include "core/clock.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame_context.h"
#include "debug/error/engine_error_log.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/render/camera.h"
#include "ecs/scene.h"
#include "session/play_snapshot.h"
#include "session/project/project_controller.h"
#include "session/scene_recovery.h"
#include "session/asset/asset_writes.h"
#include "editor_settings.h"
#include "editor_state.h"
#include "engine_defaults.h"
#include "entity_clipboard.h"
#include "io/scene/scene_serializer.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "resource/resource_manager.h"
#include "net/net_session.h"
#include "view/camera_controller_system.h"
#include "system/script/behavior_system.h"
#include "system/script/module/script_module.h"

namespace Vkm::Engine {

namespace {

std::string selectedName(const Scene& scene, const Document& document) {
    // tryGet also works for an entity that is gone.
    const Name* name = scene.tryGet<Name>(document.selection.active());
    return name ? name->value : std::string{};
}

void selectByName(const Scene& scene, Document& document, const std::string& name) {
    if (name.empty()) return;
    scene.forEach<Name>([&](EntityId id, const Name& n) {
        if (!document.selection.active() && name == n.value) document.selection.select(id);
    });
}

void prune(const Scene& scene, std::vector<EntityId>& entities) {
    const auto gone = [&](EntityId id) { return !scene.isAlive(id); };
    entities.erase(std::remove_if(entities.begin(), entities.end(), gone), entities.end());
}

void warnOfActiveCameras(const Scene& scene, const std::string& path) {
    int active = 0;
    scene.forEach<Camera, Transform>([&](EntityId, const Camera& camera, const Transform&) {
        if (camera.active) ++active;
    });
    if (active <= 1) return;
    LOG_WARNING(
        "SceneSession: %d cameras marked active in %s - a session renders through the one in the lowest slot",
        active,
        path.c_str()
    );
}

// So that `vkm run` starts with the saved scene.
void startGameIn(Project& project, EditorState& state, const std::string& path) {
    if (!project.entryScene.empty()) return;
    const std::string scene = Roots::toProjectRelative(path);
    project.entryScene = scene;
    state.shell.toasts.push(ToastKind::Done, "The game now starts in " + scene);
}

// An open that was given up reports nothing, because another one took its place.
SceneChange::Opened unlessGivenUp(std::function<void(FrameContext&, bool)> opened) {
    return [opened = std::move(opened)](FrameContext& ctx, SceneChange::OpenEnd end) {
        if (end != SceneChange::OpenEnd::GivenUp) opened(ctx, end == SceneChange::OpenEnd::Came);
    };
}

} // namespace

EditorMarks EditorMarks::of(const Document& document) {
    return {document.selection, document.hiddenInView, document.lockedInView};
}

SceneSession::SceneSession(CameraControllerSystem& cameraController, BehaviorSystem& behaviors)
    : m_cameraController(cameraController)
    , m_behaviors(behaviors)
{}

SceneSession::~SceneSession() = default;

bool SceneSession::writeScene(FrameContext& ctx, EditorState& state, const std::string& path) {
    // The copy is written first, so that a save that is cut short loses nothing.
    if (!m_copy.file.empty()) writeRecoveryCopy(ctx, state);
    if (!mayWriteOver(path, state.document.fileHash, state.shell.toasts)) return false;
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    const AssetWrites writes = writeAssets(ctx.resources);

    const std::string shown = std::filesystem::path(path).filename().string();
    if (!SceneSerializer::save(ctx.scene, ctx.resources, path)) {
        LOG_ERROR("SceneSession: failed to write %s - scene remains dirty", path.c_str());
        state.shell.toasts.push(ToastKind::Error, "Save failed: " + shown);
        return false;
    }
    state.document.fileHash = hashNow(path);
    // The shape of a terrain and the values of a material are in files of their own.
    if (const std::string missed = writes.missed(); !missed.empty()) {
        state.shell.toasts.push(ToastKind::Error, "Saved " + shown + ", but " + missed);
        return false;
    }
    pushRecent(state.project.recentScenes, path);
    state.document.commands.markSaved();
    dropCopy();
    state.shell.toasts.push(ToastKind::Done, "Saved " + shown);
    return true;
}

std::vector<std::filesystem::path> SceneSession::leftOf(const std::string& scenePath) const {
    const std::filesystem::path dir = EditorSettings::recoveryFolder();
    if (dir.empty()) return {};
    std::vector<std::filesystem::path> copies = SceneRecovery::copiesOf(
        SceneRecovery::pathFor(dir, Roots::projectRoot(), scenePath)
    );
    copies.erase(std::remove(copies.begin(), copies.end(), m_copy.file), copies.end());
    return copies;
}

void SceneSession::dropCopy() {
    SceneRecovery::discard(std::exchange(m_copy, {}).file);
    m_recoveryTimer = 0.0f;
}

void SceneSession::leaveCopy(const FrameContext& ctx, const EditorState& state, bool playing) {
    if (!state.document.commands.isDirty()) dropCopy();
    else if (!playing) writeRecoveryCopy(ctx, state);
}

void SceneSession::giveUpChanges(EditorState& state) {
    dropCopy();
    state.document.commands.markSaved();
}

void SceneSession::discardRecovery(const std::string& scenePath) const {
    const std::vector<std::filesystem::path> copies = leftOf(scenePath);
    if (!copies.empty()) SceneRecovery::discard(copies.front());
}

bool SceneSession::offerRecovery(EditorState& state, const std::string& scenePath) const {
    for (const std::filesystem::path& copy : leftOf(scenePath)) {
        if (SceneRecovery::isUnsaved(copy, scenePath)) {
            state.project.recoveryOffer = scenePath;
            return true;
        }
        SceneRecovery::discard(copy);
    }
    return false;
}

void SceneSession::offerSceneWithoutFile(EditorState& state) const {
    if (offerRecovery(state, {})) return;
    const std::filesystem::path dir = EditorSettings::recoveryFolder();
    if (dir.empty()) return;
    const std::optional<std::string> scene = SceneRecovery::sceneWithoutFile(dir);
    if (scene) offerRecovery(state, *scene);
}

void SceneSession::updateRecoveryCopy(const FrameContext& ctx, const EditorState& state, bool playing) {
    if (playing) return;
    m_recoveryTimer = state.document.commands.isDirty() ? m_recoveryTimer + ctx.clock.deltaTime() : 0.0f;
    if (m_recoveryTimer < SceneRecovery::INTERVAL) return;
    m_recoveryTimer = 0.0f;
    writeRecoveryCopy(ctx, state);
}

void SceneSession::writeRecoveryCopy(const FrameContext& ctx, const EditorState& state) {
    const Document& document = state.document;
    const CommandStack& history = document.commands;
    const WorldStamp now = WorldStamp::of(ctx.scene, history, ctx.resources);
    const bool sameScene = !m_copy.file.empty() && m_copy.scene == document.path;
    const std::filesystem::path dir = EditorSettings::recoveryFolder();
    if (dir.empty() || !history.isDirty() || (sameScene && m_copy.holds == now)) return;
    m_copy.holds.reset();

    const std::filesystem::path copy = sameScene ? m_copy.file : SceneRecovery::freePath(
        SceneRecovery::pathFor(dir, Roots::projectRoot(), document.path)
    );
    SceneRecovery::Source source{Roots::toProjectRelative(document.path), document.fileHash, {}};
    const AssetWrites kept = writeAssetCopies(ctx.resources, SceneRecovery::terrainsOf(copy), source.assets);
    SceneRecovery::writeSource(copy, source);
    if (!kept.terrains) LOG_WARNING("Could not keep the unsaved terrains beside %s", copy.string().c_str());
    if (!kept.materials) LOG_WARNING("Could not keep the unsaved materials beside %s", copy.string().c_str());
    if (!SceneSerializer::save(ctx.scene, ctx.resources, copy.string())) {
        LOG_WARNING("Could not keep a copy of the unsaved changes at %s", copy.string().c_str());
        return;
    }
    const bool whole = kept.terrains && kept.materials && settled(history, false);
    // A Save As that failed gave the scene another name, and so another copy. The old one is not needed any more.
    if (!sameScene) SceneRecovery::discard(m_copy.file);
    m_copy = {copy, document.path, whole ? std::optional(now) : std::nullopt};
}

void SceneSession::recover(FrameContext& ctx, EditorState& state, const std::string& path) {
    // The document keeps the scene's own path.
    const std::vector<std::filesystem::path> copies = leftOf(path);
    if (copies.empty()) return;
    const std::filesystem::path copy = copies.front();
    const std::vector<std::string> changed = SceneRecovery::changedSince(SceneRecovery::readSource(copy));
    const uint64_t world = ctx.scene.epoch();
    m_arriving = path;
    placeNewAssets(SceneRecovery::terrainsOf(copy));
    const auto opened = [this, &state, path, copy, changed](FrameContext& frame, bool loaded) {
        m_arriving.reset();
        if (!loaded) {
            state.shell.toasts.push(
                ToastKind::Error,
                "The kept copy could not be read; it is left where it is"
            );
            return;
        }
        const size_t lost = readAssetCopies(frame.resources, SceneRecovery::terrainsOf(copy));
        resetDocument(frame, state, path);
        restoreView(frame.scene, state);
        state.document.commands.markChanged();
        if (lost > 0) {
            // The copy still holds what could not be brought back, so this session does not take it over.
            const std::string message = "Recovered the unsaved changes, but " + std::to_string(lost)
                + " asset(s) could not be brought back. The copy stays until you discard it, their files in "
                + SceneRecovery::terrainsOf(copy).string();
            state.shell.toasts.push(ToastKind::Error, message, ConsoleView::Log);
            return;
        }
        m_copy = {copy, path, WorldStamp::of(frame.scene, state.document.commands, frame.resources)};
        for (const std::string& file : changed) LOG_WARNING("%s changed since the copy was made", file.c_str());
        const std::string since = std::to_string(changed.size()) + " file(s) changed since, which a save writes over";
        if (changed.empty()) state.shell.toasts.push(ToastKind::Info, "Recovered the unsaved changes - save to keep them");
        else state.shell.toasts.push(ToastKind::Warning, "Recovered the unsaved changes, but " + since, ConsoleView::Log);
    };
    ctx.sceneChange.open(copy.string(), world, unlessGivenUp(opened));
}

bool SceneSession::reloadCode(FrameContext& ctx, CommandStack& history, ScriptModule& module) {
    std::vector<ScriptComponent*> held;
    history.forEachScript([&](ScriptComponent& script) { held.push_back(&script); });
    if (!module.reload(ctx.scene, ctx.resources, m_behaviors, ctx.events, held)) return false;
    // A reload removes the messages that the module registered with the network.
    module.setupNetwork(ctx.net, ctx.carried);
    return true;
}

void SceneSession::save(FrameContext& ctx, EditorState& state) {
    ProjectController::save(ctx.project, state);
    if (state.document.path.empty()) {
        requestSaveAs(state);
        return;
    }
    writeScene(ctx, state, state.document.path);
}

void SceneSession::loadPath(FrameContext& ctx, EditorState& state, const std::string& path) {
    if (path.empty()) return;
    rememberView(state);
    Opening opening{path, selectedName(ctx.scene, state.document)};
    m_arriving = path;
    const auto opened = [this, &state, opening](FrameContext& frame, bool loaded) {
        finishOpen(frame, state, opening, loaded);
    };
    ctx.sceneChange.open(path, ctx.scene.epoch(), unlessGivenUp(opened));
}

void SceneSession::openEntryScene(FrameContext& ctx, EditorState& state, const std::string& entryScene) {
    m_arriving = entryScene;
    if (entryScene.empty()) {
        LOG_INFO("SceneSession: the project names no entry scene; the default scene stands in");
        openDefaultScene(ctx, state, DefaultFor::StandIn);
        return;
    }
    const std::string path  = Roots::resolveProjectPath(entryScene).string();
    const uint64_t    world = ctx.scene.epoch();
    const auto opened = [this, &state, path](FrameContext& frame, bool loaded) {
        if (!loaded) {
            reportError("Scene", path, "entry scene did not load; the default scene stands in");
            openDefaultScene(frame, state, DefaultFor::StandIn, path);
            return;
        }
        m_arriving.reset();
        resetDocument(frame, state, path);
        restoreView(frame.scene, state);
        pushRecent(state.project.recentScenes, path);
        if (!offerRecovery(state, path)) offerSceneWithoutFile(state);
    };
    ctx.sceneChange.open(entryScene, world, unlessGivenUp(opened));
}

void SceneSession::openDefaultScene(
    FrameContext& ctx,
    EditorState& state,
    DefaultFor why,
    const std::string& failed
) {
    const std::filesystem::path file = EngineDefaults::scene();
    // The reason was already logged.
    if (file.empty()) {
        m_arriving.reset();
        return;
    }
    m_arriving = std::string{};
    const auto arrived = [this, &state, file, why, failed](FrameContext& frame, bool loaded) {
        m_arriving.reset();
        if (!loaded) {
            reportError("Scene", file.string(), "the default scene did not load; the world standing stays");
            return;
        }
        resetDocument(frame, state, {});
        restoreView(frame.scene, state);
        if (why == DefaultFor::NewScene) state.shell.toasts.push(ToastKind::Done, "New scene");
        if (failed.empty() || !offerRecovery(state, failed)) offerSceneWithoutFile(state);
    };
    ctx.sceneChange.open(file.string(), ctx.scene.epoch(), unlessGivenUp(arrived));
}

void SceneSession::finishOpen(FrameContext& ctx, EditorState& state, const Opening& opening, bool loaded) {
    m_arriving.reset();
    if (!loaded) {
        LOG_ERROR("SceneSession: failed to load %s - editor state preserved", opening.path.c_str());
        state.shell.toasts.push(ToastKind::Error, "Load failed: " + opening.path);
        offerRecovery(state, opening.path);
        return;
    }
    resetDocument(ctx, state, opening.path);
    selectByName(ctx.scene, state.document, opening.selected);
    restoreView(ctx.scene, state);
    pushRecent(state.project.recentScenes, opening.path);
    offerRecovery(state, opening.path);
}

void SceneSession::rememberView(EditorState& state) const {
    const std::string& path = state.document.path;
    if (path.empty()) return;
    state.project.sceneViews[Roots::toProjectRelative(path)] = m_cameraController.viewpoint();
}

void SceneSession::restoreView(const Scene& scene, const EditorState& state) {
    const std::string& path = state.document.path;
    const auto saved = state.project.sceneViews.find(Roots::toProjectRelative(path));
    if (!path.empty() && saved != state.project.sceneViews.end()) {
        m_cameraController.setViewpoint(saved->second);
    } else {
        m_cameraController.startFrom(scene);
    }
}

const std::string& SceneSession::opening(const Document& document) const {
    return m_arriving ? *m_arriving : document.path;
}

void SceneSession::requestSaveAs(EditorState& state) {
    state.shell.requests.post(Request::SaveSceneAs);
}

void SceneSession::saveAs(FrameContext& ctx, EditorState& state, const std::string& path) {
    // Set before the write, so that Ctrl+S tries the new path again when it fails.
    state.document.path     = path;
    state.document.fileHash = hashNow(path);
    if (!writeScene(ctx, state, path)) return;
    startGameIn(ctx.project, state, path);
    ProjectController::save(ctx.project, state);
}

void SceneSession::clearWorld(FrameContext& ctx, EditorState& state) {
    // The behaviors get onDestroy while their world and their code still exist.
    m_behaviors.endSession(ctx.scene);
    ctx.scene.clear();
    ResourceManager replaced;
    ctx.resources.swap(replaced);
    resetDocument(ctx, state, {});
}

void SceneSession::newScene(FrameContext& ctx, EditorState& state) {
    rememberView(state);
    openDefaultScene(ctx, state, DefaultFor::NewScene);
}

void SceneSession::resetDocument(FrameContext& ctx, EditorState& state, const std::string& path) {
    // The changes of the old world were saved, or given up at the prompt.
    dropCopy();
    state.document          = Document{};
    state.document.path     = path;
    state.document.fileHash = hashNow(path);
    onWorldReplaced(ctx.scene, path);
}

void SceneSession::onWorldReplaced(const Scene& scene, const std::string& path) {
    // The view may look through a camera of the old world.
    m_cameraController.lookThrough({});
    warnOfActiveCameras(scene, path);
}

void SceneSession::restore(
    FrameContext& ctx,
    EditorState& state,
    PlaySnapshot& snapshot,
    const EditorMarks& marks
) {
    // onDestroy runs while the behaviors can still use their world.
    m_behaviors.endWorld(ctx.scene);
    // A clipboard copied from this world has its epoch.
    const uint64_t played = snapshot.epochAtCapture();
    snapshot.restoreInto(ctx.scene, ctx.resources);

    Document& document = state.document;
    document.commands.unpark();
    onWorldReplaced(ctx.scene, document.path);
    document.selection    = marks.selection;
    document.hiddenInView = marks.hidden;
    document.lockedInView = marks.locked;
    document.selection.prune(ctx.scene);
    prune(ctx.scene, document.hiddenInView);
    prune(ctx.scene, document.lockedInView);
    carryClipboard(state, played, ctx.scene);
    // Play kept a copy of this same world.
    if (m_copy.holds) m_copy.holds = WorldStamp::of(ctx.scene, document.commands, ctx.resources);
}

} // namespace Vkm::Engine
