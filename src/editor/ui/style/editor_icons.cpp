#define VKM_LOG_CATEGORY "EDITOR"

#include "ui/style/editor_icons.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "vkm_log/logger.h"

#include "base/math/axes.h"
#include "base/utf8.h"
#include "ui/style/editor_fonts.h"
#include "ui/style/editor_style.h"
#include "ui/style/editor_tips.h"

namespace Vkm::Engine {

namespace {

ImFont* g_iconFont = nullptr;

constexpr float SIGN        = 11.0f;  ///< The height of a play control's sign, in design pixels.
constexpr float CAMERA_SIGN = 12.0f;  ///< The same for Eject's camera.

struct IconGlyph {
    EditorIcon icon;
    ImWchar    codepoint;
};

constexpr IconGlyph ICON_GLYPHS[] = {
    {EditorIcon::Select,       0xe1c3},  // mouse-pointer-2
    {EditorIcon::Move,         0xe121},  // move
    {EditorIcon::Rotate,       0xe149},  // rotate-cw
    {EditorIcon::Scale,        0xe2ec},  // scaling
    {EditorIcon::SpaceLocal,   0xe2fe},  // axis-3d
    {EditorIcon::SpaceWorld,   0xe0e8},  // globe
    {EditorIcon::Snap,         0xe2b5},  // magnet
    {EditorIcon::Focus,        0xe29e},  // focus
    {EditorIcon::Trash,        0xe18e},  // trash-2
    {EditorIcon::Key,          0xe2d2},  // diamond (keyframe)
    {EditorIcon::Plus,         0xe13d},  // plus
    {EditorIcon::Cross,        0xe1b2},  // x
    {EditorIcon::Entity,       0xe061},  // box
    {EditorIcon::Mesh,         0xe524},  // cuboid
    {EditorIcon::Camera,       0xe1a5},  // video
    {EditorIcon::LightDir,     0xe178},  // sun
    {EditorIcon::LightPoint,   0xe1c2},  // lightbulb
    {EditorIcon::LightSpot,    0xe0d3},  // flashlight
    {EditorIcon::Anim,         0xe0d0},  // film
    {EditorIcon::Probe,        0xe3e7},  // orbit
    {EditorIcon::Volume,       0xe0e9},  // grid-3x3
    {EditorIcon::Decal,        0xe302},  // sticker
    {EditorIcon::Particle,     0xe412},  // sparkles
    {EditorIcon::UIWidget,     0xe426},  // app-window
    {EditorIcon::Audio,        0xe1ab},  // volume-2
    {EditorIcon::Audio2D,      0xe1a9},  // volume
    {EditorIcon::Listener,     0xe382},  // ear
    {EditorIcon::UICanvas,     0xe291},  // frame
    {EditorIcon::UIText,       0xe198},  // type
    {EditorIcon::UIImage,      0xe0f6},  // image
    {EditorIcon::UIButton,     0xe202},  // square-mouse-pointer
    {EditorIcon::UIScroll,     0xe2ed},  // scroll
    {EditorIcon::UISlider,     0xe29a},  // sliders-horizontal
    {EditorIcon::UIToggle,     0xe18c},  // toggle-right
    {EditorIcon::UIChoice,     0xe293},  // chevrons-left-right
    {EditorIcon::Cube,         0xe061},  // box
    {EditorIcon::Sphere,       0xe076},  // circle
    {EditorIcon::Cylinder,     0xe525},  // cylinder
    {EditorIcon::Plane,        0xe167},  // square
    {EditorIcon::Pyramid,      0xe52c},  // pyramid
    {EditorIcon::Cone,         0xe523},  // cone
    {EditorIcon::Triangle,     0xe192},  // triangle
    {EditorIcon::Empty,        0xe4b0},  // circle-dashed
    {EditorIcon::Import,       0xe22f},  // import
    {EditorIcon::Colliders,    0xe1cb},  // box-select
    {EditorIcon::Material,     0xe1dd},  // palette
    {EditorIcon::Texture,      0xe0f6},  // image
    {EditorIcon::Skeleton,     0xe358},  // bone
    {EditorIcon::Character,    0xe21e},  // person-standing
    {EditorIcon::Ragdoll,      0xe358},  // bone
    {EditorIcon::Joint,        0xe103},  // link-2
    {EditorIcon::Prefab,       0xe129},  // package
    {EditorIcon::Socket,       0xe12d},  // paperclip
    {EditorIcon::Frame,        0xe257},  // scan
    {EditorIcon::Perspective,  0xe524},  // cuboid
    {EditorIcon::Orthographic, 0},       // drawn: drawObliqueBox
    {EditorIcon::Terrain,      0xe231},  // mountain
    {EditorIcon::Raise,        0xe1e4},  // arrow-big-up
    {EditorIcon::Lower,        0xe1e1},  // arrow-big-down
    {EditorIcon::Smooth,       0xe38b},  // spline
    {EditorIcon::Flatten,      0xe43c},  // fold-vertical
    {EditorIcon::Paint,        0xe2e7},  // paintbrush
    {EditorIcon::Plants,       0xe1eb},  // sprout
    {EditorIcon::Info,         0xe0f9},  // info
    {EditorIcon::Warning,      0xe193},  // alert-triangle
    {EditorIcon::Error,        0xe084},  // circle-x
    {EditorIcon::Check,        0xe07c},  // check-circle
    {EditorIcon::More,         0xe0b7},  // ellipsis-vertical
    {EditorIcon::Search,       0xe151},  // search
    {EditorIcon::Copy,         0xe09e},  // copy
    {EditorIcon::Terminal,     0xe181},  // terminal
    {EditorIcon::ArrowDown,    0xe042},  // arrow-down
    {EditorIcon::ArrowUp,      0xe04a},  // arrow-up
    {EditorIcon::ChevronDown,  0xe06d},  // chevron-down
    {EditorIcon::ChevronRight, 0xe06f},  // chevron-right
    {EditorIcon::Ellipsis,     0xe0b6},  // ellipsis
    {EditorIcon::Weight,       0xe530},  // weight
    {EditorIcon::Script,       0xe0c3},  // file-code
    {EditorIcon::Levels,       0xe52a},  // layers-2
    {EditorIcon::Water,        0xe283},  // waves-horizontal
    {EditorIcon::Fog,          0xe214},  // cloud-fog
    {EditorIcon::NetLocal,     0xe45d},  // unplug
    {EditorIcon::Eye,          0xe0ba},  // eye
    {EditorIcon::EyeOff,       0xe0bb},  // eye-off
    {EditorIcon::Lock,         0xe10b},  // lock
    {EditorIcon::LockOpen,     0xe10c},  // lock-open
    {EditorIcon::Display,      0xe11d},  // monitor
    {EditorIcon::Keyboard,     0xe284},  // keyboard
    {EditorIcon::Folder,       0xe0d7},  // folder
    {EditorIcon::Network,      0xe125},  // network
    {EditorIcon::Gamepad,      0xe0df},  // gamepad-2
    {EditorIcon::None,         0},       // no glyph
};  ///< In EditorIcon's order.

constexpr bool glyphsComplete() {
    if (std::size(ICON_GLYPHS) != static_cast<size_t>(EditorIcon::Count)) return false;
    for (size_t i = 0; i < std::size(ICON_GLYPHS); ++i) {
        if (static_cast<size_t>(ICON_GLYPHS[i].icon) != i) return false;
    }
    return true;
}
static_assert(glyphsComplete(), "every EditorIcon has its row in ICON_GLYPHS, in order");

ImWchar iconCodepoint(EditorIcon icon) {
    const auto at = static_cast<size_t>(icon);
    return at < std::size(ICON_GLYPHS) ? ICON_GLYPHS[at].codepoint : 0;
}

struct InkSpan {
    float begin = 0.0f;
    float end   = 0.0f;
};

InkSpan inkSpan(const std::vector<float>& most) {
    size_t first = 0;
    while (first < most.size() && most[first] == 0.0f) ++first;
    size_t last = most.size();
    while (last > first && most[last - 1] == 0.0f) --last;
    if (first == last) return {0.0f, static_cast<float>(most.size())};
    return {static_cast<float>(first) + 1.0f - most[first], static_cast<float>(last - 1) + most[last - 1]};
}

// Lucide gives every glyph the same box whatever its shape.
ImVec2 readInkCenter(const ImFontGlyph& glyph) {
    const ImTextureData& atlas = *g_iconFont->OwnerAtlas->TexData;
    const int left   = static_cast<int>(std::lround(glyph.U0 * atlas.Width));
    const int top    = static_cast<int>(std::lround(glyph.V0 * atlas.Height));
    const int right  = static_cast<int>(std::lround(glyph.U1 * atlas.Width));
    const int bottom = static_cast<int>(std::lround(glyph.V1 * atlas.Height));
    const int alpha  = atlas.Format == ImTextureFormat_RGBA32 ? 3 : 0;

    std::vector<float> columns(right - left, 0.0f);
    std::vector<float> rows(bottom - top, 0.0f);
    for (int y = top; y < bottom; ++y) {
        for (int x = left; x < right; ++x) {
            const float covered = atlas.Pixels[(y * atlas.Width + x) * atlas.BytesPerPixel + alpha] / 255.0f;
            columns[x - left] = std::max(columns[x - left], covered);
            rows[y - top]     = std::max(rows[y - top], covered);
        }
    }
    const InkSpan across = inkSpan(columns);
    const InkSpan down   = inkSpan(rows);
    const float   texelW = (glyph.X1 - glyph.X0) / static_cast<float>(columns.size());
    const float   texelH = (glyph.Y1 - glyph.Y0) / static_cast<float>(rows.size());
    return ImVec2(
        glyph.X0 + (across.begin + across.end) * 0.5f * texelW,
        glyph.Y0 + (down.begin + down.end) * 0.5f * texelH
    );
}

using InkCenters = std::array<std::optional<ImVec2>, static_cast<size_t>(EditorIcon::Count)>;

std::vector<InkCenters> g_inkCenters;  ///< Indexed by the font size in whole pixels.

ImVec2 inkCenter(EditorIcon icon, const ImFontGlyph& glyph, float size) {
    const size_t at = static_cast<size_t>(size);
    if (at >= g_inkCenters.size()) g_inkCenters.resize(at + 1);
    std::optional<ImVec2>& center = g_inkCenters[at][static_cast<size_t>(icon)];
    if (!center) center = readInkCenter(glyph);
    return *center;
}

// Lucide draws on a grid of 24 units to the em, with paths inside the middle 20 and strokes 2 units wide, so its ink spans 22.
constexpr float LUCIDE_GRID = 24.0f;
constexpr float LUCIDE_INK  = 22.0f;

// The font size whose ink spans 2r.
float glyphSize(float r) { return std::round(std::max(8.0f, 2.0f * r * LUCIDE_GRID / LUCIDE_INK)); }

// Draws the icon for Orthographic, which Lucide does not have. The edges are three strokes with no turn sharper than a right angle, where ImGui's mitered joins would stick out.
void drawObliqueBox(ImDrawList* dl, ImVec2 c, float r, ImU32 col) {
    const float unit  = glyphSize(r) / LUCIDE_GRID;
    const float width = 2.0f * unit;
    // The point (x, y) in a box 24 units wide.
    const auto at = [&](float x, float y) {
        return ImVec2(c.x + (x - 12.0f) * unit, c.y + (y - 11.5f) * unit);
    };
    const ImVec2 front[] = {at(3.0f, 8.0f), at(15.0f, 8.0f), at(15.0f, 20.0f), at(3.0f, 20.0f)};
    const ImVec2 back[]  = {at(3.0f, 8.0f), at(9.0f, 3.0f), at(21.0f, 3.0f), at(21.0f, 15.0f), at(15.0f, 20.0f)};
    dl->AddPolyline(front, 4, col, ImDrawFlags_Closed, width);
    dl->AddPolyline(back, 5, col, ImDrawFlags_None, width);
    dl->AddLine(at(21.0f, 3.0f), at(15.0f, 8.0f), col, width);
}

} // namespace

bool loadEditorIconFont() {
    const std::string path = editorFontFile(ICON_FONT).string();
    g_iconFont = ImGui::GetIO().Fonts->AddFontFromFileTTF(path.c_str(), EditorStyle::REFERENCE_FONT_SIZE);
    if (!g_iconFont) LOG_WARNING("Icon font %s failed to load; icons draw as placeholders", path.c_str());
    return g_iconFont != nullptr;
}

void drawEditorIcon(ImDrawList* dl, EditorIcon icon, ImVec2 c, float r, ImU32 col) {
    if (icon == EditorIcon::None) return;
    if (icon == EditorIcon::Orthographic) {
        drawObliqueBox(dl, c, r, col);
        return;
    }
    if (g_iconFont) {
        if (const ImWchar cp = iconCodepoint(icon)) {
            const float sz = glyphSize(r);
            std::string txt;
            Utf8::append(txt, cp);

            ImVec2 pos;
            ImFontBaked* baked   = g_iconFont->GetFontBaked(sz);
            const ImFontGlyph* g = baked ? baked->FindGlyphNoFallback(static_cast<ImWchar>(cp)) : nullptr;
            if (g) {
                // ImGui draws text at whole pixels.
                const ImVec2 ink = inkCenter(icon, *g, sz);
                pos = ImVec2(std::round(c.x - ink.x), std::round(c.y - ink.y));
            } else {
                const ImVec2 ts = g_iconFont->CalcTextSizeA(sz, FLT_MAX, 0.0f, txt.c_str());
                pos = ImVec2(std::floor(c.x - ts.x * 0.5f), std::floor(c.y - sz * 0.5f));
            }
            dl->AddText(g_iconFont, sz, pos, col, txt.c_str());
            return;
        }
    }

    // Without the icon font, a plain square still looks clickable.
    r = std::max(3.0f, std::round(r));
    c = ImVec2(std::floor(c.x) + 0.5f, std::floor(c.y) + 0.5f);
    const float th = std::max(1.0f, std::round(r * 0.20f));
    dl->AddRect(
        ImVec2(c.x - r * 0.7f, c.y - r * 0.7f),
        ImVec2(c.x + r * 0.7f, c.y + r * 0.7f),
        col,
        r * 0.25f,
        0,
        th
    );
}

namespace {

template <typename Mark>
bool markButton(const char* idStr, const char* tooltip, float size, const ImVec4* ink, Mark&& mark) {
    char id[48];
    snprintf(id, sizeof(id), "###%s", idStr);
    const bool bare = ImGui::GetStyleColorVec4(ImGuiCol_Button).w == 0.0f;
    if (bare) ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    const bool pressed = ImGui::Button(id, ImVec2(size, size));
    if (bare) ImGui::PopStyleVar();

    const ImVec2  min = ImGui::GetItemRectMin();
    const ImVec2  max = ImGui::GetItemRectMax();
    const ImVec2  center((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f);
    const bool    atRest = bare && !ImGui::IsItemHovered() && !ImGui::IsItemActive();
    const ImVec4& shown  = ink ? *ink
        : atRest ? EditorStyle::TEXT_LABEL
        : ImGui::GetStyleColorVec4(ImGuiCol_Text);
    mark(ImGui::GetWindowDrawList(), center, ImGui::GetColorU32(shown));

    if (tooltip) itemTip("%s", tooltip);
    return pressed;
}

// Each sign is symmetric about its horizontal middle line, so that a row of them lines up.
void drawSign(ImDrawList* dl, Sign sign, ImVec2 center, ImU32 ink) {
    const float unit = EditorStyle::px(sign == Sign::Eject ? CAMERA_SIGN : SIGN);
    const ImVec2 mid(std::round(center.x), std::round(center.y));
    // Rounded to a whole pixel, so that both sides are alike.
    const auto edge = [&](float units) { return std::round(units * unit); };
    const auto bar = [&](float left, float top, float right, float bottom, float radius) {
        const ImVec2 min(mid.x + edge(left), mid.y + edge(top));
        const ImVec2 max(mid.x + edge(right), mid.y + edge(bottom));
        dl->AddRectFilled(min, max, ink, radius * unit);
    };
    // A triangle with one upright side at x = flat and its tip at x = tip. The points go clockwise, as ImGui's smoothed edge needs.
    const auto wedge = [&](float flat, float tip, float half) {
        const ImVec2 top(mid.x + edge(flat), mid.y - half * unit);
        const ImVec2 foot(top.x, mid.y + half * unit);
        const ImVec2 point(mid.x + tip * unit, mid.y);
        if (tip > flat) dl->AddTriangleFilled(top, point, foot, ink);
        else            dl->AddTriangleFilled(top, foot, point, ink);
    };
    switch (sign) {
        case Sign::Play:
            wedge(-0.36f, 0.5f, 0.5f);
            break;
        case Sign::Pause:
            bar(-0.43f, -0.48f, -0.17f, 0.48f, 0.06f);
            bar(0.17f, -0.48f, 0.43f, 0.48f, 0.06f);
            break;
        case Sign::Step:
            wedge(-0.5f, 0.2f, 0.46f);
            bar(0.28f, -0.46f, 0.5f, 0.46f, 0.05f);
            break;
        case Sign::Restart:
            bar(-0.5f, -0.46f, -0.28f, 0.46f, 0.05f);
            wedge(0.5f, -0.2f, 0.46f);
            break;
        case Sign::Stop:
            bar(-0.42f, -0.42f, 0.42f, 0.42f, 0.12f);
            break;
        case Sign::Eject:
            // The body, and the lens beside it.
            bar(-0.6f, -0.36f, 0.2f, 0.36f, 0.1f);
            wedge(0.62f, 0.24f, 0.32f);
            break;
    }
}

} // namespace

bool iconButton(const char* idStr, EditorIcon icon, const char* tooltip, float size, const ImVec4* ink) {
    return markButton(idStr, tooltip, size, ink, [&](ImDrawList* dl, ImVec2 center, ImU32 color) {
        drawEditorIcon(dl, icon, center, size * 0.34f, color);
    });
}

bool signButton(const char* idStr, Sign sign, const char* tooltip, float size, const ImVec4* ink) {
    return markButton(idStr, tooltip, size, ink, [&](ImDrawList* dl, ImVec2 center, ImU32 color) {
        drawSign(dl, sign, center, color);
    });
}

bool iconToggle(const char* idStr, EditorIcon icon, bool on, const char* tooltip, float size) {
    if (!on) return iconButton(idStr, icon, tooltip, size);
    ImGui::PushStyleColor(ImGuiCol_Button, EditorStyle::ACCENT_TINT);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorStyle::faded(EditorStyle::ACCENT, 0.28f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, EditorStyle::faded(EditorStyle::ACCENT, 0.36f));
    const bool pressed = iconButton(idStr, icon, tooltip, size, &EditorStyle::ACCENT);
    ImGui::PopStyleColor(3);
    return pressed;
}

bool iconChoice(const char* idStr, EditorIcon icon, bool picked, const char* tooltip, float size) {
    if (!picked) return iconButton(idStr, icon, tooltip, size);
    ImGui::PushStyleColor(ImGuiCol_Button, EditorStyle::ACCENT);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorStyle::ACCENT_HOV);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, EditorStyle::ACCENT);
    const bool pressed = iconButton(idStr, icon, tooltip, size, &EditorStyle::WHITE);
    ImGui::PopStyleColor(3);
    return pressed;
}

} // namespace Vkm::Engine
