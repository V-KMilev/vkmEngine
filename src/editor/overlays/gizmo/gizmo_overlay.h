#pragma once

#include <imgui.h>

#include "actions/transform_drag.h"
#include "actions/ui_rect_drag.h"
#include "ecs/entity.h"
#include "overlays/gizmo/transform_gizmo.h"
#include "overlays/gizmo/entity_markers.h"

namespace Vkm::Engine {

struct EditorContext;

/// What the editor draws over the scene to select and move things: the transform gizmo, the markers and the rectangles of selected UI elements.
class GizmoOverlay {
    public:
        GizmoOverlay() = default;
        ~GizmoOverlay() = default;

        GizmoOverlay(const GizmoOverlay& other) = delete;
        GizmoOverlay& operator=(const GizmoOverlay& other) = delete;

        GizmoOverlay(GizmoOverlay && other) = delete;
        GizmoOverlay& operator=(GizmoOverlay && other) = delete;

    public:
        /**
         * @brief Draw the gizmo of the tool in use on the active entity, and apply a drag of it as one undo step.
         *
         * Nothing is drawn with the Select tool or a terrain brush, while the game has the viewport, on the game's UI, or on the camera that the frame is rendered through.
         *
         * @param ec Gives the selection, the camera and the history.
         */
        void drawTransformGizmo(EditorContext& ec);

        /**
         * @brief Tell the engine's DebugDraw which categories to show and which entities are selected.
         *
         * @param ec    Gives the DebugDraw, the switches of View > Show and the selection.
         * @param shown False while the editor is hidden. Then only the General category shows.
         */
        void showWorldGizmos(EditorContext& ec, bool shown) const;

        /**
         * @brief Select what a left click in the viewport hits.
         *
         * An element of the game's UI that blocks clicks comes first, then the nearest visible mesh or marker. On a faint screen (HostChrome::faintScreens) an element takes only a double click, also over a handle. A click on empty space clears the selection. Call it after drawTransformGizmo() and drawUIRectTool(), because any other press that one of them took selects nothing here.
         *
         * @param ec Gives what the frame sees, and the selection to change.
         */
        void handleViewportPick(EditorContext& ec);

        /**
         * @brief Outline each selected UI element, and let a drag move them all alike, by the body of any of them, or resize them, by an edge of the active one.
         *
         * Each drag is one undo step. A press on a body that is let go without a drag is a click.
         *
         * @param ec Gives the selection and the history.
         */
        void drawUIRectTool(EditorContext& ec);

        /// The viewport's markers.
        EntityMarkers& markers() { return m_markers; }

        /**
         * @brief Whether the pointer is over a handle of the gizmo, or over an edge or a corner of a UI element's rectangle.
         *
         * The rectangle's body does not count.
         */
        bool isGizmoOver() const  { return m_gizmo.isOver() || m_rectHover != RectHandle::None; }
        bool isGizmoUsing() const { return m_gizmo.isUsing() || m_rectDrag.handle() != RectHandle::None; }

    private:
        /**
         * @brief Begin a drag of the selected UI elements, if an edge of the active one or the body of any of them is at @p pointer.
         *
         * @param ec      Gives the selection.
         * @param pointer Where the press is, in screen pixels.
         */
        void pressRect(EditorContext& ec, ImVec2 pointer);

        /**
         * @brief The entity whose marker the click hits nearer than @p nearest.
         *
         * A click hits a marker within the disc that it draws on the screen.
         *
         * @param pointer Where the click was, in screen pixels.
         * @param ray     The ray of the click through the scene.
         * @param nearest The distance of the nearest hit so far, in meters along the ray. It takes that of a nearer marker.
         * @return The marker's entity, or null.
         */
        EntityId nearerMarker(ImVec2 pointer, const Math::Ray& ray, float& nearest) const;

    private:
        TransformGizmo m_gizmo;
        TransformDrag  m_drag;  ///< The drag that the gizmo makes.

        RectHandle m_rectHover = RectHandle::None;  ///< The edge or the corner of the active UI element under the pointer, never its body.
        UIRectDrag m_rectDrag;                      ///< The drag of the handle held since the press.
        ImVec2     m_rectFrom{};                    ///< Where the press was, in screen pixels.
        EntityId   m_rectClicked;                   ///< What a press on a body selects when it is let go without a drag.

        EntityMarkers m_markers;
};

} // namespace Vkm::Engine
