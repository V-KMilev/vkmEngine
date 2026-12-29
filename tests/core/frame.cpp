// The staged frame, as a game's systems see it: the order they run in, what each finds from the stages before it, and when the world is let tick.

#include <functional>
#include <initializer_list>
#include <string>
#include <vector>

#include "base/event/event_bus.h"
#include "core/clock.h"
#include "core/frame/arrival/render_readiness.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame/tick_hold.h"
#include "core/host_chrome.h"
#include "ecs/component/landscape/water.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "io/asset/engine_assets.h"
#include "resource/asset/mesh_asset.h"
#include "resource/async_load_queue.h"
#include "resource/resource_manager.h"
#include "system/script/behavior.h"
#include "system/script/behaviors.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/world.h"

namespace FrameHooks {

class ContactCounter : public Vkm::Engine::Behavior<ContactCounter> {
    public:
        void onCollisionEnter(const Vkm::Engine::Collision&) override { ++begun; }

        static inline int begun = 0;  ///< Every instance's, from the start of the run.
};

} // namespace FrameHooks

VKM_BEHAVIOR(::FrameHooks::ContactCounter)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace Physics = Vkm::Physics;

namespace {

struct Tock {
    uint32_t tick = 0;
};

class Recorder : public System {
    public:
        Recorder(std::vector<std::string>& log, std::string name) : m_log(log), m_name(std::move(name)) {}
        ~Recorder() override = default;

        Recorder(const Recorder& other) = delete;
        Recorder& operator=(const Recorder& other) = delete;

        Recorder(Recorder && other) = delete;
        Recorder& operator=(Recorder && other) = delete;

    public:
        void init(FrameContext&) override { m_log.push_back(m_name + " init"); }
        void fixedUpdate(FrameContext&) override { m_log.push_back(m_name + " tick"); }
        void update(FrameContext& ctx) override {
            m_log.push_back(m_name + " frame");
            m_sawVisibility = ctx.visibility != nullptr;
            if (m_look) m_look(ctx);
        }
        void shutdown(FrameContext&) override { m_log.push_back(m_name + " shutdown"); }

        bool sawVisibility() const { return m_sawVisibility; }

        void setLook(std::function<void(FrameContext&)> look) { m_look = std::move(look); }

    private:
        std::vector<std::string>&          m_log;
        std::string                        m_name;
        bool                               m_sawVisibility = false;
        std::function<void(FrameContext&)> m_look;
};

MeshHandle addDecoding(ResourceManager& resources, const std::string& name) {
    MeshAsset stub;
    stub.loading = true;
    return resources.add(std::move(stub), name);
}

void decoded(ResourceManager& resources, MeshHandle mesh) {
    const uint64_t uid = resources.get(mesh).uid();
    resources.loads()->pushMesh({mesh, uid, engineShape(EngineShapes::POOL)});
}

class Thrower : public System {
    public:
        static constexpr uint32_t TICK = 3;  ///< At two ticks a frame, the first of the second frame.

        explicit Thrower(bool decoding) : m_decoding(decoding) {}
        ~Thrower() override = default;

        Thrower(const Thrower& other) = delete;
        Thrower& operator=(const Thrower& other) = delete;

        Thrower(Thrower && other) = delete;
        Thrower& operator=(Thrower && other) = delete;

    public:
        void fixedUpdate(FrameContext& ctx) override {
            const uint32_t tick = ctx.clock.tick();
            if (tick > TICK) m_heights.push_back(positionOf(ctx.scene, m_crate).y);
            if (tick != TICK) return;

            m_floor = m_decoding ? addDecoding(ctx.resources, "test:floor")
                                 : ctx.resources.add(engineShape(EngineShapes::POOL), "test:floor");
            ColliderPart part;
            part.shape = ColliderShape::Mesh;
            part.mesh  = m_floor;

            const EntityId ground = addBody(ctx.scene, glm::vec3(0.0f), part, Physics::Motion::Static);
            m_crate = addCrate(ctx.scene, {0.0f, 0.52f, 0.0f});
            // The floor holds the crate with its speed kept: a bouncy pair would throw it back up at their restitution's share of it.
            bodyOf(ctx.scene, ground).restitution     = 0.0f;
            bodyOf(ctx.scene, m_crate).restitution    = 0.0f;
            bodyOf(ctx.scene, m_crate).linearVelocity = {0.0f, -120.0f, 0.0f};
        }

        MeshHandle floor() const { return m_floor; }

        const std::vector<float>& heights() const { return m_heights; }

    private:
        bool               m_decoding = true;
        MeshHandle         m_floor;
        EntityId           m_crate;
        std::vector<float> m_heights;
};

} // namespace

TEST("the engine runs its stages in order, each seeing what the stages before it made") {
    Game game;
    std::vector<std::string> log;
    // Registered last stage first: the order seen is the stages', not the registration's.
    const char* names[]    = {"input", "simulation", "transform", "visibility", "render", "editor"};
    Recorder* recorders[6] = {};
    for (int stage = 5; stage >= 0; --stage) {
        recorders[stage] = &game.engine().addSystem<Recorder>(
            static_cast<SystemStage>(stage),
            log,
            names[stage]
        );
    }

    // What a tick enqueues in the Input stage is heard before the Simulation stage runs that tick.
    std::vector<uint32_t> heard, heardBySimulation;
    game.events().subscribe<Tock>([&](const Tock& t) { heard.push_back(t.tick); });
    struct Ticker : System {
        void fixedUpdate(FrameContext& ctx) override { ctx.events.enqueue(Tock{ctx.clock.tick()}); }
    };
    struct Hearer : System {
        std::vector<uint32_t>& heard;
        std::vector<uint32_t>& seen;
        Hearer(std::vector<uint32_t>& h, std::vector<uint32_t>& s) : heard(h), seen(s) {}
        void fixedUpdate(FrameContext&) override { seen.push_back(heard.empty() ? 0u : heard.back()); }
    };
    game.engine().addSystem<Ticker>(SystemStage::Input);
    game.engine().addSystem<Hearer>(SystemStage::Simulation, heard, heardBySimulation);

    // A parent the Input stage moves each frame: the Transform stage, after the hierarchy's resolve, finds its child where the move put it that same frame.
    Scene& scene = game.scene();
    const EntityId parent = scene.createEntity();
    const EntityId child  = scene.createEntity();
    scene.add(parent, Transform{});
    Transform offset;
    offset.position = {0.0f, 1.0f, 0.0f};
    scene.add(child, offset);
    HierarchyOperations::setParent(scene, child, parent);
    recorders[0]->setLook([&](FrameContext& ctx) {
        ctx.scene.get<Transform>(parent).position.x += 1.0f;
    });
    std::vector<float> childX;
    recorders[2]->setLook([&](FrameContext& ctx) {
        childX.push_back(ctx.scene.get<WorldTransform>(child).model[3].x);
    });

    game.run(2, {}, 2);

    std::vector<std::string> expected;
    for (const char* name : names) expected.push_back(std::string(name) + " init");
    for (int frame = 0; frame < 2; ++frame) {
        for (int tick = 0; tick < 2; ++tick) {
            for (const char* name : names) expected.push_back(std::string(name) + " tick");
        }
        for (const char* name : names) expected.push_back(std::string(name) + " frame");
    }
    for (int stage = 5; stage >= 0; --stage) expected.push_back(std::string(names[stage]) + " shutdown");
    CHECK(log == expected);

    CHECK(!recorders[1]->sawVisibility());
    CHECK(recorders[4]->sawVisibility());
    CHECK(recorders[5]->sawVisibility());
    CHECK(heardBySimulation == std::vector<uint32_t>{1, 2, 3, 4});
    CHECK(childX == std::vector<float>{1.0f, 2.0f});
}

TEST("no tick runs while the frame's programs are still being built, and the world starts once they are") {
    Game game;
    // Written after the frame is drawn, as the renderer says how far it is: the next frame reads it.
    struct Renderer : System {
        int frame = 0;
        void update(FrameContext& ctx) override {
            ++frame;
            ctx.readiness.programs = 3;
            ctx.readiness.compiled = frame < 4 ? 1u : 3u;
        }
    };
    game.engine().addSystem<Renderer>(SystemStage::Editor);

    std::vector<uint32_t> ticks;
    game.run(7, [&](int) { ticks.push_back(game.clock().tick()); }, 2);

    // Frame 1 ran before anything said it was compiling; frames 2 to 4 read "compiling" and run none; frame 5 reads "built" and takes the steps asked meanwhile, which waited.
    CHECK(ticks == std::vector<uint32_t>{2, 2, 2, 2, 10, 12, 14});
}

TEST("a world played alone starts behind the splash or the loading screen, and stands still there until it is first seen") {
    const auto play = [](void (SceneChange::*setCovers)(bool), bool served) {
        Game game;
        if (served) REQUIRE(game.serve(0, 4, 60));
        SceneChange& sceneChange = game.engine().sceneChange();
        sceneChange.coverUntilReady();
        (sceneChange.*setCovers)(true);

        std::vector<uint32_t> ticks;
        game.run(8, [&](int frame) {
            ticks.push_back(game.clock().tick());
            // It lifts after frame 5, and covers the world again after frame 7.
            if (frame == 5 || frame == 7) (sceneChange.*setCovers)(frame == 7);
        }, 2);
        return ticks;
    };
    // Its arrival waits for a frame of its own after the one it came in. Frames 2 and 6 take the steps asked before them too, which waited.
    const std::vector<uint32_t> alone{0, 4, 4, 4, 4, 12, 14, 16};
    CHECK(play(&SceneChange::setSplashCovers, false) == alone);
    CHECK(play(&SceneChange::setScreenCovers, false) == alone);
    CHECK(play(&SceneChange::setScreenCovers, true) == std::vector<uint32_t>{2, 4, 6, 8, 10, 12, 14, 16});
}

TEST("a mesh collider made in play stops a crate the tick after, its triangles built off the frame, and one whose mesh decodes however long the decode takes") {
    // A decoding floor's decode lands that many frames after the frame it was made in. Its tick and the next fall in one frame: the next waits for the floor all the same.
    const auto play = [](bool decoding, int frames) {
        Game game;
        Thrower& thrower = game.engine().addSystem<Thrower>(SystemStage::Simulation, decoding);
        game.run(16, [&](int frame) {
            if (decoding && frame == 2 + frames) decoded(game.resources(), thrower.floor());
        }, 2);
        return thrower.heights();
    };
    const std::vector<float> built = play(false, 0);
    const std::vector<float> soon  = play(true, 1);
    const std::vector<float> late  = play(true, 8);

    // Every tick asked ran in the end, the first after the throw held by the floor, which carried through would leave the crate 1.5 m under it.
    for (const std::vector<float>* heights : {&built, &soon}) {
        REQUIRE(heights->size() == 32u - Thrower::TICK);
        CHECK(heights->front() > 0.0f);
        CHECK_NEAR(heights->back(), 0.5f, 0.01f);
    }
    CHECK(late == soon);
}

TEST("a collider's mesh committed in every frame lets a tick run between its builds") {
    World frame;
    const MeshHandle floor = frame.resources.add(engineShape(EngineShapes::POOL), "test:floor");
    ColliderPart part;
    part.shape = ColliderShape::Mesh;
    part.mesh  = floor;
    addBody(frame.scene, glm::vec3(0.0f), part, Physics::Motion::Static);

    int ticks = 0;
    const auto threeTicks = [&] {
        frame.resources.commit(floor);
        buildColliderTriangles(frame.scene, frame.resources);
        ticks += ticksWait(frame.scene, frame.resources) ? 0 : 1;
        return ticks == 3;
    };
    WAIT_FOR(threeTicks());
}

TEST("a contact begun in the tick before the world is held is heard as the first tick after the hold begins") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    // Sunk a little into the floor, so the contact begins in the first tick.
    const EntityId crate = addCrate(scene, {0.0f, 0.49f, 0.0f});
    addBehavior<FrameHooks::ContactCounter>(scene, crate);
    // After the physics of the frame's first tick, a collider of a mesh still decoding, which holds the second.
    struct Spawner : System {
        MeshHandle far;
        void fixedUpdate(FrameContext& ctx) override {
            if (ctx.clock.tick() != 1) return;
            ColliderPart part;
            part.shape = ColliderShape::Mesh;
            part.mesh  = far = addDecoding(ctx.resources, "test:far floor");
            addBody(ctx.scene, glm::vec3(0.0f, -10.0f, 0.0f), part, Physics::Motion::Static);
        }
    };
    const Spawner& spawner = game.engine().addSystem<Spawner>(SystemStage::Simulation);

    std::vector<uint32_t> ticks;
    std::vector<int>      begun;
    game.run(4, [&](int frame) {
        ticks.push_back(game.clock().tick());
        begun.push_back(FrameHooks::ContactCounter::begun);
        if (frame == 2) decoded(game.resources(), spawner.far);
    }, 2);

    // Held after the first tick, until the mesh lands; the contact waits for the tick, not lost to the hold.
    CHECK(ticks[0] == 1u);
    CHECK(ticks[1] == 1u);
    CHECK(begun[1] == 0);
    CHECK(ticks.back() > 1u);
    CHECK(begun.back() >= 1);
}

TEST("a mesh only drawn holds no tick while it decodes, and the same mesh made water holds them until it lands") {
    Game game;
    MeshHandle pond;
    EntityId   entity;
    std::vector<uint32_t> ticks;
    game.run(8, [&](int frame) {
        if (frame == 1) {
            pond   = addDecoding(game.resources(), "test:pond");
            entity = game.scene().createEntity();
            game.scene().add(entity, Transform{});
            Mesh mesh;
            mesh.mesh = pond;
            game.scene().add(entity, mesh);
        }
        if (frame == 3) game.scene().add(entity, Water{});
        if (frame == 5) decoded(game.resources(), pond);
        ticks.push_back(game.clock().tick());
    }, 2);

    // Drawn alone it decodes through frames 2 and 3, which tick; as water it holds frames 4 to 6, the last landing it; frame 7 runs the ticks asked meanwhile.
    CHECK(ticks == std::vector<uint32_t>{2, 4, 6, 6, 6, 6, 14, 16});
}
