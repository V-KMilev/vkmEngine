#include "net/latency/interpolation.h"

#include <algorithm>
#include <cmath>

#include "base/math/damp.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "net/latency/timing.h"
#include "net/replication/silence.h"

namespace Vkm::Engine {

namespace {

constexpr float JITTER_SMOOTHING = 0.1f;  ///< How far each arrival moves the measured jitter, from 0 to 1.

constexpr float JITTER_MARGIN = 2.0f;  ///< How many times the measured jitter the delay leaves room for.

} // namespace

void NetInterpolation::record(
    EntityId entity,
    uint32_t tick,
    const glm::vec3& position,
    const glm::quat& rotation
) {
    Track& track = m_tracks[entity.slot()];

    // With the old track, the new entity would slide in from where the old one was destroyed.
    if (track.entity != entity) track = Track{entity, {}, false};

    track.history.record(tick, position, rotation);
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
    if (!m_started) m_renderTick = static_cast<double>(tick) - delayTicks();
    m_started = true;
}

float NetInterpolation::delayTicks() const {
    // The interval to the next snapshot, and how late that may be.
    const float rate   = snapshotRate(m_tickRate);
    const float riding = 1.0f + JITTER_MARGIN * m_jitter * rate;
    return std::max(NET_SNAPSHOTS_BEHIND, riding) * (static_cast<float>(m_tickRate) / rate);
}

void NetInterpolation::restoreConfirmed(Scene& scene) {
    markPosedByAnimation(scene, m_posed);
    for (const auto& [slot, track] : m_tracks) {
        const auto* latest = track.history.latest();
        if (!latest) continue;
        const EntityId entity = scene.liveAt(slot);
        if (!entity || entity != track.entity) continue;
        Transform* held = scene.tryGet<Transform>(entity);
        if (!held || isPosed(slot)) continue;

        Transform& transform = *held;
        transform.position = latest->position;
        transform.rotation = latest->rotation;
    }
}

void NetInterpolation::apply(Scene& scene, float deltaTime) {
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

    markPosedByAnimation(scene, m_posed);
    for (auto& [slot, track] : m_tracks) {
        track.history.dropBefore(m_renderTick);
        if (track.paused) continue;
        const EntityId entity = scene.liveAt(slot);
        if (!entity || entity != track.entity || !scene.has<Transform>(entity)) continue;

        // The animation places this bone, and the sender skips it too.
        if (isPosed(slot)) continue;

        Transform& transform = scene.get<Transform>(entity);
        track.history.poseAt(m_renderTick, transform.position, transform.rotation);
    }
}

void NetInterpolation::setPaused(EntityId entity, bool paused) {
    Track& track = m_tracks[entity.slot()];
    if (track.entity != entity) track = Track{entity, {}, false};
    track.paused = paused;
}

void NetInterpolation::forget(EntityId entity) {
    m_tracks.erase(entity.slot());
}

} // namespace Vkm::Engine
