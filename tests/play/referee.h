#pragma once

// Holds a match of Paintball to its rules.

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <utility>

#include <glm/glm.hpp>

#include "play/paintball_types.h"
#include "play/yard.h"

namespace Vkm::Test {

/**
 * @brief Follows the round and every player at the server from frame to frame, and fails the test where one of them breaks a rule of the Match.
 */
class Referee {
    public:
        /// Watch @p yard.
        explicit Referee(Yard& yard);
        ~Referee();

        Referee(const Referee& other) = delete;
        Referee& operator=(const Referee& other) = delete;

        Referee(Referee && other) = delete;
        Referee& operator=(Referee && other) = delete;

    public:
        /// Look at the yard, once after every frame.
        void watch();

        /// Check the board that @p which has on its screen against what the server has.
        void checkBoard(size_t which);

        /// How many rounds are over.
        int rounds() const { return m_rounds; }

        /// How many of them somebody won.
        int wins() const { return m_wins; }

        /// How often a player was put out.
        int outs() const { return m_outs; }

    private:
        struct Seen {
            Paintball::Player player;
            uint32_t          balls = 0;
            glm::vec3         at{0.0f};
            double            since = 0.0;  ///< When its state began.
        };

        using Players = std::map<uint32_t, Seen>;  ///< By their slots.

        Players look();
        void judgeRound(const Paintball::Round& round, const Players& players);
        void judgeStart(const Players& players);
        void judgeWinner(const Paintball::Round& round, const Players& players);
        void judgeArrival(const Paintball::Player& player);
        void judge(const Seen& was, const Seen& is, const Paintball::Round& round, bool pushed);
        void judgeProtection(const Seen& was, const Seen& is);
        bool nearly(double seconds, double expected) const;

    private:
        /// What a player takes from one round into the next: the paint, and the rounds won.
        using Kept = std::multiset<std::pair<Paintball::PaintColor, uint32_t>>;

        Yard&                           m_yard;
        Players                         m_players;     ///< As the last frame left them.
        std::optional<Paintball::Round> m_round;
        uint64_t                        m_world  = 0;  ///< Scene::epoch.
        Kept                            m_kept;        ///< Of each player whom the last round left, until they are back.
        int                             m_rounds = 0;
        int                             m_wins   = 0;
        int                             m_boards = 0;  ///< The rounds over whose board was checked.
        int                             m_outs   = 0;
};

} // namespace Vkm::Test
