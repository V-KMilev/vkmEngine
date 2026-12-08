#pragma once

#include "ecs/component/ui/ui_rect.h"
#include "ecs/component/ui/ui_text.h"

namespace Vkm::Engine {

struct FrameContext;
struct UIDrawData;
class StatsWindow;
class UIDrawWriter;

/**
 * @brief Writes the frame rate and the time of a frame at the top right of the game's screen, over every canvas, as a UIStats shows them.
 */
class FrameRateReadout {
    public:
        static constexpr float INSET = 16.0f;  ///< From the corner, in reference pixels.
        static constexpr float SIZE  = 26.0f;  ///< The height of the text, in reference pixels.

    public:
        FrameRateReadout();
        ~FrameRateReadout() = default;

        FrameRateReadout(const FrameRateReadout& other) = delete;
        FrameRateReadout& operator=(const FrameRateReadout& other) = delete;

        FrameRateReadout(FrameRateReadout && other) = delete;
        FrameRateReadout& operator=(FrameRateReadout && other) = delete;

    public:
        /// Whether the readout shows: DebugCategory::FrameRate is on, and the host does not author the world.
        static bool shown(const FrameContext& ctx);

        /**
         * @brief Write the frame rate and the mean frame of the last whole second into @p out.
         *
         * @param ctx      Gives the font.
         * @param stats    What the last whole second held.
         * @param writer   Writes the text into the list.
         * @param out      The draw list of the game's screen.
         * @param viewport The game's screen, in screen pixels.
         */
        void write(
            const FrameContext& ctx,
            const StatsWindow& stats,
            UIDrawWriter& writer,
            UIDrawData& out,
            const UIRect& viewport
        );

    private:
        UIText m_text;  ///< Its look, and the text of the last write.
};

} // namespace Vkm::Engine
