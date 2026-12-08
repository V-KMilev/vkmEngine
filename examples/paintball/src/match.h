#pragma once

#include "system/script/behavior_api.h"

namespace Paintball {

namespace Engine = Vkm::Engine;

/**
 * @brief The round: the first player to `hitsToWin` wins it, and the server starts the yard again `roundPause` seconds later.
 *
 * Every end reads the leader and the winner off the replicated scores.
 */
class Match : public Engine::Behavior<Match> {
    public:
        void onFixedUpdate(float dt) override;

        /// The player with the most hits, none before the first.
        Engine::EntityId leader();

        /// The leader once they reach hitsToWin, none while the round runs.
        Engine::EntityId winner();

    public:
        int   hitsToWin  = 10;
        float roundPause = 4.0f;

    private:
        bool m_ending = false;  ///< Whether the restart is asked for.
};

} // namespace Paintball

VKM_BEHAVIOR(::Paintball::Match)
    VKM_F(hitsToWin, 1.0f, 100.0f, "Hits that win the round")
    VKM_F(roundPause, 0.0f, 30.0f, "Seconds the winner shows before the yard starts again")
VKM_REFLECT_END()
