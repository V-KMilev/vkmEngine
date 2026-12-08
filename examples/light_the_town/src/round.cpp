#include "round.h"

#include <algorithm>

#include "lamp.h"
#include "town.h"

using namespace Vkm::Engine;

namespace Town {

namespace {

constexpr const char* PROGRESS = "progress.json";  ///< The player's file: the best time, and the run carried from one level to the next.

} // namespace

void Round::onStart() {
    nlohmann::json progress = readOwnFile(playerFile(PROGRESS));
    m_seconds = progress.value("run", 0.0f);
    m_best    = progress.value("best", 0.0f);
    // A run that is left or quit starts again from nothing.
    progress["run"] = 0.0f;
    writeOwnFile(playerFile(PROGRESS), progress);

    subscribe([this](const LampLit&) {
        if (m_done || lit() < lamps()) return;
        m_done = true;
        for (const EntityId part : HierarchyOperations::collectSubtree(scene(), entity())) {
            if (Animation* gate = scene().tryGet<Animation>(part)) gate->playing = true;
        }
        if (!next.empty()) return;
        m_best = m_best > 0.0f ? std::min(m_best, m_seconds) : m_seconds;
        writeOwnFile(playerFile(PROGRESS), {{"best", m_best}, {"run", 0.0f}});
    });
}

void Round::onUpdate(float dt) {
    // The clock runs only while the player sees the level.
    if (!ended() && !isCovered()) m_seconds += dt;
}

void Round::onTriggerEnter(EntityId other) {
    if (!m_done || next.empty() || !scene().has<CharacterController>(other)) return;
    writeOwnFile(playerFile(PROGRESS), {{"best", m_best}, {"run", m_seconds}});
    loadScene(next);
}

int Round::lamps() {
    int count = 0;
    forEachBehavior<Lamp>([&](EntityId, Lamp&) { ++count; });
    return count;
}

int Round::lit() {
    int count = 0;
    forEachBehavior<Lamp>([&](EntityId, Lamp& lamp) { count += lamp.lit() ? 1 : 0; });
    return count;
}

} // namespace Town
