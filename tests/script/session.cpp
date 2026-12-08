// What a behavior can ask of the session it plays in.

#include <string>

#include "base/container/type_values.h"
#include "ecs/component/scene/name.h"
#include "ecs/scene.h"
#include "host.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/scene_serializer.h"
#include "system/script/behavior.h"
#include "system/script/behaviors.h"
#include "system/script/game_handles.h"

#include "harness/check.h"
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/world.h"

namespace ScriptSession {

using namespace Vkm::Engine;

class GameReader : public Behavior<GameReader> {
    public:
        void onStart() override { read = project().name + " " + project().version; }

    public:
        static inline std::string read;
};

// How many worlds the session has played, as the game carries it.
struct Worlds {
    int count = 0;
};

// Counts each world it starts in. The first loads `next`, the second restarts.
class Carrier : public Behavior<Carrier> {
    public:
        void onStart() override {
            const int count = ++carried<Worlds>().count;
            if (count == 1) loadScene(next);
            if (count == 2) restartScene();
        }

    public:
        std::string next;
};

class Quitter : public Behavior<Quitter> {
    public:
        void onFixedUpdate(float) override {
            if (++ticks == 2) quit();
        }

    private:
        int ticks = 0;
};

} // namespace ScriptSession

VKM_BEHAVIOR(::ScriptSession::GameReader)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptSession::Carrier)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptSession::Quitter)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace ScriptSession;

TEST("a behavior reads the game it is played in, as the host opened it") {
    openProject();
    {
        World author;
        const EntityId reader = author.scene.createEntity();
        author.scene.add(reader, makeName("Reader"));
        addBehavior<GameReader>(author.scene, reader);
        REQUIRE(
            SceneSerializer::save(author.scene, author.resources, (Roots::scenes() / "main.json").string())
        );
    }
    Project tower;
    tower.name       = "Tower Climb";
    tower.version    = "0.3.0";
    tower.entryScene = "scenes/main.json";

    Game game;
    game.engine().open(tower);
    REQUIRE(Vkm::App::bootPlayedWorld(game.engine(), "play"));
    game.run(2);

    CHECK(GameReader::read == "Tower Climb 0.3.0");
}

TEST("a game that quits ends its run at the frame's end, and no frame runs after it") {
    Game game;
    addBehavior<Quitter>(game.scene(), game.scene().createEntity());

    int frames = 0;
    game.run(6, [&](int frame) { frames = frame; });

    CHECK(frames == 2);
}

TEST("what a behavior carries lasts through a load and a restart, a spawn callback reads the same, and the session's end drops it") {
    openProject();
    {
        World author;
        addBehavior<Carrier>(author.scene, author.scene.createEntity());
        REQUIRE(
            SceneSerializer::save(author.scene, author.resources, (Roots::scenes() / "carried.json").string())
        );
    }
    Game game;
    addBehavior<Carrier>(game.scene(), game.scene().createEntity()).next = "scenes/carried.json";
    GamePlayers players(game.engine().net(), game.engine().carried());

    int counted = 0;
    game.runUntil(60, [&](int) {
        counted = players.carried<Worlds>().count;
        return counted == 3;
    });

    CHECK(counted == 3);
    CHECK(game.engine().carried().find<Worlds>() == nullptr);
}
