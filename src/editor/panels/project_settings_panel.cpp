#include "panels/project_settings_panel.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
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
#include "ui/widgets/lists.h"
#include "ui/widgets/text_lines.h"
#include "window_names.h"
#include "ui/rows.h"
#include "ui/value_widgets.h"
#include "ui/editor_context.h"
#include "session/project/project_controller.h"
#include "ui/style/editor_icons.h"
#include "undo/settings_edit_command.h"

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

// In gray, while the field is empty, stands the folder that the game's name gives.
void drawPlayerFolder(Rows<Project>& rows, const Project& saved) {
    const Project& project = rows.value();
    rows.rowWith<&Project::playerFolder>([&](std::string& folder, const FieldInfo&, MixedParts) {
        return ImGui::InputTextWithHint("##v", Roots::fileNameOf(project.name).c_str(), &folder);
    });
    const std::string now = Roots::fileNameOf(project.playerFolderOrName());
    const std::string was = Roots::fileNameOf(saved.playerFolderOrName());
    if (now.empty()) {
        cardNote(Note::Warning, "No folder can be named so: the game keeps no saves, settings or logs. Write another here.");
    } else if (now != was && !was.empty()) {
        cardNote(Note::Warning, "Anyone who has played starts afresh: their saves and settings stay in '%s'. Write that here to keep them.", was.c_str());
    }
}

FilePicker::Options pickerOf(
    const char* title,
    const std::filesystem::path& root,
    std::vector<std::string> extensions,
    const char* hint
) {
    FilePicker::Options options;
    options.title      = title;
    options.root       = root;
    options.extensions = std::move(extensions);
    options.hint       = hint;
    return options;
}

std::vector<std::string> imageKinds() { return {IMAGE_EXTENSIONS.begin(), IMAGE_EXTENSIONS.end()}; }

FilePicker::Options logoPicker(const char* title) {
    const char* hint = "An image in the project, shown on black";
    return pickerOf(title, Roots::projectRoot(), imageKinds(), hint);
}

FilePicker::Options picturePicker(const char* title) {
    const char* hint = "An image in the project, filling the screen while a scene loads";
    return pickerOf(title, Roots::projectRoot(), imageKinds(), hint);
}

void notePicture(const std::string& picture) {
    if (picture.empty()) cardNote(Note::Info, "None: the engine's own screen shows.");
    noteMissing(picture, "the engine's own screen shows.");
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
    {"Sound", EditorIcon::Audio},
    {"Input", EditorIcon::Gamepad},
    {"Game Choices", EditorIcon::UIChoice},
    {"Fonts", EditorIcon::UIText},
    {"Startup Logos", EditorIcon::Texture},
    {"Loading Screen", EditorIcon::Display},
};

// The field for a new entry's name, and its Add button. Enter adds too, and neither adds an empty name or one that @p taken knows.
template <typename Taken>
bool addedName(const char* id, const char* hint, std::string& typed, Taken&& taken) {
    const float addWidth = buttonWidth("Add");
    ImGui::SetNextItemWidth(-(addWidth + ImGui::GetStyle().ItemSpacing.x));
    const bool entered = ImGui::InputTextWithHint(id, hint, &typed, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    const bool isTaken = taken(typed);
    const bool canAdd  = !typed.empty() && !isTaken;
    ImGui::BeginDisabled(!canAdd);
    const bool pressed = actionButton("Add", ButtonRole::Plain, addWidth);
    ImGui::EndDisabled();
    if (isTaken) ImGui::SetItemTooltip("'%s' is taken", typed.c_str());
    return canAdd && (entered || pressed);
}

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
    drawEntries(action.bindings, [&](size_t b) {
        InputBinding& binding = action.bindings[b];
        const bool below = binding.scale < 0.0f;
        if (ImGui::Button(((below ? "-" : "") + bindingName(binding) + "###key").c_str())) ImGui::OpenPopup("##binding");
        if (std::abs(binding.scale) != 1.0f) ImGui::SetItemTooltip("Scale %g", binding.scale);
        bool removed = false;
        if (ImGui::BeginPopup("##binding")) {
            if (ImGui::MenuItem("Pushes Below Zero", nullptr, below)) binding.scale = -binding.scale;
            ImGui::SetItemTooltip("axis() is negative while this key is down, as for S on Move/Forward and A on Move/Right");
            removed = ImGui::MenuItem("Remove");
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        return removed;
    });
    const bool  listening = m_wait.waitsFor(index);
    const char* bindTip   = listening ? "Press a key or a button" : "Bind the next key or button pressed";
    if (iconToggle("bind", EditorIcon::Plus, listening, bindTip, ImGui::GetFrameHeight())) {
        m_wait.click(index);
        newlyDown(device, m_wasDown);  // what is already down does not count, such as this click
    }
    return removeButton("remove", "Remove this action");
}

void ProjectSettingsPanel::drawNewAction(std::vector<InputAction>& actions) {
    const auto taken = [&](const std::string& name) {
        const auto named = [&](const InputAction& action) { return action.name == name; };
        return std::any_of(actions.begin(), actions.end(), named);
    };
    if (addedName("##newAction", "New action, as Move/Forward", m_newAction, taken)) {
        actions.push_back({m_newAction, {}});
        std::sort(actions.begin(), actions.end(), [](const InputAction& a, const InputAction& b) {
            return a.name < b.name;
        });
        m_newAction.clear();
    }
}

void ProjectSettingsPanel::drawSound(Project& project) {
    Rows<Project> rows(project, {}, nullptr);
    rows.row<&Project::voiceLimit>();
    ImGui::Spacing();
    sectionLabel("Buses");
    ImGui::TextDisabled("Each is a volume the player sets under the master, for the sounds that name it.");
    std::vector<std::string>& buses = project.soundBuses;
    drawEntries(buses, [&](size_t i) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(buses[i].c_str());
        if (!removeButton("remove", "Remove this bus")) return false;
        if (project.defaultSoundBus == buses[i]) project.defaultSoundBus.clear();
        return true;
    });

    const auto taken = [&](const std::string& name) { return isAmong(name, buses); };
    if (addedName("##newBus", "New bus, as Music", m_newBus, taken)) {
        buses.push_back(m_newBus);
        m_newBus.clear();
    }

    ImGui::Spacing();
    rows.rowWith<&Project::defaultSoundBus>([&](std::string& bus, const FieldInfo&, MixedParts mixed) {
        return nameCombo("##v", bus, buses, "None: the master alone", mixed);
    });
}

void ProjectSettingsPanel::drawChoices(Project& project) {
    ImGui::TextDisabled("A UI Setting with Game shows and sets each, and choice() reads it.");
    std::vector<NamedValue>& choices = project.choices;
    drawEntries(choices, [&](size_t i) {
        NamedValue& choice = choices[i];
        propRow(choice.name.c_str(), "Its value until the player picks one", [&] {
            ImGui::SetNextItemWidth(-removeRoom());
            return dragFloat(&choice.value, {"##v", 0.0f, 0.0f, dragSpeed(choice.value, 0.01f), "%.2f"});
        });
        return removeButton("remove", "Remove this choice");
    });

    const auto taken = [&](const std::string& name) { return findNamed(choices, name) != nullptr; };
    if (addedName("##newChoice", "New choice, as Crosshair", m_newChoice, taken)) {
        choices.push_back({m_newChoice});
        m_newChoice.clear();
    }
}

void ProjectSettingsPanel::drawActions(Project& project, const Platform::InputState& device) {
    std::vector<InputAction>& actions = project.actions;
    const size_t room = MAX_INPUT_ACTIONS - 1;  // InputActions::UI_CLICK takes the first place
    ImGui::TextDisabled("%zu of %zu travel in a command.", std::min(actions.size(), room), room);
    ImGui::TextDisabled("Click a key to have it push below zero, as S on Move/Forward, or to remove it.");

    if (drawEntries(actions, [&](size_t i) { return drawAction(actions[i], i, device); })) m_wait.stop();

    const std::optional<size_t> waiting = m_wait.target();
    if (waiting && *waiting < actions.size()) {
        if (const std::optional<InputBinding> pressed = newlyDown(device, m_wasDown)) {
            actions[*waiting].bindings.push_back(*pressed);
            m_wait.stop();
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
        Rows<SplashEntry> rows(logo, {}, nullptr);
        const std::string label = "Logo " + std::to_string(i + 1);
        propRow(label.c_str(), rows.infoOf<&SplashEntry::image>().tip, [&] {
            return m_imagePicker.pathRow(logo.image, logos);
        });
        noteMissing(logo.image, "it is skipped.");
        rows.row<&SplashEntry::seconds>("%.2f s");
        const bool moved = entryControls(project.splash, i);
        ImGui::PopID();
        if (moved) break;
    }
    if (ImGui::Button("+  Add Logo")) m_newLogo.open(logoPicker("Add Logo"));
    std::string picked;
    if (m_newLogo.draw(picked)) project.splash.push_back(SplashEntry{picked});
}

void ProjectSettingsPanel::drawLoading(EditorContext& ec, Project& project) {
    LoadingScreen& loading = project.loading;
    ImGui::TextDisabled("Shown from the next load. A scene's own picture comes before the game's.");
    const FilePicker::Options pictures = picturePicker("Pick Picture");
    const auto pathRow = [&](std::string& picture, const FieldInfo&, MixedParts) {
        return m_imagePicker.pathRow(picture, pictures);
    };
    Rows<LoadingScreen> rows(loading, {}, nullptr);
    rows.rowWith<&LoadingScreen::picture>(pathRow);
    notePicture(loading.picture);

    ImGui::Spacing();
    sectionLabel("Scenes");
    rows.each<&LoadingScreen::scenes>([&](Rows<ScenePicture>& entry, size_t) {
        const auto& [scene, picture] = entry.value();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(scene.c_str());
        const bool removed = removeButton("remove", "Remove");
        noteMissing(scene, "no scene loads with this picture.");
        entry.rowWith<&ScenePicture::picture>(pathRow);
        notePicture(picture);
        return removed;
    });
    if (ImGui::Button("+  Add Scene")) {
        const char* hint = "A scene that shows a picture of its own while it loads";
        m_newScene.open(pickerOf("Add Scene", Roots::scenes(), {SCENE_EXTENSION}, hint));
    }
    std::string picked;
    if (!m_newScene.draw(picked)) return;
    for (const auto& [scene, picture] : loading.scenes) {
        if (scene != picked) continue;
        ec.state.shell.toasts.push(ToastKind::Warning, "'" + picked + "' is listed already");
        return;
    }
    loading.scenes.push_back({picked, loading.picture});
}

void ProjectSettingsPanel::drawFonts(EditorContext& ec, Project& project) {
    ImGui::TextDisabled("A UI Text draws in one by naming its file.");
    std::vector<std::string>& fonts = project.fonts;
    drawEntries(fonts, [&](size_t i) {
        ImGui::AlignTextToFramePadding();
        clippedLine(fonts[i].c_str(), ImGui::GetContentRegionAvail().x - removeRoom(), false);
        ImGui::SetItemTooltip("%s", fonts[i].c_str());
        const bool removed = removeButton("remove", "Remove this font");
        noteMissing(fonts[i], "no text draws in it.");
        return removed;
    });
    if (ImGui::Button("+  Add Font")) {
        std::vector<std::string> kinds(FONT_EXTENSIONS.begin(), FONT_EXTENSIONS.end());
        const char* hint = "A font file in the project's assets";
        m_newFont.open(pickerOf("Add Font", Roots::assets(), std::move(kinds), hint));
    }
    std::string picked;
    if (!m_newFont.draw(picked)) return;
    if (isAmong(picked, fonts)) {
        ec.state.shell.toasts.push(ToastKind::Warning, "'" + picked + "' is listed already");
        return;
    }
    fonts.push_back(picked);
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
    factRow("Folder", Roots::projectRoot().string().c_str());

    Rows<Project> rows(project, {}, nullptr);
    rows.row<&Project::name>();
    drawPlayerFolder(rows, ec.state.project.saved);
    drawIcon(ec, rows);
    rows.row<&Project::version>();
    const FilePicker::Options scenes = pickerOf(
        "Pick Entry Scene",
        Roots::scenes(),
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
    rows.row<&Project::tickRate>();
    ImGui::TextDisabled("%.1f ms a tick", 1000.0f / static_cast<float>(project.tickRate));
    // `vkm new` and `vkm update` write it.
    rows.rowWith<&Project::engineVersion>([](std::string& version, const FieldInfo&, MixedParts) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", version.empty() ? "unrecorded" : version.c_str());
        return false;
    });
}

void ProjectSettingsPanel::draw(EditorContext& ec) {
    static_assert(std::size(PAGES) == static_cast<size_t>(Page::Count), "a rail row for every page");
    bool&  shown = ec.state.person.panels.showProjectSettings;
    size_t page  = static_cast<size_t>(m_page);
    if (!beginSettingsWindow(PROJECT_SETTINGS_WINDOW, shown, PAGES, std::size(PAGES), page)) {
        m_wait.stop();
        return;
    }
    m_page = static_cast<Page>(page);
    m_wait.endOnControlPress();

    Project& project     = ec.frame.project;
    const Project before = project;
    switch (m_page) {
        case Page::Project:       drawProject(ec, project); break;
        case Page::Multiplayer:   drawMultiplayer(project); break;
        case Page::Sound:         drawSound(project); break;
        case Page::Input:         drawActions(project, ec.frame.device); break;
        case Page::GameChoices:   drawChoices(project); break;
        case Page::Fonts:         drawFonts(ec, project); break;
        case Page::StartupLogos:  drawSplash(project); break;
        case Page::LoadingScreen: drawLoading(ec, project); break;
        case Page::Count:         break;
    }
    editSettings(ec.frame, ec.state, before, project, "Edit Project Settings");
    // No shortcut works while an action waits, so stop waiting when its page is not on the screen.
    if (m_page != Page::Input) m_wait.stop();

    SettingsFooter footer;
    footer.words = ProjectController::SAVED_BY;
    endSettingsWindow(footer);
}

} // namespace Vkm::Engine
