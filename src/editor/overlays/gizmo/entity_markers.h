#pragma once

#include <vector>

#include <glm/glm.hpp>

#include <imgui.h>

#include "debug/draw/debug_palette.h"
#include "ecs/entity.h"
#include "ui/style/editor_icons.h"

namespace Vkm::Engine {

struct EditorContext;
struct Transform;

/**
 * @brief The radius of a marker's disc, which is also the area that a click hits.
 *
 * @return In screen pixels.
 */
float entityMarkerHitRadius();

/**
 * @brief The viewport's markers: an icon on each light, camera, probe, decal, emitter, sound and joint, of the kinds that View > Show has on, and on what is selected.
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
         * @brief Draw this frame's markers.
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

        /// Draw a marker on each decal.
        void markDecals(const EditorContext& ec, const View& view);

        /// Draw a marker on each particle emitter.
        void markEmitters(const EditorContext& ec, const View& view);

        /**
         * @brief Draw a marker on each audio source and listener.
         *
         * A source has a ring while it plays.
         */
        void markAudio(const EditorContext& ec, const View& view);

        /// Draw a marker on each joint.
        void markJoints(const EditorContext& ec, const View& view);

        /**
         * @brief Draw an entity's marker where its Transform places it, if the view shows that point.
         *
         * @param ec    Gives what is selected, hidden and locked.
         * @param view  The camera and the rectangle to draw with.
         * @param id    The entity to mark.
         * @param tf    Its Transform.
         * @param icon  The glyph for the entity's kind.
         * @param color The glyph's color while the entity is not selected.
         */
        void markPlaced(
            const EditorContext& ec,
            const View& view,
            EntityId id,
            const Transform& tf,
            EditorIcon icon,
            DebugPalette::Color color
        );

        /**
         * @brief Draw an entity's marker, and keep it so that a click can hit it.
         *
         * A hidden entity gets no marker, and one that is not selected gets none while its kind is off. The marker of a locked one is drawn but not kept.
         *
         * @param ec     Gives what is selected, hidden and locked.
         * @param view   The camera and the rectangle to draw with.
         * @param marker The marker to draw.
         * @param icon   The glyph for the entity's kind.
         * @param col    The glyph's color.
         * @return True when it is drawn.
         */
        bool markEntity(
            const EditorContext& ec,
            const View& view,
            const Marker& marker,
            EditorIcon icon,
            ImU32 col
        );

    private:
        std::vector<Marker> m_markers;               ///< Those that a click can hit.
        bool                m_selectedOnly = false;  ///< Whether the kind that draw() marks now is off in View > Show.
};

} // namespace Vkm::Engine
