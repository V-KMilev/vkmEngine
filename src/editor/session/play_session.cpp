#define VKM_LOG_CATEGORY "EDITOR"

#include "session/play_session.h"

#include "vkm_log/logger.h"

#include "core/clock.h"
#include "core/cursor_asks.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame_context.h"
#include "core/input_map.h"
#include "core/player_settings.h"
#include "editor_state.h"
#include "net/net_session.h"
#include "system/audio/audio_system.h"

namespace Vkm::Engine {

PlaySession::PlaySession(SceneSession& world, AudioSystem& audio)
    : m_world(world)
    , m_audio(audio)
{}

void PlaySession::start(FrameContext& ctx, EditorState& state) {
    // Render Settings previews a tier as the player's choice.
    ctx.player.reset();
    // A crash of the game takes the editor with it.
    m_world.saveEditorSettings(state);
    m_world.leaveCopy(ctx, state, false);
    capture(ctx, state);
    ctx.input.reset();
    // A server's snapshots would reach the scene being edited.
    ctx.net.stayOffline("the editor plays offline, and `vkm run --players N` plays with others");
}

void PlaySession::capture(FrameContext& ctx, EditorState& state) {
    m_snapshot.capture(ctx.scene, ctx.resources);
    ctx.sceneChange.retainAssets(&m_snapshot.assets());
    m_marks = EditorMarks::of(state.document);
    // The steps made during the session act on the world that Stop discards.
    state.document.commands.park();
}

void PlaySession::play(FrameContext& ctx, EditorState& state) {
    if (!isPlaying()) start(ctx, state);
    ctx.clock.setPaused(false);
    m_audio.device().resumeAllVoices();
}

void PlaySession::togglePause(FrameContext& ctx) {
    if (!isPlaying()) return;
    const bool running = !ctx.clock.isPaused();
    ctx.clock.setPaused(running);
    if (running) m_audio.device().pauseAllVoices();
    else         m_audio.device().resumeAllVoices();
}

void PlaySession::step(FrameContext& ctx, EditorState& state) {
    if (!isPlaying()) start(ctx, state);
    ctx.clock.setPaused(true);
    ctx.clock.requestStep(1);
    m_stepPending = true;
}

void PlaySession::pauseForChange(FrameContext& ctx) {
    if (!isPlaying() || ctx.clock.isPaused()) return;
    ctx.clock.setPaused(true);
    m_pausedForChange = true;
}

void PlaySession::resumeAfterChange(FrameContext& ctx) {
    if (m_pausedForChange && isPlaying()) ctx.clock.setPaused(false);
    m_pausedForChange = false;
}

void PlaySession::stop(FrameContext& ctx, EditorState& state) {
    if (!isPlaying()) return;
    finish(ctx, state);
    // A restart keeps these, as it does in the shipped game.
    ctx.carried.clear();
    ctx.graphics.reset();
    ctx.player.reset();
    ctx.input.reset();
}

void PlaySession::restart(FrameContext& ctx, EditorState& state) {
    if (!isPlaying()) return;
    finish(ctx, state);
    capture(ctx, state);
    play(ctx, state);
}

void PlaySession::finish(FrameContext& ctx, EditorState& state) {
    // Read before the world is put back. The session has a history of its own.
    const bool edited = state.document.commands.editedSincePark();
    // Marks made in a scene that the game loaded would point at the wrong entities.
    const bool sameWorld = ctx.scene.epoch() == m_snapshot.epochAtCapture();
    m_world.restore(ctx, state, m_snapshot, sameWorld ? EditorMarks::of(state.document) : m_marks);
    m_snapshot.release();
    ctx.sceneChange.retainAssets(nullptr);
    m_marks           = {};
    m_ejected         = false;
    m_stepPending     = false;
    m_pausedForChange = false;
    ctx.clock.setPaused(true);
    // A pause or a time scale that the game had set ends with it.
    ctx.clock.setGamePaused(false);
    ctx.clock.setTimeScale(1.0f);
    ctx.cursor.game = Platform::CursorMode::Normal;
    if (edited) {
        LOG_WARNING("The edits made during the session were discarded");
        state.shell.toasts.push(ToastKind::Warning, "The edits made during play were discarded");
    }
}

void PlaySession::setEjected(bool ejected) {
    if (!isPlaying()) return;
    m_ejected = ejected;
}

void PlaySession::update(FrameContext& ctx) {
    // See docs/audio/using.md, "Pause".
    if (m_stepPending) m_audio.device().pauseAllVoices();
    m_stepPending = false;
}

bool PlaySession::gameHasCursor(const Clock& clock) const {
    return isPlaying() && !m_ejected && !clock.isPaused();
}

} // namespace Vkm::Engine
