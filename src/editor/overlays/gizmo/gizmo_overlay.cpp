#include "overlays/gizmo/gizmo_overlay.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>

#include <glm/gtc/quaternion.hpp>
#include <imgui.h>
#include <imgui_internal.h>
#include <glm/glm.hpp>

#include "system/terrain/terrain_brush.h"
#include "undo/component_edit.h"
#include "actions/edit_actions.h"
#include "actions/transform_drag.h"
#include "core/frame_context.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "ui/editor_context.h"
#include "editor_state.h"
#include "view/mesh_pick.h"
#include "ui/style/editor_icons.h"
#include "core/frame/ui_draw_data.h"
#include "core/frame/visibility.h"
#include "base/math/aabb.h"
#include "base/math/ray.h"
#include "base/math/rotation.h"
#include "resource/resource_manager.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/component/ui/ui_rect.h"
#include "ecs/hierarchy_operations.h"
#include "overlays/gizmo/click_target.h"
#include "overlays/gizmo/shown_kinds.h"
#include "terrain_tool.h"
#include "overlays/viewport_projection.h"
#include "debug/draw/debug_draw.h"
#include "debug/draw/debug_palette.h"
#include "ui/style/editor_style.h"

namespace Vkm::Engine {

namespace {

GizmoOperation operationFor(EditorTool tool) {
    switch (tool) {
        case EditorTool::Rotate: return GizmoOperation::Rotate;
        case EditorTool::Scale:  return GizmoOperation::Scale;
        case EditorTool::Select:
        case EditorTool::Translate:
        case EditorTool::Count: break;
    }
    return GizmoOperation::Translate;
}

// Changes only the tool's own field. Taking the field out of a matrix would lose a mirror, or the sign of a quaternion.
Transform dragTransform(
    const Scene& scene,
    EntityId id,
    const Transform& start,
    const GizmoDrag& drag,
    EditorTool tool
) {
    Transform moved = start;
    const EntityId under = HierarchyOperations::parentOf(scene, id);
    const HierarchyOperations::Space parent = HierarchyOperations::spaceOf(scene, under);
    switch (tool) {
        case EditorTool::Translate:
            moved.position += glm::vec3(parent.fromWorld * glm::vec4(drag.translation, 0.0f));
            break;
        case EditorTool::Rotate: {
            // With the parent's rotation alone, because quat_cast of a scaled basis gives no rotation.
            const glm::quat parentRot = Math::worldRotationOf(parent.toWorld);
            const glm::quat turn      = glm::inverse(parentRot) * drag.rotation * parentRot;
            moved.rotation = glm::normalize(turn * start.rotation);
            break;
        }
        case EditorTool::Scale:
            moved.scale = start.scale * drag.scale;
            break;
        case EditorTool::Select:
        case EditorTool::Count:
            break;
    }
    return moved;
}

// The gizmo is not drawn on the camera that the frame is rendered through, because the drag is measured in that camera's view, nor on the game's UI, which no Transform places.
bool gizmoApplies(const EditorContext& ec) {
    const Visibility* seen = ec.frame.visibility;
    const EntityId active  = ec.state.document.selection.active();
    return ec.state.person.tool != EditorTool::Select && !terrainToolApplies(ec)
        && !ec.input.gameHasViewport()
        && active && ec.world().isAlive(active)
        && seen && seen->hasCamera
        && ec.world().has<Transform>(active)
        && !ec.world().has<UICanvas>(active) && !ec.world().has<UIElement>(active)
        && active != seen->cameraEntity;
}

} // namespace

void GizmoOverlay::showWorldGizmos(EditorContext& ec, bool shown) const {
    DebugDraw* debug = ec.frame.debug;
    if (!debug) return;

    const bool gameHasView = ec.input.gameHasViewport();
    // General holds the lines of gameplay code, which show whether the editor does or not.
    debug->setShown(DebugCategory::General, true);
    for (const ShownKind& kind : SHOWN_KINDS) {
        debug->setShown(kind.category, shown && shows(ec.state.project.gizmos, kind.category, gameHasView));
    }
    debug->setShown(DebugCategory::Selection, shown && !gameHasView);

    DebugFocus focus;
    if (shown) {
        focus.entities = ec.state.document.selection.entities();
        focus.primary  = ec.state.document.selection.active();
    }
    focus.detailForFocusOnly = true;
    debug->setFocus(std::move(focus));
    debug->setPointScale(EditorStyle::designScale());
}

void GizmoOverlay::drawTransformGizmo(EditorContext& ec) {
    EditorState& state = ec.state;
    const EntityId active = state.document.selection.active();
    if (!gizmoApplies(ec)) {
        // A shortcut can change the tool or the selection in the middle of a drag.
        if (m_drag.isActive()) m_drag.finish(ec);
        m_gizmo.cancelInteraction();
        return;
    }

    const bool snap = state.person.prefs.snapEnabled || ImGui::GetIO().KeyCtrl;
    const GizmoSnap snapping{
        state.person.prefs.snapTranslate,
        glm::radians(state.person.prefs.snapRotate),
        state.person.prefs.snapScale
    };
    m_gizmo.setSnap(snap ? snapping : GizmoSnap{});

    // With Alt, the copies are dragged away and the originals stay. The drag begins on the copies in the next frame.
    if (!m_gizmo.isUsing()) m_drag.endGesture();
    // An active entity below another selected one is not copied this way, because the drag would hold the copy of its ancestor.
    const bool fresh     = m_gizmo.isUsing() && !m_drag.isActive() && !m_drag.hasCopied();
    const bool altCopies = fresh && ImGui::GetIO().KeyAlt
        && !EditorActions::hasSelectedAncestor(ec.world(), state, active);
    if (altCopies) {
        m_drag.copySelection(ec);
        return;
    }

    const Visibility& seen = *ec.frame.visibility;
    const EditorTool tool = state.person.tool;
    const bool scales = tool == EditorTool::Scale;
    if (m_gizmo.isUsing() && !m_drag.isActive()) m_drag.begin(ec, seen.cameraEntity, scales);
    GizmoViewport viewport;
    viewport.drawList    = ImGui::GetWindowDrawList();
    viewport.view        = seen.camera.view;
    viewport.projection  = seen.camera.projection;
    viewport.min         = ec.viewportPos;
    viewport.size        = ec.viewportSize;
    viewport.pointerFree = ec.input.gizmoMayHover();
    const Scene& scene = ec.world();
    // A Transform scales along its own axes only, so those handles follow the model in either space.
    const GizmoMode mode = scales ? GizmoMode::Local : state.person.gizmoMode;
    const glm::mat4 model = HierarchyOperations::computeWorldMatrix(scene, active);
    const std::optional<GizmoDrag> drag = m_gizmo.manipulate(viewport, operationFor(tool), mode, model);
    if (m_drag.isActive() && !m_gizmo.isUsing()) m_drag.finish(ec);
    if (!drag) return;
    m_drag.move(ec, [&](EntityId id, const Transform& start) {
        return dragTransform(scene, id, start, *drag, tool);
    });
}

namespace {

constexpr float HANDLE_HALF     = 3.5f;   ///< Half the side of a handle, in design pixels.
constexpr float HANDLE_SLOP     = 5.0f;   ///< How far from a handle a click still takes it, in design pixels.
constexpr ImU32 HANDLE_U32      = IM_COL32(255, 255, 255, 230);
constexpr ImU32 HANDLE_EDGE_U32 = IM_COL32(0, 0, 0, 200);

struct PanelRect {
    ImVec2 min;
    ImVec2 max;
    ImVec2 scale;  ///< How many pixels of the panel there are to one of the viewport.
    float  area;   ///< As laid out, so a label and the button that it fills are equally large, to the bit.
};

// None for an entity that is no UI element, or is not laid out.
std::optional<PanelRect> panelRectOf(const EditorContext& ec, EntityId id) {
    const UIElement* element = ec.world().tryGet<UIElement>(id);
    if (!element) return std::nullopt;
    const UIRect& rect = element->screenRect;
    const HostChrome::ViewportRect vp = ec.frame.chrome.viewportIn(ec.frame.window.get());
    if (vp.width == 0 || vp.height == 0 || rect.size.x <= 0.0f || rect.size.y <= 0.0f) return std::nullopt;
    const ImVec2 scale(ec.viewportSize.x / vp.width, ec.viewportSize.y / vp.height);
    const ImVec2 origin = ec.viewportPos;
    return PanelRect{
        ImVec2(origin.x + rect.pos.x * scale.x, origin.y + rect.pos.y * scale.y),
        ImVec2(origin.x + rect.max().x * scale.x, origin.y + rect.max().y * scale.y),
        scale,
        rect.size.x * rect.size.y
    };
}

bool contains(const PanelRect& rect, ImVec2 p, float slop) {
    return p.x >= rect.min.x - slop && p.x <= rect.max.x + slop
        && p.y >= rect.min.y - slop && p.y <= rect.max.y + slop;
}

// The edge or the corner under the pointer, or None.
RectHandle edgeAt(const PanelRect& rect, ImVec2 p) {
    const float slop = EditorStyle::px(HANDLE_SLOP);
    if (!contains(rect, p, slop)) return RectHandle::None;
    const bool left   = std::abs(p.x - rect.min.x) <= slop;
    const bool right  = std::abs(p.x - rect.max.x) <= slop;
    const bool top    = std::abs(p.y - rect.min.y) <= slop;
    const bool bottom = std::abs(p.y - rect.max.y) <= slop;
    if (top && left)     return RectHandle::TopLeft;
    if (top && right)    return RectHandle::TopRight;
    if (bottom && left)  return RectHandle::BottomLeft;
    if (bottom && right) return RectHandle::BottomRight;
    if (left)   return RectHandle::Left;
    if (right)  return RectHandle::Right;
    if (top)    return RectHandle::Top;
    if (bottom) return RectHandle::Bottom;
    return RectHandle::None;
}

// The element of the game's UI that a click selects, or null. A locked one lets the click through.
EntityId pointedElement(const EditorContext& ec) {
    const EntityId element = ec.frame.ui ? ec.frame.ui->pointerTarget : EntityId{};
    return pickable(ec.world(), element, ec.state.document.lockedInView) ? element : EntityId{};
}

// The selected element whose body a press is on, or null. One that is not selected gets the press when it is the smaller of the two, because it lies on that body.
EntityId selectedBodyAt(const EditorContext& ec, ImVec2 pointer, EntityId pointed) {
    const Selection& selection = ec.state.document.selection;
    if (selection.contains(pointed)) return pointed;
    const std::optional<PanelRect> other = panelRectOf(ec, pointed);
    for (const EntityId id : selection.entities()) {
        const std::optional<PanelRect> rect = panelRectOf(ec, id);
        if (!rect || !contains(*rect, pointer, 0.0f)) continue;
        if (!other || other->area >= rect->area) return id;
    }
    return {};
}

void clickOn(EditorContext& ec, EntityId id) {
    const ImGuiIO& io = ImGui::GetIO();
    ec.state.document.selection.click(id, {io.KeyCtrl, io.KeyShift});
}

void outlineSelectedElements(const EditorContext& ec, ImDrawList* dl) {
    const Selection& selection = ec.state.document.selection;
    for (const EntityId selected : selection.entities()) {
        const std::optional<PanelRect> at = panelRectOf(ec, selected);
        if (!at) continue;
        const bool lead   = selected == selection.active();
        const ImU32 color = EditorStyle::paletteU32(lead ? DebugPalette::HIGHLIGHT : DebugPalette::SECONDARY);
        dl->AddRect(at->min, at->max, color, 0.0f, 0, EditorStyle::px(EditorStyle::MARK_LINE));
    }
}

void drawRectHandles(ImDrawList* dl, ImVec2 min, ImVec2 max, RectHandle lit) {
    const float half = EditorStyle::px(HANDLE_HALF);
    const ImVec2 mid((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f);
    const std::pair<RectHandle, ImVec2> handles[] = {
        {RectHandle::TopLeft, min},
        {RectHandle::Top, ImVec2(mid.x, min.y)},
        {RectHandle::TopRight, ImVec2(max.x, min.y)},
        {RectHandle::Right, ImVec2(max.x, mid.y)},
        {RectHandle::BottomRight, max},
        {RectHandle::Bottom, ImVec2(mid.x, max.y)},
        {RectHandle::BottomLeft, ImVec2(min.x, max.y)},
        {RectHandle::Left, ImVec2(min.x, mid.y)},
    };
    for (const auto& [handle, at] : handles) {
        const ImU32 fill = handle == lit ? EditorStyle::HIGHLIGHT_U32 : HANDLE_U32;
        const ImVec2 lo(at.x - half, at.y - half);
        const ImVec2 hi(at.x + half, at.y + half);
        dl->AddRectFilled(lo, hi, fill);
        dl->AddRect(lo, hi, HANDLE_EDGE_U32);
    }
}

EntityId nearestDrawn(
    const EditorContext& ec,
    const Math::Ray& ray,
    const glm::vec3& invDir,
    float& nearest
) {
    EntityId hit{};
    const Visibility& visibility = *ec.frame.visibility;
    for (const uint32_t object : visibility.objects.visible) {
        float t;
        if (!Math::rayIntersectsAABB(ray.origin, invDir, visibility.objects.bounds[object], t)) continue;

        const EntityId owner = visibility.entities[object];
        if (!pickable(ec.world(), owner, ec.state.document.lockedInView)) continue;
        const MeshAsset* mesh = ec.frame.resources.tryGet(visibility.objects.draws[object].mesh);
        if (mesh && !rayHitsDrawnMesh(ray, visibility.objects.models[object], *mesh, t)) continue;
        if (t < nearest) {
            nearest = t;
            hit     = owner;
        }
    }
    return hit;
}

} // namespace

void GizmoOverlay::drawUIRectTool(EditorContext& ec) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (!ec.input.gameHasViewport()) outlineSelectedElements(ec, dl);

    const EntityId id = state.document.selection.active();
    const UIElement* element = scene.isAlive(id) ? scene.tryGet<UIElement>(id) : nullptr;
    const std::optional<PanelRect> rect = element ? panelRectOf(ec, element->screenRect) : std::nullopt;
    const bool usable = rect && !ec.input.gameHasViewport() && state.person.tool != EditorTool::Select;
    if (!usable || (m_rectDrag != RectHandle::None && m_rectEntity != id)) {
        m_rectHover = RectHandle::None;
        m_rectDrag  = RectHandle::None;
        if (!usable) return;
    }

    // Viewport pixels to one reference pixel of the canvas.
    const HostChrome::ViewportRect vp = ec.frame.chrome.viewportIn(ec.frame.window.get());
    const EntityId holder = HierarchyOperations::findInSelfOrAncestors<UICanvas>(scene, id);
    const UICanvas* canvas = scene.tryGet<UICanvas>(holder);
    const float scale = canvas ? UICanvas::scaleIn(*canvas, static_cast<float>(vp.height)) : 1.0f;
    const ImVec2 mouse = ImGui::GetMousePos();
    // A press on a body may be a click, so it moves nothing before ImGui takes it for a drag.
    const bool drags = m_rectDrag.handle() != RectHandle::Body
        || ImGui::IsMouseDragPastThreshold(ImGuiMouseButton_Left);

    if (m_rectDrag == RectHandle::None) {
        m_rectHover = ec.input.gizmoMayHover() ? rectHandleAt(mouse, min, max, slop) : RectHandle::None;
        if (m_rectHover != RectHandle::None && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            m_rectDrag   = m_rectHover;
            m_rectStart  = *element;
            m_rectFrom   = mouse;
            m_rectEntity = id;
        }
    } else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        if (!drags) clickOn(ec, m_rectClicked);
        m_rectDrag = RectHandle::None;
    } else if (drags) {
        const glm::vec2 delta(
            (mouse.x - m_rectFrom.x) / rect->scale.x / scale,
            (mouse.y - m_rectFrom.y) / rect->scale.y / scale
        );
        const UIElement dragged = dragRect(m_rectStart, m_rectDrag, delta);
        if (dragged.position != element->position || dragged.size != element->size) {
            // The steps of one drag merge into one.
            EditScope<UIElement> moved(ec, id, "Move UI Element");
            moved->position = dragged.position;
            moved->size     = dragged.size;
        }
    }
    drawRectHandles(dl, min, max, m_rectDrag != RectHandle::None ? m_rectDrag : m_rectHover);
}

void GizmoOverlay::handleViewportPick(EditorContext& ec) {
    FrameContext& ctx = ec.frame;

    if (!ctx.visibility || !ctx.visibility->hasCamera) return;

    if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left)) return;
    if (!ec.input.clickPicks()) return;
    // This frame's handle, because the ownership was decided from the last frame. A press on the body goes on, so that it can select something inside the rectangle.
    const bool rectEdge = resizesRect(m_rectHover) || resizesRect(m_rectDrag);
    if (m_gizmo.isOver() || m_gizmo.isUsing() || rectEdge) return;
    // A press that has begun to drag the body may select only another UI element that is drawn over it, because selecting anything else would end the drag.
    if (m_rectDrag == RectHandle::Body) {
        const bool     onUI = ec.input.pointer == PointerOwner::GameUI && ctx.ui;
        const EntityId over = onUI ? ctx.ui->pointerTarget : EntityId{};
        if (!over || over == state.document.selection.active()) return;
    }

    if (const EntityId element = pointedElement(ec)) {
        clickOn(ec, element);
        return;
    }

    const ImVec2 mp     = ImGui::GetMousePos();
    const Math::Ray ray = viewportRay(
        ctx.visibility->camera.invView,
        ctx.visibility->camera.invProjection,
        mp,
        ec.viewportPos,
        ec.viewportSize
    );
    const glm::vec3 invDir(1.0f / ray.direction.x, 1.0f / ray.direction.y, 1.0f / ray.direction.z);
    float nearestT     = std::numeric_limits<float>::max();
    EntityId hitEntity = nearestDrawn(ec, ray, invDir, nearestT);
    if (const EntityId marked = nearerMarker(mp, ray, nearestT)) hitEntity = marked;

    if (hitEntity) hitEntity = clickTarget(ec.world(), hitEntity, ec.state.document.selection.active());
    clickOn(ec, hitEntity);
}

EntityId GizmoOverlay::nearerMarker(ImVec2 pointer, const Math::Ray& ray, float& nearest) const {
    EntityId hit{};
    const float hitR = entityMarkerHitRadius();
    for (const EntityMarkers::Marker& marker : m_markers.drawn()) {
        const float dx = pointer.x - marker.screen.x;
        const float dy = pointer.y - marker.screen.y;
        if (dx * dx + dy * dy > hitR * hitR) continue;
        const float t = glm::dot(marker.world - ray.origin, ray.direction);
        if (t < nearest) {
            nearest = t;
            hit     = marker.id;
        }
    }
    return hit;
}

} // namespace Vkm::Engine
