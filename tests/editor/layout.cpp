// The workspace's layout, through ImGui without a window.

#include <algorithm>
#include <iterator>
#include <set>
#include <string>

#include <imgui.h>
#include <imgui_internal.h>

#include "chrome/dock_layout.h"
#include "overlays/overlay_strip.h"
#include "overlays/viewport_toolbar.h"
#include "ui/style/editor_style.h"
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

namespace {

struct Dockspace {
    float laidOutAt = 0.0f;
    float scaledAt  = 0.0f;

    void frame(float width, float height) {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        ImGui::Begin("Editor", nullptr, ImGuiWindowFlags_NoDecoration);
        const ImGuiID dockspace = ImGui::GetID("##Workspace");
        if (!hasLayout(dockspace)) buildDefaultLayout(dockspace, width, height);
        if (width != laidOutAt || EditorStyle::designScale() != scaledAt) {
            fitSides(dockspace, width);
            laidOutAt = width;
            scaledAt  = EditorStyle::designScale();
        }
        ImGui::DockSpace(dockspace, ImVec2(width, height));
        ImGui::End();
        for (const char* panel : {HIERARCHY_WINDOW, VIEWPORT_WINDOW, INSPECTOR_WINDOW, ASSETS_WINDOW}) {
            ImGui::Begin(panel, nullptr, ImGuiWindowFlags_NoFocusOnAppearing);
            ImGui::End();
        }
        ImGui::Render();
    }
};

float widthOf(const char* window) {
    return ImGui::FindWindowByName(window)->Size.x;
}

void dragSide(const char* window, float width) {
    const ImGuiDockNode* node = ImGui::FindWindowByName(window)->DockNode;
    ImGui::DockBuilderSetNodeSize(node->ID, ImVec2(width, node->Size.y));
}

} // namespace

TEST("the first layout's sides are shares of the window between their floors and ceilings, and the view keeps 40% of one 900 wide") {
    for (const float width : {900.0f, 1100.0f, 1920.0f}) {
        Pointer pointer;
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        applyEditorTheme(1.0f);
        Dockspace workspace;
        for (int i = 0; i < 3; ++i) workspace.frame(width, 640.0f);

        CHECK(widthOf(VIEWPORT_WINDOW) >= 0.4f * width);
        CHECK(widthOf(HIERARCHY_WINDOW) >= EditorStyle::px(200.0f));
        CHECK(widthOf(HIERARCHY_WINDOW) <= EditorStyle::px(300.0f));
        CHECK(widthOf(INSPECTOR_WINDOW) >= EditorStyle::px(300.0f));
        CHECK(widthOf(INSPECTOR_WINDOW) <= EditorStyle::px(420.0f));
    }
}

TEST("every docked window fills its node to the pixel, in the first layout and after its sides gave width") {
    for (const float scale : {1.0f, 1.25f}) {
        for (const float width : {1084.0f, 1365.0f, 1921.0f}) {
            Pointer pointer;
            ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
            applyEditorTheme(scale);
            Dockspace workspace;
            for (const float at : {width, width - 201.0f}) {
                for (int i = 0; i < 3; ++i) workspace.frame(at, 691.0f);
                for (const char* panel : {HIERARCHY_WINDOW, VIEWPORT_WINDOW, INSPECTOR_WINDOW, ASSETS_WINDOW}) {
                    const ImGuiWindow* window = ImGui::FindWindowByName(panel);
                    REQUIRE(window->DockNode);
                    CHECK(window->Size.x == window->DockNode->Size.x);
                    CHECK(window->Size.y == window->DockNode->Size.y);
                }
            }
        }
    }
}

TEST("a window narrowed keeps the view 40% of it, the sides giving width down to their floors, and a wider view is left as it is") {
    Pointer pointer;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    applyEditorTheme(1.0f);
    Dockspace workspace;
    for (int i = 0; i < 3; ++i) workspace.frame(1600.0f, 640.0f);

    // The widened sides leave the view 43%.
    dragSide(HIERARCHY_WINDOW, 400.0f);
    dragSide(INSPECTOR_WINDOW, 500.0f);
    for (int i = 0; i < 3; ++i) workspace.frame(1600.0f, 640.0f);
    CHECK(widthOf(HIERARCHY_WINDOW) == 400.0f);
    CHECK(widthOf(INSPECTOR_WINDOW) == 500.0f);

    // Both sides had the same width above their floors, so they give up the same width.
    for (int i = 0; i < 3; ++i) workspace.frame(1000.0f, 640.0f);
    CHECK(widthOf(VIEWPORT_WINDOW) >= 400.0f - 1.0f);
    CHECK(widthOf(HIERARCHY_WINDOW) > 200.0f);
    CHECK(widthOf(INSPECTOR_WINDOW) > 300.0f);
    CHECK_NEAR(400.0f - widthOf(HIERARCHY_WINDOW), 500.0f - widthOf(INSPECTOR_WINDOW), 1.0f);

    // Here the view cannot have 40% without the sides going below their floors. In an even narrower window, ImGui's own minimum width for the view would take from them.
    for (int i = 0; i < 3; ++i) workspace.frame(760.0f, 640.0f);
    CHECK(widthOf(HIERARCHY_WINDOW) == 200.0f);
    CHECK(widthOf(INSPECTOR_WINDOW) == 300.0f);
}

TEST("a larger UI Scale grows the sides to their floors, the view keeping 40%") {
    Pointer pointer;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    applyEditorTheme(1.0f);
    Dockspace workspace;
    for (int i = 0; i < 3; ++i) workspace.frame(1920.0f, 1000.0f);
    REQUIRE(widthOf(INSPECTOR_WINDOW) < 600.0f);

    // At a UI Scale of 2 the floors are twice as wide, and both sides were narrower than that.
    ImGui::GetStyle().FontScaleMain = 2.0f;
    for (int i = 0; i < 3; ++i) workspace.frame(1920.0f, 1000.0f);
    CHECK(widthOf(HIERARCHY_WINDOW) == EditorStyle::px(200.0f));
    CHECK(widthOf(INSPECTOR_WINDOW) == EditorStyle::px(300.0f));
    CHECK(widthOf(VIEWPORT_WINDOW) >= 0.4f * 1920.0f);
}

TEST("the tool strip and the view bar stand as two columns alike, at the view's two edges, their tops level") {
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.project.open = true;
    Pointer pointer;
    applyEditorTheme(1.0f);
    ViewportToolbar toolbar;
    // Finds a column's window by the id its strip gives it.
    const auto column = [](const char* id) -> const ImGuiWindow* {
        for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
            if (std::string(window->Name).find(id) != std::string::npos) return window;
        }
        return nullptr;
    };
    // A column takes its height, and its contents take their width, from the frame before.
    for (int i = 0; i < 2; ++i) {
        pointer.frame([&] {
            toolbar.draw(desk.ec);
            toolbar.drawViewBar(desk.ec);
        });
    }
    const ImGuiWindow* tools = column("##ViewportTools");
    const ImGuiWindow* view  = column("##ViewportViewBar");
    REQUIRE(tools != nullptr);
    REQUIRE(view != nullptr);
    CHECK(tools->Size.x == OverlayStrip::columnWidth());
    CHECK(view->Size.x == tools->Size.x);
    CHECK(view->ContentSize.x == OverlayStrip::button());
    CHECK(tools->ContentSize.x == view->ContentSize.x);
    // A button has as much room at its right as at its left.
    CHECK(tools->WorkRect.GetWidth() == OverlayStrip::button());
    CHECK(tools->Pos.x == OverlayStrip::inset());
    CHECK(Pointer::WIDTH - (view->Pos.x + view->Size.x) == tools->Pos.x);
    CHECK(view->Pos.y == tools->Pos.y);
    CHECK(view->Pos.y + view->Size.y == ViewportToolbar::viewBarBottom());
}
