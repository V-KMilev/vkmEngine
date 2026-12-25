#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "ecs/component/ui/ui_element.h"
#include "ecs/entity.h"
#include "editor_core_context.h"

namespace Vkm::Engine {

/// The part of a UI element's rectangle that a drag holds.
enum class RectHandle : uint8_t {
    None,
    Body,
    Left,
    Right,
    Top,
    Bottom,
    TopLeft,
    TopRight,
    BottomLeft,
    BottomRight,
};

/**
 * @brief The element that a drag of @p handle by @p delta makes of @p start.
 *
 * An edge or a corner resizes it while the opposite side stays in place.
 *
 * The result is rounded to whole pixels. An axis whose length is only its size stays at least one pixel long.
 *
 * @param start  The element when the drag began.
 * @param handle The part that is held.
 * @param delta  How far the pointer has gone, in the canvas's reference pixels, with y down.
 * @return The element as the drag leaves it.
 */
UIElement dragRect(UIElement start, RectHandle handle, glm::vec2 delta);

/**
 * @brief A drag of the selected UI elements, which moves or resizes them all alike, as one undo step.
 */
class UIRectDrag {
    public:
        UIRectDrag() = default;
        ~UIRectDrag() = default;

        UIRectDrag(const UIRectDrag& other) = delete;
        UIRectDrag& operator=(const UIRectDrag& other) = delete;

        UIRectDrag(UIRectDrag && other) = delete;
        UIRectDrag& operator=(UIRectDrag && other) = delete;

    public:
        /**
         * @brief Begin a drag of the selected elements.
         *
         * The body does not move an element under another that it moves, because that one goes along.
         *
         * @param ec     The frame.
         * @param handle The part that is held: the body of any of them, or an edge or a corner of the active one.
         */
        void begin(const EditorCoreContext& ec, RectHandle handle);

        /**
         * @brief Move or resize each element from what it was at the start.
         *
         * @param ec         The frame.
         * @param travel     How far the pointer has gone, in pixels of the viewport, with y down.
         * @param viewHeight The height of the viewport, in its pixels.
         */
        void move(EditorCoreContext& ec, glm::vec2 travel, float viewHeight) const;

        void end() { m_handle = RectHandle::None; }

        /// The handle that is held, or None while no drag runs.
        RectHandle handle() const { return m_handle; }

        /// The active element, as the drag began.
        EntityId element() const { return m_element; }

    private:
        /// An element that the drag changes, as it was at the start.
        struct Dragged {
            EntityId  id;
            UIElement start;
        };

    private:
        std::vector<Dragged> m_dragged;
        EntityId             m_element;
        RectHandle           m_handle = RectHandle::None;
};

} // namespace Vkm::Engine
