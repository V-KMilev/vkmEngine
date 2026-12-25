#include "ui/file_picker.h"

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <iterator>
#include <optional>
#include <system_error>
#include <utility>

#include <imgui_internal.h>

#include "io/asset/asset_names.h"
#include "io/list_files.h"
#include "io/project/roots.h"

#include "ui/editor_dialogs.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/lists.h"
#include "ui/widgets/surfaces.h"
#include "ui/widgets/text_lines.h"

namespace Vkm::Engine {

namespace {

namespace fs = std::filesystem;

bool extensionListed(const std::vector<std::string>& extensions, const fs::path& path) {
    if (extensions.empty()) return true;
    const std::string extension = lowercaseExtension(path);
    return std::find(extensions.begin(), extensions.end(), extension) != extensions.end();
}

bool hidden(const std::string& name) {
    return name.empty() || name.front() == '.';
}

std::string fromProject(const fs::path& p) {
    std::error_code ec;
    const std::string relative = fs::relative(p, Roots::projectRoot(), ec).generic_string();
    return ec ? p.string() : relative;
}

// @p path is from the project's root.
bool isMadeByTools(const std::string& path) {
    const fs::path top = *fs::path(path).begin();
    return std::any_of(
        std::begin(Roots::PROJECT_FOLDERS),
        std::end(Roots::PROJECT_FOLDERS),
        [&](const Roots::ProjectFolder& folder) { return folder.made && top == fs::path(folder.name); }
    );
}

constexpr const char* PICK   = "Pick...";
constexpr const char* CLEAR  = "Clear";
constexpr const char* BROWSE = "Browse...";

float rowButtonWidth() {
    float widest = 0.0f;
    for (const char* word : {PICK, CLEAR, BROWSE}) widest = std::max(widest, ImGui::CalcTextSize(word).x);
    return widest + 2.0f * ImGui::GetStyle().FramePadding.x;
}

constexpr const char* BRINGING_IN =
    "Files in this project. Drop a file on the window to bring one in, or Browse.";

constexpr const char* FOLDER_MARK = "/";  ///< Follows a folder's name in a walk's list.

} // namespace

FilePicker::FilePicker() = default;

FilePicker::~FilePicker() = default;

void FilePicker::open(Options options) {
    m_options  = std::move(options);
    m_wantOpen = true;
    if (!m_options.walk) {
        rescan();
        return;
    }
    std::error_code ec;
    walkTo(fs::absolute(m_options.root, ec));
}

void FilePicker::walkTo(const fs::path& folder) {
    m_folder = folder.lexically_normal();
    std::snprintf(m_typed, sizeof(m_typed), "%s", m_folder.string().c_str());
    m_typedWrong = false;
    rescan();
}

void FilePicker::rescan() {
    m_entries.clear();
    m_filter[0] = '\0';
    m_selected.clear();
    m_anchor  = -1;
    m_folders = 0;
    if (m_options.walk) {
        listWalkedFolder();
    } else {
        listUnderRoot();
    }
    m_pictured.assign(m_entries.size(), 0);
    m_askFrom = 0;
    search();
}

void FilePicker::search() {
    m_searched = m_filter;
    m_view.clear();
    for (int i = 0; i < static_cast<int>(m_entries.size()); ++i) {
        if (matchesFilter(m_entries[i], m_searched)) m_view.push_back(i);
    }
}

void FilePicker::listWalkedFolder() {
    for (const fs::path& folder : listFolders(m_folder, Walk::Folder).value_or(std::vector<fs::path>{})) {
        const std::string name = folder.filename().string();
        if (!hidden(name)) m_entries.push_back(name + FOLDER_MARK);
    }
    m_folders = m_entries.size();
    if (m_options.kind != Kind::Files) return;
    for (const fs::path& file : listFiles(m_folder, Walk::Folder).value_or(std::vector<fs::path>{})) {
        const std::string name = file.filename().string();
        if (!hidden(name) && extensionListed(m_options.extensions, file)) m_entries.push_back(name);
    }
}

void FilePicker::listUnderRoot() {
    const bool folders = m_options.kind == Kind::Directories;
    const auto list    = folders ? listFolders : listFiles;
    for (const fs::path& path : list(m_options.root, Walk::Tree).value_or(std::vector<fs::path>{})) {
        if (!folders && !extensionListed(m_options.extensions, path)) continue;
        const std::string entry = fromProject(path);
        if (!isMadeByTools(entry)) m_entries.push_back(entry);
    }
    std::sort(m_entries.begin(), m_entries.end());
}

std::string FilePicker::pickOf(int i) const {
    const std::string& entry = m_entries[static_cast<size_t>(i)];
    if (!m_options.walk) return entry;
    const bool folder = static_cast<size_t>(i) < m_folders;
    return (m_folder / (folder ? entry.substr(0, entry.size() - 1) : entry)).string();
}

void FilePicker::click(const std::vector<int>& shown, int clicked) {
    const ImGuiIO& io = ImGui::GetIO();
    const auto from   = std::find(shown.begin(), shown.end(), m_anchor);
    if (m_options.many && io.KeyShift && from != shown.end()) {
        const auto to = std::find(shown.begin(), shown.end(), clicked);
        m_selected.assign(std::min(from, to), std::max(from, to) + 1);
        return;
    }
    const auto held = std::find(m_selected.begin(), m_selected.end(), clicked);
    if (m_options.many && io.KeyCtrl) {
        if (held != m_selected.end()) m_selected.erase(held);
        else m_selected.insert(std::upper_bound(m_selected.begin(), m_selected.end(), clicked), clicked);
    } else {
        m_selected = {clicked};
    }
    m_anchor = clicked;
}

void FilePicker::drawPathBar() {
    const float side = ImGui::GetFrameHeight();
    // At the top of the disk, a folder is its own parent.
    ImGui::BeginDisabled(m_folder.parent_path() == m_folder);
    if (iconButton("up", EditorIcon::ArrowUp, "Up a folder", side)) walkTo(m_folder.parent_path());
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-FLT_MIN);
    // ImGui's field would show only the start of a long path, and the folder's own name is at the end. So while nobody types, its text is hidden and drawn here.
    const ImVec2 at     = ImGui::GetCursorScreenPos();
    const bool   typing = ImGui::GetActiveID() == ImGui::GetID("##path");
    if (!typing) ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::CLEAR);
    const ImGuiInputTextFlags enter = ImGuiInputTextFlags_EnterReturnsTrue;
    const bool entered = ImGui::InputText("##path", m_typed, sizeof(m_typed), enter);
    if (!typing) {
        ImGui::PopStyleColor();
        const ImVec2 padding = ImGui::GetStyle().FramePadding;
        const float room = ImGui::GetItemRectSize().x - 2.0f * padding.x;
        const ImU32 ink = ImGui::GetColorU32(ImGuiCol_Text);
        const ImVec2 text(at.x + padding.x, at.y + padding.y);
        ImGui::GetWindowDrawList()->AddText(text, ink, elidedLine(m_typed, room).c_str());
    }
    if (entered) {
        std::error_code ec;
        const fs::path typed(m_typed);
        if (fs::is_directory(typed, ec)) {
            walkTo(fs::absolute(typed, ec));
        } else {
            m_typedWrong = true;
        }
    }
    if (m_typedWrong) cardNote(Note::Warning, "No folder there.");
}

bool FilePicker::draw(std::string& outPath, const PictureFn& picture) {
    std::vector<std::string> picks;
    if (!draw(picks, picture)) return false;
    outPath = picks.front();
    return true;
}

bool FilePicker::draw(std::vector<std::string>& outPaths, const PictureFn& picture) {
    if (!beginDialog(m_options.title, m_wantOpen, DialogKind::Picker)) return false;
    std::optional<std::vector<std::string>> picked = drawBringIn();
    drawHeading();

    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    searchField("##pickerFilter", m_filter, sizeof(m_filter), -1.0f);
    const bool enter        = ImGui::IsKeyPressed(ImGuiKey_Enter);
    const bool keypadEnter  = ImGui::IsKeyPressed(ImGuiKey_KeypadEnter);
    const bool searchCommit = ImGui::IsItemDeactivated() && (enter || keypadEnter);
    if (m_searched != m_filter) search();

    // Only the selected entries that the search shows are picked.
    std::vector<int> chosen;
    for (const int i : m_selected) {
        if (pickable(i) && std::binary_search(m_view.begin(), m_view.end(), i)) chosen.push_back(i);
    }

    const ListClick clicked = drawList(m_view, picture);
    if (!picked && clicked.picked >= 0) picked = picksOf({clicked.picked});
    // Waits until the list is drawn, because walkTo() replaces its entries.
    if (clicked.into) walkTo(*clicked.into);

    if (!picked && !clicked.into && searchCommit) {
        if (!chosen.empty()) {
            picked = picksOf(chosen);
        } else if (m_view.size() == 1 && pickable(m_view[0])) {
            picked = picksOf({m_view[0]});
        }
    }
    if (!picked) picked = drawFooter(chosen);
    if (picked) {
        outPaths = std::move(*picked);
        // Both are needed: while the flag is set, beginDialog would open the popup again.
        m_wantOpen = false;
        ImGui::CloseCurrentPopup();
    }
    endDialog();
    return picked.has_value();
}

std::optional<std::vector<std::string>> FilePicker::drawBringIn() {
    if (!m_options.bringsIn) return std::nullopt;
    const float button = rowButtonWidth();
    const float right  = ImGui::GetContentRegionMax().x;
    ImGui::PushTextWrapPos(right - button - ImGui::GetStyle().ItemSpacing.x);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(BRINGING_IN);
    ImGui::PopTextWrapPos();
    ImGui::SameLine(right - button);
    if (ImGui::Button(BROWSE, ImVec2(button, 0.0f))) {
        if (!m_browser) m_browser = std::make_unique<FilePicker>();
        Options options;
        options.title      = "Bring In";
        options.root       = Roots::projectRoot().parent_path();
        options.extensions = m_options.extensions;
        options.hint       = m_options.hint;
        options.many       = m_options.many;
        options.walk       = true;
        options.confirm    = "Bring In";
        m_browser->open(std::move(options));
    }
    std::vector<std::string> brought;
    if (m_browser && m_browser->draw(brought)) return brought;
    return std::nullopt;
}

void FilePicker::drawHeading() {
    if (m_options.walk) {
        drawPathBar();
    } else {
        ImGui::TextDisabled("In");
        ImGui::SameLine(0, EditorStyle::px(EditorStyle::TIGHT));
        pathLine(m_options.root);
    }
    if (!m_options.hint.empty()) ImGui::TextDisabled("%s", m_options.hint.c_str());
    ImGui::Spacing();
}

FilePicker::ListClick FilePicker::drawList(const std::vector<int>& view, const PictureFn& picture) {
    ListClick   clicked;
    const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
    if (ImGui::BeginChild("##AssetPickerList", ImVec2(0.0f, -footer), ImGuiChildFlags_Borders)) {
        if (view.empty()) {
            drawNothingListed();
        } else if (picture && !m_options.walk) {
            // A walk lists folders too, and a folder has no picture.
            clicked.picked = drawTiles(view, picture);
        } else {
            clicked = drawRows(view);
        }
    }
    ImGui::EndChild();
    return clicked;
}

void FilePicker::drawNothingListed() const {
    const std::string root = shownPath(m_options.root, ImGui::GetContentRegionAvail().x);
    if (!m_entries.empty()) {
        nothingMatches();
    } else if (m_options.walk) {
        ImGui::TextDisabled("Nothing here to pick.");
    } else if (m_options.kind == Kind::Directories) {
        ImGui::TextDisabled("No folder in %s. Copy one there.", root.c_str());
    } else {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("No files of these kinds in %s.", root.c_str());
        ImGui::TextDisabled("Drop them on the editor's window to copy them in, or copy them there.");
        ImGui::PopTextWrapPos();
    }
}

FilePicker::ListClick FilePicker::drawRows(const std::vector<int>& view) {
    ListClick        clicked;
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(view.size()));
    while (clipper.Step()) {
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
            const int i = view[row];
            const bool selected = std::binary_search(m_selected.begin(), m_selected.end(), i);
            if (!ImGui::Selectable(
                m_entries[i].c_str(),
                selected,
                ImGuiSelectableFlags_AllowDoubleClick
            )) continue;
            click(view, i);
            if (!ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) continue;
            if (m_options.walk && static_cast<size_t>(i) < m_folders) {
                clicked.into = pickOf(i);
            } else {
                clicked.picked = i;
            }
        }
    }
    return clicked;
}

std::optional<std::vector<std::string>> FilePicker::drawFooter(const std::vector<int>& chosen) {
    // With no folder selected, a walk for a folder picks the open one.
    const bool folderInView = m_options.walk && m_options.kind == Kind::Directories && chosen.empty();
    const char* word = m_options.kind == Kind::Directories ? "Choose" : "Open";
    DialogChoice choice{m_options.confirm ? m_options.confirm : word};
    choice.confirmEnabled = !chosen.empty() || folderInView;
    if (dialogButtons(m_wantOpen, choice) != DialogResult::Confirm) return std::nullopt;
    if (folderInView) return std::vector<std::string>{m_folder.string()};
    return picksOf(chosen);
}

bool FilePicker::pickable(int i) const {
    return !(m_options.walk && m_options.kind == Kind::Files && static_cast<size_t>(i) < m_folders);
}

std::vector<std::string> FilePicker::picksOf(const std::vector<int>& rows) const {
    std::vector<std::string> paths;
    for (const int i : rows) paths.push_back(pickOf(i));
    return paths;
}

int FilePicker::drawTiles(const std::vector<int>& view, const PictureFn& picture) {
    bool asked = false;
    int doubled = -1;
    const float face = EditorStyle::px(EditorStyle::TILE);
    tileGrid(static_cast<int>(view.size()), face, [&](int k) {
        const int i = view[static_cast<size_t>(k)];
        const auto at = static_cast<size_t>(i);
        const std::string& path = m_entries[at];
        TileFace look;
        look.glyph = m_options.glyph;
        if (m_pictured[at] || (!asked && i >= m_askFrom)) {
            if (!m_pictured[at]) {
                asked     = true;
                m_askFrom = i + 1;
            }
            look.picture   = picture(path);
            m_pictured[at] = look.picture != 0;
        }
        if (!look.picture) look.tint.w = FAINT_GLYPH;

        const bool sel = std::binary_search(m_selected.begin(), m_selected.end(), i);
        ImGui::PushID(i);
        ImGui::BeginGroup();
        if (tile("tile", look, face, sel)) click(view, i);
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) doubled = i;
        ImGui::SetItemTooltip("%s", path.c_str());
        clippedLine(fs::path(path).stem().string().c_str(), face, false);
        ImGui::EndGroup();
        ImGui::PopID();
    });
    // No entry after the last one asked still needs a picture.
    if (!asked) m_askFrom = 0;
    return doubled;
}

bool FilePicker::pathRow(std::string& path, const Options& options, const PictureFn& picture) {
    const ImGuiID row = ImGui::GetID(PICK);
    const float gap    = ImGui::GetStyle().ItemSpacing.x;
    const float button = rowButtonWidth();
    float left  = ImGui::GetCursorPosX();
    float width = ImGui::GetContentRegionAvail().x;
    const bool none = path.empty();
    // The room for Clear is kept when it is not shown, so that the buttons of several rows line up.
    const float buttons = 2.0f * button + gap;
    if (picture) {
        const bool clicked = pictureSlot("##picture", none ? 0 : picture(path), ImGui::GetFrameHeight());
        if (clicked) {
            open(options);
            m_row = row;
        }
        ImGui::SameLine();
        width -= ImGui::GetCursorPosX() - left;
        left = ImGui::GetCursorPosX();
    }
    ImGui::AlignTextToFramePadding();
    clippedLine(none ? "None" : path.c_str(), width - buttons - gap, none);
    if (!none) ImGui::SetItemTooltip("%s", path.c_str());
    ImGui::SameLine(left + width - buttons);
    if (ImGui::Button(PICK, ImVec2(button, 0.0f))) {
        open(options);
        m_row = row;
    }
    bool changed = false;
    if (!none) {
        ImGui::SameLine();
        changed = ImGui::Button(CLEAR, ImVec2(button, 0.0f));
        if (changed) path.clear();
    }
    if (m_row != row) return changed;
    std::string picked;
    if (draw(picked, picture) && picked != path) {
        path    = picked;
        changed = true;
    }
    if (!m_wantOpen) m_row = 0;
    return changed;
}

bool FilePicker::folderRow(const char* id, char* buf, size_t size, const char* title, const fs::path& from) {
    const float button = rowButtonWidth();
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - button - ImGui::GetStyle().ItemSpacing.x);
    const bool entered = ImGui::InputText(id, buf, size, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    ImGui::PushID(id);
    if (ImGui::Button(BROWSE, ImVec2(button, 0.0f))) {
        std::error_code ec;
        Options options;
        options.title = title;
        options.root  = buf[0] != '\0' && fs::is_directory(buf, ec) ? fs::path(buf) : from;
        options.kind  = Kind::Directories;
        options.walk  = true;
        open(std::move(options));
    }
    ImGui::PopID();
    std::string picked;
    if (draw(picked)) std::snprintf(buf, size, "%s", picked.c_str());
    return entered;
}

} // namespace Vkm::Engine
