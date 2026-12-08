#include "net/latency/rewind.h"

namespace Vkm::Engine {

void NetRewind::record(
    EntityId entity,
    uint32_t tick,
    const glm::vec3& position,
    const glm::quat& rotation,
    uint8_t teleports
) {
    SampleTrack& track = m_tracks[entity.slot()];
    track.record(tick, position, rotation, teleports);
    track.dropBefore(static_cast<double>(tick) - m_ticks);
}

bool NetRewind::poseAt(EntityId entity, double tick, glm::vec3& position, glm::quat& rotation) const {
    const auto found = m_tracks.find(entity.slot());
    return found != m_tracks.end() && found->second.poseAt(tick, position, rotation);
}

void NetRewind::forget(EntityId entity) {
    m_tracks.erase(entity.slot());
}

} // namespace Vkm::Engine
