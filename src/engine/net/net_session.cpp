#define VKM_LOG_CATEGORY "NET"

#include "net/net_session.h"

#include <algorithm>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "vkm_log/assert.h"
#include "vkm_log/logger.h"
#include "vkm_network/address.h"
#include "vkm_network/link.h"
#include "vkm_platform/process/child_process.h"

#include "base/event/event_bus.h"
#include "base/profiler.h"
#include "ecs/component/net/net_spawn.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/prefab_instances.h"
#include "ecs/scene.h"
#include "input/input_command.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/prefab.h"
#include "net/latency/command_packet.h"
#include "net/net_client.h"
#include "net/net_events.h"
#include "net/net_game.h"
#include "net/net_server.h"
#include "net/replication/names.h"
#include "net/replication/silence.h"
#include "net/wire/codecs.h"
#include "net/wire/project_path.h"
#include "net/wire/protocol.h"
#include "net/wire/schema.h"

namespace Vkm::Engine {

namespace {

const InputCommand NO_COMMAND{};  ///< For an entity that no player drives.

const std::vector<InputCommand> NO_REPLAY;  ///< For a session that is no client.

constexpr uint32_t CLIENT_SLOT_ROOM = 1024;  ///< How many slots a client leaves free for the server, on top of twice those its world uses.

constexpr uint64_t NO_WORLD = UINT64_MAX;  ///< No world has been seen yet.

constexpr uint32_t LOOPBACK = 0x7F000001u;  ///< Where a server started beside this program takes this end.

// A shipped game does not log the session's state every second.
#if VKM_SHIPPING
constexpr bool LOGS_STATE = false;
#else
constexpr bool LOGS_STATE = true;
#endif
constexpr float STATE_LOG_SECONDS = 1.0f;

static_assert(Config::MAX_LAG <= Network::TIMEOUT_SECONDS, "no connection lives to have a longer lag");

void offsetDrawn(Scene& scene, EntityId entity, const glm::vec3& by) {
    if (Transform* at = scene.tryGet<Transform>(entity)) at->position += by;
}

// For a game without a DespawnPlayer.
void destroyDriven(Scene& scene, ResourceManager&, PlayerId, EntityId entity) {
    if (entity) scene.destroyEntity(entity);
}

} // namespace

const char* toString(NetEnd ending) {
    switch (ending) {
        case NetEnd::None:            return "nothing ended";
        case NetEnd::NoGame:          return "this end was given no game to play";
        case NetEnd::OfflineOnly:     return "this end plays offline only";
        case NetEnd::NoSeats:         return "this project is for no players";
        case NetEnd::NoPort:          return "could not bind the port";
        case NetEnd::NoAddress:       return "no such address";
        case NetEnd::NoSocket:        return "could not open a socket";
        case NetEnd::NoAnswer:        return "the server did not answer";
        case NetEnd::Full:            return "the server is full";
        case NetEnd::Declined:        return "the game has no place for this player";
        case NetEnd::OtherBuild:      return "the server runs another version of the game";
        case NetEnd::ServerClosed:    return "the server closed the game";
        case NetEnd::ServerSilent:    return "the server stopped answering";
        case NetEnd::GivenUp:         return "the server does not have this game any more: it was silent for too long, or the server was started again";
        case NetEnd::BadWelcome:      return "the server's welcome did not say who this end is";
        case NetEnd::BadWorld:        return "the server named a world this end will not open";
        case NetEnd::WorldFailed:     return "the server's scene did not load here";
        case NetEnd::LeftForOwnWorld: return "this end loaded a world of its own, so it left the game";
        case NetEnd::NoServer:        return "this program has no server of the game's to start";
        case NetEnd::ServerEnded:     return "the server this end started has ended";
    }
    return "no reason given";
}

struct NetSession::Impl {
    struct Offline {};       ///< No session open.
    struct Disconnected {};  ///< A client's session has ended, and was not closed yet.

    NetGame                   game;
    NetNames                  names;  ///< What the server's slots name on a client. Kept across sessions, as the world as it was loaded is too.
    NetSession::SpawnPlayer   spawn;
    NetSession::DespawnPlayer despawn;

    std::future<void>                       stopping;              ///< Of the last server that this end started and left, which takes a moment to end. The program's end waits for it.
    std::unique_ptr<Platform::ChildProcess> besideServer;          ///< The game's server that this end started and plays in (NetSession::host), or null. Before half, so that the client says goodbye before the server stops.
    float                                   besideSeconds = 0.0f;  ///< Wall time since it started.

    std::variant<Offline, NetServer, NetClient, Disconnected> half;  ///< The server while this end serves, the client while it joins or plays.

    NetEnd ending = NetEnd::None;  ///< Why the last session ended or would not open.

    bool        offlineOnly = false;  ///< stayOffline() was called.
    std::string offlineWhy;           ///< Logged at the first refusal only.

    InputCommand currentCommand;  ///< What the local player does this tick, offline and on a client.

    std::vector<PlayerMessageEvent> ownMessages;  ///< Sent offline, for the next flush (sendMessage).

    bool     offlineSeated = false;    ///< Whether the game seated this end's own player offline.
    bool     toldGone      = false;    ///< That what it drove is gone. Once a world.
    EntityId offlineEntity;            ///< What that player drives, or none while it drives nothing.
    uint64_t offlineWorld = NO_WORLD;  ///< The Scene::epoch of the world in which the game was last asked to seat that player. It is asked once a world.

    NetSilenceWatch silenceWatch;

    float sendAccumulator = 1.0f;   ///< Real seconds counted toward the next send. Full at the start, so the first send goes at once.
    float stateLogSeconds = 0.0f;   ///< Real seconds since the session's state was last logged.
    bool  tickOpen        = false;  ///< True from beginTick() or beginReplayTick() to endTick(), when a client's worldTime() is that of the command it runs.

    double ahead = 0.0;  ///< By how many ticks the server's clock ran before this end's as they last ticked together. The world goes on by it once the client is gone.

    uint32_t rewindDepth = 0;  ///< How many Rewind scopes are open. Only the outermost moves anything.
    EntityId rewoundFor;       ///< The shooter of the open scope.

    uint64_t worldEpoch = NO_WORLD;  ///< The Scene::epoch of the world that the session's entity ids belong to. Not zero for none, as that is the epoch of a world built in code.

    std::vector<NetClient::DrawCorrection> drawn;           ///< The offsets Drawn added to the scene. It takes them out again even when the client is gone by then.
    uint64_t                               drawnWorld = 0;  ///< The Scene::epoch of the world they were added to.

    NetServer* server() { return std::get_if<NetServer>(&half); }  ///< Null unless this end serves.
    NetClient* client() { return std::get_if<NetClient>(&half); }  ///< Null unless this end joins or plays.

    void adoptWorld(const Scene& scene) {
        names.adoptWorld(scene);
        game.loaded.clear();
        game.loaded.reserve(scene.entityCount());
        scene.forEachEntity([&](EntityId entity) {
            if (!runsAtEachEnd(scene, entity)) game.loaded.push_back(entity);
        });
    }
};

NetSession::NetSession()
    : m_impl(std::make_unique<Impl>())
{
}

NetSession::~NetSession() = default;

bool NetSession::hasGame() {
    if (m_impl->game.tickRate > 0) return true;
    LOG_ERROR("Cannot open a session: it was given no project (NetSession::setGame)");
    return refuseToOpen(NetEnd::NoGame);
}

bool NetSession::mayOpen() {
    if (!m_impl->offlineOnly) return true;
    // Once, as a refused game may ask in every frame.
    if (!m_impl->offlineWhy.empty()) {
        LOG_WARNING("Cannot host or join: %s", m_impl->offlineWhy.c_str());
        m_impl->offlineWhy.clear();
    }
    return refuseToOpen(NetEnd::OfflineOnly);
}

bool NetSession::refuseToOpen(NetEnd why) {
    end();
    m_impl->ending = why;
    return false;
}

void NetSession::stayOffline(std::string why) {
    m_impl->offlineOnly = true;
    m_impl->offlineWhy  = std::move(why);
}

void NetSession::setGame(const Project& project, uint32_t actionCount, uint64_t actionNames) {
    VKM_ASSERT(project.tickRate <= Config::MAX_TICK_RATE, "the wire's fields hold what the highest tick rate brings");
    // No packet checks this count again.
    VKM_ASSERT(actionCount <= MAX_INPUT_ACTIONS, "a command carries at most MAX_INPUT_ACTIONS actions");
    const bool live = m_impl->server() || m_impl->client();
    if (!VKM_GUARD(!live, "a live session plays on the game it opened with")) return;
    m_impl->game.version     = project.version;
    m_impl->game.tickRate    = project.tickRate;
    m_impl->game.maxLag      = project.maxLag;
    m_impl->game.actionCount = actionCount;
    m_impl->game.actionNames = actionNames;
    m_impl->game.port        = project.netPort;
}

bool NetSession::serve(uint16_t port, uint32_t maxPlayers) {
    close();
    if (!mayOpen()) return false;
    if (maxPlayers == 0) {
        LOG_ERROR("Cannot serve: the project says it has no seats");
        return refuseToOpen(NetEnd::NoSeats);
    }
    if (!hasGame()) return false;

    NetServer& server = m_impl->half.emplace<NetServer>(
        m_impl->game,
        maxPlayers,
        m_impl->spawn,
        m_impl->despawn
    );
    if (!server.open(port)) {
        LOG_ERROR("Cannot serve on port %u", port);
        return refuseToOpen(NetEnd::NoPort);
    }
    m_impl->ending = NetEnd::None;
    LOG_INFO(
        "Serving on port %u, %u seat(s), schema: %s",
        server.localPort(),
        maxPlayers,
        NetSchema::describe().c_str()
    );
    return true;
}

bool NetSession::connect(const Network::Address& server) {
    close();
    if (!mayOpen()) return false;
    return join(server);
}

bool NetSession::connect(const std::string& address) {
    close();
    if (!mayOpen() || !hasGame()) return false;
    NetClient& client = m_impl->half.emplace<NetClient>(m_impl->game, m_impl->names);
    client.lookUp(address, [address, port = m_impl->game.port] {
        return Network::Address::resolve(address, port);
    });
    m_impl->ending = NetEnd::None;
    LOG_INFO("Looking up %s", address.c_str());
    return true;
}

bool NetSession::host() {
    if (m_impl->server()) {
        LOG_ERROR("Cannot host from the game: this end is the server already");
        return false;
    }
    close();
    if (!mayOpen() || !hasGame()) return false;
    const uint16_t port = m_impl->game.port;
    if (port == 0) {
        LOG_ERROR("Cannot host: the project's netPort is 0, and the players need to know the port they join at");
        return refuseToOpen(NetEnd::NoPort);
    }
    const std::filesystem::path program = Roots::serverProgram();
    if (program.empty()) {
        LOG_ERROR("Cannot host: this game was packaged without its server");
        return refuseToOpen(NetEnd::NoServer);
    }
    // The one left before may still hold the port.
    if (m_impl->stopping.valid()) m_impl->stopping.get();
    auto server = std::make_unique<Platform::ChildProcess>();
    if (!server->start(program, {Roots::projectRoot().string(), "--port", std::to_string(port)})) {
        LOG_ERROR("Cannot start the game's server %s: %s", program.string().c_str(), server->takeOutput().c_str());
        return refuseToOpen(NetEnd::NoServer);
    }
    m_impl->besideServer  = std::move(server);
    m_impl->besideSeconds = 0.0f;
    LOG_INFO("Started the game's server on port %u", port);
    return join(Network::Address{LOOPBACK, port});
}

bool NetSession::join(const Network::Address& server) {
    if (!server) {
        LOG_ERROR("Cannot join %s: no such address", server.toString().c_str());
        return refuseToOpen(NetEnd::NoAddress);
    }
    if (!hasGame()) return false;

    NetClient& client = m_impl->half.emplace<NetClient>(m_impl->game, m_impl->names);
    if (!client.open(server)) return refuseToOpen(NetEnd::NoSocket);
    m_impl->ending = NetEnd::None;
    return true;
}

void NetSession::close() {
    // The entities it made on a client are destroyed at the next receive().
    m_impl->names.endSession();
    end();
}

void NetSession::disconnect(NetEnd why) {
    end();
    m_impl->ending = why;
    m_impl->half.emplace<Impl::Disconnected>();
}

void NetSession::end() {
    // The server or client says goodbye as it is destroyed.
    m_impl->half.emplace<Impl::Offline>();
    m_impl->sendAccumulator = 1.0f;
    // Not here, as the frame would stand until the server has ended.
    if (!m_impl->besideServer) return;
    m_impl->stopping = std::async(std::launch::async, [server = std::move(m_impl->besideServer)] { server->stop(); });
}

void NetSession::onSpawn(SpawnPlayer spawn, DespawnPlayer despawn) {
    m_impl->spawn   = std::move(spawn);
    m_impl->despawn = despawn ? std::move(despawn) : DespawnPlayer(destroyDriven);
}

NetRole NetSession::role() const {
    if (m_impl->server()) return NetRole::Server;
    if (m_impl->client()) return NetRole::Client;
    if (std::holds_alternative<Impl::Disconnected>(m_impl->half)) return NetRole::Disconnected;
    return NetRole::Offline;
}

bool NetSession::isOffline() const { return role() == NetRole::Offline; }

bool NetSession::isDisconnected() const { return role() == NetRole::Disconnected; }

bool NetSession::isPlaying() const {
    if (m_impl->server()) return true;
    return m_impl->client() && m_impl->client()->isPlaying();
}

bool NetSession::awaitsSnapshot() const {
    return m_impl->client() && !m_impl->client()->drawingServerTicks();
}

NetEnd NetSession::ending() const { return m_impl->ending; }

PlayerId NetSession::localPlayer() const {
    if (m_impl->client()) return m_impl->client()->localPlayer();
    return isOffline() && m_impl->offlineSeated ? FIRST_PLAYER : NO_PLAYER;
}

uint16_t NetSession::localPort() const {
    if (m_impl->server()) return m_impl->server()->localPort();
    return m_impl->client() ? m_impl->client()->localPort() : 0;
}

EntityId NetSession::localEntity() const {
    if (m_impl->client()) return m_impl->client()->localEntity();
    return isOffline() ? m_impl->offlineEntity : EntityId{};
}

float NetSession::pacing() const {
    return m_impl->client() && m_impl->client()->isPlaying() ? m_impl->client()->pacing() : 1.0f;
}

Network::Link NetSession::link() const {
    return m_impl->client() ? m_impl->client()->link() : Network::Link{};
}

uint32_t NetSession::replayTicks() const { return m_impl->client() ? m_impl->game.history() : 0; }

size_t NetSession::playerCount() const {
    if (m_impl->server()) return m_impl->server()->playerCount();
    // A client once it plays, and offline once the player is seated.
    return localPlayer() != NO_PLAYER ? 1u : 0u;
}

bool NetSession::simulates(const Scene& scene, EntityId entity) const {
    if (isAuthority(role())) return true;
    if (!entity) return false;
    if (m_impl->client() && m_impl->client()->predicts(entity)) return true;

    // A replay runs only what this end predicts, and would run these a second time.
    if (isReplaying() || !scene.isAlive(entity)) return false;
    return m_impl->names.slotOf(scene, entity) == 0 || movesAtEachEnd(scene, entity);
}

bool NetSession::isInterpolated(const Scene& scene, EntityId entity) const {
    return m_impl->client() && m_impl->client()->isInterpolated(scene, entity);
}

void NetSession::lease(const Scene& scene, const std::vector<EntityId>& entities) {
    if (m_impl->client()) m_impl->client()->lease(scene, entities);
}

uint32_t NetSession::slotOf(const Scene& scene, EntityId entity) const {
    const uint32_t slot = m_impl->names.slotOf(scene, entity);
    if (slot != 0 || m_impl->client() || !scene.isAlive(entity)) return slot;
    // Not netSilence(), as a server tells of a shared prefab's root also when that is a static body.
    return runsAtEachEnd(scene, entity) ? 0 : entity.slot();
}

bool NetSession::sendMessage(const uint8_t* bytes, size_t size) {
    if (m_impl->client()) return m_impl->client()->sendMessage(bytes, size);
    if (!isOffline() || !bytes || size == 0 || size > Network::MAX_MESSAGE_BYTES) return false;
    m_impl->ownMessages.push_back({localPlayer(), localEntity(), std::vector<uint8_t>(bytes, bytes + size)});
    return true;
}

bool NetSession::isMine(EntityId entity) const {
    // Offline with no player seated, every entity is the player's.
    if (isOffline() && !m_impl->offlineSeated) return true;
    return entity && entity == localEntity();
}

PlayerId NetSession::playerOf(EntityId entity) const {
    if (m_impl->server()) return m_impl->server()->playerOf(entity);
    return entity && entity == localEntity() ? localPlayer() : NO_PLAYER;
}

EntityId NetSession::ownerOf(const Scene& scene, EntityId entity) const {
    EntityId whole;
    HierarchyOperations::forSelfAndAncestors(scene, entity, [&](EntityId at) {
        whole = at;
        return !isDriven(at) && runsAtEachEnd(scene, at);
    });
    return whole;
}

bool NetSession::isDriven(EntityId entity) const { return playerOf(entity) != NO_PLAYER; }

bool NetSession::letDrive(PlayerId player, EntityId entity) {
    if (m_impl->server()) return m_impl->server()->letDrive(player, entity);
    if (!isOffline()) {
        LOG_ERROR("A client asked to let player %u drive an entity; that is the server's to decide", player);
        return false;
    }
    if (player == NO_PLAYER || player != localPlayer()) return false;
    if (m_impl->offlineEntity == entity) return true;
    m_impl->offlineEntity = entity;
    // What is left of this tick was for the one before.
    m_impl->currentCommand.clearInput();
    return true;
}

const InputCommand& NetSession::commandFor(EntityId entity) const {
    if (isMine(entity)) return m_impl->currentCommand;
    if (!m_impl->server()) return NO_COMMAND;
    const InputCommand* sent = m_impl->server()->commandFor(entity);
    return sent ? *sent : NO_COMMAND;
}

bool NetSession::isReplaying() const { return m_impl->client() && m_impl->client()->isReplaying(); }

const std::vector<InputCommand>& NetSession::replayCommands() const {
    return m_impl->client() ? m_impl->client()->replayCommands() : NO_REPLAY;
}

void NetSession::beginTick(uint32_t tick, const InputCommand& command, float before) {
    m_impl->currentCommand = command;
    m_impl->tickOpen       = true;

    if (m_impl->client()) {
        // The server runs the tick on the command as the wire carries it.
        m_impl->currentCommand = asSent(command, m_impl->game.actionCount);
        m_impl->client()->ageLeases();
        m_impl->client()->beginTick(command, before);
        const std::optional<double> ranAt = m_impl->client()->serverTickOf(command.tick);
        if (ranAt) m_impl->ahead = *ranAt - static_cast<double>(tick);
    } else if (m_impl->server()) {
        m_impl->server()->beginTick(tick);
    }
}

void NetSession::beginReplayTick(Scene& scene, const InputCommand& command) {
    m_impl->currentCommand = asSent(command, m_impl->game.actionCount);
    m_impl->tickOpen       = true;
    if (m_impl->client()) m_impl->client()->beginReplayTick(scene, command.tick);
}

void NetSession::endReplay(Scene& scene) {
    if (m_impl->client()) m_impl->client()->endReplay(scene);
}

void NetSession::endTick(Scene& scene, uint32_t tick) {
    m_impl->tickOpen = false;
    if (m_impl->server())      m_impl->server()->endTick(scene, tick);
    else if (m_impl->client()) m_impl->client()->endTick(scene, tick);
}

NetSession::Drawn::Drawn(NetSession& session, Scene& scene, float deltaTime)
    : m_session(session)
    , m_scene(scene)
{
    Impl& impl = *m_session.m_impl;
    impl.drawn.clear();
    if (!impl.client()) return;
    impl.drawnWorld = m_scene.epoch();
    impl.drawn      = impl.client()->workOffCorrections(m_scene, deltaTime);
    for (const NetClient::DrawCorrection& correction : impl.drawn) {
        offsetDrawn(m_scene, correction.entity, correction.offset);
    }
}

NetSession::Drawn::~Drawn() {
    // Not when the world was replaced, as the new one only shares the old ids.
    Impl& impl = *m_session.m_impl;
    if (m_scene.epoch() == impl.drawnWorld) {
        for (const NetClient::DrawCorrection& correction : impl.drawn) {
            offsetDrawn(m_scene, correction.entity, -correction.offset);
        }
    }
    impl.drawn.clear();
}

void NetSession::interpolate(Scene& scene, float deltaTime) {
    if (!m_impl->client()) return;
    PROFILE_SCOPE("NetSession::interpolate");
    m_impl->client()->interpolate(scene, deltaTime);
}

float NetSession::renderDelay() const {
    return m_impl->client() ? m_impl->client()->renderDelay() : 0.0f;
}

double NetSession::worldTime(double own, float step) const {
    const double seconds    = static_cast<double>(step);
    const NetClient* client = m_impl->client();
    // A tick runs at the moment the server runs its command, so both decide alike.
    const std::optional<double> ranAt = client && m_impl->tickOpen
        ? client->serverTickOf(m_impl->currentCommand.tick)
        : std::nullopt;
    if (ranAt) return *ranAt * seconds;
    if (client && client->drawingServerTicks()) return client->drawnTick() * seconds;
    return m_impl->server() ? own : own + m_impl->ahead * seconds;
}

void NetSession::advance(float seconds) {
    m_impl->sendAccumulator += seconds;
    m_impl->besideSeconds   += seconds;
    // Its own log keeps what it says. Taken, so that it does not pile up here.
    if (m_impl->besideServer) m_impl->besideServer->takeOutput();
    if (m_impl->server()) m_impl->server()->advance(seconds);
    if (m_impl->client()) m_impl->client()->advance(seconds);

    m_impl->stateLogSeconds += seconds;
    if (!LOGS_STATE || m_impl->stateLogSeconds < STATE_LOG_SECONDS) return;
    m_impl->stateLogSeconds = 0.0f;
    if (!isOffline()) LOG_INFO("Net: %s", describe().c_str());
}

void NetSession::forgetWorld() {
    m_impl->names.clear();
    m_impl->ahead = 0.0;
    if (m_impl->client()) m_impl->client()->forgetWorld();
    if (m_impl->server()) m_impl->server()->forgetWorld();
}

void NetSession::receive(Scene& scene, ResourceManager& resources) {
    // Of a session that was closed since the last call, whatever the role is now.
    m_impl->names.sweepEnded(scene);
    releaseOfflinePlayer(scene, resources);

    // Offline too, so that the next session starts from the world as it is now. Also the first time, for a program that never called setWorld.
    if (scene.epoch() != m_impl->worldEpoch) {
        const bool replaced = m_impl->worldEpoch != NO_WORLD;
        if (replaced) forgetWorld();
        m_impl->adoptWorld(scene);
        m_impl->worldEpoch = scene.epoch();

        NetClient* client = m_impl->client();
        if (replaced && m_impl->server()) {
            m_impl->server()->changeWorld(scene, resources);
        } else if (replaced && client && client->awaitingWorld()) {
            if (!client->completeWorld()) {
                disconnect(client->ending());
                return;
            }
        } else if (replaced && client) {
            // A world of this end's own, such as a menu. The server's snapshots would write into it by slot.
            close();
            m_impl->ending = NetEnd::LeftForOwnWorld;
            LOG_INFO("A world of this end's own replaced the server's; it left the game");
        } else if (replaced && isDisconnected()) {
            // This end runs the new world itself.
            close();
        }
    }

    // A client makes its own entities above every slot the server is likely to name (docs/net/inside.md, "Identity is the server's slot").
    if (m_impl->client() && scene.slotFloor() == 0) {
        scene.reserveSlotsBelow(2 * scene.slotExtent() + CLIENT_SLOT_ROOM);
    } else if (!m_impl->client() && scene.slotFloor() != 0) {
        scene.reserveSlotsBelow(0);
    }

    if (!m_impl->server() && !m_impl->client()) return;
    PROFILE_SCOPE("NetSession::receive");

    if (m_impl->server()) {
        m_impl->server()->receive(scene, resources);
    } else if (m_impl->besideServer && !m_impl->besideServer->running()) {
        LOG_ERROR(
            "The game's server that this end started has ended, with exit code %d; its own log says why",
            m_impl->besideServer->exitCode()
        );
        disconnect(NetEnd::ServerEnded);
    } else if (!m_impl->client()->receive(scene, resources)) {
        clientEnded();
    }
}

void NetSession::clientEnded() {
    const NetClient& client = *m_impl->client();
    const bool starting     = m_impl->besideServer
        && client.ending() == NetEnd::NoAnswer
        && m_impl->besideSeconds < NET_LOADING_SECONDS;
    if (!starting) {
        disconnect(client.ending());
        return;
    }
    LOG_INFO("The game's server is still starting; asking it again");
    join(Network::Address{LOOPBACK, m_impl->game.port});
}

bool NetSession::spawnWaits(const Scene& scene) const {
    // On a server the component stays, for the clients that join later.
    return m_impl->client() && scene.count<NetSpawn>() > 0;
}

void NetSession::buildSpawn(Scene& scene, ResourceManager& resources) {
    if (m_impl->client()) m_impl->client()->buildSpawn(scene, resources);
}

void NetSession::seatOfflinePlayer(Scene& scene, ResourceManager& resources) {
    if (!isOffline() || !m_impl->spawn) return;
    if (m_impl->offlineWorld != scene.epoch()) {
        m_impl->offlineWorld  = scene.epoch();
        m_impl->offlineEntity = m_impl->spawn(scene, resources, FIRST_PLAYER);
        m_impl->offlineSeated = static_cast<bool>(m_impl->offlineEntity);
        m_impl->toldGone      = false;
    }
    if (!m_impl->offlineEntity || scene.isAlive(m_impl->offlineEntity)) return;
    m_impl->offlineEntity = {};
    if (!std::exchange(m_impl->toldGone, true)) NetServer::logGone(FIRST_PLAYER);
}

void NetSession::releaseOfflinePlayer(Scene& scene, ResourceManager& resources) {
    // The entity went with the world that was replaced. Ids repeat, so to despawn it now could hit an entity of the new world.
    if (scene.epoch() != m_impl->offlineWorld) {
        m_impl->offlineEntity = {};
        m_impl->offlineSeated = false;
        return;
    }
    if (isOffline()) return;

    // A session opened in this world, so the player leaves as any player does.
    const EntityId entity = std::exchange(m_impl->offlineEntity, EntityId{});
    const bool     seated = std::exchange(m_impl->offlineSeated, false);
    m_impl->offlineWorld = NO_WORLD;
    if (!seated) return;
    m_impl->despawn(scene, resources, FIRST_PLAYER, scene.isAlive(entity) ? entity : EntityId{});
}

void NetSession::setWorld(uint64_t fingerprint, const Scene& scene, const std::string& path) {
    m_impl->game.world     = fingerprint;
    m_impl->game.worldPath = path;
    m_impl->adoptWorld(scene);
    // A session opened before the next frame starts from this world. During a session the next receive() takes it up.
    if (isOffline()) m_impl->worldEpoch = scene.epoch();
}

std::string NetSession::consumeSceneToLoad() {
    return m_impl->client() ? m_impl->client()->consumeSceneToLoad() : std::string{};
}

void NetSession::worldFailed() {
    if (!m_impl->client() || !m_impl->client()->awaitingWorld()) return;
    disconnect(NetEnd::WorldFailed);
    LOG_ERROR("The server's scene did not load here; leaving");
}

void NetSession::deliver(const Scene& scene, EventBus& events) {
    const auto queue = [&](std::vector<PlayerMessageEvent> messages) {
        for (PlayerMessageEvent& message : messages) {
            message.scene = &scene;
            events.enqueue(std::move(message));
        }
    };
    queue(std::exchange(m_impl->ownMessages, {}));
    if (m_impl->server()) queue(m_impl->server()->drainMessages());
}

void NetSession::send(Scene& scene, uint32_t tick) {
    m_impl->silenceWatch.report(scene);
    if (!m_impl->server() && !m_impl->client()) return;
    // A world that was replaced in this frame would go out under the old world's number.
    if (m_impl->worldEpoch != NO_WORLD && scene.epoch() != m_impl->worldEpoch) return;
    PROFILE_SCOPE("NetSession::send");

    const float rate     = m_impl->server() ? snapshotRate(m_impl->game.tickRate) : NET_COMMAND_RATE;
    const float interval = 1.0f / rate;
    if (m_impl->sendAccumulator < interval) return;

    // What is left over counts toward the next send. At most one interval, so that a stall is not followed by a burst.
    m_impl->sendAccumulator = std::min(m_impl->sendAccumulator - interval, interval);

    if (m_impl->server()) m_impl->server()->send(scene, tick);
    else                  m_impl->client()->send();
}

EntityId NetSession::instantiateShared(
    Scene& scene,
    ResourceManager& resources,
    const std::string& prefab,
    const Transform& at
) {
    if (!isAuthority(role())) {
        LOG_ERROR("A client asked to instantiate '%s' for everyone; what exists is the server's to decide", prefab.c_str());
        return EntityId{};
    }

    // No client could be told of the root, so the worlds would differ.
    NetSpawn said{prefab, at, {}};
    if (m_impl->server() && !isSayable(said)) {
        LOG_ERROR(
            "Cannot instantiate '%s' for everyone: a client can be told a relative .json path of at "
                "most %zu characters inside the project, and a finite pose with a "
                "rotation and a scale within %.0f",
            prefab.c_str(),
            NET_PROJECT_PATH_MAX,
            static_cast<double>(NET_MAX_SCALE)
        );
        return EntityId{};
    }

    const EntityId root = Prefab::instantiate(scene, resources, prefab, at);
    if (!root) {
        LOG_ERROR("Could not build '%s'", prefab.c_str());
        return EntityId{};
    }
    runPartsAtEachEnd(scene, root);
    // Kept for its player's camera, as the game may turn the body to that player's old look before the camera follows it.
    if (Rigidbody* body = scene.tryGet<Rigidbody>(root)) body->teleportFacing = at.rotation;
    if (!m_impl->server()) return root;

    said.fingerprint = Prefab::fingerprint(prefab);
    // With the slots named, every client builds each entity in the same slot, where that is free.
    said.slots = Prefab::builtSlotsOf(scene, root);
    if (said.slots.size() > NET_SPAWN_MAX_SLOTS) {
        LOG_WARNING(
            "'%s' builds %zu entities, past the %zu a spawn names the slots of; a client builds it "
                "wherever its own slots are free",
            prefab.c_str(),
            said.slots.size(),
            NET_SPAWN_MAX_SLOTS
        );
        said.slots.clear();
    }
    scene.add(root, std::move(said));
    return root;
}

NetSession::Rewind::Rewind(NetSession& session, Scene& scene, EntityId shooter)
    : m_session(session)
    , m_scene(scene)
{
    m_session.beginRewind(m_scene, shooter);
}

NetSession::Rewind::~Rewind() {
    m_session.endRewind(m_scene);
}

void NetSession::beginRewind(Scene& scene, EntityId shooter) {
    // The rewound poses would be saved as the present ones.
    if (m_impl->rewindDepth++ > 0) {
        VKM_ASSERT(
            shooter == m_impl->rewoundFor,
            "a rewind scope opened inside another for a "
                "different shooter; the world can be at one moment at a time"
        );
        return;
    }
    m_impl->rewoundFor = shooter;
    if (m_impl->server()) m_impl->server()->rewind(scene, shooter);
}

void NetSession::endRewind(Scene& scene) {
    if (m_impl->rewindDepth == 0 || --m_impl->rewindDepth > 0) return;
    if (m_impl->server()) m_impl->server()->restore(scene);
}

std::string NetSession::describe() const {
    if (m_impl->server()) return m_impl->server()->describe();
    if (m_impl->client()) return m_impl->client()->describe();
    if (!isDisconnected()) return "offline";

    return std::string("disconnected - ") + toString(m_impl->ending) + "; the world is holding still";
}

} // namespace Vkm::Engine
