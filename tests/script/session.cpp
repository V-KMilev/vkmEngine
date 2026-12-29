// What a behavior can ask of the session it plays in.

#include <string>

#include "base/container/type_values.h"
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

} // namespace ScriptSession

VKM_BEHAVIOR(::ScriptSession::Carrier)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace ScriptSession;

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
