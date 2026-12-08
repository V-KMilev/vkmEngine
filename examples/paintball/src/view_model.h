#pragma once

#include "system/script/behavior_api.h"

namespace Paintball {

namespace Engine = Vkm::Engine;

/**
 * @brief The arms, in the player's jersey, and the marker in view, under the camera at its player's own end.
 *
 * The arms' clips stride at the player's speed, reload, and put the hands up while the player is out; on top, the marker lags each turn of the look, kicks and puffs at a shot, and comes to the middle while aiming.
 *
 * It aims the camera too: the view narrows by `aimZoom`, and the look slows alike (Camera::zoom). The arms draw at the camera's viewmodelFovY.
 */
class ViewModel : public Engine::Behavior<ViewModel> {
    public:
        void onStart() override;
        void onUpdate(float dt) override;

        /// Kick and puff, as the marker fires.
        void fired();

        /// Where a ball is shown to leave it, in the world.
        glm::vec3 muzzle() const;

    public:
        glm::vec3                                    aimedAt     = {0.0f, 0.0f, 0.0f};
        glm::quat                                    aimedTurn   = {1.0f, 0.0f, 0.0f, 0.0f};
        glm::vec3                                    loweredAt   = {0.0f, 0.0f, 0.0f};
        glm::quat                                    loweredTurn = {1.0f, 0.0f, 0.0f, 0.0f};
        float                                        aimZoom     = 0.75f;
        float                                        kickBack    = 0.02f;
        float                                        kickUp      = 1.0f;
        float                                        sway        = 0.04f;
        float                                        swayMost    = 1.5f;
        Engine::AssetRef<Engine::AnimationClipAsset> reload;
        Engine::AssetRef<Engine::AnimationClipAsset> handsUp;

    private:
        Engine::EntityId m_muzzle;
        Engine::EntityId m_puff;
        Engine::EntityId m_sleeves;
        float            m_aim       = 0.0f;                ///< From hip, 0, to aimed, 1.
        float            m_lowered   = 0.0f;                ///< From ready, 0, to lowered while the marker cannot fire (Marker::steady), 1.
        glm::vec3        m_looked    = {0.0f, 0.0f, 0.0f};  ///< The way the camera looked at the last frame, in the world.
        glm::vec2        m_sway      = {0.0f, 0.0f};        ///< How far the marker lags the look, about the camera's up and right, radians.
        float            m_sinceKick = -1.0f;               ///< Seconds since the last shot; below 0 before the first.
};

} // namespace Paintball

VKM_BEHAVIOR(::Paintball::ViewModel)
    VKM_F(aimedAt, "Where the arms move while aiming, in the camera's axes, meters")
    VKM_F(aimedTurn, "How the arms turn while aiming, so the marker points straight ahead")
    VKM_F(loweredAt, "Where the arms move while the body keeps the marker from firing, getting down or up or crawling, in the camera's axes, meters")
    VKM_F(loweredTurn, "How the arms turn then, the marker pointed down and off the crosshair")
    VKM_F(aimZoom, 0.1f, 1.0f, "The share of the field of view while aiming; the look slows alike")
    VKM_F(kickBack, 0.0f, 0.5f, "How far a shot pushes it back, meters")
    VKM_F(kickUp, 0.0f, 30.0f, "How far a shot tips it up from the hip, degrees; aimed, a shot only pushes it back")
    VKM_F(sway, 0.0f, 1.0f, "The share of each turn of the look that it lags by, and then eases back")
    VKM_F(swayMost, 0.0f, 30.0f, "The most it lags, degrees, so that it never comes over the crosshair")
    VKM_F(reload, "The arms' reload, paced to last the marker's reloadTime")
    VKM_F(handsUp, "The arms while their player is out")
VKM_REFLECT_END()
