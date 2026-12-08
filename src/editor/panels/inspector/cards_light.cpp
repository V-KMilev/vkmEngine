#include "panels/inspector/cards.h"
#include "panels/inspector/component_cards.h"

#include <cstdint>

#include <glm/glm.hpp>
#include <imgui.h>

#include "ecs/component/light/irradiance_volume.h"
#include "ecs/component/light/light.h"
#include "ecs/component/light/reflection_probe.h"
#include "ecs/settings/environment.h"
#include "ui/widgets/cards.h"
#include "entity_labels.h"
#include "ecs/scene.h"

namespace Vkm::Engine {

CardInfo cardInfo(Tag<Light>) {
    return {"Light", AddSection::Light, "A sun, a lamp or a spot", EditorIcon::LightPoint};
}

Light addedValue(Tag<Light>) {
    return generateLight(LightType::Point);
}

void drawCard(Rows<Light>& c, CardContext& card) {
    const Light& light = c.value();
    const bool   sun   = light.type == LightType::Directional;
    // SkySystem sets the rotation, color and intensity of the key light.
    const bool sky = card.scene().environment().sky.procedural && findKeyLight(card.scene()) == card.id;
    if (sky) cardNote(Note::Info, "World > Procedural Sky sets its turn, color and intensity.");

    c.row<&Light::type>();
    ImGui::BeginDisabled(sky);
    c.row<&Light::color>();
    c.row<&Light::intensity>();
    ImGui::EndDisabled();
    if (!sun) c.row<&Light::radius>("%.1f m");
    if (light.type == LightType::Spot) {
        c.angle<&Light::innerConeAngle>();
        c.angle<&Light::outerConeAngle>();
    }
    c.row<&Light::shadows>();
    const bool casts = light.shadows != LightShadows::None;
    c.more([&] {
        if (casts && sun)  c.row<&Light::shadowDistance>("%.1f m");
        if (casts && !sun) c.row<&Light::shadowPriority>();
        // Also for a light without shadows, because the size of the source sets the size of the highlight too.
        if (sun) c.angle<&Light::sourceRadius>("%.2f deg");
        else     c.row<&Light::sourceRadius>("%.3f m");
        if (!sun) c.slider<&Light::flicker>();
        c.row<&Light::inCaptures>();
    });
}

CardInfo cardInfo(Tag<ReflectionProbe>) {
    return {"Reflection Probe", AddSection::Light, "What shiny things nearby reflect", EditorIcon::Probe};
}

void drawCard(Rows<ReflectionProbe>& c, CardContext&) {
    c.row<&ReflectionProbe::halfExtents>("%.1f m");
    c.slider<&ReflectionProbe::falloff>();
}

CardInfo cardInfo(Tag<IrradianceVolume>) {
    const char* hint = "Baked bounce light for the space in its box";
    return {"Irradiance Volume", AddSection::Light, hint, EditorIcon::Volume};
}

void drawCard(Rows<IrradianceVolume>& c, CardContext& card) {
    const IrradianceVolume& v = c.value();
    c.row<&IrradianceVolume::halfExtents>("%.1f m");
    c.row<&IrradianceVolume::resolutionX>();
    c.row<&IrradianceVolume::resolutionY>();
    c.row<&IrradianceVolume::resolutionZ>();
    c.row<&IrradianceVolume::intensity>();
    c.row<&IrradianceVolume::blendDistance>("%.2f m");

    ImGui::Spacing();
    // The bake uses the clamped grid, and captures the six faces of a cube around each probe.
    const glm::uvec3 grid  = IrradianceVolume::clampedResolution(v);
    const uint32_t   count = grid.x * grid.y * grid.z;
    ImGui::TextDisabled("%u probes, %u scene captures.", count, count * 6u);
    if (grid != glm::uvec3(v.resolutionX, v.resolutionY, v.resolutionZ)) {
        const uint32_t most = IrradianceVolume::MAX_PROBES;
        cardNote(Note::Info, "Baked as %u x %u x %u: at most %u probes.", grid.x, grid.y, grid.z, most);
    }

    const EntityId lit = findIrradianceVolume(card.scene());
    if (lit && lit != card.id) {
        cardNote(Note::Warning, "Not the scene's volume: '%s' is baked.", entityName(card.scene(), lit).buf);
    }
}

VKM_COMPONENT_CARD(Light)
VKM_COMPONENT_CARD(ReflectionProbe)
VKM_COMPONENT_CARD(IrradianceVolume)

} // namespace Vkm::Engine
