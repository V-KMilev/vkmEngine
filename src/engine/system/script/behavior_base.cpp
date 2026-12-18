#include "system/script/behavior_base.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "base/math/axes.h"
#include "base/math/random.h"
#include "base/math/rotation.h"
#include "core/frame/water/water_data.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "io/scene/prefab.h"
#include "net/net_role.h"
#include "resource/resource_manager.h"
#include "system/audio/audio_events.h"
#include "system/script/behaviors.h"
#include "core/clock.h"

namespace Vkm::Engine {

namespace Detail {

namespace {

BehaviorBase* namedOn(const ScriptComponent& script, std::string_view typeName) {
    for (const std::unique_ptr<BehaviorBase>& behavior : script.behaviors) {
        if (behavior && typeName == behavior->typeName()) return behavior.get();
    }
    return nullptr;
}

} // namespace

BehaviorBase* findBehaviorNamed(Scene& scene, EntityId entity, std::string_view typeName) {
    const ScriptComponent* script = scene.tryGet<ScriptComponent>(entity);
    return script ? namedOn(*script, typeName) : nullptr;
}

EntityId lowestWithBehaviorNamed(Scene& scene, std::string_view typeName) {
    return findLowestSlot<ScriptComponent>(scene, [&](const ScriptComponent& script) {
        return namedOn(script, typeName) != nullptr;
    });
}

std::vector<std::pair<EntityId, BehaviorBase*>> behaviorsNamed(Scene& scene, std::string_view typeName) {
    std::vector<std::pair<EntityId, BehaviorBase*>> carrying;
    scene.forEach<ScriptComponent>([&](EntityId entity, ScriptComponent& script) {
        BehaviorBase* behavior = namedOn(script, typeName);
        if (behavior) carrying.emplace_back(entity, behavior);
    });
    // The storage's order can differ between two machines in one session.
    std::sort(carrying.begin(), carrying.end(), [](const auto& a, const auto& b) {
        return a.first.slot() < b.first.slot();
    });
    return carrying;
}

} // namespace Detail

glm::vec3 BehaviorBase::worldPosition(EntityId other) const {
    const Scene& world = frame().scene;
    if (!world.tryGet<Transform>(other)) return glm::vec3(0.0f);
    return glm::vec3(HierarchyOperations::computeWorldMatrix(world, other)[3]);
}

glm::quat BehaviorBase::worldRotation(EntityId other) const {
    const Scene& world = frame().scene;
    if (!world.tryGet<Transform>(other)) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    return Math::worldRotationOf(HierarchyOperations::computeWorldMatrix(world, other));
}

std::optional<RayHit> BehaviorBase::cast(
    const glm::vec3& from,
    const glm::vec3& direction,
    float distance,
    QueryFilter filter
) const {
    filter.ignore = m_entity;
    return raycast(frame().scene, from, direction, distance, filter);
}

void BehaviorBase::overlapSphere(
    const glm::vec3& center,
    float radius,
    std::vector<EntityId>& found,
    QueryFilter filter
) const {
    filter.ignore = m_entity;
    Vkm::Engine::overlapSphere(frame().scene, center, radius, found, filter);
}

WaterSample BehaviorBase::waterAt(const glm::vec3& point) const {
    const WaterData* water = frame().scene.findState<WaterData>();
    return water ? water->at(point) : WaterSample{};
}

bool BehaviorBase::pressed(std::string_view action) const {
    const InputMap& map = frame().input;
    return m_ctx->ticking ? map.pressed(command(), action) : map.pressed(action);
}

bool BehaviorBase::held(std::string_view action) const {
    const InputMap& map = frame().input;
    return m_ctx->ticking ? map.held(command(), action) : map.held(action);
}

bool BehaviorBase::released(std::string_view action) const {
    const InputMap& map = frame().input;
    return m_ctx->ticking ? map.released(command(), action) : map.released(action);
}

float BehaviorBase::axis(std::string_view action) const {
    const InputMap& map = frame().input;
    return m_ctx->ticking ? map.axis(command(), action) : map.axis(action);
}

glm::vec3 BehaviorBase::alongView(float right, float forward) const {
    const glm::quat& view = command().view;
    glm::vec3 ahead = Math::leveled(Math::computeForward(view));
    if (ahead == glm::vec3(0.0f)) ahead = Math::leveled(Math::computeUp(view));

    const glm::vec3 move   = Math::leveled(Math::computeRight(view)) * right + ahead * forward;
    const float     length = glm::length(move);
    return length > 1.0f ? move / length : move;
}

bool BehaviorBase::isAuthority() const {
    return Vkm::Engine::isAuthority(frame().net.role());
}

double BehaviorBase::worldTime() const {
    return Vkm::Engine::worldTime(frame().net, frame().clock);
}

EntityId BehaviorBase::spawn(std::string_view name, EntityId parent) {
    Scene& world = frame().scene;
    const EntityId entity = world.createEntity();
    world.add(entity, makeName(name));
    if (parent) HierarchyOperations::setParent(world, entity, parent);
    return entity;
}

EntityId BehaviorBase::instantiate(const PrefabRef& prefab, const Transform& at, EntityId parent) {
    Scene& world = frame().scene;
    const EntityId root = Prefab::instantiate(world, frame().resources, prefab.path, at);
    if (!root || !parent) return root;

    HierarchyOperations::setParent(world, root, parent);
    // The root stays where it was asked to be. It has no parent when setParent() refused it.
    if (HierarchyOperations::parentOf(world, root) == parent) {
        const glm::mat4 told = Transform::computeModelMatrix(at);
        world.get<Transform>(root) = HierarchyOperations::localTransformUnder(world, parent, told);
    }
    return root;
}

EntityId BehaviorBase::instantiateShared(const PrefabRef& prefab, const Transform& at) {
    return frame().net.spawn(frame().scene, frame().resources, prefab.path, at);
}

void BehaviorBase::sendSound(
    AudioClipHandle clip,
    const glm::vec3& at,
    float volume,
    float spread,
    EntityId from
) {
    if (!frame().resources.isAlive(clip)) return;
    const float    louder  = spread > 0.0f ? 1.0f + Math::Random::range(-spread, spread) : 1.0f;
    PlaySoundEvent request = PlaySoundEvent::at(clip, at, volume * louder);
    request.from = from;
    if (spread > 0.0f) request.params.pitch = 1.0f + Math::Random::range(-spread, spread);
    frame().events.emit(request);
}

void BehaviorBase::destroyAfter(EntityId target, float seconds) {
    if (isReplaying()) return;  // A second call would start the time again.
    std::vector<TimedDestroy>& timed = m_ctx->timedDestroy;
    const auto held = std::find_if(timed.begin(), timed.end(), [&](const TimedDestroy& entry) {
        return entry.entity == target;
    });
    if (held != timed.end()) held->seconds = seconds;
    else timed.push_back({target, seconds});
}

bool BehaviorBase::playAnimation(AnimationClipHandle clip, float fadeSeconds, AnimationEnd end) {
    if (isReplaying()) return false;  // The next live tick would change it back.
    Animator* animator = frame().scene.tryGet<Animator>(findPartWith<Animator>());
    if (!animator || !frame().resources.isAlive(clip)) return false;
    Animator::crossFadeTo(*animator, clip, fadeSeconds, end);
    return true;
}

bool BehaviorBase::playBySpeed(float speed, float fadeSeconds) {
    const Animator* animator = frame().scene.tryGet<Animator>(findPartWith<Animator>());
    return animator && playAnimation(Animator::clipForSpeed(*animator, speed), fadeSeconds);
}

EntityId BehaviorBase::findNamed(std::string_view name) const {
    return Vkm::Engine::findNamed(frame().scene, name);
}

EntityId BehaviorBase::camera() const {
    return frame().camera.of(frame().scene);
}

ScreenView BehaviorBase::screen() const {
    if (!frame().window) return {};
    return ScreenView::of(frame());
}

std::optional<Math::Ray> BehaviorBase::pointerRay() const {
    return screen().rayThrough(frame().input.pointer());
}

} // namespace Vkm::Engine
