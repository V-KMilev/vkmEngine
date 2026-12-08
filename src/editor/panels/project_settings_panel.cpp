#include "panels/project_settings_panel.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include "core/system.h"
#include "decoded_image.h"
#include "editor_state.h"
#include "ui/editor_dialogs.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/text_lines.h"
#include "window_names.h"
#include "ui/rows.h"
#include "ui/editor_context.h"
#include "session/project/project_controller.h"
#include "ui/style/editor_icons.h"

#include "io/asset/asset_names.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/scene_file.h"
#include "net/wire/schema.h"
#include "vkm_platform/input/input_state.h"
#include "core/input_map.h"

namespace Vkm::Engine {

namespace {

void drawWireSchema() {
    if (NetSchema::types().empty()) {
        cardNote(Note::Warning, "Nothing is replicated.");
        ImGui::TextWrapped(
            "A project says what goes on the wire from its vkmSetupNetwork "
            "entry, and the engine's own rows are registered from there too. "
            "With no module loaded, or none with that entry, nothing "
            "replicates and a game cannot be played over a wire at all."
        );
        return;
    }

    // The fingerprint also covers how the fields travel, so it can differ while the names are the same.
    for (const NetType& type : NetSchema::types()) ImGui::BulletText("%s", type.name.c_str());
    ImGui::Spacing();
    ImGui::TextDisabled("Fingerprint %08x", NetSchema::fingerprint());
}

void noteMissing(const std::string& path, const char* what) {
    std::error_code ec;
    if (!path.empty() && !std::filesystem::exists(Roots::projectRoot() / path, ec)) {
        cardNote(Note::Warning, "No file there: %s", what);
    }
}

FilePicker::Options pickerOf(
    const char* title,
    const std::filesystem::path& root,
    bool recursive,
    std::vector<std::string> extensions,
    const char* hint
) {
    FilePicker::Options options;
    options.title      = title;
    options.root       = root;
    options.recursive  = recursive;
    options.extensions = std::move(extensions);
    options.hint       = hint;
    return options;
}

std::vector<std::string> imageKinds() { return {IMAGE_EXTENSIONS.begin(), IMAGE_EXTENSIONS.end()}; }

FilePicker::Options logoPicker(const char* title) {
    const char* hint = "An image in the project, shown on black";
    return pickerOf(title, Roots::projectRoot(), true, imageKinds(), hint);
}

FilePicker::Options fontPicker(const char* title) {
    std::vector<std::string> kinds(FONT_EXTENSIONS.begin(), FONT_EXTENSIONS.end());
    return pickerOf(title, Roots::assets(), true, std::move(kinds), "A font file in the project's assets");
}

template<typename Entry>
bool entryControls(std::vector<Entry>& list, size_t i) {
    const float side = ImGui::GetFrameHeight();
    bool moved = false;
    ImGui::BeginDisabled(i == 0);
    if (iconButton("up", EditorIcon::ArrowUp, "Earlier", side)) {
        std::swap(list[i - 1], list[i]);
        moved = true;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool last = i + 1 >= list.size();
    ImGui::BeginDisabled(last);
    if (iconButton("down", EditorIcon::ArrowDown, "Later", side)) {
        std::swap(list[i], list[i + 1]);
        moved = true;
    }
    ImGui::EndDisabled();
    if (removeButton("remove", "Remove")) {
        list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
        moved = true;
    }
    return moved;
}

void drawMultiplayer(Project& project) {
    Rows<Project> rows(project, {}, nullptr);
    rows.row<&Project::maxPlayers>();
    rows.row<&Project::netPort>();
    rows.row<&Project::maxLag>();
    ImGui::Spacing();
    sectionLabel("On the wire");
    drawWireSchema();
}

constexpr SettingsPage PAGES[] = {
    {"Project", EditorIcon::Folder},
    {"Multiplayer", EditorIcon::Network},
    {"Input", EditorIcon::Gamepad},
    {"Fonts", EditorIcon::UIText},
    {"Startup Logos", EditorIcon::Texture},
};

// The game's input map has already taken this frame's record of new presses.
std::optional<InputBinding> newlyDown(const Platform::InputState& device, std::vector<bool>& wasDown) {
    constexpr size_t KEYS    = static_cast<size_t>(Platform::Key::Count);
    constexpr size_t BUTTONS = static_cast<size_t>(Platform::MouseButton::Count);
    wasDown.resize(KEYS + BUTTONS, false);
    std::optional<InputBinding> found;
    for (size_t at = 0; at < KEYS; ++at) {
        const auto key  = static_cast<Platform::Key>(at);
        const bool down = device.isKeyPressed(key);
        if (down && !wasDown[at] && !found) found = InputBinding::key(key);
        wasDown[at] = down;
    }
    for (size_t at = 0; at < BUTTONS; ++at) {
        const auto button = static_cast<Platform::MouseButton>(at);
        const bool down   = device.isButtonPressed(button);
        if (down && !wasDown[KEYS + at] && !found) found = InputBinding::mouse(button);
        wasDown[KEYS + at] = down;
    }
    return found;
}

} // namespace

bool ProjectSettingsPanel::drawAction(InputAction& action, size_t index, const Platform::InputState& device) {
    drawPropertyLabel(action.name.c_str());
    size_t unbound = SIZE_MAX;
    for (size_t b = 0; b < action.bindings.size(); ++b) {
        ImGui::PushID(static_cast<int>(b));
        if (ImGui::Button(bindingName(action.bindings[b]).c_str())) unbound = b;
        if (action.bindings[b].scale != 1.0f) ImGui::SetItemTooltip("Scale %g", action.bindings[b].scale);
        ImGui::PopID();
        ImGui::SameLine();
    }
    if (unbound != SIZE_MAX) {
        action.bindings.erase(action.bindings.begin() + static_cast<std::ptrdiff_t>(unbound));
        m_clockEdited = true;
    }
    const bool  listening = m_wait.waitsFor(index);
    const char* bindTip   = listening ? "Press a key or a button" : "Bind the next key or button pressed";
    if (iconToggle("bind", EditorIcon::Plus, listening, bindTip, ImGui::GetFrameHeight())) {
        m_wait.click(index);
        newlyDown(device, m_wasDown);  // what is already down does not count, such as this click
    }
    return removeButton("remove", "Remove this action");
}

void ProjectSettingsPanel::drawNewAction(std::vector<InputAction>& actions) {
    const float addWidth = buttonWidth("Add");
    ImGui::SetNextItemWidth(-(addWidth + ImGui::GetStyle().ItemSpacing.x));
    ImGui::InputTextWithHint("##newAction", "New action, as Move/Forward", &m_newAction);
    ImGui::SameLine();
    const bool taken = std::any_of(actions.begin(), actions.end(), [&](const InputAction& action) {
        return action.name == m_newAction;
    });
    ImGui::BeginDisabled(m_newAction.empty() || taken);
    if (actionButton("Add", ButtonRole::Plain, addWidth)) {
        actions.push_back({m_newAction, {}});
        std::sort(actions.begin(), actions.end(), [](const InputAction& a, const InputAction& b) {
            return a.name < b.name;
        });
        m_newAction.clear();
        m_clockEdited = true;
    }
    ImGui::EndDisabled();
}

void ProjectSettingsPanel::drawActions(Project& project, const Platform::InputState& device) {
    std::vector<InputAction>& actions = project.actions;
    const size_t room = MAX_INPUT_ACTIONS - 1;  // InputActions::UI_CLICK takes the first place
    ImGui::TextDisabled(
        "%zu of %zu travel in a command; a click on a key takes it off.",
        std::min(actions.size(), room),
        room
    );

    size_t removed = SIZE_MAX;
    for (size_t i = 0; i < actions.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        if (drawAction(actions[i], i, device)) removed = i;
        ImGui::PopID();
    }
    if (removed != SIZE_MAX) {
        actions.erase(actions.begin() + static_cast<std::ptrdiff_t>(removed));
        m_wait.stop();
        m_clockEdited = true;
    }

    const std::optional<size_t> waiting = m_wait.target();
    if (waiting && *waiting < actions.size()) {
        if (const std::optional<InputBinding> pressed = newlyDown(device, m_wasDown)) {
            actions[*waiting].bindings.push_back(*pressed);
            m_wait.stop();
            m_clockEdited = true;
        }
    }
    drawNewAction(actions);
}

void ProjectSettingsPanel::drawSplash(Project& project) {
    ImGui::TextDisabled("Shown after the engine's logo, in this order.");
    const FilePicker::Options logos = logoPicker("Pick Logo");
    for (size_t i = 0; i < project.splash.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        SplashEntry& logo = project.splash[i];
        const std::string label = "Logo " + std::to_string(i + 1);
        propRow(label.c_str(), nullptr, [&] { return m_imagePicker.pathRow(logo.image, logos); });
        noteMissing(logo.image, "it is skipped.");
        const char* tip = "Held at full opacity; the fades add to it";
        propDrag(&logo.seconds, {"Seconds", 0.1f, 10.0f, 0.05f, "%.2f s", tip});
        const bool moved = entryControls(project.splash, i);
        ImGui::PopID();
        if (moved) break;
    }
    if (ImGui::Button("+ Add Logo")) m_newLogo.open(logoPicker("Add Logo"));
    std::string picked;
    if (m_newLogo.draw(picked)) project.splash.push_back(SplashEntry{picked});
}

void ProjectSettingsPanel::drawFonts(Project& project) {
    ImGui::TextDisabled("A UI Text draws in one by naming its file. Loaded as each edit ends.");
    const FilePicker::Options fonts = fontPicker("Pick Font");
    for (size_t i = 0; i < project.fonts.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        std::string& font = project.fonts[i];
        const std::string label = "Font " + std::to_string(i + 1);
        const bool edited = propRow(label.c_str(), nullptr, [&] {
            return m_fontPicker.pathRow(font, fonts);
        });
        noteMissing(font, "no text draws in it.");
        const bool removed = removeButton("remove", "Remove") || font.empty();
        if (removed) project.fonts.erase(project.fonts.begin() + static_cast<std::ptrdiff_t>(i));
        ImGui::PopID();
        m_fontsEdited = m_fontsEdited || edited || removed;
        if (removed) break;
    }
    if (ImGui::Button("+ Add Font")) m_newFont.open(fontPicker("Add Font"));
    std::string picked;
    if (m_newFont.draw(picked)) {
        project.fonts.push_back(picked);
        m_fontsEdited = true;
    }
}

void ProjectSettingsPanel::drawIcon(EditorContext& ec, Rows<Project>& rows) {
    const Project& project = rows.value();
    // Read again only when another file is named.
    if (project.icon != m_iconRead) {
        m_iconRead = project.icon;
        m_iconFits = !project.icon.empty() && decodeIcon(project.icon).isValid();
    }
    const auto iconPicture = [&](const std::string& icon) {
        if (icon == m_iconRead && !m_iconFits) return GpuTextureId{0};
        return ec.hooks.chromeImage(Roots::resolveProjectPath(icon).string());
    };
    const FilePicker::Options icons = pickerOf(
        "Pick Icon",
        Roots::projectRoot(),
        true,
        {std::string(ICON_EXTENSION)},
        "A PNG in the project: its window wears it, and its executable on Windows"
    );
    rows.rowWith<&Project::icon>([&](std::string& icon, const FieldInfo&, MixedParts) {
        return m_imagePicker.pathRow(icon, icons, iconPicture);
    });
    const unsigned side = Project::MAX_ICON_SIDE;
    if (project.icon.empty()) {
        cardNote(Note::Info, "None: the game wears the engine's icon.");
    } else if (!m_iconFits) {
        cardNote(
            Note::Warning,
            "Not a PNG of at most %u by %u: the game wears the engine's icon.",
            side,
            side
        );
    }
}

void ProjectSettingsPanel::drawProject(EditorContext& ec, Project& project) {
    const std::string folder = Roots::projectRoot().string();
    drawPropertyLabel("Folder");
    const std::string shown = elidedLine(folder.c_str(), ImGui::GetContentRegionAvail().x);
    ImGui::TextUnformatted(shown.c_str());
    if (shown != folder) ImGui::SetItemTooltip("%s", folder.c_str());

    Rows<Project> rows(project, {}, nullptr);
    rows.row<&Project::name>();
    drawIcon(ec, rows);
    rows.row<&Project::version>();
    const FilePicker::Options scenes = pickerOf(
        "Pick Entry Scene",
        Roots::scenes(),
        false,
        {SCENE_EXTENSION},
        "The scene a runtime boots into."
    );
    rows.rowWith<&Project::entryScene>([&](std::string& scene, const FieldInfo&, MixedParts) {
        return m_scenePicker.pathRow(scene, scenes);
    });
    if (project.entryScene.empty()) {
        cardNote(Note::Warning, "None: the game has no world; Save As names one.");
    }
    noteMissing(project.entryScene, "the game will not start.");
    if (rows.row<&Project::tickRate>()) m_clockEdited = true;
    ImGui::TextDisabled("%.1f ms a tick", 1000.0f / static_cast<float>(project.tickRate));
    // `vkm new` and `vkm update` write it.
    rows.rowWith<&Project::engineVersion>([](std::string& version, const FieldInfo&, MixedParts) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", version.empty() ? "unrecorded" : version.c_str());
        return false;
    });
}

void ProjectSettingsPanel::applyEdits(EditorContext& ec) {
    if ((!m_clockEdited && !m_fontsEdited) || ImGui::IsAnyItemActive()) return;
    ProjectController::apply(ec, m_fontsEdited);
    m_clockEdited = false;
    m_fontsEdited = false;
}

void ProjectSettingsPanel::draw(EditorContext& ec) {
    EditorState& state = ec.state;
    // First, so that an edit that ended because the window was closed is applied too.
    applyEdits(ec);

    static_assert(std::size(PAGES) == static_cast<size_t>(Page::Count), "a rail row for every page");
    bool&  shown = state.person.panels.showProjectSettings;
    size_t page  = static_cast<size_t>(m_page);
    if (!beginSettingsWindow(PROJECT_SETTINGS_WINDOW, shown, PAGES, std::size(PAGES), page)) {
        m_wait.stop();
        return;
    }
    m_page = static_cast<Page>(page);
    m_wait.endOnControlPress();

    Project& project = ec.frame.project;
    switch (m_page) {
        case Page::Project:       drawProject(ec, project); break;
        case Page::Multiplayer:   drawMultiplayer(project); break;
        case Page::Input:         drawActions(project, ec.frame.device); break;
        case Page::Fonts:         drawFonts(project); break;
        case Page::StartupLogos:  drawSplash(project); break;
        case Page::Count:         break;
    }
    // No shortcut works while an action waits, so stop waiting when its page is not on the screen.
    if (m_page != Page::Input) m_wait.stop();

    SettingsFooter footer;
    footer.words = ProjectController::SAVED_BY;
    endSettingsWindow(footer);
}

} // namespace Vkm::Engine
