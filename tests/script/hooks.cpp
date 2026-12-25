// When a behavior's hooks run, in what order and on which clock.

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "base/event/event_bus.h"
#include "core/clock.h"
#include "core/frame/arrival/render_readiness.h"
#include "core/frame/arrival/scene_change.h"
#include "debug/error/engine_error_log.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "io/project/roots.h"
#include "io/scene/scene_serializer.h"
#include "system/script/behavior.h"
#include "system/script/behavior_system.h"
#include "system/script/behaviors.h"
#include "system/splash/splash_system.h"

#include "harness/check.h"
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "harness/world.h"

namespace ScriptHooks {

using namespace Vkm::Engine;

std::vector<std::string>& journal() {
    static std::vector<std::string> s_lines;
    return s_lines;
}

void note(const char* hook, EntityId id) {
    journal().push_back(std::string(hook) + " " + std::to_string(id.slot()));
}

class HookDiarist : public Behavior<HookDiarist> {
    public:
        void onStart() override                    { note("start", entity()); }
        void onFixedUpdate(float) override         { note("fixed", entity()); }
        void onUpdate(float) override              { note("update", entity()); }
        void onRealtimeUpdate(float) override      { note("realtime", entity()); }
        void onDestroy() override                  { note("destroy", entity()); }
        void onCollisionEnter(const Collision& hit) override {
            note(("hit by " + std::to_string(hit.other.slot()) + ":").c_str(), entity());
        }
        void onTriggerEnter(EntityId other) override {
            note(("entered by " + std::to_string(other.slot()) + ":").c_str(), entity());
        }
};

// Notes each of its contact hooks that runs, with the entity that the hook names.
class Witness : public Behavior<Witness> {
    public:
        void onCollisionEnter(const Collision& hit) override { note("collision enter", hit.other); }
        void onCollisionStay(const Collision& hit) override  { note("collision stay", hit.other); }
        void onCollisionExit(const Collision& hit) override  { note("collision exit", hit.other); }
        void onTriggerEnter(EntityId other) override         { note("trigger enter", other); }
        void onTriggerStay(EntityId other) override          { note("trigger stay", other); }
        void onTriggerExit(EntityId other) override          { note("trigger exit", other); }
};

class Fuse : public Behavior<Fuse> {
    public:
        void onFixedUpdate(float) override {
            ++lit;
            throw std::runtime_error("the fuse blew");
        }

    public:
        static inline int lit = 0;
};

struct Complaint {};

class Grumbler : public Behavior<Grumbler> {
    public:
        void onStart() override {
            subscribe([](const Complaint&) { throw std::runtime_error("the listener blew"); });
        }
        void onFixedUpdate(float) override { ++ticks; }

    public:
        static inline int ticks = 0;
};

// A component of a game's own, with no reflect block.
struct Score {
    int points = 0;
};

// Gets a component of an entity in every tick, as if it had to be there.
class Getter : public Behavior<Getter> {
    public:
        void onFixedUpdate(float) override {
            ++ticks;
            if (wantsScore) ++get<Score>(from).points;
            else            get<Rigidbody>(from).gravityScale = 0.0f;
        }

    public:
        EntityId from;
        bool     wantsScore = false;
        int      ticks      = 0;
};

// Adds a Transform to its entity in every tick, as if there were none.
class Adder : public Behavior<Adder> {
    public:
        void onFixedUpdate(float) override {
            ++ticks;
            add(Transform{});
        }

    public:
        int ticks = 0;
};

class PauseMenu : public Behavior<PauseMenu> {
    public:
        void onRealtimeUpdate(float) override {
            if (closing) destroy(std::exchange(closing, EntityId{}));
            if (!quitTo.empty()) loadScene(std::exchange(quitTo, std::string()));
        }

    public:
        EntityId    closing;
        std::string quitTo;
};

class CoverWatch : public Behavior<CoverWatch> {
    public:
        void onUpdate(float) override { seen.push_back(isCovered()); }

        static inline std::vector<bool> seen;  ///< One entry a frame, in order.
};

class PlayClock : public Behavior<PlayClock> {
    public:
        void onUpdate(float) override { read.push_back(playTime()); }

        static inline std::vector<double> read;  ///< One entry a frame that time flows, in order.
};

class Patient : public Behavior<Patient> {
    public:
        void onStart() override { after(60.0f, [] {}); }
};

// Destroys its entity, or an ancestor of it, from one of its own hooks, as a bullet does when it strikes.
class Bullet : public Behavior<Bullet> {
    public:
        enum class Ends { InFixedUpdate, InAfter, OnContact };

        void onStart() override {
            after(60.0f, [] {});
            if (ends == Ends::InAfter) after(0.0f, [this] { end(); });
        }
        void onFixedUpdate(float) override {
            if (ends == Ends::InFixedUpdate) end();
        }
        void onCollisionEnter(const Collision&) override {
            if (ends == Ends::OnContact) end();
        }
        void onDestroy() override { ++destroyed; }

        static void operator delete(void* memory) {
            if (ending) freedWhileEnding = true;
            ++freed;
            ::operator delete(memory);
        }

    public:
        Ends     ends = Ends::InFixedUpdate;
        EntityId doomed;

        static inline bool ending           = false;
        static inline bool freedWhileEnding = false;
        static inline int  freed            = 0;
        static inline int  destroyed        = 0;

    private:
        void end() {
            ending = true;
            scene().destroyEntity(doomed);
            ending = false;
        }
};

// Makes an entity with a HookDiarist in a tick, and reports the touch that the physics finds for it in that tick.
class Spawner : public Behavior<Spawner> {
    public:
        void onFixedUpdate(float) override {
            if (++ticks != makeOn) return;
            made = scene().createEntity();
            addBehavior<HookDiarist>(made);
            events().enqueue(CollisionEvent{wall, made});
        }

    public:
        EntityId wall;
        EntityId made;
        int      makeOn = 0;
        int      ticks  = 0;
};

class Tally : public Behavior<Tally> {};

class Mark : public Behavior<Mark> {};

// Goes through every Mark as often as asked in a frame, as a HUD that asks once for each of its rows.
class Repeater : public Behavior<Repeater> {
    public:
        void onUpdate(float) override {
            for (int call = 0; call < calls; ++call) forEachBehavior<Mark>([this](EntityId, Mark&) { ++seen; });
        }

    public:
        int calls = 1;
        int seen  = 0;
};

// Goes through each Tally, and inside each through every Mark, as a HUD goes through its lamps and their lights. One of its calls is ended by a throw.
class Census : public Behavior<Census> {
    public:
        struct Stop {};

        void onUpdate(float) override {
            seen.clear();
            forEachBehavior<Tally>([this](EntityId tally, Tally&) {
                forEachBehavior<Mark>([this](EntityId mark, Mark&) { seen.push_back(mark); });
                seen.push_back(tally);
                if (!throws) return;
                try {
                    forEachBehavior<Mark>([](EntityId, Mark&) { throw Stop{}; });
                } catch (const Stop&) {
                    ++stopped;
                }
            });
        }

    public:
        std::vector<EntityId> seen;  ///< Each frame's: the Marks, then the Tally they were gone through for.
        bool                  throws  = false;
        int                   stopped = 0;
};

} // namespace ScriptHooks

VKM_BEHAVIOR(::ScriptHooks::HookDiarist)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptHooks::Witness)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptHooks::Fuse)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptHooks::Grumbler)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptHooks::Getter)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptHooks::Adder)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptHooks::PauseMenu)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptHooks::CoverWatch)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptHooks::PlayClock)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptHooks::Patient)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptHooks::Bullet)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptHooks::Spawner)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptHooks::Tally)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptHooks::Mark)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptHooks::Repeater)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptHooks::Census)
VKM_REFLECT_END()

using namespace Vkm::Test;
using namespace ScriptHooks;
namespace Physics = Vkm::Physics;

namespace {

std::string at(const char* hook, EntityId id) { return std::string(hook) + " " + std::to_string(id.slot()); }

EntityId addBox(Scene& scene, const glm::vec3& position, const glm::vec3& half, Physics::Motion motion) {
    const EntityId id = scene.createEntity();
    Transform transform;
    transform.position = position;
    scene.add(id, transform);
    Rigidbody body;
    body.motion = motion;
    scene.add(id, body);
    Collider collider;
    collider.parts[0].shape       = ColliderShape::Box;
    collider.parts[0].halfExtents = half;
    scene.add(id, collider);
    return id;
}

void runFrame(World& world, BehaviorSystem& behaviors) {
    world.clock.beginFrame();
    while (world.clock.consumeFixedStep()) {
        world.events.flush();
        behaviors.fixedUpdate(world);
    }
    world.events.flush();
    behaviors.update(world);
    world.sceneChange.update(world);
}

void frame(World& world, BehaviorSystem& behaviors, int steps) {
    world.clock.setPaused(true);
    world.clock.requestStep(steps);
    runFrame(world, behaviors);
}

} // namespace

TEST("a behavior starts before its first tick's hooks, then runs fixed, update and realtime in slot order, and is destroyed with its entity") {
    Game game;
    Scene& scene = game.scene();
    const EntityId first  = scene.createEntity();
    const EntityId second = scene.createEntity();
    // The high slot first, so the order in storage is not that of the slots.
    addBehavior<HookDiarist>(scene, second);
    addBehavior<HookDiarist>(scene, first);

    game.run(3, [&](int frame) { if (frame == 2) scene.destroyEntity(second); }, 2);

    // The first frame lasts no time, so it has no realtime pass.
    const std::vector<std::string> expected = {
        at("start", first),    at("start", second),
        at("fixed", first),    at("fixed", second),    at("fixed", first),  at("fixed", second),
        at("update", first),   at("update", second),
        at("fixed", first),    at("fixed", second),    at("fixed", first),  at("fixed", second),
        at("update", first),   at("update", second),
        at("realtime", first), at("realtime", second),
        at("destroy", second),
        at("fixed", first),    at("fixed", first),
        at("update", first),
        at("realtime", first),
        at("destroy", first),  // The engine's end ends the session.
    };
    CHECK(journal().size() == expected.size());
    for (size_t i = 0; i < std::min(
        journal().size(),
        expected.size()
    ); ++i) CHECK(journal()[i] == expected[i]);
}

TEST("a collision is heard by the behaviors of both bodies, and a trigger's by the trigger's") {
    Game game;
    Scene& scene = game.scene();
    const EntityId floor = addBox(scene, {0.0f, -0.5f, 0.0f}, {20.0f, 0.5f, 20.0f}, Physics::Motion::Static);
    const EntityId zone  = addBox(scene, {0.0f, 3.0f, 0.0f}, {2.0f, 0.5f, 2.0f}, Physics::Motion::Static);
    scene.get<Collider>(zone).isTrigger = true;
    const EntityId crate = addBox(scene, {0.0f, 5.0f, 0.0f}, glm::vec3(0.5f), Physics::Motion::Dynamic);
    for (const EntityId id : {floor, zone, crate}) addBehavior<HookDiarist>(scene, id);

    game.run(120);

    const auto heard = [](const std::string& line) {
        int n = 0;
        for (const std::string& seen : journal()) n += seen == line;
        return n;
    };
    const auto slot = [](EntityId id) { return std::to_string(id.slot()); };
    // Both bodies hear every landing, but a trigger's entry is heard once.
    const int floorHeard = heard("hit by " + slot(crate) + ": " + slot(floor));
    CHECK(floorHeard >= 1);
    CHECK(heard("hit by " + slot(floor) + ": " + slot(crate)) == floorHeard);
    CHECK(heard("entered by " + slot(crate) + ": " + slot(zone)) == 1);
}

TEST("steps asked while the world is held run when it is let go, with onUpdate and the contacts of their ticks") {
    Game game;
    Scene& scene = game.scene();
    const EntityId floor = addBox(scene, {0.0f, -0.5f, 0.0f}, {20.0f, 0.5f, 20.0f}, Physics::Motion::Static);
    const EntityId crate = addBox(scene, {0.0f, 1.0f, 0.0f}, glm::vec3(0.5f), Physics::Motion::Dynamic);
    addBehavior<HookDiarist>(scene, crate);
    // A program still building holds the world. The clock follows one frame later, so frames 3 to 60 run no tick, and frame 61 runs every step asked for meanwhile.
    struct Renderer : System {
        int frame = 0;
        void update(FrameContext& ctx) override {
            ++frame;
            ctx.readiness.programs = 1;
            ctx.readiness.compiled = frame >= 2 && frame < 60 ? 0u : 1u;
        }
    };
    game.engine().addSystem<Renderer>(SystemStage::Editor);

    std::vector<std::string> letGo;
    game.run(61, [&](int frame) {
        if (frame == 60) journal().clear();
        if (frame == 61) letGo = journal();
    });

    const auto heard = [&](const std::string& line) { return std::count(letGo.begin(), letGo.end(), line); };
    CHECK(heard(at("fixed", crate)) == 59);
    CHECK(heard(at("update", crate)) == 1);
    CHECK(heard("hit by " + std::to_string(floor.slot()) + ": " + std::to_string(crate.slot())) >= 1);
}

TEST("while the host holds the world onUpdate and onFixedUpdate wait, onRealtimeUpdate runs, and nothing new starts") {
    World world;
    BehaviorSystem behaviors;
    behaviors.init(world);
    const EntityId early = world.scene.createEntity();
    const EntityId late  = world.scene.createEntity();
    addBehavior<HookDiarist>(world.scene, early);
    frame(world, behaviors, 1);
    frame(world, behaviors, 1);

    journal().clear();
    // It starts only when the host steps the world.
    addBehavior<HookDiarist>(world.scene, late);
    for (int i = 0; i < 3; ++i) frame(world, behaviors, 0);
    const std::vector<std::string> paused = journal();

    journal().clear();
    frame(world, behaviors, 1);
    const std::vector<std::string> resumed = journal();
    behaviors.shutdown(world);

    CHECK(paused == std::vector<std::string>(3, at("realtime", early)));
    const std::vector<std::string> expected = {
        at("start", late),  at("fixed", early),  at("fixed", late),
        at("update", early), at("update", late), at("realtime", early), at("realtime", late),
    };
    CHECK(resumed == expected);
}

TEST("while the host holds the world, a destroy or a scene load asked from onRealtimeUpdate still happens") {
    openProject();
    {
        World author;
        author.scene.add(author.scene.createEntity(), makeName("Title"));
        REQUIRE(
            SceneSerializer::save(author.scene, author.resources, (Roots::scenes() / "title.json").string())
        );
    }
    World world;
    BehaviorSystem behaviors;
    behaviors.init(world);
    const EntityId popup = world.scene.createEntity();
    PauseMenu& buttons   = addBehavior<PauseMenu>(world.scene, world.scene.createEntity());
    // The first frame lasts no time, so it has no realtime pass.
    frame(world, behaviors, 1);
    frame(world, behaviors, 1);

    buttons.closing = popup;
    frame(world, behaviors, 0);
    const bool closed = !world.scene.isAlive(popup);
    buttons.quitTo = "scenes/title.json";
    frame(world, behaviors, 0);
    behaviors.shutdown(world);

    CHECK(closed);
    CHECK(findNamed(world.scene, "Title"));
    const auto* scripts = world.scene.storage<ScriptComponent>();
    CHECK((!scripts || scripts->size() == 0u));
}

TEST("while the game's pause or a menu stands its time, what is new in a world the host plays starts and runs onRealtimeUpdate, and nothing that takes time runs") {
    for (const bool menu : {false, true}) {
        World world;
        BehaviorSystem behaviors;
        behaviors.init(world);
        if (menu) world.clock.setMenuShown(true);
        else      world.clock.setGamePaused(true);
        const EntityId id = world.scene.createEntity();
        addBehavior<HookDiarist>(world.scene, id);
        journal().clear();
        for (int i = 0; i < 3; ++i) runFrame(world, behaviors);
        behaviors.shutdown(world);

        // The first frame lasts no time, so it has no realtime pass. The second starts the behavior.
        const std::vector<std::string> expected = {
            at("start", id), at("realtime", id), at("realtime", id), at("destroy", id),
        };
        CHECK(journal() == expected);
    }
}

TEST("a world loaded while the game's pause stands its time starts, standing, so a behavior of it can resume the clock") {
    openProject();
    {
        World author;
        const EntityId title = author.scene.createEntity();
        author.scene.add(title, makeName("Title"));
        addBehavior<HookDiarist>(author.scene, title);
        REQUIRE(
            SceneSerializer::save(author.scene, author.resources, (Roots::scenes() / "title.json").string())
        );
    }
    World world;
    BehaviorSystem behaviors;
    behaviors.init(world);
    PauseMenu& buttons = addBehavior<PauseMenu>(world.scene, world.scene.createEntity());
    runFrame(world, behaviors);
    runFrame(world, behaviors);

    world.clock.setGamePaused(true);
    buttons.quitTo = "scenes/title.json";
    runFrame(world, behaviors);
    const EntityId title = findNamed(world.scene, "Title");
    REQUIRE(title);
    journal().clear();
    runFrame(world, behaviors);
    runFrame(world, behaviors);
    behaviors.shutdown(world);

    const std::vector<std::string> expected = {
        at("start", title), at("realtime", title), at("realtime", title), at("destroy", title),
    };
    CHECK(journal() == expected);
}

TEST("a scene asked for by a world replaced before the frame's end is not loaded") {
    openProject();
    {
        World author;
        author.scene.add(author.scene.createEntity(), makeName("Title"));
        REQUIRE(
            SceneSerializer::save(author.scene, author.resources, (Roots::scenes() / "title.json").string())
        );
    }
    World world;
    BehaviorSystem behaviors;
    behaviors.init(world);
    PauseMenu& buttons = addBehavior<PauseMenu>(world.scene, world.scene.createEntity());
    frame(world, behaviors, 1);
    frame(world, behaviors, 1);

    // The world is replaced before the frame that asked for the scene ends, as the editor's Stop does.
    buttons.quitTo = "scenes/title.json";
    world.clock.beginFrame();
    behaviors.update(world);
    Scene replaced;
    world.scene.swap(replaced);
    world.sceneChange.update(world);
    behaviors.shutdown(world);

    CHECK(!findNamed(world.scene, "Title"));
}

TEST("a behavior hears a collision and a trigger begin, last and end, each in a hook of its own, and the end too when the other is destroyed") {
    World world;
    BehaviorSystem behaviors;
    behaviors.init(world);
    const EntityId wall = world.scene.createEntity();
    const EntityId ball = world.scene.createEntity();
    addBehavior<Witness>(world.scene, wall);
    const auto touch = [&](ContactPhase phase) {
        world.events.enqueue(CollisionEvent{wall, ball, phase});
        frame(world, behaviors, 1);
        world.events.enqueue(TriggerEvent{wall, ball, phase});
        frame(world, behaviors, 1);
    };

    touch(ContactPhase::Began);
    touch(ContactPhase::Stayed);
    world.scene.destroyEntity(ball);
    touch(ContactPhase::Ended);
    behaviors.shutdown(world);

    const std::vector<std::string> expected = {
        at("collision enter", ball), at("trigger enter", ball),
        at("collision stay", ball),  at("trigger stay", ball),
        at("collision exit", ball),  at("trigger exit", ball),
    };
    CHECK(journal() == expected);
}

TEST("a contact is heard as the tick after its own begins, however long the game stands between them") {
    World world;
    BehaviorSystem behaviors;
    behaviors.init(world);
    const EntityId a = world.scene.createEntity();
    const EntityId b = world.scene.createEntity();
    addBehavior<HookDiarist>(world.scene, a);
    addBehavior<HookDiarist>(world.scene, b);
    frame(world, behaviors, 1);
    const auto hits = [] {
        int n = 0;
        for (const std::string& line : journal()) n += line.rfind("hit by", 0) == 0;
        return n;
    };

    world.events.enqueue(CollisionEvent{a, b});
    frame(world, behaviors, 1);
    CHECK(hits() == 2);
    // The contact waits for the next tick, because physics found it on a tick.
    world.events.enqueue(CollisionEvent{a, b});
    frame(world, behaviors, 0);
    CHECK(hits() == 2);
    frame(world, behaviors, 1);
    CHECK(hits() == 4);
    behaviors.shutdown(world);
}

TEST("a contact's hooks run on the tick, whatever the frame rate: before the next tick's onFixedUpdate, not after the frame's ticks") {
    World world;
    BehaviorSystem behaviors;
    behaviors.init(world);
    const EntityId a = world.scene.createEntity();
    const EntityId b = world.scene.createEntity();
    addBehavior<HookDiarist>(world.scene, a);
    frame(world, behaviors, 1);
    journal().clear();

    world.events.enqueue(CollisionEvent{a, b});
    frame(world, behaviors, 2);
    const std::vector<std::string> expected = {
        "hit by " + std::to_string(b.slot()) + ": " + std::to_string(a.slot()),
        at("fixed", a), at("fixed", a), at("update", a), at("realtime", a),
    };
    CHECK(journal() == expected);
    behaviors.shutdown(world);
}

TEST("a behavior made in a tick hears the contact the physics found for it in that tick, whichever tick of the frame made it") {
    // After a frame of one tick, frames of two: tick 2 begins a frame, and tick 3 ends one.
    for (const int makeOn : {2, 3}) {
        journal().clear();
        World world;
        BehaviorSystem behaviors;
        behaviors.init(world);
        Spawner& spawner = addBehavior<Spawner>(world.scene, world.scene.createEntity());
        spawner.wall     = world.scene.createEntity();
        spawner.makeOn   = makeOn;
        frame(world, behaviors, 1);
        frame(world, behaviors, 2);
        frame(world, behaviors, 2);
        behaviors.shutdown(world);

        REQUIRE(spawner.made);
        const std::vector<std::string>& lines = journal();
        const std::string hit = "hit by " + std::to_string(spawner.wall.slot()) + ": " + std::to_string(spawner.made.slot());
        const auto first = [&](const std::string& line) { return std::find(lines.begin(), lines.end(), line); };
        CHECK(std::count(lines.begin(), lines.end(), hit) == 1);
        CHECK(first(hit) < first(at("fixed", spawner.made)));
    }
}

TEST("a behavior that destroys its entity or an ancestor from its hook, its after() call or its contact gets onDestroy, and lives until the hook returns") {
    struct Case {
        Bullet::Ends ends;
        bool         byParent;
    };
    for (const Case how : {
        Case{Bullet::Ends::InFixedUpdate, false},
        Case{Bullet::Ends::InFixedUpdate, true},
        Case{Bullet::Ends::InAfter, false},
        Case{Bullet::Ends::OnContact, false},
    }) {
        Bullet::freedWhileEnding = false;
        Bullet::freed            = 0;
        Bullet::destroyed        = 0;
        World world;
        BehaviorSystem behaviors;
        behaviors.init(world);
        const EntityId gun  = world.scene.createEntity();
        const EntityId shot = world.scene.createEntity();
        HierarchyOperations::setParent(world.scene, shot, gun);
        Bullet& bullet = addBehavior<Bullet>(world.scene, shot);
        bullet.ends    = how.ends;
        bullet.doomed  = how.byParent ? gun : shot;
        frame(world, behaviors, 1);
        if (how.ends == Bullet::Ends::OnContact) world.events.enqueue(CollisionEvent{gun, shot});
        for (int i = 0; i < 3; ++i) frame(world, behaviors, 1);
        behaviors.shutdown(world);

        CHECK(!world.scene.isAlive(shot));
        CHECK(Bullet::destroyed == 1);
        CHECK(Bullet::freed == 1);
        CHECK(!Bullet::freedWhileEnding);
    }
}

TEST("a throwing hook is reported once and turns its behavior off, a throwing listener only reports, and the rest run on") {
    Game game;
    Scene& scene = game.scene();
    addBehavior<Fuse>(scene, scene.createEntity());
    addBehavior<Grumbler>(scene, scene.createEntity());
    const EntityId steady = scene.createEntity();
    addBehavior<HookDiarist>(scene, steady);

    game.run(10, [&](int frame) { if (frame == 5) game.events().emit(Complaint{}); });
    const EngineErrorLog& errors = game.engine().errors();

    int fixedSteady = 0;
    for (const std::string& line : journal()) fixedSteady += line == at("fixed", steady);
    CHECK(Fuse::lit == 1);
    CHECK(Grumbler::ticks == 10);
    CHECK(fixedSteady == 10);
    REQUIRE(errors.entries().size() == 2);
    CHECK(errors.entries()[0].category == "Behavior");
    CHECK(errors.entries()[0].source == "Fuse / onFixedUpdate");
    CHECK(errors.entries()[0].message == "the fuse blew");
    CHECK(errors.entries()[0].repeatCount == 1u);
    CHECK(errors.entries()[1].source == "Grumbler / event listener");
    CHECK(errors.entries()[1].message == "the listener blew");
}

TEST("get of a component that is not there turns only its behavior off, and the error names the entity and the component") {
    Game game;
    Scene& scene = game.scene();
    const EntityId crate = addBody(scene, glm::vec3(0.0f), box(glm::vec3(0.5f)), Physics::Motion::Kinematic);
    const EntityId lamp  = scene.createEntity();
    const EntityId plain = scene.createEntity();
    const EntityId gone  = scene.createEntity();
    scene.add(lamp, makeName("Lamp"));
    scene.destroyEntity(gone);
    const auto getterOf = [&](EntityId from) -> Getter& {
        Getter& getter = addBehavior<Getter>(scene, scene.createEntity());
        getter.from = from;
        return getter;
    };
    const Getter& fine = getterOf(crate);
    std::vector<const Getter*> wrong;
    for (const EntityId from : {lamp, plain, gone, EntityId{}}) wrong.push_back(&getterOf(from));
    Getter& scorer = getterOf(lamp);
    scorer.wantsScore = true;
    wrong.push_back(&scorer);

    game.run(3);

    CHECK(fine.ticks == 3);
    for (const Getter* getter : wrong) CHECK(getter->ticks == 1);
    const auto number = [](EntityId id) { return "entity " + std::to_string(id.slot()); };
    const std::vector<std::string> openings = {
        "'Lamp' (" + number(lamp) + ") has no Rigidbody",
        number(plain) + " has no Rigidbody",
        number(gone) + ", which is destroyed, has no Rigidbody",
        "a null entity has no Rigidbody",
        "'Lamp' (" + number(lamp) + ") has no ",
    };
    const std::vector<EngineErrorLog::Entry>& entries = game.engine().errors().entries();
    REQUIRE(entries.size() == openings.size());
    for (size_t i = 0; i < openings.size(); ++i) {
        CHECK(entries[i].source == "Getter / onFixedUpdate");
        CHECK(entries[i].message.find(openings[i]) == 0u);
    }
    // Without a reflect block the name is the compiler's own spelling of the type.
    CHECK(entries.back().message.find("Score") != std::string::npos);
}

TEST("add of a component that is there already turns its behavior off, and the error names the entity and the component") {
    Game game;
    Scene& scene = game.scene();
    const EntityId lamp = scene.createEntity();
    scene.add(lamp, makeName("Lamp"));
    const Adder& adder = addBehavior<Adder>(scene, lamp);

    game.run(4);

    CHECK(adder.ticks == 2);
    const std::vector<EngineErrorLog::Entry>& entries = game.engine().errors().entries();
    REQUIRE(entries.size() == 1u);
    CHECK(entries[0].source == "Adder / onFixedUpdate");
    CHECK(entries[0].message.find("'Lamp' (entity " + std::to_string(lamp.slot()) + ") already has its Transform") == 0u);
}

TEST("a behavior is told the world is covered while the splash shows, and that it is not once it has gone") {
    World world;
    SplashSystem splash;
    BehaviorSystem behaviors;
    splash.init(world);
    behaviors.init(world);
    addBehavior<CoverWatch>(world.scene, world.scene.createEntity());
    CoverWatch::seen.clear();
    // Frames of a quarter second, with the splash before the behaviors.
    for (int i = 0; i < 60; ++i) {
        world.clock.setPaused(true);
        world.clock.requestStep(15);
        world.clock.beginFrame();
        splash.update(world);
        while (world.clock.consumeFixedStep()) behaviors.fixedUpdate(world);
        behaviors.update(world);
    }
    behaviors.shutdown(world);

    const std::vector<bool>& seen = CoverWatch::seen;
    REQUIRE(seen.size() == 60u);
    CHECK(seen.front());
    CHECK(!seen.back());
    CHECK(std::is_partitioned(seen.begin(), seen.end(), [](bool covered) { return covered; }));
}

TEST("a host that draws nothing, as a server, shows no splash: a world standing there is never covered") {
    Game game;
    addBehavior<CoverWatch>(game.scene(), game.scene().createEntity());
    CoverWatch::seen.clear();
    game.run(8, {}, 15);
    const std::vector<bool>& seen = CoverWatch::seen;
    REQUIRE(seen.size() == 8u);
    CHECK(std::none_of(seen.begin(), seen.end(), [](bool covered) { return covered; }));
}

TEST("play time is 0 while the host holds the world or a screen covers it, counts from the frame it is first seen, stands while time does, and starts again in a new world") {
    World world;
    BehaviorSystem behaviors;
    behaviors.init(world);
    addBehavior<PlayClock>(world.scene, world.scene.createEntity());
    PlayClock::read.clear();
    const double step = world.clock.fixedStep();

    world.clock.setPaused(true);
    runFrame(world, behaviors);
    CHECK(world.sceneChange.playTime(world) == 0.0);
    world.sceneChange.setSplashShows(true);
    frame(world, behaviors, 4);
    frame(world, behaviors, 4);
    world.sceneChange.setSplashShows(false);
    frame(world, behaviors, 4);
    frame(world, behaviors, 4);
    runFrame(world, behaviors);
    const std::vector<double>& read = PlayClock::read;
    REQUIRE(read.size() == 4u);
    CHECK(read[0] == 0.0);
    CHECK(read[1] == 0.0);
    // The first frame seen counts its own steps.
    CHECK_NEAR(read[2], 4.0 * step, 1e-9);
    CHECK_NEAR(read[3], 8.0 * step, 1e-9);
    CHECK_NEAR(world.sceneChange.playTime(world), 8.0 * step, 1e-9);
    behaviors.shutdown(world);

    world.scene.clear();
    CHECK(world.sceneChange.playTime(world) == 0.0);
    world.clock.requestStep(4);
    world.clock.beginFrame();
    while (world.clock.consumeFixedStep()) {}
    world.sceneChange.update(world);
    world.clock.requestStep(4);
    world.clock.beginFrame();
    while (world.clock.consumeFixedStep()) {}
    CHECK_NEAR(world.sceneChange.playTime(world), 4.0 * step, 1e-9);
}

namespace {

// Two Tallies and two Marks, each added to its higher slot first, so the storage's order is not the slots'.
struct Counted {
    std::vector<EntityId> tallies;
    std::vector<EntityId> marks;
};

Counted addCounted(Scene& scene) {
    Counted counted;
    for (int i = 0; i < 2; ++i) {
        counted.tallies.push_back(scene.createEntity());
        counted.marks.push_back(scene.createEntity());
    }
    addBehavior<Tally>(scene, counted.tallies[1]);
    addBehavior<Tally>(scene, counted.tallies[0]);
    addBehavior<Mark>(scene, counted.marks[1]);
    addBehavior<Mark>(scene, counted.marks[0]);
    return counted;
}

} // namespace

TEST("forEachBehavior called inside another goes through its own kind lowest slot first, and the outer call goes on after it") {
    World world;
    BehaviorSystem behaviors;
    behaviors.init(world);
    const Counted counted = addCounted(world.scene);
    Census& census = addBehavior<Census>(world.scene, world.scene.createEntity());
    frame(world, behaviors, 1);
    frame(world, behaviors, 1);
    behaviors.shutdown(world);

    const EntityId first  = counted.marks[0];
    const EntityId second = counted.marks[1];
    const std::vector<EntityId> seen = {first, second, counted.tallies[0], first, second, counted.tallies[1]};
    CHECK(census.seen == seen);
}

TEST("forEachBehavior, a call inside another and one ended by a throw too, allocates nothing a frame once warm") {
#if defined(_WIN32)
    skip("the engine's own operator new calls, in its DLL, are not counted on Windows");
#endif
    World world;
    BehaviorSystem behaviors;
    behaviors.init(world);
    addCounted(world.scene);
    Census& census = addBehavior<Census>(world.scene, world.scene.createEntity());
    census.throws = true;
    census.seen.reserve(8);
    frame(world, behaviors, 1);
    frame(world, behaviors, 1);

    const int stopped     = census.stopped;
    const uint64_t before = allocations();
    for (int i = 0; i < 50; ++i) frame(world, behaviors, 1);
    const uint64_t made = allocations() - before;
    behaviors.shutdown(world);

    CHECK(made == 0u);
    CHECK(census.stopped - stopped == 2 * 50);
    CHECK(census.seen.size() == 6u);
}

TEST("forEachBehavior called more and more often in a frame keeps only what the call under way needs, so it allocates nothing") {
#if defined(_WIN32)
    skip("the engine's own operator new calls, in its DLL, are not counted on Windows");
#endif
    World world;
    BehaviorSystem behaviors;
    behaviors.init(world);
    addCounted(world.scene);
    Repeater& repeater = addBehavior<Repeater>(world.scene, world.scene.createEntity());
    frame(world, behaviors, 1);
    frame(world, behaviors, 1);

    const uint64_t before = allocations();
    int calls = 2;
    for (int each = 2; each <= 256; each *= 2) {
        repeater.calls = each;
        frame(world, behaviors, 1);
        calls += each;
    }
    const uint64_t made = allocations() - before;
    behaviors.shutdown(world);

    CHECK(made == 0u);
    CHECK(repeater.seen == 2 * calls);
}

TEST("a tick with an after() call waiting allocates nothing") {
#if defined(_WIN32)
    skip("the engine's own operator new calls, in its DLL, are not counted on Windows");
#endif
    World world;
    BehaviorSystem behaviors;
    behaviors.init(world);
    addBehavior<Patient>(world.scene, world.scene.createEntity());
    frame(world, behaviors, 1);
    frame(world, behaviors, 1);

    const uint64_t before = allocations();
    for (int i = 0; i < 50; ++i) frame(world, behaviors, 1);
    const uint64_t made = allocations() - before;
    behaviors.shutdown(world);

    CHECK(made == 0u);
}
