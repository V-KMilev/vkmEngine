#pragma once

#include <cstddef>
#include <optional>
#include <vector>

#include "system/script/behavior_api.h"

namespace Paintball {

namespace Engine = Vkm::Engine;

/// What the player's machine keeps of the practice.
struct Practice {
    int best = 0;
};

/**
 * @brief The practice range: a run of `runSeconds` raises each target below this entity in turn, in the order they stand, and counts those a ball knocks down.
 *
 * A target is a board whose Animation swings it up, holds it and lets it fall; the last of its rotation's segments is the fall. The best run is kept on the player's machine. It runs where shots are judged, which is offline.
 */
class Range : public Engine::Behavior<Range> {
    public:
        void onStart() override;
        void onFixedUpdate(float dt) override;

        /// Start a run: every standing target falls, and the first rises a slot later.
        void start();

        bool running() const { return m_running; }

        /// The targets knocked down in this run, or in the last.
        int hits() const { return m_hits; }

        /// The targets a run raises.
        int targets() const { return static_cast<int>(m_targets.size()); }

        /// Seconds left in the run; 0 when none runs.
        float secondsLeft() const;

        /// The most targets knocked down in one run.
        int best() const { return m_practice.best; }

    public:
        float                                    runSeconds = 60.0f;
        Engine::AssetRef<Engine::AudioClipAsset> rise;
        Engine::AssetRef<Engine::AudioClipAsset> knock;

    private:
        struct Target {
            Engine::EntityId      board;
            std::optional<double> strikesAt;  ///< The world time a ball on its way gets there.
        };

        std::vector<Target> m_targets;
        size_t              m_raised  = 0;  ///< Targets raised in this run.
        double              m_started = 0.0;
        Practice            m_practice;
        int                 m_hits    = 0;
        bool                m_running = false;
};

} // namespace Paintball

VKM_REFLECT_BEGIN(::Paintball::Practice)
    VKM_F(best, "The most targets knocked down in one run")
VKM_REFLECT_END()

VKM_BEHAVIOR(::Paintball::Range)
    VKM_F(runSeconds, 1.0f, 600.0f, "Seconds a run lasts; the targets rise evenly through it, the first a slot in")
    VKM_F(rise, "A target swings up")
    VKM_F(knock, "A ball knocks a target down")
VKM_REFLECT_END()
