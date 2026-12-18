#include "lamp.h"

#include <algorithm>

#include "town.h"

using namespace Vkm::Engine;

namespace Town {

void Lamp::light() {
    if (m_lit) return;
    m_lit = true;
    if (Light* bulb = scene().tryGet<Light>(findPartWith<Light>())) {
        m_full          = bulb->intensity;
        bulb->intensity = 0.0f;
    }
    setHidden(scene(), findPart("Bulb"), true);
    setHidden(scene(), findPart("Lit"), false);
    events().emit(LampLit{entity()});
}

void Lamp::onUpdate(float dt) {
    if (!m_lit || m_age > fade) return;
    m_age += dt;
    if (Light* bulb = scene().tryGet<Light>(findPartWith<Light>())) {
        bulb->intensity = m_full * (fade > 0.0f ? std::min(m_age / fade, 1.0f) : 1.0f);
    }
}

} // namespace Town
