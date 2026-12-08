// The start screen as a person uses it.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include "chrome/start_screen.h"
#include "io/project/project.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

class AskedPictures : public NoPreviews {
    public:
        AskedPictures() = default;
        ~AskedPictures() override = default;

        AskedPictures(const AskedPictures& other) = delete;
        AskedPictures& operator=(const AskedPictures& other) = delete;

        AskedPictures(AskedPictures && other) = delete;
        AskedPictures& operator=(AskedPictures && other) = delete;

    public:
        GpuTextureId chromeImage(const std::string& path) override {
            if (std::find(m_asked.begin(), m_asked.end(), path) == m_asked.end()) m_asked.push_back(path);
            return 1;
        }

        const std::vector<std::string>& asked() const { return m_asked; }

    private:
        std::vector<std::string> m_asked;
};

constexpr const char* PROJECT_ICON = "assets/icon.png";  ///< Root-relative, as project.json stores it.

void makeProject(const std::filesystem::path& root, bool icon) {
    const std::string named = std::string(R"({"icon": ")") + PROJECT_ICON + R"("})";
    writeText(root / Project::FILE, icon ? named : std::string("{}"));
    if (icon) writeText(root / PROJECT_ICON, "");
}

ImGuiWindow* childOf(ImGuiWindow* parent, const char* name) {
    if (parent == nullptr) return nullptr;
    char full[512];
    std::snprintf(full, sizeof(full), "%s/%s_%08X", parent->Name, name, parent->GetID(name));
    ImGuiWindow* child = ImGui::FindWindowByName(full);
    return child != nullptr && child->Active ? child : nullptr;
}

struct Island {
    ImGuiWindow* start = nullptr;
    ImGuiWindow* hub   = nullptr;
};

Island drawnOn1080(StartScreen& screen, EditorContext& ec, Pointer& pointer) {
    ImGui::GetIO().DisplaySize = ImVec2(1920.0f, 1080.0f);
    for (int frame = 0; frame < 3; ++frame) pointer.frame([&] { screen.draw(ec); });
    Island island;
    island.start = childOf(ImGui::FindWindowByName("Viewport"), "##start");
    island.hub   = childOf(island.start, "##hub");
    return island;
}

size_t placeOf(const std::vector<std::string>& list, const std::filesystem::path& path) {
    const auto same = [&](const std::string& asked) {
        return std::filesystem::path(asked).lexically_normal() == path.lexically_normal();
    };
    return static_cast<size_t>(std::find_if(list.begin(), list.end(), same) - list.begin());
}

} // namespace

TEST("the start screen's island is its full width on a wide window, its floor on a small one, as tall as its page up to its full height, never past the window") {
    Pointer pointer;
    CHECK(StartScreen::hubSize(ImVec2(1920.0f, 1040.0f), 0.0f).x == 1240.0f);
    CHECK(StartScreen::hubSize(ImVec2(1920.0f, 1040.0f), 0.0f).y == 880.0f);
    CHECK(StartScreen::hubSize(ImVec2(1920.0f, 1040.0f), 600.0f).y == 600.0f);
    CHECK(StartScreen::hubSize(ImVec2(1920.0f, 1040.0f), 2000.0f).y == 880.0f);
    CHECK(StartScreen::hubSize(ImVec2(900.0f, 560.0f), 0.0f).x == 836.0f);
    CHECK(StartScreen::hubSize(ImVec2(620.0f, 400.0f), 0.0f).x == 560.0f);
    CHECK(StartScreen::hubSize(ImVec2(500.0f, 300.0f), 0.0f).x == 484.0f);
    CHECK(StartScreen::hubSize(ImVec2(500.0f, 300.0f), 600.0f).y == 284.0f);
}

TEST("with no projects yet the island holds its page and no bare panel, the list saying so as an empty panel does") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.person.recentProjects.clear();
    Pointer pointer;
    StartScreen screen;
    const Island island = drawnOn1080(screen, desk.ec, pointer);
    REQUIRE(island.hub != nullptr);

    CHECK(childOf(island.hub, "##none") != nullptr);
    const float held = island.hub->ContentSize.y + island.hub->WindowPadding.y * 2.0f;
    CHECK(std::abs(island.hub->Size.y - held) <= 1.5f);
    CHECK(island.hub->Size.y < StartScreen::hubSize(island.start->Size, 0.0f).y);
    CHECK(island.hub->ScrollMax.y < 1.0f);
}

TEST("past the island's full height the projects scroll inside it, whole rows down to its padding") {
    const std::filesystem::path scratchRoot = openProject("open") / "..";
    Bench bench;
    Desk& desk = bench.desk;
    constexpr int MANY = 30;
    desk.state.person.recentProjects.clear();
    for (int i = 0; i < MANY; ++i) {
        const std::filesystem::path root = scratchRoot / ("many_" + std::to_string(i));
        makeProject(root, false);
        desk.state.person.recentProjects.push_back(root.string());
    }
    Pointer pointer;
    StartScreen screen;
    const Island island     = drawnOn1080(screen, desk.ec, pointer);
    const ImGuiWindow* list = childOf(island.hub, "##projects");
    REQUIRE(list != nullptr);

    CHECK(island.hub->Size.y == StartScreen::hubSize(island.start->Size, 0.0f).y);
    CHECK(island.hub->ScrollMax.y < 1.0f);
    CHECK(list->ScrollMax.y > 0.0f);
    // The list ends above the island's padding, at the end of a row.
    const float foot = island.hub->Pos.y + island.hub->Size.y - island.hub->WindowPadding.y;
    CHECK(list->Pos.y + list->Size.y <= foot + 0.5f);
    const float gap  = ImGui::GetStyle().ItemSpacing.y;
    const float step = (list->ContentSize.y + gap) / static_cast<float>(MANY);
    const float rows = (list->Size.y + gap) / step;
    CHECK(std::abs(rows - std::round(rows)) < 0.05f);
}

TEST("a project is shown by the icon its project.json names, its letter when it names none, and the examples by theirs, in the gallery's order") {
    const std::filesystem::path scratchRoot = openProject("open") / "..";
    const std::filesystem::path iconic      = scratchRoot / "iconic";
    const std::filesystem::path bare        = scratchRoot / "bare";
    makeProject(iconic, true);
    makeProject(bare, false);

    Bench bench;
    Desk& desk = bench.desk;
    desk.state.person.recentProjects = {iconic.string(), bare.string()};
    AskedPictures hooks;
    EditorContext ec{
        {
            desk.ec.frame,
            desk.state,
            desk.ec.cameraController,
            hooks,
            desk.ec.audioSystem,
            desk.session,
            desk.play
        },
        desk.ec.renderSystem,
        desk.previews,
        desk.assetUsers
    };
    Pointer pointer;
    // A gallery file that lists two of the three examples, the later name first.
    const std::filesystem::path gallery = scratchRoot / "gallery";
    for (const char* example : {"anchor", "beacon", "cove"}) makeProject(gallery / example, true);
    writeText(gallery / StartScreen::GALLERY, "cove\nbeacon\n");
    StartScreen screen(gallery);
    pointer.frame([&] { screen.draw(ec); });

    const std::vector<std::string>& asked = hooks.asked();
    CHECK(placeOf(asked, iconic / PROJECT_ICON) < asked.size());
    for (const std::string& path : asked) CHECK(path.find("bare") == std::string::npos);

    // The listed ones come first, in the gallery's order, then the rest.
    const size_t cove   = placeOf(asked, gallery / "cove" / PROJECT_ICON);
    const size_t beacon = placeOf(asked, gallery / "beacon" / PROJECT_ICON);
    const size_t anchor = placeOf(asked, gallery / "anchor" / PROJECT_ICON);
    CHECK(cove < beacon);
    CHECK(beacon < anchor);
    CHECK(anchor < asked.size());
}

TEST("a click on an example's row asks for a new project made from it") {
    openProject();
    const std::filesystem::path example = scratch() / "gallery" / "cove";
    makeProject(example, false);
    Bench bench;
    Desk& desk = bench.desk;
    Pointer pointer;
    StartScreen screen(example.parent_path());

    // The id of the row's pill (rowPill), under the example's folder, inside the page and the island.
    ImGuiID row = 0;
    pointer.frame([&] {
        screen.draw(desk.ec);
        ImGui::BeginChild("##start");
        ImGui::BeginChild("##hub");
        ImGui::PushID(example.string().c_str());
        ImGui::PushID("##entry");
        row = ImGui::GetID("##row");
        ImGui::PopID();
        ImGui::PopID();
        ImGui::EndChild();
        ImGui::EndChild();
    });
    ImGui::ActivateItemByID(row);
    pointer.frame([&] { screen.draw(desk.ec); });
    pointer.frame([&] { screen.draw(desk.ec); });

    const std::optional<NewProject> asked = desk.state.shell.requests.consume<NewProject>();
    REQUIRE(asked);
    CHECK(asked->from == example.string());
}
