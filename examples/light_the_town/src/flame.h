#pragma once

#include "base/math/float_range.h"
#include "system/script/behavior_api.h"

namespace Town {

namespace Engine = Vkm::Engine;

/**
 * @brief The flame on the lamplighter's pole, which burns down in `seconds`, faster at a sprint and in a gust out of the lee, and is full again in reach of a lit lamp.
 *
 * Once out it fizzles, and no lamp can be lit until it catches again at a lit one. It rides the player beside the Walker. The pole's Fire, a light and an emitter, burns smaller and redder as it goes down and leans in a gust, and its Smoke puffs as it goes out.
 */
class Flame : public Engine::Behavior<Flame> {
    public:
        void onStart() override;
        void onFixedUpdate(float dt) override;

        /// Seconds of flame left: `seconds` when full, 0 once out.
        float left() const { return m_left; }

    public:
        float                                    seconds    = 25.0f;
        float                                    sprintBurn = 2.0f;
        float                                    dying      = 0.4f;
        glm::vec3                                ember      = glm::vec3(1.0f, 0.3f, 0.1f);
        float                                    lean       = 3.0f;
        Engine::AssetRef<Engine::AudioClipAsset> blown;
        Engine::AssetRef<Engine::AudioClipAsset> fizzle;
        Engine::AssetRef<Engine::AudioClipAsset> catches;

    private:
        float m_left  = 0.0f;
        bool  m_blown = false;  ///< A gust drains it

        // The full flame, as the prefab authors it.
        float                    m_intensity = 0.0f;
        glm::vec3                m_color     = glm::vec3(1.0f);
        Engine::Math::FloatRange m_size;
        glm::vec3                m_rise      = glm::vec3(0.0f);
};

} // namespace Town

VKM_BEHAVIOR(::Town::Flame)
    VKM_F(seconds, 1.0f, 600.0f, "How long a full flame burns, seconds")
    VKM_F(sprintBurn, 1.0f, 10.0f, "How many times as fast it burns at a sprint")
    VKM_F(dying, 0.0f, 1.0f, "The share of its size and light it keeps as it goes out")
    VKM_F_COLOR(ember, "Its color as it goes out")
    VKM_F(lean, 0.0f, 50.0f, "How hard a gust in the open pushes its flames over")
    VKM_F(blown, "Played as a gust out of the lee starts to drain it")
    VKM_F(fizzle, "Played as it goes out")
    VKM_F(catches, "Played as it catches again at a lit lamp")
VKM_REFLECT_END()
