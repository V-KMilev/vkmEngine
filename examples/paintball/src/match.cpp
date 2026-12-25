#include "match.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/scene/transform.h"

#include "marker.h"
#include "paint.h"

using namespace Vkm::Engine;

namespace Paintball {

void Match::onStart() {
    if (net().role() == NetRole::Server) getOrAdd<Round>().ends = worldTime() + countdown;
}

void Match::onFixedUpdate(float) {
    if (!isAuthority()) return;
    const double now = worldTime();
    if (Round* round = tryGet<Round>()) advance(*round, now);

    std::vector<EntityId> back;
    scene().forEach<Player>([&](EntityId id, Player& player) {
        if (player.state == PlayerState::Playing || now < player.stateEnds) return;
        if (player.state == PlayerState::Out) back.push_back(id);
        else player.state = PlayerState::Playing;
    });
    for (const EntityId player : back) bringBack(player, now);
}

void Match::onUpdate(float) {
    const Round* round = tryGet<Round>();
    if (!round) return;
    // Every end counts the last seconds down, blows for GO, and blows again at the round's end.
    const int second = round->phase == Phase::Countdown ? static_cast<int>(std::ceil(secondsLeft())) : 0;
    if (second > 0 && second != m_second) playFlatSound(beep);
    if (second == 0 && m_second > 0) playFlatSound(whistle);
    if (round->phase == Phase::Won && m_seen == Phase::Play) playFlatSound(finalWhistle);
    m_second = second;
    m_seen   = round->phase;
}

bool Match::live() const {
    const Round* round = tryGet<Round>();
    if (!round) return true;
    const bool over = worldTime() >= round->ends;
    return round->phase == Phase::Countdown ? over : round->phase == Phase::Play && !over;
}

float Match::secondsLeft() const {
    const Round* round = tryGet<Round>();
    return round ? std::max(0.0f, static_cast<float>(round->ends - worldTime())) : 0.0f;
}

EntityId Match::leader() {
    EntityId best;
    uint32_t most = 0;
    scene().forEach<Player>([&](EntityId id, Player& player) {
        if (player.points < most) return;
        best = player.points > most ? id : EntityId{};
        most = player.points;
    });
    return best;
}

bool Match::counts(EntityId victim) const {
    const Player* player = tryGet<Player>(victim);
    return player && player->state == PlayerState::Playing && live();
}

void Match::paint(EntityId victim, EntityId shooter) {
    if (!counts(victim)) return;
    Player& struck = get<Player>(victim);
    Player& scorer = get<Player>(shooter);
    ++struck.taken;
    ++scorer.hits;
    struck.paintedBy = scorer.paint;
    if (struck.taken < static_cast<uint32_t>(hitsToOut)) return;
    ++scorer.points;
    ++struck.outs;
    struck.state     = PlayerState::Out;
    struck.stateEnds = worldTime() + outSeconds;
    // They stop where they stand, and fall if they were in the air.
    if (Rigidbody* body = tryGet<Rigidbody>(victim)) body->linearVelocity *= glm::vec3(0.0f, 1.0f, 0.0f);
}

void Match::advance(Round& round, double now) {
    if (now < round.ends) return;
    if (round.phase == Phase::Countdown) {
        round.phase = Phase::Play;
        round.ends  = now + roundLength;
    } else if (round.phase == Phase::Play) {
        round.phase = Phase::Won;
        round.ends  = now + wonPause;
        const EntityId won = leader();
        round.tied = !won;
        if (!won) return;
        round.winner = get<Player>(won).paint;
        ++get<Player>(won).roundWins;
    } else {
        // A restart spawns each player anew, as the Roster has them.
        scene().forEach<Player>([&](EntityId id, Player& player) {
            carried<Roster>()[net().playerOf(id)] = {player.paint, player.roundWins};
        });
        restartScene();
    }
}

void Match::bringBack(EntityId id, double now) {
    Player& player = get<Player>(id);
    player.state     = PlayerState::Protected;
    player.stateEnds = now + protection;
    player.taken     = 0;
    if (Marker* marker = findBehavior<Marker>(id)) marker->fill();

    if (const std::optional<Transform> at = farthestSpawn(scene(), id)) teleport(id, *at);
}

} // namespace Paintball
