#pragma once

#include "system/script/behavior_api.h"

namespace Town {

namespace Engine = Vkm::Engine;

/**
 * @brief A lamp the player lights: light() hides its cold Bulb, shows its Lit part, whose light fades up, and sends LampLit.
 *
 * What it lights is authored under Lit, which is Hidden until then.
 */
class Lamp : public Engine::Behavior<Lamp> {
    public:
        void onUpdate(float dt) override;

        /// Light it. Nothing happens once it is lit.
        void light();

        bool lit() const { return m_lit; }

    public:
        float fade = 1.5f;

    private:
        bool  m_lit  = false;
        float m_full = 0.0f;  ///< The light's authored intensity, which it fades up to
        float m_age  = 0.0f;  ///< Seconds since it was lit
};

} // namespace Town

VKM_BEHAVIOR(::Town::Lamp)
    VKM_F(fade, 0.0f, 10.0f, "Seconds the light takes to come up")
VKM_REFLECT_END()
