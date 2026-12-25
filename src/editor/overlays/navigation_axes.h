#pragma once

namespace Vkm::Engine {

struct EditorContext;

/**
 * @brief The axes in the corner of the viewport.
 *
 * A click on an end turns the view to look along that axis, at the selected entity, or else at what it looked at.
 */
class NavigationAxes {
    public:
        NavigationAxes() = default;
        ~NavigationAxes() = default;

        NavigationAxes(const NavigationAxes& other) = delete;
        NavigationAxes& operator=(const NavigationAxes& other) = delete;

        NavigationAxes(NavigationAxes && other) = delete;
        NavigationAxes& operator=(NavigationAxes && other) = delete;

    public:
        /**
         * @brief Draw the axes in the bottom-right corner of the viewport, and handle a click on an end.
         *
         * @param ec    Gives the viewport and the camera that a click turns.
         * @param shown Whether to draw the axes at all.
         */
        void draw(EditorContext& ec, bool shown);

        /**
         * @brief Whether the pointer was over an end of an axis in the last draw().
         *
         * @return True when the viewport must not take the click.
         */
        bool isHovered() const { return m_hovered; }

        /**
         * @brief How far the axes reach from the edges of the viewport, with the gap to them.
         *
         * @return In screen pixels, the same on both axes.
         */
        static float extent();

    private:
        /**
         * @brief Show the hand cursor over an end, and the end's tooltip once the pointer has rested on it.
         *
         * @param label    The label of the end under the pointer.
         * @param restedOn The label of the end that it was over last frame, or null for none.
         */
        void showTip(const char* label, const char* restedOn);

    private:
        bool        m_hovered   = false;
        const char* m_restedOn  = nullptr;  ///< The label of the end that the pointer was over last frame. Null for none.
        float       m_restedFor = 0.0f;     ///< How long the pointer has stayed over that end, in seconds.
};

} // namespace Vkm::Engine
