#pragma once

#include "system/script/behavior_api.h"

namespace Town {

namespace Engine = Vkm::Engine;

/**
 * @brief The harbor's wind: a gust every `every` seconds from `first` on, heard rising `warning` seconds before it blows for `length`.
 *
 * A gust takes `cost` seconds from a flame in the open. A flame with a body within `shelter` meters of it toward the wind is in the lee, and loses nothing. Its entity's AudioSource is the gust, which it plays as each warning starts.
 */
class Wind : public Engine::Behavior<Wind> {
    public:
        void onUpdate(float dt) override;

        /// Whether a gust is on its way or blowing: from its warning to its end.
        bool warned() const { return phase() >= 0.0f && phase() < warning + length; }

        /// Whether a gust blows now.
        bool blowing() const { return phase() >= warning && phase() < warning + length; }

        /// The way the wind blows, level, of length 1; none for a wind from straight above.
        glm::vec3 toward() const;

    public:
        float     first   = 8.0f;
        float     every   = 15.0f;
        float     warning = 1.5f;
        float     length  = 2.0f;
        float     cost    = 4.0f;
        float     shelter = 4.0f;
        glm::vec3 from    = glm::vec3(0.0f, 0.0f, 1.0f);

    private:
        /// Seconds into the gust's cycle now: its warning starts at 0, and it blows from `warning` to `warning + length`.
        float phase() const;

        /// The same once the level has been seen for @p seen seconds; -1 before the first warning.
        float phaseAt(float seen) const;
};

} // namespace Town

VKM_BEHAVIOR(::Town::Wind)
    VKM_F(first, 0.0f, 120.0f, "Seconds into the level that the first gust blows")
    VKM_F(every, 1.0f, 120.0f, "Seconds from one gust to the next")
    VKM_F(warning, 0.0f, 10.0f, "Seconds that a gust is heard rising before it blows")
    VKM_F(length, 0.0f, 10.0f, "Seconds a gust blows")
    VKM_F(cost, 0.0f, 30.0f, "Seconds of flame a gust takes in the open")
    VKM_F(shelter, 0.0f, 20.0f, "How near a body toward the wind gives the lee, meters")
    VKM_F(from, "Where the wind comes from, as a direction; its height is not used")
VKM_REFLECT_END()
