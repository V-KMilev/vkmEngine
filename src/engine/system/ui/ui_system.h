#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "core/host_chrome.h"
#include "core/system.h"
#include "core/frame/ui_draw_data.h"
#include "ecs/entity.h"
#include "ecs/component/ui/ui_rect.h"
#include "system/ui/frame_rate_readout.h"
#include "system/ui/stats_window.h"
#include "system/ui/ui_draw_writer.h"

namespace Vkm::Engine {

struct UIElement;
struct UIScroll;
struct UIStack;

/**
 * @brief Lays out the UI, builds the frame's list of 2D shapes to draw, and handles the pointer, the text fields and the settings.
 *
 * See docs/ui/inside.md, "The frame".
 */
class UISystem : public System {
    public:
        UISystem() = default;
        ~UISystem() override = default;

        UISystem(const UISystem& other) = delete;
        UISystem& operator=(const UISystem& other) = delete;

        UISystem(UISystem && other) = delete;
        UISystem& operator=(UISystem && other) = delete;

    public:
        void update(FrameContext& ctx) override;

    private:
        /// A canvas that is not hidden in this frame.
        struct CanvasRef {
            int32_t  sortOrder  = 0;
            EntityId entity;
            bool     pausesGame = false;  ///< A canvas below one that pauses shows only if it pauses too.
            bool     faint      = false;  ///< One of HostChrome::faintScreens.
        };

        /// An element of the current layout that blocks the pointer, in the order of drawing.
        struct Blocker {
            EntityId entity;
            UIRect   seen;  ///< The part that is visible, in screen pixels.
        };

        /// A button of the current layout, in the order of drawing.
        struct ButtonHit {
            EntityId entity;
            UIRect   rect;          ///< The whole button, in screen pixels.
            float    scale = 1.0f;  ///< How many screen pixels one reference pixel is.
        };

        /// A scroll view of the current layout, in the order of drawing.
        struct ScrollView {
            EntityId entity;
            UIRect   window;              ///< The part that is visible, in screen pixels.
            size_t   blockersBefore = 0;  ///< How many blockers were drawn before it.
        };

        /// A shown element of the canvas that is being laid out, or the canvas itself, which comes first.
        struct LaidElement {
            EntityId       entity;
            size_t         parent     = 0;               ///< Its place in m_laid.
            UIElement*     element    = nullptr;         ///< Null for the canvas.
            const UIStack* stack      = nullptr;
            UIScroll*      scroll     = nullptr;
            UIPlace        content;                      ///< Its rect moved by its scroll offset, with the clip, the scale and the opacity.
            glm::vec2      slot       = {0.0f, 0.0f};    ///< The size of its parent, or of its place in a stack.
            glm::vec2      inner      = {0.0f, 0.0f};    ///< How much room its words or its children take, on the axes that fit them.
            float          taken      = 0.0f;            ///< Along the stack's axis, by the children that are placed.
            bool           clips      = false;           ///< It hands its own corner on, and not its children's.
            glm::vec2      own        = nothingDrawn();  ///< The far corner of what it drew itself.
            glm::vec2      contentMax = nothingDrawn();  ///< The far corner of what its children drew.
        };

    private:
        /// Show the cursor while a canvas with pausesGame shows.
        static void freeCursorForMenus(FrameContext& ctx);

        /// Find where the pointer is in @p viewport, and whether the UI may react to it.
        void readPointer(FrameContext& ctx, const HostChrome::ViewportRect& viewport);

        /**
         * @brief Apply the pointer to the last frame's layout: hover, press and click the buttons, and scroll.
         *
         * Only the topmost element under the pointer reacts.
         *
         * @param ctx     Gives the scene, the input and the event bus.
         * @param covered Whether a cover hides the world. Then nothing can be pressed or scrolled.
         */
        void resolveInteraction(FrameContext& ctx, bool covered);

        /// The index in m_blockers of the topmost element under the pointer among those from @p from up to @p to, or @p to.
        size_t topmostBlocker(size_t from, size_t to) const;

        /// Scroll the scroll view under the pointer by @p wheel notches: the innermost one on the topmost blocker, or else the nearest one that contains it.
        void scrollUnderPointer(Scene& scene, size_t topmost, float wheel) const;

        /**
         * @brief Lay out every canvas that shows, the faint ones first and then in the order of sortOrder, and write it into m_drawData.
         *
         * @param ctx      Gives the scene and the assets.
         * @param viewport The game's screen, in screen pixels.
         */
        void layOutCanvases(FrameContext& ctx, const UIRect& viewport);

        /**
         * @brief Lay out the elements below @p canvas by loops and not a recursion, so any depth fits.
         *
         * @param ctx    Gives the scene and the assets.
         * @param canvas Its children are laid out in @p screen.
         * @param screen The viewport, with the canvas's scale.
         */
        void layOutCanvas(FrameContext& ctx, EntityId canvas, const UIPlace& screen);

        /// List the shown elements below @p canvas in m_laid, in the order of drawing: each before its children.
        void listElements(FrameContext& ctx, EntityId canvas, const UIPlace& screen);

        /**
         * @brief Add @p entity to m_laid, once its settings and its parts show what they stand for in this frame.
         *
         * @param ctx    Gives the scene and the player's settings.
         * @param entity Is not added without a shown UIElement.
         * @param parent Its parent's place in m_laid.
         * @return Whether it was added.
         */
        bool listElement(FrameContext& ctx, EntityId entity, size_t parent);

        /// Work out the size of each listed element, and of its slot in its parent.
        void sizeElements(const FrameContext& ctx);

        /// Measure what is in each listed element that fits its content on @p axis (LaidElement::inner).
        void measureInner(const FrameContext& ctx, int axis);

        /// Place a listed element, write what it draws, and record where the pointer can reach it.
        void openElement(FrameContext& ctx, LaidElement& laid);

        /// Measure an element's scroll by its children, once they are all drawn, and hand its parent the far corner of everything drawn.
        void closeElement(const LaidElement& laid);

        /**
         * @brief Draw the UIImage of @p entity in @p place.
         *
         * @return Whether it has one.
         */
        bool drawImage(const Scene& scene, EntityId entity, const UIPlace& place);

        /**
         * @brief Draw the UIButton of @p entity in @p place, and record it for the pointer.
         *
         * @return Whether it has one.
         */
        bool drawButton(const Scene& scene, EntityId entity, const UIPlace& place);

        /// Forget what the last layout recorded for the pointer.
        void clearHits();

        /**
         * @brief Tell InputMap where the UI blocks the pointer, and where the key button that waits for a press stands.
         *
         * @p cover is the whole screen while a cover hides the world, and empty otherwise.
         */
        void publishBlockers(FrameContext& ctx, const UIRect& cover);

    private:
        UIDrawData       m_drawData;  ///< What ctx.ui points to.
        UIDrawWriter     m_writer;
        FrameRateReadout m_frameRate;
        StatsWindow      m_stats;  ///< Counts every frame, shown or not, so the reads are whole once they show.

        std::vector<CanvasRef>   m_canvases;       ///< The canvases that are drawn, in order.
        std::vector<Blocker>     m_blockers;       ///< Of the last layout.
        std::vector<ButtonHit>   m_buttons;        ///< Of the last layout.
        std::vector<ScrollView>  m_scrollViews;    ///< Of the last layout. An inner one comes after the one around it.
        std::vector<glm::vec4>   m_blockingAreas;  ///< The visible rects that block the pointer, in window pixels.
        std::vector<LaidElement> m_laid;           ///< The canvas that is being laid out and its shown elements, in the order of drawing.

        size_t    m_faintBlockers = 0;     ///< How many of m_blockers are on faint canvases: the first ones.
        glm::vec2 m_viewportOrigin{0.0f};  ///< In framebuffer pixels.
        float     m_pointerScale  = 1.0f;  ///< How many framebuffer pixels one window pixel is.

        EntityId  m_pressedButton{};        ///< Where the current press began.
        glm::vec2 m_pointer{0.0f};          ///< In pixels from the viewport's corner.
        bool      m_cursorFree    = false;  ///< Whether the cursor points at a place on the screen, and does not turn the view.
        bool      m_pointerIsOurs = false;  ///< Whether the UI may react to the pointer.
};

/**
 * @brief Stop the game's time, offline and while the host plays, as long as a canvas with pausesGame shows.
 *
 * Call it before Clock::beginFrame, so a world opened behind such a menu runs no tick.
 *
 * @param ctx Gives the scene, the clock and the network session.
 */
void pauseForMenus(FrameContext& ctx);

} // namespace Vkm::Engine
