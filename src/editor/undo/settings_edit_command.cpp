#include "undo/settings_edit_command.h"

#include <memory>
#include <tuple>
#include <utility>

#include "base/reflect/reflect.h"
#include "core/frame_context.h"
#include "core/graphics.h"
#include "core/project_boot.h"
#include "editor_core_context.h"
#include "editor_state.h"
#include "io/project/project.h"
#include "system/ui/ui_fonts.h"

namespace Vkm::Engine {

namespace {

template <typename T>
void carryEdit(T& into, const T& from, const T& to) {
    const auto carry = [&](const auto& field) {
        if (!Reflect::same(from.*(field.ptr), to.*(field.ptr))) into.*(field.ptr) = to.*(field.ptr);
    };
    std::apply([&](const auto&... field) { (carry(field), ...); }, Reflect::Traits<T>::fields());
}

void edit(FrameContext& frame, const Project& from, const Project& to) {
    Project& project = frame.project;
    carryEdit(project, from, to);
    // The actions have no row in the reflect block.
    if (from.actions != to.actions) project.actions = to.actions;
    openProject(frame, project);
    if (from.fonts != to.fonts) loadFonts(frame.resources, project.fonts);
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
void editSettings(EditorCoreContext& ec, const T& before, const T& after, const char* label) {
    if (before == after) return;
    auto step = std::make_unique<SettingsEditCommand<T>>(ec.frame, before, after, label);
    step->redo(ec.frame.scene, ec.state);
    ec.state.document.commands.push(std::move(step));
}

template void editSettings(EditorCoreContext& ec, const Project& before, const Project& after, const char* label);
template void editSettings(EditorCoreContext& ec, const RenderSettings& before, const RenderSettings& after, const char* label);

} // namespace Vkm::Engine
