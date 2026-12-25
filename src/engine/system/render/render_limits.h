#pragma once

#include <cstdint>

namespace Vkm::Engine {

/**
 * @brief The render limits a game may count on, whatever the backend.
 *
 * The backend writes those its shaders read into every shader's prelude; never declare one in a shader. See docs/render/lighting-inside.md, "Limits and the shader prelude".
 */
namespace Config {

constexpr uint32_t MAX_LIGHTS = 256;  ///< The most lights of a frame: past it the directional and the baked ones are kept first, then the live ones nearest the eye, and the log says so once.

constexpr uint32_t MAX_DECALS = 1u << 15;  ///< The most decals a frame draws: past it the newest are drawn, and the log says so once. The largest power of two of the work groups a backend is promised along a dispatch, as the binning takes one a decal.

} // namespace Config

} // namespace Vkm::Engine
