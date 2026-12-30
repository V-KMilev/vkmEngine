#include "net/latency/interpolation.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "base/math/damp.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "net/latency/timing.h"
#include "net/replication/silence.h"
#include "net/wire/codecs.h"
#include "net/wire/schema.h"

namespace Vkm::Engine {

namespace {

constexpr float JITTER_SMOOTHING = 0.1f;  ///< How far each arrival moves the measured jitter, from 0 to 1.

constexpr float JITTER_MARGIN = 2.0f;  ///< How many times the measured jitter the delay leaves room for.

} // namespace

void NetInterpolation::record(
    uint32_t slot,
    uint32_t tick,
    const std::optional<Transform>& at,
    std::optional<uint8_t> jumps,
    const Transform* here
) {
    if (!at && m_tracks.count(slot) == 0) return;

    Track& track = m_tracks[slot];
    if (jumps && std::exchange(track.jumps, *jumps) != *jumps) ++track.run;

    const SampleTrack::Sample* last = track.history.latest();
    // The last pose can be of the entity that the slot had before.
    if (!at && last->run != track.run) return;
    Transform pose = last ? Transform{last->position, last->rotation, glm::vec3(1.0f)} : here ? *here : *at;
    if (at) {
        // The wire rounds, so a body that has not moved keeps the exact pose that this end has from the scene file.
        pose.scale     = at->scale;
        track.hasMoved = track.hasMoved || !Detail::sameOnWire(pose, *at);
        if (track.hasMoved) pose = *at;
    }
    track.history.record(tick, pose.position, pose.rotation, track.run);
}

void NetInterpolation::end(uint32_t slot) {
    const auto found = m_tracks.find(slot);
    // Blended with the old one, the next entity of the slot would slide in from where that ended.
    if (found != m_tracks.end()) ++found->second.run;
}

void NetInterpolation::forget(uint32_t slot) {
    const auto found = m_tracks.find(slot);
    if (found == m_tracks.end()) return;
    const Track& track = found->second;
    if (track.history.latest()->run != track.run) m_tracks.erase(found);
}

void NetInterpolation::heard(uint32_t tick) {
    if (m_started && tick < m_heardTick) return;

    // Against the last arrival alone, so that a lost snapshot adds no jitter.
    if (m_started) {
        const double due     = static_cast<double>(tick - m_heardTick) / static_cast<double>(m_tickRate);
        const float  strayed = static_cast<float>(std::abs((m_seconds - m_heardAt) - due));
        m_jitter += (strayed - m_jitter) * JITTER_SMOOTHING;
    }
    m_heardAt   = m_seconds;
    m_heardTick = tick;
    if (!m_started) {
        m_firstTick  = tick;
        m_renderTick = static_cast<double>(tick) - delayTicks();
    }
    m_started = true;
}

float NetInterpolation::delayTicks() const {
    // The interval to the next snapshot, and how late that may be.
    const float rate   = snapshotRate(m_tickRate);
    const float riding = 1.0f + JITTER_MARGIN * m_jitter * rate;
    return std::max(NET_SNAPSHOTS_BEHIND, riding) * (static_cast<float>(m_tickRate) / rate);
}

void NetInterpolation::advance(float deltaTime) {
    m_seconds += static_cast<double>(deltaTime);
    if (!m_started) return;

    // The server's clock by now, behind which the world is drawn. Real time moves both on, so the world keeps moving between packets.
    const double rate   = static_cast<double>(m_tickRate);
    const double server = static_cast<double>(m_heardTick) + (m_seconds - m_heardAt) * rate;
    const double onward = m_renderTick + static_cast<double>(deltaTime) * rate;
    const double error  = server - static_cast<double>(delayTicks()) - onward;

    // A late snapshot moves the server's clock by an interval, which this closes at most MAX_DILATION faster. Never back, and never past the newest tick heard, or every body would snap back when the snapshots return.
    const float  catchUp = MAX_DILATION * snapshotRate(m_tickRate);
    const double eased   = onward + error * static_cast<double>(Math::damp(catchUp, deltaTime));
    m_renderTick = std::min(std::max(m_renderTick, eased), static_cast<double>(m_heardTick));
}

void NetInterpolation::pose(Scene& scene, const EntityResolver& drawn) {
    markPosedByAnimation(scene, m_posed);
    const double at = renderTick();
    for (const auto& [slot, track] : m_tracks) {
        // Until its first sample, the slot has another entity here, or none.
        const SampleTrack::Sample* first = track.history.oldest();
        if (!first || static_cast<double>(first->tick) > at) continue;

        const EntityId entity = drawn(slot);
        Transform* transform  = scene.tryGet<Transform>(entity);
        // The animation places a bone, and the sender skips it too.
        if (!transform || isPosed(entity.slot())) continue;
        track.history.poseAt(at, transform->position, transform->rotation);
    }
}

void NetInterpolation::poseAt(uint32_t slot, double tick, Transform& at) const {
    const auto found = m_tracks.find(slot);
    if (found == m_tracks.end() || !found->second.hasMoved) return;
    found->second.history.poseAt(tick, at.position, at.rotation);
}

void NetInterpolation::dropBefore(double tick) {
    for (auto& [slot, track] : m_tracks) track.history.dropBefore(tick);
}

} // namespace Vkm::Engine
