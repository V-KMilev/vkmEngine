#include "range.h"

#include <algorithm>

#include "ecs/component/animation/animation.h"
#include "io/json/own_file.h"

#include "paint.h"

using namespace Vkm::Engine;

namespace Paintball {

namespace {

constexpr const char* PRACTICE = "practice.json";  ///< The player's file: the best run.

// When a board starts to fall: the last segment of its swing is the fall.
float fallStart(const Animation& swing) {
    const auto& keys = swing.rotation.keyframes;
    return keys.size() < 2 ? 0.0f : keys[keys.size() - 2].t;
}

bool standing(const Animation& swing) {
    return swing.playing && swing.time < fallStart(swing);
}

} // namespace

void Range::onStart() {
    m_practice = readOwnFile<Practice>(playerFile(PRACTICE));
    HierarchyOperations::forEachChild(scene(), entity(), [this](EntityId target) {
        if (const EntityId board = findPartWith<Animation>(target)) m_targets.push_back({board, {}});
    });
    // A ball judged to strike a standing board knocks it down when it gets there.
    subscribe([this](const Struck& ball) {
        const auto target = std::find_if(m_targets.begin(), m_targets.end(), [&](const Target& one) {
            return one.board == ball.struck;
        });
        if (!m_running || target == m_targets.end() || target->strikesAt) return;
        if (!standing(get<Animation>(target->board))) return;
        target->strikesAt = worldTime() + ball.flight;
    });
}

void Range::onFixedUpdate(float) {
    const double now = worldTime();
    for (Target& target : m_targets) {
        if (!target.strikesAt || now < *target.strikesAt) continue;
        target.strikesAt.reset();
        // One that fell by itself before the ball got there is a miss.
        Animation& swing = get<Animation>(target.board);
        if (!standing(swing)) continue;
        swing.time = fallStart(swing);
        if (m_running) ++m_hits;
        playSoundAt(knock, worldPosition(target.board));
    }
    if (!m_running) return;
    // A slot each, the first a slot in: a run starts in the spawn bunker, which no target is seen from.
    const float slot = runSeconds / static_cast<float>(m_targets.size() + 1);
    while (m_raised < m_targets.size() && now >= m_started + slot * static_cast<float>(m_raised + 1)) {
        const EntityId board = m_targets[m_raised++].board;
        Animation& swing     = get<Animation>(board);
        swing.time    = 0.0f;
        swing.playing = true;
        playSoundAt(rise, worldPosition(board));
    }
    if (now < m_started + runSeconds) return;
    m_running = false;
    if (m_hits <= m_practice.best) return;
    m_practice.best = m_hits;
    writeOwnFile(playerFile(PRACTICE), m_practice);
}

void Range::start() {
    if (m_targets.empty()) return;
    for (Target& target : m_targets) {
        Animation& swing = get<Animation>(target.board);
        if (standing(swing)) swing.time = fallStart(swing);
        target.strikesAt.reset();
    }
    m_raised  = 0;
    m_started = worldTime();
    m_hits    = 0;
    m_running = true;
}

float Range::secondsLeft() const {
    return m_running ? std::max(0.0f, static_cast<float>(m_started + runSeconds - worldTime())) : 0.0f;
}

} // namespace Paintball
