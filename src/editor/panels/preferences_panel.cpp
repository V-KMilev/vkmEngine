#include "panels/preferences_panel.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <string>

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include "window_names.h"
#include "agent/mcp_server.h"
#include "core/system.h"
#include "ui/editor_context.h"
#include "editor_state.h"
#include "ui/editor_keys.h"
#include "ui/editor_dialogs.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/text_lines.h"
#include "ui/style/editor_icons.h"
#include "ui/style/editor_style.h"
#include "ui/style/editor_tips.h"
#include "ui/rows.h"

#include "view/camera_controller_system.h"

namespace Vkm::Engine {

namespace {

constexpr float KEY_BUTTON = 120.0f;  ///< In design pixels. "Press key..." fits in it.

constexpr const char* AGENTS_HELP = "https://vkmengine.com/docs/editor/agents/#connect-one-from-outside";  ///< On the web: docs/editor/agents.md, "Connect one from outside".

constexpr SettingsPage PAGES[] = {
    {"Camera", EditorIcon::Camera},
    {"Gizmo", EditorIcon::Move},
    {"Display", EditorIcon::Display},
    {"Keys & Mouse", EditorIcon::Keyboard},
    {"AI Agents", EditorIcon::Terminal},
};
static_assert(std::size(PAGES) == static_cast<size_t>(PreferencesPage::Count), "a rail row for every page");

constexpr const char* FIXED[][2] = {
    {"Left click",                  "Select; Shift adds, Ctrl toggles"},
    {"Double-click a faint screen", "Select the control under the pointer, and show its screen in full"},
    {"Alt + drag a gizmo handle",   "Copy the selection and move the copy"},
    {"Ctrl + drag a gizmo handle",  "Snap to the steps of Grid snap"},
    {"Shift with a terrain brush",  "Raise lowers, Lower raises, Plants thins them"},
    {"Ctrl + click with Flatten",   "Take the height to level to"},
    {"Double-click an asset",       "Open it in its editor"},
    {"Drop a file on the editor",   "Import it into the project"},
    {"Right-click a card header",   "Reset, Copy, Paste Values, Revert to Prefab, Remove Component"},
    {"Ctrl + click a number",       "Type it, in a slider too"},
    {"Ctrl + F in a panel",         "Its search; Escape empties it"},
    {"Ctrl + C in the Console",     "Copy the selected line; Up and Down step the lines"},
};  ///< The controls that the user cannot change, without those of the view's camera.

void drawFixedControls(const CameraControllerSystem& view) {
    sectionLabel("Mouse and fixed keys");
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp;
    if (!ImGui::BeginTable("##fixed", 2, flags)) return;
    ImGui::TableSetupColumn("Input", ImGuiTableColumnFlags_WidthStretch, 0.45f);
    ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch, 0.55f);
    const auto row = [](const char* input, const char* action) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::TextWrapped("%s", input);
        ImGui::TableSetColumnIndex(1);
        ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::TEXT_LABEL);
        ImGui::TextWrapped("%s", action);
        ImGui::PopStyleColor();
    };
    for (const CameraControllerSystem::Control& control : view.controls()) {
        row(control.input.c_str(), control.action.c_str());
    }
    for (const auto& entry : FIXED) row(entry[0], entry[1]);
    row(ImGui::GetKeyName(RENAME_KEY), "Rename the Hierarchy's active row, or the loaded tile under the pointer");
    const char* arrows = "Up and Down step the rows; Left folds or climbs, Right opens or steps in";
    row("Arrows in the Hierarchy", arrows);
    ImGui::EndTable();
}

std::string sharedWith(const EditorKeybinds& keybinds, const char* label, const KeyBind& bind) {
    std::string others;
    for (const KeybindEntry& e : KEYBINDS) {
        if (std::strcmp(e.label, label) == 0 || !(keybinds.*e.field == bind)) continue;
        others += others.empty() ? "" : "\n";
        others += e.label;
    }
    return others;
}

bool bindPressedKey(KeyBind& bind) {
    for (int k = 0; k < static_cast<int>(Platform::Key::Count); ++k) {
        const auto candidate = static_cast<Platform::Key>(k);
        const bool modifier  = candidate == Platform::Key::LeftControl
            || candidate == Platform::Key::RightControl
            || candidate == Platform::Key::LeftShift
            || candidate == Platform::Key::RightShift
            || candidate == Platform::Key::LeftAlt
            || candidate == Platform::Key::RightAlt;
        const ImGuiKey read = imguiKey(candidate);
        if (modifier || read == ImGuiKey_None || !ImGui::IsKeyPressed(read)) continue;

        const ImGuiIO& io = ImGui::GetIO();
        bind.key  = candidate;
        bind.mods = 0;
        if (io.KeyCtrl)  bind.mods |= KEY_MOD_CTRL;
        if (io.KeyShift) bind.mods |= KEY_MOD_SHIFT;
        if (io.KeyAlt)   bind.mods |= KEY_MOD_ALT;
        return true;
    }
    return false;
}

} // namespace

void PreferencesPanel::draw(EditorContext& ec) {
    EditorState& state = ec.state;

    size_t page = static_cast<size_t>(m_page);
    if (!beginSettingsWindow(
        PREFERENCES_WINDOW,
        state.person.panels.showPreferences,
        PAGES,
        std::size(PAGES),
        page
    )) {
        m_wait.stop();
        return;
    }
    m_page = static_cast<PreferencesPage>(page);
    m_wait.endOnControlPress();

    SettingsFooter footer;
    switch (m_page) {
        case PreferencesPage::Camera:
            drawCameraPage(state);
            footer.button = "Reset to Defaults";
            break;
        case PreferencesPage::Gizmo:   drawGizmoPage(state); break;
        case PreferencesPage::Display: drawDisplayPage(state); break;
        case PreferencesPage::KeysAndMouse:
            drawFixedControls(ec.cameraController);
            drawKeybinds(state);
            footer.button = "Reset to Defaults";
            break;
        case PreferencesPage::Agents: drawAgentsPage(state); break;
        case PreferencesPage::Count:  break;
    }
    // No shortcut works while a row waits, so stop waiting when the row is not on the screen.
    if (m_page != PreferencesPage::KeysAndMouse) m_wait.stop();
    if (endSettingsWindow(footer)) {
        // A row that waits would take the key that answers the dialog.
        m_wait.stop();
        m_confirmReset = true;
    }
    drawReset(state.person.prefs);
}

void PreferencesPanel::drawCameraPage(EditorState& state) {
    Rows<CameraSettings> rows(state.person.prefs.camera, {}, nullptr);
    rows.row<&CameraSettings::moveSpeed>("%.1f m/s");
    rows.row<&CameraSettings::speedBoost>("%.1fx");
    rows.row<&CameraSettings::lookSensitivity>("%.4f");
    rows.row<&CameraSettings::dollyStep>("%.2f");
    rows.row<&CameraSettings::minPitch>("%.0f deg");
    rows.row<&CameraSettings::maxPitch>("%.0f deg");
}

void PreferencesPanel::drawGizmoPage(EditorState& state) {
    Rows<Preferences> rows(state.person.prefs, {}, nullptr);
    rows.row<&Preferences::snapEnabled>();
    rows.row<&Preferences::snapTranslate>("%.2f m");
    rows.row<&Preferences::snapRotate>("%.0f deg");
    rows.row<&Preferences::snapScale>("%.2f");
    ImGui::Spacing();
    cardNote(Note::Info, "The tool and its Local or World space are on the viewport's tool strip.");
}

void PreferencesPanel::drawDisplayPage(EditorState& state) {
    Rows<Preferences> rows(state.person.prefs, {}, nullptr);
    rows.row<&Preferences::uiScale>("%.2fx");
    rows.row<&Preferences::windowMode>();
    rows.row<&Preferences::vsync>();
    // Typed text counts only when the field is left or Enter is pressed. InputInt asserts on EnterReturnsTrue, so this looks for its text field, which has the id of the label and keeps the text meanwhile.
    rows.rowWith<&Preferences::fpsCap>([](int& cap, const FieldInfo& info, MixedParts) {
        ImGui::SetNextItemWidth(-1.0f);
        const ImGuiID field = ImGui::GetID("##v");
        int typed = cap;
        if (!ImGui::InputInt("##v", &typed, 30, 100) || ImGui::GetActiveID() == field) return false;
        cap = std::clamp(typed, static_cast<int>(info.min), static_cast<int>(info.max));
        return true;
    });
}

void PreferencesPanel::drawAgentsPage(EditorState& state) {
    Rows<Preferences> rows(state.person.prefs, {}, nullptr);
    rows.row<&Preferences::letAgentsIn>();
    if (!state.project.open) {
        cardNote(Note::Info, "Open a project first: an agent works in the one that is open here.");
        return;
    }
    if (actionButton("Open the AI Chat", ButtonRole::Plain, buttonWidth("Open the AI Chat"))) showWindow(state, EditorWindow::Chat);
    ImGui::Spacing();
    ImGui::TextWrapped("For an agent in its own window, turn on Let Agents In and give it this MCP server:");
    // A path of Linux may hold bytes that are no text.
    const std::string server  = toolServerConfig(toolServer()).dump(2, ' ', false, nlohmann::json::error_handler_t::replace);
    const ImGuiChildFlags box = ImGuiChildFlags_FrameStyle | ImGuiChildFlags_AutoResizeY;
    ImGui::BeginChild("##server", ImVec2(0.0f, 0.0f), box, ImGuiWindowFlags_HorizontalScrollbar);
    EditorStyle::pushCodeFont();
    ImGui::TextUnformatted(server.c_str());
    ImGui::PopFont();
    ImGui::EndChild();
    const bool copied = ImGui::GetTime() < m_copiedUntil;
    if (actionButton(copied ? "Copied###copy" : "Copy###copy", ButtonRole::Plain, buttonWidth("Copied"))) {
        ImGui::SetClipboardText(server.c_str());
        m_copiedUntil = ImGui::GetTime() + Toasts::INFO_SECONDS;
    }
    ImGui::SameLine();
    ImGui::TextLinkOpenURL("Where it goes, for each agent", AGENTS_HELP);
    ImGui::TextWrapped("Then start the agent in the project's folder, and ask: which lamps are in the scene?");
}

void PreferencesPanel::drawKeybindRow(const EditorKeybinds& keybinds, const char* label, KeyBind& bind) {
    drawPropertyLabel(label);
    const KeyLabel key = keyLabel(bind);
    char btnId[80];
    snprintf(btnId, sizeof(btnId), "%s##%s", m_wait.waitsFor(label) ? "Press key..." : key.buf, label);

    if (ImGui::Button(btnId, ImVec2(EditorStyle::px(KEY_BUTTON), 0))) {
        m_wait.click(label);
    }

    if (const std::string others = sharedWith(keybinds, label, bind); !others.empty()) {
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::WARNING);
        ImGui::TextUnformatted("(!)");
        ImGui::PopStyleColor();
        itemTip("Also bound to:\n%s", others.c_str());
    }

    if (!m_wait.waitsFor(label)) return;
    // A click on no control, or a right click, ends the wait too, because Escape is a key that can be bound.
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        m_wait.stop();
        return;
    }
    if (bindPressedKey(bind)) m_wait.stop();
}

void PreferencesPanel::drawKeybinds(EditorState& state) {
    const char* group = nullptr;
    for (const KeybindEntry& e : KEYBINDS) {
        if (group == nullptr || std::strcmp(group, e.group) != 0) {
            ImGui::Spacing();
            sectionLabel(e.group);
            group = e.group;
        }
        drawKeybindRow(state.person.prefs.keybinds, e.label, state.person.prefs.keybinds.*e.field);
    }
}

void PreferencesPanel::drawReset(Preferences& prefs) {
    if (!beginDialog("Reset to Defaults", m_confirmReset)) return;
    const bool keys = m_page == PreferencesPage::KeysAndMouse;
    ImGui::TextUnformatted(keys ? "Reset every key to its default?" : "Reset the camera's settings to their defaults?");
    ImGui::TextDisabled("Undo cannot bring yours back.");

    DialogChoice choice{"Reset"};
    choice.destructive = true;
    if (dialogButtons(m_confirmReset, choice) == DialogResult::Confirm) {
        if (keys) prefs.keybinds = EditorKeybinds{};
        else      prefs.camera = CameraSettings{};
    }
    endDialog();
}

} // namespace Vkm::Engine
