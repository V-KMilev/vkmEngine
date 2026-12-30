// A server and its players in scenes from files: the one that a joiner is told to load, and a change of it during play.

#include <cstdint>
#include <cstdio>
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

// A server in the first scene, and a client that has yet to join.
struct Travel {
    Project project;
    Game    server;
    Game    client;

    explicit Travel(int movesAt, const char* clientsScene = "scenes/first.json")
        : project(openTravel(movesAt))
        , server(project.tickRate, Vkm::App::Shows::Nothing)
    {
        boot(server, project);
        project.entryScene = clientsScene;
        boot(client, project);
        serve(server);
    }
};

} // namespace

TEST("a player whose file of the server's scene is missing or another leaves, and is told why") {
    for (const bool missing : {false, true}) {
        std::printf("  missing: %d\n", missing);
        Travel travel(60);
        Game& server = travel.server;
        Game& client = travel.client;
        World other;
        place(other.scene, "Other crate", glm::vec3(0.0f));
        join(client, server);

        bool changed = false;
        runLockstep(server, client, 180, [&](int frame) {
            const NetSession& net = client.engine().net();
            // The server has read the file by now, and tells its player only after this.
            if (!changed && named(server.scene(), "New crate")) {
                changed = true;
                REQUIRE(net.isPlaying());
                if (missing) REQUIRE(std::filesystem::remove(Roots::scenes() / "second.json"));
                else         save(other, "second.json");
            }
            if (frame < 180) return;
            REQUIRE(changed);
            CHECK(net.isDisconnected());
            CHECK(net.ending() == (missing ? NetEnd::WorldFailed : NetEnd::OtherBuild));
            CHECK(server.engine().net().playerCount() == 0u);
            if (missing) CHECK(named(client.scene(), "Old crate"));
        });
    }
    CHECK(countInLog("not as the server has it") == 1);
    CHECK(countInLog("scene did not load here") == 1);
}

TEST("a server that changes or restarts its scene takes its player along, whom no input from before moves there") {
    for (const bool restarts : {false, true}) {
        std::printf("  restarts: %d\n", restarts);
        Travel travel(restarts ? 0 : 60);
        Game& server = travel.server;
        Game& client = travel.client;
        const uint64_t before = server.scene().epoch();
        const float start = restarts ? 10.0f : -10.0f;
        join(client, server);
        client.engine().device().setKey(Key::D, true);

        bool changed = false;
        runLockstep(server, client, 180, [&](int frame) {
            const NetSession& net = client.engine().net();
            const EntityId theirs = named(server.scene(), "Player");
            if (frame == 59) {
                CHECK(xOf(server.scene(), theirs) > 11.0f);
                if (restarts) server.engine().sceneChange().restart(before);
            }
            // Right is released as soon as the server is in the new world. The old one's commands must not move the new one's character.
            if (!changed && server.scene().epoch() != before) {
                changed = true;
                client.engine().device().setKey(Key::D, false);
            }
            // Until the server says so, nothing of the new world is this player's, whatever has the old one's id there.
            const EntityId mine = net.localEntity();
            if (mine) CHECK(mine == named(client.scene(), "Player"));
            if (frame < 180) return;
            REQUIRE(changed);
            REQUIRE(mine);
            CHECK(net.isPlaying());
            CHECK(net.localPlayer() == 1);
            CHECK(server.engine().net().playerCount() == 1u);
            CHECK(server.engine().net().isDriven(theirs));
            CHECK_NEAR(xOf(server.scene(), theirs), start, 1e-4f);
            CHECK_NEAR(xOf(client.scene(), mine), start, 1e-4f);
            int oldCrates = 0, newCrates = 0;
            named(client.scene(), "Old crate", &oldCrates);
            named(client.scene(), "New crate", &newCrates);
            CHECK(oldCrates == (restarts ? 1 : 0));
            CHECK(newCrates == (restarts ? 0 : 2));
        });
    }
}

TEST("a player who joins from another scene plays in the one that the server is in") {
    for (const bool changed : {false, true}) {
        std::printf("  changed: %d\n", changed);
        Travel travel(changed ? 30 : 0, changed ? "scenes/first.json" : "scenes/second.json");
        Game& server = travel.server;
        Game& client = travel.client;
        const char* theirs = changed ? "New crate" : "Old crate";
        const char* own    = changed ? "Old crate" : "New crate";
        // Offline until it joins, the client would go on to the second scene by itself.
        if (changed) client.scene().destroyEntity(named(client.scene(), "SceneDirector"));

        runLockstep(server, client, 240, [&](int frame) {
            if (frame == 60) {
                REQUIRE(named(server.scene(), theirs));
                REQUIRE(named(client.scene(), own));
                join(client, server);
            }
            if (frame < 240) return;
            const NetSession& net = client.engine().net();
            CHECK(server.engine().net().playerCount() == 1u);
            CHECK(net.isPlaying());
            CHECK(named(client.scene(), theirs));
            CHECK(!named(client.scene(), own));
            REQUIRE(net.localEntity());
            CHECK(net.localEntity() == named(client.scene(), "Player"));
        });
    }
}
