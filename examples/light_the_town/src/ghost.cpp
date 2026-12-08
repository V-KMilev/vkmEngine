#include "ghost.h"

#include <algorithm>

#include "base/math/rotation.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/scene/transform.h"
#include "io/json/own_file.h"

#include "round.h"
#include "town.h"

using namespace Vkm::Engine;

namespace Town {

namespace {

constexpr const char* GHOSTS = "ghost.json";  ///< The player's file of Ghosts.

} // namespace

void Ghost::onStart() {
    scene().forEach<CharacterController>([this](EntityId id, CharacterController&) { m_player = id; });
    const Ghosts kept = readOwnFile<Ghosts>(playerFile(GHOSTS));
    if (const Round* round = findInScene<Round>(); round && kept.levels.count(round->title)) {
        m_best = kept.levels.at(round->title);
    }

    // Kept as the progress file keeps the level's best: when it beats the one the level began with.
    subscribe([this](const LevelLit& lit) {
        m_recording = false;
        const Round* round = findInScene<Round>();
        const float best   = round ? round->best(round->title).seconds : 0.0f;
        if (!round || (best > 0.0f && best <= lit.seconds)) return;
        Ghosts ghosts = readOwnFile<Ghosts>(playerFile(GHOSTS));
        ghosts.levels[round->title] = m_run;
        writeOwnFile(playerFile(GHOSTS), ghosts);
    });
}

void Ghost::onUpdate(float) {
    if (isCovered()) return;
    const float seconds = static_cast<float>(playTime());

    // Keeps this run's pose, `rate` times a second.
    const CharacterController* controller = tryGet<CharacterController>(m_player);
    while (m_recording && controller && m_run.size() / POSE < static_cast<size_t>(seconds * rate) + 1) {
        const glm::vec3 at = worldPosition(m_player);
        float yaw   = 0.0f;
        float pitch = 0.0f;
        Math::toYawPitch(Math::computeForward(worldRotation(m_player)), yaw, pitch);
        m_run.insert(m_run.end(), {at.x, at.y, at.z, yaw, controller->measuredSpeed});
    }

    // Stands in the best run's pose at this moment of it.
    const size_t count = m_best.size() / POSE;
    if (choice("Ghosts") <= 0.0f || count == 0) {
        setHidden(entity(), true);
        return;
    }
    const float at = std::min(seconds * rate, static_cast<float>(count - 1));
    const auto i = static_cast<size_t>(at);
    const float* from = &m_best[i * POSE];
    const float* to   = &m_best[std::min(i + 1, count - 1) * POSE];
    const float part = at - static_cast<float>(i);

    Transform& body = get<Transform>();
    body.position   = glm::mix(glm::vec3(from[0], from[1], from[2]), glm::vec3(to[0], to[1], to[2]), part);
    body.rotation   = glm::slerp(Math::fromYawPitch(from[3], 0.0f), Math::fromYawPitch(to[3], 0.0f), part);
    playBySpeed(i + 1 < count ? glm::mix(from[4], to[4], part) : 0.0f);
    setHidden(entity(), glm::distance(body.position, worldPosition(m_player)) < clear);
}

} // namespace Town
