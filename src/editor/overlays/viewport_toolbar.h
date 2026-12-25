#pragma once

#include <cstdint>

namespace Vkm::Engine {

struct EditorContext;
struct Preferences;
enum class EditorTool;
enum class RenderMode : uint8_t;

/// The viewport's tool strip and view bar.
class ViewportToolbar {
    public:
        ViewportToolbar() = default;
        ~ViewportToolbar() = default;

        ViewportToolbar(const ViewportToolbar& other) = delete;
        ViewportToolbar& operator=(const ViewportToolbar& other) = delete;

        ViewportToolbar(ViewportToolbar && other) = delete;
        ViewportToolbar& operator=(ViewportToolbar && other) = delete;

    public:
        /**
         * @brief Draw the tool strip along the left edge of the viewport.
         *
         * It is not drawn while the game has the viewport.
         *
         * @param ec Gives the tool and the snap settings, which the buttons change.
         */
        void draw(EditorContext& ec);

        /**
         * @brief Draw the view bar along the right edge of the viewport.
         *
         * It is not drawn while the game has the viewport.
         *
         * @param ec Gives the display settings and the camera, which the buttons change.
         */
        void drawViewBar(EditorContext& ec);

        /**
         * @brief Whether the pointer was over the tool strip or the view bar when they were last drawn.
         *
         * @return True when the viewport must not take the click.
         */
        bool isHovered() const { return m_hovered || m_viewBarHovered; }

        /**
         * @brief What the pointer does with @p tool, in one line for the status bar.
         *
         * @param tool The tool in use.
         * @return The line of text.
         */
        static const char* hint(EditorTool tool);

        /**
         * @brief How far down the viewport the view bar reaches, with the gap above it.
         *
         * @return From the top of the viewport, in screen pixels.
         */
        static float viewBarBottom();

        /**
         * @brief Draw the shading modes as rows with a tick on the current one.
         *
         * Call this inside a popup or a menu.
         *
         * @param mode The current mode. It takes the one that is picked.
         */
        static void shadingRows(RenderMode& mode);

        /**
         * @brief Draw what the view can show as rows with ticks.
         *
         * Call this inside a popup or a menu, which stays open when a row is clicked. The markers and shapes are those of the view as it is now, the editor's or the game's.
         *
         * @param ec Holds the switches, which the rows change.
         */
        static void showRows(EditorContext& ec);

    private:
        /**
         * @brief Draw the menu that a right click on the snap button opens.
         *
         * @param prefs Takes the step that is picked.
         */
        static void drawSnapSteps(Preferences& prefs);

    private:
        bool m_hovered        = false;
        bool m_viewBarHovered = false;
};

} // namespace Vkm::Engine
