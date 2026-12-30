// When a behavior's hooks run, in what order and on which clock.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "base/event/event_bus.h"
#include "core/clock.h"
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

#include "harness/bodies.h"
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
};

// Keeps each of its contact hooks that runs, with the entity that the hook names. A hook that runs again tick after tick is kept once.
class Witness : public Behavior<Witness> {
    public:
        void onCollisionEnter(const Collision& hit) override { hear("collision enter", hit.other); }
        void onCollisionStay(const Collision& hit) override  { hear("collision stay", hit.other); }
        void onCollisionExit(const Collision& hit) override  { hear("collision exit", hit.other); }
        void onTriggerEnter(EntityId other) override         { hear("trigger enter", other); }
        void onTriggerStay(EntityId other) override          { hear("trigger stay", other); }
        void onTriggerExit(EntityId other) override          { hear("trigger exit", other); }

    public:
        static inline std::map<uint32_t, std::vector<std::string>> heard;  ///< By the slot of its entity, so that it outlives that entity.

    private:
        void hear(const std::string& hook, EntityId other) {
            std::vector<std::string>& mine = heard[entity().slot()];
            const std::string line = hook + " " + std::to_string(other.slot());
            if (mine.empty() || mine.back() != line) mine.push_back(line);
        }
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

// Goes through every Mark more often in each frame, as a HUD that asks once for each of its rows and gets more of them.
class Repeater : public Behavior<Repeater> {
    public:
        void onUpdate(float) override {
            calls += 8;
            for (int call = 0; call < calls; ++call) forEachBehavior<Mark>([this](EntityId, Mark&) { ++seen; });
        }

    public:
        int calls = 0;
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

void runFrame(World& world, BehaviorSystem& behaviors) {
    world.clock.beginFrame();
    while (world.clock.consumeFixedStep()) {
        world.events.flush();
        behaviors.fixedUpdate(world);
    }
    world.events.flush();
    behaviors.update(world);
    world.sceneChange.update(world);
    // So that the next frame lasts some time, also where the clock's steps are coarse.
    const auto ended = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() == ended) {}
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
        // The first frame lasts no time, so it starts the behavior and has no realtime pass.
        runFrame(world, behaviors);
        CHECK(journal() == std::vector<std::string>{at("start", id)});
        for (int i = 0; i < 2; ++i) runFrame(world, behaviors);
        behaviors.shutdown(world);

        const std::vector<std::string> expected = {
            at("start", id), at("realtime", id), at("realtime", id), at("destroy", id),
        };
        CHECK(journal() == expected);
    }
}

TEST("a pause menu closes a popup and loads a scene while the world stands, held by the host or paused by the game") {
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
    for (const bool byHost : {true, false}) {
        World world;
        BehaviorSystem behaviors;
        behaviors.init(world);
        const EntityId popup = world.scene.createEntity();
        PauseMenu& buttons   = addBehavior<PauseMenu>(world.scene, world.scene.createEntity());
        // The first frame lasts no time, so it has no realtime pass.
        frame(world, behaviors, 1);
        frame(world, behaviors, 1);
        world.clock.setPaused(byHost);
        world.clock.setGamePaused(!byHost);

        buttons.closing = popup;
        runFrame(world, behaviors);
        CHECK(!world.scene.isAlive(popup));
        buttons.quitTo = "scenes/title.json";
        runFrame(world, behaviors);
        const EntityId title = findNamed(world.scene, "Title");
        REQUIRE(title);

        journal().clear();
        runFrame(world, behaviors);
        runFrame(world, behaviors);
        behaviors.shutdown(world);
        // Under the game's own pause the new world starts, so that a behavior of it can end the pause.
        std::vector<std::string> expected;
        if (!byHost) expected = {at("start", title), at("realtime", title), at("realtime", title), at("destroy", title)};
        CHECK(journal() == expected);
    }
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

TEST("a behavior hears what touches its body or its trigger begin, last and end, also when the other is destroyed") {
    Game game;
    Scene& scene = game.scene();
    const EntityId floor = addFloor(scene);
    const EntityId zone = addBody(scene, {0.0f, 1.0f, 0.0f}, box({2.0f, 1.0f, 2.0f}), Physics::Motion::Static);
    scene.get<Collider>(zone).isTrigger = true;
    const EntityId crate = addCrate(scene, {0.0f, 0.5f, 0.0f});
    for (const EntityId id : {floor, zone, crate}) addBehavior<Witness>(scene, id);

    game.run(20, [&](int frame) { if (frame == 10) scene.destroyEntity(crate); });

    const std::vector<std::string> byFloor = {
        at("collision enter", crate), at("collision stay", crate), at("collision exit", crate),
    };
    const std::vector<std::string> byZone = {
        at("trigger enter", crate), at("trigger stay", crate), at("trigger exit", crate),
    };
    // The trigger alone hears of the trigger, and the crate is gone before its contact ends.
    const std::vector<std::string> byCrate = {at("collision enter", floor), at("collision stay", floor)};
    CHECK(Witness::heard[floor.slot()] == byFloor);
    CHECK(Witness::heard[zone.slot()] == byZone);
    CHECK(Witness::heard[crate.slot()] == byCrate);
}

TEST("a contact is heard as the next tick begins, whatever the frame rate, also by a behavior made in the tick that found it") {
    const auto hooksOf = [](EntityId id) {
        std::vector<std::string> hooks;
        for (const std::string& line : journal()) {
            if (line.substr(line.rfind(' ') + 1) == std::to_string(id.slot())) hooks.push_back(line.substr(0, line.find(' ')));
        }
        return hooks;
    };
    struct Case {
        int                      makeOn;
        std::vector<std::string> byWall;
    };
    // The frames have one tick, two, none and two, so tick 2 begins a frame, and the game stands after tick 3.
    for (const Case& found : {
        Case{2, {
            "start", "fixed", "update",
            "fixed", "hit", "fixed", "update", "realtime",
            "realtime",
            "fixed", "fixed", "update", "realtime",
            "destroy",
        }},
        Case{3, {
            "start", "fixed", "update",
            "fixed", "fixed", "update", "realtime",
            "realtime",
            "hit", "fixed", "fixed", "update", "realtime",
            "destroy",
        }},
    }) {
        journal().clear();
        World world;
        BehaviorSystem behaviors;
        behaviors.init(world);
        Spawner& spawner = addBehavior<Spawner>(world.scene, world.scene.createEntity());
        spawner.wall     = world.scene.createEntity();
        spawner.makeOn   = found.makeOn;
        addBehavior<HookDiarist>(world.scene, spawner.wall);
        for (const int ticks : {1, 2, 0, 2}) frame(world, behaviors, ticks);
        behaviors.shutdown(world);

        CHECK(hooksOf(spawner.wall) == found.byWall);
        REQUIRE(spawner.made);
        const std::vector<std::string> byMade = hooksOf(spawner.made);
        const auto first = [&](const char* hook) { return std::find(byMade.begin(), byMade.end(), hook); };
        CHECK(std::count(byMade.begin(), byMade.end(), "hit") == 1);
        CHECK(first("start") < first("hit"));
        CHECK(first("hit") < first("fixed"));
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

TEST("get of a component that is not there, or add of one that is, turns only its behavior off, and the error names both") {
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
    const Adder& adder = addBehavior<Adder>(scene, lamp);

    game.run(3);

    CHECK(fine.ticks == 3);
    for (const Getter* getter : wrong) CHECK(getter->ticks == 1);
    // Its first tick adds the Transform that is there in the second.
    CHECK(adder.ticks == 2);
    const auto number = [](EntityId id) { return "entity " + std::to_string(id.slot()); };
    const std::vector<std::string> openings = {
        "Getter / onFixedUpdate: 'Lamp' (" + number(lamp) + ") has no Rigidbody",
        "Getter / onFixedUpdate: " + number(plain) + " has no Rigidbody",
        "Getter / onFixedUpdate: " + number(gone) + ", which is destroyed, has no Rigidbody",
        "Getter / onFixedUpdate: a null entity has no Rigidbody",
        "Getter / onFixedUpdate: 'Lamp' (" + number(lamp) + ") has no ",
        "Adder / onFixedUpdate: 'Lamp' (" + number(lamp) + ") already has its Transform",
    };
    const std::vector<EngineErrorLog::Entry>& entries = game.engine().errors().entries();
    REQUIRE(entries.size() == openings.size());
    for (size_t i = 0; i < openings.size(); ++i) {
        const std::string said = entries[i].source + ": " + entries[i].message;
        CHECK(said.substr(0, openings[i].size()) == openings[i]);
    }
    // Without a reflect block the name is the compiler's own spelling of the type.
    CHECK(entries[4].message.find("Score") != std::string::npos);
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

TEST("play time counts from the frame in which the splash begins to lift, stands while time does, and starts again in a new world") {
    World world;
    SplashSystem splash;
    BehaviorSystem behaviors;
    splash.init(world);
    behaviors.init(world);
    const EntityId watcher = world.scene.createEntity();
    addBehavior<PlayClock>(world.scene, watcher);
    addBehavior<CoverWatch>(world.scene, watcher);
    PlayClock::read.clear();
    CoverWatch::seen.clear();
    const double step = world.clock.fixedStep();

    world.clock.setPaused(true);
    runFrame(world, behaviors);
    CHECK(world.sceneChange.playTime(world) == 0.0);
    // Frames of a quarter second.
    for (int i = 0; i < 60; ++i) {
        splash.update(world);
        frame(world, behaviors, 15);
    }
    runFrame(world, behaviors);
    behaviors.shutdown(world);

    const std::vector<bool>&   covered = CoverWatch::seen;
    const std::vector<double>& read    = PlayClock::read;
    REQUIRE(covered.size() == 60u);
    REQUIRE(read.size() == 60u);
    CHECK(covered.front());
    CHECK(!covered.back());
    CHECK(std::is_partitioned(covered.begin(), covered.end(), [](bool hidden) { return hidden; }));
    int inSight = 0;
    for (size_t i = 0; i < read.size(); ++i) {
        inSight += !covered[i];
        // The first frame in sight counts its own steps.
        CHECK_NEAR(read[i], inSight * 15 * step, 1e-9);
    }
    CHECK_NEAR(world.sceneChange.playTime(world), read.back(), 1e-9);

    world.scene.clear();
    CHECK(world.sceneChange.playTime(world) == 0.0);
    for (int i = 0; i < 2; ++i) {
        world.clock.requestStep(4);
        world.clock.beginFrame();
        while (world.clock.consumeFixedStep()) {}
        world.sceneChange.update(world);
    }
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

TEST("forEachBehavior and a waiting after() allocate nothing a frame once warm") {
#if defined(_WIN32)
    skip("the engine's own operator new calls, in its DLL, are not counted on Windows");
#endif
    World world;
    BehaviorSystem behaviors;
    behaviors.init(world);
    addCounted(world.scene);
    const auto allocatedOnceWarm = [&] {
        frame(world, behaviors, 1);
        frame(world, behaviors, 1);
        const uint64_t before = allocations();
        for (int i = 0; i < 50; ++i) frame(world, behaviors, 1);
        return allocations() - before;
    };

    Census& census = addBehavior<Census>(world.scene, world.scene.createEntity());
    census.throws = true;
    census.seen.reserve(8);
    CHECK(allocatedOnceWarm() == 0u);
    CHECK(census.stopped == 2 * 52);
    CHECK(census.seen.size() == 6u);

    const Repeater& repeater = addBehavior<Repeater>(world.scene, world.scene.createEntity());
    CHECK(allocatedOnceWarm() == 0u);
    CHECK(repeater.seen > 0);

    addBehavior<Patient>(world.scene, world.scene.createEntity());
    CHECK(allocatedOnceWarm() == 0u);
    behaviors.shutdown(world);
}
