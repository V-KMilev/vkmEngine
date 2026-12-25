#pragma once

#include "system/script/behavior_api.h"

namespace Town {

namespace Engine = Vkm::Engine;

/// What a lamp is to the level: one it must light, a lantern it may, or the brazier that burns from the start.
enum class LampKind { Lamp, Lantern, Brazier, Count };

/**
 * @brief A flame the player lights, which then relights the pole's: light() hides a lamp's cold Bulb, shows the Lit part, whose light fades up, and sends LampLit.
 *
 * What it lights is authored under Lit, which is Hidden until then; a brazier's is shown from the start.
 */
class Lamp : public Engine::Behavior<Lamp> {
    public:
        void onStart() override;
        void onUpdate(float dt) override;

        /**
         * @brief Light it.
         *
         * Nothing happens once it is lit.
         */
        void light();

        bool lit() const { return m_lit || kind == LampKind::Brazier; }

    public:
        LampKind kind = LampKind::Lamp;
        float    fade = 1.5f;

    private:
        /// Show it lit, the level told nothing.
        void burn();

    private:
        bool  m_lit  = false;
        float m_full = 0.0f;  ///< The light's authored intensity, which it fades up to
        float m_age  = 0.0f;  ///< Seconds since it was lit
};

} // namespace Town

VKM_ENUM_NAMES(::Town::LampKind, "Lamp", "Lantern", "Brazier")

VKM_BEHAVIOR(::Town::Lamp)
    VKM_F(kind, "A lamp ends the level once every one is lit; a lantern is found; a brazier burns from the start")
    VKM_F(fade, 0.0f, 10.0f, "Seconds the light takes to come up")
VKM_REFLECT_END()
