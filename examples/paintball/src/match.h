#pragma once

#include <cstdint>

#include "system/script/behavior_api.h"

#include "paint.h"

namespace Paintball {

namespace Engine = Vkm::Engine;

/**
 * @brief Where a round is.
 *
 * Each phase ends at Round::ends.
 */
enum class Phase : uint8_t { Countdown, Play, Won, Count };

/**
 * @brief The round, on the match's entity.
 *
 * The server writes it, and every end reads it.
 */
struct Round {
    Phase      phase  = Phase::Countdown;
    double     ends   = 0.0;
    bool       tied   = false;
    PaintColor winner = PaintColor::Red;
};

/**
 * @brief The match: each round counts down, plays until the time is up, and shows its winner, who has the most points, before the yard starts again.
 *
 * A player hit `hitsToOut` times is out for `outSeconds`, and the last of the hits is a point for its shooter. The player is then back in at the spawn point farthest from the others, protected for `protection` seconds or until they fire. The server runs it. Every end reads the Round, beeps the countdown and blows the whistles. Offline there are no rounds, and play never stops.
 */
class Match : public Engine::Behavior<Match> {
    public:
        void onStart() override;
        void onFixedUpdate(float dt) override;
        void onUpdate(float dt) override;

        /**
         * @brief Whether players may move and fire: from GO until the round is over.
         *
         * Read by the world's time, so a predicted tick finds GO and the round's end when the server does.
         */
        bool live() const;

        /// Seconds until the phase ends.
        float secondsLeft() const;

        /// Whether a ball on @p victim counts now: on a player in play while the round is live.
        bool counts(Engine::EntityId victim) const;

        /**
         * @brief On the server, a ball of @p shooter's got to @p victim.
         *
         * If it counts it is a hit, and the last of `hitsToOut` puts the victim out and scores.
         */
        void paint(Engine::EntityId victim, Engine::EntityId shooter);

    public:
        int   hitsToOut   = 10;
        float countdown   = 3.0f;
        float roundLength = 240.0f;
        float wonPause    = 8.0f;
        float outSeconds  = 3.0f;
        float protection  = 2.0f;

        Engine::AssetRef<Engine::AudioClipAsset> beep;
        Engine::AssetRef<Engine::AudioClipAsset> whistle;
        Engine::AssetRef<Engine::AudioClipAsset> finalWhistle;

    private:
        void advance(Round& round, double now);
        void bringBack(Engine::EntityId player, double now);

        /// The one player with the most points; none on a tie, or with no points made.
        Engine::EntityId leader();

        int   m_second = 0;                 ///< The countdown's whole second this end beeped last; 0 outside it.
        Phase m_seen   = Phase::Countdown;  ///< The phase this end saw last.
};

} // namespace Paintball

VKM_ENUM_NAMES(::Paintball::Phase, "Countdown", "Play", "Won")

VKM_REFLECT_BEGIN(::Paintball::Round)
    VKM_F(phase, "Counting down, in play, or won")
    VKM_F(ends, "The world time at which the phase ends")
    VKM_F(tied, "Whether it ended with no winner")
    VKM_F(winner, "The paint that won it, once it is won")
VKM_REFLECT_END()

VKM_BEHAVIOR(::Paintball::Match)
    VKM_F(hitsToOut, 1.0f, 100.0f, "Hits that put a player out")
    VKM_F(countdown, 0.0f, 10.0f, "Seconds from the round's start to GO")
    VKM_F(roundLength, 10.0f, 1800.0f, "Seconds a round lasts; then the most points win")
    VKM_F(wonPause, 0.0f, 30.0f, "Seconds the winner shows before the yard starts again")
    VKM_F(outSeconds, 0.0f, 30.0f, "Seconds a player is out")
    VKM_F(protection, 0.0f, 30.0f, "Seconds a player back in cannot be painted, unless they fire")
    VKM_F(beep, "Each second of the countdown")
    VKM_F(whistle, "GO")
    VKM_F(finalWhistle, "The round's end")
VKM_REFLECT_END()
