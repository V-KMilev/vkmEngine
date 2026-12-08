#pragma once

#include <cstdint>
#include <optional>

#include "vkm_opengl/buffer/timer_ring.h"

#include "core/frame_work.h"

namespace Vkm::Engine {

/**
 * @brief FrameWork's GpuTimer over vkmOpenGL's TimerRing, one for each lane.
 *
 * Make it after the context is loaded.
 */
class GLGpuTimer final : public GpuTimer {
    public:
        static constexpr uint32_t SPANS_PER_FRAME = static_cast<uint32_t>(FrameWork::JOBS * FrameWork::METERS);  ///< FrameWork times each meter of each job once a frame.

    public:
        GLGpuTimer();
        ~GLGpuTimer() override;

        GLGpuTimer(const GLGpuTimer& other) = delete;
        GLGpuTimer& operator=(const GLGpuTimer& other) = delete;

        GLGpuTimer(GLGpuTimer && other) = delete;
        GLGpuTimer& operator=(GLGpuTimer && other) = delete;

    public:
        uint32_t slots() const override { return m_ring.slots(); }
        uint64_t start() override;
        void stop() override;
        std::optional<Timed> read() override;

    private:
        Vkm::OpenGL::TimerRing m_ring{SPANS_PER_FRAME};
};

} // namespace Vkm::Engine
