#pragma once

#include <cstdint>

namespace Vkm::Engine {

/**
 * @brief The render limits a game may count on, whatever the backend.
 *
 * The backend writes them into every shader's prelude; never declare one in a shader. See docs/render/lighting-inside.md, "Limits and the shader prelude".
 */
namespace Config {

constexpr uint32_t MAX_LIGHTS = 256;  ///< The most lights of a frame: past it the nearest are kept, and the log says so once.

} // namespace Config

} // namespace Vkm::Engine
