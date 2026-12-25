#pragma once

#include <cstdint>

#include <glm/glm.hpp>

namespace Vkm::Engine {

/// An object the eye sees with an Outline: what the backend draws its rim with.
struct OutlineData {
    uint32_t  object       = 0;                ///< Index into RenderObjects.
    glm::vec3 color        = glm::vec3(0.0f);  ///< Outline::color.
    float     width        = 0.0f;             ///< Outline::width, pixels of the window.
    bool      throughWalls = false;            ///< Outline::throughWalls.
};

} // namespace Vkm::Engine
