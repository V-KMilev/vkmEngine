#include "overlays/gizmo/transform_gizmo.h"

#include <algorithm>
#include <cmath>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "base/math/rotation.h"
#include "ecs/component/scene/transform.h"
#include "overlays/viewport_projection.h"
#include "ui/style/editor_style.h"

namespace Vkm::Engine {

namespace {

constexpr float LEAST_FACTOR    = 0.01f;  ///< What a drag scales to at the least, so that nothing goes flat or through itself.
constexpr float RING_FACING_MIN = 0.05f;  ///< The cosine between a ring's axis and the direction to the viewer. A part of the ring below it is seen edge-on, so it cannot be clicked, and is drawn only while the ring is highlighted.

constexpr ImU32 NO_AXIS_U32    = IM_COL32(200, 200, 200, 200);  ///< Of a handle that belongs to no axis.
constexpr ImU32 CENTER_DOT_U32 = IM_COL32(255, 255, 255, 200);

const glm::vec3 WORLD_AXES[3] = {glm::vec3(1, 0, 0), glm::vec3(0, 1, 0), glm::vec3(0, 0, 1)};

float intersectRayPlane(const Math::Ray& ray, const glm::vec3& point, const glm::vec3& normal) {
    const float denom = glm::dot(normal, ray.direction);
    if (std::abs(denom) < glm::epsilon<float>()) return -1.0f;
    return glm::dot(point - ray.origin, normal) / denom;
}

float distanceToSegment(ImVec2 p, ImVec2 a, ImVec2 b) {
    const ImVec2 ab(b.x - a.x, b.y - a.y);
    const ImVec2 ap(p.x - a.x, p.y - a.y);
    const float abLen2 = ab.x * ab.x + ab.y * ab.y;
    if (abLen2 < glm::epsilon<float>()) return std::sqrt(ap.x * ap.x + ap.y * ap.y);

    const float t  = std::clamp((ap.x * ab.x + ap.y * ab.y) / abLen2, 0.0f, 1.0f);
    const float dx = p.x - (a.x + t * ab.x);
    const float dy = p.y - (a.y + t * ab.y);
    return std::sqrt(dx * dx + dy * dy);
}

// An axis scaled to zero has no direction left in the matrix, so the model's rotation gives it one.
glm::vec3 modelAxis(const glm::mat4& model, int axis) {
    const glm::vec3 column(model[axis]);
    const float length = glm::length(column);
    return length > 0.0f ? column / length : glm::mat3_cast(Math::worldRotationOf(model))[axis];
}

} // namespace

std::optional<GizmoDrag> TransformGizmo::manipulate(
    const GizmoViewport& viewport,
    GizmoOperation operation,
    GizmoMode mode,
    const glm::mat4& placed
) {
    m_frame.viewProj      = viewport.projection * viewport.view;
    m_frame.invView       = glm::inverse(viewport.view);
    m_frame.invProjection = glm::inverse(viewport.projection);
    m_frame.cameraDir     = -glm::normalize(glm::vec3(m_frame.invView[2]));
    m_frame.cameraRight   = glm::normalize(glm::vec3(m_frame.invView[0]));
    m_frame.min           = viewport.min;
    m_frame.size          = viewport.size;
    m_frame.pointer       = ImGui::GetMousePos();

    Handles handles = handlesOf(placed, mode, screenFactor(glm::vec3(placed[3])));
    if (!handles.shown) {
        cancelInteraction();
        return std::nullopt;
    }

    const Operation& handlers = operationOf(operation);
    std::optional<GizmoDrag> moved;
    if (!m_drag) {
        hover(handlers, handles, placed, viewport.pointerFree);
    } else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        m_drag.reset();
    } else {
        glm::mat4 model = placed;
        if ((this->*handlers.drag)(model, handles)) {
            moved   = m_drag->done;
            handles = handlesOf(model, mode, handles.length);
        }
    }
    if (handles.shown) draw(handlers, handles, viewport.drawList);
    return moved;
}

const TransformGizmo::Operation& TransformGizmo::operationOf(GizmoOperation operation) {
    static constexpr Operation TRANSLATE = {
        &TransformGizmo::hitTestTranslation,
        nullptr,
        &TransformGizmo::dragTranslation,
        &TransformGizmo::drawTranslation
    };
    static constexpr Operation ROTATE = {
        &TransformGizmo::hitTestRotation,
        &TransformGizmo::beginRotation,
        &TransformGizmo::dragRotation,
        &TransformGizmo::drawRotation
    };
    static constexpr Operation SCALE = {
        &TransformGizmo::hitTestScale,
        &TransformGizmo::beginScale,
        &TransformGizmo::dragScale,
        &TransformGizmo::drawScale
    };
    switch (operation) {
        case GizmoOperation::Translate: return TRANSLATE;
        case GizmoOperation::Rotate:    return ROTATE;
        case GizmoOperation::Scale:     return SCALE;
    }
    return TRANSLATE;
}

TransformGizmo::Handles TransformGizmo::handlesOf(
    const glm::mat4& model,
    GizmoMode mode,
    float length
) const {
    Handles handles;
    handles.origin = glm::vec3(model[3]);
    handles.length = length;
    for (int i = 0; i < 3; ++i) {
        handles.axes[i] = mode == GizmoMode::World ? WORLD_AXES[i] : modelAxis(model, i);
    }
    const std::optional<ImVec2> origin = project(handles.origin);
    handles.shown        = origin.has_value();
    handles.originScreen = origin.value_or(ImVec2(0.0f, 0.0f));
    // The tip of an axis can be behind the near plane while the origin is not.
    for (int i = 0; i < 3; ++i) {
        const std::optional<ImVec2> tip = project(handles.origin + handles.axes[i] * length);
        handles.tipShown[i] = tip.has_value();
        handles.tips[i]     = tip.value_or(ImVec2(0.0f, 0.0f));
    }
    return handles;
}

float TransformGizmo::screenFactor(const glm::vec3& origin) const {
    const glm::vec4 clipOrigin = m_frame.viewProj * glm::vec4(origin, 1.0f);
    if (nearPlaneSide(clipOrigin) <= 0.0f) return 1.0f;

    // The point beside the origin can be behind the near plane while the origin is not.
    const glm::vec4 clipRight = m_frame.viewProj * glm::vec4(origin + m_frame.cameraRight, 1.0f);
    if (nearPlaneSide(clipRight) <= 0.0f) return 1.0f;

    const glm::vec2 ndcOrigin = glm::vec2(clipOrigin) / clipOrigin.w;
    const glm::vec2 ndcRight  = glm::vec2(clipRight) / clipRight.w;
    const float     ndcLength = glm::length(ndcRight - ndcOrigin);
    if (ndcLength < glm::epsilon<float>()) return 1.0f;

    const float ndcDesired = EditorStyle::px(GIZMO_SIZE_PIXELS) / (m_frame.size.x * 0.5f);
    return ndcDesired / ndcLength;
}

void TransformGizmo::hover(
    const Operation& operation,
    const Handles& handles,
    const glm::mat4& model,
    bool pointerFree
) {
    const ImVec2 at = m_frame.pointer;
    const bool inViewport = at.x >= m_frame.min.x && at.x <= m_frame.min.x + m_frame.size.x
        && at.y >= m_frame.min.y && at.y <= m_frame.min.y + m_frame.size.y;
    m_hovered = inViewport && pointerFree ? (this->*operation.hitTest)(handles) : Element::None;
    if (m_hovered != Element::None && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) beginDrag(
        operation,
        handles,
        model
    );
}

void TransformGizmo::beginDrag(const Operation& operation, const Handles& handles, const glm::mat4& model) {
    Drag drag;
    drag.element     = m_hovered;
    drag.startModel  = model;
    drag.planeNormal = dragPlaneNormal(drag.element, handles);
    drag.planePoint  = handles.origin;

    const Math::Ray ray = screenToRay(m_frame.pointer);
    const float t = intersectRayPlane(ray, drag.planePoint, drag.planeNormal);
    drag.startHit = t > 0.0f ? ray.origin + ray.direction * t : handles.origin;
    if (operation.beginDrag) (this->*operation.beginDrag)(drag, ray, handles);
    m_drag = drag;
}

void TransformGizmo::draw(const Operation& operation, const Handles& handles, ImDrawList* dl) const {
    const ImVec2 max(m_frame.min.x + m_frame.size.x, m_frame.min.y + m_frame.size.y);
    dl->PushClipRect(m_frame.min, max, true);
    (this->*operation.draw)(dl, handles);
    dl->PopClipRect();
}

std::optional<ImVec2> TransformGizmo::project(const glm::vec3& worldPos) const {
    ImVec2 screen;
    if (!projectToViewport(
        m_frame.viewProj,
        worldPos,
        m_frame.min,
        m_frame.size,
        screen
    )) return std::nullopt;
    return screen;
}

Math::Ray TransformGizmo::screenToRay(ImVec2 screenPos) const {
    return viewportRay(m_frame.invView, m_frame.invProjection, screenPos, m_frame.min, m_frame.size);
}

glm::vec3 TransformGizmo::toViewer(const glm::vec3& worldPos) const {
    const glm::vec4 clip = m_frame.viewProj * glm::vec4(worldPos, 1.0f);
    return -Math::rayThroughNdc(m_frame.invView, m_frame.invProjection, glm::vec2(clip) / clip.w).direction;
}

TransformGizmo::Element TransformGizmo::hitTestTranslation(const Handles& handles) const {
    const ImVec2 at = m_frame.pointer;
    // The plane handles come first, because they are the smaller targets.
    for (int i = 0; i < 3; ++i) {
        const std::optional<PlaneQuad> quad = planeQuad(i, handles);
        if (!quad) continue;

        // A point is inside when the cross products of all edges have the same sign.
        const auto cross2D = [](ImVec2 o, ImVec2 a, ImVec2 b) {
            return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
        };
        const ImVec2 corners[4] = {handles.originScreen, quad->onFirst, quad->opposite, quad->onSecond};
        bool hasNeg = false;
        bool hasPos = false;
        for (int j = 0; j < 4; ++j) {
            const float c = cross2D(corners[j], corners[(j + 1) % 4], at);
            hasNeg |= c < 0.0f;
            hasPos |= c > 0.0f;
        }
        if (!(hasNeg && hasPos)) return PLANES[i];
    }
    return hitTestAxes(handles);
}

TransformGizmo::Element TransformGizmo::hitTestAxes(const Handles& handles) const {
    float   bestDist = EditorStyle::px(AXIS_HIT_RADIUS);
    Element bestElem = Element::None;
    for (int i = 0; i < 3; ++i) {
        if (!handles.tipShown[i]) continue;
        const float d = distanceToSegment(m_frame.pointer, handles.originScreen, handles.tips[i]);
        if (d < bestDist) {
            bestDist = d;
            bestElem = AXES[i];
        }
    }
    return bestElem;
}

TransformGizmo::Element TransformGizmo::hitTestScale(const Handles& handles) const {
    // The middle comes first, because all three axes start there.
    const float away = distanceToSegment(m_frame.pointer, handles.originScreen, handles.originScreen);
    return away < EditorStyle::px(AXIS_HIT_RADIUS) ? Element::Center : hitTestAxes(handles);
}

TransformGizmo::Element TransformGizmo::hitTestRotation(const Handles& handles) const {
    const Math::Ray ray = screenToRay(m_frame.pointer);

    float   bestDist = EditorStyle::px(AXIS_HIT_RADIUS);
    Element bestElem = Element::None;
    for (int i = 0; i < 3; ++i) {
        const float t = intersectRayPlane(ray, handles.origin, handles.axes[i]);
        if (t < 0.0f) continue;
        const glm::vec3 hit = ray.origin + ray.direction * t;

        // The same test as when the ring is drawn.
        const float faceDot = glm::dot(toViewer(hit), handles.axes[i]);
        if (std::abs(faceDot) <= RING_FACING_MIN) continue;

        // In screen pixels. Both points must be in front of the near plane, or a ring behind it would win every click.
        const float diff = std::abs(glm::length(hit - handles.origin) - handles.length);
        const std::optional<ImVec2> hitScreen    = project(hit);
        const std::optional<ImVec2> hitOffScreen = project(hit + glm::normalize(hit - handles.origin) * diff);
        if (!hitScreen || !hitOffScreen) continue;

        const float dx        = hitScreen->x - hitOffScreen->x;
        const float dy        = hitScreen->y - hitOffScreen->y;
        const float pixelDiff = std::sqrt(dx * dx + dy * dy);
        if (pixelDiff < bestDist) {
            bestDist = pixelDiff;
            bestElem = AXES[i];
        }
    }
    return bestElem;
}

void TransformGizmo::beginRotation(Drag& drag, const Math::Ray& ray, const Handles& handles) const {
    drag.rotationAxis = axisOf(drag.element, handles);
    drag.planeNormal  = drag.rotationAxis;
    const float t = intersectRayPlane(ray, drag.planePoint, drag.planeNormal);
    drag.rotationStartDir = t > 0.0f ? glm::normalize(
        ray.origin + ray.direction * t - handles.origin
    ) : WORLD_AXES[0];
}

void TransformGizmo::beginScale(Drag& drag, const Math::Ray&, const Handles& handles) const {
    const float along = glm::dot(drag.startHit - handles.origin, axisOf(drag.element, handles));
    drag.scaleReach = drag.element == Element::Center ? handles.length : along;
    if (std::abs(drag.scaleReach) < glm::epsilon<float>()) drag.scaleReach = 1.0f;
}

bool TransformGizmo::dragTranslation(glm::mat4& model, const Handles& handles) {
    Drag& drag = *m_drag;
    const Math::Ray ray = screenToRay(m_frame.pointer);
    const float t = intersectRayPlane(ray, drag.planePoint, drag.planeNormal);
    if (t < 0.0f) return false;

    // A plane's movement is already in the plane, and it snaps along both of the plane's axes.
    glm::vec3 delta = ray.origin + ray.direction * t - drag.startHit;
    const int axis  = axisIndex(drag.element);
    if (axis >= 0) {
        delta = handles.axes[axis] * snapTravel(glm::dot(delta, handles.axes[axis]), m_snap.distance);
    } else if (m_snap.distance > 0.0f) {
        const int plane    = planeIndex(drag.element);
        const glm::vec3& a = handles.axes[(plane + 1) % 3];
        const glm::vec3& b = handles.axes[(plane + 2) % 3];
        delta = a * snapTravel(
            glm::dot(delta, a),
            m_snap.distance
        ) + b * snapTravel(glm::dot(delta, b), m_snap.distance);
    }

    drag.done.translation = delta;
    model                 = drag.startModel;
    model[3]              = drag.startModel[3] + glm::vec4(delta, 0.0f);
    return true;
}

bool TransformGizmo::dragRotation(glm::mat4& model, const Handles& handles) {
    Drag& drag = *m_drag;
    const Math::Ray ray = screenToRay(m_frame.pointer);
    const float t = intersectRayPlane(ray, drag.planePoint, drag.planeNormal);
    if (t < 0.0f) return false;

    glm::vec3   currentDir = ray.origin + ray.direction * t - handles.origin;
    const float currentLen = glm::length(currentDir);
    if (currentLen < glm::epsilon<float>()) return false;
    currentDir /= currentLen;

    // The angle itself is rounded, because rounding Euler angles would fail near gimbal lock.
    const float dotVal   = std::clamp(glm::dot(drag.rotationStartDir, currentDir), -1.0f, 1.0f);
    const float crossDot = glm::dot(glm::cross(drag.rotationStartDir, currentDir), drag.rotationAxis);
    const float angle    = snapTravel(std::atan2(crossDot, dotVal), m_snap.angle);
    drag.done.rotation = glm::angleAxis(angle, drag.rotationAxis);

    const glm::mat4 toOrigin   = glm::translate(glm::mat4(1.0f), -handles.origin);
    const glm::mat4 fromOrigin = glm::translate(glm::mat4(1.0f), handles.origin);
    const glm::mat4 rotation   = glm::rotate(glm::mat4(1.0f), angle, drag.rotationAxis);
    model = fromOrigin * rotation * toOrigin * drag.startModel;
    return true;
}

bool TransformGizmo::dragScale(glm::mat4& model, const Handles& handles) {
    Drag& drag = *m_drag;
    const Math::Ray ray = screenToRay(m_frame.pointer);
    const float t = intersectRayPlane(ray, drag.planePoint, drag.planeNormal);
    if (t < 0.0f) return false;

    // From the middle, right and up make it larger.
    const int axis = axisIndex(drag.element);
    const glm::vec3 up    = glm::cross(m_frame.cameraRight, m_frame.cameraDir);
    const glm::vec3 grows = axis >= 0 ? handles.axes[axis] : m_frame.cameraRight + up;
    const float travel = glm::dot(ray.origin + ray.direction * t - drag.startHit, grows);
    const float factor = std::max(1.0f + travel / drag.scaleReach, LEAST_FACTOR);

    // From the middle the largest axis snaps, and the others keep their share of it.
    const glm::vec3 sizes = glm::abs(Transform::fromModelMatrix(drag.startModel).scale);
    const float start     = axis >= 0 ? sizes[axis] : std::max({sizes.x, sizes.y, sizes.z});
    const float snapped   = snapScale(start, start * factor, m_snap.scale);
    const float scaled    = start > 0.0f ? snapped / start : 1.0f;
    drag.done.scale = glm::vec3(axis >= 0 ? 1.0f : scaled);
    if (axis >= 0) drag.done.scale[axis] = scaled;

    model = glm::scale(drag.startModel, drag.done.scale);
    return true;
}

void TransformGizmo::drawTranslation(ImDrawList* dl, const Handles& handles) const {
    static constexpr ImU32 PLANE_FILLS[] = {
        EditorStyle::AXIS_X_FILL_U32,
        EditorStyle::AXIS_Y_FILL_U32,
        EditorStyle::AXIS_Z_FILL_U32
    };
    const Element hl     = highlighted();
    const ImVec2  origin = handles.originScreen;
    for (int i = 0; i < 3; ++i) {
        const std::optional<PlaneQuad> quad = planeQuad(i, handles);
        if (!quad) continue;
        const ImU32 fill = PLANES[i] == hl ? EditorStyle::HIGHLIGHT_FILL_U32 : PLANE_FILLS[i];
        dl->AddQuadFilled(origin, quad->onFirst, quad->opposite, quad->onSecond, fill);
    }

    for (int i = 0; i < 3; ++i) {
        if (!handles.tipShown[i]) continue;
        const ImU32  col   = colorOf(AXES[i]);
        const float  thick = (AXES[i] == hl) ? HIGHLIGHT_THICKNESS : LINE_THICKNESS;
        const ImVec2 tip   = handles.tips[i];
        dl->AddLine(origin, tip, col, EditorStyle::px(thick));

        ImVec2      dir(tip.x - origin.x, tip.y - origin.y);
        const float len = std::sqrt(dir.x * dir.x + dir.y * dir.y);
        if (len <= 1.0f) continue;
        dir.x /= len;
        dir.y /= len;
        const ImVec2 perp(-dir.y, dir.x);
        const float head = EditorStyle::px(ARROW_HEAD_PIXELS);
        const ImVec2 base1(
            tip.x - dir.x * head * 2.0f + perp.x * head,
            tip.y - dir.y * head * 2.0f + perp.y * head
        );
        const ImVec2 base2(
            tip.x - dir.x * head * 2.0f - perp.x * head,
            tip.y - dir.y * head * 2.0f - perp.y * head
        );
        dl->AddTriangleFilled(tip, base1, base2, col);
    }

    dl->AddCircleFilled(origin, EditorStyle::px(CENTER_DOT_RADIUS), CENTER_DOT_U32, 8);
}

void TransformGizmo::drawRotation(ImDrawList* dl, const Handles& handles) const {
    const Element hl = highlighted();
    const float angleStep = 2.0f * glm::pi<float>() / CIRCLE_SEGMENTS;
    const float halfStep  = angleStep * 0.5f;
    for (int i = 0; i < 3; ++i) {
        const ImU32 col = colorOf(AXES[i]);
        const float thick = EditorStyle::px((AXES[i] == hl) ? HIGHLIGHT_THICKNESS : LINE_THICKNESS);
        const glm::vec3 normal = handles.axes[i];
        glm::vec3 tangent;
        glm::vec3 bitangent;
        Math::orthoBasis(normal, tangent, bitangent);

        std::optional<ImVec2> prev;
        for (int s = 0; s <= CIRCLE_SEGMENTS; ++s) {
            const float angle = s * angleStep;
            const glm::vec3 dir = tangent * std::cos(angle) + bitangent * std::sin(angle);
            const std::optional<ImVec2> point = project(handles.origin + dir * handles.length);
            if (s > 0 && point && prev) {
                // Each part of the ring is tested at its middle.
                const float midAngle = angle - halfStep;
                const glm::vec3 midDir   = tangent * std::cos(midAngle) + bitangent * std::sin(midAngle);
                const glm::vec3 midPoint = handles.origin + midDir * handles.length;
                const float faceDot = glm::dot(toViewer(midPoint), normal);
                if (std::abs(faceDot) > RING_FACING_MIN || AXES[i] == hl) {
                    ImU32 segment = col;
                    if (AXES[i] != hl) {
                        const float   alpha = std::clamp(std::abs(faceDot) * 3.0f, 0.2f, 1.0f);
                        const uint8_t a     = static_cast<uint8_t>(255.0f * alpha);
                        segment = (col & 0x00FFFFFF) | (static_cast<ImU32>(a) << 24);
                    }
                    dl->AddLine(*prev, *point, segment, thick);
                }
            }
            prev = point;
        }
    }

    dl->AddCircleFilled(handles.originScreen, EditorStyle::px(CENTER_DOT_RADIUS), CENTER_DOT_U32, 8);
}

void TransformGizmo::drawScale(ImDrawList* dl, const Handles& handles) const {
    const Element hl   = highlighted();
    const float   half = EditorStyle::px(SCALE_BOX_HALF);
    const auto box = [&](const ImVec2& at, ImU32 col) {
        dl->AddRectFilled(ImVec2(at.x - half, at.y - half), ImVec2(at.x + half, at.y + half), col);
    };
    for (int i = 0; i < 3; ++i) {
        if (!handles.tipShown[i]) continue;
        const ImU32 col   = colorOf(AXES[i]);
        const float thick = EditorStyle::px((AXES[i] == hl) ? HIGHLIGHT_THICKNESS : LINE_THICKNESS);
        dl->AddLine(handles.originScreen, handles.tips[i], col, thick);
        box(handles.tips[i], col);
    }
    box(handles.originScreen, colorOf(Element::Center));
}

int TransformGizmo::axisIndex(Element elem) {
    for (int i = 0; i < 3; ++i) {
        if (AXES[i] == elem) return i;
    }
    return -1;
}

int TransformGizmo::planeIndex(Element elem) {
    for (int i = 0; i < 3; ++i) {
        if (PLANES[i] == elem) return i;
    }
    return -1;
}

glm::vec3 TransformGizmo::axisOf(Element elem, const Handles& handles) {
    const int i = axisIndex(elem);
    return i < 0 ? glm::vec3(0.0f) : handles.axes[i];
}

glm::vec3 TransformGizmo::dragPlaneNormal(Element elem, const Handles& handles) const {
    const int plane = planeIndex(elem);
    if (plane >= 0) return handles.axes[plane];

    const int i = axisIndex(elem);
    if (i < 0) return m_frame.cameraDir;

    // An axis that shows shorter than a pixel has no plane that faces the camera. Then the plane of any other axis will do.
    const glm::vec3 cross = glm::cross(m_frame.cameraDir, handles.axes[i]);
    const bool unseen     = glm::length(cross) * GIZMO_SIZE_PIXELS < 1.0f;
    if (unseen) return handles.axes[i == 0 ? 1 : 0];
    return glm::normalize(glm::cross(handles.axes[i], cross));
}

ImU32 TransformGizmo::colorOf(Element elem) const {
    if (elem == highlighted()) return EditorStyle::HIGHLIGHT_U32;
    switch (elem) {
        case Element::AxisX: case Element::PlaneYZ: return EditorStyle::AXIS_X_U32;
        case Element::AxisY: case Element::PlaneXZ: return EditorStyle::AXIS_Y_U32;
        case Element::AxisZ: case Element::PlaneXY: return EditorStyle::AXIS_Z_U32;
        default: return NO_AXIS_U32;
    }
}

std::optional<TransformGizmo::PlaneQuad> TransformGizmo::planeQuad(int i, const Handles& handles) const {
    const int a1 = (i + 1) % 3;
    const int a2 = (i + 2) % 3;
    if (!handles.tipShown[a1] || !handles.tipShown[a2]) return std::nullopt;

    const ImVec2 o = handles.originScreen;
    const ImVec2 dA(
        (handles.tips[a1].x - o.x) * PLANE_QUAD_FRAC,
        (handles.tips[a1].y - o.y) * PLANE_QUAD_FRAC
    );
    const ImVec2 dB(
        (handles.tips[a2].x - o.x) * PLANE_QUAD_FRAC,
        (handles.tips[a2].y - o.y) * PLANE_QUAD_FRAC
    );
    // Seen edge-on it lies on a shaft, whose press it would take, and a drag along it would move nothing.
    const float area = std::abs(dA.x * dB.y - dA.y * dB.x);
    if (area < std::max(std::hypot(dA.x, dA.y), std::hypot(dB.x, dB.y))) return std::nullopt;

    return PlaneQuad{
        ImVec2(o.x + dA.x, o.y + dA.y),
        ImVec2(o.x + dB.x, o.y + dB.y),
        ImVec2(o.x + dA.x + dB.x, o.y + dA.y + dB.y)
    };
}

} // namespace Vkm::Engine
