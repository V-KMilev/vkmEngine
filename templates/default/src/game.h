#pragma once

#include "system/script/behavior_api.h"

namespace Game {

// Your types stay in Game, because adding to Vkm::Engine can collide with a later engine type. A header reaches the engine through this alias and never says `using namespace`.
namespace Engine = Vkm::Engine;

/**
 * @brief Spins whatever entity it is attached to, and turns back when something hits it.
 *
 * The editor and scene files see the fields that the VKM_BEHAVIOR block below lists.
 */
class Spinner : public Engine::Behavior<Spinner> {
    public:
        void onStart() override;
        void onFixedUpdate(float dt) override;
        void onCollisionEnter(const Engine::Collision& hit) override;

    public:
        float     degreesPerSecond = 90.0f;
        glm::vec3 spinAxis         = {0.0f, 1.0f, 0.0f};
};

} // namespace Game

// At global scope, with the type named in full.
VKM_BEHAVIOR(::Game::Spinner)
    VKM_F(degreesPerSecond, -720.0f, 720.0f, "How fast it turns; negative turns the other way")
    VKM_F(spinAxis, "What it turns about")
VKM_REFLECT_END()
