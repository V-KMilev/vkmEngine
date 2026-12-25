#pragma once

#include <cstdint>
#include <optional>

#include "system/script/behavior_api.h"

#include "paint.h"

namespace Paintball {

namespace Engine = Vkm::Engine;

/// How many splats an end keeps: the newest stay, and the oldest goes as each new one is laid.
inline constexpr size_t SPLATS = 3000;

/**
 * @brief A paintball in flight: it strikes what is in its way as it gets there, whooshes past this end's player, and lays its paint where it lands.
 *
 * Each end flies its own, the server too, and finds by itself when it strikes what stands still. A strike on what moves is judged at the two ends that simulate the shooter: at the server, with the others where the shooter saw them at that tick (NetSession::Rewind), and at the shooter's own, which shows them there. Every other end shows them elsewhere, so it takes the server's word from the shooter's Shots.
 *
 * It is shown leaving the marker this end draws, and joins the true arc, which starts at the shooter's eye, within `settle` seconds. An end keeps SPLATS splats at most.
 */
class Ball : public Engine::Behavior<Ball> {
    public:
        void onFixedUpdate(float dt) override;
        void onUpdate(float dt) override;

        /**
         * @brief Set it flying, shown to leave from where it is now.
         *
         * @param shooter Whose it is. It never strikes them.
         * @param fired   The arc it flies.
         * @param number  Which of the shooter's balls it is, as the server counts them (Strike::ball). 0 at the shooter's own end, which does not need it.
         * @param paint   Its color, and its splat's.
         */
        void fly(Engine::EntityId shooter, const Shot& fired, uint32_t number, const glm::vec4& paint);

    public:
        Engine::PrefabRef                        splat;
        Engine::AssetRef<Engine::AudioClipAsset> thwack;
        Engine::AssetRef<Engine::AudioClipAsset> whoosh;
        float                                    whooshReach   = 2.0f;
        float                                    settle        = 0.1f;
        float                                    flightSeconds = 1.4f;

    private:
        void count();
        void hear();
        void passBy(const glm::vec3& from, const glm::vec3& to);
        void land();

        Engine::EntityId      m_shooter;
        Shot                  m_shot;
        uint32_t              m_number   = 0;
        glm::vec3             m_shownOff = {0.0f, 0.0f, 0.0f};  ///< Where it is shown leaving, from where the arc starts.
        glm::vec4             m_paint    = {1.0f, 1.0f, 1.0f, 1.0f};
        float                 m_judged   = 0.0f;                ///< Seconds of its arc that are judged. No frame draws it past them.
        std::optional<Strike> m_strike;
        bool                  m_landed   = false;
        bool                  m_whooshed = false;
};

} // namespace Paintball

VKM_BEHAVIOR(::Paintball::Ball)
    VKM_F(splat, "Where it lands: the paint, white for the shooter's color to tint, a burst and a sound")
    VKM_F(thwack, "Heard where it strikes a player")
    VKM_F(whoosh, "Heard by a player it passes close by")
    VKM_F(whooshReach, 0.0f, 20.0f, "How close it passes a player's head to be heard, meters")
    VKM_F(settle, 0.0f, 1.0f, "Seconds in which it comes from the marker shown onto its true arc")
    VKM_F(flightSeconds, 0.1f, 10.0f, "Seconds after which one that struck nothing is lost")
VKM_REFLECT_END()
