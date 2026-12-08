#pragma once

#include <memory>
#include <optional>
#include <vector>

#include "core/system.h"
#include "debug/error/fault_latch.h"
#include "ecs/settings/wave_settings.h"
#include "core/frame/water/water_data.h"

namespace Vkm::Engine {

/**
 * @brief Builds the scene's water and its waves as Scene::state<WaterData>, and makes bodies float.
 *
 * See docs/water/inside.md.
 */
class WaterSystem : public System {
    public:
        static constexpr float    LEAST_CELL = 0.25f;      ///< The smallest width of a grid cell, in meters.
        static constexpr uint32_t MOST_CELLS = 512 * 512;  ///< The most cells of a body's grid, before its sides are rounded up. A larger body gets wider cells.

    public:
        WaterSystem() = default;
        ~WaterSystem() override = default;

        WaterSystem(const WaterSystem& other) = delete;
        WaterSystem& operator=(const WaterSystem& other) = delete;

        WaterSystem(WaterSystem && other) = delete;
        WaterSystem& operator=(WaterSystem && other) = delete;

    public:
        void update(FrameContext& ctx) override;
        void fixedUpdate(FrameContext& ctx) override;

        /**
         * @brief Whether a replay runs this system again.
         *
         * Always true.
         */
        bool isReplayed() const override { return true; }

    private:
        /// Make the grid of every body that changed, then the waves, and store both in the scene.
        void build(FrameContext& ctx);

        /**
         * @brief Compute the waves at worldTime.
         *
         * @p swelling says whether a body uses the swell.
         */
        void buildWaves(FrameContext& ctx, bool swelling);

        /**
         * @brief Apply the water's forces to every Buoyancy body that this end simulates.
         *
         * @return Whether any body was looked up in the water.
         */
        bool floatBodies(FrameContext& ctx, float dt);

        /// Start to compute the next tick's swell on a worker.
        void drawNextSwell(const FrameContext& ctx);

        /// The waves @p dt before this tick's: what floating bodies measure the water's turning and rising against.
        WaveSurface wavesBefore(const FrameContext& ctx, float dt) const;

    private:
        std::vector<WaterBody>             m_kept;       ///< The bodies that build() collects.
        FaultLatch                         m_dry;        ///< A body with triangles that cover no cell.
        std::shared_ptr<const Swell>       m_swell;      ///< In the shape of m_shaped.
        std::optional<WaveShape>           m_shaped;     ///< The settings that m_swell was made from.
        std::shared_ptr<const SwellMoment> m_nextSwell;  ///< Of the next tick, computed on a worker.
        std::shared_ptr<const SwellMoment> m_tickSwell;  ///< Of the last tick, which wavesBefore() takes when it is that moment.
};

} // namespace Vkm::Engine
