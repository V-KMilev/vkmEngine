#include "lamp.h"

#include <algorithm>

#include "core/frame/bench_events.h"
#include "ecs/component/light/light.h"

#include "town.h"

using namespace Vkm::Engine;

namespace Town {

void Lamp::onStart() {
    // The bench's "lit" view times the level at its heaviest, every flame burning; the round counts none of them.
    subscribe([this](const BenchViewEvent& view) {
        if (view.view == "lit" && !lit()) burn();
    });
}

void Lamp::light() {
    if (lit()) return;
    burn();
    events().emit(LampLit{entity()});
}

void Lamp::burn() {
    m_lit = true;
    if (Light* bulb = tryGet<Light>(findPartWith<Light>())) {
        m_full          = bulb->intensity;
        bulb->intensity = 0.0f;
    }
    if (kind == LampKind::Lamp) setHidden(findPart("Bulb"), true);
    setHidden(findPart("Lit"), false);
}

void Lamp::onUpdate(float dt) {
    if (m_full <= 0.0f || m_age > fade) return;
    m_age += dt;
    if (Light* bulb = tryGet<Light>(findPartWith<Light>())) {
        bulb->intensity = m_full * (fade > 0.0f ? std::min(m_age / fade, 1.0f) : 1.0f);
    }
}

} // namespace Town
