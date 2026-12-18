#pragma once

#include <string_view>

#include "system/script/behavior_api.h"

namespace Paintball {

namespace Engine = Vkm::Engine;

/**
 * @brief This end's player's HUD: the crosshair, the own score, the leader, the goal and the winner, and the pause menu's two buttons.
 *
 * It is read off the replicated scores every frame. A server, which seats no player here, shows nothing.
 */
class Hud : public Engine::Behavior<Hud> {
    public:
        void onStart() override;
        void onUpdate(float dt) override;

    private:
        Engine::UIText* line(std::string_view part);
};

} // namespace Paintball

VKM_BEHAVIOR(::Paintball::Hud)
VKM_REFLECT_END()
