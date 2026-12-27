#include "chrome/start_screen.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <imgui.h>

#include "actions/editor_commands.h"
#include "ui/editor_context.h"
#include "editor_settings.h"
#include "editor_state.h"
#include "io/list_files.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "preview/picture_image.h"
#include "session/asset/editor_cook.h"
#include "system/render/editor_render_hooks.h"
#include "search.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/lists.h"
#include "ui/widgets/surfaces.h"
#include "ui/widgets/text_lines.h"

namespace fs = std::filesystem;

namespace Vkm::Engine {

namespace {

using EditorStyle::px;

// The panel that holds the page, in design pixels. A window smaller than the smallest sizes shrinks the panel further.
constexpr float HUB_WIDE       = 1240.0f;
constexpr float HUB_LEAST      = 560.0f;
constexpr float HUB_TALL       = 880.0f;
constexpr float HUB_LEAST_TALL = 380.0f;
constexpr float HUB_MARGIN     = 32.0f;   ///< Kept at the sides of the window while there is room.
constexpr float HUB_EDGE       = 8.0f;    ///< Kept to every side of a window that is too small for HUB_MARGIN.
constexpr float HUB_PAD        = 32.0f;
constexpr float SECTION_GAP    = 24.0f;   ///< Between the header, the examples and the projects.

constexpr float ICON_ROUND = 0.2f;  ///< The radius of an icon's corners, as a share of its side.

constexpr float ROW_ICON    = 48.0f;   ///< In design pixels.
constexpr float SEARCH_WIDE = 260.0f;  ///< In design pixels.
constexpr float EMPTY_ROWS  = 3.0f;    ///< How many rows high the text is that is shown when there are no projects.

constexpr float BADGE_PAD  = 7.0f;   ///< Between a badge's text and its left and right ends, in design pixels.
constexpr float BADGE_RISE = 2.0f;   ///< Above and below a badge's text, in design pixels.
constexpr float BADGE_TINT = 0.16f;  ///< The opacity of a badge's background.

// The glow at the top of the background, in design pixels.
constexpr float GLOW_WIDE  = 720.0f;
constexpr float GLOW_TALL  = 300.0f;
constexpr float GLOW_ALPHA = 0.27f;

std::string lastOpened(const fs::path& root) {
    std::error_code ec;
    const auto stamp = fs::last_write_time(EditorSettings::pathFor(root), ec);
    if (ec) return {};

    const auto age     = fs::file_time_type::clock::now() - stamp;
    const auto minutes = std::chrono::duration_cast<std::chrono::minutes>(age).count();
    if (minutes < 1)   return "just now";
    if (minutes < 60)  return std::to_string(minutes) + (minutes == 1 ? " minute ago" : " minutes ago");

    const auto hours = minutes / 60;
    if (hours < 24)    return std::to_string(hours) + (hours == 1 ? " hour ago" : " hours ago");

    const auto days = hours / 24;
    if (days == 1)     return "yesterday";
    if (days < 30)     return std::to_string(days) + " days ago";

    // A month counts as 30 days here, so a test for less than 12 months would let "0 years ago" through.
    if (days < 365) {
        const auto months = days / 30;
        return std::to_string(months) + (months == 1 ? " month ago" : " months ago");
    }
    const auto years = days / 365;
    return std::to_string(years) + (years == 1 ? " year ago" : " years ago");
}

Project readProject(const fs::path& root) {
    Project project = loadProject(root).value_or(Project{});
    if (project.name.empty()) project.name = root.filename().string();
    return project;
}

std::string iconOf(const fs::path& root, const Project& project) {
    return project.icon.empty() ? std::string() : Roots::resolveProjectPath(root, project.icon).string();
}

std::string aboutExample(const fs::path& root) {
    std::ifstream file(root / "README.md");
    for (std::string line; std::getline(file, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && line[0] != '#') return line;
    }
    return {};
}

bool iconThere(const std::string& icon) {
    std::error_code ec;
    return !icon.empty() && fs::is_regular_file(icon, ec);
}

std::vector<std::string> galleryOrder(const fs::path& dir) {
    std::vector<std::string> order;
    std::ifstream file(dir / StartScreen::GALLERY);
    for (std::string line; std::getline(file, line);) {
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.pop_back();
        if (!line.empty()) order.push_back(line);
    }
    return order;
}

void drawLetterTile(ImDrawList* dl, ImVec2 min, ImVec2 size, float rounding, const std::string& name) {
    const ImVec2 max(min.x + size.x, min.y + size.y);
    dl->AddRectFilled(min, max, ImGui::GetColorU32(EditorStyle::RAISED), rounding);
    dl->AddRect(min, max, ImGui::GetColorU32(EditorStyle::HAIRLINE), rounding);

    const auto first = std::find_if(name.begin(), name.end(), [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) != 0;
    });
    const char letter[2] = {
        first == name.end() ? '?' : static_cast<char>(std::toupper(static_cast<unsigned char>(*first))),
        '\0'
    };
    const float  height = std::min(size.x, size.y) * 0.4f;
    const ImVec2 extent = ImGui::GetFont()->CalcTextSizeA(height, FLT_MAX, 0.0f, letter);
    dl->AddText(
        ImGui::GetFont(),
        height,
        ImVec2(min.x + (size.x - extent.x) * 0.5f, min.y + (size.y - extent.y) * 0.5f),
        ImGui::GetColorU32(EditorStyle::TEXT_SECONDARY),
        letter
    );
}

float drawBadge(ImDrawList* dl, float right, float centerY, const char* text, const ImVec4& color) {
    const ImVec2 size = ImGui::CalcTextSize(text);
    const float padX  = px(BADGE_PAD);
    const float h     = size.y + px(BADGE_RISE) * 2.0f;
    const ImVec2 min(right - size.x - padX * 2.0f, centerY - h * 0.5f);
    const ImU32 tint = ImGui::GetColorU32(EditorStyle::faded(color, BADGE_TINT));
    dl->AddRectFilled(min, ImVec2(right, min.y + h), tint, h * 0.5f);
    dl->AddText(ImVec2(min.x + padX, min.y + px(BADGE_RISE)), ImGui::GetColorU32(color), text);
    return size.x + padX * 2.0f;
}

void sectionHead(const char* title, const char* count) {
    ImGui::AlignTextToFramePadding();
    sectionLabel(title);
    if (count) {
        ImGui::SameLine(0.0f, px(EditorStyle::PAD));
        EditorStyle::pushCaptionFont();
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(EditorStyle::TEXT_SECONDARY, "%s", count);
        ImGui::PopFont();
    }
}

void atLineEnd(float width) {
    const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    ImGui::SameLine();
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), right - width));
}

void sectionRule() {
    const ImVec2 at    = ImGui::GetCursorScreenPos();
    const float  wide  = ImGui::GetContentRegionAvail().x;
    const ImU32  color = ImGui::GetColorU32(EditorStyle::HAIRLINE);
    ImGui::GetWindowDrawList()->AddLine(ImVec2(at.x, at.y + 0.5f), ImVec2(at.x + wide, at.y + 0.5f), color);
    ImGui::Dummy(ImVec2(0.0f, px(SECTION_GAP)));
}

} // namespace

StartScreen::StartScreen(std::filesystem::path examples)
    : m_examplesFolder(std::move(examples))
{}

void StartScreen::drawIcon(EditorRenderHooks& hooks, const Entry& entry, ImVec2 min, float side) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float round = std::floor(side * ICON_ROUND);
    const GpuTextureId shown = entry.iconThere ? hooks.chromeImage(entry.icon) : 0;
    if (!shown) {
        drawLetterTile(dl, min, ImVec2(side, side), round, entry.name);
        return;
    }
    const ImVec2 max(min.x + side, min.y + side);
    addPicture(dl, shown, {min, max, round}, EditorStyle::WHITE_U32);
}

void StartScreen::syncRecent(const std::vector<std::string>& roots) {
    if (roots == m_recentRoots) return;

    m_recentRoots = roots;
    m_seenAt      = -1.0;
    m_recent.clear();
    m_recent.reserve(roots.size());
    for (const std::string& root : roots) {
        const Project project = readProject(root);
        m_recent.push_back({
            root,
            project.name,
            {},
            project.engineVersion,
            iconOf(root, project),
            false,
            false,
            {}
        });
    }
}

void StartScreen::scanExamples() {
    if (m_examplesScanned) return;
    m_examplesScanned = true;

    std::error_code ec;
    if (!fs::is_directory(m_examplesFolder, ec)) return;

    const auto folders = listFolders(m_examplesFolder, Walk::Folder);
    for (const fs::path& root : folders.value_or(std::vector<fs::path>{})) {
        if (!isProjectRoot(root)) continue;
        const Project     project = readProject(root);
        const std::string icon    = iconOf(root, project);
        m_examples.push_back({
            root.string(),
            project.name,
            aboutExample(root),
            project.engineVersion,
            icon,
            iconThere(icon),
            false,
            {}
        });
    }
    // The examples that GALLERY names come first, in its order.
    const std::vector<std::string> order = galleryOrder(m_examplesFolder);
    const auto rank = [&](const Entry& entry) {
        const std::string folder = fs::path(entry.root).filename().string();
        return static_cast<size_t>(std::find(order.begin(), order.end(), folder) - order.begin());
    };
    std::sort(m_examples.begin(), m_examples.end(), [&](const Entry& a, const Entry& b) {
        const size_t ra = rank(a);
        const size_t rb = rank(b);
        return ra != rb ? ra < rb : a.name < b.name;
    });
}

void StartScreen::draw(EditorContext& ec) {
    syncRecent(ec.state.person.recentProjects);
    lookAtRecent();
    scanExamples();
    drawBackdrop();
    // In a child window, because the root window has no decoration and so no scrollbar.
    if (ImGui::BeginChild(
        "##start",
        ImVec2(0.0f, 0.0f),
        ImGuiChildFlags_None,
        ImGuiWindowFlags_NoBackground
    )) {
        drawHub(ec);
    }
    ImGui::EndChild();
}

void StartScreen::lookAtRecent() {
    if (ImGui::GetTime() - m_seenAt < EditorCook::LOOK_INTERVAL && m_seenAt >= 0.0) return;
    m_seenAt = ImGui::GetTime();
    for (Entry& entry : m_recent) {
        entry.missing = !isProjectRoot(entry.root);
        const std::string opened = entry.missing ? std::string() : lastOpened(entry.root);

        entry.opened    = opened.empty() ? opened : "Opened " + opened;
        entry.iconThere = !entry.missing && iconThere(entry.icon);
    }
}

void StartScreen::drawBackdrop() {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const ImVec2 corner(viewport->Pos.x + viewport->Size.x, viewport->Pos.y + viewport->Size.y);
    const ImVec2 top(viewport->Pos.x + viewport->Size.x * 0.5f, viewport->Pos.y);
    ImDrawList* back = ImGui::GetBackgroundDrawList();
    back->AddRectFilled(viewport->Pos, corner, ImGui::GetColorU32(EditorStyle::GAP));
    const ImVec4 ember = EditorStyle::faded(EditorStyle::ACCENT, GLOW_ALPHA);
    glow(back, top, ImVec2(px(GLOW_WIDE), px(GLOW_TALL)), ember);
}

void StartScreen::drawHub(EditorContext& ec) {
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const ImVec2 panel = hubSize(avail, m_pageHeight);
    ImGui::SetCursorPos(ImVec2((avail.x - panel.x) * 0.5f, (avail.y - panel.y) * 0.45f));

    // ImGui skips a window that begins with zero alpha, so a panel hidden until its height is known would never measure its page.
    ImGui::PushStyleColor(ImGuiCol_ChildBg, EditorStyle::PANEL);
    ImGui::PushStyleColor(ImGuiCol_Border, EditorStyle::HAIRLINE);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, px(EditorStyle::RADIUS_ISLAND));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(HUB_PAD), px(HUB_PAD)));
    const ImGuiChildFlags islandFlags = ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding;
    const bool island = ImGui::BeginChild("##hub", panel, islandFlags, ImGuiWindowFlags_None);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);

    if (island) {
        drawHeader(ec);
        ImGui::Dummy(ImVec2(0.0f, px(SECTION_GAP)));
        drawExamples(ec);
        ImGui::Dummy(ImVec2(0.0f, px(SECTION_GAP)));
        sectionRule();
        const float unshown = drawProjects(ec);
        // Rounded up, so that a page that fits gets no scrollbar.
        const float drawn = ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y;
        m_pageHeight = std::ceil(drawn + unshown + px(HUB_PAD));
    }
    ImGui::EndChild();
}

ImVec2 StartScreen::hubSize(ImVec2 room, float page) {
    const float wide = std::max(px(HUB_LEAST), std::min(px(HUB_WIDE), room.x - px(HUB_MARGIN) * 2.0f));
    const float most = std::max(px(HUB_LEAST_TALL), std::min(px(HUB_TALL), room.y - px(HUB_MARGIN) * 3.0f));
    const float tall = page > 0.0f ? std::min(page, most) : most;
    return ImVec2(std::min(room.x - px(HUB_EDGE) * 2.0f, wide), std::min(room.y - px(HUB_EDGE) * 2.0f, tall));
}

void StartScreen::drawHeader(EditorContext& ec) {
    const float top  = ImGui::GetCursorPosY();
    const float side = ImGui::GetTextLineHeight() * 2.6f;

    if (drawEngineMark(ec.hooks, side)) ImGui::SameLine(0.0f, px(EditorStyle::GUTTER));

    ImGui::BeginGroup();
    EditorStyle::pushTitleFont();
    ImGui::TextUnformatted(VKM_ENGINE_NAME);
    ImGui::PopFont();
    EditorStyle::pushCaptionFont();
    ImGui::TextColored(EditorStyle::TEXT_SECONDARY, "Version %s", VKM_ENGINE_VERSION);
    ImGui::PopFont();
    ImGui::EndGroup();

    const float button = std::max(buttonWidth("Open..."), buttonWidth("New Project"));
    const float gap    = ImGui::GetStyle().ItemSpacing.x;
    const float y      = top + std::floor((side - ImGui::GetFrameHeight()) * 0.5f);
    atLineEnd(button * 2.0f + gap);
    ImGui::SetCursorPosY(y);
    if (actionButton("Open...", ButtonRole::Plain, button)) runCommand(ec, EditorCommand::OpenProject);
    // SameLine would put the second button on the header's first line.
    ImGui::SameLine();
    ImGui::SetCursorPosY(y);
    if (actionButton("New Project", ButtonRole::Confirm, button)) runCommand(ec, EditorCommand::NewProject);
    ImGui::SetCursorPosY(top + side);
}

float StartScreen::rowHeight() {
    return px(ROW_ICON) + px(EditorStyle::ROW_INSET) * 2.0f;
}

bool StartScreen::drawRow(
    EditorRenderHooks& hooks,
    const Entry& entry,
    const char* invite,
    const RowMenu& menu
) {
    const float inset = px(EditorStyle::ROW_INSET);
    const float side  = px(ROW_ICON);
    const float rowH  = rowHeight();
    const float menuW = menu ? ImGui::GetFrameHeight() : 0.0f;

    ImGui::PushID(entry.root.c_str());
    const ImVec2 at    = ImGui::GetCursorScreenPos();
    const float wide   = ImGui::GetContentRegionAvail().x;
    const bool clicked = rowPill("##entry", wide, false, rowH);
    const bool hot     = ImGui::IsItemHovered();
    if (menu && ImGui::BeginPopupContextItem("##row")) {
        menu();
        ImGui::EndPopup();
    }

    const float midY  = at.y + rowH * 0.5f;
    const float right = at.x + wide - inset;
    if (menu) {
        ImGui::SameLine();
        ImGui::SetCursorScreenPos(ImVec2(right - menuW, midY - menuW * 0.5f));
        menuButton("##row", menuW);
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    drawIcon(hooks, entry, ImVec2(at.x + inset, at.y + inset), side);
    const float notesEnd = right - (menu ? menuW + px(EditorStyle::GUTTER) : 0.0f);
    const float textEnd  = drawRowNotes(dl, entry, hot ? invite : nullptr, notesEnd, midY);
    drawRowText(dl, entry, at.x + inset + side + px(EditorStyle::GUTTER), textEnd, midY);
    ImGui::PopID();
    return clicked && !entry.missing;
}

float StartScreen::drawRowNotes(
    ImDrawList* dl,
    const Entry& entry,
    const char* invite,
    float end,
    float midY
) {
    if (entry.missing) {
        end -= drawBadge(dl, end, midY, "Not found", EditorStyle::DANGER) + px(EditorStyle::GUTTER);
    } else if (!compatibleEngine(entry.engineVersion)) {
        const std::string made = "Made for " + entry.engineVersion;
        end -= drawBadge(dl, end, midY, made.c_str(), EditorStyle::WARNING) + px(EditorStyle::GUTTER);
    }
    const std::string note = invite ? std::string(invite) : entry.opened;
    if (note.empty()) return end;
    EditorStyle::pushCaptionFont();
    const ImVec2 size = ImGui::CalcTextSize(note.c_str());
    const ImVec2 noteAt(end - size.x, midY - size.y * 0.5f);
    dl->AddText(noteAt, ImGui::GetColorU32(EditorStyle::TEXT_LABEL), note.c_str());
    ImGui::PopFont();
    return end - (size.x + px(EditorStyle::GUTTER));
}

void StartScreen::drawRowText(ImDrawList* dl, const Entry& entry, float textX, float end, float midY) {
    const float textW = end - textX;
    const float lineH = ImGui::GetTextLineHeight();
    EditorStyle::pushCaptionFont();
    const float underH = ImGui::GetTextLineHeight();
    ImGui::PopFont();
    const float nameY = midY - (lineH + underH) * 0.5f;
    const ImVec4& nameInk = entry.missing ? EditorStyle::TEXT_SECONDARY : EditorStyle::TEXT_NAME;
    const std::string name = elidedLine(entry.name.c_str(), textW);
    dl->AddText(ImVec2(textX, nameY), ImGui::GetColorU32(nameInk), name.c_str());
    EditorStyle::pushCaptionFont();
    const std::string under = entry.description.empty() ? elidedLine(entry.root.c_str(), textW)
                                                        : sentenceLine(entry.description, textW);
    dl->AddText(ImVec2(textX, nameY + lineH), ImGui::GetColorU32(EditorStyle::TEXT_SECONDARY), under.c_str());
    ImGui::PopFont();
}

void StartScreen::drawExamples(EditorContext& ec) {
    sectionHead("Start from an example", nullptr);
    const char* what = "Each makes a project of your own from a copy";
    EditorStyle::pushCaptionFont();
    atLineEnd(ImGui::CalcTextSize(what).x);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(EditorStyle::TEXT_SECONDARY, "%s", what);
    ImGui::PopFont();
    if (m_examples.empty()) {
        ImGui::TextDisabled("This engine ships no examples.");
        return;
    }
    ImGui::Spacing();
    for (const Entry& entry : m_examples) {
        const bool chosen = drawRow(ec.hooks, entry, "New project from this", {});
        if (chosen) ec.state.shell.requests.post(NewProject{entry.root});
    }
}

float StartScreen::drawProjects(EditorContext& ec) {
    char count[24];
    std::snprintf(count, sizeof(count), "%zu", m_recent.size());
    sectionHead("Your projects", m_recent.empty() ? nullptr : count);

    const float gap  = ImGui::GetStyle().ItemSpacing.y;
    const float step = rowHeight() + gap;

    const ImGuiWindowFlags plain = ImGuiWindowFlags_NoBackground;
    if (m_recent.empty()) {
        ImGui::BeginChild("##none", ImVec2(0.0f, step * EMPTY_ROWS - gap), ImGuiChildFlags_None, plain);
        emptyStateHeading(
            EditorIcon::Folder,
            "No projects yet",
            "New Project makes one, or start from an example above.",
            0
        );
        ImGui::EndChild();
        return 0.0f;
    }
    atLineEnd(px(SEARCH_WIDE));
    searchField("##filter", m_filter, sizeof(m_filter), px(SEARCH_WIDE), "Search projects");
    ImGui::Spacing();

    // All projects are counted, so that the panel keeps its size during a search.
    const float every = step * static_cast<float>(m_recent.size()) - gap;
    const float fit   = std::max(1.0f, std::floor((ImGui::GetContentRegionAvail().y + gap + 0.5f) / step));
    const float tall  = std::min(every, fit * step - gap);
    ImGui::BeginChild("##projects", ImVec2(0.0f, tall), ImGuiChildFlags_None, plain);
    drawProjectRows(ec);
    ImGui::EndChild();
    return every - tall;
}

void StartScreen::drawProjectRows(EditorContext& ec) {
    EditorState& state = ec.state;
    // Those whose folder is gone come last, dimmed, until they are removed.
    int shown = 0;
    for (const bool wantMissing : {false, true}) {
        for (const Entry& entry : m_recent) {
            const bool missing = entry.missing;
            if (missing != wantMissing) continue;
            const bool matches = matchesFilter(entry.name.c_str(), m_filter)
                || matchesFilter(entry.root.c_str(), m_filter);
            if (!matches) continue;
            ++shown;

            const auto menu = [&] {
                if (ImGui::MenuItem("Open", nullptr, false, !missing)) {
                    state.shell.changes.request(WorldChange::OpenProject, entry.root);
                }
                if (ImGui::MenuItem("Copy Path")) ImGui::SetClipboardText(entry.root.c_str());
                if (ImGui::MenuItem("Remove from List")) {
                    auto& list = state.person.recentProjects;
                    list.erase(std::remove(list.begin(), list.end(), entry.root), list.end());
                }
            };
            const bool open = drawRow(ec.hooks, entry, nullptr, menu);
            if (open) state.shell.changes.request(WorldChange::OpenProject, entry.root);
        }
    }
    if (shown == 0) ImGui::TextDisabled("No project matches \"%s\".", m_filter);
}

} // namespace Vkm::Engine
