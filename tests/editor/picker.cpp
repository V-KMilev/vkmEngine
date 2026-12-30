// The file picker: the project's files, a walk of the disk, and tiles with pictures.

#include <algorithm>
#include <deque>
#include <filesystem>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include "resource/asset/material_asset.h"
#include "resource/resource_manager.h"
#include "ui/asset/asset_combo.h"
#include "ui/file_picker.h"
#include "ui/widgets/surfaces.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr const char* TITLE = "Pick";

FilePicker::Options optionsIn(const std::filesystem::path& root) {
    FilePicker::Options options;
    options.title      = TITLE;
    options.root       = root;
    options.extensions = {".png"};
    return options;
}

struct Picking {
    Pointer                  pointer;
    FilePicker               picker;
    std::vector<std::string> picks;

    explicit Picking(const FilePicker::Options& options) { open(options); }

    std::string open(const FilePicker::Options& options) {
        picks.clear();
        picker.open(options);
        // The search field takes the keyboard in the frame after the popup appears, which would replace an item activated before it.
        draw();
        return draw();
    }

    // Returns the text that the picker shows.
    std::string draw() {
        std::string shown;
        pointer.frame([&] {
            ImGui::LogToBuffer();
            picker.draw(picks);
            shown = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
        });
        return shown;
    }

    void click(const char* row, ImGuiKey held = ImGuiKey_None) {
        ImGuiWindow* list = nullptr;
        for (ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
            if (std::string(window->Name).find("##AssetPickerList") != std::string::npos) list = window;
        }
        REQUIRE(list != nullptr);
        if (held != ImGuiKey_None) pointer.key(held, true);
        ImGui::ActivateItemByID(list->GetID(row));
        draw();
        if (held != ImGuiKey_None) pointer.key(held, false);
        draw();
    }

    std::string press(const char* item) {
        ImGuiWindow* popup = ImGui::FindWindowByName(TITLE);
        REQUIRE(popup != nullptr);
        ImGui::ActivateItemByID(popup->GetID(item));
        return draw();
    }
};

} // namespace

TEST("a picker lists its folder and those inside it, and hands over one, or several with Ctrl and Shift") {
    const std::filesystem::path root   = openProject();
    const std::filesystem::path images = root / "images";
    for (const char* name : {"a.png", "b.png", "c.png", "d.png", "wood/oak.png"}) writeText(images / name, "");
    const FilePicker::Options one = optionsIn(images);
    FilePicker::Options many   = one;
    FilePicker::Options folder = one;
    many.many   = true;
    folder.kind = FilePicker::Kind::Directories;
    struct Case {
        FilePicker::Options                           options;
        std::vector<std::pair<const char*, ImGuiKey>> clicks;
        std::vector<std::string>                      picks;
    };
    const std::vector<Case> cases = {
        {many, {{"images/c.png", ImGuiKey_None}, {"images/a.png", ImGuiMod_Ctrl}}, {"images/a.png", "images/c.png"}},
        {many, {{"images/b.png", ImGuiKey_None}, {"images/d.png", ImGuiMod_Shift}, {"images/c.png", ImGuiMod_Ctrl}}, {"images/b.png", "images/d.png"}},
        {one, {{"images/c.png", ImGuiKey_None}, {"images/a.png", ImGuiMod_Ctrl}}, {"images/a.png"}},
        {one, {{"images/wood/oak.png", ImGuiKey_None}}, {"images/wood/oak.png"}},
        {folder, {{"images/wood", ImGuiKey_None}}, {"images/wood"}}
    };
    for (const Case& row : cases) {
        Picking picking(row.options);
        for (const auto& [name, held] : row.clicks) picking.click(name, held);
        picking.press(row.options.kind == FilePicker::Kind::Directories ? "Choose" : "Open");
        CHECK(picking.picks == row.picks);
    }

    folder.root = images / "wood";
    CHECK(Picking(folder).draw().find("No folder in images/wood") != std::string::npos);
}

TEST("a walk goes to a folder typed into its path bar and up from it, and hands over a file or the folder shown") {
    const std::filesystem::path away = scratch() / "away";
    writeText(away / "inner" / "deep.png", "");
    FilePicker::Options options = optionsIn(away);
    options.walk = true;
    Picking picking(options);

    picking.press("##path");
    picking.pointer.key(ImGuiMod_Ctrl, true);
    picking.pointer.key(ImGuiKey_A, true);
    picking.draw();
    picking.pointer.key(ImGuiKey_A, false);
    picking.pointer.key(ImGuiMod_Ctrl, false);
    ImGui::GetIO().AddInputCharactersUTF8((away / "inner").string().c_str());
    picking.draw();
    picking.pointer.key(ImGuiKey_Enter, true);
    picking.draw();
    picking.pointer.key(ImGuiKey_Enter, false);
    CHECK(picking.draw().find("deep.png") != std::string::npos);

    // The file is outside any project's root, so it comes back by its full path.
    picking.click("deep.png");
    picking.press("Open");
    CHECK(picking.picks == std::vector<std::string>{(away / "inner" / "deep.png").string()});

    picking.open(options);
    CHECK(picking.press("###up").find("away/") != std::string::npos);

    options.kind = FilePicker::Kind::Directories;
    picking.open(options);
    picking.press("Choose");
    CHECK(picking.picks == std::vector<std::string>{std::filesystem::absolute(away).lexically_normal().string()});
}

TEST("an asset slot shows the name of an asset not found, and a pick, by a search too, replaces its reference") {
    Bench bench;
    Desk& desk = bench.desk;
    Pointer pointer;
    const MaterialHandle brick = desk.resources().add(MaterialAsset{}, "assets/materials/Brick.material");
    const MaterialHandle moss  = desk.resources().add(MaterialAsset{}, "assets/materials/Moss.material");
    const std::string    gone  = "assets/materials/Gone.material";
    AssetRef<MaterialAsset> ref;
    ImGuiID slot = 0;
    const auto field = [&] {
        slot = ImGui::GetID("##slot");
        pickAsset({"##slot"}, desk.resources(), desk.ec.previews, desk.state.shell.toasts, ref);
    };
    // ImGui's log holds no text that a widget draws itself, so this looks for the text's own glyphs in what the slot draws.
    const auto shows = [&](const char* text) {
        bool found = false;
        pointer.frame([&] {
            field();
            ImDrawList& list = *ImGui::GetWindowDrawList();
            const int drawn  = list.VtxBuffer.Size;
            list.AddText(ImGui::GetCursorScreenPos(), ImGui::GetColorU32(ImGuiCol_Text), text);
            REQUIRE(list.VtxBuffer.Size > drawn);
            ImDrawVert* glyphs = list.VtxBuffer.begin() + drawn;
            const auto same = [](const ImDrawVert& a, const ImDrawVert& b) {
                return a.uv.x == b.uv.x && a.uv.y == b.uv.y;
            };
            found = std::search(list.VtxBuffer.begin(), glyphs, glyphs, list.VtxBuffer.end(), same) != glyphs;
        });
        return found;
    };
    // The search takes the keyboard in the frame after the list opens.
    const auto openList = [&] {
        ImGui::ActivateItemByID(slot);
        pointer.frame(field);
        pointer.frame(field);
    };
    // The first tile is for none.
    const auto click = [&](int i) {
        const ImGuiWindow* list = ImGui::FindWindowByName("##Combo_00");
        REQUIRE(list != nullptr);
        const ImGuiID tile = ImHashStr("tile", 0, ImHashData(&i, sizeof(i), list->ID));
        ImGui::ActivateItemByID(ImHashStr("##face", 0, tile));
        pointer.frame(field);
        pointer.frame(field);
    };

    CHECK(shows("(none)"));
    ref.missingName = gone;
    CHECK(shows("Gone (not found)"));
    CHECK(!shows("(none)"));

    openList();
    click(1);
    CHECK(ref == brick);
    CHECK(ref.missingName.empty());
    openList();
    click(0);
    CHECK(!ref);
    ref.missingName = gone;
    openList();
    click(0);
    CHECK(ref.missingName.empty());

    // The search finds neither None nor Brick, so a click where their tiles would be picks nothing.
    ref.missingName = gone;
    openList();
    ImGui::GetIO().AddInputCharactersUTF8("Mo");
    pointer.frame(field);
    click(0);
    click(1);
    CHECK(!ref);
    CHECK(ref.missingName.str() == gone);
    click(2);
    CHECK(ref == moss);
}

TEST("a pick goes to the path row that opened the picker, though the row's path lies elsewhere in every frame, and the row shows its path in a narrow panel too") {
    const std::filesystem::path root = openProject();
    writeText(root / "images/wall.png", "");
    Pointer pointer;
    FilePicker picker;
    FilePicker::Options options;
    options.title = "Pick Picture";
    options.root  = root;
    std::string first;
    std::string second;
    std::deque<std::string> drawn;  // Every copy stays alive, so no two share an address.
    ImGuiID pick = 0;
    const auto row = [&](const char* name, std::string& path) {
        ImGui::PushID(name);
        // As a page of settings does, which draws a new copy of them in every frame.
        std::string& copy = drawn.emplace_back(path);
        if (picker.pathRow(copy, options)) path = copy;
        pick = ImGui::GetID("Pick...");
        ImGui::PopID();
    };
    const auto draw = [&] {
        row("first", first);
        row("second", second);
    };

    pointer.frame(draw);
    ImGui::ActivateItemByID(pick);
    // The search field takes the keyboard in the frame after the popup appears.
    pointer.frame(draw);
    pointer.frame(draw);
    ImGui::GetIO().AddInputCharactersUTF8("wall");
    pointer.frame(draw);
    for (const bool down : {true, false}) {
        pointer.key(ImGuiKey_Enter, down);
        pointer.frame(draw);
    }
    CHECK(first.empty());
    CHECK(second == "images/wall.png");

    // The path has the room of the row, also in a narrow panel.
    ImGui::GetIO().DisplaySize.x = 240.0f;
    ImGuiID clear = 0;
    std::string shown;
    pointer.frame([&] {
        ImGui::LogToBuffer();
        draw();
        shown = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
        ImGui::PushID("second");
        clear = ImGui::GetID("Clear");
        ImGui::PopID();
    });
    CHECK(shown.find("images/wall.png") != std::string::npos);
    ImGui::ActivateItemByID(clear);
    pointer.frame(draw);
    pointer.frame(draw);
    CHECK(second.empty());
}
