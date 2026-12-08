#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/fence.h"
#include "vkm_opengl/buffer/gpu_clock.h"
#include "vkm_opengl/buffer/timer_ring.h"

namespace Vkm::Engine {

/**
 * @brief Times what the GPU takes for each frame, and how long after its input its picture is shown: as the GPU goes on past the frame's swap.
 *
 * With vsync on, one driver lets the GPU wait at the swap until the display takes the picture. Another hands the picture on and lets the GPU run, and then nothing here tells when it is shown. So a time with vsync counts only once the GPU was seen to wait.
 *
 * Make it after the context is loaded. Each frame calls begin(), drawn() and, once its buffers are swapped, presented().
 */
class GLFrameTimes {
    public:
        GLFrameTimes();
        ~GLFrameTimes();

        GLFrameTimes(const GLFrameTimes& other) = delete;
        GLFrameTimes& operator=(const GLFrameTimes& other) = delete;

        GLFrameTimes(GLFrameTimes && other) = delete;
        GLFrameTimes& operator=(GLFrameTimes && other) = delete;

    public:
        /**
         * @brief Start a frame, before its first command.
         *
         * @param surface The window's size in pixels. A driver may show a window of another size, such as a fullscreen one, in another way.
         */
        void begin(const glm::uvec2& surface);

        /// PresentTimer::drawn(), which does nothing where no frame was begun.
        void drawn();

        /// PresentTimer::presented(), which does nothing where no frame was drawn.
        void presented(std::chrono::steady_clock::time_point began, bool vsync, double refresh);

        /// RenderBackend::gpuSeconds().
        const std::optional<double>& gpuSeconds() const { return m_gpuSeconds; }

        /// RenderBackend::latency().
        const std::optional<double>& latency() const { return m_latency; }

    private:
        static constexpr uint32_t SPANS_PER_FRAME = 2;  ///< The frame, from begin() to drawn(), and its swap, from there to presented().

        /// The span that is open.
        enum class Open : uint8_t { None, Frame, Swap };

        /// A frame as it was presented.
        struct Presented {
            std::optional<std::chrono::steady_clock::time_point> began;  ///< None for a frame that never was.
            std::chrono::steady_clock::time_point                at;     ///< When its present returned.
            bool                                                 vsync = false;
        };

        /// Whether the GPU was seen to wait for the display, and until then what its swaps since `since` told.
        struct Watch {
            bool                                                 waits = false;
            std::optional<std::chrono::steady_clock::time_point> since;
            int                                                  swaps = 0;
            std::chrono::nanoseconds                             waited{0};
        };

    private:
        /// Read the times the GPU has answered.
        void read();

        /// Count a swap with vsync that the GPU passed at @p shownAt after it waited there for @p waited, until the swaps have told whether it waits for the display.
        void watch(std::chrono::steady_clock::time_point shownAt, std::chrono::nanoseconds waited);

    private:
        Vkm::OpenGL::TimerRing m_ring{SPANS_PER_FRAME};
        Vkm::OpenGL::GpuClock  m_clock;                  ///< Places the end of a span on the CPU's clock.
        Vkm::OpenGL::Fence     m_sent;                   ///< Placed after each swap to send it to the GPU.

        std::array<Presented, Vkm::OpenGL::TimerRing::FRAMES_HELD> m_frames;  ///< Those the ring holds, by their number.

        Open       m_open    = Open::None;
        uint64_t   m_drawn   = 0;      ///< The number of the frame begun last.
        glm::uvec2 m_surface{0u};
        bool       m_vsync   = false;  ///< The last frame's.
        double     m_refresh = 0.0;    ///< The display's then, in seconds; 0 where it names none.
        Watch      m_watch;            ///< Begun anew when the size or vsync changes.

        std::optional<double> m_gpuSeconds;
        std::optional<double> m_latency;
};

} // namespace Vkm::Engine
