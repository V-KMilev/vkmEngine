#include "undo/settings_edit_command.h"

#include <memory>
#include <tuple>
#include <type_traits>
#include <utility>

#include "base/reflect/reflect.h"
#include "core/frame_context.h"
#include "core/graphics.h"
#include "core/project_boot.h"
#include "editor_state.h"
#include "io/project/project.h"
#include "system/ui/ui_fonts.h"

namespace Vkm::Engine {

namespace {

template <typename T>
void carryEdit(T& into, const T& from, const T& to) {
    const auto carry = [&](const auto& field) {
        const auto& was = from.*(field.ptr);
        const auto& now = to.*(field.ptr);
        // A block, such as the look, is carried field by field too.
        if constexpr (Reflect::IS_REFLECTED<std::decay_t<decltype(now)>>) {
            carryEdit(into.*(field.ptr), was, now);
        } else if (!Reflect::same(was, now)) {
            into.*(field.ptr) = now;
        }
    };
    std::apply([&](const auto&... field) { (carry(field), ...); }, Reflect::Traits<T>::fields());
}

void edit(FrameContext& frame, const Project& from, const Project& to) {
    frame.project = withEdit(frame.project, from, to);
    openProject(frame, frame.project);
    if (from.fonts != to.fonts) loadFonts(frame.resources, frame.project.fonts);
}

void edit(FrameContext& frame, const RenderSettings& from, const RenderSettings& to) {
    RenderSettings look = frame.graphics.settings();
    carryEdit(look, from, to);
    frame.graphics.set(look);
}

} // namespace

template <typename T>
void SettingsEditCommand<T>::redo(Scene&, EditorState&) {
    edit(*m_frame, m_before, m_after);
}

template <typename T>
void SettingsEditCommand<T>::undo(Scene&, EditorState&) {
    edit(*m_frame, m_after, m_before);
}

template <typename T>
bool SettingsEditCommand<T>::tryMerge(Command& incoming) {
    auto* p = dynamic_cast<SettingsEditCommand<T>*>(&incoming);
    if (!p) return false;
    m_after = p->m_after;
    return true;
}

template <typename T>
void editSettings(
    FrameContext& frame,
    EditorState& state,
    const T& before,
    const T& after,
    const char* label
) {
    if (before == after) return;
    auto step = std::make_unique<SettingsEditCommand<T>>(frame, before, after, label);
    step->redo(frame.scene, state);
    state.document.commands.push(std::move(step));
}

template void editSettings(FrameContext&, EditorState&, const Project&, const Project&, const char*);
template void editSettings(FrameContext&, EditorState&, const RenderSettings&, const RenderSettings&, const char*);

Project withEdit(Project settings, const Project& before, const Project& after) {
    carryEdit(settings, before, after);
    // The actions have no row in the reflect block.
    if (before.actions != after.actions) settings.actions = after.actions;
    return settings;
}

} // namespace Vkm::Engine
