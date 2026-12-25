// The workspace's layout, through ImGui without a window.

#include <algorithm>
#include <iterator>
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

TEST("the first layout, and the layout reset, open the right side on the Inspector, Terrain and Render Settings docked behind it, and the bottom on the Assets") {
    Pointer pointer;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    const char* const panels[] = {
        HIERARCHY_WINDOW,
        TERRAIN_WINDOW,
        RENDER_SETTINGS_WINDOW,
        INSPECTOR_WINDOW,
        CONSOLE_WINDOW,
        ANIMATION_WINDOW,
        ASSETS_WINDOW,
        VIEWPORT_WINDOW,
    };

    // The layout before the dockspace, then each panel. The Inspector and the Assets begin last on their sides, so a front tab is the layout's choice and not the order's.
    std::set<std::string> showing;
    const auto frame = [&](bool reset, const char* forward) {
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
            if (forward && std::string(panel) == forward) ImGui::SetNextWindowFocus();
            if (ImGui::Begin(panel, nullptr, ImGuiWindowFlags_NoFocusOnAppearing)) showing.insert(panel);
            ImGui::End();
        }
        ImGui::Render();
    };
    const auto opensOnInspectorAndAssets = [&] {
        return showing.count(INSPECTOR_WINDOW) == 1 && showing.count(TERRAIN_WINDOW) == 0
            && showing.count(RENDER_SETTINGS_WINDOW) == 0
            && showing.count(ASSETS_WINDOW) == 1 && showing.count(ANIMATION_WINDOW) == 0
            && showing.count(CONSOLE_WINDOW) == 0;
    };

    const auto theRestAreBehind = [&] {
        return std::all_of(std::begin(panels), std::end(panels), [&](const char* panel) {
            return isBehind(panel) == (showing.count(panel) == 0);
        });
    };

    CHECK(!isBehind(TERRAIN_WINDOW));
    for (int i = 0; i < 3; ++i) frame(false, nullptr);
    CHECK(opensOnInspectorAndAssets());
    CHECK(theRestAreBehind());

    frame(false, RENDER_SETTINGS_WINDOW);
    frame(false, nullptr);
    CHECK(showing.count(RENDER_SETTINGS_WINDOW) == 1);
    CHECK(showing.count(INSPECTOR_WINDOW) == 0);
    const ImGuiWindow* render = ImGui::FindWindowByName(RENDER_SETTINGS_WINDOW);
    REQUIRE(render->DockNode);
    CHECK(render->DockNode == ImGui::FindWindowByName(INSPECTOR_WINDOW)->DockNode);

    frame(false, TERRAIN_WINDOW);
    frame(false, CONSOLE_WINDOW);
    frame(false, nullptr);
    CHECK(showing.count(TERRAIN_WINDOW) == 1);
    CHECK(showing.count(CONSOLE_WINDOW) == 1);
    CHECK(theRestAreBehind());
    frame(true, nullptr);
    for (int i = 0; i < 2; ++i) frame(false, nullptr);
    CHECK(opensOnInspectorAndAssets());
}
