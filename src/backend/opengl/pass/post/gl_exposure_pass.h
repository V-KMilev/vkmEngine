#pragma once

#include <array>
#include <cstdint>

#include "vkm_opengl/buffer/readback_buffer.h"
#include "vkm_opengl/buffer/buffer.h"
#include "vkm_opengl/buffer/stream_ring.h"
#include "vkm_opengl/shader/compute_shader.h"

#include "pass/gl_pass.h"
#include "system/render/exposure.h"

namespace Vkm::Engine {

class GLTarget;
struct RenderSettings;

/**
 * @brief Auto-exposure's measurement (RenderSettings::autoExposure), after the scene is lit and before the bloom; Exposure::Adaptation does the adapting.
 */
class GLExposurePass : public GLPass {
    public:
        GLExposurePass();
        ~GLExposurePass() override;

        GLExposurePass(const GLExposurePass& other) = delete;
        GLExposurePass& operator=(const GLExposurePass& other) = delete;

        GLExposurePass(GLExposurePass && other) = delete;
        GLExposurePass& operator=(GLExposurePass && other) = delete;

    public:
        /**
         * @brief The stops this frame is exposed by (Exposure::Adaptation::update), from the newest histogram read back.
         *
         * @param settings The frame's.
         * @param seconds  Wall-clock time since the last frame.
         * @return The stops, RenderSettings::exposure included.
         */
        float stops(const RenderSettings& settings, float seconds);

        /// Measure the lit scene (GLFrameContext::scene) of a frame the eye saw.
        void execute(GLFrameContext& ctx) override;

        /// Take the next read whole, as for a replaced world (Exposure::Adaptation::forget).
        void forget();

    private:
        /**
         * @brief Count @p scene's color into the histogram and start reading it back, unless every readback buffer is still busy or MEASURE_RATE has been reached.
         *
         * @param scene   The HDR scene, before bloom and the tonemap.
         * @param width   Its width in pixels.
         * @param height  Its height in pixels.
         * @param seconds Wall-clock time since the last frame.
         */
        void measure(const GLTarget& scene, uint32_t width, uint32_t height, float seconds);

    private:
        static constexpr uint32_t READBACKS = Vkm::OpenGL::StreamRing::FRAMES_IN_FLIGHT;  ///< One for each frame the GPU may be behind. When all are on their way, a measure is skipped.

        static constexpr float MEASURE_RATE = 60.0f;  ///< The most measures a second.

        /// Drop every copy in flight, so none is read after a pause in measuring.
        void dropPending();

    private:
        Vkm::OpenGL::ComputeShader m_histogram;
        Vkm::OpenGL::Buffer        m_bins;  ///< The frame's histogram, the dispatch's target.

        std::array<Vkm::OpenGL::ReadbackBuffer, READBACKS> m_readbacks;
        uint32_t                                           m_next = 0;     ///< The next to fill: the oldest in flight while all are.
        float                                              m_owed = 1.0f;  ///< Measurements owed since the last, at MEASURE_RATE a second; one is due at a whole.

        Exposure::Adaptation m_adaptation;
};

} // namespace Vkm::Engine
