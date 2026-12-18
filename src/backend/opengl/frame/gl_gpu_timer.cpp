#include "frame/gl_gpu_timer.h"

#include <chrono>

namespace Vkm::Engine {

GLGpuTimer::GLGpuTimer()  = default;
GLGpuTimer::~GLGpuTimer() = default;

uint64_t GLGpuTimer::start() {
    return m_ring.start();
}

void GLGpuTimer::stop() {
    m_ring.stop();
}

std::optional<GpuTimer::Timed> GLGpuTimer::read() {
    const std::optional<Vkm::OpenGL::TimerRing::Timed> timed = m_ring.read();
    if (!timed) return std::nullopt;
    const std::chrono::nanoseconds took(timed->nanoseconds);
    return Timed{timed->span, std::chrono::duration<double>(took).count()};
}

} // namespace Vkm::Engine
