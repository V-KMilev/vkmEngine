#pragma once

#include "system/script/behavior_api.h"

namespace Paintball {

namespace Engine = Vkm::Engine;

/**
 * @brief A player on foot, first person: runs and jumps as its command says, faces where its player looks, and picks a paint.
 *
 * It moves only where this end simulates it, and only its own player's end gives it the camera and the keys.
 */
class Runner : public Engine::Behavior<Runner> {
    public:
        void onStart() override;
        void onUpdate(float dt) override;
        void onFixedUpdate(float dt) override;

    public:
        float runSpeed = 5.5f;

    private:
        void takeView();

        bool m_viewTaken = false;  ///< Whether this end's camera is this player's eye yet.
};

} // namespace Paintball

VKM_BEHAVIOR(::Paintball::Runner)
    VKM_F(runSpeed, 0.0f, 20.0f, "How fast it runs, m/s")
VKM_REFLECT_END()
