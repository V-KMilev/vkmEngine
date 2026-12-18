#include "system/camera/follow_camera_system.h"

#include <optional>

#include <glm/glm.hpp>

#include "base/math/axes.h"
#include "base/math/damp.h"
#include "base/math/rotation.h"
#include "base/profiler.h"
#include "core/clock.h"
#include "core/cursor_asks.h"
#include "core/frame_context.h"
#include "core/host_chrome.h"
#include "core/input_map.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/follow_camera.h"
#include "ecs/component/scene/transform.h"
#include "system/physics/query.h"

namespace Vkm::Engine {

namespace {

glm::vec2 turnOf(const FrameContext& ctx, const FollowCamera& follow) {
    const bool lookControl = ctx.cursor.shown() == Platform::CursorMode::Disabled;
    const bool held        = !follow.lookAction.empty() && ctx.input.held(follow.lookAction);
    return lookControl || held ? ctx.input.pointerDelta() * follow.sensitivity : glm::vec2(0.0f);
}

// Writes the rotation only when it changes, or it would drift by rounding.
void orbit(glm::quat& rotation, const FollowCamera& follow, const glm::vec2& turn) {
    float yaw   = 0.0f;
    float pitch = 0.0f;
    Math::toYawPitch(Math::computeForward(rotation), yaw, pitch);
    const float turned = glm::clamp(pitch - turn.y, follow.minPitch, follow.maxPitch);
    if (turn.x != 0.0f || turned != pitch) rotation = Math::fromYawPitch(yaw - turn.x, turned);
}

float clearDistance(
    Scene& scene,
    const FollowCamera& follow,
    const glm::vec3& pivot,
    const glm::vec3& back,
    float radius
) {
    // A crate or a player passing behind it would make the view jump.
    QueryFilter scenery;
    scenery.ignore     = follow.target;
    scenery.hitDynamic = false;
    const std::optional<RayHit> stopped = spherecast(scene, pivot, radius, back, follow.distance, scenery);
    return stopped ? stopped->distance : follow.distance;
}

float viewAspect(const FrameContext& ctx) {
    const HostChrome::ViewportRect view = ctx.chrome.viewportIn(ctx.window.get());
    return view.height > 0 ? static_cast<float>(view.width) / static_cast<float>(view.height) : 0.0f;
}

void place(FrameContext& ctx, FollowCamera& follow, const Camera& lens, Transform& pose) {
    Scene& scene = ctx.scene;
    if (!scene.has<Transform>(follow.target)) return;
    const glm::vec3 origin(HierarchyOperations::computeWorldMatrix(scene, follow.target)[3]);
    const glm::vec3 pivot = origin + Math::WORLD_UP * follow.height;

    orbit(pose.rotation, follow, turnOf(ctx, follow));
    const glm::vec3 back = -Math::computeForward(pose.rotation);
    const float radius   = Camera::nearPlaneRadius(lens, viewAspect(ctx));
    const float clear    = clearDistance(scene, follow, pivot, back, radius);
    const float easeOut  = 1.0f - Math::damp(FollowCameraSystem::RETURN_RATE, ctx.clock.deltaTime());

    // In at once, so that no frame shows the far side of the wall.
    follow.pulledIn = glm::max(follow.distance - clear, follow.pulledIn * easeOut);
    pose.position   = pivot + back * (follow.distance - follow.pulledIn);
}

} // namespace

void FollowCameraSystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("FollowCameraSystem");
    // The camera stays where the editor's author put it.
    if (ctx.clock.isSimulationStill()) return;
    ctx.scene.forEach<FollowCamera, Camera, Transform>(
        [&](EntityId, FollowCamera& follow, const Camera& lens, Transform& pose) {
            place(ctx, follow, lens, pose);
        }
    );
}

} // namespace Vkm::Engine
