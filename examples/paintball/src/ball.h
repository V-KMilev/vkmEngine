#pragma once

#include "system/script/behavior_api.h"

#include "paint.h"

namespace Paintball {

namespace Engine = Vkm::Engine;

/// How many splats an end keeps: the newest stay, and the oldest goes as each new one is laid.
inline constexpr size_t SPLATS = 3000;

/**
 * @brief A paintball in flight at one end: it flies a Shot's arc for the Shot's flight, whooshes past this end's player, and lays its paint where it lands.
 *
 * Only this end has it. It is shown leaving the marker this end draws, and joins the true arc, which starts at the shooter's eye, within `settle` seconds. An end keeps SPLATS splats at most.
 */
class Ball : public Engine::Behavior<Ball> {
    public:
        void onUpdate(float dt) override;

        /**
         * @brief Set it flying.
         *
         * @param fired   The arc and where it lands.
         * @param shownAt Where this end shows it leave.
         * @param paint   Its color, and its splat's.
         */
        void fly(const Shot& fired, const glm::vec3& shownAt, const glm::vec4& paint);

    public:
        Engine::PrefabRef                        splat;
        Engine::AssetRef<Engine::AudioClipAsset> thwack;
        Engine::AssetRef<Engine::AudioClipAsset> whoosh;
        float                                    whooshReach = 2.0f;
        float                                    settle      = 0.1f;

    private:
        void passBy(const glm::vec3& from, const glm::vec3& to);
        void land();

        Shot      m_shot;
        glm::vec3 m_shownOff = {0.0f, 0.0f, 0.0f};  ///< Where it is shown leaving, from where the arc starts.
        glm::vec4 m_paint    = {1.0f, 1.0f, 1.0f, 1.0f};
        float     m_age      = 0.0f;
        bool      m_whooshed = false;
};

} // namespace Paintball

VKM_BEHAVIOR(::Paintball::Ball)
    VKM_F(splat, "Where it lands: the paint, white for the shooter's color to tint, a burst and a sound")
    VKM_F(thwack, "Heard where it strikes a player")
    VKM_F(whoosh, "Heard by a player it passes close by")
    VKM_F(whooshReach, 0.0f, 20.0f, "How close it passes a player's head to be heard, meters")
    VKM_F(settle, 0.0f, 1.0f, "Seconds in which it comes from the marker shown onto its true arc")
VKM_REFLECT_END()
