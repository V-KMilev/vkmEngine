// A server changes its scene while a client plays along.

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

void writeScenes() {
    {
        World author;
        SceneDirector& director = addBehavior<SceneDirector>(
            author.scene,
            place(author.scene, "SceneDirector", glm::vec3(0.0f))
        );
        director.next      = "scenes/second.json";
        director.atTick    = 60;
        addBehavior<SceneStepper>(author.scene, place(author.scene, "Player", {10.0f, 0.0f, 0.0f}));
        place(author.scene, "Old crate", {5.0f, 0.0f, 0.0f});
        REQUIRE(
            SceneSerializer::save(author.scene, author.resources, (Roots::scenes() / "first.json").string())
        );
    }
    World author;
    place(author.scene, "New crate", {-5.0f, 0.0f, 3.0f});
    place(author.scene, "New crate", {-5.0f, 0.0f, -3.0f});
    addBehavior<SceneStepper>(author.scene, place(author.scene, "Player", {-10.0f, 0.0f, 0.0f}));
    REQUIRE(
        SceneSerializer::save(author.scene, author.resources, (Roots::scenes() / "second.json").string())
    );
}

void boot(Game& game, const Project& project) {
    game.engine().open(project);
    REQUIRE(Vkm::App::bootPlayedWorld(game.engine(), "play"));
}

} // namespace

TEST("a server that changes scene takes its player along, and runs no command made for the world before") {
    openProject();
    writeScenes();
    writeText(
        Roots::projectRoot() / Project::FILE,
        R"({"name": "travel", "entryScene": "scenes/first.json", "tickRate": 60, "actions": {"Right": ["D"]}})"
    );
    Project project = loadProject(Roots::projectRoot()).value_or(Project{});
    registerEngineNetTypes();

    Game server(project.tickRate, Vkm::App::Shows::Nothing);
    Game client;
    boot(server, project);
    boot(client, project);
    NetSession& serverNet = server.engine().net();
    NetSession& clientNet = client.engine().net();
    serverNet.onSpawn(
        [&serverNet](Scene& scene, ResourceManager&, PlayerId) {
            const EntityId character = named(scene, "Player");
            return serverNet.isDriven(character) ? EntityId{} : character;
        },
        [](Scene&, ResourceManager&, PlayerId, EntityId) {}
    );
    REQUIRE(server.serve(0, 4, project.tickRate));
    REQUIRE(client.join(loopback(serverNet.localPort()), project.tickRate));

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
