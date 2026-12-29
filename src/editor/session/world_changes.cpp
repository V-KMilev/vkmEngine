#include "session/world_changes.h"

#include <algorithm>
#include <utility>

#include "core/frame/arrival/scene_change.h"
#include "core/frame_context.h"
#include "editor_core_context.h"
#include "editor_state.h"
#include "session/play_session.h"
#include "session/project/project_controller.h"
#include "session/scene_session.h"
#include "system/audio/audio_system.h"

namespace Vkm::Engine {

namespace {

using OpenKind = ProjectController::OpenKind;

bool throwsWork(WorldChange change) {
    switch (change) {
        case WorldChange::New:
        case WorldChange::Open:
        case WorldChange::OpenProject:
        case WorldChange::Quit:        return true;
        case WorldChange::None:
        case WorldChange::Recover:
        case WorldChange::Stop:
        case WorldChange::Restart:
        case WorldChange::ReloadCode:  break;
    }
    return false;
}

// A reload runs every onStart again, where a game may build its world, so play starts again.
void reloadCode(EditorCoreContext& ec, ScriptModule& module, bool played) {
    // AudioSystem would notice the world from Stop only at its next update.
    ec.audioSystem.stopEverything();
    ec.state.project.codeIn = ec.session.reloadCode(ec.frame, ec.state.document.commands, module);
    if (!ec.state.project.codeIn) {
        const char* failed = "Script reload failed; fix the build and reload again";
        ec.state.shell.toasts.push(ToastKind::Error, failed, ConsoleView::Errors);
        return;
    }
    if (played) ec.play.play(ec.frame, ec.state);
    ec.state.shell.toasts.push(ToastKind::Done, played ? "Reloaded code - play restarted" : "Reloaded code");
}

} // namespace

void WorldChanges::request(WorldChange change, std::string target) {
    if (change == WorldChange::None) return;
    for (const Asked& asked : m_waiting) {
        if (asked.change == change && asked.target == target) return;
    }
    if (change != WorldChange::Quit) {
        m_waiting.push_back({change, std::move(target)});
        return;
    }
    if (throwsWork(pending())) next();
    m_waiting.push_front({change, {}});
    m_stage = Stage::Ask;
}

void WorldChanges::resolve(EditorCoreContext& ec, ScriptModule& module) {
    EditorState&   state  = ec.state;
    const Project& edited = ec.frame.project;
    if (!ec.frame.sceneChange.replacing()) m_leavingWorld = false;
    if (pending() == WorldChange::None || waitsOnPrompt(state, edited)) return;
    // A change may take away the project or the module that a loading world needs, so it waits for that world. Quit takes nothing away, and waits only when it saves the scene first.
    const bool leavesAll = pending() == WorldChange::Quit && m_stage != Stage::Save;
    if (ec.frame.sceneChange.replacing() && !leavesAll) return;
    if (m_stage == Stage::Save) {
        // The authored world is saved, not the session's.
        ec.play.stop(ec.frame, state);
        // An unchanged scene is not asked for a file.
        if (state.document.commands.isDirty()) ec.session.save(ec.frame, state);
        else                                   ProjectController::save(edited, state);
        m_stage = Stage::Saving;
    }
    if (m_stage == Stage::Saving) {
        // A scene without a file waits for its Save As. If anything else is unsaved, writing it failed, and a toast has said why.
        if (state.document.commands.isDirty() && state.document.path.empty()) return;
        if (loses(state, edited)) {
            next();
            return;
        }
    }

    const Asked asked = std::move(m_waiting.front());
    next();
    perform(ec, module, asked);
}

void WorldChanges::perform(EditorCoreContext& ec, ScriptModule& module, const Asked& asked) {
    FrameContext& ctx = ec.frame;
    EditorState& state = ec.state;
    PlaySession& play = ec.play;
    const WorldChange change = asked.change;
    const bool played = play.isPlaying();
    // Quit does not need the authored world. Opening a project stops the session itself, once it is known that the project can be opened. A restart plays on.
    const bool stops = change != WorldChange::Quit && change != WorldChange::OpenProject
        && change != WorldChange::Restart;
    if (stops) play.stop(ctx, state);
    switch (change) {
        case WorldChange::New:
            ec.session.newScene(ctx, state);
            m_leavingWorld = ctx.sceneChange.replacing();
            break;
        case WorldChange::Open:
            ec.session.loadPath(ctx, state, asked.target);
            m_leavingWorld = ctx.sceneChange.replacing();
            break;
        case WorldChange::Recover:     ec.session.recover(ctx, state, asked.target); break;
        case WorldChange::Quit:
            // What is still unsaved was given up at the prompt.
            ec.session.giveUpChanges(ctx, state);
            ctx.ending = true;
            break;
        case WorldChange::ReloadCode:  reloadCode(ec, module, played); break;
        case WorldChange::OpenProject:
            if (ProjectController::open(ec, module, asked.target, OpenKind::Requested)) {
                // The other changes were asked of the closed project. Only an open of another project still counts.
                const auto stale = [](const Asked& rest) { return rest.change != WorldChange::OpenProject; };
                m_waiting.erase(std::remove_if(m_waiting.begin(), m_waiting.end(), stale), m_waiting.end());
            }
            break;
        case WorldChange::Restart:     play.restart(ctx, state); break;
        case WorldChange::Stop:
        case WorldChange::None:        break;
    }
    // The session may still run, as when a project could not be opened.
    play.resumeAfterChange(ctx);
}

void WorldChanges::pauseGameForChange(FrameContext& ctx, const EditorState& state, PlaySession& play) const {
    if (pending() == WorldChange::None || waitsOnPrompt(state, ctx.project)) play.resumeAfterChange(ctx);
    else                                                                    play.pauseForChange(ctx);
}

void WorldChanges::answerGame(FrameContext& ctx, EditorState& state, PlaySession& play) {
    // The game asks after the editor's own pauseGameForChange() of the frame.
    const auto ask = [&ctx, &state, &play](WorldChange change) {
        state.shell.changes.request(change);
        state.shell.changes.pauseGameForChange(ctx, state, play);
    };
    ctx.sceneChange.setRestartHandler([ask] { ask(WorldChange::Restart); });
    ctx.sceneChange.setQuitHandler([ask] { ask(WorldChange::Stop); });
}

bool WorldChanges::waitsOnPrompt(const EditorState& state, const Project& edited) const {
    return m_stage == Stage::Ask && loses(state, edited);
}

bool WorldChanges::losesScene(const EditorState& state) const {
    return throwsWork(pending()) && state.document.commands.isDirty() && !m_leavingWorld;
}

bool WorldChanges::losesProject(const EditorState& state, const Project& edited) const {
    const bool leaves = pending() == WorldChange::Quit || pending() == WorldChange::OpenProject;
    return leaves && state.project.unsaved(edited);
}

bool WorldChanges::loses(const EditorState& state, const Project& edited) const {
    return losesScene(state) || losesProject(state, edited);
}

} // namespace Vkm::Engine
