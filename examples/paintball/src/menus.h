#pragma once

#include <string_view>

#include "system/script/behavior_api.h"

namespace Paintball {

namespace Engine = Vkm::Engine;

/**
 * @brief The main menu over the yard with the player's best, the pause menu with the run or the round so far, settings, and the screen that says why a game was lost or refused.
 *
 * One screen shows at a time. Play is the HUD and the pause menu, which the Menu action shows and hides. Settings open over the menu they came from, and go back to it on BACK or Menu (openMenu, UICanvas::backAction). Every screen but the HUD pauses the yard offline and frees the cursor (UICanvas::pausesGame), and settings need no code (UITab, UISetting, UIKeyBinding) but the crosshair, which the Hud keeps. Online the yard is the server's, and the main menu hides itself. Every button clicks, and the main menu plays its music.
 */
class Menus : public Engine::Behavior<Menus> {
    public:
        void onStart() override;
        void onUpdate(float dt) override;
        void onRealtimeUpdate(float dt) override;

    public:
        Engine::AssetRef<Engine::AudioClipAsset> click;

    private:
        void open(std::string_view screen);
        void practise();
        void showPause();
        /// The pause menu's card: the practice run offline, the round online.
        void showStatus();

        bool m_practising = false;  ///< Whether a practice run went on at the last frame.
};

} // namespace Paintball

VKM_BEHAVIOR(::Paintball::Menus)
    VKM_F(click, "Played as any button is clicked")
VKM_REFLECT_END()
