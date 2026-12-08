#pragma once

#include "ecs/component/ui/ui_rect.h"
#include "ecs/component/ui/ui_text.h"

namespace Vkm::Engine {

struct FrameContext;
struct UIDrawData;
class UIDrawWriter;

/**
 * @brief Writes the frame rate and the time of a frame at the top right of the game's screen, over every canvas.
 */
class FrameRateReadout {
    public:
        static constexpr float REFRESH = 0.25f;  ///< Seconds between two readings.
        static constexpr float INSET   = 16.0f;  ///< From the corner, in reference pixels.
        static constexpr float SIZE    = 26.0f;  ///< The height of the text, in reference pixels.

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
         * @brief Take a new reading if it is time for one, and write the current one into @p out.
         *
         * @param ctx      Gives the clock and the font.
         * @param writer   Writes the text into the list.
         * @param out      The draw list of the game's screen.
         * @param viewport The game's screen, in screen pixels.
         */
        void write(const FrameContext& ctx, UIDrawWriter& writer, UIDrawData& out, const UIRect& viewport);

    private:
        UIText m_text;        ///< The text with the last reading.
        float  m_age = 0.0f;  ///< Seconds since the last reading.
};

} // namespace Vkm::Engine
