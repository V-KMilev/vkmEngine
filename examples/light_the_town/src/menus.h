#pragma once

#include <string_view>

#include "system/script/behavior_api.h"

namespace Town {

namespace Engine = Vkm::Engine;

/**
 * @brief The main menu over the first level, the pause menu, and the end screen with the run's time and the best.
 *
 * Each menu is a canvas that pauses the game while it shows (UICanvas::pausesGame). The engine shows and hides the pause menu on the Menu action (UICanvas::toggleAction).
 */
class Menus : public Engine::Behavior<Menus> {
    public:
        void onStart() override;
        void onUpdate(float dt) override;

    private:
        /// The part named @p name of the canvas named @p menu.
        Engine::EntityId part(std::string_view menu, std::string_view name);

        void show(std::string_view menu, bool shown);
};

} // namespace Town

VKM_BEHAVIOR(::Town::Menus)
VKM_REFLECT_END()
