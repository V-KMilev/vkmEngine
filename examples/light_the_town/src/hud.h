#pragma once

#include <string_view>
#include <vector>

#include "system/script/behavior_api.h"

namespace Town {

namespace Engine = Vkm::Engine;

/**
 * @brief The HUD: the lamps and lanterns lit, the clock and under it the split at each lamp or else the best to beat, the flame left in seconds and on its meter, the prompt in reach of a lamp, the wind's warning, the banner when the level is lit, in the warning's stead, and a mark over each lamp still to light.
 *
 * In play the mouse turns the camera, so the HUD hides the cursor; every menu frees it.
 */
class Hud : public Engine::Behavior<Hud> {
    public:
        void onStart() override;
        void onUpdate(float dt) override;
        void onRealtimeUpdate(float dt) override;

    public:
        float             bannerSeconds = 4.0f;
        float             splitSeconds  = 3.0f;
        float             lowSeconds    = 5.0f;
        glm::vec4         ahead         = glm::vec4(0.45f, 0.9f, 0.5f, 1.0f);
        glm::vec4         warning       = glm::vec4(1.0f, 0.42f, 0.36f, 1.0f);
        Engine::PrefabRef mark;

    private:
        /// A lamp the level must light, and the mark over it.
        struct Mark {
            Engine::EntityId lamp;
            Engine::EntityId light;  ///< Where the mark stands
            Engine::EntityId mark;
        };

        void show(std::string_view part, bool shown);

        glm::vec4         m_burning    = glm::vec4(1.0f);  ///< The flame meter's color as the prefab gives it
        float             m_splitLeft  = 0.0f;             ///< Seconds the split still shows
        float             m_bannerLeft = 0.0f;             ///< Seconds the banner still shows
        std::vector<Mark> m_marks;
};

} // namespace Town

VKM_BEHAVIOR(::Town::Hud)
    VKM_F(bannerSeconds, 0.0f, 30.0f, "How long the banner shows when the level is lit")
    VKM_F(splitSeconds, 0.0f, 30.0f, "How long the split shows after each lamp")
    VKM_F(lowSeconds, 0.0f, 60.0f, "Seconds of flame left from which its meter warns")
    VKM_F_COLOR(ahead, "The split ahead of the best")
    VKM_F_COLOR(warning, "The split behind the best, and the flame meter while it warns")
    VKM_F(mark, "Stood over each lamp still to light")
VKM_REFLECT_END()
