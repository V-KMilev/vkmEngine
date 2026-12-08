#pragma once

#include "system/script/behavior_api.h"

namespace Town {

namespace Engine = Vkm::Engine;

class Lamp;

/**
 * @brief The lamplighter: walks where the view looks, runs, jumps, lights the lamp in reach, and is put back where it started when it wades too deep into the sea.
 *
 * It writes the controller's intent, and CharacterControllerSystem moves it. The camera that follows it is the scene's FollowCamera.
 */
class Walker : public Engine::Behavior<Walker> {
    public:
        void onStart() override;
        void onFixedUpdate(float dt) override;

        /// The nearest unlit lamp within reach, across the ground, or null.
        Lamp* lampInReach();

    public:
        float                                        walkSpeed = 2.0f;
        float                                        runSpeed  = 5.5f;
        float                                        turnSpeed = 12.0f;
        float                                        reach     = 2.2f;
        Engine::AssetRef<Engine::AnimationClipAsset> jumpClip;
        Engine::AssetRef<Engine::AudioClipAsset>     footstep;

    private:
        glm::vec3 m_startPosition = glm::vec3(0.0f);                    ///< Where a player who wades too deep is put back
        glm::quat m_startRotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);  ///< And the way it faced there
};

} // namespace Town

VKM_BEHAVIOR(::Town::Walker)
    VKM_F(walkSpeed, 0.0f, 20.0f, "Speed with Run not held, m/s")
    VKM_F(runSpeed, 0.0f, 20.0f, "Speed with Run held, m/s")
    VKM_F(turnSpeed, 0.0f, 50.0f, "How fast it turns toward travel, per second")
    VKM_F(reach, 0.0f, 10.0f, "How far across the ground a lamp can be lit from, meters")
    VKM_F(jumpClip, "Played while thrown off the ground")
    VKM_F(footstep, "Played at each footstep marker of the walk and run clips")
VKM_REFLECT_END()
