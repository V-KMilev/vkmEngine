// The asset window, through ImGui without a window.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include "asset_editors/asset_editor.h"
#include "asset_editors/asset_editors.h"
#include "asset_editors/material_editor.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/engine_assets.h"
#include "io/asset/material_file.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "system/async_loader/async_loader_system.h"

#include "editor/desk.h"
#include "harness/art.h"
#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/projects.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

size_t assetWindowsShown() {
    size_t shown = 0;
    for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
        const bool own   = !(window->Flags & ImGuiWindowFlags_ChildWindow);
        const bool asset = std::string(window->Name).find(AssetEditors::WINDOW) != std::string::npos;
        if (own && asset && window->Active) ++shown;
    }
    return shown;
}

StorageIndex shownKey(const AssetEditors& windows) {
    return windows.shown() ? windows.shown()->key() : StorageIndex{};
}

} // namespace

TEST("an asset opened again shows its tab in the one window, which comes forward, and a tab goes with its asset, every tab with its graph") {
    Bench bench;
    Desk& desk = bench.desk;
    Pointer pointer;
    AssetEditors windows;
    bool focusOther = false;
    bool forward    = false;  // When a tab opened, bring the window forward at the next draw, as EditorSystem::drawPanels does.
    // Another editor window beside it, which takes the keyboard when asked to.
    const auto draw = [&] {
        for (int frame = 0; frame < 2; ++frame) {
            pointer.frame([&] {
                if (focusOther) ImGui::SetNextWindowFocus();
                ImGui::Begin("Other");
                ImGui::End();
                focusOther = false;
                windows.draw(desk.ec, forward);
                forward = false;
            });
        }
    };
    // Whether the asset window has the keyboard focus.
    const auto inFront = [] {
        const ImGuiWindow* focused = ImGui::GetCurrentContext()->NavWindow;
        if (!focused) return false;
        return std::string(focused->RootWindow->Name).find(AssetEditors::WINDOW) != std::string::npos;
    };

    const MeshHandle box  = desk.resources().add(engineShape(EngineShapes::CUBE), "Box");
    const MeshHandle ball = desk.resources().add(engineShape(EngineShapes::SPHERE), "Ball");
    windows.open(AssetType::Mesh, box.key, desk.resources());
    forward = windows.open(AssetType::Mesh, ball.key, desk.resources());
    draw();
    CHECK(assetWindowsShown() == 1u);
    CHECK(windows.tabs() == 2u);
    CHECK(shownKey(windows) == ball.key);
    CHECK(inFront());

    focusOther = true;
    draw();
    CHECK(!inFront());
    forward = windows.open(AssetType::Mesh, box.key, desk.resources());
    draw();
    CHECK(windows.tabs() == 2u);
    CHECK(shownKey(windows) == box.key);
    CHECK(inFront());

    desk.resources().remove(box);
    draw();
    CHECK(windows.tabs() == 1u);
    CHECK(shownKey(windows) == ball.key);
    CHECK(assetWindowsShown() == 1u);
}

TEST("a material's window shows a map its file named that nothing serves, and the lobe holding one") {
    Bench bench;
    Desk& desk = bench.desk;
    MaterialAsset leaky;
    leaky.metallicRoughnessTexture.missingName = "maps/gone_orm.png";
    leaky.transmissionTexture.missingName      = "maps/gone_mask.png";
    const MaterialHandle material = desk.resources().add(std::move(leaky), "assets/materials/leaky.material");

    Pointer pointer;
    Pointer::aimAt(desk.ec);
    MaterialEditor window(material.key);
    std::string shown;
    for (int frame = 0; frame < 2; ++frame) {
        pointer.frame([&] {
            ImGui::LogToBuffer();
            window.draw(desk.ec);
            shown = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
        });
    }
    CHECK(shown.find("maps/gone_orm.png (not found)") != std::string::npos);
    CHECK(shown.find("maps/gone_mask.png (not found)") != std::string::npos);
}

TEST("a material retyped in its window to test its alpha reads its albedo again as a cut-out, and as blended once retyped back") {
    Bench bench;
    Desk& desk = bench.desk;
    ResourceManager& resources = desk.resources();
    const std::filesystem::path root = openCookingProject();
    writeImage(root / "assets/leaves.png", 8, 8, 4, std::vector<uint8_t>(8 * 8 * 4, 200));
    MaterialAsset hedge;
    hedge.albedoTexture = loadTexture("assets/leaves.png", TextureUse{}, resources);
    const MaterialHandle material = resources.add(std::move(hedge), "assets/hedge.material");
    REQUIRE(awaitAsyncLoads(resources));
    const auto albedoUse = [&] { return resources.get(resources.get(material).albedoTexture).use(); };

    Pointer pointer;
    Pointer::aimAt(desk.ec);
    MaterialEditor window(material.key);
    ImGuiID type = 0;
    const auto draw = [&] {
        pointer.frame([&] {
            window.draw(desk.ec);
            ImGui::BeginChild("##details");
            ImGui::PushID("Surface");
            ImGui::PushID("type");
            type = ImGui::GetID("##v");
            ImGui::PopID();
            ImGui::PopID();
            ImGui::EndChild();
        });
    };
    const auto retype = [&](const char* name) {
        ImGui::ActivateItemByID(type);
        draw();
        ImGuiWindow* list = ImGui::FindWindowByName("##Combo_00");
        REQUIRE(list != nullptr);
        ImGui::ActivateItemByID(list->GetID(name));
        draw();
        REQUIRE(awaitAsyncLoads(resources));
    };
    draw();
    draw();
    CHECK(albedoUse() == TextureUse{});

    retype("Alpha Mask");
    REQUIRE(resources.get(material).type == MaterialType::AlphaMask);
    CHECK(albedoUse() == (TextureUse{TextureUsage::Color, {}, TextureAlpha::CutOut}));
    CHECK(resources.get(resources.get(material).albedoTexture).name() == "assets/leaves.png");

    retype("Transparent");
    REQUIRE(resources.get(material).type == MaterialType::Transparent);
    CHECK(albedoUse() == TextureUse{});
}
