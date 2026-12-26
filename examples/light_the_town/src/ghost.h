#pragma once

#include <filesystem>
#include <vector>

#include "system/script/behavior_api.h"

namespace Town {

namespace Engine = Vkm::Engine;

/// Where the player stood at one moment of a run, which way they faced and how fast they went.
struct Pose {
    glm::vec3 at    = glm::vec3(0.0f);
    float     yaw   = 0.0f;
    float     speed = 0.0f;
};

/// A run's poses, and how many of them a second holds: a level's ghost file.
struct GhostRun {
    float             rate = 0.0f;
    std::vector<Pose> poses;
};

/**
 * @brief The level's best run, run again: a translucent lamplighter that follows its poses, kept `rate` times a second in a file of the player's for each level and played back by playBySpeed.
 *
 * It records the player's run as it plays the best, and keeps it when the level is lit sooner, or for the first time. It hides near the player, between them and the camera, with no best yet, and when the player turns the game's Ghosts choice off (choice()).
 */
class Ghost : public Engine::Behavior<Ghost> {
    public:
        void onStart() override;
        void onUpdate(float dt) override;

    public:
        float rate  = 10.0f;
        float clear = 1.0f;

    private:
        Engine::EntityId      m_player;
        bool                  m_recording = true;  ///< Until the level is lit
        GhostRun              m_best;
        GhostRun              m_run;               ///< This run so far
        std::filesystem::path m_file;              ///< Where the best is kept, on the player's machine
};

} // namespace Town

VKM_REFLECT_BEGIN(::Town::Pose)
    VKM_F(at, "Where the player stood")
    VKM_F(yaw, "The way they faced, in radians about up")
    VKM_F(speed, "How fast they went, m/s")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Town::GhostRun)
    VKM_F(rate, "Poses a second")
    VKM_F(poses, "From the run's first moment on")
VKM_REFLECT_END()

VKM_BEHAVIOR(::Town::Ghost)
    VKM_F(rate, 1.0f, 60.0f, "Poses kept a second")
    VKM_F(clear, 0.0f, 10.0f, "Nearer the player than this, in meters, it hides")
VKM_REFLECT_END()
