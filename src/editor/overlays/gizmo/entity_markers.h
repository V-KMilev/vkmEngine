#pragma once

#include <vector>

#include <glm/glm.hpp>

#include <imgui.h>

#include "ecs/entity.h"
#include "ui/style/editor_icons.h"

namespace Vkm::Engine {

struct EditorContext;

/**
 * @brief The radius of a marker's disc, which is also the area that a click hits.
 *
 * @return In screen pixels.
 */
float entityMarkerHitRadius();

/**
 * @brief The viewport's markers: an icon on each light, camera, probe, emitter, sound and joint.
 *
 * A marker stands for what the view does not show. A decal with a material shows itself, so it is marked only while it is selected or under the pointer.
 */
class EntityMarkers {
    public:
        /// A marker that was drawn this frame.
        struct Marker {
            EntityId  id;
            ImVec2    screen;
            glm::vec3 world;  ///< The point in the world that it marks.
        };

    public:
        EntityMarkers() = default;
        ~EntityMarkers() = default;

        EntityMarkers(const EntityMarkers& other) = delete;
        EntityMarkers& operator=(const EntityMarkers& other) = delete;

        EntityMarkers(EntityMarkers && other) = delete;
        EntityMarkers& operator=(EntityMarkers && other) = delete;

    public:
        /**
         * @brief Draw this frame's markers, of the kinds that View > Show has on.
         *
         * @param ec The editor's context for the frame.
         */
        void draw(const EditorContext& ec);

        /// The markers of the last draw() that a click can hit.
        const std::vector<Marker>& drawn() const { return m_markers; }

    private:
        /**
         * @brief The camera and the rectangle that the markers are drawn with.
         *
         * While it exists, drawing is clipped to that rectangle.
         */
        class View;

    private:
        /// Draw a marker on each light, in the light's color.
        void markLights(const EditorContext& ec, const View& view);

        /// Draw a marker on each camera except the one that the frame is rendered through.
        void markCameras(const EditorContext& ec, const View& view);

        /// Draw a marker on each reflection probe and irradiance volume.
        void markProbes(const EditorContext& ec, const View& view);

        /// Draw a marker on each particle emitter, and on each decal that the view does not show.
        void markEffects(const EditorContext& ec, const View& view);

        /**
         * @brief The decal under the pointer.
         *
         * @return Of those whose box is there, the one whose middle is nearest on the screen, so that the pointer can go to the middle of each. Null for none.
         */
        static EntityId pointedDecal(const EditorContext& ec, const View& view);

        /**
         * @brief Draw a marker on each audio source and listener.
         *
         * A source has a ring while it plays.
         */
        void markAudio(const EditorContext& ec, const View& view);

        /// Draw a marker on each joint.
        void markJoints(const EditorContext& ec, const View& view);

        /**
         * @brief Draw an entity's marker, and keep it so that a click can hit it.
         *
         * A hidden entity gets no marker. The marker of a locked one is drawn but not kept.
         *
         * @param ec     Gives what the Hierarchy hides and locks.
         * @param view   The camera and the rectangle to draw with.
         * @param marker The marker to draw.
         * @param icon   The glyph for the entity's kind.
         * @param col    The glyph's color.
         */
        void markEntity(
            const EditorContext& ec,
            const View& view,
            const Marker& marker,
            EditorIcon icon,
            ImU32 col
        );

    private:
        std::vector<Marker> m_markers;  ///< Those that a click can hit.
};

} // namespace Vkm::Engine
