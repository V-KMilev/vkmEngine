#define VKM_LOG_CATEGORY "BACKEND::GL"

#include "gl_window_surface.h"

#include <stdexcept>

#include "vkm_log/logger.h"
#include "vkm_opengl/core/debug.h"
#include "vkm_opengl/core/load.h"
#include "vkm_opengl/core/version.h"
#include "vkm_opengl/shader/shader_builds.h"

#include "vkm_platform/glfw_api.h"

namespace Vkm::Engine {

std::string GLWindowSurface::hint() const {
    glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_API);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, Vkm::OpenGL::OPENGL_MAJOR);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, Vkm::OpenGL::OPENGL_MINOR);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    // The scene's depth lies in a target of its own (GLTarget), and what draws into the window tests none.
    glfwWindowHint(GLFW_DEPTH_BITS, 0);
    glfwWindowHint(GLFW_STENCIL_BITS, 0);
#if !VKM_SHIPPING
    // Only a context made for debugging is sure to get the driver's messages.
    glfwWindowHint(GLFW_OPENGL_DEBUG_CONTEXT, GLFW_TRUE);
#endif
    return "OpenGL " + std::to_string(Vkm::OpenGL::OPENGL_MAJOR) + "."
        + std::to_string(Vkm::OpenGL::OPENGL_MINOR) + " core";
}

void GLWindowSurface::attach(GLFWwindow* window) {
    // Required before loading OpenGL and glfwSwapInterval below.
    glfwMakeContextCurrent(window);

    if (const Vkm::OpenGL::Loaded loaded = Vkm::OpenGL::load(glfwGetProcAddress); !loaded.ok) {
        LOG_ERROR("Failed to load OpenGL: %s", loaded.reason.c_str());
        throw std::runtime_error("Failed to load OpenGL: " + loaded.reason);
    }

#if !VKM_SHIPPING
    // A shipped game asks for no debug output, as the driver's checks would cost every frame.
    Vkm::OpenGL::enableGLDebugLogging();
#endif
    // The driver compiles the programs on threads of its own, so startup waits for them behind the chrome, not one at a time.
    if (!Vkm::OpenGL::compileInParallel()) LOG_INFO("This driver compiles shaders one at a time");
    glfwSwapInterval(0);
}

void GLWindowSurface::present(GLFWwindow* window) {
    glfwSwapBuffers(window);
}

void GLWindowSurface::setVSync(GLFWwindow* window, bool enabled) {
    glfwMakeContextCurrent(window);
    glfwSwapInterval(enabled ? 1 : 0);
}

} // namespace Vkm::Engine
