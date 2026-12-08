#pragma once

#include <string>

#include "vkm_platform/window/window_surface.h"

namespace Vkm::Engine {

/**
 * @brief The window as GLBackend draws into it: a core context of the version vkmOpenGL needs (Vkm::OpenGL::OPENGL_MAJOR, OPENGL_MINOR).
 *
 * Attaching makes the context current, loads OpenGL and turns GL's debug output on. Presenting swaps the buffers.
 */
class GLWindowSurface : public Platform::WindowSurface {
    public:
        GLWindowSurface()           = default;
        ~GLWindowSurface() override = default;

        GLWindowSurface(const GLWindowSurface& other) = delete;
        GLWindowSurface& operator=(const GLWindowSurface& other) = delete;

        GLWindowSurface(GLWindowSurface && other) = delete;
        GLWindowSurface& operator=(GLWindowSurface && other) = delete;

    public:
        std::string hint() const override;
        void        attach(GLFWwindow* window) override;
        void        present(GLFWwindow* window) override;
        void        setVSync(GLFWwindow* window, bool enabled) override;
};

} // namespace Vkm::Engine
