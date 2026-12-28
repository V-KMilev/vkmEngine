#include "system/camera/follow_camera_system.h"

#include <cstdint>
#include <optional>

#include <glm/glm.hpp>

#include "vkm_physics/tolerance.h"

#include "base/math/axes.h"
#include "base/math/damp.h"
#include "base/math/rotation.h"
#include "base/profiler.h"
#include "core/clock.h"
#include "core/cursor_asks.h"
#include "core/frame_context.h"
#include "core/player_settings.h"
#include "core/host_chrome.h"
#include "core/input_map.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/follow_camera.h"
#include "ecs/component/scene/transform.h"
#include "system/physics/query.h"

namespace Vkm::Engine {

namespace {

glm::vec2 turnOf(const FrameContext& ctx, const FollowCamera& follow, const Camera& lens) {
    const bool lookControl = ctx.cursor.shown() == Platform::CursorMode::Disabled;
    const bool held        = !follow.lookAction.empty() && ctx.input.held(follow.lookAction);
    const PlayerSettings& chosen = ctx.player.settings();
    const float speed = follow.sensitivity * lens.zoom * chosen.mouseSensitivity;
    const glm::vec2 upward(1.0f, chosen.invertY ? -1.0f : 1.0f);
    return lookControl || held ? ctx.input.pointerDelta() * upward * speed : glm::vec2(0.0f);
}

// Writes the rotation only when it changes, or it would drift by rounding.
void orbit(glm::quat& rotation, const FollowCamera& follow, const glm::vec2& turn) {
    float yaw   = 0.0f;
    float pitch = 0.0f;
    Math::toYawPitch(Math::computeForward(rotation), yaw, pitch);
    const float turned = glm::clamp(pitch - turn.y, follow.minPitch, follow.maxPitch);
    if (turn.x != 0.0f || turned != pitch) rotation = Math::fromYawPitch(yaw - turn.x, turned);
}

// From the point it orbits, out to the camera.
struct Boom {
    glm::vec3 pivot{0.0f};
    glm::vec3 back{0.0f};     ///< Of length 1.
    float     radius = 0.0f;  ///< The camera's near plane's.
};

// A crate or a player passing behind it would make the view jump.
QueryFilter sceneryFor(const FollowCamera& follow) {
    QueryFilter scenery;
    scenery.ignore     = follow.target;
    scenery.hitDynamic = false;
    return scenery;
}

float clearDistance(Scene& scene, const FollowCamera& follow, const Boom& boom) {
    const std::optional<RayHit> stopped = spherecast(scene, boom.pivot, boom.radius, boom.back, follow.distance, sceneryFor(follow));
    return stopped ? stopped->distance : follow.distance;
}

// Physics::MAX_SINK narrower than the camera, so that a wall it rests against is not met.
bool wayIsClear(Scene& scene, const FollowCamera& follow, const Boom& boom, const glm::vec3& from, const glm::vec3& to) {
    const glm::vec3 way = to - from;
    const float length = glm::length(way);
    const bool moved = length > Physics::CONTACT_TOLERANCE;
    const glm::vec3 along = moved ? way : boom.back;
    const float reach = moved ? length : Physics::CONTACT_TOLERANCE;
    return !spherecast(scene, from, boom.radius - Physics::MAX_SINK, along, reach, sceneryFor(follow));
}

// It starts from rest and settles on @p nearest without passing it.
void easeOut(FollowCamera& follow, float nearest, float dt) {
    const Math::Settling<float> now{follow.pulledIn - nearest, follow.pullSpeed};
    const Math::Settling<float> left = Math::settled(now, FollowCameraSystem::RETURN_RATE, dt);
    follow.pullSpeed = left.gap > 0.0f ? left.speed : 0.0f;
    follow.pulledIn  = nearest + glm::max(left.gap, 0.0f);
}

// How far out along the boom the camera stands: in at once when its way from @p stood meets something, after HOLD_TIME when something only stands between it and its target, and out from rest.
float standOff(Scene& scene, FollowCamera& follow, const Boom& boom, const glm::vec3* stood, float dt) {
    const float clear    = clearDistance(scene, follow, boom);
    const float standing = follow.distance - follow.pulledIn;
    if (clear >= standing) {
        follow.blockedFor = 0.0f;
        easeOut(follow, follow.distance - clear, dt);
        return follow.distance - follow.pulledIn;
    }

    follow.pullSpeed = 0.0f;
    const glm::vec3 held = boom.pivot + boom.back * standing;
    const bool holding   = stood && follow.blockedFor < FollowCameraSystem::HOLD_TIME;
    if (holding && wayIsClear(scene, follow, boom, *stood, held)) {
        follow.blockedFor += dt;
        return standing;
    }
    follow.blockedFor = 0.0f;
    follow.pulledIn   = follow.distance - clear;
    return clear;
}

// The body that carries its target, when the camera is to look the way that was put: as it starts to follow one, and after a teleport of it. Null otherwise.
const Rigidbody* newlyPutCarrier(const Scene& scene, FollowCamera& follow) {
    const EntityId carrier = HierarchyOperations::findInSelfOrAncestors<Rigidbody>(scene, follow.target);
    const Rigidbody* body  = scene.tryGet<Rigidbody>(carrier);
    const uint8_t count    = body ? body->teleports : uint8_t{0};
    // A count that falls is a prediction the server took back.
    const auto putSince = [count](uint8_t then) { return static_cast<int8_t>(count - then) > 0; };
    if (carrier == follow.carrier) {
        const bool isNew = putSince(follow.teleports);
        follow.teleports = count;
        return isNew ? body : nullptr;
    }

    // A body given in place of another keeps the look, as from a vehicle back to its driver, who was put somewhere long ago. In place of one that is gone, as at a respawn, it is followed anew, unless it is that driver.
    const bool gone  = follow.carrier && !scene.isAlive(follow.carrier);
    const bool back  = carrier && carrier == follow.before && !putSince(follow.putBefore);
    const bool isNew = !follow.following || (gone && !back);
    follow.before    = std::exchange(follow.carrier, carrier);
    follow.putBefore = std::exchange(follow.teleports, count);
    return isNew ? body : nullptr;
}

// Nothing eases from where the target was.
void cut(FollowCamera& follow, glm::quat& rotation, const Rigidbody& carrier) {
    follow.pulledIn   = 0.0f;
    follow.pullSpeed  = 0.0f;
    follow.blockedFor = 0.0f;
    follow.glideLeft  = 0.0f;
    if (!carrier.teleportFacing) return;
    float yaw   = 0.0f;
    float pitch = 0.0f;
    Math::toYawPitch(Math::computeForward(*carrier.teleportFacing), yaw, pitch);
    rotation = Math::fromYawPitch(yaw, pitch);
}

float viewAspect(const FrameContext& ctx) {
    const HostChrome::ViewportRect view = ctx.chrome.viewportIn(ctx.window.get());
    return view.height > 0 ? static_cast<float>(view.width) / static_cast<float>(view.height) : 0.0f;
}

// The glide's share done, eased in and out.
float glided(const FollowCamera& follow) {
    const float share = follow.glide > 0.0f ? 1.0f - follow.glideLeft / follow.glide : 1.0f;
    return glm::smoothstep(0.0f, 1.0f, share);
}

// Whether something keeps @p eye nearer to the middle of the character than that is wide.
bool isTooNear(const Scene& scene, const FollowCamera& follow, const glm::vec3& eye) {
    const Collider* shape = scene.tryGet<Collider>(follow.carrier);
    if (follow.pulledIn <= 0.0f || !shape || !scene.has<CharacterController>(follow.carrier)) return false;
    const Physics::AABB box = colliderLocalBounds(scene, follow.carrier, *shape);
    const float width       = box.max.x - box.min.x;
    const glm::mat4 toBody  = HierarchyOperations::spaceOf(scene, follow.carrier).fromWorld;
    glm::vec3 fromMiddle = glm::vec3(toBody * glm::vec4(eye, 1.0f)) - 0.5f * (box.min + box.max);
    // The middle of an upright body is a line as long as it is higher than wide.
    const float along = glm::max(0.5f * (box.max.y - box.min.y - width), 0.0f);
    fromMiddle.y -= glm::clamp(fromMiddle.y, -along, along);
    // It is shown again a little farther out than it was hidden, or it could flicker beside a wall.
    return glm::length(fromMiddle) < width * (follow.tooNear ? FollowCameraSystem::SHOWN_AGAIN : 1.0f);
}

void place(FrameContext& ctx, FollowCamera& follow, const Camera& lens, Transform& pose) {
    Scene& scene = ctx.scene;
    if (!scene.has<Transform>(follow.target)) {
        follow.following = false;
        follow.tooNear   = false;
        return;
    }
    const Rigidbody* put = newlyPutCarrier(scene, follow);
    if (put) cut(follow, pose.rotation, *put);

    const float dt = ctx.clock.deltaTime();
    glm::vec3 origin(HierarchyOperations::computeWorldMatrix(scene, follow.target)[3]);
    const CharacterController* walker = scene.tryGet<CharacterController>(follow.carrier);
    if (walker) origin += walker->glideAfter(ctx.window ? ctx.clock.secondsPastTick() : 0.0f).gap;

    orbit(pose.rotation, follow, turnOf(ctx, follow, lens));
    const Boom boom{
        origin + Math::WORLD_UP * follow.height,
        -Math::computeForward(pose.rotation),
        Camera::nearPlaneRadius(lens, viewAspect(ctx), ctx.player.settings().fieldOfView),
    };

    // Only a camera that stood on its boom in the last frame has a way of its own to hold.
    const bool settled = follow.following && !put && follow.glideLeft <= 0.0f;
    if (!follow.following) {
        follow.following = true;
        follow.glideLeft = follow.glide;
        follow.glideFrom = pose.position;
    }
    const glm::vec3 behind = boom.pivot + boom.back * standOff(scene, follow, boom, settled ? &pose.position : nullptr, dt);

    follow.glideLeft = glm::max(follow.glideLeft - dt, 0.0f);
    const glm::vec3 gliding = glm::mix(follow.glideFrom, behind, glided(follow));
    // A glide that would pass into a wall cuts instead, so no frame looks through one.
    if (follow.glideLeft > 0.0f && !wayIsClear(scene, follow, boom, pose.position, gliding)) follow.glideLeft = 0.0f;
    pose.position = follow.glideLeft > 0.0f ? gliding : behind;
    follow.tooNear = isTooNear(scene, follow, pose.position);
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
