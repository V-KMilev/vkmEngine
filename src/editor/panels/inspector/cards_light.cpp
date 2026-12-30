#include "panels/inspector/cards.h"
#include "panels/inspector/component_cards.h"

#include <algorithm>
#include <cstdint>

#include <glm/glm.hpp>
#include <imgui.h>

#include "base/math/aabb.h"
#include "core/frame/visibility.h"
#include "ecs/component/light/irradiance_volume.h"
#include "ecs/component/light/light.h"
#include "ecs/component/light/reflection_probe.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/settings/environment.h"
#include "ui/widgets/cards.h"
#include "entity_labels.h"
#include "ecs/scene.h"

namespace Vkm::Engine {

namespace {

void noteMovable(const CardContext& card, const glm::vec3& halfExtents) {
    if (!card.ec.frame.visibility) return;
    const glm::vec3 center = HierarchyOperations::computeWorldMatrix(card.scene(), card.id)[3];
    const size_t movable   = card.ec.frame.visibility->objects.leftOutIn({center - halfExtents, center + halfExtents});
    if (movable == 0) return;
    cardNote(Note::Info, "It leaves out what may move: %zu of the meshes in its box. For a wall, a floor or furniture, turn Movable off (Mesh > More).", movable);
}

} // namespace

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
        if (!sun) c.row<&Light::flicker>();
        c.row<&Light::inCaptures>();
    });
}

CardInfo cardInfo(Tag<ReflectionProbe>) {
    return {"Reflection Probe", AddSection::Light, "What shiny things nearby reflect", EditorIcon::Probe};
}

void drawCard(Rows<ReflectionProbe>& c, CardContext& card) {
    c.row<&ReflectionProbe::halfExtents>("%.1f m");
    c.row<&ReflectionProbe::falloff>();
    noteMovable(card, c.value().halfExtents);
}

CardInfo cardInfo(Tag<IrradianceVolume>) {
    const char* hint = "Baked bounce light for the space in its box";
    return {"Irradiance Volume", AddSection::Light, hint, EditorIcon::Volume};
}

void drawCard(Rows<IrradianceVolume>& c, CardContext& card) {
    const IrradianceVolume& v = c.value();
    c.row<&IrradianceVolume::halfExtents>("%.1f m");
    c.row<&IrradianceVolume::spacing>("%.2f m");
    c.row<&IrradianceVolume::blendDistance>("%.2f m");

    ImGui::Spacing();
    // The bake captures the six faces of a cube around each probe.
    const glm::uvec3 grid  = IrradianceVolume::clampedResolution(v);
    const uint32_t   count = grid.x * grid.y * grid.z;
    ImGui::TextDisabled("%u x %u x %u: %u probes, %u scene captures.", grid.x, grid.y, grid.z, count, count * 6u);
    if (glm::vec3(grid) != IrradianceVolume::unclampedResolution(v)) {
        const glm::vec3 apart  = 2.0f * v.halfExtents / glm::vec3(grid);
        const float     widest = std::max({apart.x, apart.y, apart.z});
        cardNote(
            Note::Info,
            "Its probes stand up to %.2f m apart: at most %u, and %u along an axis.",
            static_cast<double>(widest),
            IrradianceVolume::MAX_PROBES,
            IrradianceVolume::MAX_RESOLUTION
        );
    }
    noteMovable(card, v.halfExtents);

    const EntityId lit = findIrradianceVolume(card.scene());
    if (lit && lit != card.id) {
        cardNote(Note::Warning, "Not the scene's volume: '%s' is baked.", entityName(card.scene(), lit).buf);
    }
}

VKM_COMPONENT_CARD(Light)
VKM_COMPONENT_CARD(ReflectionProbe)
VKM_COMPONENT_CARD(IrradianceVolume)

} // namespace Vkm::Engine
