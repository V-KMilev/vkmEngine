#include "match.h"

#include "paint.h"

using namespace Vkm::Engine;

namespace Paintball {

void Match::onFixedUpdate(float) {
    if (!isAuthority() || m_ending || !winner()) return;
    m_ending = true;
    // A reload spawns each player again, with a new score.
    after(roundPause, [this] { restartScene(); });
}

EntityId Match::leader() {
    EntityId best;
    uint32_t most = 0;
    scene().forEach<Score>([&](EntityId id, Score& score) {
        if (score.hits <= most) return;
        best = id;
        most = score.hits;
    });
    return best;
}

EntityId Match::winner() {
    const EntityId best = leader();
    return best && scene().get<Score>(best).hits >= static_cast<uint32_t>(hitsToWin) ? best : EntityId{};
}

} // namespace Paintball
