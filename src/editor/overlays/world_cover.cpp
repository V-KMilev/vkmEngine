#include "overlays/world_cover.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <string>
#include <string_view>

#include <imgui.h>

#include "core/frame/loading_frame.h"
#include "core/frame_context.h"
#include "editor_state.h"
#include "io/asset/engine_images.h"
#include "preview/picture_image.h"
#include "preview/preview_framing.h"
#include "session/scene_session.h"
#include "system/render/editor_render_hooks.h"
#include "ui/editor_context.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/surfaces.h"
#include "ui/widgets/text_lines.h"

namespace Vkm::Engine::WorldCover {

namespace {

using Stage = LoadingFrame::Stage;

constexpr Stage STEPS[] = {Stage::Programs, Stage::Assets, Stage::Lighting};  ///< From left to right.

// In design pixels, with positions from the middle of the view.
constexpr float MARK_TALL   = 150.0f;  ///< With its words.
constexpr float MARK_TOP    = -210.0f;
constexpr float TITLE_AT    = 6.0f;    ///< The middle of the project's name.
constexpr float SCENE_AT    = 32.0f;   ///< The middle of the scene's name.
constexpr float BAR_AT      = 70.0f;   ///< The top of the steps' bars.
constexpr float BAR_TALL    = 4.0f;
constexpr float WORDS_AT    = 90.0f;   ///< The middle of a step's words.
constexpr float COUNT_AT    = 108.0f;  ///< The middle of the percentage and the count.
constexpr float STEP_WIDE   = 150.0f;  ///< The least width of a step's column.
constexpr float STEP_GAP    = 6.0f;
constexpr float BLOCK_WIDE  = 640.0f;  ///< The width of the three steps with a margin. In a narrower view everything is drawn smaller.
constexpr float BLOCK_TALL  = 360.0f;  ///< The height of everything with a margin. In a shorter view everything is drawn smaller.
constexpr float GLOW_UP     = -90.0f;  ///< The middle of the glow.
constexpr float GLOW_WIDE   = 420.0f;  ///< How far the glow reaches to each side.
constexpr float GLOW_TALL   = 300.0f;
constexpr float GLOW_ALPHA  = 0.16f;   ///< At the middle of the glow.
constexpr float DONE_ALPHA  = 0.55f;   ///< Of the bar of a step that is done.

std::string_view stemOf(std::string_view path) {
    const size_t slash = path.find_last_of("/\\");
    if (slash != std::string_view::npos) path.remove_prefix(slash + 1);
    const size_t dot = path.rfind('.');
    return dot == std::string_view::npos ? path : path.substr(0, dot);
}

struct TextStyle {
    ImFont* font = nullptr;
    float   size = 0.0f;
    ImU32   ink  = 0;
};

void centered(ImDrawList* dl, const TextStyle& style, ImVec2 at, std::string_view text) {
    const char*  end  = text.data() + text.size();
    const ImVec2 wide = style.font->CalcTextSizeA(style.size, FLT_MAX, 0.0f, text.data(), end);
    dl->AddText(
        style.font,
        style.size,
        ImVec2(std::round(at.x - wide.x * 0.5f), std::round(at.y - wide.y * 0.5f)),
        style.ink,
        text.data(),
        end
    );
}

enum class Standing { Done, AtWork, Pending };

Standing standingOf(Stage step, Stage stage) {
    // A world that has not arrived yet counts as at the beginning of its assets' step.
    const Stage working = stage == Stage::Expected ? Stage::Assets : stage;
    if (working == Stage::Ready) return Standing::Done;
    if (step == working) return Standing::AtWork;
    for (const Stage s : STEPS) {
        if (s == working) return Standing::Pending;
        if (s == step) return Standing::Done;
    }
    return Standing::Pending;
}

float shareOf(Standing standing, const LoadingFrame& loading) {
    if (standing == Standing::Done) return 1.0f;
    if (standing != Standing::AtWork || loading.total == 0) return 0.0f;
    return static_cast<float>(loading.done) / static_cast<float>(loading.total);
}

struct Layout {
    ImDrawList* dl;
    ImVec2      min;
    ImVec2      max;
    float       cx;
    float       cy;
    float       k;        ///< The scale of the whole block, at most 1.
    float       shown;    ///< The opacity of the cover.
    float       content;  ///< The opacity of what is drawn on the cover.
    ImFont*     text;
    float       caption;  ///< The font size of the steps' words.

    float pixels(float units) const { return std::round(EditorStyle::px(units) * k); }

    ImU32 ink(const ImVec4& color) const {
        return ImGui::GetColorU32(EditorStyle::faded(color, color.w * content));
    }
};

Layout layoutOf(const EditorContext& ec, const LoadingFrame& loading) {
    const ImVec2 min = ec.viewportPos;
    const ImVec2 max(min.x + ec.viewportSize.x, min.y + ec.viewportSize.y);
    const float tallK = ec.viewportSize.y / EditorStyle::px(BLOCK_TALL);
    const float k     = std::min({1.0f, tallK, ec.viewportSize.x / EditorStyle::px(BLOCK_WIDE)});
    return Layout{
        ImGui::GetWindowDrawList(),
        min,
        max,
        std::round((min.x + max.x) * 0.5f),
        std::round((min.y + max.y) * 0.5f),
        k,
        loading.opacity,
        loading.opacity * loading.content,
        ImGui::GetFont(),
        EditorStyle::CAPTION_FONT_SIZE * EditorStyle::designScale() * k
    };
}

void drawBackdrop(const Layout& layout) {
    const float round = EditorStyle::px(EditorStyle::RADIUS_ISLAND);
    const ImU32 back  = ImGui::GetColorU32(EditorStyle::hexColor(PREVIEW_SHADE, layout.shown));
    layout.dl->AddRectFilled(layout.min, layout.max, back, round);
    const ImVec4 ember = EditorStyle::faded(EditorStyle::ACCENT, GLOW_ALPHA * layout.shown);
    const ImVec2 middle(layout.cx, layout.cy + layout.pixels(GLOW_UP));
    glow(layout.dl, middle, ImVec2(layout.pixels(GLOW_WIDE), layout.pixels(GLOW_TALL)), ember);
}

void drawMark(const EditorContext& ec, const Layout& layout) {
    const UploadedImage mark = ec.hooks.engineImage(EngineImages::EDITOR_LOGO);
    if (!mark.texture) return;
    const float  tall = layout.pixels(MARK_TALL);
    const float  wide = std::round(tall * static_cast<float>(mark.size.x) / static_cast<float>(mark.size.y));
    const ImVec2 corner(std::round(layout.cx - wide * 0.5f), layout.cy + layout.pixels(MARK_TOP));
    const ImU32 ink = ImGui::GetColorU32(EditorStyle::faded(EditorStyle::ACCENT, layout.content));
    addPicture(layout.dl, mark.texture, {corner, ImVec2(corner.x + wide, corner.y + tall)}, ink);
}

void drawTitles(const EditorContext& ec, const Layout& layout) {
    ImFont* heading = EditorStyle::headingFont();
    if (!heading) heading = ImGui::GetFont();
    const std::string& name = ec.frame.project.name;
    const std::string_view project = name.empty() ? "Untitled project" : std::string_view(name);
    const std::string_view scene   = stemOf(ec.session.opening(ec.state.document));
    const float scale = EditorStyle::designScale() * layout.k;

    const float titleSize = EditorStyle::TITLE_FONT_SIZE * scale;
    const float titleY    = layout.cy + layout.pixels(TITLE_AT);
    centered(layout.dl, {heading, titleSize, layout.ink(EditorStyle::TEXT)}, {layout.cx, titleY}, project);
    if (scene.empty()) return;
    const float sceneSize = EditorStyle::REFERENCE_FONT_SIZE * scale;
    const float sceneY    = layout.cy + layout.pixels(SCENE_AT);
    const ImU32 sceneInk  = layout.ink(EditorStyle::TEXT_LABEL);
    centered(layout.dl, {layout.text, sceneSize, sceneInk}, {layout.cx, sceneY}, scene);
}

struct Column {
    float x;
    float wide;
};

void drawCount(const Layout& layout, const LoadingFrame& loading, float share, Column column) {
    char percent[8];
    std::snprintf(percent, sizeof(percent), "%d%%", static_cast<int>(share * 100.0f));
    const CountText counted = countText(loading.done, loading.total);
    const float lineTall = layout.text->CalcTextSizeA(layout.caption, FLT_MAX, 0.0f, "A").y;
    const float countY   = std::round(layout.cy + layout.pixels(COUNT_AT) - lineTall * 0.5f);
    const float countW   = layout.text->CalcTextSizeA(layout.caption, FLT_MAX, 0.0f, counted.buf).x;
    const ImU32 label = layout.ink(EditorStyle::TEXT_LABEL);
    const ImVec2    right(std::round(column.x + column.wide - countW), countY);
    layout.dl->AddText(layout.text, layout.caption, ImVec2(column.x, countY), label, percent);
    layout.dl->AddText(layout.text, layout.caption, right, label, counted.buf);
}

void drawStep(const Layout& layout, const LoadingFrame& loading, Stage step, Column column) {
    const Standing standing = standingOf(step, loading.stage);
    const float share   = shareOf(standing, loading);
    const float barY    = layout.cy + layout.pixels(BAR_AT);
    const float radius  = layout.pixels(BAR_TALL) * 0.5f;
    const float barFoot = barY + layout.pixels(BAR_TALL);

    const ImVec2 barMin(column.x, barY);
    const ImVec2 barMax(column.x + column.wide, barFoot);
    layout.dl->AddRectFilled(barMin, barMax, layout.ink(EditorStyle::RAISED), radius);
    if (share > 0.0f) {
        const ImVec4  doneFill = EditorStyle::faded(EditorStyle::ACCENT, DONE_ALPHA);
        const ImVec4& fill     = standing == Standing::Done ? doneFill : EditorStyle::ACCENT;
        const ImVec2  filled(column.x + std::round(column.wide * share), barFoot);
        layout.dl->AddRectFilled(barMin, filled, layout.ink(fill), radius);
    }
    const ImVec4& words    = standing == Standing::AtWork ? EditorStyle::TEXT : EditorStyle::TEXT_SECONDARY;
    const float   lineTall = layout.text->CalcTextSizeA(layout.caption, FLT_MAX, 0.0f, "A").y;
    const ImVec2  wordsAt(column.x, std::round(layout.cy + layout.pixels(WORDS_AT) - lineTall * 0.5f));
    layout.dl->AddText(layout.text, layout.caption, wordsAt, layout.ink(words), stageWords(step));
    if (standing == Standing::AtWork && loading.total > 0) drawCount(layout, loading, share, column);
}

void drawSteps(const Layout& layout, const LoadingFrame& loading) {
    float wide = layout.pixels(STEP_WIDE);
    for (const Stage step : STEPS) {
        const float words = layout.text->CalcTextSizeA(layout.caption, FLT_MAX, 0.0f, stageWords(step)).x;
        wide = std::max(wide, std::ceil(words));
    }
    const float gap  = layout.pixels(STEP_GAP);
    const float left = std::round(layout.cx - (3.0f * wide + 2.0f * gap) * 0.5f);
    for (size_t i = 0; i < std::size(STEPS); ++i) {
        drawStep(layout, loading, STEPS[i], {left + static_cast<float>(i) * (wide + gap), wide});
    }
}

} // namespace

void draw(const EditorContext& ec, const LoadingFrame& loading) {
    if (loading.opacity <= 0.0f) return;
    const Layout layout = layoutOf(ec, loading);
    drawBackdrop(layout);
    drawMark(ec, layout);
    drawTitles(ec, layout);
    drawSteps(layout, loading);

    const ImVec4& strong = EditorStyle::HAIRLINE_STRONG;
    const ImVec4  edge   = EditorStyle::faded(strong, strong.w * layout.shown);
    const float   round  = EditorStyle::px(EditorStyle::RADIUS_ISLAND);
    layout.dl->AddRect(layout.min, layout.max, ImGui::GetColorU32(edge), round);
}

} // namespace Vkm::Engine::WorldCover
