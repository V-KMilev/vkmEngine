#include "play/referee.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "net/net_session.h"

#include "harness/check.h"

using namespace Vkm::Engine;
using Paintball::PaintColor;
using Paintball::Phase;
using Paintball::Player;
using Paintball::PlayerState;
using Paintball::Round;

namespace Vkm::Test {

namespace {

constexpr double LATE     = 0.07;   ///< Seconds by which a time is off when a frame of the yard sees its start and another its end: a frame each.
constexpr float  STILL    = 0.04f;  ///< Meters in a frame by which one who stands still settles.
constexpr double STOPS    = 0.15;   ///< Seconds in which one who is put out comes to a stand.
constexpr float  TOUCHING = 0.8f;   ///< Meters between two players who touch: 0.3 for each, and what a run covers in a frame.

float levelLength(const glm::vec3& way) { return glm::length(glm::vec2(way.x, way.z)); }

std::string nameOf(PaintColor paint) { return std::string(Reflect::enumName(paint)); }

uint32_t rise(uint32_t from, uint32_t to) { return to > from ? to - from : 0; }

} // namespace

Referee::Referee(Yard& yard) : m_yard(yard) {}

Referee::~Referee() = default;

bool Referee::nearly(double seconds, double expected) const { return std::abs(seconds - expected) < LATE; }

Referee::Players Referee::look() {
    Players players;
    Scene& scene = m_yard.scene();
    scene.forEach<Player, Transform>([&](EntityId id, const Player& player, const Transform& at) {
        const Paintball::Shots* shots = scene.tryGet<Paintball::Shots>(id);
        players[id.slot()] = {player, shots ? shots->count : 0, at.position, m_yard.now()};
    });
    return players;
}

void Referee::watch() {
    Players players = look();
    if (m_yard.scene().epoch() != m_world) {
        m_world = m_yard.scene().epoch();
        m_kept.clear();
        for (const auto& [slot, seen] : m_players) m_kept.insert({seen.player.paint, seen.player.roundWins});
        m_players.clear();
    }
    const Round* round = m_yard.round();
    if (!round) return;

    judgeRound(*round, players);
    uint32_t hits  = 0;
    uint32_t taken = 0;
    int points = 0;
    int outs   = 0;
    for (auto& [slot, seen] : players) {
        const auto found = m_players.find(slot);
        if (found == m_players.end()) {
            judgeArrival(seen.player);
            continue;
        }
        const Seen& was = found->second;
        const bool pushed = std::any_of(players.begin(), players.end(), [&, self = slot, at = seen.at](const auto& other) {
            return other.first != self && levelLength(other.second.at - at) < TOUCHING;
        });
        if (seen.player.state == was.player.state) seen.since = was.since;
        judge(was, seen, *round, pushed);
        hits   += rise(was.player.hits, seen.player.hits);
        taken  += rise(was.player.taken, seen.player.taken);
        points += static_cast<int>(rise(was.player.points, seen.player.points));
        outs   += static_cast<int>(rise(was.player.outs, seen.player.outs));
    }
    if (hits != taken) giveUp(show(hits) + " hits count for their shooters, and " + show(taken) + " on those they struck");
    if (points != outs) giveUp(show(points) + " points are made as " + show(outs) + " players go out");
    m_outs   += outs;
    m_round   = *round;
    m_players = std::move(players);

    // The board stands by itself once a round is over.
    if (round->phase != Phase::Won || m_boards == m_rounds || round->ends - m_yard.now() > 0.5 * m_yard.rules().wonPause) return;
    ++m_boards;
    for (size_t which = 0; which < m_yard.players(); ++which) {
        if (m_yard.seated(which)) checkBoard(which);
    }
}

void Referee::judgeRound(const Round& round, const Players& players) {
    if (!m_round || round.phase == m_round->phase) return;
    const Paintball::Match& rules = m_yard.rules();
    const std::string phase(Reflect::enumName(round.phase));
    const float lasts = round.phase == Phase::Countdown ? rules.countdown : round.phase == Phase::Play ? rules.roundLength : rules.wonPause;
    if (!nearly(round.ends - m_yard.now(), lasts)) giveUp(phase + " lasts " + show(round.ends - m_yard.now()) + " s and not " + show(lasts));
    if (round.phase != Phase::Countdown && !nearly(m_yard.now(), m_round->ends)) giveUp(phase + " begins " + show(m_yard.now() - m_round->ends) + " s after the end of what was before");
    if (round.phase == Phase::Play) judgeStart(players);
    if (round.phase == Phase::Won) judgeWinner(round, players);
}

// With an empty board, and with what the last round left them.
void Referee::judgeStart(const Players& players) {
    for (const auto& [slot, seen] : players) {
        const Player& player = seen.player;
        if (player.points || player.hits || player.taken || player.outs) giveUp(nameOf(player.paint) + " begins the round with an old score");
    }
    if (!m_kept.empty()) giveUp("a player begins the round without the paint or the rounds won of the last one");
}

void Referee::judgeWinner(const Round& round, const Players& players) {
    ++m_rounds;
    uint32_t most = 0;
    for (const auto& [slot, seen] : players) most = std::max(most, seen.player.points);
    const auto leads = [&](const auto& one) { return one.second.player.points == most; };
    const bool won = most > 0 && std::count_if(players.begin(), players.end(), leads) == 1;
    m_wins += won;
    if (round.tied == won) giveUp(won ? "the round is tied, though one has the most points" : "the round is won, though nobody has the most points");
    for (const auto& [slot, seen] : players) {
        const bool wins = won && seen.player.points == most;
        if (wins && round.winner != seen.player.paint) giveUp(nameOf(round.winner) + " wins the round, and " + nameOf(seen.player.paint) + " has the most points");
        const auto was = m_players.find(slot);
        if (was != m_players.end() && seen.player.roundWins != was->second.player.roundWins + (wins ? 1 : 0)) giveUp(nameOf(seen.player.paint) + " has " + show(seen.player.roundWins) + " rounds won");
    }
}

void Referee::judgeArrival(const Player& player) {
    const auto kept = m_kept.find({player.paint, player.roundWins});
    if (kept != m_kept.end()) m_kept.erase(kept);
    else if (player.roundWins != 0) giveUp(nameOf(player.paint) + " begins with " + show(player.roundWins) + " rounds won, as nobody ended the last one");
}

void Referee::judge(const Seen& was, const Seen& is, const Round& round, bool pushed) {
    const Player& player = is.player;
    const std::string who = nameOf(player.paint);
    const bool waits = round.phase == Phase::Countdown;
    const bool out   = player.state == PlayerState::Out && was.player.state == PlayerState::Out;
    const bool ended = out && m_yard.now() - is.since > STOPS && !pushed;
    const float moved = levelLength(is.at - was.at);
    if ((waits || ended) && moved > STILL) giveUp(who + " moves by " + show(moved) + " m " + (waits ? "in the countdown" : "while out"));
    if ((waits || out) && is.balls != was.balls) giveUp(who + " fires " + (waits ? "in the countdown" : "while out"));
    const bool scores = player.hits != was.player.hits || player.points != was.player.points || player.taken > was.player.taken;
    if (scores && round.phase != Phase::Play && m_round->phase != Phase::Play) giveUp(who + " scores or is hit outside the round");

    const uint32_t most = static_cast<uint32_t>(m_yard.rules().hitsToOut);
    const bool goesOut  = player.state == PlayerState::Out && was.player.state != PlayerState::Out;
    if (goesOut != (player.taken >= most && was.player.taken < most)) giveUp(who + (goesOut ? " goes out after " : " plays on after ") + show(player.taken) + " hits");
    if (goesOut != (player.outs != was.player.outs)) giveUp(who + " has " + show(player.outs) + " outs");
    judgeProtection(was, is);
}

void Referee::judgeProtection(const Seen& was, const Seen& is) {
    const Paintball::Match& rules = m_yard.rules();
    const std::string who = nameOf(is.player.paint);
    const double lasted = m_yard.now() - was.since;
    // A shot ends the protection, even one in the frame that they come back in.
    const bool fired = is.balls != was.balls;
    if (was.player.state == PlayerState::Protected && is.player.taken != was.player.taken && !fired) giveUp(who + " is hit while protected");
    if (is.player.state == PlayerState::Protected && fired) giveUp(who + " fires and stays protected");
    if (was.player.state == PlayerState::Out && is.player.state != PlayerState::Out) {
        if (!nearly(lasted, rules.outSeconds)) giveUp(who + " was out for " + show(lasted) + " s");
        if (!fired && (is.player.state != PlayerState::Protected || is.player.taken != 0)) giveUp(who + " comes back unprotected, or with old paint");
    }
    const bool ends = was.player.state == PlayerState::Protected && is.player.state != PlayerState::Protected;
    if (ends && !fired && !nearly(lasted, rules.protection)) giveUp(who + " was protected for " + show(lasted) + " s");
}

void Referee::checkBoard(size_t which) {
    // Of two with as many points either may stand first.
    std::vector<std::string> expected;
    const PaintColor own = m_yard.standing(which).paint;
    const auto called    = [&](PaintColor paint) { return paint == own ? std::string("YOU") : nameOf(paint); };
    m_yard.scene().forEach<Player>([&](EntityId, const Player& player) {
        expected.push_back(called(player.paint) + " " + show(player.points) + " " + show(player.outs) + " " + show(player.roundWins));
    });

    Seat& seat = m_yard.player(which);
    std::vector<std::string> shown;
    std::vector<int> points;
    for (const char* row : {"Row 1", "Row 2", "Row 3", "Row 4"}) {
        const auto part = [&](const char* name) { return seat.words("Scores/" + std::string(row) + "/" + name); };
        if (!seat.shows("Scores/" + std::string(row))) continue;
        points.push_back(std::atoi(part("Points").c_str()));
        shown.push_back(part("Name") + " " + part("Points") + " " + part("Outs") + " " + part("Rounds"));
    }
    CHECK(std::is_sorted(points.rbegin(), points.rend()));
    std::sort(expected.begin(), expected.end());
    std::sort(shown.begin(), shown.end());
    CHECK(shown == expected);
    const Round& round = *m_yard.round();
    const std::string winner = round.tied ? "NOBODY" : called(round.winner);
    const std::string title  = winner == "YOU" ? "YOU WIN THE ROUND" : winner + " WINS THE ROUND";
    CHECK(seat.words("Scores/Title") == (round.phase == Phase::Won ? title : "SCORES"));
}

} // namespace Vkm::Test
