#define VKM_LOG_CATEGORY "PHYSICS"

#include "system/physics/physics_system.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_log/assert.h"

#include "vkm_physics/geometry/rotation.h"
#include "vkm_physics/workers.h"

#include "core/clock.h"
#include "debug/draw/debug_draw.h"
#include "debug/error/engine_error_log.h"
#include "base/profiler.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/joint.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/hierarchy_operations.h"
#include "base/event/event_bus.h"
#include "input/input_command.h"
#include "net/net_session.h"
#include "base/math/axes.h"
#include "base/math/rotation.h"
#include "vkm_platform/threading/thread_pool.h"
#include "core/frame/body_pose.h"
#include "system/physics/physics_events.h"
#include "ecs/component/physics/ragdoll.h"

namespace Vkm::Engine {

namespace {

class PoolWorkers final : public Physics::Workers {
    public:
        PoolWorkers() = default;
        ~PoolWorkers() override = default;

        PoolWorkers(const PoolWorkers& other) = delete;
        PoolWorkers& operator=(const PoolWorkers& other) = delete;

        PoolWorkers(PoolWorkers && other) = delete;
        PoolWorkers& operator=(PoolWorkers && other) = delete;

    public:
        void forEach(size_t count, const Physics::Job& job) override {
            Platform::parallelFor(count, 1, [&](size_t index) { job.run(job.state, index); });
        }
};

float horizontalLengthSq(const glm::vec3& normal) {
    return normal.x * normal.x + normal.z * normal.z;
}

const char* nameOr(const Scene& scene, EntityId id, const char* otherwise) {
    const Name* name = scene.tryGet<Name>(id);
    return name ? name->value : otherwise;
}

void reportLeftOut(
    FaultLatch& latch,
    const Scene& scene,
    EntityId id,
    const char* otherwise,
    Physics::Unfit why
) {
    if (!latch.report()) return;
    reportError(
        "Physics",
        nameOr(scene, id, otherwise),
        std::string(Physics::said(why)) + "; the physics leaves it out"
    );
}

Physics::Joint physicsJointOf(const Joint& joint) {
    Physics::Joint handed;
    handed.type             = joint.type;
    handed.anchor           = joint.anchor;
    handed.connectedAnchor  = joint.connectedAnchor;
    handed.distance         = joint.distance;
    handed.stiffness        = joint.stiffness;
    handed.holdTorque       = joint.holdTorque;
    handed.holdHertz        = joint.holdHertz;
    handed.collideConnected = joint.collideConnected;
    handed.resolvedDistance = joint.resolvedDistance;
    handed.heldRotation     = joint.heldRotation;
    handed.heldResolved     = joint.heldResolved;
    return handed;
}

void measureMove(Rigidbody& rb, const BodyPose& pose, float step) {
    if (!rb.tickPosed || step <= 0.0f) {
        rb.linearVelocity  = glm::vec3(0.0f);
        rb.angularVelocity = glm::vec3(0.0f);
        return;
    }
    rb.linearVelocity  = (pose.position - rb.tickPosition) / step;
    rb.angularVelocity = Physics::rotationBetween(rb.tickRotation, pose.rotation) / step;
}

// Each pair's first touch has the point and the speed of the hit.
void firstTouchesOnly(std::vector<Physics::Touch>& touches) {
    const auto pairOf = [](const Physics::Touch& touch) { return std::pair(touch.a, touch.b); };
    std::stable_sort(touches.begin(), touches.end(), [&](const Physics::Touch& x, const Physics::Touch& y) {
        return pairOf(x) < pairOf(y);
    });
    const auto samePair = [&](const Physics::Touch& x, const Physics::Touch& y) {
        return pairOf(x) == pairOf(y);
    };
    touches.erase(std::unique(touches.begin(), touches.end(), samePair), touches.end());
}

uint64_t groundOf(const Physics::Part& part) {
    switch (part.shape) {
        case Physics::Shape::Box:
        case Physics::Shape::Capsule:    return 0;
        case Physics::Shape::Triangles:  return part.mesh->serial();
        case Physics::Shape::HeightGrid: return part.grid->serial();
    }
    return 0;
}

// Two that exist at once never share one address.
uintptr_t addressOf(const Physics::Part& part) {
    return part.shape == Physics::Shape::Triangles
        ? reinterpret_cast<uintptr_t>(part.mesh)
        : reinterpret_cast<uintptr_t>(part.grid);
}

bool isGround(const Physics::Body& body, const Physics::Part& part) {
    return body.motion != Physics::Motion::Dynamic && groundOf(part) != 0;
}

// What @p box touches, given in the body's space. A terrain's blocks count at any height.
uint64_t groundUnder(const Physics::Part& part, const Physics::AABB& box) {
    const Physics::AABB at = {box.min - part.center, box.max - part.center};
    switch (part.shape) {
        case Physics::Shape::Box:
        case Physics::Shape::Capsule:    return 0;
        case Physics::Shape::Triangles:  return part.mesh->bounds().overlaps(at) ? part.mesh->serial() : 0;
        case Physics::Shape::HeightGrid: return part.grid->serialUnder(at);
    }
    return 0;
}

// In the space of a ground that is at @p position with @p rotation.
Physics::AABB boundsIn(
    const glm::vec3& position,
    const glm::quat& rotation,
    const Physics::Body& body,
    const std::vector<Physics::Part>& parts
) {
    const glm::quat toGround = glm::conjugate(rotation);
    return Physics::transform(
        glm::mat3_cast(toGround * body.rotation),
        toGround * (body.position - position),
        Physics::bodyBounds(parts.data() + body.firstPart, body.partCount)
    );
}

// Place the bodies that their caller moves where one step leaves them, `before` seconds short of the tick's end.
void placeCarried(
    std::vector<Physics::Body>& bodies,
    const std::vector<Physics::Body>& atTickEnd,
    float before
) {
    for (size_t k = 0; k < bodies.size(); ++k) {
        const Physics::Body& end = atTickEnd[k];
        const bool carried = end.motion == Physics::Motion::Kinematic || (
            end.motion == Physics::Motion::Dynamic && !end.simulated
        );
        if (!carried) continue;
        const glm::vec3 spin = end.freezeRotation ? glm::vec3(0.0f) : end.angularVelocity;
        bodies[k].position = end.position - end.linearVelocity * before;
        bodies[k].rotation = Physics::turned(end.rotation, spin, -before);
    }
}

} // namespace

int stepsIn(float tick) {
    int steps = 1;
    while (tick / static_cast<float>(steps) > Physics::MAX_DT) ++steps;
    return steps;
}

Physics::StepParams stepParamsOf(const PhysicsSettings& physics, float tick) {
    const int least = Physics::MIN_SUB_STEPS;
    const int most  = PhysicsSettings::MAX_SUB_STEPS;
    Physics::StepParams params;
    params.gravity  = physics.gravity;
    params.subSteps = std::clamp(physics.subSteps, least, most);
    params.dt       = tick / static_cast<float>(stepsIn(tick));
    return params;
}

Physics::Body stepBodyOf(
    const Scene& scene,
    EntityId id,
    const Rigidbody& rb,
    bool posed,
    std::vector<Physics::Part>& parts
) {
    Physics::Body body = physicsBodyOf(rb);
    body.id = id.slot();
    if (posed) body.motion = Physics::Motion::Kinematic;
    // The controller steers a character that is held to a face.
    const CharacterController* climber = scene.tryGet<CharacterController>(id);
    if (climber && climber->climbing) body.gravityScale = 0.0f;

    // The parts of a disabled collider still count for the body's mass.
    const Collider* collider = scene.tryGet<Collider>(id);
    body.firstPart = static_cast<uint32_t>(parts.size());
    if (collider) {
        for (const ColliderPart& part : collider->parts) parts.push_back(physicsPartOf(scene, id, part));
    }
    body.partCount = static_cast<uint32_t>(parts.size()) - body.firstPart;
    body.trigger   = collider && collider->isTrigger;
    body.collides  = collider && collider->enabled && !posed;
    return body;
}

void PhysicsSystem::fixedUpdate(FrameContext& ctx) {
    PROFILE_SCOPE("PhysicsSystem");

    Scene& scene = ctx.scene;

    // Another world uses the same entity slots. The old world's pairs are dropped without an event, because their ids now name other entities.
    if (scene.epoch() != m_worldEpoch) {
        m_stepper.forget();
        m_touchingLastTick.clear();
        m_groundMet.clear();
        m_woken.clear();
        m_worldEpoch = scene.epoch();
    }

    const bool replaying = ctx.net.isReplaying();
    const bool client    = ctx.net.role() == NetRole::Client;

    // Before the gathering, which reads whether each body sleeps.
    if (replaying) wakeAgain(scene, ctx.net);

    const float tick     = ctx.clock.fixedStep();
    const int stepsATick = stepsIn(tick);

    Physics::StepParams params = stepParamsOf(scene.physics(), tick);
    params.replaying = replaying;
    reportSubSteps(scene.physics(), params.subSteps);

    if (!gatherBodies(scene, ctx.net, params, tick) || !steps(params)) {
        // Whatever touched in the last live tick has ended.
        if (!replaying) reportContacts(scene, ctx.events, {});
        return;
    }

    if (!replaying || scene.storage<Joint>()) indexBodiesBySlot();
    if (!replaying) wakeOnMovedGround(ctx.clock.tick(), ctx.net.replayTicks());
    gatherJoints(scene);

    stepTick(params, stepsATick, client);

    writeback(scene, replaying);

    // After writeback(), which says which bodies sleep.
    if (!replaying) reportContacts(scene, ctx.events, m_tickTouches);

    if (client) leaseContacts(scene, ctx.net);

    drawContacts(ctx);
}

void PhysicsSystem::stepTick(const Physics::StepParams& params, int steps, bool leasing) {
    m_tickTouches.clear();
    m_tickPushes.clear();
    PoolWorkers workers;
    if (steps > 1) m_tickEnd = m_bodies;
    m_carriedOut.clear();
    for (int left = steps - 1; left >= 0; --left) {
        if (steps > 1) placeCarried(m_bodies, m_tickEnd, static_cast<float>(left) * params.dt);
        if (left > 0) m_stepStart = m_bodies;
        m_stepper.step(m_bodies, m_parts, m_joints, params, workers);
        const std::vector<Physics::Touch>& touching = m_stepper.touching();
        m_tickTouches.insert(m_tickTouches.end(), touching.begin(), touching.end());
        if (leasing) {
            for (const Physics::ContactManifold& manifold : m_stepper.manifolds()) {
                m_tickPushes.push_back({manifold.bodyA, manifold.bodyB});
            }
        }
        if (left > 0) parkCarriedOut(params);
    }
    if (steps > 1) firstTouchesOnly(m_tickTouches);
}

bool PhysicsSystem::gatherBodies(
    Scene& scene,
    const NetSession& net,
    const Physics::StepParams& params,
    float tick
) {
    PROFILE_SCOPE("Physics/Gather");
    auto* rbStorage = scene.storage<Rigidbody>();
    if (!rbStorage) {
        m_unfit.endPass();
        return false;
    }

    m_bodies.clear();
    m_parts.clear();
    m_entities.clear();
    m_rigidbodies.clear();
    m_parents.clear();

    markPosedByAnimation(scene, m_posedBone);
    const uint32_t rbCount = static_cast<uint32_t>(rbStorage->size());
    for (uint32_t i = 0; i < rbCount; ++i) {
        gatherBody(scene, net, params, tick, scene.liveAt(rbStorage->keyAt(i)), rbStorage->dataAt(i));
    }

    m_unfit.endPass();
    return !m_bodies.empty();
}

void PhysicsSystem::gatherBody(
    Scene& scene,
    const NetSession& net,
    const Physics::StepParams& params,
    float tick,
    EntityId id,
    Rigidbody& rb
) {
    const Transform* local = scene.tryGet<Transform>(id);
    if (!local) return;

    const bool posed = id.slot() < m_posedBone.size() && m_posedBone[id.slot()];
    const Physics::Motion motion = posed ? Physics::Motion::Kinematic : rb.motion;
    const bool simulated = net.simulates(scene, id);
    const BodyPose pose = worldPoseOf(scene, id, *local);

    // In a replay the pose has already moved, so the live tick's velocity is kept.
    if (motion == Physics::Motion::Kinematic && simulated && !net.isReplaying()) measureMove(rb, pose, tick);
    Physics::Body body = stepBodyOf(scene, id, rb, posed, m_parts);
    body.simulated = simulated;
    body.position  = pose.position;
    body.rotation  = pose.rotation;

    if (const Physics::Unfit why = Physics::unfit(body, m_parts, params); why != Physics::Unfit::None) {
        m_parts.resize(body.firstPart);
        reportLeftOut(m_unfit, scene, id, "a body", why);
        return;
    }

    m_bodies.push_back(body);
    m_entities.push_back(id);
    m_rigidbodies.push_back(&rb);
    m_parents.push_back(pose.parentWorld);
}

void PhysicsSystem::wakeOnMovedGround(uint32_t tick, uint32_t replayTicks) {
    const auto reached = [&](const Woken& woken) { return woken.tick + replayTicks >= tick; };
    m_woken.erase(m_woken.begin(), std::find_if(m_woken.begin(), m_woken.end(), reached));

    m_groundKnown.assign(m_parts.size(), false);
    for (const GroundPart& was : m_groundMet) {
        const uint32_t k = bodyIndexOf(was.body.slot());
        const bool kept  = k != Physics::NO_BODY && m_entities[k] == was.body && was.part < m_bodies[k].partCount;
        const uint32_t p = kept ? m_bodies[k].firstPart + was.part : 0;
        if (!kept || !isGround(m_bodies[k], m_parts[p])) {
            wakeOnGround(&was, nullptr, nullptr, tick);
            continue;
        }
        m_groundKnown[p] = true;
        if (addressOf(m_parts[p]) == was.ground && groundOf(m_parts[p]) == was.serial) continue;
        wakeOnGround(&was, &m_bodies[k], &m_parts[p], tick);
    }

    // A part that the last tick did not have is new ground.
    m_groundMet.clear();
    for (size_t k = 0; k < m_bodies.size(); ++k) {
        const Physics::Body& ground = m_bodies[k];
        for (uint32_t p = 0; p < ground.partCount; ++p) {
            const Physics::Part& part = m_parts[ground.firstPart + p];
            if (!isGround(ground, part)) continue;
            if (!m_groundKnown[ground.firstPart + p]) wakeOnGround(nullptr, &ground, &part, tick);
            m_groundMet.push_back({
                m_entities[k],
                p,
                addressOf(part),
                groundOf(part),
                Physics::bodyBounds(&part, 1),
                ground.position,
                ground.rotation
            });
        }
    }
}

void PhysicsSystem::wakeOnGround(
    const GroundPart* was,
    const Physics::Body* ground,
    const Physics::Part* part,
    uint32_t tick
) {
    for (size_t k = 0; k < m_bodies.size(); ++k) {
        Physics::Body& body = m_bodies[k];
        if (body.motion != Physics::Motion::Dynamic) continue;
        const uint64_t under = part
            ? groundUnder(*part, boundsIn(ground->position, ground->rotation, body, m_parts))
            : 0;
        const bool moved = under == 0
            ? was && was->bounds.overlaps(boundsIn(was->position, was->rotation, body, m_parts))
            : !was || was->ground != addressOf(*part) || under > was->serial;
        if (!moved) continue;
        m_woken.push_back({tick, m_entities[k]});
        if (!body.simulated) continue;
        body.sleeping   = false;
        body.sleepTimer = 0.0f;
    }
}

void PhysicsSystem::wakeAgain(Scene& scene, const NetSession& net) {
    const uint32_t tick = net.commandFor(net.localEntity()).tick;
    for (const Woken& woken : m_woken) {
        if (woken.tick != tick || !net.simulates(scene, woken.body)) continue;
        if (Rigidbody* body = scene.tryGet<Rigidbody>(woken.body)) Rigidbody::wake(*body);
    }
}

void PhysicsSystem::gatherJoints(Scene& scene) {
    PROFILE_SCOPE("Physics/GatherJoints");

    m_joints.clear();
    m_jointOf.clear();

    if (auto* storage = scene.storage<Joint>()) {
        const uint32_t count = static_cast<uint32_t>(storage->size());
        for (uint32_t i = 0; i < count; ++i) {
            gatherJoint(scene, scene.liveAt(storage->keyAt(i)), storage->dataAt(i));
        }
    }
    m_selfJoint.endPass();
    m_unfitJoint.endPass();
}

void PhysicsSystem::indexBodiesBySlot() {
    uint32_t maxSlot = 0;
    for (const EntityId body : m_entities) maxSlot = std::max(maxSlot, body.slot());
    m_bodyIndexBySlot.assign(static_cast<size_t>(maxSlot) + 1, Physics::NO_BODY);
    for (uint32_t i = 0; i < m_entities.size(); ++i) m_bodyIndexBySlot[m_entities[i].slot()] = i;
}

uint32_t PhysicsSystem::bodyIndexOf(uint32_t slot) const {
    return slot < m_bodyIndexBySlot.size() ? m_bodyIndexBySlot[slot] : Physics::NO_BODY;
}

void PhysicsSystem::gatherJoint(Scene& scene, EntityId self, Joint& joint) {
    // The whole id, because another entity may have the slot by now.
    if (!joint.connected || !scene.isAlive(joint.connected)) return;
    if (joint.connected == self) {
        if (m_selfJoint.report()) {
            reportError(
                "Physics",
                nameOr(scene, self, "a joint"),
                "a joint naming its own entity holds nothing"
            );
        }
        return;
    }

    // vkmPhysics keeps the joint's state from tick to tick under this id.
    Physics::Joint handed = physicsJointOf(joint);
    handed.id    = self.slot();
    handed.bodyA = bodyIndexOf(self.slot());
    if (handed.bodyA == Physics::NO_BODY) return;

    handed.bodyB = bodyIndexOf(joint.connected.slot());
    if (handed.bodyB == Physics::NO_BODY) {
        // An entity without a body holds the joint at its point in the world.
        if (!scene.has<Transform>(joint.connected)) return;
        const glm::mat4 world = HierarchyOperations::computeWorldMatrix(scene, joint.connected);
        handed.fixedPosition = glm::vec3(world[3]);
        handed.fixedRotation = Math::worldRotationOf(world);
    }

    if (const Physics::Unfit why = Physics::unfit(handed, m_bodies, m_parts); why != Physics::Unfit::None) {
        reportLeftOut(m_unfitJoint, scene, self, "a joint", why);
        return;
    }
    m_joints.push_back(handed);
    m_jointOf.push_back(&joint);
}

void PhysicsSystem::reportSubSteps(const PhysicsSettings& physics, int held) {
    if (held != physics.subSteps && m_subStepsOutside.report()) {
        std::string said = std::to_string(physics.subSteps) + " sub-steps a step is outside ";
        said += std::to_string(Physics::MIN_SUB_STEPS) + " to ";
        said += std::to_string(PhysicsSettings::MAX_SUB_STEPS) + "; the step runs ";
        said += std::to_string(held);
        reportError("Physics", "the scene's subSteps", said);
    }
    m_subStepsOutside.endPass();
}

bool PhysicsSystem::steps(const Physics::StepParams& params) {
    const Physics::Unfit why = Physics::unfit(params);
    if (why != Physics::Unfit::None && m_unfitStep.report()) {
        reportError("Physics", "the tick", std::string(Physics::said(why)) + "; the physics does not step");
    }
    m_unfitStep.endPass();
    return why == Physics::Unfit::None;
}

void PhysicsSystem::parkCarriedOut(const Physics::StepParams& params) {
    for (size_t k = 0; k < m_bodies.size(); ++k) {
        Physics::Body& body = m_bodies[k];
        const bool moves    = body.motion == Physics::Motion::Dynamic && body.simulated;
        if (!moves || Physics::unfit(body, m_parts, params) == Physics::Unfit::None) continue;
        m_carriedOut.push_back({k, body});
        Physics::Body parked = m_stepStart[k];
        parked.motion          = Physics::Motion::Kinematic;
        parked.linearVelocity  = glm::vec3(0.0f);
        parked.angularVelocity = glm::vec3(0.0f);
        parked.collides        = false;
        body                   = parked;
        m_tickEnd[k]           = parked;
    }
}

void PhysicsSystem::writeback(Scene& scene, bool replaying) {
    PROFILE_SCOPE("Physics/Writeback");

    for (const auto& [k, left] : m_carriedOut) m_bodies[k] = left;
    findSupport();
    for (size_t k = 0; k < m_bodies.size(); ++k) writeBody(scene, k, replaying);

    for (size_t j = 0; j < m_joints.size(); ++j) {
        const Physics::Joint& handed = m_joints[j];
        Joint& joint = *m_jointOf[j];

        joint.resolvedDistance = handed.resolvedDistance;
        joint.heldRotation     = handed.heldRotation;
        joint.heldResolved     = handed.heldResolved;
    }
}

void PhysicsSystem::findSupport() {
    // A surface pushes A along -normal and B along +normal. Triggers have no manifolds.
    m_support.assign(m_bodies.size(), Support{});
    for (const Physics::ContactManifold& manifold : m_stepper.manifolds()) {
        Support& a = m_support[manifold.bodyA];
        Support& b = m_support[manifold.bodyB];
        a.touched = true;
        b.touched = true;
        for (int c = 0; c < manifold.count; ++c) {
            const glm::vec3& normal = manifold.contacts[c].normal;
            if (-normal.y > a.normal.y) {
                a.normal = -normal;
                a.body   = manifold.bodyB;
            }
            if (normal.y > b.normal.y) {
                b.normal = normal;
                b.body   = manifold.bodyA;
            }

            // The two normals differ only in sign.
            const float horizontal = horizontalLengthSq(normal);
            if (horizontal > horizontalLengthSq(a.block)) a.block = -normal;
            if (horizontal > horizontalLengthSq(b.block)) b.block = normal;
        }
    }
}

void PhysicsSystem::writeBody(Scene& scene, size_t k, bool replaying) {
    const Physics::Body& body = m_bodies[k];
    Rigidbody& rb = *m_rigidbodies[k];

    if (body.simulated || !replaying) {
        const Support& support = m_support[k];
        VKM_ASSERT(
            !support.touched || support.body != Physics::NO_BODY,
            "a touch whose contacts name no body"
        );
        const bool supported = support.body != Physics::NO_BODY;
        rb.supportNormal = supported ? support.normal : Math::WORLD_UP;
        rb.blockNormal   = supported ? support.block : Math::WORLD_UP;
        rb.supportBody   = supported ? m_entities[support.body] : EntityId{};
    }

    rb.linearVelocity  = body.linearVelocity;
    rb.angularVelocity = body.angularVelocity;
    rb.sleeping        = body.sleeping;
    rb.sleepTimer      = body.sleepTimer;
    rb.held            = body.held;
    // A replay is at an earlier moment, and the next live tick measures from here.
    if (!replaying) {
        rb.tickPosition = body.position;
        rb.tickRotation = body.rotation;
        rb.tickPosed    = true;
    }
    if (!body.moved) return;

    placeAtWorldPose(scene.get<Transform>(m_entities[k]), m_parents[k], body.position, body.rotation);
}

void PhysicsSystem::reportContacts(
    const Scene& scene,
    EventBus& events,
    const std::vector<Physics::Touch>& touches
) {
    PROFILE_SCOPE("Physics/Events");

    // A kinematic body is moved from outside, so it never rests.
    const auto rests = [&](EntityId entity) {
        const Rigidbody& rb = scene.get<Rigidbody>(entity);
        return rb.sleeping || rb.motion == Physics::Motion::Static;
    };

    const auto report = [&](const TrackedPair& pair, ContactPhase phase) {
        if (!pair.aTrigger && !pair.bTrigger) {
            CollisionEvent event{pair.a, pair.b, phase};
            if (phase != ContactPhase::Ended) {
                event.point  = pair.point;
                event.normal = pair.normal;
                event.speed  = pair.speed;
            }
            events.enqueue(event);
            return;
        }
        if (pair.aTrigger) events.enqueue(TriggerEvent{pair.a, pair.b, phase});
        if (pair.bTrigger) events.enqueue(TriggerEvent{pair.b, pair.a, phase});
    };

    m_touching.clear();
    for (const Physics::Touch& touch : touches) {
        TrackedPair pair;
        pair.a        = m_entities[touch.a];
        pair.b        = m_entities[touch.b];
        pair.aTrigger = m_bodies[touch.a].trigger;
        pair.bTrigger = m_bodies[touch.b].trigger;
        pair.point    = touch.point;
        pair.normal   = touch.normal;
        pair.speed    = touch.speed;
        m_touching.push_back(pair);
    }

    std::vector<TrackedPair>& now  = m_touching;
    std::vector<TrackedPair>& last = m_touchingLastTick;
    std::sort(now.begin(), now.end(), TrackedPair::before);

    // Both lists are sorted, so one pass sends the events in the order of TrackedPair::before.
    size_t n = 0;
    size_t l = 0;
    while (n < now.size() || l < last.size()) {
        if (l == last.size() || (n < now.size() && TrackedPair::before(now[n], last[l]))) {
            report(now[n++], ContactPhase::Began);
        } else if (n == now.size() || TrackedPair::before(last[l], now[n])) {
            report(last[l++], ContactPhase::Ended);
        } else {
            const TrackedPair& pair = now[n++];
            ++l;
            if (!rests(pair.a) || !rests(pair.b)) report(pair, ContactPhase::Stayed);
        }
    }

    last.swap(now);
    now.clear();
}

void PhysicsSystem::leaseContacts(Scene& scene, NetSession& net) {
    PROFILE_SCOPE("Physics/Lease");

    const EntityId owner = net.localEntity();
    if (!owner || !scene.isAlive(owner)) return;

    const std::vector<EntityId>& bodies = m_entities;
    uint32_t ownerBody = UINT32_MAX;
    for (uint32_t i = 0; i < bodies.size(); ++i) {
        if (bodies[i] == owner) {
            ownerBody = i;
            break;
        }
    }
    if (ownerBody == UINT32_MAX) return;

    // See docs/net/inside.md, "Leasing".
    const uint32_t count = static_cast<uint32_t>(bodies.size());
    std::vector<uint8_t>& carries = m_leaseCarries;
    carries.assign(count, 0);
    for (uint32_t k = 0; k < count; ++k) {
        const bool pushed = m_bodies[k].motion == Physics::Motion::Dynamic;
        carries[k] = k == ownerBody || (pushed && !scene.has<CharacterController>(bodies[k]));
    }

    m_leaseIslands.reset(count);
    const auto join = [&](uint32_t a, uint32_t b) {
        if (a < count && b < count && carries[a] && carries[b]) m_leaseIslands.join(a, b);
    };
    for (const auto& [a, b] : m_tickPushes) join(a, b);
    for (const Physics::Joint& joint : m_joints) join(joint.bodyA, joint.bodyB);

    m_leased.clear();
    const uint32_t island = m_leaseIslands.find(ownerBody);
    for (uint32_t k = 0; k < count; ++k) {
        if (k != ownerBody && m_leaseIslands.find(k) == island) m_leased.push_back(bodies[k]);
    }

    net.lease(scene, m_leased);
}

namespace {

constexpr float CONTACT_ARROW = 0.5f;  ///< The longest that a contact's arrow is drawn, in meters.

constexpr float HALF_PUSH = 10.0f;  ///< The push, in newtons, for which the arrow has half of that length.

} // namespace

void PhysicsSystem::drawContacts(FrameContext& ctx) const {
    PROFILE_SCOPE("Physics/Draw");
    if (!ctx.debug || !ctx.debug->shown(DebugCategory::Contacts)) return;

    DebugDraw& draw = *ctx.debug;
    const DebugStyle style = DebugStyle(DebugCategory::Contacts);
    const float dt = stepParamsOf(ctx.scene.physics(), ctx.clock.fixedStep()).dt;
    for (const Physics::ContactManifold& manifold : m_stepper.manifolds()) {
        // The push on B, or on A when B cannot be moved.
        const Physics::Body& b = m_bodies[manifold.bodyB];
        const float into = b.motion == Physics::Motion::Dynamic ? 1.0f : -1.0f;
        for (int c = 0; c < manifold.count; ++c) {
            const Physics::Contact& contact = manifold.contacts[c];
            draw.point(contact.point, style);
            if (contact.normalImpulse <= 0.0f) continue;

            // In newtons, so that a resting body looks the same at any tick rate.
            const float push   = contact.normalImpulse / dt;
            const float length = CONTACT_ARROW * push / (push + HALF_PUSH);
            draw.arrow(contact.point, contact.point + contact.normal * (into * length), style);
        }
    }
}

} // namespace Vkm::Engine
