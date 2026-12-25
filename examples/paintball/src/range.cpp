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
        if (const EntityId board = findPartWith<Animation>(target)) m_boards.push_back(board);
    });
    // A ball that strikes a standing board knocks it down.
    subscribe([this](const Strike& ball) {
        if (!m_running || std::find(m_boards.begin(), m_boards.end(), ball.struck) == m_boards.end()) return;
        Animation& swing = get<Animation>(ball.struck);
        if (!standing(swing)) return;
        swing.time = fallStart(swing);
        ++m_hits;
        playSoundAt(knock, worldPosition(ball.struck));
    });
}

void Range::onFixedUpdate(float) {
    if (!m_running) return;
    const double now = worldTime();
    // A slot each, the first a slot in: a run starts in the spawn bunker, which no target is seen from.
    const float slot = runSeconds / static_cast<float>(m_boards.size() + 1);
    while (m_raised < m_boards.size() && now >= m_started + slot * static_cast<float>(m_raised + 1)) {
        const EntityId board = m_boards[m_raised++];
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
    if (m_boards.empty()) return;
    for (const EntityId board : m_boards) {
        Animation& swing = get<Animation>(board);
        if (standing(swing)) swing.time = fallStart(swing);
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
