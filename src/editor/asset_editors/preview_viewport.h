#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "base/math/aabb.h"
#include "preview/preview_framing.h"
#include "system/render/editor_render_hooks.h"

namespace Vkm::Engine {

struct EditorContext;

/**
 * @brief The view in which an asset editor shows its asset.
 *
 * The mouse orbits, pans and zooms it.
 */
class PreviewViewport {
    public:
        /**
         * @brief A viewport whose picture is kept under @p key.
         *
         * @param key From PreviewCache::viewportKey.
         */
        explicit PreviewViewport(uint64_t key);
        ~PreviewViewport() = default;

        PreviewViewport(const PreviewViewport& other) = delete;
        PreviewViewport& operator=(const PreviewViewport& other) = delete;

        PreviewViewport(PreviewViewport && other) = delete;
        PreviewViewport& operator=(PreviewViewport && other) = delete;

    public:
        /**
         * @brief Draw the viewport into the current window, and handle the mouse over it.
         *
         * @param ec      The frame.
         * @param draws   What to show, in the preview's own space.
         * @param version The picture is rendered again when it changes.
         * @param size    In screen pixels. A component of 0 takes the room that is left.
         * @param framed  The distance to frame the draws at, in framed distances. 1 fits their box. A new value frames them again.
         */
        void draw(
            EditorContext& ec,
            std::vector<PreviewDraw> draws,
            uint64_t version,
            glm::vec2 size,
            float framed = PreviewFraming{}.distance
        );

    private:
        /**
         * @brief Turn, pan or zoom the view by the mouse.
         *
         * The picture must be the item that was just drawn.
         *
         * @param height  The picture's height in screen pixels.
         * @param hovered Whether the pointer is on the picture. The wheel zooms only then.
         */
        void steer(float height, bool hovered);

        /**
         * @brief The picture of @p draws, rendered again only when something changed.
         *
         * @param ec      The frame.
         * @param draws   What to show.
         * @param box     The box around the draws.
         * @param version Changes when what the draws show changes.
         * @param extent  The picture's size, in screen pixels.
         * @return The picture, or 0 while there is none yet.
         */
        GpuTextureId picture(
            EditorContext& ec,
            std::vector<PreviewDraw> draws,
            const Math::AABB& box,
            uint64_t version,
            glm::vec2 extent
        );

        /**
         * @brief Draw the buttons for the backdrop and the light.
         *
         * @p corner is the picture's top left.
         */
        void drawStrip(glm::vec2 corner);

    private:
        uint64_t       m_key;
        float          m_framedAt = 0.0f;  ///< The distance that the draws were last framed at. 0 before the first draw().
        PreviewFraming m_framing;
};

} // namespace Vkm::Engine
