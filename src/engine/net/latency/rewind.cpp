#include "net/latency/rewind.h"

#include <iterator>

namespace Vkm::Engine {

namespace {

uint64_t keyOf(EntityId entity) {
    return (uint64_t{entity.generation()} << 32) | entity.slot();
}

} // namespace

void NetRewind::record(
    EntityId entity,
    uint32_t tick,
    const glm::vec3& position,
    const glm::quat& rotation,
    uint8_t teleports
) {
    SampleTrack& track = m_tracks[keyOf(entity)];
    track.record(tick, position, rotation, teleports);
    track.dropBefore(static_cast<double>(tick) - m_ticks);
}

void NetRewind::poseAt(EntityId entity, double tick, glm::vec3& position, glm::quat& rotation) const {
    const auto found = m_tracks.find(keyOf(entity));
    if (found != m_tracks.end()) found->second.poseAt(tick, position, rotation);
}

void NetRewind::dropGone(uint32_t tick) {
    for (auto track = m_tracks.begin(); track != m_tracks.end();) {
        track = track->second.latest()->tick == tick ? std::next(track) : m_tracks.erase(track);
    }
}

} // namespace Vkm::Engine
