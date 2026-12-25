#include "overlays/navigation_axes.h"

#include <algorithm>
#include <array>
#include <limits>

#include <imgui.h>
#include <glm/glm.hpp>

#include "core/frame_context.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "ui/editor_context.h"
#include "editor_state.h"
#include "ui/style/editor_style.h"
#include "base/math/axes.h"
#include "ecs/component/scene/world_transform.h"
#include "core/frame/visibility.h"
#include "view/camera_controller_system.h"
#include "view/view_framing.h"
#include "view/view_placement.h"

namespace Vkm::Engine {

namespace {

constexpr ImU32 NAV_LABEL_U32 = IM_COL32(16, 16, 20, 255);

constexpr float RING_SHARE = 0.75f;  ///< A negative end's ring, as a share of a positive end's dot.

// In design pixels.
constexpr float AXES_RADIUS = 33.0f;  ///< From the center to the far edge of an end.
constexpr float ENDPOINT    = 8.0f;   ///< The radius of an end's dot, which is also the area that a click hits.
constexpr float EDGE_GAP    = 12.0f;  ///< Between the farthest an end reaches and the edges of the view.
constexpr float HALO        = 1.0f;   ///< The width of the dark outline around the axes.

float axesRadius()     { return EditorStyle::px(AXES_RADIUS); }
float endpointRadius() { return EditorStyle::px(ENDPOINT); }
float axisLength()     { return axesRadius() - endpointRadius(); }
float edgeInset()      { return axesRadius() + EditorStyle::px(EDGE_GAP); }
float haloWidth()      { return EditorStyle::px(HALO); }
float ringWidth()      { return EditorStyle::px(EditorStyle::MARK_LINE); }

constexpr int ENDS = 6;  ///< The two ends of each axis.

struct Endpoint {
    glm::vec3   worldDir;  ///< In the world.
    glm::vec3   viewDir;   ///< In the view's space.
    ImU32       col;
    const char* label;
    bool        positive;
    ImVec2      at;        ///< On the screen.
};

// From back to front.
std::array<Endpoint, ENDS> endpointsSeen(const glm::mat4& view, ImVec2 center) {
    const glm::mat3 viewRot = glm::mat3(view);
    const glm::vec3 axisX   = viewRot * Math::WORLD_RIGHT;
    const glm::vec3 axisY   = viewRot * Math::WORLD_UP;
    const glm::vec3 axisZ   = viewRot * -Math::WORLD_FORWARD;
    std::array<Endpoint, ENDS> ends = {{
        {  Math::WORLD_RIGHT,    axisX, EditorStyle::AXIS_X_U32, "X",  true,  {} },
        { -Math::WORLD_RIGHT,   -axisX, EditorStyle::AXIS_X_U32, "-X", false, {} },
        {  Math::WORLD_UP,       axisY, EditorStyle::AXIS_Y_U32, "Y",  true,  {} },
        { -Math::WORLD_UP,      -axisY, EditorStyle::AXIS_Y_U32, "-Y", false, {} },
        { -Math::WORLD_FORWARD,  axisZ, EditorStyle::AXIS_Z_U32, "Z",  true,  {} },
        {  Math::WORLD_FORWARD, -axisZ, EditorStyle::AXIS_Z_U32, "-Z", false, {} },
    }};
    const auto behind = [](const Endpoint& a, const Endpoint& b) { return a.viewDir.z < b.viewDir.z; };
    std::sort(ends.begin(), ends.end(), behind);
    const float axisLen = axisLength();
    for (Endpoint& end : ends) {
        end.at = ImVec2(center.x + end.viewDir.x * axisLen, center.y - end.viewDir.y * axisLen);
    }
    return ends;
}

int hoveredEnd(const EditorContext& ec, const std::array<Endpoint, ENDS>& ends) {
    if (!ec.input.navigationMayHover()) return -1;
    const ImVec2 mp = ImGui::GetMousePos();
    const float radius = endpointRadius();
    int hovered = -1;
    float depth = std::numeric_limits<float>::lowest();
    for (int i = 0; i < ENDS; ++i) {
        const float dx = mp.x - ends[i].at.x;
        const float dy = mp.y - ends[i].at.y;
        if (dx * dx + dy * dy <= radius * radius && ends[i].viewDir.z > depth) {
            depth   = ends[i].viewDir.z;
            hovered = i;
        }
    }
    return hovered;
}

void viewAlong(EditorContext& ec, const glm::vec3& direction) {
    const FrameContext& ctx = ec.frame;
    const EntityId active = ec.state.document.selection.active();
    const ViewAim aim = ec.cameraController.aim(ec.world());
    glm::vec3 target = aim.ray.origin + aim.ray.direction * aim.focus;
    // The local position of an entity with a parent would make the view orbit an empty point.
    if (const Transform* pose = ec.world().tryGet<Transform>(active)) {
        target = resolvedWorldPosition(ec.world(), active, *pose);
    }
    const float distance = glm::distance(ctx.visibility->camera.position, target);
    ec.cameraController.viewAlongAxis(target, direction, distance, ViewFraming::clearance(ctx, target));
}

// The overlay's color around the axes keeps them readable over a bright scene.
void drawLineHalo(ImDrawList* drawList, ImVec2 center, const Endpoint& end) {
    const float width = EditorStyle::px(EditorStyle::RULE_LINE) + 2.0f * haloWidth();
    drawList->AddLine(center, end.at, ImGui::GetColorU32(EditorStyle::OVERLAY_BG), width);
}

void drawEnd(ImDrawList* drawList, ImVec2 center, const Endpoint& end, bool hovered) {
    const ImU32 halo = ImGui::GetColorU32(EditorStyle::OVERLAY_BG);
    if (!end.positive && !hovered) {
        // A ring stays open, so the scene shows through it.
        const float ringR = endpointRadius() * RING_SHARE;
        drawList->AddCircle(end.at, ringR, halo, 16, ringWidth() + 2.0f * haloWidth());
        drawList->AddCircle(end.at, ringR, end.col, 16, ringWidth());
        return;
    }
    const float dotR = endpointRadius();
    drawList->AddCircleFilled(end.at, dotR + haloWidth(), halo, 16);
    if (end.positive) drawList->AddLine(center, end.at, end.col, EditorStyle::px(EditorStyle::RULE_LINE));
    drawList->AddCircleFilled(end.at, dotR, hovered ? EditorStyle::HIGHLIGHT_U32 : end.col, 16);
    EditorStyle::pushCaptionFont();
    const ImVec2 ts = ImGui::CalcTextSize(end.label);
    drawList->AddText(ImVec2(end.at.x - ts.x * 0.5f, end.at.y - ts.y * 0.5f), NAV_LABEL_U32, end.label);
    ImGui::PopFont();
}

} // namespace

float NavigationAxes::extent() {
    return edgeInset() + axesRadius();
}

void NavigationAxes::draw(EditorContext& ec, bool shown) {
    const FrameContext& ctx = ec.frame;
    const char* restedOn    = m_restedOn;
    m_hovered  = false;
    m_restedOn = nullptr;
    if (!shown || !ctx.visibility || !ctx.visibility->hasCamera) return;

    const ImVec2 corner(ec.viewportPos.x + ec.viewportSize.x, ec.viewportPos.y + ec.viewportSize.y);
    const ImVec2 center(corner.x - edgeInset(), corner.y - edgeInset());
    const std::array<Endpoint, ENDS> ends = endpointsSeen(ctx.visibility->camera.view, center);
    const int hovered = hoveredEnd(ec, ends);

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    if (hovered >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) viewAlong(ec, ends[hovered].worldDir);
    for (const Endpoint& end : ends) {
        if (end.positive) drawLineHalo(drawList, center, end);
    }
    for (int i = 0; i < ENDS; ++i) drawEnd(drawList, center, ends[i], i == hovered);
    if (hovered >= 0) showTip(ends[hovered].label, restedOn);
}

void NavigationAxes::showTip(const char* label, const char* restedOn) {
    m_hovered = true;
    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    m_restedOn  = label;
    m_restedFor = m_restedOn == restedOn ? m_restedFor + ImGui::GetIO().DeltaTime : 0.0f;
    if (m_restedFor >= ImGui::GetStyle().HoverDelayNormal) {
        ImGui::SetTooltip("View from %s, orthographic until turned", m_restedOn);
    }
}

} // namespace Vkm::Engine
