#pragma once

#include <vector>

#include "net/replication/count_watch.h"
#include "system/script/behavior_api.h"

#include "paint.h"

namespace Paintball {

namespace Engine = Vkm::Engine;

/**
 * @brief A player's paint marker: a hopper and pods, reloads, and balls that fly an arc.
 *
 * Its player's own end and the server both run the trigger and the Ammo, so a shot leaves at once. The server judges each ball along its arc where its player saw the others (NetSession::Rewind) and counts it in the player's Shots; every other end flies it from there. A hit takes effect as the ball gets there.
 */
class Marker : public Engine::Behavior<Marker> {
    public:
        void onStart() override;
        void onFixedUpdate(float dt) override;
        void onUpdate(float dt) override;

        /// Whether the body lets it fire: not getting down or up (Moves::steadyAt), and not crawling.
        bool steady() const;

        /// Fill the hopper and the pods, and end a reload that runs.
        void fill();

        /// The balls a reload pours in: what the hopper lacks, as far as the pods have them.
        int reloadCount() const;

    public:
        Palette                                  palette;
        float                                    speed          = 85.0f;
        float                                    spread         = 0.8f;
        float                                    movingSpread   = 0.15f;
        float                                    airSpread      = 3.0f;
        float                                    crouchedSpread = 0.6f;
        float                                    proneSpread    = 0.35f;
        float                                    aimedSpread    = 0.5f;
        float                                    rate           = 8.0f;
        int                                      hopperHolds    = 30;
        int                                      podsHold       = 300;
        float                                    reloadTime     = 1.6f;
        float                                    range          = 120.0f;
        Engine::PrefabRef                        ball;
        Engine::AssetRef<Engine::AudioClipAsset> shot;
        Engine::AssetRef<Engine::AudioClipAsset> dry;
        Engine::AssetRef<Engine::AudioClipAsset> reload;
        Engine::AssetRef<Engine::AudioClipAsset> hit;

    private:
        void      startReload(Ammo& ammo, double now);
        void      fire(double now);
        glm::vec3 aim(double now);
        Shot      judge(const glm::vec3& from, const glm::vec3& velocity);
        void      count(const Shot& fired);
        void      land(double now);
        void      fly(const Shot& fired, PaintColor paint);

        /// A ball judged to strike a player, and when it gets there.
        struct Landing {
            Engine::EntityId victim;
            double           at = 0.0;
        };

        Engine::EntityId              m_jersey;
        Engine::EntityId              m_balls;              ///< The still ones in the loader in its hands.
        std::vector<Engine::EntityId> m_outlines;           ///< The body's parts that an Outline draws round.
        Engine::CountWatch            m_shots;
        Engine::CountWatch            m_hits;
        double                        m_reloadHeard = 0.0;  ///< The end of the last reload this end heard start.
        uint32_t                      m_taken       = 0;    ///< The hits whose paint the body wears.
        std::vector<Landing>          m_landing;            ///< On the server, balls on their way to a player.
};

} // namespace Paintball

VKM_BEHAVIOR(::Paintball::Marker)
    VKM_F(palette, "What each paint looks like, on the balls, the splats, the jersey, the outline and the HUD")
    VKM_F(speed, 1.0f, 500.0f, "How fast a ball leaves, m/s")
    VKM_F(spread, 0.0f, 10.0f, "How far off the aim a ball can leave standing still, degrees")
    VKM_F(movingSpread, 0.0f, 10.0f, "How much farther for each m/s the body moves, degrees")
    VKM_F(airSpread, 0.0f, 10.0f, "What being off the ground does to the spread, as a factor")
    VKM_F(crouchedSpread, 0.0f, 10.0f, "What crouching does to it, as a factor; a slide keeps a run's")
    VKM_F(proneSpread, 0.0f, 10.0f, "What lying prone does to it, as a factor")
    VKM_F(aimedSpread, 0.0f, 10.0f, "What aiming does to it, as a factor")
    VKM_F(rate, 0.1f, 30.0f, "Most balls a second")
    VKM_F(hopperHolds, 1.0f, 200.0f, "Balls the hopper holds")
    VKM_F(podsHold, 0.0f, 2000.0f, "Balls the pods hold, for the reloads")
    VKM_F(reloadTime, 0.0f, 10.0f, "Seconds a reload takes")
    VKM_F(range, 1.0f, 500.0f, "How far along its arc a ball is followed before it is lost, meters")
    VKM_F(ball, "A ball in flight, tinted the shooter's paint")
    VKM_F(shot, "The marker firing")
    VKM_F(dry, "The trigger pulled on an empty hopper")
    VKM_F(reload, "A reload, from its start: heard by every end")
    VKM_F(hit, "Heard by the shooter when the server counts a hit")
VKM_REFLECT_END()
