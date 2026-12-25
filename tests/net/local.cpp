// What a behavior on a server makes for its own machine alone, beside what it makes for every end.

#include <cstddef>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "ecs/component/scene/transform.h"
#include "io/scene/prefab.h"
#include "io/scene/prefab_ref.h"

#include "harness/check.h"
#include "harness/game.h"
#include "harness/match.h"
#include "harness/projects.h"
#include "harness/world.h"

// Named, because Clang warns of an unused NAME in an anonymous namespace.
namespace LocalPlay {

// Once asked, a server's makes one of everything that a behavior can.
class Maker : public Vkm::Engine::Behavior<Maker> {
    public:
        void onFixedUpdate(float) override {
            if (net().role() != Vkm::Engine::NetRole::Server || !std::exchange(asked, false)) return;
            const Vkm::Engine::PrefabRef mark{"prefabs/mark.json"};
            const glm::vec3 up(0.0f, 1.0f, 0.0f);
            local = {
                spawn("Spark"),
                spawn("Label", mover),
                instantiate(mark, {}),
                instantiate(mark, {}, mover),
                instantiateOn(mark, {}, glm::vec3(0.0f), up),
                instantiateOn(mark, mover, glm::vec3(0.0f), up)
            };
            // The wire tells of an entity by what it holds.
            for (const size_t spawned : {0u, 1u}) scene().add(local[spawned], Vkm::Engine::Transform{});
            shared = instantiateShared(mark, {});
        }

        static inline bool                               asked = false;
        static inline Vkm::Engine::EntityId              mover;
        static inline std::vector<Vkm::Engine::EntityId> local;
        static inline Vkm::Engine::EntityId              shared;
};

} // namespace LocalPlay

VKM_BEHAVIOR(::LocalPlay::Maker)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
using LocalPlay::Maker;

TEST("what a server's behavior spawns or instantiates stays on the server, and a client, one that joins later too, gets only what is shared") {
    openProject();
    {
        World author;
        const EntityId mark = author.scene.createEntity();
        author.scene.add(mark, Transform{});
        REQUIRE(Prefab::save(author.scene, mark, "prefabs/mark.json", author.resources));
    }
    constexpr int SECOND = static_cast<int>(TICK_RATE);
    Match match([](Scene& scene) { addBehavior<Maker>(scene, scene.createEntity()); });
    size_t loaded = 0;
    match.playTwo(3 * SECOND, [&](int frame) {
        if (frame == SECOND) {
            loaded       = match.client.scene().entityCount();
            Maker::mover = match.crates[0];
            Maker::asked = true;
            REQUIRE(match.second.scene().entityCount() == loaded);
        }
        if (frame < 3 * SECOND) return;
        for (const EntityId made : Maker::local) CHECK(match.server.scene().isAlive(made));
        REQUIRE(match.server.scene().isAlive(Maker::shared));
        for (Game* end : {&match.client, &match.second}) {
            REQUIRE(end->engine().net().isPlaying());
            CHECK(end->scene().liveAt(Maker::shared.slot()));
            CHECK(end->scene().entityCount() == loaded + 1);
        }
    }, 2 * SECOND);
    CHECK(Maker::local.size() == 6u);
}
