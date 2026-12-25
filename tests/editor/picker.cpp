// The file picker: the project's files, a walk of the disk, and tiles with pictures.

#include <algorithm>
#include <cmath>
#include <deque>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include "io/project/roots.h"
#include "resource/asset/material_asset.h"
#include "resource/resource_manager.h"
#include "session/world_changes.h"
#include "ui/asset/asset_combo.h"
#include "ui/file_picker.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/surfaces.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

ImGuiWindow* pickerWindow(bool list) {
    for (ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
        const std::string name = window->Name;
        if (list ? name.find("##AssetPickerList") != std::string::npos : name == "Import Texture") return window;
    }
    return nullptr;
}

struct Picking {
    Pointer                  pointer;
    FilePicker               picker;
    std::vector<std::string> picks;
    bool                     picked = false;

    explicit Picking(bool many) {
        const std::filesystem::path root = openProject() / "images";
        for (const char* name : {"a.png", "b.png", "c.png", "d.png"}) writeText(root / name, "");
        FilePicker::Options options;
        options.title      = "Import Texture";
        options.root       = root;
        options.extensions = {".png"};
        options.many       = many;
        picker.open(options);
        // The search field takes the keyboard in the frame after the popup appears.
        draw();
        draw();
    }

    void draw() {
        pointer.frame([&] { picked = picker.draw(picks) || picked; });
    }

    void click(const char* row, ImGuiKey held = ImGuiKey_None) {
        if (held != ImGuiKey_None) pointer.key(held, true);
        ImGui::ActivateItemByID(pickerWindow(true)->GetID(row));
        draw();
        if (held != ImGuiKey_None) pointer.key(held, false);
        draw();
    }

    void open() {
        ImGui::ActivateItemByID(pickerWindow(false)->GetID("Open"));
        draw();
    }
};

} // namespace

TEST("the import picker adds a file to the pick with Ctrl, and hands them over in list order") {
    Picking picking(true);
    picking.click("images/c.png");
    picking.click("images/a.png", ImGuiMod_Ctrl);
    picking.open();
    REQUIRE(picking.picked);
    CHECK(picking.picks == std::vector<std::string>{"images/a.png", "images/c.png"});
}

TEST("a folder of thousands is listed whole, and the search finds its last file") {
    const std::filesystem::path root = openProject() / "images";
    for (int i = 10000; i < 13000; ++i) writeText(root / (std::to_string(i) + ".png"), "");
    Pointer pointer;
    FilePicker picker;
    FilePicker::Options options;
    options.title      = "Import Texture";
    options.root       = root;
    options.extensions = {".png"};
    picker.open(options);
    std::vector<std::string> picks;
    const auto frame = [&] { pointer.frame([&] { picker.draw(picks); }); };
    frame();
    frame();
    const float row = ImGui::GetTextLineHeightWithSpacing();
    CHECK(pickerWindow(true)->ScrollMax.y > 2900.0f * row);

    ImGui::GetIO().AddInputCharactersUTF8("12999");
    frame();
    frame();
    CHECK(pickerWindow(true)->ScrollMax.y == 0.0f);
    ImGui::ActivateItemByID(pickerWindow(true)->GetID("images/12999.png"));
    frame();
    frame();
    ImGui::ActivateItemByID(pickerWindow(false)->GetID("Open"));
    frame();
    CHECK(picks == std::vector<std::string>{"images/12999.png"});
}

TEST("the import picker picks a run with Shift, and Ctrl takes one back out") {
    Picking range(true);
    range.click("images/b.png");
    range.click("images/d.png", ImGuiMod_Shift);
    range.click("images/c.png", ImGuiMod_Ctrl);
    range.open();
    REQUIRE(range.picked);
    CHECK(range.picks == std::vector<std::string>{"images/b.png", "images/d.png"});
}

TEST("a picker for one file keeps one, whatever key is held") {
    Picking picking(false);
    picking.click("images/c.png");
    picking.click("images/a.png", ImGuiMod_Ctrl);
    picking.open();
    REQUIRE(picking.picked);
    CHECK(picking.picks == std::vector<std::string>{"images/a.png"});
}

TEST("an import's picker says first how a file from elsewhere comes in, and another picker does not") {
    const std::filesystem::path root = openProject();
    Pointer pointer;
    const auto words = [&](bool import) {
        FilePicker picker;
        FilePicker::Options options;
        options.title    = "Pick";
        options.root     = root;
        options.bringsIn = import;
        picker.open(options);
        std::string said;
        for (int frame = 0; frame < 2; ++frame) {
            pointer.frame([&] {
                ImGui::LogToBuffer();
                std::string picked;
                picker.draw(picked);
                said = ImGui::GetCurrentContext()->LogBuffer.c_str();
                ImGui::LogFinish();
            });
        }
        return said;
    };
    CHECK(words(true).find("Drop a file on the window") != std::string::npos);
    CHECK(words(false).find("Drop a file on the window") == std::string::npos);
}

namespace {

std::string saidBy(Pointer& pointer, FilePicker& picker, std::vector<std::string>& picks, bool& picked) {
    std::string said;
    pointer.frame([&] {
        ImGui::LogToBuffer();
        picked = picker.draw(picks) || picked;
        said   = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
    });
    return said;
}

ImGuiID idIn(const char* title, const char* item) {
    ImGuiWindow* popup = ImGui::FindWindowByName(title);
    return popup ? popup->GetID(item) : 0;
}

} // namespace

TEST("a walk lists a folder's folders first, then the files of its kinds, by name, and leaves out what a system hides") {
    const std::filesystem::path away = scratch() / "away";
    for (const char* folder : {"b_maps", "a_models", ".cache"}) {
        std::filesystem::create_directories(away / folder);
    }
    for (const char* file : {"z.png", "a.png", "notes.txt", ".hidden.png"}) writeText(away / file, "");
    Pointer pointer;
    FilePicker picker;
    FilePicker::Options options;
    options.title      = "Walk";
    options.root       = away;
    options.extensions = {".png"};
    options.walk       = true;
    picker.open(options);
    std::vector<std::string> picks;
    bool picked = false;
    saidBy(pointer, picker, picks, picked);
    const std::string said = saidBy(pointer, picker, picks, picked);

    const size_t models = said.find("a_models/");
    const size_t maps   = said.find("b_maps/");
    const size_t first  = said.find("a.png");
    const size_t last   = said.find("z.png");
    REQUIRE(last != std::string::npos);
    CHECK(models < maps);
    CHECK(maps < first);
    CHECK(first < last);
    CHECK(said.find("notes.txt") == std::string::npos);
    CHECK(said.find("hidden") == std::string::npos);
    CHECK(said.find(".cache") == std::string::npos);
}

TEST("a walk goes to a folder typed into its path bar and up from it, and picks a file whole") {
    const std::filesystem::path away = scratch() / "away";
    std::filesystem::create_directories(away / "inner");
    writeText(away / "inner" / "deep.png", "");
    Pointer pointer;
    FilePicker picker;
    FilePicker::Options options;
    options.title      = "Walk";
    options.root       = away;
    options.extensions = {".png"};
    options.walk       = true;
    picker.open(options);
    std::vector<std::string> picks;
    bool picked = false;
    // The search field takes the keyboard in the frame after the popup appears, which would replace an item activated before it.
    saidBy(pointer, picker, picks, picked);
    saidBy(pointer, picker, picks, picked);

    ImGui::ActivateItemByID(idIn("Walk", "##path"));
    saidBy(pointer, picker, picks, picked);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_A, true);
    saidBy(pointer, picker, picks, picked);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_A, false);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    ImGui::GetIO().AddInputCharactersUTF8((away / "inner").string().c_str());
    saidBy(pointer, picker, picks, picked);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
    saidBy(pointer, picker, picks, picked);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
    CHECK(saidBy(pointer, picker, picks, picked).find("deep.png") != std::string::npos);

    // The file is outside any project's root, so it comes back by its full path.
    ImGuiWindow* list = nullptr;
    for (ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
        if (std::string(window->Name).find("##AssetPickerList") != std::string::npos) list = window;
    }
    REQUIRE(list);
    ImGui::ActivateItemByID(list->GetID("deep.png"));
    saidBy(pointer, picker, picks, picked);
    ImGui::ActivateItemByID(idIn("Walk", "Open"));
    saidBy(pointer, picker, picks, picked);
    REQUIRE(picked);
    CHECK(picks == std::vector<std::string>{(away / "inner" / "deep.png").string()});

    picker.open(options);
    picked = false;
    saidBy(pointer, picker, picks, picked);
    saidBy(pointer, picker, picks, picked);
    ImGui::ActivateItemByID(idIn("Walk", "###up"));
    CHECK(saidBy(pointer, picker, picks, picked).find("away/") != std::string::npos);
}

TEST("a walk for a folder hands over the folder it shows when none is picked") {
    const std::filesystem::path away = scratch() / "projects";
    std::filesystem::create_directories(away / "one");
    Pointer pointer;
    FilePicker picker;
    FilePicker::Options options;
    options.title = "Folder";
    options.root  = away;
    options.kind  = FilePicker::Kind::Directories;
    options.walk  = true;
    picker.open(options);
    std::vector<std::string> picks;
    bool picked = false;
    // The search field takes the keyboard in the frame after the popup appears.
    saidBy(pointer, picker, picks, picked);
    saidBy(pointer, picker, picks, picked);
    ImGui::ActivateItemByID(idIn("Folder", "Choose"));
    saidBy(pointer, picker, picks, picked);
    REQUIRE(picked);
    CHECK(picks == std::vector<std::string>{std::filesystem::absolute(away).lexically_normal().string()});
}

TEST("a picker of a project's folder lists each one, those inside others too, and says when there is none") {
    const std::filesystem::path assets = openProject() / Roots::Folder::assets;
    std::filesystem::create_directories(assets);
    Pointer pointer;
    FilePicker picker;
    FilePicker::Options options;
    options.title = "Folder";
    options.root  = assets;
    options.kind  = FilePicker::Kind::Directories;
    std::vector<std::string> picks;
    bool picked = false;
    // The search field takes the keyboard in the frame after the popup appears.
    const auto opened = [&] {
        picker.open(options);
        saidBy(pointer, picker, picks, picked);
        return saidBy(pointer, picker, picks, picked);
    };
    CHECK(opened().find("No folder in assets") != std::string::npos);

    std::filesystem::create_directories(assets / "textures" / "wood");
    const std::string said = opened();
    CHECK(said.find("assets/textures" IM_NEWLINE) != std::string::npos);
    CHECK(said.find("assets/textures/wood") != std::string::npos);
    ImGui::ActivateItemByID(pickerWindow(true)->GetID("assets/textures/wood"));
    saidBy(pointer, picker, picks, picked);
    saidBy(pointer, picker, picks, picked);
    ImGui::ActivateItemByID(idIn("Folder", "Choose"));
    saidBy(pointer, picker, picks, picked);
    REQUIRE(picked);
    CHECK(picks == std::vector<std::string>{"assets/textures/wood"});
}

TEST("a picker in the project's folder calls it by its name, and lists nothing that the tools made") {
    const std::filesystem::path root = openProject("harbor");
    Pointer pointer;
    FilePicker picker;
    FilePicker::Options options;
    options.title      = "Picture";
    options.root       = root;
    options.extensions = {".png"};
    std::vector<std::string> picks;
    bool picked = false;
    // The search field takes the keyboard in the frame after the popup appears.
    const auto opened = [&] {
        picker.open(options);
        saidBy(pointer, picker, picks, picked);
        return saidBy(pointer, picker, picks, picked);
    };
    CHECK(opened().find("in harbor.") != std::string::npos);

    writeText(root / "icon.png", "");
    writeText(root / Roots::Folder::assets / "flag.png", "");
    for (const Roots::ProjectFolder& folder : Roots::PROJECT_FOLDERS) {
        if (folder.made) writeText(root / folder.name / "pictures" / "made.png", "");
    }
    const std::string said = opened();
    CHECK(said.find("icon.png") != std::string::npos);
    CHECK(said.find("assets/flag.png") != std::string::npos);
    CHECK(said.find("made.png") == std::string::npos);
}

TEST("Open Scene lists a scene kept in a folder of scenes/ too, and opens it") {
    writeText(openProject() / Roots::Folder::scenes / "levels" / "one.json", "{}");
    Bench bench;
    Desk& desk = bench.desk;
    Pointer pointer;
    const auto frame = [&] { pointer.frame([&] { desk.drawDialogs(); }); };
    desk.state.shell.requests.post(Request::OpenScene);
    // The search field takes the keyboard in the frame after the popup appears.
    frame();
    frame();
    ImGui::ActivateItemByID(pickerWindow(true)->GetID("scenes/levels/one.json"));
    frame();
    frame();
    ImGui::ActivateItemByID(idIn("Open Scene", "Open"));
    frame();
    CHECK(desk.state.shell.changes.pending() == WorldChange::Open);
}

TEST("a picker given pictures shows its files as tiles, and asks a picture not shown yet one a frame, round its list") {
    const std::filesystem::path root = openProject() / "images";
    for (const char* name : {"a.png", "b.png", "c.png", "d.png"}) writeText(root / name, "");
    Pointer pointer;
    FilePicker picker;
    FilePicker::Options options;
    options.title      = "Pick Texture";
    options.root       = root;
    options.extensions = {".png"};
    picker.open(options);

    // a.png never has a picture. The others have one from the first time they are asked for.
    std::set<std::string>      shown;
    std::map<std::string, int> asks;
    int newAsks = 0;
    const FilePicker::PictureFn picture = [&](const std::string& path) -> GpuTextureId {
        ++asks[path];
        if (shown.count(path) == 0) ++newAsks;
        return path.find("a.png") == std::string::npos ? GpuTextureId{7} : GpuTextureId{0};
    };
    std::vector<std::string> picks;
    int lastFrame = 0;
    for (int frame = 0; frame < 10; ++frame) {
        newAsks = 0;
        std::map<std::string, int> before = asks;
        pointer.frame([&] { picker.draw(picks, picture); });
        CHECK(newAsks <= 1);
        for (const auto& [path, count] : asks) {
            if (path.find("a.png") == std::string::npos) shown.insert(path);
        }
        lastFrame = 0;
        for (const auto& [path, count] : asks) lastFrame += count - before[path];
    }
    // Every file with a picture is asked for in every frame, and the one without in its turn.
    CHECK(shown.size() == 3u);
    CHECK(lastFrame >= 3);
    CHECK(asks["images/a.png"] >= 2);
}

TEST("a grid as wide as five tiles and the four gaps between them shows five in a row") {
    Pointer pointer;
    applyEditorTheme(1.0f);

    const float face = EditorStyle::px(EditorStyle::TILE);
    int inFirstRow   = 0;
    pointer.frame([&] {
        const float width = 5.0f * face + 4.0f * ImGui::GetStyle().ItemSpacing.x;
        ImGui::BeginChild("##grid", ImVec2(width, Pointer::HEIGHT * 0.5f));
        const float top = ImGui::GetCursorScreenPos().y;
        tileGrid(10, face, [&](int) {
            ImGui::Dummy(ImVec2(face, face));
            if (ImGui::GetItemRectMin().y == top) ++inFirstRow;
        });
        ImGui::EndChild();
    });
    CHECK(inFirstRow == 5);
}

TEST("an asset slot's list is a tile for none then each asset, a search leaves out none and what it does not find, and a click picks a tile") {
    Bench bench;
    Desk& desk = bench.desk;
    Pointer pointer;
    const MaterialHandle brick = desk.resources().add(MaterialAsset{}, "assets/materials/Brick.material");
    const MaterialHandle moss  = desk.resources().add(MaterialAsset{}, "assets/materials/Moss.material");
    const std::vector<SlotTile> tiles = {
        {{}, {}, 0, true},
        {brick.key, "assets/materials/Brick.material", 1, false},
        {moss.key, "assets/materials/Moss.material", 1, false},
        {{}, "assets/materials/Stone.material", 0, false},
    };
    int picked = -1;
    const auto draw = [&] {
        pointer.frame([&] {
            const int got = slotTiles(AssetType::Material, desk.ec.previews, desk.resources(), tiles);
            if (got >= 0) picked = got;
        });
    };
    // The id of a tile's face as tile() makes it, inside the id that slotTiles gives the tile.
    const auto face = [](int i) {
        const ImGuiID seed   = ImGui::FindWindowByName("Viewport")->ID;
        const ImGuiID tileId = ImHashStr("tile", 0, ImHashData(&i, sizeof(i), seed));
        return ImHashStr("##face", 0, tileId);
    };

    // The search takes the keyboard as the list appears.
    draw();
    draw();
    ImGui::GetIO().AddInputCharactersUTF8("Mo");
    draw();
    // The search does not match None or Brick, so a click where their faces would be picks nothing.
    for (const int hidden : {0, 1}) {
        ImGui::ActivateItemByID(face(hidden));
        draw();
        draw();
    }
    CHECK(picked == -1);
    ImGui::ActivateItemByID(face(2));
    draw();
    draw();
    CHECK(picked == 2);
}

TEST("an asset slot's list picks None, its first tile, while no search narrows it") {
    Bench bench;
    Desk& desk = bench.desk;
    Pointer pointer;
    const MaterialHandle brick = desk.resources().add(MaterialAsset{}, "assets/materials/Brick.material");
    const std::vector<SlotTile> tiles = {
        {{}, {}, 0, false},
        {brick.key, "assets/materials/Brick.material", 1, true},
    };
    int picked = -1;
    const auto draw = [&] {
        pointer.frame([&] {
            const int got = slotTiles(AssetType::Material, desk.ec.previews, desk.resources(), tiles);
            if (got >= 0) picked = got;
        });
    };
    draw();
    draw();
    const ImGuiID seed = ImGui::FindWindowByName("Viewport")->ID;
    const int     none = 0;
    const ImGuiID tile = ImHashStr("tile", 0, ImHashData(&none, sizeof(none), seed));
    ImGui::ActivateItemByID(ImHashStr("##face", 0, tile));
    draw();
    draw();
    CHECK(picked == 0);
}

TEST("a pick in an asset slot writes its reference: a tile gives it that asset, None empties it, and either drops the name of an asset that was not found") {
    Bench bench;
    Desk& desk = bench.desk;
    Pointer pointer;
    const MaterialHandle brick = desk.resources().add(MaterialAsset{}, "assets/materials/Brick.material");
    AssetRef<MaterialAsset> ref;
    ImGuiID slot = 0;
    const auto draw = [&] {
        pointer.frame([&] {
            slot = ImGui::GetID("##slot");
            pickAsset({"##slot"}, desk.resources(), desk.ec.previews, desk.state.shell.toasts, ref);
        });
    };
    const auto pick = [&](int i) {
        // The search takes the keyboard in the frame after the list opens.
        ImGui::ActivateItemByID(slot);
        draw();
        draw();
        const ImGuiWindow* list = ImGui::FindWindowByName("##Combo_00");
        REQUIRE(list != nullptr);
        const ImGuiID tile = ImHashStr("tile", 0, ImHashData(&i, sizeof(i), list->ID));
        ImGui::ActivateItemByID(ImHashStr("##face", 0, tile));
        draw();
    };

    draw();
    ref.missingName = "assets/materials/Gone.material";
    pick(1);
    CHECK(ref == brick);
    CHECK(ref.missingName.empty());
    pick(0);
    CHECK(!ref);
    ref.missingName = "assets/materials/Gone.material";
    pick(0);
    CHECK(ref.missingName.empty());
}

TEST("an asset slot shows the name of an asset that was not found, and none only for an empty reference") {
    Bench bench;
    Desk& desk = bench.desk;
    Pointer pointer;
    AssetRef<MaterialAsset> ref;
    // ImGui's log holds no text that a widget draws itself, so this looks for the text's own glyphs in what the slot draws.
    const auto shows = [&](const char* text) {
        bool found = false;
        pointer.frame([&] {
            pickAsset({"##slot"}, desk.resources(), desk.ec.previews, desk.state.shell.toasts, ref);
            ImDrawList& list = *ImGui::GetWindowDrawList();
            const int slot   = list.VtxBuffer.Size;
            list.AddText(ImGui::GetCursorScreenPos(), ImGui::GetColorU32(ImGuiCol_Text), text);
            REQUIRE(list.VtxBuffer.Size > slot);
            ImDrawVert* glyphs = list.VtxBuffer.begin() + slot;
            const auto same = [](const ImDrawVert& a, const ImDrawVert& b) {
                return a.uv.x == b.uv.x && a.uv.y == b.uv.y;
            };
            found = std::search(list.VtxBuffer.begin(), glyphs, glyphs, list.VtxBuffer.end(), same) != glyphs;
        });
        return found;
    };

    CHECK(shows("(none)"));
    ref.missingName = "assets/materials/Gone.material";
    CHECK(shows("Gone (not found)"));
    CHECK(!shows("(none)"));
}

TEST("a path row's Pick... keeps its column with no path, where Clear stands beside it with one") {
    Pointer pointer;
    FilePicker picker;
    FilePicker::Options options;
    options.title = "Pick Icon";
    options.root  = openProject();
    std::string none;
    float right   = 0.0f;
    float gap     = 0.0f;
    float pickEnd = 0.0f;
    float pick    = 0.0f;
    for (int frame = 0; frame < 2; ++frame) {
        pointer.frame([&] {
            right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
            gap   = ImGui::GetStyle().ItemSpacing.x;
            picker.pathRow(none, options);
            pickEnd = ImGui::GetItemRectMax().x;
            pick    = ImGui::GetItemRectSize().x;
        });
    }
    // Pick... ends the width of Clear and one gap before the row's end.
    CHECK(std::abs(pickEnd - (right - pick - gap)) < 1.0f);
}

TEST("a pick goes to the path row that opened the picker, though the row's path lies elsewhere in every frame") {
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
}
