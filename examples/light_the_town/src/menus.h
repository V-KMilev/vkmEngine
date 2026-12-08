#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "system/script/behavior_api.h"

namespace Town {

namespace Engine = Vkm::Engine;

class Round;
struct Result;

/// One of the town's levels, as the menus list it.
struct Level {
    std::string title;
    std::string scene;
};

/**
 * @brief The menus, one at a time: the main menu over the level with the player's bests, its levels and settings, the pause menu with the level so far, and the end screen with the run's time and each level's, seen through the level's EndView.
 *
 * Each menu is a canvas that pauses the game while it shows (UICanvas::pausesGame), which frees the cursor. The engine answers the Menu action: the pause menu's toggleAction opens it over the game and closes it, and a menu opened over another goes back to it on its backAction, as its Back button does. Every button clicks, and the main menu and the end screen play their music.
 */
class Menus : public Engine::Behavior<Menus> {
    public:
        void onStart() override;
        void onRealtimeUpdate(float dt) override;

    public:
        Engine::AssetRef<Engine::AudioClipAsset> click;
        float                                    endAfter = 4.0f;
        glm::vec4                                gold     = glm::vec4(1.0f);
        glm::vec4                                silver   = glm::vec4(1.0f);
        glm::vec4                                bronze   = glm::vec4(1.0f);
        std::vector<Level>                       levels;

    private:
        /// Show the menu named @p menu in place of the one on top, which closing it shows again.
        void openOver(std::string_view menu);

        /// Write what the menu named @p menu shows.
        void fill(std::string_view menu);

        /// Play the town's level @p at alone, or the town from it: from where it stands when the menu is over it, else from its scene.
        void play(size_t at, bool alone);

        /// A row of the bests, LEVELS or the end screen: its time, medal and lanterns.
        void showResult(Engine::EntityId row, const Result& result);

        /// The level's times for each medal, on one line.
        static std::string medalTimes(const Round& round);

        bool shown(std::string_view menu);
};

/// The camera the end screen looks through, a view of the level lit, off until the run ends.
class EndView : public Engine::Behavior<EndView> {
    public:
        /// Draw the frame through this camera in place of the one in use.
        void show();
};

} // namespace Town

VKM_REFLECT_BEGIN(::Town::Level)
    VKM_F(title, "Its round's title, which its bests are kept under")
    VKM_F(scene, "Its scene, relative to the project")
VKM_REFLECT_END()

VKM_BEHAVIOR(::Town::Menus)
    VKM_F(click, "Played as any button is clicked")
    VKM_F(endAfter, 0.0f, 30.0f, "Seconds the last level shows lit before the end screen")
    VKM_F(gold, "The color of a gold medal's word")
    VKM_F(silver, "The color of a silver medal's word")
    VKM_F(bronze, "The color of a bronze medal's word")
    VKM_F(levels, "The town's levels in the order a run plays them")
VKM_REFLECT_END()

VKM_BEHAVIOR(::Town::EndView)
VKM_REFLECT_END()
