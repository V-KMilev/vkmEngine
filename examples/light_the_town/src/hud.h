#pragma once

#include <string_view>

#include "system/script/behavior_api.h"

namespace Town {

namespace Engine = Vkm::Engine;

/**
 * @brief The HUD: the lamps lit, the run's time, the prompt while a lamp is in reach, and the banner when the last lamp is lit.
 */
class Hud : public Engine::Behavior<Hud> {
    public:
        void onStart() override;
        void onUpdate(float dt) override;

    public:
        float bannerSeconds = 4.0f;

    private:
        Engine::UIText* line(std::string_view part);
        void            show(std::string_view part, bool shown);
};

} // namespace Town

VKM_BEHAVIOR(::Town::Hud)
    VKM_F(bannerSeconds, 0.0f, 30.0f, "How long the banner shows")
VKM_REFLECT_END()
