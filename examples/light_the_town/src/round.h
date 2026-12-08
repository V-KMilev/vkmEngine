#pragma once

#include <string>

#include "system/script/behavior_api.h"

namespace Town {

namespace Engine = Vkm::Engine;

/**
 * @brief A level's round: counts its lamps and runs the clock, carried from the level before.
 *
 * With every lamp lit it opens the gate under it, whose trigger loads `next`. The last level has none, and ends the run.
 */
class Round : public Engine::Behavior<Round> {
    public:
        void onStart() override;
        void onUpdate(float dt) override;
        void onTriggerEnter(Engine::EntityId other) override;

        /// The level's lamps, and those lit.
        int lamps();
        int lit();

        /// Seconds the run has taken so far, and the best whole run's. 0 before the first.
        float seconds() const { return m_seconds; }
        float best() const { return m_best; }

        /// Whether every lamp of the last level is lit.
        bool ended() const { return m_done && next.empty(); }

    public:
        std::string banner;
        std::string next;

    private:
        bool  m_done    = false;  ///< Every lamp lit
        float m_seconds = 0.0f;
        float m_best    = 0.0f;
};

} // namespace Town

VKM_BEHAVIOR(::Town::Round)
    VKM_F(banner, "Shown as the last lamp is lit")
    VKM_F(next, "The scene the gate leads to, relative to the project; none ends the run")
VKM_REFLECT_END()
