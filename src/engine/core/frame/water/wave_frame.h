#pragma once

#include <glm/glm.hpp>

#include "core/frame/water/ripples.h"
#include "core/frame/water/wave_surface.h"

namespace Vkm::Engine {

/// The scene's waves at the moment being computed (WaterSystem): what moves each water by its share, and what the renderer draws.
struct WaveFrame {
    WaveSurface surface;
    Ripples     ripples;                        ///< Each water shows them by its share (Water::ripples).
    glm::vec2   detailDrift = glm::vec2(0.0f);  ///< How far water's maps have drifted with the wind, in repeats, wrapped to [0, 1).
};

} // namespace Vkm::Engine
