#pragma once

#include <cstdint>

#include "net/replication/count_watch.h"
#include "system/script/behavior_api.h"

namespace Paintball {

namespace Engine = Vkm::Engine;

/**
 * @brief The pod box's state, on its root.
 *
 * The server writes it, and every end shows it.
 */
struct Pickup {
    double   ready = 0.0;
    uint32_t taken = 0;
};

/**
 * @brief A box of pods in the open: a player who walks into its Zone, a trigger, has their pods filled, and the box is empty for `refill` seconds.
 *
 * The server gives the pods. Every end shows its Pods while it is ready, and hears them taken.
 */
class PodBox : public Engine::Behavior<PodBox> {
    public:
        void onStart() override;
        void onUpdate(float dt) override;

    public:
        float                                    refill = 20.0f;
        Engine::AssetRef<Engine::AudioClipAsset> taken;

    private:
        Engine::EntityId   m_pods;
        Engine::CountWatch m_taken;
};

} // namespace Paintball

VKM_REFLECT_BEGIN(::Paintball::Pickup)
    VKM_F(ready, "The world time from which it gives pods again")
    VKM_F(taken, "Times a player took them")
VKM_REFLECT_END()

VKM_BEHAVIOR(::Paintball::PodBox)
    VKM_F(refill, 1.0f, 300.0f, "Seconds until it gives pods again")
    VKM_F(taken, "A player takes the pods")
VKM_REFLECT_END()
