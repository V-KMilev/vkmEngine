#define VKM_LOG_CATEGORY "EDITOR"

#include "undo/command_stack.h"

#include <algorithm>
#include <initializer_list>

#include "vkm_log/logger.h"

namespace Vkm::Engine {

CommandStack::CommandStack()  = default;
CommandStack::~CommandStack() = default;

void CommandStack::push(std::unique_ptr<Command> cmd) {
    if (!cmd) return;
    if (m_group) {
        m_group->add(std::move(cmd));
        return;
    }
    ++m_revision;

    // Before the merge, so that a failed merge leaves nothing half done.
    m_live.redo.clear();

    std::vector<Step>& steps = m_live.undo;
    const uint64_t serial    = cmd->changesScene() ? ++m_serials : m_live.top();
    if (m_gesture == Gesture::Pushed && !steps.empty() && steps.back().command->tryMerge(*cmd)) {
        // A save made before the merge no longer matches this step.
        steps.back().serial = serial;
        LOG_DEBUG("Merged into '%s' (undo size %zu)", steps.back().command->label(), steps.size());
        return;
    }

    const char* label = cmd->label();
    steps.push_back({std::move(cmd), serial});
    dropPastLimit();
    m_gesture = Gesture::Pushed;
    LOG_DEBUG("Pushed '%s' (undo size %zu)", label, steps.size());
}

void CommandStack::followWidget(uint32_t widget) {
    if (widget == 0 || widget != m_widget) endGesture();
    m_widget = widget;
}

void CommandStack::beginGroup(std::unique_ptr<CompositeCommand> step) {
    endGesture();
    m_group = std::move(step);
}

void CommandStack::endGroup() {
    std::unique_ptr<CompositeCommand> step = std::move(m_group);
    if (!step->empty()) push(std::move(step));
    endGesture();
}

void CommandStack::dropGroup(Scene& scene, EditorState& state) {
    const std::unique_ptr<CompositeCommand> step = std::move(m_group);
    step->undo(scene, state);
}

void CommandStack::dropPastLimit() {
    std::vector<Step>& steps = m_live.undo;
    size_t held = m_parked ? m_parked->bytes() : 0;
    size_t kept = 0;
    for (auto step = steps.rbegin(); step != steps.rend(); ++step, ++kept) {
        held += step->command->bytes();
        if (kept > 0 && held > HISTORY_BYTES) break;
    }
    const size_t dropped = steps.size() - kept;
    if (dropped == 0) return;
    m_live.floor = steps[dropped - 1].serial;
    steps.erase(steps.begin(), steps.begin() + dropped);
    if (!m_limitLogged) LOG_WARNING("History past %zu MiB; older steps are dropped", HISTORY_BYTES >> 20);
    m_limitLogged = true;
}

void CommandStack::undo(Scene& scene, EditorState& state) {
    if (m_live.undo.empty()) return;
    ++m_revision;
    endGesture();
    Step step = std::move(m_live.undo.back());
    m_live.undo.pop_back();
    LOG_DEBUG(
        "Undo '%s' (undo %zu -> redo %zu)",
        step.command->label(),
        m_live.undo.size(),
        m_live.redo.size() + 1
    );
    step.command->undo(scene, state);
    if (!step.command->refused()) m_live.redo.push_back(std::move(step));
}

void CommandStack::redo(Scene& scene, EditorState& state) {
    if (m_live.redo.empty()) return;
    ++m_revision;
    endGesture();
    Step step = std::move(m_live.redo.back());
    m_live.redo.pop_back();
    LOG_DEBUG(
        "Redo '%s' (redo %zu -> undo %zu)",
        step.command->label(),
        m_live.redo.size(),
        m_live.undo.size() + 1
    );
    step.command->redo(scene, state);
    if (!step.command->refused()) m_live.undo.push_back(std::move(step));
}

void CommandStack::retract(Scene& scene, EditorState& state) {
    if (m_live.undo.empty()) return;
    ++m_revision;
    endGesture();
    const Step step = std::move(m_live.undo.back());
    m_live.undo.pop_back();
    LOG_DEBUG("Retract '%s' (undo size %zu)", step.command->label(), m_live.undo.size());
    step.command->undo(scene, state);
}

void CommandStack::clear() {
    if (!m_live.undo.empty() || !m_live.redo.empty()) {
        LOG_DEBUG("Cleared (dropped %zu undo + %zu redo)", m_live.undo.size(), m_live.redo.size());
    }
    // Nothing was saved, so a scene with unsaved changes still counts as unsaved.
    const bool dirty = isDirty();
    m_parked.reset();
    m_live         = History{};
    m_live.changed = dirty;
    endGesture();
    ++m_revision;
}

void CommandStack::markSaved() {
    m_live.saved   = m_live.top();
    m_live.changed = false;
    endGesture();
}

void CommandStack::markChanged() {
    m_live.changed = true;
}

void CommandStack::park() {
    if (m_parked) return;
    m_parked = std::move(m_live);
    m_live   = History{};
    endGesture();
    ++m_revision;
}

void CommandStack::unpark() {
    if (m_parked) {
        m_live = std::move(*m_parked);
        m_parked.reset();
    }
    endGesture();
    ++m_revision;
}

void CommandStack::forget(const std::vector<EntityId>& rebuilt) {
    const auto outlived = [&](const Step& step) {
        for (const EntityId part : rebuilt) {
            if (step.command->restoresBuild(part)) return true;
        }
        return false;
    };

    ++m_revision;
    std::vector<Step>& toUndo = m_live.undo;
    std::vector<Step>& toRedo = m_live.redo;
    const size_t before = toUndo.size() + toRedo.size();
    const bool dirty = m_live.dirty();
    toUndo.erase(std::remove_if(toUndo.begin(), toUndo.end(), outlived), toUndo.end());
    toRedo.erase(std::remove_if(toRedo.begin(), toRedo.end(), outlived), toRedo.end());

    const size_t dropped = before - (toUndo.size() + toRedo.size());
    if (dropped > 0) {
        // What the dropped steps did stands, so the scene is as saved or unsaved as it was.
        m_live.saved   = m_live.top();
        m_live.changed = dirty;
        LOG_DEBUG(
            "Forgot %zu step(s) of the last build of %zu entit%s (undo %zu, redo %zu)",
            dropped,
            rebuilt.size(),
            rebuilt.size() == 1 ? "y" : "ies",
            toUndo.size(),
            toRedo.size()
        );
    }
    endGesture();
}

bool CommandStack::changesAsset(AssetType type, StorageIndex key) const {
    const auto changes = [&](const Step& step) { return step.command->changesAsset(type, key); };
    return std::any_of(m_live.undo.begin(), m_live.undo.end(), changes)
        || std::any_of(m_live.redo.begin(), m_live.redo.end(), changes);
}

void CommandStack::forEachScript(const std::function<void(ScriptComponent&)>& fn) {
    for (History* history : {&m_live, m_parked ? &*m_parked : nullptr}) {
        if (!history) continue;
        for (Step& step : history->undo) step.command->forEachScript(fn);
        for (Step& step : history->redo) step.command->forEachScript(fn);
    }
}

size_t CommandStack::History::bytes() const {
    size_t held = 0;
    for (const Step& step : undo) held += step.command->bytes();
    for (const Step& step : redo) held += step.command->bytes();
    return held;
}

const char* CommandStack::undoLabel(size_t back) const {
    const std::vector<Step>& steps = m_live.undo;
    return back < steps.size() ? steps[steps.size() - 1 - back].command->label() : nullptr;
}

const char* CommandStack::redoLabel(size_t ahead) const {
    const std::vector<Step>& steps = m_live.redo;
    return ahead < steps.size() ? steps[steps.size() - 1 - ahead].command->label() : nullptr;
}

} // namespace Vkm::Engine
