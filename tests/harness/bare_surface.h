#pragma once

// A window that nothing draws into, such as one on GLFW's null platform.

#include <string>

#include "vkm_platform/glfw_api.h"
#include "vkm_platform/window/window_surface.h"

namespace Vkm::Test {

/// Asks for no graphics API and presents nothing.
class BareSurface : public Platform::WindowSurface {
    public:
        BareSurface() = default;
        ~BareSurface() override = default;

        BareSurface(const BareSurface& other) = delete;
        BareSurface& operator=(const BareSurface& other) = delete;

        BareSurface(BareSurface && other) = delete;
        BareSurface& operator=(BareSurface && other) = delete;

    public:
        std::string hint() const override {
            glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
            return "no graphics API";
        }
        void attach(GLFWwindow*) override {}
        void present(GLFWwindow*) override {}
        void setVSync(GLFWwindow*, bool) override {}
};

} // namespace Vkm::Test
