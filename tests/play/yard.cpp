#include "play/yard.h"

#include <string>

#include "core/clock.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/script/script_component.h"
#include "ecs/scene.h"
#include "host.h"
#include "net/net_session.h"
#include "system/async_loader/async_loader_system.h"
#include "system/script/behavior_base.h"

#include "harness/check.h"
#include "harness/lockstep.h"

using namespace Vkm::Engine;

namespace Vkm::Test {

namespace {

constexpr int TICKS = 2;  ///< In a frame, as at 30 frames a second: a whole round then takes half as many frames.

} // namespace

Yard::Yard(Example& example, size_t players)
    : m_server(example.project.tickRate, App::Shows::Nothing)
    , m_worlds(players + 1, 0)
    , m_tickRate(example.project.tickRate)
{
    Engine::Engine& engine = m_server.engine();
    engine.open(example.project);
    REQUIRE(App::bootPlayedWorld(engine));
    REQUIRE(awaitAsyncLoads(m_server.resources()));
    for (size_t i = 0; i < players; ++i) m_players.push_back(std::make_unique<Seat>(example.project));
    // The server's alone, as a module holds the players of one session.
    REQUIRE(example.module.setupNetwork(engine.net(), engine.carried()));
    REQUIRE(m_server.serve(0, example.project.maxPlayers, m_tickRate));
}

Yard::~Yard() = default;

void Yard::play(float most, const std::vector<Step>& steps, const std::function<void()>& each) {
    std::vector<Game*> ends = {&m_server};
    for (const std::unique_ptr<Seat>& player : m_players) ends.push_back(&player->game());
    const int frames = static_cast<int>(most * static_cast<float>(m_tickRate)) / TICKS;
    size_t done = 0;
    runLockstepUntil(ends, frames, [&](int) {
        if (shorten) shortenNewWorlds();
        each();
        if (steps[done]()) ++done;
        return done == steps.size();
    }, nullptr, TICKS);
    if (done < steps.size()) giveUp("step " + std::to_string(done + 1) + " of " + std::to_string(steps.size()) + " did not come within " + show(most) + " s");
}

void Yard::join(size_t which) {
    REQUIRE(player(which).game().join(loopback(m_server.engine().net().localPort()), m_tickRate));
}

double Yard::now() {
    const Clock& clock = m_server.clock();
    return m_server.engine().net().worldTime(clock.simTime(), clock.fixedStep());
}

const Paintball::Round* Yard::round() { return scene().tryGet<Paintball::Round>(findNamed(scene(), "Match")); }

const Ground& Yard::ground() {
    if (!m_ground) m_ground.emplace(scene());
    return *m_ground;
}

EntityId Yard::seated(size_t which) {
    Seat& seat = player(which);
    const NetSession& net = seat.game().engine().net();
    return net.isPlaying() && net.localEntity() ? scene().liveAt(net.slotOf(seat.scene(), net.localEntity())) : EntityId{};
}

const Paintball::Player& Yard::standing(size_t which) {
    const EntityId entity = seated(which);
    REQUIRE(entity);
    return scene().get<Paintball::Player>(entity);
}

Paintball::Match& Yard::matchOf(Game& end) {
    ScriptComponent& script = end.scene().get<ScriptComponent>(findNamed(end.scene(), "Match"));
    REQUIRE(script.behaviors.size() == 1u);
    return static_cast<Paintball::Match&>(*script.behaviors.front());
}

void Yard::shortenNewWorlds() {
    for (size_t i = 0; i < m_worlds.size(); ++i) {
        Game& end = i == 0 ? m_server : m_players[i - 1]->game();
        const uint64_t world = end.scene().epoch();
        if (world == m_worlds[i]) continue;
        m_worlds[i] = world;
        shorten(matchOf(end));
    }
}

} // namespace Vkm::Test
