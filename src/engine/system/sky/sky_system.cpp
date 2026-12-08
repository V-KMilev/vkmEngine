#include "system/sky/sky_system.h"

#include <algorithm>

#include <glm/gtc/quaternion.hpp>

#include "base/math/rotation.h"
#include "base/profiler.h"
#include "ecs/scene.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/light/light.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/settings/environment.h"
#include "system/sky/atmosphere.h"

namespace Vkm::Engine {

void SkySystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("SkySystem");

    const Environment& env = ctx.scene.environment();
    if (!env.sky.procedural) return;

    const EntityId key = findKeyLight(ctx.scene);
    if (!key) return;

    // The light switches at the horizon. A blend would shine from where neither the sun nor the moon is.
    constexpr float FADE = NightSkySettings::TWILIGHT_DEGREES;
    const float sunUp    = std::clamp(env.sky.sunElevation / FADE, 0.0f, 1.0f);
    const float moonUp   = std::clamp(-env.sky.sunElevation / FADE, 0.0f, 1.0f);
    const bool  moonOwns = sunUp <= 0.0f;

    const SkyAngles angles = moonOwns ? env.moonAngles() : env.sunAngles();

    // A light shines away from its source, and the angles point toward it.
    const glm::vec3 euler(glm::radians(-angles.elevation), glm::radians(angles.azimuth), 0.0f);
    const glm::quat rotation = glm::quat(euler);

    const glm::vec3 color     = moonOwns ? env.night.moonlightColor : Atmosphere::sunlight(env.sky);
    const float     intensity = moonOwns
        ? env.night.moonlightIntensity * moonUp
        : env.sky.lightIntensity * sunUp;

    // The rotation is in world space and a Transform is local. The parent's WorldTransform is still that of the last frame.
    const Hierarchy* link = ctx.scene.tryGet<Hierarchy>(key);
    const EntityId parent = link ? link->parent() : EntityId{};
    const glm::quat parentWorld = parent
        ? Math::worldRotationOf(HierarchyOperations::computeWorldMatrix(ctx.scene, parent))
        : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);

    Transform& transform = ctx.scene.get<Transform>(key);
    Light& light = ctx.scene.get<Light>(key);
    transform.rotation = glm::inverse(parentWorld) * rotation;
    light.color        = color;
    light.intensity    = intensity;
}

} // namespace Vkm::Engine
