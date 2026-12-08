#pragma once

#include <optional>

#include <imgui.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "base/math/ray.h"
#include "overlays/gizmo/gizmo_snap.h"
#include "person.h"

namespace Vkm::Engine {

/// Which handles the gizmo draws.
enum class GizmoOperation { Translate, Rotate, Scale };

/**
 * @brief What a drag of the gizmo has done since it began, in world space.
 *
 * A drag changes only one of the three.
 */
struct GizmoDrag {
    glm::vec3 translation{0.0f};                 ///< In world units.
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};  ///< About the gizmo's origin.
    glm::vec3 scale{1.0f};                       ///< Along each of the model's own axes. A mirrored axis stays mirrored.
};

/// Where the gizmo is drawn this frame.
struct GizmoViewport {
    ImDrawList* drawList    = nullptr;
    glm::mat4   view{1.0f};
    glm::mat4   projection{1.0f};
    ImVec2      min{0.0f, 0.0f};        ///< The top-left corner, in screen pixels.
    ImVec2      size{0.0f, 0.0f};       ///< In screen pixels.
    bool        pointerFree = true;     ///< False when the pointer is over something drawn on top of the scene. Then no drag begins, but one that is under way goes on.
};

/// The gizmo that moves, rotates and scales a model.
class TransformGizmo {
    public:
        TransformGizmo() = default;
        ~TransformGizmo() = default;

        TransformGizmo(const TransformGizmo& other) = delete;
        TransformGizmo& operator=(const TransformGizmo& other) = delete;

        TransformGizmo(TransformGizmo && other) = delete;
        TransformGizmo& operator=(TransformGizmo && other) = delete;

    public:
        /**
         * @brief Draw the gizmo, and handle the pointer for one frame.
         *
         * @param viewport  The viewport it is drawn in.
         * @param operation Which handles to draw.
         * @param mode      Whether the handles follow the model's axes or the world's.
         * @param model     The world matrix of the model, as the drag has left it.
         * @return What the drag has done since it began. Empty in a frame that does not move the model.
         */
        std::optional<GizmoDrag> manipulate(
            const GizmoViewport& viewport,
            GizmoOperation operation,
            GizmoMode mode,
            const glm::mat4& model
        );

        bool isOver() const  { return m_hovered != Element::None; }
        bool isUsing() const { return m_drag.has_value(); }

        /**
         * @brief End the current drag.
         *
         * Call this when the gizmo is no longer drawn in the middle of a drag, or isUsing() stays true.
         */
        void endDrag() { m_drag.reset(); }

        /**
         * @brief Drop the hover and any drag, in a frame that does not call manipulate().
         *
         * Without this, isOver() goes on reporting the last hover. When the button is let go over a handle, use endDrag(), which keeps the hover.
         */
        void cancelInteraction() {
            m_hovered = Element::None;
            endDrag();
        }

        /**
         * @brief Set the steps that drags move in.
         *
         * @param snap A default GizmoSnap turns snapping off.
         */
        void setSnap(const GizmoSnap& snap) { m_snap = snap; }

    private:
        /// A handle of the gizmo: an axis, a plane, or the middle, which scales all three axes alike.
        enum class Element : int {
            None = 0,
            AxisX, AxisY, AxisZ,
            PlaneYZ, PlaneXZ, PlaneXY,
            Center,
        };

        static constexpr Element AXES[3]   = {Element::AxisX, Element::AxisY, Element::AxisZ};        ///< By the axis that each moves along.
        static constexpr Element PLANES[3] = {Element::PlaneYZ, Element::PlaneXZ, Element::PlaneXY};  ///< By the axis that is the normal of each.

        // In design pixels.
        static constexpr float GIZMO_SIZE_PIXELS   = 127.0f;
        static constexpr float AXIS_HIT_RADIUS     = 11.5f;
        static constexpr float PLANE_QUAD_FRAC     = 0.28f;  ///< A fraction of the axis's length.
        static constexpr float ARROW_HEAD_PIXELS   = 7.0f;
        static constexpr float SCALE_BOX_HALF      = 4.6f;
        static constexpr float CENTER_DOT_RADIUS   = 3.5f;
        static constexpr int   CIRCLE_SEGMENTS     = 64;
        static constexpr float LINE_THICKNESS      = 2.9f;
        static constexpr float HIGHLIGHT_THICKNESS = 4.0f;

        /// This frame's camera, viewport and pointer.
        struct Frame {
            glm::mat4 viewProj{1.0f};
            glm::mat4 invView{1.0f};
            glm::mat4 invProjection{1.0f};
            glm::vec3 cameraDir{0.0f};
            glm::vec3 cameraRight{1.0f, 0.0f, 0.0f};
            ImVec2    min{0.0f, 0.0f};                ///< The viewport's top-left corner, in screen pixels.
            ImVec2    size{0.0f, 0.0f};               ///< In screen pixels.
            ImVec2    pointer{0.0f, 0.0f};
        };

        /// Where the handles are, in the world and on the screen.
        struct Handles {
            glm::vec3 origin{0.0f};
            glm::vec3 axes[3]     = {};          ///< Of the world or of the model, by the mode.
            float     length      = 1.0f;        ///< In the world. It is GIZMO_SIZE_PIXELS on the screen, and also the radius of the rings.
            bool      shown       = false;       ///< Whether the origin is in front of the near plane. If not, nothing is drawn or hit.
            ImVec2    originScreen{0.0f, 0.0f};
            ImVec2    tips[3]     = {};          ///< In screen pixels.
            bool      tipShown[3] = {};          ///< Whether each tip is in front of the near plane. If not, the handles of that axis are dropped.
        };

        /// A drag that is under way.
        struct Drag {
            Element   element    = Element::None;
            glm::vec3 planeNormal{0.0f};                 ///< Of the plane that the pointer's ray is intersected with.
            glm::vec3 planePoint{0.0f};
            glm::vec3 startHit{0.0f};                    ///< Where the ray hit the plane when the drag began.
            glm::mat4 startModel{1.0f};
            glm::vec3 startPos{0.0f};
            glm::quat startRot{1.0f, 0.0f, 0.0f, 0.0f};
            glm::vec3 startScale{1.0f};
            glm::vec3 rotationAxis{0.0f};
            glm::vec3 rotationStartDir{0.0f};            ///< From the origin to the point where the drag began.
            float     scaleReach = 1.0f;                 ///< How far the pointer travels to double the scale: for an axis, from the origin to where the drag began. It is never near 0.
            GizmoDrag done;
        };

        /// The corners of a plane handle on the screen, besides the origin.
        struct PlaneQuad {
            ImVec2 onFirst;   ///< On axis (i + 1) % 3, at PLANE_QUAD_FRAC of its length.
            ImVec2 onSecond;  ///< On axis (i + 2) % 3, at PLANE_QUAD_FRAC of its length.
            ImVec2 opposite;  ///< Opposite the origin.
        };

        /// The functions of one operation.
        struct Operation {
            Element (TransformGizmo::*hitTest)(const Handles& handles) const;
            void (TransformGizmo::*beginDrag)(Drag& drag, const Math::Ray& ray, const Handles& handles) const;  ///< Sets what this operation's drag needs besides the common start. Null when it needs nothing.
            bool (TransformGizmo::*drag)(glm::mat4& model, const Handles& handles);                           ///< Records the drag, and sets @p model to where the drag has taken it. Returns whether it did.
            void (TransformGizmo::*draw)(ImDrawList* dl, const Handles& handles) const;
        };

    private:
        /// The functions of @p operation.
        static const Operation& operationOf(GizmoOperation operation);

        /**
         * @brief The handles of @p model along the axes of @p mode.
         *
         * Each axis is @p length long in the world.
         */
        Handles handlesOf(const glm::mat4& model, GizmoMode mode, float length) const;

        /// The length in the world that is GIZMO_SIZE_PIXELS on the screen at @p origin, or 1 when it cannot be measured.
        float screenFactor(const glm::vec3& origin) const;

        /**
         * @brief Light up the handle under the pointer, and begin a drag of it on a click.
         *
         * @param model       The world matrix that a drag starts from.
         * @param pointerFree See GizmoViewport::pointerFree.
         */
        void hover(
            const Operation& operation,
            const Handles& handles,
            const glm::mat4& model,
            bool pointerFree
        );

        /// Begin a drag of the handle that is lit up.
        void beginDrag(const Operation& operation, const Handles& handles, const glm::mat4& model);

        /// Draw the handles into @p dl, clipped to the viewport.
        void draw(const Operation& operation, const Handles& handles, ImDrawList* dl) const;

        /**
         * @brief The screen position of a world point.
         *
         * @return Nothing when the point is behind the near plane. Drop every handle that needs it then.
         */
        std::optional<ImVec2> project(const glm::vec3& worldPos) const;

        /**
         * @brief The ray in the world that goes through a point on the screen.
         *
         * @return A ray that starts on the near plane.
         */
        Math::Ray screenToRay(ImVec2 screenPos) const;

        /**
         * @brief The unit direction from a world point back along the view ray that meets it.
         *
         * @param worldPos In front of the near plane.
         */
        glm::vec3 toViewer(const glm::vec3& worldPos) const;

        Element hitTestTranslation(const Handles& handles) const;
        Element hitTestRotation(const Handles& handles) const;
        Element hitTestAxes(const Handles& handles) const;
        Element hitTestScale(const Handles& handles) const;

        void beginRotation(Drag& drag, const Math::Ray& ray, const Handles& handles) const;
        void beginScale(Drag& drag, const Math::Ray& ray, const Handles& handles) const;

        bool dragTranslation(glm::mat4& model, const Handles& handles);
        bool dragRotation(glm::mat4& model, const Handles& handles);
        bool dragScale(glm::mat4& model, const Handles& handles);

        void drawTranslation(ImDrawList* dl, const Handles& handles) const;
        void drawRotation(ImDrawList* dl, const Handles& handles) const;
        void drawScale(ImDrawList* dl, const Handles& handles) const;

        /**
         * @brief The index of an axis handle, for an array of three axes.
         *
         * @param elem Any handle.
         * @return 0, 1 or 2 for AxisX, AxisY or AxisZ, and -1 for anything else.
         */
        static int axisIndex(Element elem);

        /// The index of the axis that is the normal of plane handle @p elem, or -1 for anything else.
        static int planeIndex(Element elem);

        /// The direction of the axis handle @p elem, or zero for anything else.
        static glm::vec3 axisOf(Element elem, const Handles& handles);

        /**
         * @brief The normal of the plane that a drag of @p elem intersects the pointer's ray with.
         *
         * For an axis, that plane contains it and faces the camera. For the middle, it is the camera's own.
         */
        glm::vec3 dragPlaneNormal(Element elem, const Handles& handles) const;

        /// The handle that is dragged, or else the one under the pointer.
        Element highlighted() const { return m_drag ? m_drag->element : m_hovered; }

        /// The color to draw @p elem in: its axis's color, or the highlight's.
        ImU32 colorOf(Element elem) const;

        /**
         * @brief The quad of plane handle @p i, in screen pixels.
         *
         * Empty when the tip of an axis that it spans is behind the near plane.
         */
        std::optional<PlaneQuad> planeQuad(int i, const Handles& handles) const;

    private:
        Frame               m_frame;
        Element             m_hovered = Element::None;
        std::optional<Drag> m_drag;
        GizmoSnap           m_snap;
};

} // namespace Vkm::Engine
