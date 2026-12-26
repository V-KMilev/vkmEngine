#define VKM_LOG_CATEGORY "NET"

#include "net/net_client.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <limits>
#include <thread>
#include <utility>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "vkm_log/logger.h"
#include "vkm_physics/geometry/rotation.h"

#include "base/container/slot_allocator.h"
#include "base/fnv1a.h"
#include "base/math/damp.h"
#include "ecs/component/net/net_spawn.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/prefab/prefab_entity.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/prefab_instances.h"
#include "io/scene/prefab.h"
#include "net/latency/command_packet.h"
#include "net/latency/ground.h"
#include "net/message_bodies.h"
#include "net/net_game.h"
#include "net/replication/names.h"
#include "net/replication/silence.h"
#include "net/replication/snapshot.h"
#include "net/wire/codecs.h"
#include "net/wire/project_path.h"
#include "net/wire/protocol.h"
#include "net/wire/quantize.h"
#include "net/wire/schema.h"

namespace Vkm::Engine {

namespace {

constexpr float LEASE_SECONDS = 0.5f;  ///< How long a lease lasts after the last tick that reported it.

constexpr float DRAW_CATCH_UP = 6.0f;  ///< How fast the drawn position catches up with the simulated one, per second (Math::damp).

constexpr float MAX_TICK_JUMP_SECONDS = 2.0f * NET_LOADING_SECONDS;  ///< How far past the newest snapshot a new one may claim to be. No connection is silent for half as long.

constexpr uint32_t ALL_TYPES = UINT32_MAX;  ///< Of the schema, in a mask of them.

// The types that a client simulates on what it predicts, in a mask of the schema's.
uint32_t simulatedTypes() {
    const std::vector<NetType>& types = NetSchema::types();
    uint32_t mask = 0;
    for (uint32_t type = 0; type < types.size(); ++type) {
        const std::string& name = types[type].name;
        const bool moves = name == Reflect::Traits<Transform>::NAME
            || name == Reflect::Traits<Rigidbody>::NAME
            || name == Reflect::Traits<CharacterController>::NAME;
        if (moves || types[type].predicted) mask |= 1u << type;
    }
    return mask;
}

bool hasJumped(const Scene& scene, const NetStateCopy::Body& before) {
    const Rigidbody* body = scene.tryGet<Rigidbody>(before.entity);
    return body && before.body && body->teleports != before.body->teleports;
}

// Move a body as it moves along with ground that goes by @p along in this tick, and went by @p alongLast in the one before.
void carry(Scene& scene, EntityId entity, const glm::dmat4& along, const glm::dmat4& alongLast, float step) {
    Transform* at = scene.tryGet<Transform>(entity);
    if (!at) return;
    const HierarchyOperations::Space parent = HierarchyOperations::bodySpaceOf(scene, HierarchyOperations::parentOf(scene, entity));
    const glm::dvec3 place(glm::dmat4(parent.toWorld) * glm::dvec4(at->position, 1.0));
    const glm::dvec3 to(along * glm::dvec4(place, 1.0));
    if (Rigidbody* body = scene.tryGet<Rigidbody>(entity)) {
        const glm::dvec3 last = place - glm::dvec3(body->linearVelocity * step);
        const glm::dvec3 from(alongLast * glm::dvec4(last, 1.0));
        body->linearVelocity = glm::vec3(to - from) / step;
        body->tickVelocity   = body->linearVelocity;
    }
    at->position = glm::vec3(glm::dmat4(parent.fromWorld) * glm::dvec4(to, 1.0));
}

NetEnd endingOf(NetRefusal reason) {
    switch (reason) {
        case NetRefusal::Full:     return NetEnd::Full;
        case NetRefusal::Declined: return NetEnd::Declined;
        case NetRefusal::Mismatch:
        case NetRefusal::TickRate: break;
    }
    // A number that names no reason comes from another build too.
    return NetEnd::OtherBuild;
}

} // namespace

NetClient::NetClient(const NetGame& game, NetNames& names)
    : m_game(game)
    , m_names(names)
    , m_interpolation(game.tickRate)
{
    m_payload.reserve(Network::MAX_PAYLOAD);
}

NetClient::~NetClient() = default;

bool NetClient::open(const Network::Address& server) {
    m_server    = server;
    m_simulated = simulatedTypes();
    // The library repeats this Hello until the server answers.
    HelloBody hello;
    hello.schema   = NetSchema::fingerprint();
    hello.game     = m_game.fingerprint();
    hello.world    = m_game.world;
    hello.tickRate = static_cast<uint16_t>(m_game.tickRate);
    Network::BitWriter writer(m_payload, Network::MAX_PAYLOAD);
    hello.write(writer);
    if (!m_guest.connect(server, NET_PROTOCOL, m_payload.data(), m_payload.size())) {
        LOG_ERROR("Cannot join %s", server.toString().c_str());
        return false;
    }
    LOG_INFO("Joining %s", server.toString().c_str());
    return true;
}

void NetClient::lookUp(std::string address, std::function<Network::Address()> find) {
    std::packaged_task<Network::Address()> lookup(std::move(find));
    m_lookup   = lookup.get_future();
    m_lookedUp = std::move(address);
    // The pool's shutdown would wait for a lookup that stalls.
    std::thread(std::move(lookup)).detach();
}

bool NetClient::openOnceFound() {
    if (m_lookup.wait_for(std::chrono::seconds::zero()) != std::future_status::ready) return true;
    const Network::Address server = m_lookup.get();
    if (!server) {
        LOG_ERROR("Cannot join %s: no such address", m_lookedUp.c_str());
        return end(NetEnd::NoAddress);
    }
    if (!open(server)) return end(NetEnd::NoSocket);
    return true;
}

bool NetClient::predicts(EntityId entity) const {
    if (!entity) return false;
    if (entity == m_localEntity) return true;
    for (const Lease& lease : m_prediction.leases) {
        if (lease.entity == entity) return true;
    }
    return false;
}

void NetClient::ageLeases() {
    if (m_prediction.replaying) return;
    for (Lease& lease : m_prediction.leases) {
        if (lease.ticks > 0) --lease.ticks;
    }
    const auto lapsed = std::stable_partition(
        m_prediction.leases.begin(),
        m_prediction.leases.end(),
        [](const Lease& lease) { return lease.ticks > 0; }
    );
    std::move(lapsed, m_prediction.leases.end(), std::back_inserter(m_prediction.released));
    m_prediction.leases.erase(lapsed, m_prediction.leases.end());
}

void NetClient::Prediction::drop(size_t count) {
    commands.erase(commands.begin(), commands.begin() + static_cast<std::ptrdiff_t>(count));
    outcomes.erase(outcomes.begin(), outcomes.begin() + static_cast<std::ptrdiff_t>(count));
}

void NetClient::beginTick(const InputCommand& command, float before) {
    // Also with nothing to drive, so that the server's queue is as long as it should be once there is something.
    if (!isPlaying()) return;
    m_prediction.commands.push_back(command);
    m_prediction.outcomes.emplace_back().drawn = m_interpolation.renderTick() - static_cast<double>(before);
    if (m_prediction.commands.size() > m_game.history()) m_prediction.drop(1);
}

NetClient::Outcome* NetClient::outcomeOf(uint32_t tick) {
    const std::vector<InputCommand>& commands = m_prediction.commands;
    // An earlier tick wraps round to an index past the end.
    const size_t index = commands.empty() ? 0u : tick - commands.front().tick;
    return index < m_prediction.outcomes.size() ? &m_prediction.outcomes[index] : nullptr;
}

void NetClient::endTick(const Scene& scene, uint32_t tick) {
    const Transform* at = scene.tryGet<Transform>(m_localEntity);
    Outcome* outcome    = outcomeOf(tick);
    if (!at || !outcome) return;
    const CharacterController* walk = scene.tryGet<CharacterController>(m_localEntity);
    outcome->position   = at->position;
    outcome->state      = predictedState(scene);
    outcome->controller = walk ? std::optional(*walk) : std::nullopt;
}

uint64_t NetClient::predictedState(const Scene& scene) {
    uint64_t hash = FNV1A_OFFSET_BASIS;
    for (const NetType& type : NetSchema::types()) {
        if (!type.predicted) continue;
        const bool held = type.has(scene, m_localEntity);
        hash = fnv1a64Bytes(&held, sizeof held, hash);
        if (!held) continue;
        Network::BitWriter writer(m_encoded, MAX_COMPONENT_BYTES);
        type.encode(scene, m_localEntity, writer);
        hash = fnv1a64Bytes(m_encoded.data(), m_encoded.size(), hash);
    }
    const Rigidbody* body  = scene.tryGet<Rigidbody>(m_localEntity);
    const uint8_t    jumps = body ? body->teleports : uint8_t{0};
    hash = fnv1a64Bytes(&jumps, sizeof jumps, hash);
    if (const CharacterController* walk = scene.tryGet<CharacterController>(m_localEntity)) {
        Network::BitWriter writer(m_encoded, MAX_COMPONENT_BYTES);
        netEncodePosture(*walk, writer);
        hash = fnv1a64Bytes(m_encoded.data(), m_encoded.size(), hash);
    }
    return hash;
}

CharacterController NetClient::answeredController(
    const CharacterController& now,
    const CharacterController& then
) {
    CharacterController from = then;
    Reflect::copyFields(from, now);
    from.standingHalfHeight = now.standingHalfHeight;
    // The view glides on as it was seen to: correctDraw() eases what the answer changes.
    from.glide = now.glide;
    Network::BitWriter writer(m_encoded, MAX_COMPONENT_BYTES);
    netEncode(now, writer);
    Network::BitReader reader(m_encoded.data(), m_encoded.size());
    netDecode(from, reader);
    return from;
}

void NetClient::forgetWorld() {
    m_localEntity = {};
    m_prediction  = Prediction{};
    m_interpolation.clear();
    m_waiting.clear();
}

void NetClient::lease(const Scene& scene, const std::vector<EntityId>& entities) {
    for (EntityId entity : entities) {
        if (!entity || entity == m_localEntity) continue;
        // A leased entity runs in a replay too, and this end already simulates these.
        const uint32_t slot = m_names.slotOf(scene, entity);
        if (slot == 0 || movesAtEachEnd(scene, entity)) continue;

        const auto isOf = [entity](const Lease& lease) { return lease.entity == entity; };
        std::vector<Lease>& leases   = m_prediction.leases;
        std::vector<Lease>& released = m_prediction.released;
        // One that ran out in this very frame goes on, as its body has not gone back yet.
        const auto lapsed = std::find_if(released.begin(), released.end(), isOf);
        if (lapsed != released.end()) {
            leases.push_back(std::move(*lapsed));
            released.erase(lapsed);
        }
        auto found = std::find_if(leases.begin(), leases.end(), isOf);
        if (found == leases.end()) {
            // On the server it is gone already.
            if (!newest(scene, slot)) continue;
            // From here on neither its track nor show() moves it.
            found         = leases.emplace(leases.end());
            found->entity = entity;
            found->shown.add(scene, entity);
        }
        const float seconds = LEASE_SECONDS * static_cast<float>(m_game.tickRate);
        found->ticks = static_cast<uint32_t>(std::ceil(seconds));
    }
}

void NetClient::reconcile(Scene& scene, uint32_t confirmedTick) {
    const std::vector<InputCommand>& commands = m_prediction.commands;
    const auto found = std::find_if(
        commands.begin(),
        commands.end(),
        [confirmedTick](const InputCommand& command) { return command.tick == confirmedTick; }
    );
    if (found == commands.end()) {
        // Nothing else would say why the prediction is not corrected.
        const bool outrun = confirmedTick > 0 && !commands.empty() && commands.front().tick > confirmedTick;
        if (outrun && !m_prediction.warnedNoReplay) {
            m_prediction.warnedNoReplay = true;
            LOG_WARNING(
                "The round trip is longer than the %g s that this project makes up for (maxLag), so this "
                    "end's prediction is no longer being corrected",
                static_cast<double>(m_game.maxLag)
            );
        }
        m_prediction.saved.restore(scene);
        return;
    }
    m_prediction.warnedNoReplay = false;

    // The next answer can be for the same tick, and is compared with this one.
    Outcome& answered = m_prediction.outcomes[static_cast<size_t>(found - commands.begin())];
    const uint64_t state = predictedState(scene);
    glm::vec3& at = scene.get<Transform>(m_localEntity).position;
    CharacterController* walk = scene.tryGet<CharacterController>(m_localEntity);
    // On ground that rises or sinks, how high it stands is this end's own, as the ground turns here at another moment than there.
    if (state == answered.state && std::fabs(at.y - answered.position.y) <= groundTravel(scene, answered)) at.y = answered.position.y;
    Outcome told{answered.drawn, at, state, std::nullopt};
    if (walk) {
        if (answered.controller) *walk = answeredController(*walk, *answered.controller);
        // The physics step runs the walk before the controller does, so a replay starts from the answer's.
        if (const Rigidbody* body = scene.tryGet<Rigidbody>(m_localEntity)) {
            walk->walkVelocity = walk->walkOf(body->linearVelocity);
        }
        told.controller = *walk;
    }
    const Outcome predicted = std::exchange(answered, told);
    m_prediction.error = predicted.state != 0 ? glm::length(told.position - predicted.position) : 0.0f;

    // Who is carried trails the ground by a tick of its speed, which differs by as much as the two ends' grounds differ in speed.
    if (m_prediction.error <= rounding() + m_prediction.carriedOn && told.state == predicted.state) {
        m_prediction.saved.restore(scene);
    } else {
        // endReplay() sets the drawn offsets, once the replay has run.
        m_prediction.replay.assign(found + 1, commands.end());
        m_prediction.corrected = true;
    }

    // Where a repeat ran in a command's place, the server still has to hear the command, for its edges.
    const uint32_t heard = m_prediction.heard;
    const auto needed    = std::find_if(
        commands.begin(),
        found,
        [heard](const InputCommand& command) { return command.tick > heard; }
    );
    m_prediction.drop(static_cast<size_t>(needed - commands.begin()));
}

std::optional<double> NetClient::serverTickOf(uint32_t tick) const {
    if (m_prediction.ranClientTick == 0) return std::nullopt;
    const int64_t since = static_cast<int64_t>(tick) - static_cast<int64_t>(m_prediction.ranClientTick);
    return static_cast<double>(static_cast<int64_t>(m_prediction.ranServerTick) + since);
}

void NetClient::readFromGround(Scene& scene, const SnapshotHeader& header) {
    const Transform* own = scene.tryGet<Transform>(m_localEntity);
    if (!own) return;
    const CharacterController* walk = scene.tryGet<CharacterController>(m_localEntity);
    const std::vector<NetStateCopy::Body>& saved = m_prediction.saved.bodies();
    const bool jumped = !saved.empty() && hasJumped(scene, saved.front());
    const glm::vec3 before = m_prediction.carried;
    Outcome* answered = outcomeOf(header.confirmedTick);

    // In the air it is as far from where the server has it as when it left the ground.
    glm::dmat4 along     = glm::translate(glm::dmat4(1.0), glm::dvec3(before));
    glm::dmat4 alongLast = along;
    const bool flies     = walk && !walk->grounded && header.ground != 0;
    if (!flies || jumped) {
        const EntityId under = newest(scene, header.ground);
        const double drawn   = answered ? answered->drawn : m_interpolation.renderTick();
        const double said    = static_cast<double>(header.serverTick);
        m_prediction.ground  = predicts(under) ? EntityId{} : under;
        along                = carriedAlong(groundAt(scene, said), groundAt(scene, drawn));
        alongLast            = carriedAlong(groundAt(scene, said - 1.0), groundAt(scene, drawn - 1.0));
        m_prediction.carried = glm::vec3(along * glm::dvec4(own->position, 1.0)) - own->position;
    }
    m_prediction.carriedOn = glm::distance(m_prediction.carried, before);
    for (const Lease& lease : m_prediction.leases) {
        const Rigidbody* body = scene.tryGet<Rigidbody>(lease.entity);
        // It is where the server had it in the answered tick, so the ticks since have to run for it too.
        if (lease.isNew && answered && body && !body->sleeping) answered->state = 0;
    }
    if (along == glm::dmat4(1.0) && alongLast == along) return;

    const float step = 1.0f / static_cast<float>(m_game.tickRate);
    carry(scene, m_localEntity, along, alongLast, step);
    for (const Lease& lease : m_prediction.leases) carry(scene, lease.entity, along, alongLast, step);
}

glm::mat4 NetClient::groundAt(const Scene& scene, double tick) const {
    return groundPose(scene, m_prediction.ground, [&](EntityId part, Transform& at) {
        m_interpolation.poseAt(m_names.slotOf(scene, part), tick, at);
    });
}

void NetClient::placeGround(Scene& scene, double tick) {
    const EntityId ground = m_prediction.ground;
    Rigidbody* body = scene.tryGet<Rigidbody>(ground);
    if (!body || predicts(ground)) return;

    HierarchyOperations::forSelfAndAncestors(scene, ground, [&](EntityId part) {
        Transform* at = scene.tryGet<Transform>(part);
        if (at) m_interpolation.poseAt(m_names.slotOf(scene, part), tick, *at);
        return true;
    });
    const glm::mat4 from = groundAt(scene, tick - 1.0);
    const glm::mat4 to   = groundAt(scene, tick);
    const float rate     = static_cast<float>(m_game.tickRate);
    body->linearVelocity  = glm::vec3(to[3] - from[3]) * rate;
    body->angularVelocity = Physics::rotationBetween(glm::quat_cast(from), glm::quat_cast(to)) * rate;

    // Who else stands on it goes back with it, or the player would meet them where they never stood.
    scene.forEach<CharacterController, Transform>([&](EntityId rider, const CharacterController& walk, Transform& at) {
        if (walk.groundEntity == ground && !predicts(rider)) m_interpolation.poseAt(m_names.slotOf(scene, rider), tick, at);
    });
}

float NetClient::groundTravel(const Scene& scene, const Outcome& answered) const {
    const Rigidbody* body = scene.tryGet<Rigidbody>(m_localEntity);
    const CharacterController* walk = scene.tryGet<CharacterController>(m_localEntity);
    if (!body || !walk || !walk->grounded || !answered.controller) return 0.0f;

    // After a jump the server can have it down first, on what it stands on here by now.
    const Outcome& last = m_prediction.outcomes.back();
    EntityId ground     = answered.controller->groundEntity;
    if (!ground && last.controller) ground = last.controller->groundEntity;
    const Rigidbody* under = scene.tryGet<Rigidbody>(ground);
    if (!under || under->motion == Physics::Motion::Static || predicts(ground)) return 0.0f;

    // No answer comes later than the history goes back.
    const float speed   = std::max(std::fabs(body->linearVelocity.y), std::fabs(answered.controller->groundVelocity.y));
    const float seconds = static_cast<float>(m_game.history()) / static_cast<float>(m_game.tickRate);
    return speed * seconds;
}

float NetClient::rounding() const {
    // Half a step of the answer, half of where a replay started, as much for the two places of the ground that carries it, and half a step of the speed over the ticks since, along each axis.
    const float seconds = static_cast<float>(m_prediction.commands.size()) / static_cast<float>(m_game.tickRate);
    const float places  = m_prediction.ground ? 2.0f : 1.0f;
    return glm::root_three<float>() * (places * Quantize::POSITION_STEP + 0.5f * Quantize::VELOCITY_STEP * seconds);
}

void NetClient::beginReplayTick(Scene& scene, uint32_t tick) {
    m_prediction.replaying = true;
    if (const Outcome* first = outcomeOf(tick)) placeGround(scene, first->drawn);
}

void NetClient::endReplay(Scene& scene) {
    if (std::exchange(m_prediction.replaying, false)) placeGround(scene, m_interpolation.renderTick());
    m_prediction.replay.clear();
    if (!std::exchange(m_prediction.corrected, false)) return;

    // Each body eases from where the player last saw it to where the replay put it, unless the server made it jump.
    for (const NetStateCopy::Body& saved : m_prediction.saved.bodies()) {
        const Transform* at = scene.tryGet<Transform>(saved.entity);
        if (!at) continue;
        const bool jumped    = hasJumped(scene, saved);
        const glm::vec3 seen = saved.transform.position + drawOffsetFor(saved.entity);
        correctDraw(scene, saved.entity, jumped ? at->position : seen);
        // Nor does a view it carries glide on from the place it left.
        CharacterController* walk = jumped ? scene.tryGet<CharacterController>(saved.entity) : nullptr;
        if (walk) walk->glide = {};
    }
}

glm::vec3 NetClient::drawOffsetFor(EntityId entity) const {
    for (const DrawCorrection& correction : m_prediction.corrections) {
        if (correction.entity == entity) return correction.offset;
    }
    return glm::vec3(0.0f);
}

float NetClient::easedMost(const Scene& scene, EntityId entity) const {
    const Collider*  collider = scene.tryGet<Collider>(entity);
    const Rigidbody* body     = scene.tryGet<Rigidbody>(entity);
    if (!collider || !body) return std::numeric_limits<float>::max();

    const Physics::AABB box = colliderLocalBounds(scene, entity, *collider);
    const float lag = link().roundTrip + renderDelay() / static_cast<float>(m_game.tickRate);
    return glm::length(box.max - box.min) + glm::length(body->linearVelocity) * lag;
}

void NetClient::correctDraw(const Scene& scene, EntityId entity, const glm::vec3& drawn) {
    const Transform* at = scene.tryGet<Transform>(entity);
    if (!at) return;

    // Set and not added, as the drawn position already includes what was left of the last offset.
    glm::vec3 offset = drawn - at->position;
    if (glm::length(offset) > easedMost(scene, entity)) offset = glm::vec3(0.0f);

    for (DrawCorrection& correction : m_prediction.corrections) {
        if (correction.entity != entity) continue;
        correction.offset = offset;
        return;
    }
    if (glm::length(offset) < glm::epsilon<float>()) return;
    m_prediction.corrections.push_back({entity, offset});
}

const std::vector<NetClient::DrawCorrection>& NetClient::workOffCorrections(
    const Scene& scene,
    float deltaTime
) {
    const float kept = 1.0f - Math::damp(DRAW_CATCH_UP, deltaTime);
    for (DrawCorrection& correction : m_prediction.corrections) correction.offset *= kept;

    const auto settled = std::remove_if(
        m_prediction.corrections.begin(),
        m_prediction.corrections.end(),
        [&scene](const DrawCorrection& correction) {
            return glm::length(correction.offset) < glm::epsilon<float>()
                || !scene.isAlive(correction.entity);
        }
    );
    m_prediction.corrections.erase(settled, m_prediction.corrections.end());
    return m_prediction.corrections;
}

void NetClient::giveBack(Scene& scene) {
    for (const Lease& lease : m_prediction.released) {
        if (const Transform* at = scene.tryGet<Transform>(lease.entity)) {
            m_prediction.returned.push_back({lease.entity, at->position + drawOffsetFor(lease.entity)});
        }
        lease.shown.restore(scene);
    }
    m_prediction.released.clear();
}

void NetClient::interpolate(Scene& scene, float deltaTime) {
    m_interpolation.advance(deltaTime);
    const double now = m_interpolation.renderTick();
    while (!m_waiting.empty() && static_cast<double>(m_waiting.front().tick) <= now) {
        show(scene, m_waiting.front());
        m_arriving = std::move(m_waiting.front());
        m_waiting.erase(m_waiting.begin());
    }
    auto drawn = [&](uint32_t slot) {
        const EntityId entity = m_names.find(scene, slot);
        return predicts(entity) ? EntityId{} : entity;
    };
    m_interpolation.pose(scene, EntityResolver(drawn));
    placeGround(scene, now);
    const std::vector<Outcome>& outcomes = m_prediction.outcomes;
    m_interpolation.dropBefore(outcomes.empty() ? now : std::min(now, outcomes.front().drawn));

    for (const DrawnFrom& body : m_prediction.returned) correctDraw(scene, body.entity, body.drawn);
    m_prediction.returned.clear();
}

bool NetClient::isInterpolated(const Scene& scene, EntityId entity) const {
    return !predicts(entity) && m_interpolation.hasMoved(m_names.slotOf(scene, entity));
}

void NetClient::show(Scene& scene, const Waiting& said) {
    for (const uint32_t slot : said.outline.lost) {
        m_names.forget(scene, slot);
        m_interpolation.forget(slot);
    }
    // Before any component is read, so that two that name each other both find the other.
    for (const NetSnapshotOutline::Described& entity : said.outline.described) {
        m_names.claim(scene, entity.slot);
    }

    m_prediction.aside.clear();
    for (const Lease& lease : m_prediction.leases) {
        m_prediction.aside.add(scene, lease.entity);
        lease.shown.restore(scene);
    }

    auto bySlot = [&](uint32_t slot) { return m_names.find(scene, slot); };
    const EntityResolver resolve(bySlot);
    for (const NetSnapshotOutline::Described& part : said.outline.described) {
        const EntityId entity = m_names.find(scene, part.slot);
        // This end's own was read as the snapshot arrived.
        if (entity != m_localEntity) readDescribed(scene, entity, ALL_TYPES, said.payload, part, resolve);
    }

    for (Lease& lease : m_prediction.leases) {
        lease.shown.clear();
        lease.shown.add(scene, lease.entity);
    }
    m_prediction.aside.restore(scene);
}

bool NetClient::receive(Scene& scene, ResourceManager& resources) {
    // First, as a snapshot is compared with what the server said of these bodies.
    giveBack(scene);
    if (m_lookup.valid() && !openOnceFound()) return false;
    using Kind = Network::Guest::Event::Kind;
    while (m_guest.poll(m_event)) {
        switch (m_event.kind) {
            case Kind::Welcome:
                if (!onWelcome()) return false;
                break;
            case Kind::Refused:
                return onRefused();
            case Kind::Payload:
                if (!onPayload(scene, resources)) return false;
                break;
            case Kind::Message:
                // The server never sends a message.
                break;
            case Kind::Leave:
                if (m_event.ending == Network::Ending::Goodbye) {
                    LOG_INFO("The server closed the game");
                    return end(NetEnd::ServerClosed);
                }
                if (m_event.ending == Network::Ending::Gone) {
                    LOG_ERROR("Lost the server: %s", toString(NetEnd::GivenUp));
                    return end(NetEnd::GivenUp);
                }
                return onSilence();
        }
    }
    return true;
}

bool NetClient::end(NetEnd why) {
    m_ending = why;
    return false;
}

bool NetClient::onPayload(Scene& scene, ResourceManager& resources) {
    // An empty payload is a keep-alive.
    if (m_event.bytes.empty()) return true;

    Network::BitReader reader(m_event.bytes.data(), m_event.bytes.size());
    NetMessage kind = NetMessage::Snapshot;
    if (!readKind(reader, kind)) {
        tellMalformed(NetMessage::Count, "A payload of the server's");
        return true;
    }
    if (kind == NetMessage::Snapshot) onSnapshot(scene, resources, reader);
    if (kind == NetMessage::World)    return onWorld(reader);
    if (kind == NetMessage::Declined) {
        LOG_INFO("The server let this end go: %s", toString(NetEnd::Declined));
        return end(NetEnd::Declined);
    }
    return true;
}

void NetClient::tellMalformed(NetMessage kind, const char* what) {
    const uint32_t bit = 1u << static_cast<uint32_t>(kind);
    if (m_toldMalformed & bit) return;
    m_toldMalformed |= bit;
    LOG_ERROR("%s did not decode; waiting for the next one, and saying no more of any like it", what);
}

bool NetClient::onWelcome() {
    Network::BitReader reader(m_event.bytes.data(), m_event.bytes.size());
    WelcomeBody welcome;
    welcome.read(reader);

    if (reader.failed() || welcome.player == NO_PLAYER) {
        LOG_ERROR("Welcome ended early or named no player; not joining");
        return end(NetEnd::BadWelcome);
    }
    // Another number than the server's, until this end has loaded the world that a World message names.
    const uint8_t generation = welcome.worldGeneration;
    m_worldGeneration = welcome.current ? generation : static_cast<uint8_t>(generation - 1);

    m_localPlayer = welcome.player;
    if (!welcome.current) {
        LOG_INFO("Joined as player %u; loading the server's world", m_localPlayer);
        return true;
    }
    LOG_INFO("Joined as player %u", m_localPlayer);
    return true;
}

bool NetClient::onWorld(Network::BitReader& reader) {
    WorldBody world;
    world.read(reader);
    if (reader.failed()) {
        tellMalformed(NetMessage::World, "The name of the server's scene");
        return true;
    }
    if (world.generation == m_worldGeneration) return true;  // already loaded here; the server may repeat the message until it hears so

    // The server chooses this path, so only a scene inside the project is opened.
    if (!isProjectJsonPath(world.path)) {
        LOG_ERROR("The server is in '%s', which is no scene inside the project; leaving", world.path.c_str());
        return end(NetEnd::BadWorld);
    }
    if (m_world.named && m_world.generation == world.generation) return true;
    m_world = WorldToLoad{
        std::move(world.path),
        world.fingerprint,
        world.generation,
        true,
        false
    };
    LOG_INFO("The server is in '%s'; loading it", m_world.path.c_str());
    return true;
}

std::string NetClient::consumeSceneToLoad() {
    if (!m_world.named || m_world.consumed) return {};
    m_world.consumed = true;
    return m_world.path;
}

bool NetClient::completeWorld() {
    const WorldToLoad world = m_world;
    m_world = WorldToLoad{};
    if (world.fingerprint != 0 && m_game.world != 0 && world.fingerprint != m_game.world) {
        LOG_ERROR(
            "Loaded '%s', but not as the server has it (%016llx here, %016llx there); leaving",
            world.path.c_str(),
            static_cast<unsigned long long>(m_game.world),
            static_cast<unsigned long long>(world.fingerprint)
        );
        return end(NetEnd::OtherBuild);
    }
    m_worldGeneration = world.generation;
    LOG_INFO("Playing on in '%s'", world.path.c_str());
    return true;
}

bool NetClient::onRefused() {
    if (m_event.refusal == Network::Refusal::Protocol) {
        LOG_ERROR(
            "Refused: the server is another build, speaking another protocol than this one's %u",
            NET_PROTOCOL
        );
        return end(NetEnd::OtherBuild);
    }
    Network::BitReader reader(m_event.bytes.data(), m_event.bytes.size());
    RefuseBody refusal;
    refusal.read(reader);
    const NetEnd why = endingOf(refusal.reason);
    LOG_ERROR("Refused: %s", toString(why));
    if (refusal.reason == NetRefusal::Mismatch) {
        LOG_ERROR(
            "This end plays version '%s' and replicates: %s",
            m_game.version.c_str(),
            NetSchema::describe().c_str()
        );
    } else if (refusal.reason == NetRefusal::TickRate) {
        LOG_ERROR(
            "This end ticks at %u a second; the project's tickRate must match the server's",
            m_game.tickRate
        );
    }
    return end(why);
}

bool NetClient::onSilence() {
    const double seconds = static_cast<double>(Network::TIMEOUT_SECONDS);
    if (!isPlaying()) {
        LOG_ERROR("Cannot join: no server answered for %.0f seconds", seconds);
        return end(NetEnd::NoAnswer);
    }
    LOG_ERROR("Lost the server: nothing heard for %.0f seconds", seconds);
    return end(NetEnd::ServerSilent);
}

void NetClient::savePredicted(const Scene& scene, std::vector<DrawnFrom>& takenFrom) {
    m_prediction.saved.clear();
    m_prediction.saved.add(scene, m_localEntity);

    // A body leased since the last snapshot is left out: it still goes on from the pose it was drawn at, and putting that back would keep the simulation behind by the interpolation delay.
    takenFrom.clear();
    for (const Lease& lease : m_prediction.leases) {
        if (!lease.isNew) {
            m_prediction.saved.add(scene, lease.entity);
        } else if (const Transform* at = scene.tryGet<Transform>(lease.entity)) {
            takenFrom.push_back({lease.entity, at->position + drawOffsetFor(lease.entity)});
        }
    }
}

bool NetClient::adoptServerTick(uint32_t serverTick) {
    // An impossible tick would be the newest of every track, and each real sample after it would be dropped as older.
    if (m_serverTick != 0 && serverTick > m_serverTick + MAX_TICK_JUMP_SECONDS * m_game.tickRate) {
        m_guest.refusePayload();
        if (!m_warnedTickJump) {
            m_warnedTickJump = true;
            LOG_ERROR(
                "A snapshot claimed tick %u against %u; ignoring it and any like it",
                serverTick,
                m_serverTick
            );
        }
        return false;
    }
    m_serverTick     = serverTick;
    m_warnedTickJump = false;
    return true;
}

void NetClient::cancelReplay(Scene& scene) {
    if (!std::exchange(m_prediction.corrected, false)) return;
    const size_t answered = m_prediction.commands.size() - m_prediction.replay.size() - 1;  // The replay has the commands after it.
    m_prediction.outcomes[answered].state = 0;
    m_prediction.replay.clear();
    m_prediction.saved.restore(scene);
}

void NetClient::onSnapshot(Scene& scene, ResourceManager& resources, Network::BitReader& reader) {
    SnapshotHeader header;
    const bool sound = header.read(reader);
    // It describes a world this end does not have: the last one, or the next one before it is loaded.
    if (!reader.failed() && header.worldGeneration != m_worldGeneration) return;

    // Read whole before any of it counts, as what is shown later can no longer be refused.
    const uint32_t before = m_interpolation.heardTick();
    if (!sound || !outlineSnapshot(reader, before, m_arriving.outline)) {
        // So that it is not acknowledged. The server never describes again what it believes this end has.
        m_guest.refusePayload();
        tellMalformed(NetMessage::Snapshot, "A snapshot");
        return;
    }
    if (!adoptServerTick(header.serverTick)) return;
    // At once, as it says from when on it holds.
    if (header.weather) scene.state<WeatherForecast>().course = header.weather;

    m_arriving.tick = header.serverTick;
    m_arriving.payload.swap(m_event.bytes);
    m_waiting.push_back(std::move(m_arriving));

    m_interpolation.heard(header.serverTick);
    for (const uint32_t slot : m_waiting.back().outline.lost) m_interpolation.end(slot);
    m_prediction.heard = header.heard;
    if (header.confirmedTick != 0 && header.serverTick >= m_prediction.ranServerTick) {
        m_prediction.ranServerTick = header.serverTick;
        m_prediction.ranClientTick = header.confirmedTick;
    }
    m_prediction.pacing.report(header.lowWater, link().roundTrip, m_game.tickRate);

    cancelReplay(scene);

    // What this end drives from here on is predicted from the moment the snapshot arrives, like the one before.
    const bool switched = drive(scene, header.slot, header.driveGeneration);

    std::vector<DrawnFrom> takenFrom;
    savePredicted(scene, takenFrom);
    for (const Lease& lease : m_prediction.leases) lease.shown.restore(scene);
    endPredicted(scene);
    recordPoses(scene);
    const bool described = readPredicted(scene, switched);
    if (described) {
        m_prediction.answered.clear();
        m_prediction.answered.add(scene, m_localEntity);
        readFromGround(scene, header);
    }
    easeLeased(scene, takenFrom);
    // So that they are there by its tick.
    for (const std::string& prefab : m_waiting.back().outline.spawned) Prefab::preload(scene, resources, prefab);

    // Not from the frame's budget, as other spawns are: this frame's ticks run it, and only the prefab gives it its body.
    if (scene.has<NetSpawn>(m_localEntity)) buildSpawnAt(scene, resources, m_localEntity);

    // One too large to describe was left as this end has it, and is no answer.
    if (described && scene.has<Transform>(m_localEntity)) reconcile(scene, header.confirmedTick);
    else                                                  m_prediction.saved.restore(scene);
}

EntityId NetClient::newest(const Scene& scene, uint32_t slot) const {
    for (const Waiting& said : m_waiting) {
        const std::vector<uint32_t>& lost = said.outline.lost;
        if (std::find(lost.begin(), lost.end(), slot) != lost.end()) return {};
    }
    return m_names.find(scene, slot);
}

bool NetClient::drive(Scene& scene, uint32_t slot, uint8_t generation) {
    // The end of what had the slot before can come later than the count that goes with it, or again.
    const std::vector<uint32_t>& lost = m_waiting.back().outline.lost;
    const bool isEnded = std::find(lost.begin(), lost.end(), slot) != lost.end();
    if (generation == m_driveGeneration && !isEnded) return false;
    m_driveGeneration = generation;
    // The slot can have had another entity until now.
    endNow(scene, slot);
    const EntityId before = std::exchange(m_localEntity, slot != 0 ? m_names.claim(scene, slot) : EntityId{});
    // One that ends with it does so at once, as it was this end's own until now.
    endNow(scene, m_names.slotOf(scene, before));

    if (before != m_localEntity && scene.isAlive(before)) {
        strikeOut(m_names.slotOf(scene, before), m_waiting.size() - 1);
        m_prediction.released.push_back({before, 0, false, std::exchange(m_prediction.answered, {})});
        giveBack(scene);
    }
    std::vector<Lease>& leases = m_prediction.leases;
    const auto isOwn = [this](const Lease& lease) { return lease.entity == m_localEntity; };
    leases.erase(std::remove_if(leases.begin(), leases.end(), isOwn), leases.end());

    m_prediction.ground  = {};
    m_prediction.carried = glm::vec3(0.0f);

    // The server runs the ticks since the snapshot on the new entity without this input too.
    for (InputCommand& command : m_prediction.commands) command.clearInput();
    for (Outcome& outcome : m_prediction.outcomes) {
        outcome.state = 0;
        outcome.controller.reset();
    }
    return true;
}

void NetClient::endPredicted(Scene& scene) {
    const std::vector<uint32_t> lost = m_waiting.back().outline.lost;
    for (const uint32_t slot : lost) {
        if (predicts(m_names.find(scene, slot))) endNow(scene, slot);
    }
}

void NetClient::endNow(Scene& scene, uint32_t slot) {
    size_t ended = 0;  // How many snapshots say what was so up to its end.
    for (size_t i = 0; i < m_waiting.size(); ++i) {
        std::vector<uint32_t>& lost = m_waiting[i].outline.lost;
        const auto found = std::find(lost.begin(), lost.end(), slot);
        if (found == lost.end()) continue;
        lost.erase(found);
        ended = i + 1;
    }
    if (ended == 0) return;
    m_names.forget(scene, slot);
    m_interpolation.forget(slot);
    // The snapshots before its end would make it again.
    strikeOut(slot, ended - 1);
}

void NetClient::strikeOut(uint32_t slot, size_t count) {
    const auto isIt = [slot](const auto& entity) { return entity.slot == slot; };
    for (size_t i = 0; i < count; ++i) {
        std::vector<NetSnapshotOutline::Described>& described = m_waiting[i].outline.described;
        described.erase(std::remove_if(described.begin(), described.end(), isIt), described.end());
    }
}

void NetClient::recordPoses(const Scene& scene) {
    const Waiting& said = m_waiting.back();
    for (const NetSnapshotOutline::Described& body : said.outline.described) {
        const Transform* here = scene.tryGet<Transform>(newest(scene, body.slot));
        m_interpolation.record(body.slot, said.tick, body.at, body.jumps, here);
    }
}

bool NetClient::readPredicted(Scene& scene, bool switched) {
    // A slot names here what it named to the server at the newest tick, or nothing until that is made.
    auto bySlot = [&](uint32_t slot) { return newest(scene, slot); };
    const EntityResolver resolve(bySlot);

    // This end's own entity is described whole each time. Of a leased body a snapshot leaves out what has not changed, so it is read from the tick drawn on.
    bool described = false;
    for (const Waiting& said : m_waiting) {
        const bool last = &said == &m_waiting.back();
        for (const NetSnapshotOutline::Described& part : said.outline.described) {
            const EntityId entity = newest(scene, part.slot);
            const bool own = entity == m_localEntity;
            if (!predicts(entity) || (own && !last && !switched)) continue;
            readDescribed(scene, entity, own ? ALL_TYPES : m_simulated, said.payload, part, resolve);
            described = described || (own && last);
        }
    }
    return described;
}

void NetClient::easeLeased(const Scene& scene, const std::vector<DrawnFrom>& takenFrom) {
    for (const DrawnFrom& taken : takenFrom) {
        correctDraw(scene, taken.entity, taken.drawn);
        // The replay moves it on, so endReplay() eases it again.
        m_prediction.saved.add(scene, taken.entity);
    }
    for (Lease& lease : m_prediction.leases) lease.isNew = false;
}

void NetClient::send() {
    // The library repeats the Hello by itself.
    if (m_localPlayer == NO_PLAYER) return;

    Network::BitWriter writer(m_payload, Network::MAX_PAYLOAD);
    writeKind(writer, NetMessage::Command);

    CommandPreamble preamble;
    preamble.worldGeneration = m_worldGeneration;
    preamble.driveGeneration = m_driveGeneration;
    preamble.drawnTick       = m_interpolation.renderTick();
    preamble.write(writer);

    writeCommands(writer, m_prediction.commands, m_prediction.heard, m_game.actionCount);
    m_guest.send(m_payload.data(), m_payload.size());
}

void NetClient::buildSpawn(Scene& scene, ResourceManager& resources) {
    EntityId root;
    scene.forEach<NetSpawn>([&root](EntityId waiting, const NetSpawn&) {
        if (!root || waiting.slot() < root.slot()) root = waiting;
    });
    if (root) buildSpawnAt(scene, resources, root);
}

void NetClient::buildSpawnAt(Scene& scene, ResourceManager& resources, EntityId root) {
    const NetSpawn spawn = scene.get<NetSpawn>(root);
    scene.remove<NetSpawn>(root);

    // The decoder clears the path of a spawn it refuses.
    if (spawn.prefab.empty()) {
        LOG_ERROR(
            "The server spawned something this end cannot read (slot %u here); nothing is built there",
            root.slot()
        );
        return;
    }
    // Already built. The server said it again because the acknowledgement was lost.
    if (const PrefabInstance* instance = scene.tryGet<PrefabInstance>(root)) {
        if (instance->source != spawn.prefab) {
            LOG_ERROR(
                "The server spawned '%s' where this end holds '%s' (slot %u here); it is left as it is",
                spawn.prefab.c_str(),
                instance->source.c_str(),
                root.slot()
            );
        }
        return;
    }
    // Part of an instance built here, whose spawn named no slots because it has too many entities.
    if (scene.has<PrefabEntity>(root)) {
        LOG_ERROR(
            "The server spawned '%s' where this end holds part of an instance (slot %u here) "
                "it built; nothing is built over it",
            spawn.prefab.c_str(),
            root.slot()
        );
        return;
    }
    buildInto(scene, resources, root, spawn);
}

void NetClient::buildInto(Scene& scene, ResourceManager& resources, EntityId root, const NetSpawn& spawn) {
    // The prefab would overwrite what the snapshots said of this root, and the server would never say it again.
    const std::vector<NetType>& types = NetSchema::types();
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> said;
    // The server describes a root whole, its pose with the rest, or says nothing of it but the spawn.
    const bool described = scene.has<Transform>(root);
    uint32_t lacked = 0;
    for (uint32_t type = 0; type < types.size(); ++type) {
        const NetType& row = types[type];
        if (!row.has(scene, root)) {
            if (described) lacked |= 1u << type;
            continue;
        }
        std::vector<uint8_t> bytes;
        Network::BitWriter writer(bytes, Network::UdpSocket::MAX_DATAGRAM);
        row.encode(scene, root, writer);
        said.emplace_back(type, std::move(bytes));
    }

    // The server never sends the pose of some roots, such as a static body.
    if (!described) scene.add(root, Transform{spawn.at});
    scene.add(root, PrefabInstance{spawn.prefab, {}});

    const Prefab::BuiltSlots* slots = spawn.slots.empty() ? nullptr : &spawn.slots;
    if (!Prefab::instantiateInto(scene, resources, PrefabInstance{spawn.prefab, {}}, root, slots)) {
        // Prefab::preload has reported it. The root stays, as the server still has an entity at this slot.
        scene.remove<PrefabInstance>(root);
    } else {
        compareFile(spawn);
    }
    runPartsAtEachEnd(scene, root);

    // This end wrote these bytes, so a slot in them is one of its own.
    auto bySlot = [&](uint32_t slot) { return scene.liveAt(slot); };
    const EntityResolver resolve(bySlot);
    for (const auto& [type, bytes] : said) {
        Network::BitReader reader(bytes.data(), bytes.size());
        types[type].decode(scene, root, reader, resolve);
    }
    for (uint32_t type = 0; type < types.size(); ++type) {
        if (lacked & (1u << type)) types[type].remove(scene, root);
    }

    // Some slot was already taken here.
    if (slots && Prefab::builtSlotsOf(scene, root) != spawn.slots) {
        LOG_INFO(
            "'%s' (slot %u here) was not built into every slot the server used",
            spawn.prefab.c_str(),
            root.slot()
        );
    }
}

void NetClient::compareFile(const NetSpawn& spawn) {
    if (Prefab::fingerprint(spawn.prefab) == spawn.fingerprint) return;
    if (!m_toldFiles.insert(spawn.prefab).second) return;
    LOG_ERROR(
        "'%s' is another file here than at the server, so what is built from it can move otherwise here and "
            "be pulled back all the time; give both the same copy of the game",
        spawn.prefab.c_str()
    );
}

std::string NetClient::describe() const {
    if (m_lookup.valid()) return "looking up " + m_lookedUp;
    char line[320];
    if (!isPlaying()) {
        std::snprintf(line, sizeof(line), "joining %s", m_server.toString().c_str());
        return line;
    }
    const Network::Link link = m_guest.link();
    const uint64_t sent = link.packetsTaken + link.packetsMissed;
    const double lost = sent > 0 ? static_cast<double>(link.packetsMissed) / sent : 0.0;
    std::snprintf(
        line,
        sizeof(line),
        "player %u, ping %.0f ms (+/- %.0f), lost %.1f%% since joining, "
            "prediction out by %.0f mm, drawing %.0f ticks behind, smoothing %zu entities, "
            "server queue low %.1f aiming at %.1f, ticking %+.1f%%",
        m_localPlayer,
        link.roundTrip * 1000.0f,
        link.roundTripVariation * 1000.0f,
        lost * 100.0,
        m_prediction.error * 1000.0f,
        renderDelay(),
        m_interpolation.tracked(),
        m_prediction.pacing.depth(),
        m_prediction.pacing.target(),
        (pacing() - 1.0f) * 100.0f
    );
    return line;
}

} // namespace Vkm::Engine
