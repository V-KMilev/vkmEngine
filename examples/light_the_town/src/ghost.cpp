#include "ghost.h"

#include "base/math/rotation.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/scene/transform.h"
#include "io/json/own_file.h"

#include "round.h"
#include "town.h"

using namespace Vkm::Engine;

namespace Town {

void Ghost::onStart() {
    scene().forEach<CharacterController>([this](EntityId id, CharacterController&) { m_player = id; });
    m_run.rate = rate;
    const Round* round = findInScene<Round>();
    if (!round) return;
    m_file = playerFile("ghosts/" + round->title + ".json");
    m_best = readOwnFile<GhostRun>(m_file);

    subscribe([this](const LevelLit&) {
        m_recording = false;
        const auto seconds = [](const GhostRun& run) { return static_cast<float>(run.poses.size()) / run.rate; };
        if (m_best.poses.empty() || seconds(m_run) < seconds(m_best)) writeOwnFile(m_file, m_run);
    });
}

void Ghost::onUpdate(float) {
    if (isCovered()) return;
    const float seconds = static_cast<float>(playTime());

    // Keeps this run's pose, `rate` times a second.
    const CharacterController* controller = tryGet<CharacterController>(m_player);
    while (m_recording && controller && m_run.poses.size() < static_cast<size_t>(seconds * m_run.rate) + 1) {
        Pose  pose{worldPosition(m_player), 0.0f, controller->measuredSpeed};
        float pitch = 0.0f;
        Math::toYawPitch(Math::computeForward(worldRotation(m_player)), pose.yaw, pitch);
        m_run.poses.push_back(pose);
    }

    // Stands in the best run's pose at this moment of it, or in its last once it is over.
    const std::vector<Pose>& poses = m_best.poses;
    if (choice("Ghosts") <= 0.0f || poses.empty()) {
        setHidden(entity(), true);
        return;
    }
    const float  at   = glm::clamp(seconds * m_best.rate, 0.0f, static_cast<float>(poses.size() - 1));
    const size_t i    = static_cast<size_t>(at);
    const bool   over = i + 1 == poses.size();
    const Pose&  from = poses[i];
    const Pose&  to   = over ? from : poses[i + 1];
    const float  part = at - static_cast<float>(i);

    Transform& body = get<Transform>();
    body.position   = glm::mix(from.at, to.at, part);
    body.rotation   = glm::slerp(Math::fromYawPitch(from.yaw, 0.0f), Math::fromYawPitch(to.yaw, 0.0f), part);
    playBySpeed(over ? 0.0f : glm::mix(from.speed, to.speed, part));

    const glm::vec3 player = worldPosition(m_player);
    const glm::vec3 eye    = worldPosition(camera());
    const bool between     = glm::distance(eye, body.position) < glm::distance(eye, player);
    setHidden(entity(), between || glm::distance(player, body.position) < clear);
}

} // namespace Town
