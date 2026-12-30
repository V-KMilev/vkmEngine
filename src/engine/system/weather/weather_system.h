#pragma once

#include "core/system.h"

namespace Vkm::Engine {

/**
 * @brief Works out the scene's weather as Scene::state<WeatherData>: it glides to what Environment::weather asks for.
 *
 * A scene begins in the weather it asks for, and by Environment::weatherChances it asks for the next ones by itself. In a network game the server's scene asks, and a client's follows.
 *
 * While the host does not play the world, as in the editor's Edit mode, a change is there at once, and the weather moves with the host's preview of the effects (HostChrome::effectPreview).
 *
 * Each strike of lightning sends a LightningEvent, and each change a WeatherChangeEvent. See docs/weather.md.
 */
class WeatherSystem : public System {
    public:
        WeatherSystem() = default;
        ~WeatherSystem() override = default;

        WeatherSystem(const WeatherSystem& other) = delete;
        WeatherSystem& operator=(const WeatherSystem& other) = delete;

        WeatherSystem(WeatherSystem && other) = delete;
        WeatherSystem& operator=(WeatherSystem && other) = delete;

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
        /**
         * @brief Go on to the moment that the weather is worked out for.
         *
         * Once the host's preview of the effects is over, as at Play, the scene's weather begins anew.
         *
         * @return Seconds on the world's clock, and beyond it for as long as the preview has lasted (HostChrome::previewSeconds).
         */
        double advance(FrameContext& ctx);

    private:
        double m_previewed = 0.0;  ///< How long the host's preview has lasted, in seconds.
};

} // namespace Vkm::Engine
