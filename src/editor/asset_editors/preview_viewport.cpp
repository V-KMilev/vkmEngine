#include "asset_editors/preview_viewport.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <utility>

#include <imgui.h>

#include "base/fnv1a.h"
#include "core/frame_context.h"
#include "ui/editor_context.h"
#include "editor_state.h"
#include "ui/editor_keys.h"
#include "preview/picture_image.h"
#include "preview/preview_assets.h"
#include "preview/preview_cache.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/fields.h"

namespace Vkm::Engine {

namespace {

constexpr float ORBIT_DEGREES_PER_PIXEL = 0.4f;

constexpr float NEAREST  = 0.12f;  ///< The range of the wheel, in framed distances.
constexpr float FARTHEST = 25.0f;

constexpr float LIGHT_SLIDER = 160.0f;  ///< The width of the light's slider, in design pixels.

struct Backdrop {
    const char*       name;
    PreviewBackground backdrop;
};

constexpr Backdrop BACKDROPS[] = {
    {"Dark", PreviewBackground::Dark},
    {"Gray", PreviewBackground::Gray},
    {"Sky",  PreviewBackground::Sky},
};

static_assert(
    std::size(BACKDROPS) == static_cast<size_t>(PreviewBackground::Count),
    "a row for each backdrop"
);

float chipWidth(const char* words) {
    const ImGuiStyle& style = ImGui::GetStyle();
    return ImGui::CalcTextSize(words).x + ImGui::GetFontSize() + style.ItemInnerSpacing.x
        + style.FramePadding.x * 2.0f;
}

void drawPictureOrWait(GpuTextureId picture, ImVec2 origin, ImVec2 extent) {
    const ImVec2 corner(origin.x + extent.x, origin.y + extent.y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (picture) {
        addPicture(dl, picture, {origin, corner}, EditorStyle::WHITE_U32);
        return;
    }
    dl->AddRectFilled(origin, corner, ImGui::GetColorU32(ImGuiCol_FrameBg));
    const char*  waiting = "Preparing the preview";
    const ImVec2 words   = ImGui::CalcTextSize(waiting);
    dl->AddText(
        ImVec2(origin.x + (extent.x - words.x) * 0.5f, origin.y + (extent.y - words.y) * 0.5f),
        ImGui::GetColorU32(ImGuiCol_TextDisabled),
        waiting
    );
}

} // namespace

PreviewViewport::PreviewViewport(uint64_t key)
    : m_key(key)
{}

void PreviewViewport::draw(
    EditorContext& ec,
    std::vector<PreviewDraw> draws,
    uint64_t version,
    glm::vec2 size,
    float framed
) {
    const ImVec2 room = ImGui::GetContentRegionAvail();
    const ImVec2 extent(size.x > 0.0f ? size.x : room.x, size.y > 0.0f ? size.y : room.y);
    const float least = EditorStyle::px(EditorStyle::LEAST_PICTURE);
    if (extent.x < least || extent.y < least) return;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 corner(origin.x + extent.x, origin.y + extent.y);

    // The mouse is handled first, so that this frame's picture shows its effect.
    ImGui::SetNextItemAllowOverlap();
    const ImGuiButtonFlags buttons = ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight
        | ImGuiButtonFlags_MouseButtonMiddle;
    ImGui::InvisibleButton("##preview", extent, buttons);
    const bool hovered = ImGui::IsItemHovered();
    steer(extent.y, hovered);
    const bool reframe = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)
        || isPressed(ec.state.person.prefs.keybinds.frame, false);
    const Math::AABB box = previewBox(ec.frame.resources, draws);
    if (framed != m_framedAt || (hovered && reframe)) {
        m_framing.frame(box, framed);
        m_framedAt = framed;
    }
    if (hovered) ec.previewHovered = true;

    const GpuTextureId tex = picture(ec, std::move(draws), box, version, glm::vec2(extent.x, extent.y));
    drawPictureOrWait(tex, origin, extent);
    if (hovered && !ImGui::IsItemActive()) {
        const KeyLabel frames = keyLabel(ec.state.person.prefs.keybinds.frame);
        ImGui::SetItemTooltip(
            "Drag to orbit, middle-drag or Shift-drag to pan, wheel to zoom, %s to frame",
            frames.buf
        );
    }

    drawStrip(glm::vec2(origin.x, origin.y));
    ImGui::SetCursorScreenPos(ImVec2(origin.x, corner.y));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
}

void PreviewViewport::steer(float height, bool hovered) {
    const ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsItemActive()) {
        const bool panning = ImGui::IsMouseDown(ImGuiMouseButton_Middle)
            || (io.KeyShift && ImGui::IsMouseDown(ImGuiMouseButton_Left));
        if (panning) {
            // What the picture's height spans at the depth of the center, in framed distances.
            const float half  = glm::radians(PreviewFraming::FIELD_DEGREES * 0.5f);
            const float span  = 2.0f * m_framing.distance * std::tan(half);
            const float scale = span / height;
            m_framing.pan.x -= io.MouseDelta.x * scale;
            m_framing.pan.y += io.MouseDelta.y * scale;
        } else {
            const float pitch = m_framing.pitchDeg + io.MouseDelta.y * ORBIT_DEGREES_PER_PIXEL;

            m_framing.yawDeg  -= io.MouseDelta.x * ORBIT_DEGREES_PER_PIXEL;
            m_framing.pitchDeg = std::clamp(pitch, -89.0f, 89.0f);
        }
    }
    if (hovered && io.MouseWheel != 0.0f) {
        const float nearer = m_framing.distance * std::pow(EditorStyle::ZOOM_STEP, -io.MouseWheel);
        m_framing.distance = std::clamp(nearer, NEAREST, FARTHEST);
    }
}

GpuTextureId PreviewViewport::picture(
    EditorContext& ec,
    std::vector<PreviewDraw> draws,
    const Math::AABB& box,
    uint64_t version,
    glm::vec2 extent
) {
    const float scale = ec.frame.framebufferScale();
    PreviewRequest req;
    req.key         = m_key;
    req.width       = static_cast<uint32_t>(std::max(1L, std::lround(extent.x * scale)));
    req.height      = static_cast<uint32_t>(std::max(1L, std::lround(extent.y * scale)));
    req.draws       = std::move(draws);
    m_framing.apply(req, box);

    const float view[] = {
        m_framing.yawDeg,
        m_framing.pitchDeg,
        m_framing.distance,
        m_framing.pan.x,
        m_framing.pan.y,
        m_framing.lightYawDeg,
        static_cast<float>(m_framing.background),
        static_cast<float>(req.width),
        static_cast<float>(req.height)
    };
    const uint64_t stamp = fnv1a64Bytes(view, sizeof(view), version);
    return ec.previews.viewport(ec.frame.resources, std::move(req), stamp);
}

void PreviewViewport::drawStrip(glm::vec2 corner) {
    const float pad = EditorStyle::px(EditorStyle::PAD);
    ImGui::SetCursorScreenPos(ImVec2(corner.x + pad, corner.y + pad));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, EditorStyle::OVERLAY_BG);
    ImGui::PushStyleColor(ImGuiCol_Border, EditorStyle::OVERLAY_EDGE);

    const char* shown = "";
    for (const Backdrop& row : BACKDROPS) {
        if (row.backdrop == m_framing.background) shown = row.name;
    }
    ImGui::SetNextItemWidth(chipWidth(shown));
    if (beginCombo("##backdrop", shown)) {
        for (const Backdrop& row : BACKDROPS) {
            const bool picked = row.backdrop == m_framing.background;
            if (ImGui::Selectable(row.name, picked)) m_framing.background = row.backdrop;
        }
        ImGui::EndCombo();
    } else {
        ImGui::SetItemTooltip("What it stands on: the studio dark or gray, or the scene's sky and sun");
    }

    ImGui::SameLine(0.0f, EditorStyle::px(EditorStyle::TIGHT));
    char light[32];
    std::snprintf(light, sizeof(light), "Light %.0f deg", static_cast<double>(m_framing.lightYawDeg));
    ImGui::SetNextItemWidth(chipWidth(light));
    if (beginCombo("##light", light)) {
        ImGui::SetNextItemWidth(EditorStyle::px(LIGHT_SLIDER));
        sliderFloat(&m_framing.lightYawDeg, {"##swing", -180.0f, 180.0f, 0.0f, "%.0f deg"});
        ImGui::EndCombo();
    } else {
        ImGui::SetItemTooltip("Swing the studio's lights round the preview");
    }
    ImGui::PopStyleColor(2);
}

} // namespace Vkm::Engine
