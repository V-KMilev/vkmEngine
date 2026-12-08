#pragma once

#include <cstdint>

namespace Vkm::Engine {

/**
 * @brief Where a world asked of SceneChange is on its way in, as a person is told it: ArrivalStages in fewer steps.
 *
 * Data, so every host says it in its own way.
 */
struct Arrival {
    enum class Stage : uint8_t {
        Expected,  ///< Asked for: its file is read, then its world built over frames.
        Programs,  ///< In place: the renderer's startup programs compile.
        Assets,    ///< In place: its assets decode, are made or go up to the GPU.
        Lighting,  ///< In place: the renderer draws it whole behind the cover and bakes its first light.
        Ready,     ///< Waits on nothing: no world is on its way in.
    };

    Stage    stage    = Stage::Ready;
    float    progress = 1.0f;  ///< 0..1, never back while one world arrives.
    uint32_t done     = 0;     ///< Done of this stage.
    uint32_t total    = 0;     ///< Seen of this stage so far; 0 where it counts nothing. Neither goes back within the stage.
    float    share    = 0.0f;  ///< 0..1: how far through this stage it is, never back. Each part of the stage counts alike, however many units it has, so it is not done over total.

    /// Whether a world is on its way in: asked for, or in place and not ready.
    bool waiting() const { return stage != Stage::Ready; }
};

} // namespace Vkm::Engine
