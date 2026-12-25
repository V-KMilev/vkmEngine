// A server and its players in scenes from files: the one that a joiner is told to load, and a change of it during play.

#include <filesystem>
#include <string>

#include "vkm_platform/input/input_state.h"

#include "core/frame/arrival/scene_change.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "host.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/scene_serializer.h"
#include "net/net_session.h"
#include "net/wire/codecs.h"
#include "resource/resource_manager.h"
#include "system/script/behavior.h"
#include "system/script/behaviors.h"

#include "harness/check.h"
#include "harness/game.h"
#include "harness/lockstep.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "harness/world.h"

namespace SceneChange {

using namespace Vkm::Engine;

class SceneStepper : public Behavior<SceneStepper> {
    public:
        void onFixedUpdate(float dt) override {
            if (isSimulated()) get<Transform>().position.x += 4.0f * axis("Right") * dt;
        }
};

class SceneDirector : public Behavior<SceneDirector> {
    public:
        void onFixedUpdate(float) override {
            if (isAuthority() && ++ticks == atTick) loadScene(next);
        }

    public:
        std::string next;
        int         atTick = 0;

    private:
        int ticks = 0;
};

} // namespace SceneChange

VKM_BEHAVIOR(::SceneChange::SceneStepper)
VKM_REFLECT_END()

VKM_BEHAVIOR(::SceneChange::SceneDirector)
    VKM_F(next)
    VKM_F(atTick)
VKM_REFLECT_END()

using namespace Vkm::Test;
using namespace Vkm::Platform;
using namespace SceneChange;

namespace {

EntityId place(Scene& scene, const char* name, const glm::vec3& at) {
    const EntityId id = scene.createEntity();
    scene.add(id, makeName(name));
    Transform transform;
    transform.position = at;
    scene.add(id, transform);
    return id;
}

EntityId named(const Scene& scene, const char* name, int* count = nullptr) {
    EntityId found;
    int seen = 0;
    scene.forEach<Name>([&](EntityId id, const Name& each) {
        if (std::string(each.value) != name) return;
        ++seen;
        if (!found || id.slot() < found.slot()) found = id;
    });
    if (count) *count = seen;
    return found;
}

float xOf(const Scene& scene, EntityId id) { return scene.get<Transform>(id).position.x; }

void save(World& author, const char* file) {
    REQUIRE(SceneSerializer::save(author.scene, author.resources, (Roots::scenes() / file).string()));
}

// The first scene goes on to the second in this tick, or never for 0.
void writeScenes(int movesAt) {
    World first;
    SceneDirector& director = addBehavior<SceneDirector>(
        first.scene,
        place(first.scene, "SceneDirector", glm::vec3(0.0f))
    );
    director.next   = "scenes/second.json";
    director.atTick = movesAt;
    addBehavior<SceneStepper>(first.scene, place(first.scene, "Player", {10.0f, 0.0f, 0.0f}));
    place(first.scene, "Old crate", {5.0f, 0.0f, 0.0f});
    save(first, "first.json");

    World second;
    place(second.scene, "New crate", {-5.0f, 0.0f, 3.0f});
    place(second.scene, "New crate", {-5.0f, 0.0f, -3.0f});
    addBehavior<SceneStepper>(second.scene, place(second.scene, "Player", {-10.0f, 0.0f, 0.0f}));
    save(second, "second.json");
}

Project openTravel(int movesAt) {
    openProject();
    writeScenes(movesAt);
    writeText(
        Roots::projectRoot() / Project::FILE,
        R"({"name": "travel", "version": "0.3.0", "entryScene": "scenes/first.json", "tickRate": 60, "actions": {"Right": ["D"]}})"
    );
    registerEngineNetTypes();
    return loadProject(Roots::projectRoot()).value_or(Project{});
}

void boot(Game& game, const Project& project) {
    game.engine().open(project);
    REQUIRE(Vkm::App::bootPlayedWorld(game.engine()));
}

// A joiner drives the character that stands in the scene, if nobody does yet.
void serve(Game& server) {
    NetSession& net = server.engine().net();
    net.onSpawn(
        [&net](Scene& scene, ResourceManager&, PlayerId) {
            const EntityId character = named(scene, "Player");
            return net.isDriven(character) ? EntityId{} : character;
        },
        [](Scene&, ResourceManager&, PlayerId, EntityId) {}
    );
    REQUIRE(server.serve(0, 4, server.engine().project().tickRate));
}

void join(Game& client, Game& server) {
    REQUIRE(client.join(loopback(server.engine().net().localPort()), client.engine().project().tickRate));
}

// A server in the first scene, and a client that stands in it too and has yet to join.
struct Travel {
    Project project;
    Game    server;
    Game    client;

    explicit Travel(int movesAt)
        : project(openTravel(movesAt))
        , server(project.tickRate, Vkm::App::Shows::Nothing)
    {
        boot(server, project);
        boot(client, project);
        serve(server);
    }
};

} // namespace

TEST("a client that stands in another scene is told to load the server's first one, and plays there") {
    Project project = openTravel(0);
    Game server(project.tickRate, Vkm::App::Shows::Nothing);
    Game client;
    boot(server, project);
    project.entryScene = "scenes/second.json";
    boot(client, project);
    serve(server);
    join(client, server);

    const NetSession& net = client.engine().net();
    runLockstep(server, client, 120, [&](int frame) {
        if (frame < 120) return;
        CHECK(server.engine().net().playerCount() == 1u);
        CHECK(net.isPlaying());
        CHECK(!named(client.scene(), "New crate"));
        REQUIRE(net.localEntity());
        CHECK(net.localEntity() == named(client.scene(), "Player"));
    });
}

TEST("a client whose own file of the server's scene is another leaves, as from another build of the game") {
    Project project = openTravel(0);
    Game server(project.tickRate, Vkm::App::Shows::Nothing);
    Game client;
    boot(server, project);
    project.entryScene = "scenes/second.json";
    boot(client, project);
    World other;
    place(other.scene, "Other crate", glm::vec3(0.0f));
    save(other, "first.json");
    serve(server);
    join(client, server);

    runLockstep(server, client, 120, [&](int frame) {
        if (frame < 120) return;
        CHECK(client.engine().net().isDisconnected());
        CHECK(client.engine().net().ending() == NetEnd::OtherBuild);
    });
    CHECK(countInLog("not as the server has it") == 1);
}

TEST("a server that changes scene takes its player along, and runs no command made for the world before") {
    Travel travel(60);
    Game& server = travel.server;
    Game& client = travel.client;
    join(client, server);
    NetSession& serverNet = server.engine().net();
    NetSession& clientNet = client.engine().net();

    // Right is released as soon as the server is in the second world. The first world's commands must not move the second's character.
    client.engine().device().setKey(Key::D, true);
    constexpr int FRAMES = 180;
    float walked = 0.0f;
    int movedAt = 0;
    PlayerId before = 0;
    // Both ends in the last frame, before each closes its session.
    struct End {
        bool     playing = false;
        size_t   players = 0;
        PlayerId player  = 0;
        EntityId entity;
        bool     driven  = false;
        float    x       = 0.0f;
    } atServer, atClient;
    runLockstep(server, client, FRAMES, [&](int frame) {
        if (frame == 59) {
            walked = xOf(server.scene(), named(server.scene(), "Player"));
            before = clientNet.localPlayer();
        }
        if (movedAt == 0 && named(server.scene(), "New crate")) {
            movedAt = frame;
            client.engine().device().setKey(Key::D, false);
        }
        // Until the server says so, nothing of the new world is this player's, whatever has the old one's id there.
        const EntityId now = clientNet.localEntity();
        if (now && named(client.scene(), "New crate")) CHECK(now == named(client.scene(), "Player"));
        if (frame != FRAMES) return;
        const EntityId theirs = named(server.scene(), "Player");
        atServer              = {true, serverNet.playerCount(), 0, theirs, serverNet.isDriven(theirs),
                                 xOf(server.scene(), theirs)};
        atClient              = {clientNet.isPlaying(), 0, clientNet.localPlayer(), now, false,
                                 client.scene().isAlive(now) ? xOf(client.scene(), now) : 0.0f};
    });

    REQUIRE(movedAt > 0);
    CHECK(walked > 11.0f);

    int newCrates = 0;
    named(client.scene(), "New crate", &newCrates);
    CHECK(newCrates == 2);
    CHECK(!named(client.scene(), "Old crate"));
    CHECK(atClient.playing);
    CHECK(atServer.players == 1u);
    CHECK(atClient.player == before);
    REQUIRE(atClient.entity);
    CHECK(atClient.entity == named(client.scene(), "Player"));
    CHECK(atServer.driven);

    // Right was released before any command for this world was made.
    CHECK_NEAR(atServer.x, -10.0f, 1e-4f);
    CHECK_NEAR(atClient.x, -10.0f, 1e-4f);
}

TEST("a player who joins once the server has changed its scene plays in the one it changed to") {
    Travel travel(30);
    Game& server = travel.server;
    Game& client = travel.client;
    // Offline until it joins, the client would go on to the second scene by itself.
    client.scene().destroyEntity(named(client.scene(), "SceneDirector"));

    runLockstep(server, client, 240, [&](int frame) {
        if (frame == 60) {
            REQUIRE(named(server.scene(), "New crate"));
            REQUIRE(named(client.scene(), "Old crate"));
            join(client, server);
        }
        if (frame < 240) return;
        const NetSession& net = client.engine().net();
        CHECK(net.isPlaying());
        CHECK(named(client.scene(), "New crate"));
        CHECK(!named(client.scene(), "Old crate"));
        REQUIRE(net.localEntity());
        CHECK(net.localEntity() == named(client.scene(), "Player"));
    });
}

TEST("a server that restarts its scene takes its player along, who stands where the scene has them") {
    Travel travel(0);
    Game& server = travel.server;
    Game& client = travel.client;
    join(client, server);
    client.engine().device().setKey(Key::D, true);

    runLockstep(server, client, 180, [&](int frame) {
        const EntityId theirs = named(server.scene(), "Player");
        if (frame == 60) {
            CHECK(xOf(server.scene(), theirs) > 11.0f);
            client.engine().device().setKey(Key::D, false);
            server.engine().sceneChange().restart(server.scene().epoch());
        }
        if (frame < 180) return;
        const NetSession& net = client.engine().net();
        CHECK(net.isPlaying());
        CHECK(server.engine().net().isDriven(theirs));
        CHECK_NEAR(xOf(server.scene(), theirs), 10.0f, 1e-4f);
        REQUIRE(net.localEntity());
        CHECK(net.localEntity() == named(client.scene(), "Player"));
        CHECK_NEAR(xOf(client.scene(), net.localEntity()), 10.0f, 1e-4f);
    });
}

TEST("a player whose copy lacks the scene that the server goes on to leaves, and is told why") {
    Travel travel(60);
    Game& server = travel.server;
    Game& client = travel.client;
    join(client, server);

    bool removed = false;
    runLockstep(server, client, 180, [&](int frame) {
        // The server has read the file by now, and tells its player only after this.
        if (!removed && named(server.scene(), "New crate")) {
            REQUIRE(client.engine().net().isPlaying());
            removed = std::filesystem::remove(Roots::scenes() / "second.json");
        }
        if (frame < 180) return;
        REQUIRE(removed);
        CHECK(client.engine().net().isDisconnected());
        CHECK(client.engine().net().ending() == NetEnd::WorldFailed);
        CHECK(named(client.scene(), "Old crate"));
        CHECK(server.engine().net().playerCount() == 0u);
    });
    CHECK(countInLog("scene did not load here") == 1);
}

TEST("a player whom the game gives nothing in the next scene is let go, and the server plays on") {
    Travel travel(60);
    Game& server = travel.server;
    Game& client = travel.client;
    // The server reads it only as it goes on to it.
    World empty;
    place(empty.scene, "New crate", glm::vec3(0.0f));
    save(empty, "second.json");
    join(client, server);

    runLockstep(server, client, 180, [&](int frame) {
        if (frame == 59) CHECK(server.engine().net().playerCount() == 1u);
        if (frame < 180) return;
        CHECK(server.engine().net().role() == NetRole::Server);
        CHECK(server.engine().net().playerCount() == 0u);
        CHECK(named(server.scene(), "New crate"));
        CHECK(client.engine().net().isDisconnected());
        CHECK(client.engine().net().ending() == NetEnd::ServerClosed);
    });
}
