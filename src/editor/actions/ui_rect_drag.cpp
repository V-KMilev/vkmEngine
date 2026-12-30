#include "actions/ui_rect_drag.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

#include "ecs/component/ui/ui_canvas.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "editor_state.h"
#include "undo/component_edit.h"
#include "undo/composite_command.h"

namespace Vkm::Engine {

UIElement dragRect(UIElement start, RectHandle handle, glm::vec2 delta) {
    if (handle == RectHandle::None) return start;
    if (handle == RectHandle::Body) {
        start.position = glm::round(start.position + delta);
        return start;
    }
    const bool left = handle == RectHandle::Left || handle == RectHandle::TopLeft
        || handle == RectHandle::BottomLeft;
    const bool right = handle == RectHandle::Right || handle == RectHandle::TopRight
        || handle == RectHandle::BottomRight;
    const bool top = handle == RectHandle::Top || handle == RectHandle::TopLeft
        || handle == RectHandle::TopRight;
    const bool bottom = handle == RectHandle::Bottom || handle == RectHandle::BottomLeft
        || handle == RectHandle::BottomRight;

    // On an axis that takes a share of the parent or fits its content, the size is only the margin, so it may be negative.
    const auto grow = [](float size, float by, bool margin) {
        return std::round(margin ? size + by : std::max(size + by, 1.0f)) - size;
    };
    const bool wide = start.relativeSize.x != 0.0f || start.fits(0);
    const bool tall = start.relativeSize.y != 0.0f || start.fits(1);
    const float dx  = right ? grow(start.size.x, delta.x, wide)
        : left ? -grow(start.size.x, -delta.x, wide) : 0.0f;
    const float dy = bottom ? grow(start.size.y, delta.y, tall)
        : top ? -grow(start.size.y, -delta.y, tall) : 0.0f;
    if (right)  start.position.x += dx * start.pivot.x;
    if (left)   start.position.x += dx * (1.0f - start.pivot.x);
    if (bottom) start.position.y += dy * start.pivot.y;
    if (top)    start.position.y += dy * (1.0f - start.pivot.y);
    start.size.x += right ? dx : -dx;
    start.size.y += bottom ? dy : -dy;
    return start;
}

namespace {

// Not hasSelectedAncestor, because a selected canvas is no element and does not move.
bool goesAlong(const Scene& scene, const Selection& selection, EntityId element) {
    bool found = false;
    HierarchyOperations::forSelfAndAncestors(scene, element, [&](EntityId at) {
        found = at != element && selection.contains(at) && scene.has<UIElement>(at);
        return !found;
    });
    return found;
}

} // namespace

void UIRectDrag::begin(const EditorCoreContext& ec, RectHandle handle) {
    const Scene& scene = ec.world();
    const Selection& selection = ec.state.document.selection;
    m_handle  = handle;
    m_element = selection.active();
    m_dragged.clear();
    for (const EntityId id : selection.entities()) {
        const UIElement* start = scene.tryGet<UIElement>(id);
        if (!start || (handle == RectHandle::Body && goesAlong(scene, selection, id))) continue;
        m_dragged.push_back({id, *start});
    }
}

void UIRectDrag::move(EditorCoreContext& ec, glm::vec2 travel, glm::vec2 viewSize) const {
    static constexpr char LABEL[] = "Move UI Element";
    Scene& scene = ec.frame.scene;
    auto step = std::make_unique<CompositeCommand>(LABEL);
    for (const Dragged& dragged : m_dragged) {
        UIElement* live = scene.tryGet<UIElement>(dragged.id);
        if (!live) continue;
        const EntityId holder = HierarchyOperations::findInSelfOrAncestors<UICanvas>(scene, dragged.id);
        const UICanvas* canvas = scene.tryGet<UICanvas>(holder);
        const float scale = canvas ? UICanvas::scaleIn(*canvas, viewSize) : 1.0f;
        const UIElement now = dragRect(dragged.start, m_handle, travel / scale);
        if (now.position == live->position && now.size == live->size) continue;
        const UIElement was = *live;
        live->position = now.position;
        live->size     = now.size;
        step->add(editStep(ComponentEdit<UIElement>{scene, ec.frame.resources, dragged.id, was, *live, LABEL}));
    }
    // The steps of one drag merge into one.
    if (!step->empty()) ec.state.document.commands.push(std::move(step));
}

} // namespace Vkm::Engine
