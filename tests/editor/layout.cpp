// The workspace's layout, through ImGui without a window.

#include <algorithm>
#include <iterator>
#include <optional>
#include <set>
#include <string>

#include <imgui.h>
#include <imgui_internal.h>

#include "chrome/dock_layout.h"
#include "window_names.h"

#include "editor/desk.h"
#include "harness/check.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("the first layout, and the layout reset, open the right side on the Inspector, with Terrain, Render Settings and the AI Chat behind it, and the bottom on the Assets") {
    std::optional<Pointer> pointer;
    const auto startEditor = [&] {
        pointer.reset();
        pointer.emplace();
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    };
    startEditor();
    const char* const panels[] = {
        HIERARCHY_WINDOW,
        TERRAIN_WINDOW,
        RENDER_SETTINGS_WINDOW,
        CHAT_WINDOW,
        INSPECTOR_WINDOW,
        CONSOLE_WINDOW,
        ANIMATION_WINDOW,
        ASSETS_WINDOW,
        VIEWPORT_WINDOW,
    };

    // The layout before the dockspace, then each panel. The Inspector and the Assets begin last on their sides, so a front tab is the layout's choice and not the order's.
    std::set<std::string> showing;
    const auto frame = [&](bool reset, std::optional<EditorWindow> asked) {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        if (reset) ImGui::SetNextWindowFocus();
        ImGui::Begin("Editor", nullptr, ImGuiWindowFlags_NoDecoration);
        const ImGuiID dockspace = ImGui::GetID("##Workspace");
        if (reset || !hasLayout(dockspace)) buildDefaultLayout(dockspace, Pointer::WIDTH, Pointer::HEIGHT);
        ImGui::DockSpace(dockspace, ImVec2(Pointer::WIDTH, Pointer::HEIGHT));
        ImGui::End();
        showing.clear();
        for (const char* panel : panels) {
            if (ImGui::Begin(panel, nullptr, ImGuiWindowFlags_NoFocusOnAppearing)) showing.insert(panel);
            ImGui::End();
        }
        focusWindows(asked);
        ImGui::Render();
    };
    const auto opensOnInspectorAndAssets = [&] {
        return showing.count(INSPECTOR_WINDOW) == 1 && showing.count(TERRAIN_WINDOW) == 0
            && showing.count(RENDER_SETTINGS_WINDOW) == 0 && showing.count(CHAT_WINDOW) == 0
            && showing.count(ASSETS_WINDOW) == 1 && showing.count(ANIMATION_WINDOW) == 0
            && showing.count(CONSOLE_WINDOW) == 0;
    };

    const auto theRestAreBehind = [&] {
        return std::all_of(std::begin(panels), std::end(panels), [&](const char* panel) {
            return isBehind(panel) == (showing.count(panel) == 0);
        });
    };

    CHECK(!isBehind(TERRAIN_WINDOW));
    for (int i = 0; i < 3; ++i) frame(false, std::nullopt);
    CHECK(opensOnInspectorAndAssets());
    CHECK(theRestAreBehind());

    frame(false, EditorWindow::RenderSettings);
    frame(false, std::nullopt);
    CHECK(showing.count(RENDER_SETTINGS_WINDOW) == 1);
    CHECK(showing.count(INSPECTOR_WINDOW) == 0);
    const ImGuiWindow* render = ImGui::FindWindowByName(RENDER_SETTINGS_WINDOW);
    REQUIRE(render->DockNode);
    CHECK(render->DockNode == ImGui::FindWindowByName(INSPECTOR_WINDOW)->DockNode);

    frame(false, EditorWindow::Terrain);
    frame(false, EditorWindow::Console);
    frame(false, std::nullopt);
    CHECK(showing.count(TERRAIN_WINDOW) == 1);
    CHECK(showing.count(CONSOLE_WINDOW) == 1);
    CHECK(theRestAreBehind());
    frame(true, std::nullopt);
    for (int i = 0; i < 2; ++i) frame(false, std::nullopt);
    CHECK(opensOnInspectorAndAssets());

    // A build that starts by itself asks for the Console in the first frame of all.
    startEditor();
    frame(false, EditorWindow::Console);
    for (int i = 0; i < 3; ++i) frame(false, std::nullopt);
    CHECK(showing.count(CONSOLE_WINDOW) == 1);
    CHECK(showing.count(ASSETS_WINDOW) == 0);
}
