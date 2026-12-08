#pragma once

#include "system/script/behavior_api.h"

#include "paint.h"

namespace Paintball {

namespace Engine = Vkm::Engine;

/**
 * @brief A player's paint marker: the server judges each shot where its player saw the others (NetSession::Rewind), and every end shows it.
 *
 * The shot is counted in the player's Score, and every end shows the new ones as that count rises. Paint on a player rides with them.
 */
class Marker : public Engine::Behavior<Marker> {
    public:
        void onFixedUpdate(float dt) override;
        void onUpdate(float dt) override;

        /// What @p color looks like, opaque.
        glm::vec4 colorOf(PaintColor color) const;

    public:
        glm::vec3                                redColor    = {0.8f, 0.05f, 0.04f};
        glm::vec3                                blueColor   = {0.04f, 0.2f, 0.85f};
        glm::vec3                                greenColor  = {0.1f, 0.62f, 0.07f};
        glm::vec3                                yellowColor = {0.95f, 0.68f, 0.03f};
        Engine::PrefabRef                        splat;
        Engine::AssetRef<Engine::AudioClipAsset> shot;
        Engine::AssetRef<Engine::AudioClipAsset> hit;
        float                                    range       = 80.0f;

    private:
        void fire();
        void showShot(const Shot& fired, uint32_t number, PaintColor color);

        Engine::CountWatch m_shots;
};

} // namespace Paintball

VKM_BEHAVIOR(::Paintball::Marker)
    VKM_F(redColor, "The red paint")
    VKM_F(blueColor, "The blue paint")
    VKM_F(greenColor, "The green paint")
    VKM_F(yellowColor, "The yellow paint")
    VKM_F(splat, "Where a shot lands: the paint, white for the shooter's color to tint, a burst and a sound")
    VKM_F(shot, "The marker firing")
    VKM_F(hit, "A player struck")
    VKM_F(range, 1.0f, 500.0f, "How far a shot carries, meters")
VKM_REFLECT_END()
