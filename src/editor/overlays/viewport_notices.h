#pragma once

#include <cstdint>
#include <optional>

#include <imgui.h>

namespace Vkm::Engine {

struct EditorContext;
class CameraControllerSystem;

/**
 * @brief The notices that the viewport shows over the scene this frame.
 *
 * Notices at the same place are stacked downward, in the order they are shown.
 */
class ViewportNotices {
    public:
        /// Where a notice is placed: from the center of the view down, or from its top.
        enum class Place : uint8_t {
            Middle,
            Head
        };

        /// What one notice says.
        struct Notice {
            const char*           text;
            const char*           detail   = nullptr;       ///< A second, dimmer line, or null for none.
            std::optional<ImVec4> ink      = std::nullopt;  ///< Of the first line. With none, it is the usual color of text.
            std::optional<float>  progress = std::nullopt;  ///< A bar under the lines, from 0 to 1.
            float                 fade     = 1.0f;          ///< The opacity.
        };

    public:
        /**
         * @brief Start this frame's notices.
         *
         * @param ec Gives the viewport's rectangle.
         */
        explicit ViewportNotices(const EditorContext& ec);
        ~ViewportNotices() = default;

        ViewportNotices(const ViewportNotices& other) = delete;
        ViewportNotices& operator=(const ViewportNotices& other) = delete;

        ViewportNotices(ViewportNotices && other) = delete;
        ViewportNotices& operator=(ViewportNotices && other) = delete;

    public:
        /**
         * @brief Draw @p notice at @p place, below those already there.
         *
         * @param place  The middle or the top of the view.
         * @param notice What it says.
         */
        void show(Place place, const Notice& notice);

        /// Where the notices at the top end, in screen pixels.
        float head() const { return m_head; }

    private:
        ImVec2 m_min;
        ImVec2 m_size;
        float  m_middle = -1.0f;  ///< The top of the next notice in the middle. Below 0 while there is none.
        float  m_head   = 0.0f;   ///< The top of the next notice at the top of the view.
};

/**
 * @brief Show the notices about the editor's view: a play session without an active camera, a world that is arriving, and the fly speed that the wheel set.
 *
 * @param notices This frame's notices.
 * @param ec      Gives the frame and the keys that the notices name.
 * @param camera  Gives the fly speed, and for how long it is still shown.
 */
void showViewportNotices(
    ViewportNotices& notices,
    const EditorContext& ec,
    const CameraControllerSystem& camera
);

} // namespace Vkm::Engine
