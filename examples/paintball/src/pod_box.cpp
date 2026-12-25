#include "pod_box.h"

#include "marker.h"
#include "paint.h"

using namespace Vkm::Engine;

namespace Paintball {

void PodBox::onStart() {
    m_pods = findPart("Pods");
    // The Zone is a body of its own, so the box hears it through the event: while a player stands in it too, as the box fills again.
    subscribe([this, zone = findPart("Zone")](const TriggerEvent& touch) {
        // Asked at each touch: hosting or joining from the menu keeps this world.
        if (!isAuthority()) return;
        Pickup& pickup = getOrAdd<Pickup>();
        Ammo* ammo = tryGet<Ammo>(touch.other);
        const Player* them = tryGet<Player>(touch.other);
        const Marker* marker = findBehavior<Marker>(touch.other);
        const double now = worldTime();
        if (touch.trigger != zone || touch.phase == ContactPhase::Ended || !ammo || !them || !marker) return;
        if (them->state == PlayerState::Out || ammo->pods >= marker->podsHold || now < pickup.ready) return;
        ammo->pods   = marker->podsHold;
        pickup.ready = now + refill;
        ++pickup.taken;
    });
}

void PodBox::onUpdate(float) {
    // Not in onStart, which runs offline behind the main menu: to an end that joins from there, the server's count would be news.
    if (isAuthority()) getOrAdd<Pickup>();
    const Pickup* pickup = tryGet<Pickup>();
    if (!pickup) return;
    if (m_taken.rise(pickup->taken) > 0) playSound(taken);
    setHidden(m_pods, worldTime() < pickup->ready);
}

} // namespace Paintball
