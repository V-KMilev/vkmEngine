#pragma once

#include <cstdint>

namespace Vkm::Engine {

/**
 * @brief How much work the renderer has begun and not done, for what people see.
 *
 * A running world may keep any count but the programs above zero for ever.
 *
 * All but `making` are the backend's.
 */
struct RenderReadiness {
    uint32_t done           = 0;
    uint32_t total          = 0;      ///< Units begun, done or not: each bake's steps and the stand-ins'.
    uint32_t compiled       = 0;      ///< Startup programs compiled and checked.
    uint32_t programs       = 0;      ///< Startup programs, compiled or not; 0 once all are.
    uint32_t uploads        = 0;      ///< Assets still to go up to the GPU, and layered materials still to be filled.
    uint32_t making         = 0;      ///< Terrain chunks and plant tiles still to be made (TerrainFrame::owed).
    bool     splashPending  = false;  ///< The splash's images are still being made.
    bool     loadingPending = false;  ///< The loading screen's picture is still being read or put up.
    bool     readsWorld     = true;   ///< Whether the backend's next frame reads the world; false while one comes up, before ArrivalStages::Stage::Gathered.
    bool     rests          = false;  ///< The last frame was drawn, every startup program is ready, no sky's light is on its way, the clouds are those that the sky should show, and no bake is under way or owed, nor ground under the snow to be worked out, room for what a frame sends to be made or a texture out of use to be freed. Only the frame's work moves on then (FrameWork::rests).

    /// Whether startup programs are still owed, so no world can be drawn yet.
    bool compiling() const { return compiled < programs; }

    /// Whether every unit begun is done, and no mesh, program or upload is owed.
    bool ready() const { return done >= total && uploads == 0 && making == 0 && !compiling(); }
};

} // namespace Vkm::Engine
