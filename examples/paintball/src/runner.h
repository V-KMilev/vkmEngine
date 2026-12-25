#pragma once

#include "base/math/damp.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/rigidbody.h"
#include "system/script/behavior_api.h"

namespace Paintball {

namespace Engine = Vkm::Engine;

/**
 * @brief When a player's moves allow what comes next, in world seconds.
 *
 * Predicted, as the moves are.
 */
struct Moves {
    double slideReady = 0.0;
    double steadyAt   = 0.0;
    bool   prone      = false;
    float  eye        = 0.0f;
    float  eyeSpeed   = 0.0f;
};

/**
 * @brief A player on foot, first person: walks, runs, slides, crouches, lies prone and crawls, and jumps as its command says, faces where its player looks, and picks a paint.
 *
 * It moves only where this end simulates it, and only its own player's end gives it the camera, the marker in view and the keys. Every end poses its body by its speed and stance, holds the marker in its arms, and hears its slides.
 */
class Runner : public Engine::Behavior<Runner> {
    public:
        void onStart() override;
        void onUpdate(float dt) override;
        void onFixedUpdate(float dt) override;

        /// Where the eye is at this tick, which shots leave from: its part at the height the ticks eased it to.
        glm::vec3 eyeAtTick();

    public:
        float                                        runSpeed    = 5.5f;
        float                                        walkSpeed   = 2.2f;
        float                                        crouchSpeed = 1.5f;
        float                                        crawlSpeed  = 0.6f;
        float                                        crouchedEye = 0.95f;
        float                                        slideEye    = 0.7f;
        float                                        proneEye    = 0.48f;
        float                                        proneTime   = 0.6f;
        float                                        slideRest   = 1.0f;
        Engine::AssetRef<Engine::AudioClipAsset>     skid;
        Engine::AssetRef<Engine::AudioClipAsset>     click;
        Engine::AssetRef<Engine::AnimationClipAsset> slide;
        Engine::AssetRef<Engine::AnimationClipAsset> fall;
        Engine::AssetRef<Engine::AnimationClipAsset> putOut;
        Engine::AssetRef<Engine::AnimationClipAsset> handUp;
        Engine::AssetRef<Engine::AnimationClipAsset> hold;
        Engine::PrefabRef                            view;

    private:
        void pose(const Engine::CharacterController& walk, float fade);
        void takeView();

        /// The height that the stance or a slide puts the eye at.
        float eyeHeight(const Engine::CharacterController& walk) const;

        /// How far the eye still is from that height, and how fast it nears it, @p seconds after the last tick.
        Engine::Math::Settling<float> eyeAfter(const Engine::CharacterController& walk, const Moves& moves, float seconds) const;

        Engine::EntityId m_eye;
        float            m_standingEye = 0.0f;   ///< The eye's height in the prefab.
        bool             m_viewTaken   = false;  ///< Whether this end's camera is this player's eye yet.
        bool             m_sliding     = false;  ///< Whether the body slid at the last frame.
};

} // namespace Paintball

VKM_REFLECT_BEGIN(::Paintball::Moves)
    VKM_F(slideReady, "When a slide may start again, in world seconds")
    VKM_F(steadyAt, "When the body has got down or up and holds the marker still again, in world seconds")
    VKM_F(prone, "Whether the body lay prone at the last tick, to see it get down or up")
    VKM_F(eye, "The eye's height as the last tick eased it: a frame carries it on as the next tick would")
    VKM_F(eyeSpeed, "How fast the eye rose at the last tick, m/s")
VKM_REFLECT_END()

VKM_BEHAVIOR(::Paintball::Runner)
    VKM_F(runSpeed, 0.0f, 20.0f, "How fast it runs while Run is held, m/s")
    VKM_F(walkSpeed, 0.0f, 20.0f, "How fast it walks, m/s, with no footstep")
    VKM_F(crouchSpeed, 0.0f, 20.0f, "How fast it moves crouched, m/s")
    VKM_F(crawlSpeed, 0.0f, 20.0f, "How fast it crawls prone, m/s, with no footstep")
    VKM_F(crouchedEye, 0.1f, 2.0f, "The eye's height crouched; standing, it is where the prefab puts it")
    VKM_F(slideEye, 0.1f, 2.0f, "The eye's height in a slide")
    VKM_F(proneEye, 0.1f, 2.0f, "The eye's height prone")
    VKM_F(proneTime, 0.05f, 5.0f, "Seconds it takes to get down or up, in which the marker does not fire")
    VKM_F(slideRest, 0.0f, 10.0f, "Seconds after a slide before the next")
    VKM_F(skid, "Played as a slide starts")
    VKM_F(click, "Played when its player picks a paint")
    VKM_F(slide, "Played in a slide, from Crouch pressed at a run, held on its last frame")
    VKM_F(fall, "Played in the air")
    VKM_F(putOut, "Played once as the last hit puts it out")
    VKM_F(handUp, "Played from the end of that clip until it is back in")
    VKM_F(hold, "The arms holding the marker, in its first frame: they replace the arms of every clip but the prone ones and those while it is out, which hold it their own way")
    VKM_F(view, "The marker in view, built under the camera at its player's own end")
VKM_REFLECT_END()
