#include "ui/editor_dialogs.h"

#include <algorithm>
#include <cfloat>

#include <imgui_internal.h>

#include "io/project/roots.h"
#include "ui/style/editor_style.h"
#include "ui/style/editor_tips.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/lists.h"
#include "ui/widgets/text_lines.h"

namespace Vkm::Engine {

namespace {

// When a key closes a dialog, the one under it gets the focus at once and would act on the same press.
void claimKey(ImGuiKey key) {
    ImGui::SetKeyOwner(key, ImGui::GetCurrentWindow()->ID, ImGuiInputFlags_LockThisFrame);
}

// A dialog open at this level would close if another one opened.
bool anotherDialogOpen() {
    const ImGuiContext& g = *GImGui;
    const int level = g.BeginPopupStack.Size;
    if (g.OpenPopupStack.Size <= level) return false;
    const ImGuiWindow* window = g.OpenPopupStack[level].Window;
    return window && (window->Flags & ImGuiWindowFlags_Modal);
}

} // namespace

bool beginDialog(const char* title, bool& wantOpen, DialogKind kind) {
    // ImGui would keep the popup open. This closes it, with every popup opened over it.
    if (!wantOpen) {
        if (ImGui::IsPopupOpen(ImGui::GetID(title), ImGuiPopupFlags_None)) {
            ImGui::ClosePopupToLevel(GImGui->BeginPopupStack.Size, true);
        }
        return false;
    }
    if (!ImGui::IsPopupOpen(title)) {
        if (anotherDialogOpen()) return false;
        ImGui::OpenPopup(title);
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoSavedSettings;
    if (kind == DialogKind::Picker) {
        const float width = EditorStyle::px(EditorStyle::PICKER_WIDTH);
        ImGui::SetNextWindowSize(
            ImVec2(width, EditorStyle::px(EditorStyle::PICKER_HEIGHT)),
            ImGuiCond_FirstUseEver
        );
        ImGui::SetNextWindowSizeConstraints(
            ImVec2(width, EditorStyle::px(EditorStyle::PICKER_MIN_HEIGHT)),
            ImVec2(width, FLT_MAX)
        );
    } else {
        const float width = EditorStyle::px(EditorStyle::DIALOG_WIDTH);
        ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f), ImVec2(width, FLT_MAX));
        flags |= ImGuiWindowFlags_AlwaysAutoResize;
    }

    EditorStyle::pushSurface(EditorStyle::Surface::Panel);
    EditorStyle::pushTitleBar();
    const bool open = ImGui::BeginPopupModal(title, nullptr, flags);
    EditorStyle::popTitleBar();
    EditorStyle::popSurface();
    if (!open) {
        wantOpen = false;
        return false;
    }
    ImGui::PushTextWrapPos(0.0f);
    return true;
}

bool beginTitledWindow(const char* name, bool* open, ImGuiWindowFlags flags) {
    EditorStyle::pushSurface(EditorStyle::Surface::Panel);
    EditorStyle::pushTitleBar();
    const bool showing = ImGui::Begin(name, open, flags);
    EditorStyle::popTitleBar();
    EditorStyle::popSurface();
    return showing;
}

bool beginSettingsWindow(
    const char* title,
    bool& show,
    const SettingsPage* pages,
    size_t count,
    size_t& page
) {
    // A large UI Scale could outgrow the editor's window.
    const ImGuiViewport* main = ImGui::GetMainViewport();
    const ImVec2 size(
        std::min(EditorStyle::px(EditorStyle::SETTINGS_WIDTH), main->WorkSize.x),
        std::min(EditorStyle::px(EditorStyle::SETTINGS_HEIGHT), main->WorkSize.y)
    );
    ImGui::SetNextWindowPos(main->GetCenter(), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(size);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking
        | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    if (!beginTitledWindow(title, &show, flags)) {
        ImGui::End();
        return false;
    }

    beginRail("##pages");
    for (size_t i = 0; i < count; ++i) {
        if (railRow(pages[i].icon, pages[i].name, i == page)) page = i;
        // Else the focus could start on the footer's button, and an Enter would press it.
        if (i == page) ImGui::SetItemDefaultFocus();
    }
    endRail();

    ImGui::BeginGroup();
    EditorStyle::pushTitleFont();
    ImGui::TextUnformatted(pages[page].name);
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0.0f, EditorStyle::px(EditorStyle::TIGHT)));
    const float gap = EditorStyle::px(EditorStyle::PAD) + ImGui::GetStyle().ItemSpacing.y;
    ImGui::BeginChild(pages[page].name, ImVec2(0.0f, -(gap + ImGui::GetFrameHeight())));
    return true;
}

bool endSettingsWindow(const SettingsFooter& footer) {
    ImGui::EndChild();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float across = ImGui::GetContentRegionAvail().x;
    const ImU32 hairline = ImGui::GetColorU32(EditorStyle::HAIRLINE);
    ImGui::GetWindowDrawList()->AddLine(at, ImVec2(at.x + across, at.y), hairline);
    ImGui::Dummy(ImVec2(0.0f, EditorStyle::px(EditorStyle::PAD) - ImGui::GetStyle().ItemSpacing.y));

    const float right = ImGui::GetCursorPosX() + across;
    if (footer.words) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(EditorStyle::TEXT_SECONDARY, "%s", footer.words);
    }
    bool pressed = false;
    if (footer.button) {
        const float width = buttonWidth(footer.button);
        if (footer.words) ImGui::SameLine();
        ImGui::SetCursorPosX(right - width);
        pressed = actionButton(footer.button, ButtonRole::Plain, width);
    }
    ImGui::EndGroup();
    ImGui::End();
    return pressed;
}

DialogResult dialogButtons(bool& wantOpen, const DialogChoice& choice) {
    const ImGuiStyle& style = ImGui::GetStyle();

    float bw = std::max(buttonWidth(choice.confirmLabel), buttonWidth("Cancel"));
    if (choice.altLabel) bw = std::max(bw, buttonWidth(choice.altLabel));

    const int n = choice.altLabel ? 3 : 2;
    const float total = n * bw + (n - 1) * style.ItemSpacing.x;

    ImGui::Spacing();
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetContentRegionMax().x - total));

    DialogResult r = DialogResult::None;
    if (choice.altLabel) {
        if (actionButton(choice.altLabel, ButtonRole::Plain, bw)) r = DialogResult::Alt;
        ImGui::SameLine();
    }
    if (actionButton("Cancel", ButtonRole::Plain, bw)) r = DialogResult::Cancel;
    ImGui::SameLine();
    ImGui::BeginDisabled(!choice.confirmEnabled);
    const ButtonRole confirm = choice.destructive ? ButtonRole::Destroy : ButtonRole::Confirm;
    if (actionButton(choice.confirmLabel, confirm, bw)) r = DialogResult::Confirm;
    // On the first button, an Enter could answer Don't Save.
    ImGui::SetItemDefaultFocus();
    ImGui::EndDisabled();

    // A picker opened over this dialog takes the keys. A key pressed in the frame the dialog opens was meant for the one before it.
    const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    if (r == DialogResult::None && focused && !ImGui::IsWindowAppearing()) {
        const bool enterPressed = ImGui::IsKeyPressed(ImGuiKey_Enter)
            || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter);
        const bool enterConfirms = choice.fieldCommitted || (!ImGui::GetIO().WantTextInput && enterPressed);
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            r = DialogResult::Cancel;
            claimKey(ImGuiKey_Escape);
        } else if (choice.confirmEnabled && enterConfirms) {
            r = DialogResult::Confirm;
            claimKey(ImGuiKey_Enter);
            claimKey(ImGuiKey_KeypadEnter);
        }
    }

    if (r != DialogResult::None) {
        wantOpen = false;
        ImGui::CloseCurrentPopup();
    }
    return r;
}

void endDialog() {
    ImGui::PopTextWrapPos();
    ImGui::EndPopup();
}

std::string shownPath(const std::filesystem::path& path, float width) {
    const bool isRoot = path == Roots::projectRoot();
    const std::string shown = isRoot ? path.filename().string() : Roots::toProjectRelative(path.string());
    return elidedLine(shown.c_str(), width);
}

void dialogLabel(const char* text) {
    ImGui::TextColored(EditorStyle::TEXT_LABEL, "%s", text);
}

void pathLine(const std::filesystem::path& path) {
    const std::string shown = shownPath(path, ImGui::GetContentRegionAvail().x);
    ImGui::TextDisabled("%s", shown.c_str());
    const std::string whole = Roots::resolveProjectPath(path.string()).string();
    if (shown != whole) itemTip("%s", whole.c_str());
}

bool renameDialog(const char* title, bool& open, char* buf, size_t bufSize) {
    if (!beginDialog(title, open)) return false;

    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-FLT_MIN);
    const ImGuiInputTextFlags flags = ImGuiInputTextFlags_EnterReturnsTrue
        | ImGuiInputTextFlags_AutoSelectAll;
    const bool committed = ImGui::InputText("##rnbuf", buf, bufSize, flags);
    DialogChoice choice{"Rename"};
    choice.confirmEnabled = buf[0] != '\0';
    choice.fieldCommitted = committed;
    const DialogResult result = dialogButtons(open, choice);
    endDialog();
    return result == DialogResult::Confirm;
}

} // namespace Vkm::Engine
