#pragma once

#include <optional>

#include <glm/glm.hpp>

#include "base/math/ray.h"

namespace Vkm::Engine {

struct FrameContext;
struct UICanvas;

/**
 * @brief The 3D view a game draws through: where it sits in the window, and the scene's active camera filling it.
 *
 * It turns the pointer into a ray into the world, and a point of the world into a place on a canvas. The view is the HostChrome's rect, which in the editor is not the window. A host's own view (HostView) is not asked.
 */
class ScreenView {
    public:
        ScreenView()  = default;
        ~ScreenView() = default;

        ScreenView(const ScreenView& other) = default;
        ScreenView& operator=(const ScreenView& other) = default;

        ScreenView(ScreenView && other) = default;
        ScreenView& operator=(ScreenView && other) = default;

    public:
        /**
         * @brief The view as it stands now.
         *
         * @param ctx Gives the active camera, the window and the host's rect in it.
         * @return A view; valid() is false with no camera or an empty rect.
         */
        static ScreenView of(const FrameContext& ctx);

        bool valid() const { return m_valid; }

        /**
         * @brief The ray from the camera through a point of the window.
         *
         * @param windowPoint In window pixels, as InputMap::pointer() reports the cursor.
         * @return The ray, its origin on the near plane; nothing when the point is outside the view or there is no view.
         */
        std::optional<Math::Ray> rayThrough(const glm::vec2& windowPoint) const;

        /**
         * @brief Where a point of the world lands on a canvas, in the canvas's own pixels.
         *
         * Measured from the canvas's top left, in the units its UIElements are placed in.
         *
         * @param world  A position in the world, not a direction.
         * @param canvas The canvas, whose scaling the answer is in.
         * @return The place; nothing for a point behind the camera, or with no view.
         */
        std::optional<glm::vec2> toCanvas(const glm::vec3& world, const UICanvas& canvas) const;

    private:
        bool      m_valid        = false;
        glm::mat4 m_view{1.0f};
        glm::mat4 m_projection{1.0f};
        glm::vec2 m_origin{0.0f};         ///< The view's top left, framebuffer pixels.
        glm::vec2 m_size{0.0f};           ///< Framebuffer pixels.
        float     m_pointerScale = 1.0f;  ///< Framebuffer pixels per window pixel.
};

} // namespace Vkm::Engine
