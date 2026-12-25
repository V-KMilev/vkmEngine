#include "round.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <utility>

#include "ecs/component/animation/animation.h"
#include "ecs/component/audio/audio_source.h"
#include "ecs/component/physics/character_controller.h"
#include "io/json/own_file.h"

#include "lamp.h"
#include "menus.h"

using namespace Vkm::Engine;

namespace Town {

namespace {

constexpr const char* PROGRESS = "progress.json";  ///< The player's file of Progress.

// The run that the next level, or this one again, carries in. A run left or quit starts again from nothing.
struct Run {
    bool                alone   = false;
    float               seconds = 0.0f;  ///< Into the run, as the level begins
    std::vector<Result> levels;          ///< Done
};
using NextRun = std::optional<Run>;  ///< Carried from world to world (BehaviorBase::carried).

// The record takes a sooner time, with its medal and splits, and the most lanterns.
void keep(Result& record, const Result& result) {
    record.lanterns = std::max(record.lanterns, result.lanterns);
    record.of       = result.of;
    if (record.seconds > 0.0f && record.seconds <= result.seconds) return;
    record.seconds = result.seconds;
    record.medal   = result.medal;
    record.splits  = result.splits;
}

} // namespace

void Round::onStart() {
    m_progress = readOwnFile<Progress>(playerFile(PROGRESS));
    if (const NextRun run = std::exchange(carried<NextRun>(), std::nullopt)) {
        m_fresh   = false;
        m_alone   = run->alone;
        m_seconds = m_start = run->seconds;
        m_levels  = run->levels;
    }
    // This level, the town's first and the one after this, in the order that the menus keep.
    const Menus* menus = findInScene<Menus>();
    const std::vector<Level> order = menus ? menus->levels : std::vector<Level>{};
    if (!order.empty()) m_first = order.front().scene;
    const auto here = std::find_if(order.begin(), order.end(), [this](const Level& level) {
        return level.title == title;
    });
    if (here == order.end()) {
        LOG_ERROR("'%s' is not one of the menus' levels, so its gate leads nowhere", title.c_str());
    } else {
        m_level = *here;
        if (std::next(here) != order.end()) m_next = std::next(here)->scene;
    }

    forEachBehavior<Lamp>([this](EntityId, Lamp& lamp) {
        m_lamps += lamp.kind == LampKind::Lamp ? 1 : 0;
        m_lanterns += lamp.kind == LampKind::Lantern ? 1 : 0;
    });
    subscribe([this](const LampLit& event) {
        const Lamp* lamp = findBehavior<Lamp>(event.lamp);
        if (!lamp || m_done) return;
        if (lamp->kind == LampKind::Lantern) ++m_lanternsLit;
        if (lamp->kind != LampKind::Lamp) return;
        m_splits.push_back(m_seconds - m_start);
        const std::vector<float> bests = best(title).splits;
        if (m_splits.size() <= bests.size()) events().emit(Split{m_splits.back() - bests[m_splits.size() - 1]});
        if (++m_lit != m_lamps) return;

        // The last lamp: the level keeps its bests, and the town's at its end, opens the gate, and says so.
        m_done = true;
        const float time = m_seconds - m_start;
        Medal medal = time <= m_level.bronze ? Medal::Bronze : Medal::None;
        if (time <= m_level.silver) medal = Medal::Silver;
        if (time <= m_level.gold) medal = Medal::Gold;
        m_levels.push_back(Result{title, time, medal, m_lanternsLit, m_lanterns, m_splits});
        Progress progress = readOwnFile<Progress>(playerFile(PROGRESS));
        keep(progress.levels[title], m_levels.back());
        if (ended() && !m_alone) keep(progress.town, total());
        writeOwnFile(playerFile(PROGRESS), progress);
        forEachPartWith<Animation>([](EntityId, Animation& gate) { gate.playing = true; });
        forEachPartWith<AudioSource>([](EntityId, AudioSource& hinge) { hinge.playing = true; });
        events().emit(LevelLit{time, medal});
    });
}

void Round::onUpdate(float) {
    // The clock runs only while the player sees the level, until its last lamp.
    if (!m_done) m_seconds = m_start + static_cast<float>(playTime());
}

void Round::onTriggerEnter(EntityId other) {
    if (!m_done || ended() || !has<CharacterController>(other)) return;
    carried<NextRun>() = Run{false, m_seconds, m_levels};
    loadScene(m_next);
}

Result Round::best(std::string_view level) const {
    if (level.empty() && m_alone) level = title;
    if (level.empty()) return m_progress.town;
    const auto kept = m_progress.levels.find(std::string(level));
    return kept == m_progress.levels.end() ? Result{} : kept->second;
}

Result Round::total() const {
    Result run;
    run.seconds = m_seconds;
    run.medal   = m_levels.empty() ? Medal::None : Medal::Gold;
    for (const Result& level : m_levels) {
        run.medal = std::min(run.medal, level.medal);
        run.lanterns += level.lanterns;
        run.of += level.of;
    }
    return run;
}

void Round::play(const std::string& scene, bool alone) {
    m_fresh = false;
    m_alone = alone;
    if (scene.empty()) return;
    carried<NextRun>() = Run{alone, 0.0f, {}};
    loadScene(scene);
}

void Round::restart() {
    NextRun& run = carried<NextRun>();
    run = Run{m_alone, m_start, m_levels};
    if (m_done) run->levels.pop_back();
    restartScene();
}

void Round::again() {
    carried<NextRun>() = Run{m_alone, 0.0f, {}};
    if (m_alone) restartScene();
    else loadScene(m_first);
}

} // namespace Town
