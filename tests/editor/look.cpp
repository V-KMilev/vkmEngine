// The parts of the editor's look that are behavior.

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <regex>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "chrome/dock_islands.h"
#include "chrome/dock_layout.h"
#include "debug/draw/debug_palette.h"
#include "system/loading/loading_system.h"
#include "ui/editor_dialogs.h"
#include "ui/style/editor_fonts.h"
#include "ui/style/editor_icons.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/lists.h"
#include "ui/widgets/surfaces.h"
#include "window_names.h"

#include "editor/desk.h"
#include "harness/check.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("a design pixel is as many screen pixels under any font pushed") {
    Pointer pointer;
    float plain = 0.0f;
    float large = 0.0f;
    pointer.frame([&] {
        plain = EditorStyle::px(8.0f);
        ImGui::PushFont(nullptr, 40.0f);
        large = EditorStyle::px(8.0f);
        ImGui::PopFont();
    });
    CHECK(plain == 8.0f);
    CHECK(large == plain);
}

TEST("the light over the placeholders crosses its panel at an even pace once a period, from wholly left of the panel to wholly right") {
    const double period = LoadingSystem::SHEEN_SECONDS;
    const float  left   = 100.0f;
    const float  width  = 300.0f;
    const float  reach  = 40.0f;
    const auto   middle = [&](double share) { return sheenMiddle(period * share, left, width, reach); };
    CHECK_NEAR(middle(0.0), left - reach, 1e-3f);
    CHECK_NEAR(middle(0.5), left + width * 0.5f, 1e-3f);
    CHECK_NEAR(middle(1.0 - 1e-6), left + width + reach, 1e-3f);
    CHECK_NEAR(middle(0.25) - middle(0.0), middle(0.5) - middle(0.25), 1e-3f);
    CHECK_NEAR(middle(7.25), middle(0.25), 1e-3f);
}

TEST("docked panels stand the island gap apart, each under a tab strip as high as its window leaves for it") {
    Pointer pointer;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    applyEditorTheme(1.0f);

    // A panel as its frame left it: its rectangle, the bottom of ImGui's tab for it, and the top of its own content.
    struct Seen {
        ImVec2 pos;
        ImVec2 size;
        float  tabBottom  = 0.0f;
        float  contentTop = 0.0f;
    };
    const auto look = [](Seen& seen) {
        seen.pos        = ImGui::GetWindowPos();
        seen.size       = ImGui::GetWindowSize();
        seen.tabBottom  = ImGui::GetItemRectMax().y;
        seen.contentTop = seen.pos.y + ImGui::GetCursorStartPos().y - ImGui::GetStyle().WindowPadding.y;
    };
    Seen hierarchy;
    Seen viewport;
    Seen inspector;

    // The dockspace in the root window, then each panel beside it.
    const auto frame = [&] {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::Begin("Editor", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground);
        ImGui::PopStyleVar();
        const ImGuiID dockspace = ImGui::GetID("##Workspace");
        if (!hasLayout(dockspace)) buildDefaultLayout(dockspace, Pointer::WIDTH, Pointer::HEIGHT);
        islandDockSpace(dockspace, ImVec2(Pointer::WIDTH, Pointer::HEIGHT));
        ImGui::End();

        if (beginTitledWindow(
            HIERARCHY_WINDOW,
            nullptr,
            ImGuiWindowFlags_NoFocusOnAppearing
        )) look(hierarchy);
        ImGui::End();
        setViewportWindowClass();
        if (ImGui::Begin(VIEWPORT_WINDOW, nullptr, ImGuiWindowFlags_NoBackground)) look(viewport);
        ImGui::End();
        if (beginTitledWindow(
            INSPECTOR_WINDOW,
            nullptr,
            ImGuiWindowFlags_NoFocusOnAppearing
        )) look(inspector);
        ImGui::End();
        ImGui::Render();
    };
    for (int i = 0; i < 3; ++i) frame();

    const float gap = EditorStyle::px(EditorStyle::ISLAND_GAP);
    REQUIRE(hierarchy.size.x > 0.0f);
    REQUIRE(inspector.size.x > 0.0f);
    CHECK(viewport.pos.x - (hierarchy.pos.x + hierarchy.size.x) == gap);
    CHECK(inspector.pos.x - (viewport.pos.x + viewport.size.x) == gap);
    CHECK(hierarchy.tabBottom - hierarchy.pos.y == EditorStyle::px(EditorStyle::TAB_STRIP));
    CHECK(hierarchy.tabBottom == hierarchy.contentTop);
    CHECK(inspector.tabBottom == inspector.contentTop);
}

TEST("a floating window gets its edge, and the window ImGui keeps for stray widgets none") {
    Pointer pointer;
    int edged = 0;
    int stray = 0;
    // ImGui hides a window in the frame it first sizes itself in.
    for (int i = 0; i < 2; ++i) {
        ImGui::NewFrame();
        ImGui::Begin("Floating");
        const ImDrawList* floating = ImGui::GetWindowDrawList();
        ImGui::End();
        // Read the window without touching it, because ImGui shows a window that is touched.
        const ImGuiWindow* kept = ImGui::GetCurrentWindowRead();
        REQUIRE(kept->IsFallbackWindow);
        const int floatingBefore = floating->VtxBuffer.Size;
        const int keptBefore     = kept->DrawList->VtxBuffer.Size;
        drawFloatingEdges();
        edged = floating->VtxBuffer.Size - floatingBefore;
        stray = kept->DrawList->VtxBuffer.Size - keptBefore;
        ImGui::Render();
    }
    CHECK(edged > 0);
    CHECK(stray == 0);
}

TEST("a card scrolled out of its window draws nothing outside it, the line above it neither") {
    Pointer pointer;
    const ImVec2 at(100.0f, 200.0f);
    const ImVec2 size(300.0f, 200.0f);
    int drawn   = 0;
    int outside = 0;
    // A window takes its scroll in the frame after it is told.
    for (int frame = 0; frame < 3; ++frame) {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(at);
        ImGui::SetNextWindowSize(size);
        ImGui::Begin("Cards", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground);
        for (int card = 0; card < 30; ++card) {
            ImGui::PushID(card);
            beginComponentCard("Card", EditorIcon::Anim, false, nullptr);
            endComponentCard();
            ImGui::PopID();
        }
        // So cards lie above the window as well as below it.
        ImGui::SetScrollY(size.y);
        const ImDrawList* cards = ImGui::GetWindowDrawList();
        ImGui::End();
        ImGui::Render();
        for (const ImDrawCmd& command : cards->CmdBuffer) {
            float top    = FLT_MAX;
            float bottom = -FLT_MAX;
            for (unsigned int i = 0; i < command.ElemCount; ++i) {
                const ImDrawIdx corner = cards->IdxBuffer[static_cast<int>(command.IdxOffset + i)];
                const float y = cards->VtxBuffer[static_cast<int>(command.VtxOffset + corner)].pos.y;
                top    = std::min(top, y);
                bottom = std::max(bottom, y);
            }
            top    = std::max(top, command.ClipRect.y);
            bottom = std::min(bottom, command.ClipRect.w);
            if (top >= bottom) continue;
            ++drawn;
            if (top < at.y || bottom > at.y + size.y) ++outside;
        }
    }
    CHECK(drawn > 0);
    CHECK(outside == 0);
}

TEST("the count on a rail's row is read as easily on the row that is selected") {
    // The contrast of two colors and the least that text needs, as WCAG 2 has them.
    constexpr float READABLE = 4.5f;
    const auto luminance = [](const ImVec4& color) {
        const auto linear = [](float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); };
        return 0.2126f * linear(color.x) + 0.7152f * linear(color.y) + 0.0722f * linear(color.z);
    };
    const auto contrast = [&](const ImVec4& ink, const ImVec4& under) {
        const float a = luminance(ink);
        const float b = luminance(under);
        return (std::max(a, b) + 0.05f) / (std::min(a, b) + 0.05f);
    };
    const ImVec4& panel = EditorStyle::PANEL;
    const ImVec4& tint  = EditorStyle::ACCENT_TINT;
    const auto    mixed = [&](float over, float under) { return under + (over - under) * tint.w; };
    const ImVec4  pill(mixed(tint.x, panel.x), mixed(tint.y, panel.y), mixed(tint.z, panel.z), 1.0f);
    for (const bool selected : {false, true}) {
        Pointer pointer;
        ImVec4  ink;
        pointer.frame([&] {
            railRow(EditorIcon::Texture, "Textures", selected, "12");
            // The count is drawn last.
            ink = ImGui::ColorConvertU32ToFloat4(ImGui::GetWindowDrawList()->VtxBuffer.back().col);
        });
        CHECK(contrast(ink, selected ? pill : panel) >= READABLE);
    }
}

TEST("a light is drawn in the view in the color of its swatch, one brighter than white too") {
    const std::vector<glm::vec3> lights = {
        glm::vec3(1.0f),
        {1.0f, 0.6f, 0.3f},
        {0.2f, 0.0f, 0.002f},
        {4.0f, 1.0f, 0.5f},
    };
    for (const glm::vec3& light : lights) {
        const ImVec4 swatch = swatchColor(glm::value_ptr(light), 1.0f, ColorOf::Light);
        DebugPalette::Color drawn = DebugPalette::ofLight(light);
        drawn.a = 255;
        CHECK(EditorStyle::paletteU32(drawn) == ImGui::ColorConvertFloat4ToU32(swatch));
    }
}

TEST("a row of axis fields wears all of its letters or none") {
    Pointer pointer;
    float values[3] = {1.0f, -28000.0f, 1.0f};
    float longest   = 0.0f;
    pointer.frame([&] { longest = ImGui::CalcTextSize("-28000.00").x; });

    // The vertices that a row of the three fields draws in a child window of this width. A glyph has four, so a letter that shows adds four.
    const auto drawn = [&](float width, bool letters) {
        int count = 0;
        for (int i = 0; i < 2; ++i) {
            pointer.frame([&] {
                ImGui::BeginChild("row", ImVec2(width, 0.0f));
                const ImDrawList* list = ImGui::GetWindowDrawList();
                const int before = list->VtxBuffer.Size;
                if (letters) vec3Fields(values, {"##v", 0.0f, 0.0f, 0.1f, "%.2f"});
                else floatFields(values, 3, {"##v", 0.0f, 0.0f, 0.1f, "%.2f"});
                count = list->VtxBuffer.Size - before;
                ImGui::EndChild();
            });
        }
        return count;
    };
    // In a field just wide enough for the long value there is no room for its letter, though the short values beside it have room.
    const float narrow = longest * 3.0f;
    const float wide   = longest * 6.0f;
    CHECK(drawn(wide, true) - drawn(wide, false) == 3 * 4);
    CHECK(drawn(narrow, true) == drawn(narrow, false));

    // Two clicks open a field for typing. Its text then starts where its letter was, so no field in the row shows a letter.
    pointer.moveTo({20.0f, 16.0f});
    drawn(wide, true);
    for (const bool down : {true, false, true, false}) {
        pointer.button(down);
        drawn(wide, true);
    }
    CHECK(drawn(wide, true) == drawn(wide, false));
}

TEST("a ranged number ends in an edge as tall as its field, which gives way where the share reaches its digits") {
    Pointer pointer;
    applyEditorTheme(1.0f);
    // Where one slider draws the accent's solid color at a value, and its field's rectangle.
    struct Drawn {
        ImVec2 min{FLT_MAX, FLT_MAX};
        ImVec2 max{-FLT_MAX, -FLT_MAX};
        ImVec2 fieldMin;
        ImVec2 fieldMax;
    };
    const auto draw = [&](float value) {
        Drawn drawn;
        pointer.frame([&] {
            const ImDrawList* list = ImGui::GetWindowDrawList();
            const int before = list->VtxBuffer.Size;
            ImGui::SetNextItemWidth(220.0f);
            sliderFloat(&value, {"##share", 0.0f, 1.0f, 0.0f, "%.2f"});
            drawn.fieldMin = ImGui::GetItemRectMin();
            drawn.fieldMax = ImGui::GetItemRectMax();
            const ImU32 accent = ImGui::GetColorU32(EditorStyle::ACCENT);
            for (int i = before; i < list->VtxBuffer.Size; ++i) {
                const ImDrawVert& vertex = list->VtxBuffer[i];
                if (vertex.col != accent) continue;
                drawn.min = ImVec2(std::min(drawn.min.x, vertex.pos.x), std::min(drawn.min.y, vertex.pos.y));
                drawn.max = ImVec2(std::max(drawn.max.x, vertex.pos.x), std::max(drawn.max.y, vertex.pos.y));
            }
        });
        return drawn;
    };
    const float border = ImGui::GetStyle().FrameBorderSize;
    const Drawn half   = draw(0.5f);
    CHECK(half.max.x - half.min.x == 1.0f);
    CHECK_NEAR(half.max.x, (half.fieldMin.x + half.fieldMax.x) * 0.5f, 0.5f);
    CHECK(half.min.y == half.fieldMin.y + border);
    CHECK(half.max.y == half.fieldMax.y - border);
    const Drawn full = draw(1.0f);
    CHECK(full.max.x < full.min.x);
}

namespace {

struct Inked {
    float begin = 0.0f;
    float end   = 0.0f;
};

Inked inked(const std::vector<float>& most) {
    size_t first = 0;
    while (first < most.size() && most[first] == 0.0f) ++first;
    size_t last = most.size();
    while (last > first && most[last - 1] == 0.0f) --last;
    REQUIRE(first < last);
    return {static_cast<float>(first) + 1.0f - most[first], static_cast<float>(last - 1) + most[last - 1]};
}

// Where the coverage crosses one half, between texel centers. A blur by the rasterizer does not move that. Past the quad there is no ink.
Inked halfCovered(const std::vector<float>& most) {
    const long size = static_cast<long>(most.size());
    const auto at   = [&](long i) { return i < 0 || i >= size ? 0.0f : most[static_cast<size_t>(i)]; };
    const auto crossing = [&](long outside, long inside) {
        const float share = (0.5f - at(outside)) / (at(inside) - at(outside));
        return static_cast<float>(outside) + 0.5f + share * static_cast<float>(inside - outside);
    };
    long first = 0;
    while (first < size && at(first) < 0.5f) ++first;
    long last = size - 1;
    while (last > first && at(last) < 0.5f) --last;
    REQUIRE(first <= last);
    REQUIRE(at(first) >= 0.5f);
    return {crossing(first - 1, first), crossing(last + 1, last)};
}

// The most coverage in each column and row of a glyph, which is one quad, clockwise from the top left.
struct Coverage {
    std::vector<float> columns;
    std::vector<float> rows;
    ImVec2             origin;  ///< The quad's top left on the screen.
    ImVec2             texel;   ///< A texel's size on the screen.
};

Coverage coverageOf(const ImDrawList& list, int from) {
    const ImDrawVert& topLeft     = list.VtxBuffer[from];
    const ImDrawVert& bottomRight = list.VtxBuffer[from + 2];
    const ImTextureData& atlas = *ImGui::GetIO().Fonts->TexData;
    const int left   = static_cast<int>(std::lround(topLeft.uv.x * atlas.Width));
    const int top    = static_cast<int>(std::lround(topLeft.uv.y * atlas.Height));
    const int right  = static_cast<int>(std::lround(bottomRight.uv.x * atlas.Width));
    const int bottom = static_cast<int>(std::lround(bottomRight.uv.y * atlas.Height));
    const int alpha  = atlas.Format == ImTextureFormat_RGBA32 ? 3 : 0;
    Coverage seen{std::vector<float>(right - left, 0.0f), std::vector<float>(bottom - top, 0.0f), topLeft.pos, {}};
    for (int y = top; y < bottom; ++y) {
        for (int x = left; x < right; ++x) {
            const float covered = atlas.Pixels[(y * atlas.Width + x) * atlas.BytesPerPixel + alpha] / 255.0f;
            seen.columns[x - left] = std::max(seen.columns[x - left], covered);
            seen.rows[y - top]     = std::max(seen.rows[y - top], covered);
        }
    }
    seen.texel = ImVec2(
        (bottomRight.pos.x - topLeft.pos.x) / static_cast<float>(seen.columns.size()),
        (bottomRight.pos.y - topLeft.pos.y) / static_cast<float>(seen.rows.size())
    );
    return seen;
}

bool isGlyph(const ImDrawList& list, int from) {
    REQUIRE(list.VtxBuffer.Size > from);
    return list.VtxBuffer.Size - from == 4;
}

ImRect verticesOf(const ImDrawList& list, int from) {
    ImRect box(FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX);
    for (int i = from; i < list.VtxBuffer.Size; ++i) box.Add(list.VtxBuffer[i].pos);
    return box;
}

ImVec2 inkDrawn(const ImDrawList& list, int from) {
    if (!isGlyph(list, from)) return verticesOf(list, from).GetCenter();
    const Coverage seen = coverageOf(list, from);
    const Inked across  = inked(seen.columns);
    const Inked down    = inked(seen.rows);
    return ImVec2(
        seen.origin.x + (across.begin + across.end) * 0.5f * seen.texel.x,
        seen.origin.y + (down.begin + down.end) * 0.5f * seen.texel.y
    );
}

// Shapes drawn as lines end in a fringe that fades out, half of it beyond the line's edge.
ImRect inkBox(const ImDrawList& list, int from) {
    if (!isGlyph(list, from)) {
        ImRect box = verticesOf(list, from);
        box.Expand(-list._FringeScale * 0.5f);
        return box;
    }
    const Coverage seen = coverageOf(list, from);
    const Inked across  = halfCovered(seen.columns);
    const Inked down    = halfCovered(seen.rows);
    return ImRect(
        seen.origin.x + across.begin * seen.texel.x,
        seen.origin.y + down.begin * seen.texel.y,
        seen.origin.x + across.end * seen.texel.x,
        seen.origin.y + down.end * seen.texel.y
    );
}

} // namespace

TEST("every icon's ink stands within half a pixel of the middle it is drawn about, at every size a button gives it") {
    Pointer pointer;
    REQUIRE(loadEditorIconFont());
    // The furthest that any ink was from its middle, on each axis.
    float across = 0.0f;
    float down   = 0.0f;
    int   drawn  = 0;
    pointer.frame([&] {
        ImDrawList& list = *ImGui::GetWindowDrawList();
        for (int at = 0; at < static_cast<int>(EditorIcon::None); ++at) {
            // From a caption's glyph to a large button's, centered on a whole pixel and on a half pixel.
            for (float half = 4.0f; half <= 16.0f; half += 0.25f) {
                for (const ImVec2 middle : {ImVec2(200.0f, 200.0f), ImVec2(300.5f, 300.5f)}) {
                    const int from = list.VtxBuffer.Size;
                    drawEditorIcon(&list, static_cast<EditorIcon>(at), middle, half, IM_COL32_WHITE);
                    const ImVec2 ink = inkDrawn(list, from);
                    across = std::max(across, std::fabs(ink.x - middle.x));
                    down   = std::max(down, std::fabs(ink.y - middle.y));
                    ++drawn;
                }
            }
        }
    });
    CHECK(drawn > 0);
    CHECK(across <= 0.5f + 1e-3f);
    CHECK(down <= 0.5f + 1e-3f);
}

TEST("an icon drawn about half size r inks at most 2r across, and the widest icons all of it, at every size a button gives it") {
    Pointer pointer;
    REQUIRE(loadEditorIconFont());
    // At each size, by how much the widest ink was wider and narrower than 2r.
    float wider    = -FLT_MAX;
    float narrower = -FLT_MAX;
    pointer.frame([&] {
        ImDrawList& list = *ImGui::GetWindowDrawList();
        for (float half = 4.0f; half <= 16.0f; half += 0.25f) {
            float widest = 0.0f;
            for (int at = 0; at < static_cast<int>(EditorIcon::None); ++at) {
                const int from = list.VtxBuffer.Size;
                drawEditorIcon(&list, static_cast<EditorIcon>(at), ImVec2(200.0f, 200.0f), half, IM_COL32_WHITE);
                const ImRect ink = inkBox(list, from);
                widest = std::max({widest, ink.GetWidth(), ink.GetHeight()});
            }
            wider    = std::max(wider, widest - 2.0f * half);
            narrower = std::max(narrower, 2.0f * half - widest);
        }
    });
    // The ink is read on the pixel grid, so to within a pixel.
    CHECK(wider <= 1.0f);
    CHECK(narrower <= 1.0f);
}

TEST("the editor's text is Geist, and still draws the Cyrillic and the Greek it drew in Roboto") {
    Pointer pointer;
    loadEditorFonts();

    const ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    REQUIRE(atlas->Fonts.Size == 2);
    ImFont* text    = atlas->Fonts[0];
    ImFont* heading = atlas->Fonts[1];
    CHECK(EditorStyle::headingFont() == heading);
    // A Latin letter, one with a stroke, the Cyrillic Zhe and small Ya, and the Greek Omega, which Geist does not have.
    const ImWchar letters[] = {0x0041, 0x0142, 0x0416, 0x044F, 0x03A9};
    for (ImFont* face : {text, heading}) {
        REQUIRE(face->Sources.Size == 2);
        CHECK(std::string(face->Sources[0]->Name).rfind("Geist-", 0) == 0);
        CHECK(std::string(face->Sources[1]->Name).rfind("Roboto-", 0) == 0);
        for (const ImWchar letter : letters) CHECK(face->IsGlyphInFont(letter));
    }
    EditorStyle::setHeadingFont(nullptr);
}

TEST("no design size, color or share of a color is written as a number in px, IM_COL32, ImVec4 or faded at a call site of the editor's: each is a name of EditorStyle's or of its file") {
    const std::filesystem::path editor = VKM_TEST_EDITOR_DIR;
    const std::string style = (editor / "ui" / "style").generic_string() + "/";
    REQUIRE(std::filesystem::is_directory(editor));

    // A design size as a number, alone or as one of a choice; a color whose parts start with a number; a share between 0 and 1 as a number in a color or in faded; or ImGui's own name for white or black.
    const std::regex written(
        R"(\bpx\(\s*([^()]*[?:]\s*)?-?[0-9.]+f?\s*[:)])"
        R"(|IM_COL32\(\s*[0-9])"
        R"(|ImVec4(\s+\w+)?\s*[({]\s*-?[0-9.])"
        R"(|(ImVec4(\s+\w+)?\s*[({]|\bfaded\()[^(){}]*[,?:]\s*0?\.[0-9]*[1-9][0-9]*f?\s*[,:)}])"
        R"(|IM_COL32_(WHITE|BLACK))"
    );
    // A constant's declaration, with its name in capitals, gives one a name.
    const std::regex named(R"(^\s*(inline\s+|static\s+)*constexpr\s+[\w:]+\s+[A-Z][A-Z0-9_]*\s*[=({])");

    std::vector<std::string> found;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(editor)) {
        const std::filesystem::path& path = entry.path();
        const std::string extension = path.extension().string();
        if (!entry.is_regular_file() || (extension != ".h" && extension != ".cpp")) continue;
        if (path.generic_string().rfind(style, 0) == 0) continue;
        std::ifstream file(path);
        std::string   line;
        for (int number = 1; std::getline(file, line); ++number) {
            const std::string code = line.substr(0, line.find("//"));
            if (!std::regex_search(code, written) || std::regex_search(code, named)) continue;
            found.push_back(
                std::filesystem::relative(path, editor).generic_string() + ":" + std::to_string(number)
            );
        }
    }
    std::sort(found.begin(), found.end());
    CHECK(found == std::vector<std::string>{});
}
