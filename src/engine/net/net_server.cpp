#define VKM_LOG_CATEGORY "NET"

#include "net/net_server.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <utility>

#include "vkm_log/assert.h"
#include "vkm_log/logger.h"

#include "base/container/slot_allocator.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/scene/name.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/settings/physics_settings.h"
#include "ecs/settings/weather_course.h"
#include "io/project/tick_rate.h"
#include "net/latency/command_buffer.h"
#include "net/latency/command_packet.h"
#include "net/latency/ground.h"
#include "net/latency/pacing.h"
#include "net/latency/timing.h"
#include "net/message_bodies.h"
#include "net/net_game.h"
#include "net/replication/silence.h"
#include "net/wire/codecs.h"
#include "net/wire/project_path.h"
#include "net/wire/schema.h"

namespace Vkm::Engine {

namespace {

// A slot past the last that a client makes is left out, which NetSnapshotStats::entitiesUnmade reports.
uint32_t sayableSlot(EntityId entity) {
    return entity.slot() <= SlotAllocator::MAX_CLAIMED_INDEX ? entity.slot() : 0u;
}

// The body that carries who stands on `ground`, and that their own end draws later than this end has it. That end simulates a loose body itself, so for one the answer is what holds it up.
EntityId carrierOf(const Scene& scene, EntityId ground) {
    for (size_t left = scene.count<Rigidbody>(); left > 0; --left) {
        const Rigidbody* body = scene.tryGet<Rigidbody>(ground);
        if (!body || body->motion == Physics::Motion::Static || movesAtEachEnd(scene, ground)) return {};
        if (body->motion == Physics::Motion::Kinematic || scene.has<CharacterController>(ground)) return ground;
        // One that floats or flies touches nothing but what lies on it.
        ground = body->supportNormal.y > 0.0f ? body->supportBody : EntityId{};
    }
    return {};
}

// Whether a character off its ground for `seconds` has been so for longer than a jump takes to come down as high as it began.
bool isJumpOver(const Scene& scene, const CharacterController& walk, float seconds) {
    // Not what pulls this character, as a game eases that for one that glides.
    const float pull = -scene.physics().gravity.y;
    return pull <= 0.0f || seconds * pull > 2.0f * walk.jumpSpeed;
}

} // namespace

// Made anew for each player. State left over would describe changes to a world that the next one never had.
struct NetServer::Seat {
    explicit Seat(const NetGame& game)
        : baseline(1 + static_cast<uint32_t>(game.history() * snapshotRate(game.tickRate) / game.tickRate))
        , commands(queueMost(game.tickRate), game.history())
    {
    }

    Network::PeerId  peer = Network::NO_PEER;  ///< Its connection at the host.
    NetBaseline      baseline;
    NetCommandBuffer commands;
    InputCommand     current;                  ///< What this player's entity runs this tick.
    PlayerId         id   = NO_PLAYER;         ///< Never NO_PLAYER once the seat is made.
    EntityId         entity;                   ///< Null while the player drives nothing.

    EntityId ground;         ///< What carries its character (carrierOf), found from what that stands on, and for as long as a jump lasts from what it left. Null for none.
    uint32_t stoodTick = 0;  ///< The last tick in which it stood there.
    uint8_t  teleports = 0;  ///< Its body's Rigidbody::teleports then.

    uint8_t driveGeneration = 0;  ///< Counts the entities it was given to drive. A client begins at zero, with none.

    bool toldGone      = false;  ///< That what this player drove is gone.
    bool toldSilent    = false;  ///< That this player drives an entity kept off the wire.
    bool toldMalformed = false;  ///< Once, as the player decides how often it sends.

    uint8_t worldGeneration = 0;  ///< Of the world this client last said it has loaded.

    uint32_t weather   = 0;  ///< Which weather of the world its snapshots say or said (WeatherForecast::changes); 0 for none yet.
    uint64_t weatherIn = 0;  ///< The first snapshot that said it (NetBaseline::Pending::order), or 0 once the client has confirmed one that did.

    double   renderTick    = 0.0;  ///< The server tick this client was drawing when it had just made the command of tick drewAtCommand.
    uint32_t drewAtCommand = 0;    ///< The client tick of the newest command in the packet that said so.
};

NetServer::NetServer(
    const NetGame& game,
    uint32_t maxPlayers,
    const NetSession::SpawnPlayer& spawn,
    const NetSession::DespawnPlayer& despawn
)
    : m_game(game)
    , m_spawn(spawn)
    , m_despawn(despawn)
    , m_rewind(game.history())
    , m_maxPlayers(maxPlayers)
{
    m_payload.reserve(Network::MAX_PAYLOAD);
}

NetServer::~NetServer() = default;

bool NetServer::open(uint16_t port) {
    // Every seat's commands of the longest frame wait for the next update, and no more is read in one.
    const float backlog = std::ceil(static_cast<float>(m_maxPlayers) * NET_COMMAND_RATE * Config::MAX_FRAME_ACCUMULATOR);
    return m_host.open(port, NET_PROTOCOL, std::max(static_cast<size_t>(backlog), size_t{1}));
}

void NetServer::beginTick(uint32_t tick) {
    m_worldBegun = true;
    for (auto& seat : m_seats) {
        seat->current = seat->commands.next(tick);
    }
}

void NetServer::endTick(const Scene& scene, uint32_t tick) {
    // Only players are rewound, and what carries the one who shoots.
    const auto record = [&](EntityId entity) {
        const Transform* at = scene.tryGet<Transform>(entity);
        if (!at) return true;
        const Rigidbody* body  = scene.tryGet<Rigidbody>(entity);
        const uint8_t    jumps = body ? body->teleports : uint8_t{0};
        m_rewind.record(entity, tick, at->position, at->rotation, jumps);
        return true;
    };
    for (const auto& seat : m_seats) {
        record(seat->entity);
        followGround(scene, *seat, tick);
        HierarchyOperations::forSelfAndAncestors(scene, seat->ground, record);
    }
    m_rewind.dropGone(tick);
}

void NetServer::followGround(const Scene& scene, Seat& seat, uint32_t tick) {
    const CharacterController* walk = scene.tryGet<CharacterController>(seat.entity);
    const Rigidbody* body = scene.tryGet<Rigidbody>(seat.entity);
    // One with a parent is said as it counts from that, so nothing else carries it.
    if (!walk || !body || HierarchyOperations::parentOf(scene, seat.entity)) {
        seat.ground = {};
        return;
    }
    const bool  jumped = std::exchange(seat.teleports, body->teleports) != body->teleports;
    const float off    = static_cast<float>(tick - seat.stoodTick) / static_cast<float>(m_game.tickRate);
    if (walk->groundEntity || jumped) {
        seat.ground    = walk->groundEntity;
        seat.stoodTick = tick;
    } else if (isJumpOver(scene, *walk, off)) {
        // Who climbs or flies on does not come down on it.
        seat.ground = {};
    }
    seat.ground = carrierOf(scene, seat.ground);
}

const InputCommand* NetServer::commandFor(EntityId entity) const {
    const Seat* seat = driverOf(entity);
    return seat ? &seat->current : nullptr;
}

PlayerId NetServer::playerOf(EntityId entity) const {
    const Seat* seat = driverOf(entity);
    return seat ? seat->id : NO_PLAYER;
}

NetServer::Seat* NetServer::driverOf(EntityId entity) const {
    if (!entity) return nullptr;
    for (const auto& seat : m_seats) {
        if (seat->entity == entity) return seat.get();
    }
    return nullptr;
}

bool NetServer::letDrive(PlayerId player, EntityId entity) {
    const auto theirs = std::find_if(
        m_seats.begin(),
        m_seats.end(),
        [player](const std::unique_ptr<Seat>& seat) { return seat->id == player; }
    );
    if (theirs == m_seats.end()) return false;
    if ((*theirs)->entity == entity) return true;
    if (Seat* other = driverOf(entity)) drive(*other, {});
    drive(**theirs, entity);
    return true;
}

void NetServer::drive(Seat& seat, EntityId entity) {
    seat.entity = entity;
    seat.ground = {};
    ++seat.driveGeneration;
    // Not dropped, as the client counts on the ticks it has sent.
    seat.commands.clearInput();
    seat.current.clearInput();
}

void NetServer::forgetWorld() {
    m_rewind.clear();
    m_rewound.clear();

    // The baselines are keyed by entity id too.
    for (auto& seat : m_seats) {
        seat->baseline.clear();
        seat->ground  = {};
        seat->weather = 0;
    }
}

void NetServer::receive(Scene& scene, ResourceManager& resources) {
    using Kind = Network::Host::Event::Kind;
    while (m_host.poll(m_event)) {
        if (m_event.kind == Kind::Join) {
            greet(scene, resources);
            continue;
        }
        Seat* seat = seatOf(m_event.peer);
        if (!seat) continue;
        const bool told = m_event.ending == Network::Ending::Goodbye;
        switch (m_event.kind) {
            case Kind::Payload: readPayload(*seat); break;
            case Kind::Message: m_messages.push_back({seat->id, seat->entity, m_event.bytes}); break;
            case Kind::Leave:   dropSeat(scene, resources, seat->peer, told ? "said goodbye" : "stopped answering"); break;
            case Kind::Join:    break;  // greeted above
        }
    }
}

void NetServer::readPayload(Seat& seat) {
    for (uint16_t sequence : m_event.acknowledged) {
        if (seat.baseline.confirm(sequence) >= seat.weatherIn) seat.weatherIn = 0;
    }
    // An empty payload is a keep-alive.
    if (m_event.bytes.empty()) return;

    Network::BitReader reader(m_event.bytes.data(), m_event.bytes.size());
    NetMessage kind = NetMessage::Command;
    if (readKind(reader, kind) && kind == NetMessage::Command) {
        acceptCommands(seat, reader);
        return;
    }
    if (!seat.toldMalformed) {
        LOG_ERROR("Player %u sent a payload that is no command packet; any more are dropped unsaid", seat.id);
    }
    seat.toldMalformed = true;
}

void NetServer::acceptCommands(Seat& seat, Network::BitReader& reader) {
    CommandPreamble preamble;
    preamble.read(reader);
    if (reader.failed()) return;

    // The player has now loaded the session's world, so from here on a long silence is not a load.
    const bool current = preamble.worldGeneration == m_worldGeneration;
    if (current && seat.worldGeneration != m_worldGeneration) {
        m_host.setTimeout(seat.peer, Network::TIMEOUT_SECONDS);
    }
    seat.worldGeneration = preamble.worldGeneration;

    std::vector<InputCommand>& commands = m_received;
    if (!readCommands(reader, m_game.actionCount, commands)) {
        if (!seat.toldMalformed) {
            LOG_ERROR(
                "Player %u sent a command packet that did not decode; any more are dropped unsaid",
                seat.id
            );
        }
        seat.toldMalformed = true;
        return;
    }
    // Made before the client heard which entity it drives now.
    if (preamble.driveGeneration != seat.driveGeneration) {
        for (InputCommand& command : commands) command.clearInput();
    }
    // Commands made for the last world would drive the entity the player has in the new one.
    if (current) seat.commands.accept(commands);

    // The tick the client was drawing belongs to its newest command.
    if (!current || commands.empty()) return;
    seat.renderTick    = preamble.drawnTick;
    seat.drewAtCommand = commands.back().tick;
}

bool NetServer::vetHello(const HelloBody& hello) {
    if (hello.schema != NetSchema::fingerprint()) {
        return turnAway(NetRefusal::Mismatch, "a different build or project. This end replicates: " + NetSchema::describe());
    }

    // A client predicts with the numbers and the code of its version, and a command has one field for each action, in their order.
    if (hello.game != m_game.fingerprint()) {
        return turnAway(NetRefusal::Mismatch, "it is not version '" + m_game.version + "' of this game, or lists other input actions");
    }

    // Whoever stands in another world is seated and told which scene to load, and compares that one (NetClient::completeWorld).
    if (!loadedCurrentWorld(hello) && !isProjectJsonPath(m_game.worldPath)) {
        return turnAway(NetRefusal::Mismatch, "it is in another world, and this one has no scene file that it could be told to load");
    }

    // A command is one tick, and NetPacing changes the rate by NetPacing::MAX_DILATION at most.
    if (hello.tickRate != m_game.tickRate) {
        const std::string theirs = std::to_string(hello.tickRate);
        const std::string ours   = std::to_string(m_game.tickRate);
        return turnAway(NetRefusal::TickRate, "it ticks at " + theirs + " a second and this game at " + ours);
    }

    if (m_seats.size() >= m_maxPlayers) {
        ++m_refusedFull;
        refuse(NetRefusal::Full);
        return false;
    }
    return true;
}

bool NetServer::turnAway(NetRefusal reason, const std::string& why) {
    if (m_refusedMismatch++ == 0) LOG_ERROR("Refusing %s: %s", m_event.from.toString().c_str(), why.c_str());
    refuse(reason);
    return false;
}

bool NetServer::loadedCurrentWorld(const HelloBody& hello) const {
    // A world that comes from no file has the fingerprint zero, and is not compared.
    return m_game.world == 0 || hello.world == 0 || hello.world == m_game.world;
}

void NetServer::greet(Scene& scene, ResourceManager& resources) {
    Network::BitReader reader(m_event.bytes.data(), m_event.bytes.size());
    HelloBody          hello;
    hello.read(reader);
    // A Hello that does not decode gets no answer, and the guest says Hello again.
    if (reader.failed() || !vetHello(hello)) return;
    const bool current = loadedCurrentWorld(hello);

    // The number is used up only when the game accepts the join.
    const PlayerId id     = freePlayerId();
    const EntityId entity = id != NO_PLAYER ? spawnFor(scene, resources, id) : EntityId{};
    if (!entity) {
        // Its behaviors start with the first tick, and one of a menu can send the server on. A guest without an answer asks again.
        if (!m_worldBegun) return;
        // The first alone, as in turnAway().
        if (m_declined++ == 0) {
            LOG_INFO(
                "Refusing %s: the game gave it nothing to drive in '%s'",
                m_event.from.toString().c_str(),
                m_game.worldPath.c_str()
            );
        }
        refuse(NetRefusal::Declined);
        return;
    }

    auto seat = std::make_unique<Seat>(m_game);
    seat->id = id;
    drive(*seat, entity);
    // With another number, the client is told which world to load before anything in it is described.
    seat->worldGeneration = current ? m_worldGeneration : static_cast<uint8_t>(m_worldGeneration - 1);
    // The client has the world as it was loaded, so it must be told which of those entities are gone.
    for (const EntityId loaded : m_game.loaded) seat->baseline.seed(loaded);

    WelcomeBody welcome;
    welcome.player          = id;
    welcome.worldGeneration = m_worldGeneration;
    welcome.current         = current;
    Network::BitWriter writer(m_payload, Network::MAX_PAYLOAD);
    welcome.write(writer);
    seat->peer = m_host.admit(m_event, m_payload.data(), m_payload.size());
    if (seat->peer == Network::NO_PEER) {
        // The host has logged why. The guest gets no answer, and says Hello again.
        m_despawn(scene, resources, id, entity);
        return;
    }
    m_nextPlayer = static_cast<PlayerId>(id + 1);
    // It may be silent for as long as a load takes.
    if (!current) m_host.setTimeout(seat->peer, NET_LOADING_SECONDS);

    LOG_INFO(
        "Player %u joined from %s, driving %s (%zu of %u seats)",
        seat->id,
        m_event.from.toString().c_str(),
        described(scene, seat->entity).c_str(),
        m_seats.size() + 1,
        m_maxPlayers
    );
    m_seats.push_back(std::move(seat));
}

EntityId NetServer::spawnFor(Scene& scene, ResourceManager& resources, PlayerId player) {
    const EntityId entity = m_spawn ? m_spawn(scene, resources, player) : EntityId{};
    const Seat*    other  = driverOf(entity);
    if (!other) return entity;
    LOG_ERROR(
        "The game gave player %u %s, which player %u drives; an entity has one driver, so player %u gets no seat",
        player,
        described(scene, entity).c_str(),
        other->id,
        player
    );
    return {};
}

PlayerId NetServer::freePlayerId() const {
    // The count wraps around, so it can meet NO_PLAYER or a number that a player still has.
    PlayerId id = m_nextPlayer;
    for (uint32_t tried = 0; tried <= std::numeric_limits<PlayerId>::max(); ++tried, ++id) {
        if (id == NO_PLAYER) continue;
        const bool held = std::any_of(
            m_seats.begin(),
            m_seats.end(),
            [id](const std::unique_ptr<Seat>& seat) { return seat->id == id; }
        );
        if (!held) return id;
    }
    return NO_PLAYER;
}

void NetServer::refuse(NetRefusal reason) {
    Network::BitWriter writer(m_payload, Network::MAX_PAYLOAD);
    RefuseBody{reason}.write(writer);
    m_host.refuse(m_event, m_payload.data(), m_payload.size());
}

void NetServer::sendPayload(Seat& seat, const Network::BitWriter& writer) {
    VKM_ASSERT(
        !writer.overflowed(),
        "every payload but a snapshot fits a datagram, and a snapshot that does not is not sent"
    );
    m_host.send(seat.peer, m_payload.data(), m_payload.size());
}

void NetServer::sendWorld(Seat& seat) {
    WorldBody world;
    world.generation  = m_worldGeneration;
    world.fingerprint = m_game.world;
    world.path        = m_game.worldPath;

    Network::BitWriter writer(m_payload, Network::MAX_PAYLOAD);
    writeKind(writer, NetMessage::World);
    world.write(writer);
    sendPayload(seat, writer);
}

void NetServer::changeWorld(Scene& scene, ResourceManager& resources) {
    const bool hasFile = isProjectJsonPath(m_game.worldPath);
    if (!hasFile) {
        LOG_ERROR(
            "The world was replaced with no scene its players can be told to load ('%s'); they are let go",
            m_game.worldPath.c_str()
        );
    }
    ++m_worldGeneration;
    m_worldBegun = false;
    // Every seat before the first spawn: the ids of the new world can repeat those of the old one, and a spawn asks which entities are driven.
    for (auto& seat : m_seats) {
        seat->entity = {};
        seat->commands.clear();
    }
    // In the order they joined, as at first. Where a seat is dropped, the next one moves to its place.
    for (size_t i = 0; i < m_seats.size();) {
        Seat& seat = *m_seats[i];
        // The client has the world as it was loaded, so it must be told which of those entities are gone.
        for (const EntityId loaded : m_game.loaded) seat.baseline.seed(loaded);
        const EntityId entity = hasFile ? spawnFor(scene, resources, seat.id) : EntityId{};
        if (!entity) {
            const Network::PeerId peer = seat.peer;
            // With no scene to go to, the game never said that it has no place for this one.
            if (hasFile) {
                Network::BitWriter writer(m_payload, Network::MAX_PAYLOAD);
                writeKind(writer, NetMessage::Declined);
                sendPayload(seat, writer);
            }
            dropSeat(scene, resources, peer, hasFile ? "it has no place in the new world" : "the new world has no scene file that it could be told to load");
            m_host.drop(peer);
            continue;
        }
        drive(seat, entity);
        // The player may be silent while it loads the new world.
        m_host.setTimeout(seat.peer, NET_LOADING_SECONDS);
        ++i;
    }
    const char* path = m_game.worldPath.c_str();
    LOG_INFO("Moved the session to '%s'; %zu player(s) told to follow", path, m_seats.size());
}

void NetServer::dropSeat(Scene& scene, ResourceManager& resources, Network::PeerId peer, const char* why) {
    const auto found = std::find_if(
        m_seats.begin(),
        m_seats.end(),
        [peer](const std::unique_ptr<Seat>& seat) { return seat->peer == peer; }
    );
    if (found == m_seats.end()) return;
    const Seat& seat = **found;
    LOG_INFO("Player %u left: %s", seat.id, why);
    const EntityId entity = scene.isAlive(seat.entity) ? seat.entity : EntityId{};
    m_despawn(scene, resources, seat.id, entity);
    // Their messages go too, as DespawnPlayer has already run.
    const PlayerId id = seat.id;
    const auto theirs = [id](const PlayerMessageEvent& said) { return said.player == id; };
    m_messages.erase(std::remove_if(m_messages.begin(), m_messages.end(), theirs), m_messages.end());
    m_seats.erase(found);
}

NetServer::Seat* NetServer::seatOf(Network::PeerId peer) {
    const auto held   = [peer](const std::unique_ptr<Seat>& seat) { return seat->peer == peer; };
    const auto found  = std::find_if(m_seats.begin(), m_seats.end(), held);
    const bool seated = VKM_GUARD(
        found != m_seats.end(),
        "the host named peer %llu, which holds no seat",
        static_cast<unsigned long long>(peer)
    );
    return seated ? found->get() : nullptr;
}

void NetServer::send(Scene& scene, uint32_t tick) {
    NetSnapshotStats frame;

    // The host gives a seat no sequence number until a packet from it shows that the Welcome arrived.
    const auto answered = [this](const std::unique_ptr<Seat>& seat) {
        return m_host.nextSequence(seat->peer) != 0;
    };
    if (std::none_of(m_seats.begin(), m_seats.end(), answered)) {
        m_lastSnapshot = frame;
        return;
    }

    // Once for all seats, as it depends on the world alone.
    m_silence.build(scene);
    fitScalesToTheWire(scene);

    for (auto& seat : m_seats) {
        // Before the Welcome arrives, the client does not know which entity is its own, and would interpolate it.
        if (!answered(seat)) continue;

        // Until the client has loaded the world, nothing in it is described.
        if (seat->worldGeneration != m_worldGeneration) {
            sendWorld(*seat);
            continue;
        }

        const NetSnapshotStats one = sendSnapshot(scene, *seat, tick);

        // The entities considered and unmade are the same for every seat.
        frame.entitiesConsidered = one.entitiesConsidered;
        frame.entitiesWritten    += one.entitiesWritten;
        frame.componentsWritten  += one.componentsWritten;
        frame.entitiesDeferred   += one.entitiesDeferred;
        frame.entitiesLost       += one.entitiesLost;
        frame.bytesWritten       += one.bytesWritten;
        frame.oversized          |= one.oversized;
        frame.entitiesUnmade = one.entitiesUnmade;
        if (one.tooLarge) frame.tooLarge = one.tooLarge;
    }
    logLeftOut(scene, frame);
    m_lastSnapshot = frame;
}

void NetServer::logLeftOut(const Scene& scene, const NetSnapshotStats& frame) {
    if (frame.entitiesUnmade > 0 && !std::exchange(m_toldUnmade, true)) {
        LOG_ERROR(
            "%u entities hold slots past %u, the most a client makes, so are left out of every snapshot",
            frame.entitiesUnmade,
            SlotAllocator::MAX_CLAIMED_INDEX
        );
    }
    if (frame.tooLarge && !std::exchange(m_toldTooLarge, true)) {
        LOG_ERROR(
            "%s is too large for a snapshot, which is one packet and always holds the player's own "
                "entity, so it is not sent; shorten its lists, or spread them over more entities",
            described(scene, frame.tooLarge).c_str()
        );
    }

    const std::vector<NetType>& types = NetSchema::types();
    for (uint32_t type = 0; type < types.size(); ++type) {
        const uint32_t bit = 1u << type;
        if (!(frame.oversized & bit) || (m_toldOversized & bit)) continue;
        m_toldOversized |= bit;
        LOG_ERROR(
            "Component '%s' encodes past the %u bytes one may take on the wire, so it is left out of "
                "every snapshot that would describe it",
            types[type].name.c_str(),
            MAX_COMPONENT_BYTES
        );
    }
}

void NetServer::logGone(PlayerId player) {
    LOG_INFO(
        "Player %u's entity is gone: the player drives nothing until the game gives it another "
            "(NetSession::letDrive)",
        player
    );
}

NetSnapshotStats NetServer::sendSnapshot(Scene& scene, Seat& seat, uint32_t tick) {
    if (seat.entity && !scene.isAlive(seat.entity)) {
        drive(seat, {});
        // Once, as a game may mean it each time a player is out.
        if (!std::exchange(seat.toldGone, true)) logGone(seat.id);
    }
    const NetSilence silence = m_silence.of(seat.entity);
    if (silence != NetSilence::None && !std::exchange(seat.toldSilent, true)) {
        // Not an error, as a spectator may drive a camera of its own.
        LOG_WARNING(
            "Player %u drives %s, which is off the wire (%s): what this player predicts of it is never "
                "corrected, and no other player sees it move",
            seat.id,
            described(scene, seat.entity).c_str(),
            explain(silence).label
        );
    }

    // A snapshot is known by the sequence number of the packet that carries it.
    const uint16_t sequence = m_host.nextSequence(seat.peer);

    Network::BitWriter writer(m_payload, Network::MAX_PAYLOAD);
    SnapshotHeader header;
    header.worldGeneration = m_worldGeneration;
    header.driveGeneration = seat.driveGeneration;
    header.slot            = sayableSlot(seat.entity);
    header.ground          = sayableSlot(seat.ground);
    header.serverTick      = tick;
    header.confirmedTick   = seat.commands.newestRunTick();
    header.heard           = seat.commands.heardTick();
    header.lowWater        = seat.commands.settle();
    const WeatherForecast* forecast = scene.findState<WeatherForecast>();
    if (forecast && std::exchange(seat.weather, forecast->changes) != forecast->changes) {
        seat.weatherIn = seat.baseline.nextOrder();
    }
    if (forecast && seat.weatherIn != 0) header.weather = forecast->course;
    writeKind(writer, NetMessage::Snapshot);
    header.write(writer);

    // What the headers leave of one datagram. What does not fit waits for a later snapshot.
    NetBudget budget;
    budget.bytes = static_cast<uint32_t>(Network::MAX_PAYLOAD - writer.byteCount());
    budget.owner = seat.entity;

    const NetSnapshotStats cost =
        writeSnapshot(scene, m_silence, tick, sequence, budget, seat.baseline, writer);

    // The budget above is sized so this cannot happen.
    if (writer.overflowed()) {
        LOG_ERROR(
            "A snapshot did not fit the %u bytes it was budgeted; sending nothing to player %u this tick",
            budget.bytes,
            seat.id
        );
        return cost;
    }

    m_host.send(seat.peer, m_payload.data(), m_payload.size());
    return cost;
}

void NetServer::fitScalesToTheWire(Scene& scene) {
    scene.forEach<Transform>([&](EntityId entity, Transform& at) {
        if (m_silence.of(entity) != NetSilence::None) return;
        const glm::vec3 said = netScale(at.scale);
        // NaN equals nothing, so a scale that has one does not return here.
        if (said == at.scale) return;
        if (!m_warnedScale) {
            m_warnedScale = true;
            LOG_WARNING(
                "%s has a scale the wire cannot carry; it is held to %.0f either "
                    "way, here as on every client, and so is any like it",
                described(scene, entity).c_str(),
                static_cast<double>(NET_MAX_SCALE)
            );
        }
        at.scale = said;
    });
}

void NetServer::rewind(Scene& scene, EntityId shooter) {
    m_rewound.clear();

    // A shooter no seat drives is judged against the present.
    const Seat* firing = driverOf(shooter);
    if (!firing) return;

    // The command that runs now was aimed that many ticks before the reported moment.
    const double queued = static_cast<double>(firing->drewAtCommand)
        - static_cast<double>(firing->commands.newestRunTick());
    // The client only claims this moment. One outside the poses remembered gets the nearest of them.
    const double drawn = firing->renderTick - queued;

    const auto poseAt = [this](double tick) {
        return [this, tick](EntityId part, Transform& at) { m_rewind.poseAt(part, tick, at.position, at.rotation); };
    };
    const auto rewindOne = [&](EntityId entity) {
        Transform* at = scene.tryGet<Transform>(entity);
        if (!at) return true;
        m_rewound.push_back({entity, *at});
        poseAt(drawn)(entity, *at);
        return true;
    };

    // The shooter's own end drew it on its ground, and that where it was then.
    const glm::mat4 now  = groundPose(scene, firing->ground, poseAt(std::numeric_limits<double>::max()));
    const glm::mat4 then = groundPose(scene, firing->ground, poseAt(drawn));
    if (Transform* at = scene.tryGet<Transform>(shooter)) {
        m_rewound.push_back({shooter, *at});
        at->position = glm::vec3(carriedAlong(now, then) * glm::dvec4(at->position, 1.0));
    }
    HierarchyOperations::forSelfAndAncestors(scene, firing->ground, rewindOne);
    for (const auto& seat : m_seats) {
        if (seat->entity != shooter) rewindOne(seat->entity);
    }
}

void NetServer::restore(Scene& scene) {
    // The last first, as another player can be the shooter's ground and so be in it twice.
    for (auto was = m_rewound.rbegin(); was != m_rewound.rend(); ++was) {
        if (Transform* at = scene.tryGet<Transform>(was->entity)) *at = was->transform;
    }
    m_rewound.clear();
}

std::vector<PlayerMessageEvent> NetServer::drainMessages() {
    std::vector<PlayerMessageEvent> drained;
    drained.swap(m_messages);
    return drained;
}

std::string NetServer::describe() const {
    float worst = 0.0f;
    double worstLoss = 0.0;
    uint32_t repeated = 0;
    uint32_t skipped  = 0;
    for (const auto& seat : m_seats) {
        const Network::Link link = m_host.link(seat->peer);
        const uint64_t sent = link.packetsTaken + link.packetsMissed;
        worst     = std::max(worst, link.roundTrip);
        worstLoss = std::max(worstLoss, sent > 0 ? static_cast<double>(link.packetsMissed) / sent : 0.0);
        repeated += seat->commands.repeatedTicks();
        skipped  += seat->commands.skippedCommands();
    }

    char line[320];
    std::snprintf(
        line,
        sizeof(line),
        "serving on %u, %zu player(s), worst ping %.0f ms, "
            "worst loss since joining %.1f%%, last round %u B for %u entries of %u "
            "entities (%u deferred), refused %u mismatched, %u full and %u declined, "
            "%u ticks run on a repeat and %u commands skipped",
        m_host.localPort(),
        m_seats.size(),
        worst * 1000.0f,
        worstLoss * 100.0,
        m_lastSnapshot.bytesWritten,
        m_lastSnapshot.entitiesWritten,
        m_lastSnapshot.entitiesConsidered,
        m_lastSnapshot.entitiesDeferred,
        m_refusedMismatch,
        m_refusedFull,
        m_declined,
        repeated,
        skipped
    );
    return line;
}

} // namespace Vkm::Engine
