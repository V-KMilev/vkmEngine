#define VKM_LOG_CATEGORY "EDITOR"

#include "session/scene_session.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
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
#include "session/asset/asset_writes.h"
#include "editor_settings.h"
#include "editor_state.h"
#include "engine_defaults.h"
#include "entity_clipboard.h"
#include "io/scene/scene_serializer.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/whole_file_write.h"
#include "resource/resource_manager.h"
#include "net/net_session.h"
#include "view/camera_controller_system.h"
#include "system/script/behavior_system.h"
#include "system/script/module/script_module.h"
#include "undo/settings_edit_command.h"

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
        Roots::toProjectRelative(path).c_str()
    );
}

// Whether a crash left the copy. Where no claim can be made, nobody can tell, and a copy that is offered twice loses nothing.
bool isLeft(const std::filesystem::path& copy) {
    std::error_code ec;
    return std::filesystem::exists(copy, ec) && !SceneRecovery::claim(copy).heldElsewhere();
}

std::filesystem::path freeCopyPath(const std::filesystem::path& dir, const std::string& scenePath) {
    return SceneRecovery::freePath(SceneRecovery::pathFor(dir, Roots::projectRoot(), scenePath));
}

// What a copy made now is made from, before its assets are written.
SceneRecovery::Source sourceNow(const FrameContext& ctx, const EditorState& state) {
    const Document& document = state.document;
    return {Roots::toProjectRelative(document.path), document.fileHash, {}, state.project.saved, ctx.project};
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

SceneSession::SceneSession(CameraControllerSystem& cameraController, BehaviorSystem& behaviors)
    : m_cameraController(cameraController)
    , m_behaviors(behaviors)
{}

SceneSession::~SceneSession() = default;

bool SceneSession::writeScene(FrameContext& ctx, EditorState& state, const std::string& path) {
    // The copy is written first, so that a save that is cut short loses nothing.
    if (!m_copy.file.empty()) writeRecoveryCopy(ctx, state);
    if (!mayWriteOver(path, state.document.fileHash, "save", state)) return false;
    const AssetWrites writes = writeAssets(ctx.resources);

    const std::string shown = std::filesystem::path(path).filename().string();
    if (!SceneSerializer::save(ctx.scene, ctx.resources, path)) {
        LOG_ERROR("SceneSession: failed to write %s - scene remains dirty", Roots::toProjectRelative(path).c_str());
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
    state.shell.toasts.push(ToastKind::Done, "Saved " + shown);
    return true;
}

void SceneSession::dropCopy() {
    // The claim ends with this line, before its file is deleted.
    const std::filesystem::path copy = std::exchange(m_copy, {}).file;
    SceneRecovery::discard(copy);
}

void SceneSession::leaveCopy(const FrameContext& ctx, const EditorState& state, bool playing) {
    if (!unsaved(state, ctx.project)) dropCopy();
    else if (playing)                 writeSettingsCopy(ctx, state);
    else                              writeRecoveryCopy(ctx, state);
}

void SceneSession::giveUpChanges(const FrameContext& ctx, EditorState& state) {
    dropCopy();
    state.document.commands.markSaved();
    state.project.saved = ctx.project;
}

void SceneSession::discardRecovery() const {
    if (isLeft(m_offered)) SceneRecovery::discard(m_offered);
}

std::filesystem::path SceneSession::unsavedCopy(const EditorState& state, const std::string& scenePath) const {
    const std::filesystem::path dir = EditorSettings::recoveryFolder();
    if (dir.empty()) return {};
    for (const std::filesystem::path& copy : SceneRecovery::copiesOf(SceneRecovery::pathFor(dir, Roots::projectRoot(), scenePath))) {
        if (!isLeft(copy)) continue;
        if (SceneRecovery::isUnsaved(copy, scenePath, state.project.saved)) return copy;
        SceneRecovery::discard(copy);
    }
    return {};
}

bool SceneSession::offerRecovery(EditorState& state, const std::string& scenePath) {
    std::filesystem::path copy = unsavedCopy(state, scenePath);
    if (copy.empty()) return false;
    m_offered                   = std::move(copy);
    state.project.recoveryOffer = scenePath;
    return true;
}

void SceneSession::offerSceneWithoutFile(EditorState& state) {
    if (offerRecovery(state, {})) return;
    for (const std::string& scene : SceneRecovery::scenesWithCopy(EditorSettings::recoveryFolder())) {
        std::error_code ec;
        if (!std::filesystem::exists(scene, ec) && !ec && offerRecovery(state, scene)) return;
    }
}

void SceneSession::warnOfOtherCopies(EditorState& state) const {
    for (const std::string& scene : SceneRecovery::scenesWithCopy(EditorSettings::recoveryFolder())) {
        std::error_code ec;
        const bool opens = std::filesystem::exists(scene, ec);
        if (!opens || scene == state.project.recoveryOffer || unsavedCopy(state, scene).empty()) continue;
        const std::string said = "The editor closed without saving " + Roots::toProjectRelative(scene)
            + ": open the scene to recover its changes";
        LOG_WARNING("%s", said.c_str());
        state.shell.toasts.push(ToastKind::Warning, said);
    }
}

void SceneSession::updateRecoveryCopy(const FrameContext& ctx, const EditorState& state, bool playing) {
    if (playing) {
        if (!state.document.commands.inGesture()) writeSettingsCopy(ctx, state);
        return;
    }
    m_recoveryTimer = unsaved(state, ctx.project) ? m_recoveryTimer + ctx.clock.deltaTime() : 0.0f;
    if (m_recoveryTimer < SceneRecovery::INTERVAL) return;
    m_recoveryTimer = 0.0f;
    writeRecoveryCopy(ctx, state);
}

void SceneSession::writeRecoveryCopy(const FrameContext& ctx, const EditorState& state) {
    const Document& document = state.document;
    const CommandStack& history = document.commands;
    const WorldStamp now = WorldStamp::of(ctx.scene, history, ctx.resources);
    SceneRecovery::Source source = sourceNow(ctx, state);
    const bool sameScene = !m_copy.file.empty() && m_copy.source.scene == source.scene;
    const bool holdsAll  = sameScene && m_copy.holds == now && m_copy.source.edited == ctx.project;
    const std::filesystem::path dir = EditorSettings::recoveryFolder();
    if (dir.empty() || !unsaved(state, ctx.project) || holdsAll) return;
    m_copy.holds.reset();

    const std::filesystem::path copy = sameScene ? m_copy.file : freeCopyPath(dir, document.path);
    const AssetWrites kept = writeAssetCopies(ctx.resources, SceneRecovery::terrainsOf(copy), source.assets);
    SceneRecovery::writeSource(copy, source);
    if (!kept.terrains) LOG_WARNING("Could not keep the unsaved terrains beside %s", copy.string().c_str());
    if (!kept.materials) LOG_WARNING("Could not keep the unsaved materials beside %s", copy.string().c_str());
    // Before the copy itself is there, for another editor to find.
    std::optional<Platform::FileLock> claim;
    if (!sameScene) claim = SceneRecovery::claim(copy);
    if (!SceneSerializer::save(ctx.scene, ctx.resources, copy.string())) {
        LOG_WARNING("Could not keep a copy of the unsaved changes at %s", copy.string().c_str());
        return;
    }
    const bool whole = kept.terrains && kept.materials && settled(history, false);
    // A Save As that failed gave the scene another name, and so another copy. The old one is not needed any more.
    if (!sameScene) {
        dropCopy();
        m_copy.file  = copy;
        m_copy.claim = std::move(claim);
    }
    if (whole) m_copy.holds = now;
    m_copy.source = std::move(source);
}

void SceneSession::writeSettingsCopy(const FrameContext& ctx, const EditorState& state) {
    const bool first = m_copy.file.empty();
    const bool held  = first ? !state.project.unsaved(ctx.project) : m_copy.source.edited == ctx.project;
    const std::filesystem::path dir = EditorSettings::recoveryFolder();
    if (dir.empty() || held) return;

    SceneRecovery::Source source = sourceNow(ctx, state);
    if (first) m_copy.file   = freeCopyPath(dir, state.document.path);
    else       source.assets = m_copy.source.assets;
    m_copy.source = std::move(source);
    // First, because it makes the folder too.
    SceneRecovery::writeSource(m_copy.file, m_copy.source);
    if (!first) return;
    m_copy.claim = SceneRecovery::claim(m_copy.file);
    const std::filesystem::path scene = state.document.path;
    const std::error_code refused = WholeFileWrite::copy(scene.empty() ? EngineDefaults::scene() : scene, m_copy.file);
    if (refused) LOG_WARNING("Could not keep a copy of the unsaved changes at %s: %s", m_copy.file.string().c_str(), refused.message().c_str());
}

void SceneSession::recover(FrameContext& ctx, EditorState& state, const std::string& path) {
    // The document keeps the scene's own path.
    if (!isLeft(m_offered)) {
        state.shell.toasts.push(ToastKind::Warning, "The kept copy is gone, or another editor has it open");
        return;
    }
    const std::filesystem::path copy = m_offered;
    // From here on, so that another editor does not take the copy while it loads.
    const auto claim = std::make_shared<Platform::FileLock>(SceneRecovery::claim(copy));
    const SceneRecovery::Source source = SceneRecovery::readSource(copy);
    const std::vector<std::string> changed = SceneRecovery::changedSince(source);
    const uint64_t world = ctx.scene.epoch();
    m_arriving = path;
    placeNewAssets(SceneRecovery::terrainsOf(copy));
    const auto opened = [this, &state, path, copy, claim, source, changed](FrameContext& frame, bool loaded) {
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
        // What project.json got since stays, and Undo gives the settings back as they were.
        const Project edited = withEdit(frame.project, source.saved, source.edited);
        editSettings(frame, state, frame.project, edited, "Recover Settings");
        if (lost > 0) {
            // The copy still holds what could not be brought back, so this session does not take it over.
            const std::string message = "Recovered the unsaved changes, but " + std::to_string(lost)
                + " asset(s) could not be brought back. The copy stays until you discard it, their files in "
                + SceneRecovery::terrainsOf(copy).string();
            state.shell.toasts.push(ToastKind::Error, message, ConsoleView::Log);
            return;
        }
        m_copy = {copy, std::move(*claim), WorldStamp::of(frame.scene, state.document.commands, frame.resources), source};
        // The copy lacks the settings that this session had unsaved, so the next frame writes them into it.
        m_copy.source.edited = withEdit(state.project.saved, source.saved, source.edited);
        for (const std::string& file : changed) LOG_WARNING("%s changed since the editor that kept the copy last read or saved it", file.c_str());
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
    if (state.document.path.empty()) requestSaveAs(state);
    else                             writeScene(ctx, state, state.document.path);
    if (!unsaved(state, ctx.project)) dropCopy();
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
            reportError("Scene", Roots::toProjectRelative(path), "entry scene did not load; the default scene stands in");
            openDefaultScene(frame, state, DefaultFor::StandIn, path);
            return;
        }
        m_arriving.reset();
        resetDocument(frame, state, path);
        restoreView(frame.scene, state);
        pushRecent(state.project.recentScenes, path);
        if (!offerRecovery(state, path)) offerSceneWithoutFile(state);
        warnOfOtherCopies(state);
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
        if (why == DefaultFor::StandIn) warnOfOtherCopies(state);
    };
    ctx.sceneChange.open(file.string(), ctx.scene.epoch(), unlessGivenUp(arrived));
}

void SceneSession::finishOpen(FrameContext& ctx, EditorState& state, const Opening& opening, bool loaded) {
    m_arriving.reset();
    if (!loaded) {
        const std::string shown = Roots::toProjectRelative(opening.path);
        LOG_ERROR("SceneSession: failed to load %s - editor state preserved", shown.c_str());
        state.shell.toasts.push(ToastKind::Error, "Load failed: " + shown);
        offerRecovery(state, opening.path);
        return;
    }
    resetDocument(ctx, state, opening.path);
    selectByName(ctx.scene, state.document, opening.selected);
    restoreView(ctx.scene, state);
    pushRecent(state.project.recentScenes, opening.path);
    offerRecovery(state, opening.path);
}

void SceneSession::saveEditorSettings(EditorState& state) const {
    if (!state.project.open) {
        EditorSettings::saveUser(state.person);
        return;
    }
    rememberView(state);
    EditorSettings::save(state);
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
    if (!unsaved(state, ctx.project)) dropCopy();
}

void SceneSession::clearWorld(FrameContext& ctx, EditorState& state) {
    // The behaviors get onDestroy while their world and their code still exist.
    m_behaviors.endSession(ctx.scene);
    ctx.scene.clear();
    ctx.resources.clear();
    resetDocument(ctx, state, {});
}

void SceneSession::newScene(FrameContext& ctx, EditorState& state) {
    rememberView(state);
    openDefaultScene(ctx, state, DefaultFor::NewScene);
}

void SceneSession::resetDocument(FrameContext& ctx, EditorState& state, const std::string& path) {
    // The changes of the old world were saved, or given up at the prompt.
    dropCopy();
    // The project's unsaved settings live on, and the copy that had them is gone: the next one is due.
    if (state.project.unsaved(ctx.project)) m_recoveryTimer = SceneRecovery::INTERVAL;
    state.document          = Document{};
    state.document.path     = path;
    state.document.fileHash = hashNow(path);
    // The view may look through a camera of the old world.
    m_cameraController.lookThrough({});
    warnOfActiveCameras(ctx.scene, path);
}

EditorMarks SceneSession::marks(const Document& document) const {
    return {document.selection, document.hiddenInView, document.lockedInView, m_cameraController.lookingThrough()};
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
    warnOfActiveCameras(ctx.scene, document.path);
    document.selection    = marks.selection;
    document.hiddenInView = marks.hidden;
    document.lockedInView = marks.locked;
    m_cameraController.lookThrough(marks.through);
    document.selection.prune(ctx.scene);
    prune(ctx.scene, document.hiddenInView);
    prune(ctx.scene, document.lockedInView);
    carryClipboard(state, played, ctx.scene);
    // Play kept a copy of this same world.
    if (m_copy.holds) m_copy.holds = WorldStamp::of(ctx.scene, document.commands, ctx.resources);
}

} // namespace Vkm::Engine
