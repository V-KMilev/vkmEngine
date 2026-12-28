#define VKM_LOG_CATEGORY "SCRIPT"

#include "system/script/behavior_base.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <deque>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "vkm_log/logger.h"

#include "base/math/axes.h"
#include "base/math/random.h"
#include "base/math/rotation.h"
#include "base/pool_thread.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame/body_pose.h"
#include "core/frame/water/water_data.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/effect/decal.h"
#include "ecs/component/net/net_local.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/component/ui/ui_text_field.h"
#include "ecs/hierarchy_operations.h"
#include "io/scene/prefab.h"
#include "net/net_role.h"
#include "resource/resource_manager.h"
#include "system/audio/audio_events.h"
#include "system/physics/push.h"
#include "system/physics/teleport.h"
#include "system/script/behaviors.h"
#include "system/weather/weather_sample.h"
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
    return findLowestSlot<ScriptComponent>(scene, [&](EntityId, const ScriptComponent& script) {
        return namedOn(script, typeName) != nullptr;
    });
}

void appendNamed(Scene& scene, std::string_view typeName, NamedBehaviors& list) {
    const size_t from = list.size();
    scene.forEach<ScriptComponent>([&](EntityId entity, ScriptComponent& script) {
        BehaviorBase* behavior = namedOn(script, typeName);
        if (behavior) list.emplace_back(entity, behavior);
    });
    // The storage's order can differ between two machines in one session.
    const auto bySlot = [](const auto& a, const auto& b) { return a.first.slot() < b.first.slot(); };
    std::sort(list.begin() + static_cast<std::ptrdiff_t>(from), list.end(), bySlot);
}

} // namespace Detail

namespace {

void sendSound(FrameContext& frame, PlaySoundEvent request, float spread) {
    if (!frame.resources.isAlive(request.clip)) return;
    request.vary(spread);
    frame.events.emit(request);
}

// The names that behaviors asked for and nothing had. The session carries them, so the next one warns again.
struct MissingNames {
    std::set<std::string> warned;
};

// Warn once a session that nothing has the name @p asker looks for.
void warnMissing(
    TypeValues& session,
    const std::string& asker,
    std::string_view name,
    const std::string& where
) {
    const std::string missing = asker + " finds nothing called '" + std::string(name) + "'";
    if (!session.value<MissingNames>().warned.insert(missing).second) return;
    LOG_WARNING("%s %s; it asks for the whole name, as the Hierarchy shows it", missing.c_str(), where.c_str());
}

// End the hook that would make @p made under a parent that is gone, before anything is made.
void requireParent(const Scene& scene, EntityId parent, std::string_view made) {
    if (!parent || scene.isAlive(parent)) return;
    throw std::runtime_error(
        described(scene, parent) + " cannot be the parent of '" + std::string(made) + "'; where it may be gone, ask scene().isAlive() first"
    );
}

// What keepNewest() kept in a scene, by prefab, oldest first.
struct KeptNewest {
    std::unordered_map<std::string, std::deque<EntityId>> byPrefab;
};

} // namespace

void BehaviorBase::throwLacking(EntityId other, const char* component) const {
    throw std::runtime_error(
        described(frame().scene, other) + " has no " + component + "; where there may be none, ask with tryGet()"
    );
}

void BehaviorBase::throwHaving(const char* component) const {
    throw std::runtime_error(
        described(frame().scene, m_entity) + " already has its " + component + "; where it may, use getOrAdd()"
    );
}

glm::vec3 BehaviorBase::worldPosition(EntityId other) const {
    const Scene& world = frame().scene;
    if (!world.tryGet<Transform>(other)) return glm::vec3(0.0f);
    return glm::vec3(HierarchyOperations::computeWorldMatrix(world, other)[3]);
}

glm::quat BehaviorBase::worldRotation(EntityId other) const {
    const Transform* at = frame().scene.tryGet<Transform>(other);
    return at ? worldPoseOf(frame().scene, other, *at).rotation : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
}

EntityId BehaviorBase::findPart(EntityId root, std::string_view name) const {
    const Scene& world   = frame().scene;
    const EntityId found = HierarchyOperations::findNamed(world, root, name);
    if (!found && world.isAlive(root)) {
        warnMissing(frame().carried, typeName(), name, "at or below " + described(world, root));
    }
    return found;
}

std::optional<RayHit> BehaviorBase::cast(
    const glm::vec3& from,
    const glm::vec3& direction,
    float distance,
    QueryFilter filter
) const {
    if (!filter.ignore) filter.ignore = m_entity;
    return raycast(frame().scene, from, direction, distance, filter);
}

void BehaviorBase::overlapSphere(
    const glm::vec3& center,
    float radius,
    std::vector<EntityId>& found,
    QueryFilter filter
) const {
    if (!filter.ignore) filter.ignore = m_entity;
    Vkm::Engine::overlapSphere(frame().scene, center, radius, found, filter);
}

WaterSample BehaviorBase::waterAt(const glm::vec3& point) const {
    const WaterData* water = frame().scene.findState<WaterData>();
    return water ? water->at(point) : WaterSample{};
}

WeatherSample BehaviorBase::weatherAt(const glm::vec3& point, QueryFilter filter) const {
    if (!filter.ignore) filter.ignore = m_entity;
    return Vkm::Engine::weatherAt(frame().scene, point, filter);
}

float BehaviorBase::choice(std::string_view name) {
    return frame().player.choice(frame().project, name);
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

uint64_t BehaviorBase::worldTick() const {
    return static_cast<uint64_t>(std::llround(worldTime() / frame().clock.fixedStep()));
}

bool BehaviorBase::isCovered() const {
    return frame().sceneChange.covered();
}

double BehaviorBase::playTime() const {
    return frame().sceneChange.playTime(frame());
}

EntityId BehaviorBase::spawn(std::string_view name, EntityId parent) {
    Scene& world = frame().scene;
    requireParent(world, parent, name);
    const EntityId entity = world.createEntity();
    world.add(entity, makeName(name));
    world.add(entity, NetLocal{});
    if (parent) HierarchyOperations::setParent(world, entity, parent);
    if (isReplaying()) destroy(entity);  // The tick made it when it ran live.
    return entity;
}

EntityId BehaviorBase::instantiate(const PrefabRef& prefab, const Transform& at, EntityId parent) {
    Scene& world = frame().scene;
    requireParent(world, parent, prefab.path);
    const EntityId root = Prefab::instantiate(world, frame().resources, prefab.path, at);
    if (!root) return root;
    world.getOrAdd<NetLocal>(root);
    if (parent) HierarchyOperations::setParent(world, root, parent);
    if (isReplaying()) destroy(root);  // The tick made it when it ran live.
    return root;
}

EntityId BehaviorBase::instantiateShared(const PrefabRef& prefab, const Transform& at) {
    return frame().net.instantiateShared(frame().scene, frame().resources, prefab.path, at);
}

EntityId BehaviorBase::instantiateOn(
    const PrefabRef& prefab,
    EntityId struck,
    const glm::vec3& point,
    const glm::vec3& normal
) {
    Scene& world = frame().scene;
    if (isReplaying() || (struck && !world.isAlive(struck))) return {};
    const Rigidbody* body = world.tryGet<Rigidbody>(struck);
    const bool rides = body && body->motion != Physics::Motion::Static;
    const glm::vec3 into = -glm::normalize(normal);
    Transform at;
    at.position = point;
    at.rotation = Math::lookRotation(into, Math::stableUp(into))
        * glm::angleAxis(Math::Random::range(0.0f, glm::two_pi<float>()), Math::WORLD_FORWARD);
    if (rides) at = HierarchyOperations::localTransformUnder(world, struck, at);
    const EntityId made = instantiate(prefab, at, rides ? struck : EntityId{});
    if (!made || !rides) return made;
    HierarchyOperations::findInSelfOrDescendantsIf(world, made, [&](EntityId part) {
        Decal* decal = world.tryGet<Decal>(part);
        if (decal && decal->landsOn == LandsOn::Scenery) decal->landsOn = LandsOn::Movable;
        return false;
    });
    return made;
}

void BehaviorBase::keepNewest(EntityId made, size_t most) {
    Scene& world = frame().scene;
    const PrefabInstance* instance = world.tryGet<PrefabInstance>(made);
    if (!instance || isReplaying()) return;
    std::deque<EntityId>& kept = world.state<KeptNewest>().byPrefab[instance->source];
    kept.push_back(made);
    // Out of the list at once, so a second call this pass takes the next oldest.
    for (; kept.size() > most; kept.pop_front()) {
        if (world.isAlive(kept.front())) destroy(kept.front());
    }
}

void BehaviorBase::playSoundAt(AudioClipHandle clip, const glm::vec3& at, float volume, float spread) {
    sendSound(frame(), PlaySoundEvent::at(clip, at, volume), spread);
}

void BehaviorBase::playSound(AudioClipHandle clip, float volume, float spread) {
    PlaySoundEvent request = PlaySoundEvent::at(clip, worldPosition(), volume);
    request.from = entity();
    sendSound(frame(), request, spread);
}

void BehaviorBase::playFlatSound(AudioClipHandle clip, float volume, float spread) {
    sendSound(frame(), PlaySoundEvent::flat(clip, volume), spread);
}

void BehaviorBase::destroy(EntityId target) {
    assertOffPool("destroy()");
    m_ctx->pendingDestroy.push_back(target);
}

void BehaviorBase::destroyAfter(EntityId target, float seconds) {
    assertOffPool("destroyAfter()");
    if (isReplaying()) return;  // A second call would start the time again.
    std::vector<TimedDestroy>& timed = m_ctx->timedDestroy;
    const auto held = std::find_if(timed.begin(), timed.end(), [&](const TimedDestroy& entry) {
        return entry.entity == target;
    });
    if (held != timed.end()) held->seconds = seconds;
    else timed.push_back({target, seconds});
}

void BehaviorBase::teleport(EntityId target, const Transform& to) {
    Vkm::Engine::teleport(frame().scene, target, to);
}

void BehaviorBase::push(EntityId target, const glm::vec3& impulse, const glm::vec3& at) {
    Vkm::Engine::push(frame().scene, target, impulse, at);
}

bool BehaviorBase::playAnimation(
    AnimationClipHandle clip,
    float fadeSeconds,
    AnimationEnd end,
    float lasting
) {
    if (isReplaying()) return false;  // The next live tick would change it back.
    Animator* animator = frame().scene.tryGet<Animator>(findPartWith<Animator>());
    const AnimationClipAsset* asset = animator ? frame().resources.tryGet(clip) : nullptr;
    if (!asset) return false;
    Animator::crossFadeTo(*animator, clip, fadeSeconds, end);
    animator->pace = lasting > 0.0f ? std::clamp(asset->duration / lasting, 0.0f, MAX_PLAY_SPEED) : 1.0f;
    return true;
}

bool BehaviorBase::playAnimationThen(AnimationClipHandle clip, AnimationClipHandle next, float fadeSeconds) {
    if (isReplaying()) return false;  // The next live tick would change it back.
    Animator* animator = frame().scene.tryGet<Animator>(findPartWith<Animator>());
    const ResourceManager& resources = frame().resources;
    if (!animator || !resources.isAlive(clip) || !resources.isAlive(next)) return false;
    Animator::crossFadeThen(*animator, clip, next, fadeSeconds);
    animator->pace = 1.0f;
    return true;
}

bool BehaviorBase::playBySpeed(float speed, Stance stance, float fadeSeconds) {
    Animator* animator = frame().scene.tryGet<Animator>(findPartWith<Animator>());
    const SpeedClip* chosen = animator ? Animator::speedClipFor(*animator, speed, stance) : nullptr;
    if (!chosen || !playAnimation(chosen->clip, fadeSeconds)) return false;
    animator->pace = Animator::paceFor(*chosen, speed);
    return true;
}

bool BehaviorBase::overlayPose(AnimationClipHandle clip, float fadeSeconds) {
    if (isReplaying()) return false;  // The next live tick would change it back.
    Animator* animator = frame().scene.tryGet<Animator>(findPartWith<Animator>());
    if (!animator || (clip && !frame().resources.isAlive(clip))) return false;
    Animator::overlay(*animator, clip, fadeSeconds);
    return true;
}

EntityId BehaviorBase::findNamed(std::string_view name) const {
    const EntityId found = Vkm::Engine::findNamed(frame().scene, name);
    if (!found) warnMissing(frame().carried, typeName(), name, "in the scene");
    return found;
}

void BehaviorBase::setText(EntityId part, std::string_view text) {
    Vkm::Engine::setText(frame().scene, part, text);
}

void BehaviorBase::setHidden(EntityId part, bool hidden) {
    Vkm::Engine::setHidden(frame().scene, part, hidden);
}

bool BehaviorBase::isHidden(EntityId part) const {
    return Vkm::Engine::isHidden(frame().scene, part);
}

void BehaviorBase::openMenu(EntityId menu) {
    Vkm::Engine::openMenu(frame().scene, menu);
}

void BehaviorBase::closeMenu(EntityId menu) {
    Vkm::Engine::closeMenu(frame().scene, menu);
}

EntityId BehaviorBase::topMenu() const {
    return Vkm::Engine::topMenu(frame().scene);
}

void BehaviorBase::focusField(EntityId field) {
    Vkm::Engine::focusField(frame().scene, field);
}

void BehaviorBase::loadScene(const std::string& scenePath) {
    frame().sceneChange.load(scenePath, frame().scene.epoch());
}

void BehaviorBase::restartScene() {
    frame().sceneChange.restart(frame().scene.epoch());
}

void BehaviorBase::quit() {
    frame().sceneChange.quit();
}

EntityId BehaviorBase::camera() const {
    return frame().camera.of(frame().scene);
}

void BehaviorBase::setCamera(EntityId lens) {
    Camera& chosen = get<Camera>(lens);
    frame().scene.forEach<Camera>([](EntityId, Camera& each) { each.active = false; });
    chosen.active = true;
}

ScreenView BehaviorBase::screen() const {
    if (!frame().window) return {};
    return ScreenView::of(frame());
}

std::optional<Math::Ray> BehaviorBase::pointerRay() const {
    return screen().rayThrough(frame().input.pointer());
}

} // namespace Vkm::Engine
