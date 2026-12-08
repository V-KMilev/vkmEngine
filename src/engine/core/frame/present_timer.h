#pragma once

#include <chrono>

namespace Vkm::Engine {

/**
 * @brief Times each frame as the Engine tells how far it is: what the GPU takes for it, and how long after its input its picture is shown.
 *
 * RenderBackend is one, and answers the times. The interface is declared here, below the systems, so the Engine tells it without seeing the renderer (docs/core/architecture.md, "The layer order").
 */
class PresentTimer {
    public:
        PresentTimer() = default;
        virtual ~PresentTimer() = default;

        PresentTimer(const PresentTimer& other) = delete;
        PresentTimer& operator=(const PresentTimer& other) = delete;

        PresentTimer(PresentTimer && other) = delete;
        PresentTimer& operator=(PresentTimer && other) = delete;

    public:
        /// The frame is drawn: all that the GPU gets for it is issued, but for its present.
        virtual void drawn() = 0;

        /**
         * @brief The frame was presented just now.
         *
         * @param began   When it began, as its input was read.
         * @param vsync   Whether the present waits for the display's refresh.
         * @param refresh The display's refresh interval, in seconds; 0 where it names none.
         */
        virtual void presented(std::chrono::steady_clock::time_point began, bool vsync, double refresh) = 0;
};

} // namespace Vkm::Engine
