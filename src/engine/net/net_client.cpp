#define VKM_LOG_CATEGORY "NET"

#include "net/net_client.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <utility>

#include <glm/gtc/constants.hpp>

#include "vkm_log/logger.h"

#include "base/container/slot_allocator.h"
#include "base/math/damp.h"
#include "ecs/component/net/net_spawn.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/prefab/prefab_entity.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/scene.h"
#include "ecs/prefab_instances.h"
#include "io/scene/prefab.h"
#include "net/message_bodies.h"
#include "net/net_game.h"
#include "net/replication/names.h"
#include "net/replication/silence.h"
#include "net/replication/snapshot.h"
#include "net/wire/project_path.h"
#include "net/wire/protocol.h"
#include "net/wire/quantize.h"
#include "net/wire/schema.h"

namespace Vkm::Engine {

namespace {

constexpr float LEASE_SECONDS = 0.5f;  ///< How long a lease lasts after the last tick that reported it.

constexpr float DRAW_CATCH_UP = 6.0f;  ///< How fast the drawn position catches up with the simulated one, per second (Math::damp).

constexpr float MAX_TICK_JUMP_SECONDS = 2.0f * NET_LOADING_SECONDS;  ///< How far past the newest snapshot a new one may claim to be. No connection is silent for half as long.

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
    m_server = server;
    // The library repeats this Hello until the server answers.
    HelloBody hello;
    hello.schema      = NetSchema::fingerprint();
    hello.actionNames = m_game.actionNames;
    hello.world       = m_game.world;
    hello.tickRate    = static_cast<uint16_t>(m_game.tickRate);
    Network::BitWriter writer(m_payload, Network::MAX_PAYLOAD);
    hello.write(writer);
    return m_guest.connect(server, NET_PROTOCOL, m_payload.data(), m_payload.size());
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
    const auto lapsed = std::remove_if(
        m_prediction.leases.begin(),
        m_prediction.leases.end(),
        [](const Lease& lease) { return lease.ticks == 0; }
    );
    // These bodies go back to their interpolation tracks, which were kept all along.
    for (auto it = lapsed; it != m_prediction.leases.end(); ++it) {
        m_interpolation.setPaused(it->entity, false);
        m_prediction.released.push_back(it->entity);
    }
    m_prediction.leases.erase(lapsed, m_prediction.leases.end());
}

void NetClient::Prediction::drop(size_t count) {
    commands.erase(commands.begin(), commands.begin() + static_cast<std::ptrdiff_t>(count));
    positions.erase(positions.begin(), positions.begin() + static_cast<std::ptrdiff_t>(count));
}

void NetClient::beginTick(const InputCommand& command) {
    // With nothing to drive yet, there is nothing for the server to run it on.
    if (!m_localEntity) return;
    m_prediction.commands.push_back(command);
    m_prediction.positions.emplace_back(0.0f);
    if (m_prediction.commands.size() > m_game.history()) m_prediction.drop(1);
}

void NetClient::endTick(const Scene& scene, uint32_t tick) {
    const Transform* at = scene.tryGet<Transform>(m_localEntity);
    if (!at || m_prediction.commands.empty()) return;
    const size_t index = tick - m_prediction.commands.front().tick;
    if (index < m_prediction.positions.size()) m_prediction.positions[index] = at->position;
}

void NetClient::forgetWorld() {
    m_prediction.clear();
    m_interpolation.clear();
}

void NetClient::lease(const Scene& scene, const std::vector<EntityId>& entities) {
    for (EntityId entity : entities) {
        if (!entity || entity == m_localEntity) continue;
        // A leased entity runs in a replay too, and this end already simulates these.
        if (!m_names.names(scene, entity)) continue;
        if (runsAtEachEnd(scene, entity)) continue;

        const auto found = std::find_if(
            m_prediction.leases.begin(),
            m_prediction.leases.end(),
            [entity](const Lease& lease) { return lease.entity == entity; }
        );
        const float seconds = LEASE_SECONDS * static_cast<float>(m_game.tickRate);
        const auto ticks    = static_cast<uint32_t>(std::ceil(seconds));
        if (found != m_prediction.leases.end()) {
            found->ticks = ticks;
            continue;
        }
        m_prediction.leases.push_back({entity, ticks});
        m_prediction.acquired.push_back(entity);

        // Paused, as interpolation would fight the prediction. The body slides back to the track when the lease runs out.
        m_interpolation.setPaused(entity, true);
    }
}

void NetClient::restoreSaved(Scene& scene) {
    for (const Saved& saved : m_prediction.saved) {
        Transform* at = scene.tryGet<Transform>(saved.entity);
        if (!at) continue;
        *at = saved.transform;
        if (saved.hasBody) {
            if (Rigidbody* body = scene.tryGet<Rigidbody>(saved.entity)) *body = saved.body;
        }
        if (saved.hasController) {
            if (CharacterController* controller = scene.tryGet<CharacterController>(saved.entity)) {
                *controller = saved.controller;
            }
        }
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
        restoreSaved(scene);
        return;
    }
    m_prediction.warnedNoReplay = false;

    // The next answer can be for the same tick, and is compared with this one.
    const glm::vec3 authoritative = scene.get<Transform>(m_localEntity).position;
    const glm::vec3 predicted = std::exchange(
        m_prediction.positions[static_cast<size_t>(found - commands.begin())],
        authoritative
    );
    m_prediction.error = glm::length(authoritative - predicted);

    if (m_prediction.error <= rounding()) {
        restoreSaved(scene);
    } else {
        // endReplay() sets the drawn offsets, once the replay has run.
        m_prediction.replay.assign(found + 1, commands.end());
        m_prediction.corrected = true;
    }

    // Where a repeat ran in a command's place, the server still has to hear the command, for its edges.
    const uint32_t heard = m_prediction.heard;
    const auto needed = std::find_if(
        commands.begin(),
        found,
        [heard](const InputCommand& command) { return command.tick > heard; }
    );
    m_prediction.drop(static_cast<size_t>(needed - commands.begin()));
}

float NetClient::rounding() const {
    // Half a step of the answer, half of where a replay started, and half a step of the speed over the ticks since, along each axis.
    const float seconds = static_cast<float>(m_prediction.commands.size()) / static_cast<float>(m_game.tickRate);
    return glm::root_three<float>() * (Quantize::POSITION_STEP + 0.5f * Quantize::VELOCITY_STEP * seconds);
}

void NetClient::endReplay(const Scene& scene) {
    m_prediction.replaying = false;
    m_prediction.replay.clear();
    if (!std::exchange(m_prediction.corrected, false)) return;

    // Each body eases from where the player last saw it to where the replay put it.
    for (const Saved& saved : m_prediction.saved) {
        correctDraw(scene, saved.entity, saved.transform.position + drawOffsetFor(saved.entity));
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
    const float lag = roundTrip() + renderDelay() / static_cast<float>(m_game.tickRate);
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

void NetClient::interpolate(Scene& scene, float deltaTime) {
    std::vector<glm::vec3> before;
    before.reserve(m_prediction.released.size());
    for (EntityId entity : m_prediction.released) {
        const Transform* at = scene.tryGet<Transform>(entity);
        before.push_back(at ? at->position + drawOffsetFor(entity) : glm::vec3(0.0f));
    }

    m_interpolation.apply(scene, deltaTime);

    for (size_t i = 0; i < m_prediction.released.size(); ++i) {
        correctDraw(scene, m_prediction.released[i], before[i]);
    }
    m_prediction.released.clear();
}

bool NetClient::receive(Scene& scene) {
    using Kind = Network::Guest::Event::Kind;
    while (m_guest.poll(m_event)) {
        switch (m_event.kind) {
            case Kind::Welcome:
                if (!onWelcome(scene)) return false;
                break;
            case Kind::Refused:
                return onRefused();
            case Kind::Payload:
                if (!onPayload(scene)) return false;
                break;
            case Kind::Message:
                // The server never sends a message.
                break;
            case Kind::Leave:
                if (m_event.ending == Network::Ending::Goodbye) {
                    LOG_INFO("The server closed the game");
                    return end(NetEnd::ServerClosed);
                }
                LOG_ERROR(
                    "Lost the server: nothing heard for %.0f seconds",
                    static_cast<double>(Network::TIMEOUT_SECONDS)
                );
                return end(NetEnd::ServerSilent);
        }
    }
    return true;
}

bool NetClient::end(NetEnd why) {
    m_ending = why;
    return false;
}

bool NetClient::onPayload(Scene& scene) {
    // An empty payload is a keep-alive.
    if (m_event.bytes.empty()) return true;

    Network::BitReader reader(m_event.bytes.data(), m_event.bytes.size());
    NetMessage kind = NetMessage::Snapshot;
    if (!readKind(reader, kind)) return true;
    if (kind == NetMessage::Snapshot) onSnapshot(scene, reader);
    if (kind == NetMessage::World)    return onWorld(reader);
    return true;
}

bool NetClient::onWelcome(Scene& scene) {
    Network::BitReader reader(m_event.bytes.data(), m_event.bytes.size());
    WelcomeBody welcome;
    welcome.read(reader);

    // This end would otherwise say it is playing while it has no entity to drive.
    if (reader.failed() || welcome.player == NO_PLAYER) {
        LOG_ERROR("Welcome ended early or named no player; not joining");
        return end(NetEnd::BadWelcome);
    }
    // Another number than the server's, until this end has loaded the world that a World message names.
    const uint8_t generation = welcome.worldGeneration;
    m_worldGeneration = welcome.current ? generation : static_cast<uint8_t>(generation - 1);

    m_localPlayer = welcome.player;
    // The slot names an entity of the server's world, which this end has yet to load (completeWorld).
    if (!welcome.current) {
        LOG_INFO("Joined as player %u; loading the server's world", m_localPlayer);
        return true;
    }
    if (!claimLocalEntity(scene, welcome.slot)) return false;
    LOG_INFO("Joined as player %u, driving entity %u", m_localPlayer, welcome.slot);
    return true;
}

bool NetClient::onWorld(Network::BitReader& reader) {
    WorldBody world;
    world.read(reader);
    if (reader.failed()) return true;
    if (world.generation == m_worldGeneration) return true;  // already loaded here; the server may repeat the message until it hears so

    // The server chooses this path, so only a scene inside the project is opened.
    if (!isProjectJsonPath(world.path)) {
        LOG_ERROR(
            "The server moved to '%s', which is no scene inside the project; leaving",
            world.path.c_str()
        );
        return end(NetEnd::BadWorld);
    }
    if (m_world.named && m_world.generation == world.generation) return true;
    m_world = WorldToLoad{
        std::move(world.path),
        world.fingerprint,
        world.slot,
        world.generation,
        true,
        false
    };
    LOG_INFO("The server moved to '%s'; loading it", m_world.path.c_str());
    return true;
}

std::string NetClient::consumeSceneToLoad() {
    if (!m_world.named || m_world.consumed) return {};
    m_world.consumed = true;
    return m_world.path;
}

bool NetClient::completeWorld(Scene& scene) {
    const WorldToLoad world = m_world;
    m_world = WorldToLoad{};
    if (world.fingerprint != 0 && m_game.world != 0 && world.fingerprint != m_game.world) {
        LOG_ERROR(
            "Loaded '%s', but not as the server has it (%016llx here, %016llx there); leaving",
            world.path.c_str(),
            static_cast<unsigned long long>(m_game.world),
            static_cast<unsigned long long>(world.fingerprint)
        );
        return end(NetEnd::WrongWorld);
    }
    if (!claimLocalEntity(scene, world.slot)) return false;
    m_worldGeneration = world.generation;
    LOG_INFO("Playing on in '%s', driving entity %u", world.path.c_str(), world.slot);
    return true;
}

bool NetClient::claimLocalEntity(Scene& scene, uint32_t slot) {
    m_localEntity = m_names.claim(scene, slot);
    if (m_localEntity) return true;
    LOG_ERROR(
        "The server named slot %u for this end; the wire may name up to %u",
        slot,
        SlotAllocator::MAX_CLAIMED_INDEX
    );
    return end(NetEnd::BadSlot);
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
    m_refusal = refusal.reason;
    LOG_ERROR("Refused: %s", toString(m_refusal));
    if (m_refusal == NetRefusal::Mismatch) {
        LOG_ERROR("This end replicates: %s", NetSchema::describe().c_str());
    } else if (m_refusal == NetRefusal::TickRate) {
        LOG_ERROR(
            "This end ticks at %u a second; the project's tickRate must match the server's",
            m_game.tickRate
        );
    }
    return end(NetEnd::Refused);
}

void NetClient::savePredicted(Scene& scene, std::vector<DrawnFrom>& takenFrom) {
    m_prediction.saved.clear();
    const auto save = [&](EntityId entity) {
        const Transform* at = scene.tryGet<Transform>(entity);
        if (!at) return;
        Saved saved;
        saved.entity    = entity;
        saved.transform = *at;
        if (const Rigidbody* body = scene.tryGet<Rigidbody>(entity)) {
            saved.hasBody = true;
            saved.body    = *body;
        }
        if (const CharacterController* controller = scene.tryGet<CharacterController>(entity)) {
            saved.hasController = true;
            saved.controller    = *controller;
        }
        m_prediction.saved.push_back(saved);
    };
    save(m_localEntity);

    // A body leased since the last snapshot is left out: it still has its interpolated pose, and putting that back would keep the simulation behind by the interpolation delay.
    takenFrom.clear();
    for (const Lease& lease : m_prediction.leases) {
        const bool justTaken = std::find(
            m_prediction.acquired.begin(),
            m_prediction.acquired.end(),
            lease.entity
        ) != m_prediction.acquired.end();
        if (!justTaken) {
            save(lease.entity);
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

void NetClient::onSnapshot(Scene& scene, Network::BitReader& reader) {
    SnapshotHeader header;
    header.read(reader);
    // It describes a world this end does not have: the last one, or the next one before it is loaded.
    if (!reader.failed() && header.worldGeneration != m_worldGeneration) return;

    // A header cut short reads as zeros, and a server tick of zero would switch off the check in adoptServerTick().
    if (reader.failed()) {
        m_guest.refusePayload();
        return;
    }
    if (!adoptServerTick(header.serverTick)) return;
    m_interpolation.heard(header.serverTick);
    m_prediction.heard = header.heard;
    m_prediction.pacing.report(header.lowWater, roundTrip(), m_game.tickRate);

    std::vector<DrawnFrom> takenFrom;
    savePredicted(scene, takenFrom);

    // Before the read: a component the snapshot leaves out is the same as last time, and that must be the server's value, not the smoothed one.
    m_interpolation.restoreConfirmed(scene);

    m_touched.clear();
    m_lost.clear();
    const bool read = readSnapshot(scene, reader, m_names, &m_touched, &m_lost);

    // Also when the rest of the snapshot is malformed, as it names its losses first.
    for (const EntityId entity : m_lost) m_interpolation.forget(entity);

    if (!read) {
        // Refused, so that it is not acknowledged. The server never describes again what it believes this end has.
        m_guest.refusePayload();

        // The scene would otherwise keep half a snapshot in place of the prediction.
        restoreSaved(scene);

        if (!m_toldBadSnapshot) {
            LOG_ERROR(
                "A snapshot did not decode; waiting for the next one, and saying no more of any like it"
            );
        }
        m_toldBadSnapshot = true;
        return;
    }

    recordTouched(scene, header.serverTick);
    easeLeased(scene, takenFrom);

    // After the read, as the snapshot may have said that this end's entity is gone.
    if (scene.has<Transform>(m_localEntity)) reconcile(scene, header.confirmedTick);
    else                                     restoreSaved(scene);
}

void NetClient::recordTouched(const Scene& scene, uint32_t serverTick) {
    for (const EntityId entity : m_touched) {
        if (!scene.isAlive(entity)) continue;
        // The entity this end drives is predicted, not interpolated.
        if (entity == m_localEntity) continue;
        const Transform* at = scene.tryGet<Transform>(entity);
        if (!at) continue;
        m_interpolation.record(entity, serverTick, at->position, at->rotation);
    }
}

void NetClient::easeLeased(const Scene& scene, const std::vector<DrawnFrom>& takenFrom) {
    for (const DrawnFrom& taken : takenFrom) correctDraw(scene, taken.entity, taken.drawn);
    m_prediction.acquired.clear();
}

void NetClient::send() {
    // The library repeats the Hello by itself.
    if (m_localPlayer == NO_PLAYER) return;

    Network::BitWriter writer(m_payload, Network::MAX_PAYLOAD);
    writeKind(writer, NetMessage::Command);

    CommandPreamble preamble;
    preamble.worldGeneration = m_worldGeneration;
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
    if (!root) return;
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
    for (uint32_t type = 0; type < types.size(); ++type) {
        const NetType& row = types[type];
        if (!row.has(scene, root)) continue;
        std::vector<uint8_t> bytes;
        Network::BitWriter writer(bytes, Network::UdpSocket::MAX_DATAGRAM);
        row.encode(scene, root, writer);
        said.emplace_back(type, std::move(bytes));
    }

    // The server never sends the pose of some roots, such as a static body.
    if (!scene.has<Transform>(root)) scene.add(root, Transform{spawn.at});
    scene.add(root, PrefabInstance{spawn.prefab, {}});

    const Prefab::BuiltSlots* slots = spawn.slots.empty() ? nullptr : &spawn.slots;
    if (!Prefab::instantiateInto(scene, resources, PrefabInstance{spawn.prefab, {}}, root, {slots})) {
        // The root stays, as the server still has an entity at this slot.
        LOG_ERROR("The server built '%s' and this end could not", spawn.prefab.c_str());
        scene.remove<PrefabInstance>(root);
    }

    // This end wrote these bytes, so a slot in them is one of its own.
    auto bySlot = [&](uint32_t slot) { return scene.liveAt(slot); };
    const EntityResolver resolve(bySlot);
    for (const auto& [type, bytes] : said) {
        Network::BitReader reader(bytes.data(), bytes.size());
        types[type].decode(scene, root, reader, resolve);
    }

    // Some slot was already taken here.
    if (slots && Prefab::builtSlotsOf(scene, root) != spawn.slots) {
        LOG_WARNING(
            "'%s' (slot %u here) was not built into every slot the server used; a later spawn may "
                "find one taken",
            spawn.prefab.c_str(),
            root.slot()
        );
    }
}

std::string NetClient::describe() const {
    char line[320];
    if (!isPlaying()) {
        std::snprintf(line, sizeof(line), "joining %s", m_server.toString().c_str());
        return line;
    }
    const Network::Link link = m_guest.link();
    std::snprintf(
        line,
        sizeof(line),
        "player %u, ping %.0f ms (+/- %.0f), losing %.1f%%, prediction out "
            "by %.0f mm, drawing %.0f ticks behind, smoothing %zu entities, "
            "server queue low %.1f aiming at %.1f, ticking %+.1f%%",
        m_localPlayer,
        link.roundTrip * 1000.0f,
        link.roundTripVariation * 1000.0f,
        link.lossFraction * 100.0f,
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
