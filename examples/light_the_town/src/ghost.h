#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <vector>

#include "system/script/behavior_api.h"

namespace Town {

namespace Engine = Vkm::Engine;

/**
 * @brief The player's ghost file: the poses of each level's best run, by its title.
 *
 * Its time is the progress file's.
 */
struct Ghosts {
    std::map<std::string, std::vector<float>> levels;
};

/**
 * @brief The level's best run, run again: a translucent lamplighter that follows its pose and speed, kept `rate` times a second in the player's ghost file and played back by playBySpeed.
 *
 * It records the player's run as it plays the best, and keeps it when the level is lit sooner. It hides near the player, with no best yet, and when the player turns the game's Ghosts choice off (choice()).
 */
class Ghost : public Engine::Behavior<Ghost> {
    public:
        void onStart() override;
        void onUpdate(float dt) override;

    public:
        float rate  = 10.0f;
        float clear = 1.0f;

    private:
        static constexpr std::size_t POSE = 5;  ///< Numbers a pose: x, y and z, the yaw, the speed

        Engine::EntityId   m_player;
        bool               m_recording = true;  ///< Until the level is lit
        std::vector<float> m_best;              ///< The best run's poses
        std::vector<float> m_run;               ///< This run's poses
};

} // namespace Town

VKM_REFLECT_BEGIN(::Town::Ghosts)
    VKM_F(levels, "Each level's best run's poses, by its title: `rate` a second, POSE numbers each")
VKM_REFLECT_END()

VKM_BEHAVIOR(::Town::Ghost)
    VKM_F(rate, 1.0f, 60.0f, "Poses kept a second")
    VKM_F(clear, 0.0f, 10.0f, "Nearer the player than this, in meters, it hides")
VKM_REFLECT_END()
