#include "ui/widgets/surfaces.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

#include <imgui.h>
#include <glm/gtc/constants.hpp>

#include "io/asset/engine_assets.h"
#include "preview/picture_image.h"
#include "system/loading/loading_system.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/text_lines.h"

namespace Vkm::Engine {

namespace {

// In design pixels.
constexpr float EMPTY_GLYPH   = 56.0f;  ///< The square that holds the icon of an empty panel.
constexpr float EMPTY_SPACING = 24.0f;  ///< All the gaps between the icon, the text and the buttons.

// In design pixels.
constexpr float BADGE_PAD = 3.0f;  ///< Inside a tile's badge, and from the badge to the tile's corner.
constexpr float RING_OUT  = 2.0f;  ///< How far outside a selected tile its ring stands, and how thick it is.

} // namespace

void emptyStateHeading(EditorIcon icon, const char* headline, const char* detail, int actionRows) {
    const ImVec2 region   = ImGui::GetContentRegionAvail();
    const float glyphSize = EditorStyle::px(EMPTY_GLYPH);
    const float lineH     = ImGui::GetTextLineHeightWithSpacing();
    const float blockH    = glyphSize + lineH * 2.0f
        + ImGui::GetFrameHeight() * static_cast<float>(actionRows)
        + EditorStyle::px(EMPTY_SPACING);
    ImGui::Dummy(ImVec2(0.0f, std::max(0.0f, (region.y - blockH) * 0.35f)));

    const ImVec2 cur = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(0.0f, glyphSize));
    drawEditorIcon(
        ImGui::GetWindowDrawList(),
        icon,
        ImVec2(cur.x + region.x * 0.5f, cur.y + glyphSize * 0.5f),
        glyphSize * 0.40f,
        ImGui::GetColorU32(ImGuiCol_TextDisabled)
    );

    ImGui::Spacing();
    EditorStyle::pushTitleFont();
    centerNextItem(ImGui::CalcTextSize(headline).x);
    ImGui::TextUnformatted(headline);
    ImGui::PopFont();
    const float detailW = ImGui::CalcTextSize(detail).x;
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    if (detailW <= region.x) {
        centerNextItem(detailW);
        ImGui::TextUnformatted(detail);
    } else {
        ImGui::TextWrapped("%s", detail);
    }
    ImGui::PopStyleColor();
    ImGui::Spacing();
}

namespace {

// The width of its name's bar in design pixels, and whether it is indented.
struct RowPlate {
    float wide;
    bool  child;
};

constexpr float GLYPH_PLATE_ROUND = 4.0f;  ///< The corner radius of a placeholder's icon plate, in design pixels.

constexpr RowPlate ROW_PLATES[] = {
    {92.0f, false}, {70.0f, false}, {110.0f, false}, {84.0f, false}, {84.0f, false}, {128.0f, true},
    {104.0f, true}, {118.0f, false}, {96.0f, false}, {132.0f, false}, {60.0f, false}, {88.0f, false},
    {74.0f, true}, {140.0f, true}, {100.0f, true}, {66.0f, false}, {122.0f, false}, {90.0f, false},
};

struct Sheen {
    float middle;  ///< In screen pixels.
    float reach;   ///< How far it reaches to each side of its middle.
};

Sheen sheenAcross(float left, float width) {
    const float reach = EditorStyle::px(EditorStyle::SHEEN_WIDE) * 0.5f;
    return {sheenMiddle(ImGui::GetTime(), left, width, reach), reach};
}

ImU32 colorAt(const Sheen& sheen, float x) {
    const float share = std::max(0.0f, 1.0f - std::abs(x - sheen.middle) / sheen.reach);
    return ImGui::GetColorU32(EditorStyle::faded(EditorStyle::SHEEN, EditorStyle::SHEEN.w * share));
}

void addPlate(const Sheen& sheen, ImVec2 min, ImVec2 max, float rounding) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(min, max, ImGui::GetColorU32(EditorStyle::PLATE), rounding);

    // The light is linear in x to each side of its middle, so one quad a side blends it exactly. A rounded end is narrow enough for one color.
    const float left  = std::ceil(min.x + rounding + 1.0f);
    const float right = std::floor(max.x - rounding - 1.0f);
    dl->AddRectFilled(min, ImVec2(left, max.y), colorAt(sheen, left), rounding, ImDrawFlags_RoundCornersLeft);
    dl->AddRectFilled(ImVec2(right, min.y), max, colorAt(sheen, right), rounding, ImDrawFlags_RoundCornersRight);
    const float start = std::clamp(sheen.middle - sheen.reach, left, right);
    const float peak  = std::clamp(sheen.middle, left, right);
    const float end   = std::clamp(sheen.middle + sheen.reach, left, right);
    for (const auto& [from, to] : {std::pair(start, peak), std::pair(peak, end)}) {
        const ImU32 fromColor = colorAt(sheen, from);
        const ImU32 toColor   = colorAt(sheen, to);
        dl->AddRectFilledMultiColor(ImVec2(from, min.y), ImVec2(to, max.y), fromColor, toColor, toColor, fromColor);
    }
}

} // namespace

void rowPlates() {
    const ImVec2 at     = ImGui::GetCursorScreenPos();
    const ImVec2 room   = ImGui::GetContentRegionAvail();
    const float  row    = EditorStyle::px(EditorStyle::LIST_ROW);
    const float  glyph  = std::round(ImGui::GetTextLineHeight() * 0.8f);
    const float  bar    = std::round(ImGui::GetTextLineHeight() * 0.6f);
    const float  gap    = EditorStyle::px(EditorStyle::PAD);
    const Sheen  sheen  = sheenAcross(at.x, room.x);
    const float  left   = at.x + EditorStyle::px(EditorStyle::ROW_INSET + EditorStyle::PAD);
    const float  round  = EditorStyle::px(GLYPH_PLATE_ROUND);
    const size_t rows   = std::min(std::size(ROW_PLATES), static_cast<size_t>(std::max(0.0f, room.y / row)));
    for (size_t i = 0; i < rows; ++i) {
        const RowPlate& plate = ROW_PLATES[i];
        const float x     = left + (plate.child ? EditorStyle::px(EditorStyle::INDENT) : 0.0f);
        const float mid   = at.y + row * (static_cast<float>(i) + 0.5f);
        const float nameX = x + glyph + gap;
        addPlate(sheen, ImVec2(x, mid - glyph * 0.5f), ImVec2(x + glyph, mid + glyph * 0.5f), round);
        const ImVec2 nameEnd(nameX + EditorStyle::px(plate.wide), mid + bar * 0.5f);
        addPlate(sheen, ImVec2(nameX, mid - bar * 0.5f), nameEnd, bar * 0.5f);
    }
    ImGui::Dummy(ImVec2(0.0f, row * static_cast<float>(rows)));
}

void tilePlates(float face) {
    const ImVec2 at    = ImGui::GetCursorScreenPos();
    const ImVec2 room  = ImGui::GetContentRegionAvail();
    const ImVec2 space = ImGui::GetStyle().ItemSpacing;
    const float line   = ImGui::GetTextLineHeightWithSpacing();
    const float bar    = std::round(ImGui::GetTextLineHeight() * 0.5f);
    const float inset  = std::round(face * 0.17f);
    const Sheen sheen  = sheenAcross(at.x, room.x);
    const int cols     = tileColumns(face);
    const int rows     = std::max(1, static_cast<int>((room.y + space.y) / (face + line + space.y)));
    const float round  = EditorStyle::px(EditorStyle::RADIUS_POPUP);
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            const float x   = at.x + static_cast<float>(c) * (face + space.x);
            const float y   = at.y + static_cast<float>(r) * (face + line + space.y);
            const float mid = y + face + line * 0.5f;
            addPlate(sheen, ImVec2(x, y), ImVec2(x + face, y + face), round);
            const ImVec2 caption(x + face - inset, mid + bar * 0.5f);
            addPlate(sheen, ImVec2(x + inset, mid - bar * 0.5f), caption, bar * 0.5f);
        }
    }
}

float sheenMiddle(double seconds, float left, float width, float reach) {
    const double period = LoadingSystem::SHEEN_SECONDS;
    const auto   share  = static_cast<float>(std::fmod(seconds, period) / period);
    return left - reach + share * (width + 2.0f * reach);
}


bool tile(const char* id, const TileFace& face, float edge, bool on, const char* caption) {
    ImGui::PushID(id);
    if (caption) ImGui::BeginGroup();
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const ImVec2 max(min.x + edge, min.y + edge);
    ImGui::SetNextItemAllowOverlap();
    const bool clicked = ImGui::InvisibleButton("##face", ImVec2(edge, edge));
    const bool hovered = ImGui::IsItemHovered();

    ImDrawList* dl    = ImGui::GetWindowDrawList();
    const float round = EditorStyle::px(EditorStyle::RADIUS_POPUP);
    const float inset = std::floor(edge * 0.07f);
    dl->AddRectFilled(
        min,
        max,
        ImGui::GetColorU32(hovered ? EditorStyle::HOVERED : EditorStyle::RAISED),
        round
    );
    if (face.picture) {
        const ImU32 shade = ImGui::GetColorU32(face.tint);
        const ImVec2 from(min.x + inset, min.y + inset);
        const ImVec2 to(max.x - inset, max.y - inset);
        addPicture(dl, face.picture, {from, to, round - inset * 0.5f}, shade);
    } else {
        ImVec4 ink = EditorStyle::TEXT_LABEL;
        ink = ImVec4(ink.x * face.tint.x, ink.y * face.tint.y, ink.z * face.tint.z, ink.w * face.tint.w);
        const ImVec2 center((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f);
        drawEditorIcon(dl, face.glyph, center, edge * 0.22f, ImGui::GetColorU32(ink));
    }
    if (face.badge) {
        const ImVec2 text = ImGui::CalcTextSize(face.badge);
        const float  pad  = EditorStyle::px(BADGE_PAD);
        const ImVec2 corner(min.x + pad + text.x + 2.0f * pad, min.y + pad + text.y);
        const ImU32 back = ImGui::GetColorU32(EditorStyle::OVERLAY_BG);
        dl->AddRectFilled(ImVec2(min.x + pad, min.y + pad), corner, back, pad);
        dl->AddText(ImVec2(min.x + 2.0f * pad, min.y + pad), ImGui::GetColorU32(ImGuiCol_Text), face.badge);
    }
    if (on) pickedRing(dl, min, max, round);

    if (caption) {
        if (!on) ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::TEXT_LABEL);
        EditorStyle::pushCaptionFont();
        clippedLine(caption, edge, false);
        ImGui::PopFont();
        if (!on) ImGui::PopStyleColor();
        ImGui::EndGroup();
    }
    ImGui::PopID();
    return clicked;
}

void pickedRing(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding) {
    const float out   = EditorStyle::px(RING_OUT);
    const ImU32 color = ImGui::GetColorU32(EditorStyle::ACCENT);
    const ImVec2 from(min.x - out, min.y - out);
    const ImVec2 to(max.x + out, max.y + out);
    dl->AddRect(from, to, color, rounding + out, 0, out);
}

int tileColumns(float face) {
    // The last tile needs no gap after it.
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    return std::max(1, static_cast<int>((ImGui::GetContentRegionAvail().x + gap) / (face + gap)));
}

bool pictureSlot(const char* id, GpuTextureId picture, float side) {
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const ImVec2 max(min.x + side, min.y + side);
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(side, side));
    const bool hovered = ImGui::IsItemHovered();

    ImDrawList* dl    = ImGui::GetWindowDrawList();
    const float round = EditorStyle::px(EditorStyle::RADIUS_FIELD);
    const ImU32 fill  = ImGui::GetColorU32(hovered ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg);
    dl->AddRectFilled(min, max, fill, round);
    if (picture) {
        const ImVec2 from(min.x + 1.0f, min.y + 1.0f);
        const ImVec2 to(max.x - 1.0f, max.y - 1.0f);
        addPicture(dl, picture, {from, to, round - 1.0f}, EditorStyle::WHITE_U32);
    } else {
        const ImVec4& ink = hovered ? EditorStyle::TEXT_LABEL : EditorStyle::TEXT_SECONDARY;
        const ImVec2 center((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f);
        drawEditorIcon(dl, EditorIcon::Plus, center, side * 0.22f, ImGui::GetColorU32(ink));
    }
    dl->AddRect(min, max, ImGui::GetColorU32(ImGuiCol_Border), round);
    return clicked;
}

namespace {

constexpr float TAB_PILL_REACH = 2.0f;  ///< How far a tab's highlight reaches past each end of the tab, in design pixels.

} // namespace

void tabPill(ImDrawList* dl, ImVec2 min, ImVec2 max, bool shown) {
    const float height = EditorStyle::px(EditorStyle::FIELD_HEIGHT);
    const float reach  = EditorStyle::px(TAB_PILL_REACH);
    const float round  = EditorStyle::px(EditorStyle::RADIUS_BUTTON);
    const float inset  = std::max(std::trunc((max.y - min.y - height) * 0.5f), 1.0f);
    const ImVec2 from(min.x - reach, min.y + inset);
    const ImVec2 to(max.x + reach, std::min(min.y + inset + height, max.y - inset));
    const ImU32 hover = ImGui::GetColorU32(ImGuiCol_HeaderHovered);
    dl->AddRectFilled(from, to, shown ? ImGui::GetColorU32(EditorStyle::RAISED) : hover, round);
    if (shown) dl->AddRect(from, to, ImGui::GetColorU32(EditorStyle::HAIRLINE), round);
}

void glow(ImDrawList* dl, ImVec2 center, ImVec2 radius, const ImVec4& color) {
    // A mesh of rings whose alpha falls off as (1 - t^2)^2 from the center to the rim, so that no edge shows between two rings.
    constexpr int RINGS    = 4;
    constexpr int SEGMENTS = 48;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(SEGMENTS * 3 + (RINGS - 1) * SEGMENTS * 6, 1 + RINGS * SEGMENTS);
    const auto base = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
    dl->PrimWriteVtx(center, uv, ImGui::GetColorU32(color));
    for (int ring = 1; ring <= RINGS; ++ring) {
        const float t    = static_cast<float>(ring) / static_cast<float>(RINGS);
        const float fall = (1.0f - t * t) * (1.0f - t * t);
        const ImU32 ink  = ImGui::GetColorU32(EditorStyle::faded(color, color.w * fall));
        for (int s = 0; s < SEGMENTS; ++s) {
            const float a = glm::two_pi<float>() * static_cast<float>(s) / static_cast<float>(SEGMENTS);
            const ImVec2 at(center.x + std::cos(a) * radius.x * t, center.y + std::sin(a) * radius.y * t);
            dl->PrimWriteVtx(at, uv, ink);
        }
    }
    for (int s = 0; s < SEGMENTS; ++s) {
        const int next = (s + 1) % SEGMENTS;
        dl->PrimWriteIdx(base);
        dl->PrimWriteIdx(static_cast<ImDrawIdx>(base + 1 + s));
        dl->PrimWriteIdx(static_cast<ImDrawIdx>(base + 1 + next));
    }
    for (int ring = 1; ring < RINGS; ++ring) {
        const int inner = 1 + (ring - 1) * SEGMENTS;
        const int outer = 1 + ring * SEGMENTS;
        for (int s = 0; s < SEGMENTS; ++s) {
            const int next = (s + 1) % SEGMENTS;
            dl->PrimWriteIdx(static_cast<ImDrawIdx>(base + inner + s));
            dl->PrimWriteIdx(static_cast<ImDrawIdx>(base + outer + s));
            dl->PrimWriteIdx(static_cast<ImDrawIdx>(base + outer + next));
            dl->PrimWriteIdx(static_cast<ImDrawIdx>(base + inner + s));
            dl->PrimWriteIdx(static_cast<ImDrawIdx>(base + outer + next));
            dl->PrimWriteIdx(static_cast<ImDrawIdx>(base + inner + next));
        }
    }
}


bool drawEngineMark(EditorRenderHooks& hooks, float side) {
    const UploadedImage mark = hooks.engineImage(EngineImages::EDITOR_MARK);
    if (!mark.texture) return false;
    pictureItem(mark.texture, ImVec2(side, side), EditorStyle::WHITE_U32);
    return true;
}

} // namespace Vkm::Engine
