#pragma once

#include "ecs/component/animation/animator.h"
#include "ecs/component/scene/transform.h"
#include "system/script/behavior_api.h"

namespace Town {

namespace Engine = Vkm::Engine;

class Lamp;

/**
 * @brief The lamplighter: jogs where the view looks, sprints, jumps, lifts the pole to the lamp in reach, and is put back where it started when it wades too deep into the sea.
 *
 * It writes the controller's intent, and CharacterControllerSystem moves it. The arm that holds the pole is held still over the run clips, and lifts it to light. The Flame beside it must burn for a lamp to be lit.
 */
class Walker : public Engine::Behavior<Walker> {
    public:
        void onStart() override;
        void onFixedUpdate(float dt) override;

        /// The nearest unlit lamp in reach while on the ground, or null: a raised lamp is lit from its landing, never from a jump.
        Lamp* lampInReach();

        /// Whether @p lamp stands within `reach` of the feet.
        bool inReach(Engine::EntityId lamp) const;

        /// Whether it runs at a sprint.
        bool sprinting() const { return m_sprinting; }

    public:
        float                                        jogSpeed      = 4.0f;
        float                                        sprintSpeed   = 6.5f;
        float                                        turnSpeed     = 12.0f;
        float                                        reach         = 2.2f;
        float                                        liftTime      = 0.5f;
        glm::vec3                                    carryUpperArm = glm::vec3(0.0f, -1.0f, 0.0f);
        glm::vec3                                    carryForearm  = glm::vec3(0.0f, 0.0f, 1.0f);
        glm::vec3                                    liftedArm     = glm::vec3(0.0f, 1.0f, 0.0f);
        Engine::AssetRef<Engine::AnimationClipAsset> jumpClip;
        Engine::AssetRef<Engine::AnimationClipAsset> reachClip;

    private:
        /// Holds the arm between carrying, at 0, and lifting the pole, at 1.
        void liftArm(float lifted);

        Engine::EntityId  m_rig;
        Engine::EntityId  m_lamp;               ///< The lamp being lit
        float             m_lifting   = 0.0f;   ///< Seconds of the lift left
        bool              m_sprinting = false;
        Engine::Transform m_start;              ///< Where a player who wades too deep is put back
};

} // namespace Town

VKM_BEHAVIOR(::Town::Walker)
    VKM_F(jogSpeed, 0.0f, 20.0f, "Speed with Run not held, m/s")
    VKM_F(sprintSpeed, 0.0f, 20.0f, "Speed with Run held, m/s")
    VKM_F(turnSpeed, 0.0f, 50.0f, "How fast it turns toward travel, per second")
    VKM_F(reach, 0.0f, 10.0f, "How far from the feet a lamp can be lit, meters")
    VKM_F(liftTime, 0.1f, 5.0f, "Seconds it stands to lift the pole to a lamp and lower it")
    VKM_F(carryUpperArm, -1.0f, 1.0f, "Where the upper arm that carries the pole points, in the rig's axes")
    VKM_F(carryForearm, -1.0f, 1.0f, "Where its forearm points")
    VKM_F(liftedArm, -1.0f, 1.0f, "Where the whole arm points as it lifts the pole")
    VKM_F(jumpClip, "Played in the air, jumping or falling")
    VKM_F(reachClip, "Played as it lifts the pole to a lamp")
VKM_REFLECT_END()
