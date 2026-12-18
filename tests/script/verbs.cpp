// What a behavior can ask of the world.

#include <algorithm>
#include <string>
#include <vector>

#include <glm/gtc/quaternion.hpp>

#include "base/math/axes.h"
#include "debug/draw/debug_draw.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "io/project/roots.h"
#include "io/scene/prefab.h"
#include "io/scene/scene_serializer.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/resource_manager.h"
#include "system/audio/audio_events.h"
#include "system/audio/audio_system.h"
#include "system/script/behavior.h"
#include "system/script/behavior_registry.h"
#include "system/script/behaviors.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/match.h"
#include "harness/world.h"

namespace ScriptVerbs {

using namespace Vkm::Engine;

std::vector<std::string>& journal() {
    static std::vector<std::string> s_lines;
    return s_lines;
}

void note(const std::string& what, EntityId id) { journal().push_back(
    what + " " + std::to_string(id.slot())
); }

class VerbClerk : public Behavior<VerbClerk> {
    public:
        void onStart() override               { note("start", entity()); }
        void onFixedUpdate(float) override    { note("fixed", entity()); }
        void onUpdate(float) override         { note("update", entity()); }
        void onRealtimeUpdate(float) override { note("realtime", entity()); }
        void onDestroy() override             { note("destroy", entity()); }
};

class SceneBeacon : public Behavior<SceneBeacon> {
    public:
        int number = 0;
};

class NeverCarried : public Behavior<NeverCarried> {};

class BeaconSeeker : public Behavior<BeaconSeeker> {
    public:
        void onStart() override {
            if (const SceneBeacon* first = findInScene<SceneBeacon>()) firstFound = first->number;
            forEachBehavior<SceneBeacon>(
                [&](EntityId, SceneBeacon& beacon) { order.push_back(beacon.number); }
            );
            const SceneBeacon* onFar = findBehavior<SceneBeacon>(far);
            farNumber           = onFar ? onFar->number : -1;
            noneHere            = findBehavior<SceneBeacon>() == nullptr;
            selfFound           = findBehavior<BeaconSeeker>() == this;
            absentFound         = findInScene<NeverCarried>() != nullptr;
            gate                = findNamed("Gate");
        }

    public:
        EntityId         far;
        int              firstFound  = -1;
        int              farNumber   = -1;
        bool             noneHere    = false;
        bool             selfFound   = false;
        bool             absentFound = true;
        EntityId         gate;
        std::vector<int> order;
};

class SelfDestroyer : public Behavior<SelfDestroyer> {
    public:
        void onFixedUpdate(float) override {
            if (++ticks == 2) destroy();
        }

    private:
        int ticks = 0;
};

class DoomWitness : public Behavior<DoomWitness> {
    public:
        void onStart() override { watched = findNamed("SelfDestroyer"); }
        void onFixedUpdate(float) override { alive.push_back(scene().isAlive(watched)); }

    public:
        EntityId          watched;
        std::vector<bool> alive;
};

class SparkMaker : public Behavior<SparkMaker> {
    public:
        void onFixedUpdate(float) override {
            if (++ticks != 2) return;
            made = spawn("Spark", entity());
            addBehavior<VerbClerk>(made);
            Transform at;
            at.position = {4.0f, 5.0f, 6.0f};
            built       = instantiate(ember, at);
        }

    public:
        PrefabRef ember;
        EntityId  made;
        EntityId  built;

    private:
        int ticks = 0;
};

class Splatter : public Behavior<Splatter> {
    public:
        void onFixedUpdate(float) override {
            if (++ticks == 2) riding = instantiate(ember, at, onto);
        }

    public:
        PrefabRef ember;
        Transform at;
        EntityId  onto;
        EntityId  riding;

    private:
        int ticks = 0;
};

class SceneTraveler : public Behavior<SceneTraveler> {
    public:
        void onFixedUpdate(float) override {
            if (++ticks == 3) loadScene(next);
        }

    public:
        std::string next;

    private:
        int ticks = 0;
};

class SceneRestarter : public Behavior<SceneRestarter> {
    public:
        void onFixedUpdate(float) override {
            if (++ticks == 2 && restarts++ == 0) restartScene();
        }

    public:
        static inline int restarts = 0;

    private:
        int ticks = 0;
};

struct Ping {
    int value = 0;
};

inline int g_heard = 0;  ///< The sum of what every PingListener heard, outside them so that an event heard after its behavior is gone shows.

class PingListener : public Behavior<PingListener> {
    public:
        void onStart() override {
            subscribe([](const Ping& ping) { g_heard += ping.value; });
        }
};

class OfflineAsker : public Behavior<OfflineAsker> {
    public:
        void onFixedUpdate(float) override {
            simulated  = simulated && isSimulated();
            mine       = mine && isMine();
            authority  = authority && isAuthority();
            replaying  = replaying || isReplaying();
            jumped     = jumped || pressed("Jump");
            worldClock = worldTime();
        }

    public:
        bool   simulated  = true;
        bool   mine       = true;
        bool   authority  = true;
        bool   replaying  = false;
        bool   jumped     = false;
        double worldClock = 0.0;
};

class ViewSteerer : public Behavior<ViewSteerer> {
    public:
        void onFixedUpdate(float) override {
            ahead  = alongView(0.0f, 1.0f);
            right  = alongView(1.0f, 0.0f);
            corner = alongView(1.0f, 1.0f);
            back   = alongView(0.0f, -0.5f);
        }

    public:
        glm::vec3 ahead{0.0f};
        glm::vec3 right{0.0f};
        glm::vec3 corner{0.0f};
        glm::vec3 back{0.0f};
};

inline std::vector<int> g_called;  ///< The tick of every after() call, outside the TickTimers so that one made after its behavior is gone shows.

class TickTimer : public Behavior<TickTimer> {
    public:
        void onStart() override {
            after(0.5f, [this] { g_called.push_back(ticks); });
            if (target) destroyAfter(target, 0.5f);
        }
        void onFixedUpdate(float) override { ++ticks; }

    public:
        EntityId target;

    private:
        int ticks = 0;
};

class JumpTimer : public Behavior<JumpTimer> {
    public:
        void onFixedUpdate(float) override {
            if (!isReplaying()) {
                ++liveTicks;
                if (flare && diedAt < 0 && !scene().isAlive(flare)) diedAt = liveTicks;
            }
            if (!pressed("Jump")) return;
            if (isReplaying()) ++replayedPresses;
            else               pressedAt = liveTicks;
            after(0.5f, [this] { ++shots; });
            destroyAfter(flare, 0.5f);
        }

    public:
        EntityId flare;
        int      shots           = 0;
        int      liveTicks       = 0;
        int      pressedAt       = -1;
        int      diedAt          = -1;
        int      replayedPresses = 0;
};

// Added to a client's character between frames. Says whether it started inside a replay, and counts its after() call.
class LateComer : public Behavior<LateComer> {
    public:
        void onStart() override {
            startedReplaying = isReplaying();
            after(0.1f, [this] { ++called; });
        }

    public:
        bool startedReplaying = false;
        int  called           = 0;
};

class Courier : public Behavior<Courier> {
    public:
        bool here() { return scene().isAlive(entity()); }
};

class CourierMaker : public Behavior<CourierMaker> {
    public:
        void onFixedUpdate(float) override {
            if (++ticks != 2) return;
            const EntityId made = spawn("Courier");
            addBehavior<Courier>(made);
            found = findBehavior<Courier>(made)->here();
            forEachBehavior<Courier>([&](EntityId, Courier& courier) { walked = courier.here(); });
        }

    public:
        bool found  = false;
        bool walked = false;

    private:
        int ticks = 0;
};

class Thudder : public Behavior<Thudder> {
    public:
        void onFixedUpdate(float) override {
            if (++ticks != 2) return;
            playSound(thud);
            playSoundAt(thud, {1.0f, 2.0f, 3.0f}, 0.5f, 0.1f);
            playSoundAt(missing, glm::vec3(0.0f));
        }

    public:
        AssetRef<AudioClipAsset> thud;
        AssetRef<AudioClipAsset> missing;

    private:
        int ticks = 0;
};

class Dancer : public Behavior<Dancer> {
    public:
        void onFixedUpdate(float) override {
            if (++ticks != 2) return;
            took    = playAnimation(dance, 0.3f, AnimationEnd::Hold);
            refused = !playAnimation(missing);
        }

    public:
        AssetRef<AnimationClipAsset> dance;
        AssetRef<AnimationClipAsset> missing;
        bool                         took    = false;
        bool                         refused = false;

    private:
        int ticks = 0;
};

class Strider : public Behavior<Strider> {
    public:
        void onFixedUpdate(float) override { took = playBySpeed(speed); }

    public:
        float speed = 0.0f;
        bool  took  = false;
};

class Prober : public Behavior<Prober> {
    public:
        void onStart() override {
            at        = worldPosition();
            turn      = worldRotation();
            markAt    = worldPosition(mark);
            markTurn  = worldRotation(mark);
            nowhereAt = worldPosition(EntityId{});
            if (const auto hit = cast(at, {1.0f, 0.0f, 0.0f}, 20.0f)) struck = hit->entity;
            overlapSphere(at, 3.0f, near);
            pointed = pointerRay().has_value();
            debugDraw().line(at, at + glm::vec3(1.0f), DebugStyle{});
        }

    public:
        EntityId              mark;
        glm::vec3             at{0.0f};
        glm::quat             turn{1.0f, 0.0f, 0.0f, 0.0f};
        glm::vec3             markAt{0.0f};
        glm::quat             markTurn{1.0f, 0.0f, 0.0f, 0.0f};
        glm::vec3             nowhereAt{1.0f};
        EntityId              struck;
        std::vector<EntityId> near;
        bool                  pointed = true;
};

class JumpClicker : public Behavior<JumpClicker> {
    public:
        void onFixedUpdate(float) override {
            if (!pressed("Jump")) return;
            if (isReplaying()) ++replayedPresses;
            playSound(click);
        }

    public:
        AssetRef<AudioClipAsset> click;
        int                      replayedPresses = 0;
};

class JumpChimer : public Behavior<JumpChimer> {
    public:
        void onFixedUpdate(float) override {
            if (!pressed("Jump")) return;
            if (chime) events().emit(PlaySoundEvent::at(chime, worldPosition()));
        }

    public:
        AssetRef<AudioClipAsset> chime;
};

class Counted : public Behavior<Counted> {
    public:
        size_t worldSize() { return scene().entityCount(); }
};

class Attacher : public Behavior<Attacher> {
    public:
        void onStart() override { heard = addBehavior<Counted>(scene().createEntity()).worldSize(); }

    public:
        size_t heard = 0;
};

} // namespace ScriptVerbs

VKM_BEHAVIOR(::ScriptVerbs::VerbClerk)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::SceneBeacon)
    VKM_F(number)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::NeverCarried)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::BeaconSeeker)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::SelfDestroyer)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::DoomWitness)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::SparkMaker)
    VKM_F(ember)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::Splatter)
    VKM_F(ember)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::SceneTraveler)
    VKM_F(next)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::SceneRestarter)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::PingListener)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::OfflineAsker)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::ViewSteerer)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::TickTimer)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::JumpTimer)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::LateComer)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::Thudder)
    VKM_F(thud)
    VKM_F(missing)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::Dancer)
    VKM_F(dance)
    VKM_F(missing)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::Strider)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::Prober)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::JumpClicker)
    VKM_F(click)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::JumpChimer)
    VKM_F(chime)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::Counted)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::Attacher)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::Courier)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::CourierMaker)
VKM_REFLECT_END()

using namespace Vkm::Test;
using namespace Vkm::Platform;
using namespace ScriptVerbs;
namespace Physics = Vkm::Physics;

namespace {

EntityId named(Scene& scene, const char* name) {
    const EntityId id = scene.createEntity();
    scene.add(id, makeName(name));
    scene.add(id, Transform{});
    return id;
}

size_t find(const std::string& line, size_t from = 0) {
    for (size_t i = from; i < journal().size(); ++i) {
        if (journal()[i] == line) return i;
    }
    return journal().size();
}

std::string at(const char* what, EntityId id) { return std::string(what) + " " + std::to_string(id.slot()); }

PrefabRef saveEmber() {
    World author;
    const EntityId ember = named(author.scene, "Ember");
    HierarchyOperations::setParent(author.scene, named(author.scene, "Ember glow"), ember);
    REQUIRE(Prefab::save(author.scene, ember, "prefabs/ember.json", author.resources));
    return PrefabRef{"prefabs/ember.json"};
}

} // namespace

TEST("findInScene, forEachBehavior and findNamed answer lowest slot first, and findBehavior looks on one entity") {
    Game game;
    Scene& scene = game.scene();
    const EntityId seeker = scene.createEntity();
    const EntityId low    = scene.createEntity();
    const EntityId high   = scene.createEntity();
    // The high slot first, so the order in storage is not that of the slots.
    scene.add(high, makeName("Gate"));
    scene.add(low, makeName("Gate"));
    addBehavior<SceneBeacon>(scene, high).number = 2;
    addBehavior<SceneBeacon>(scene, low).number  = 1;
    BeaconSeeker& seeking = addBehavior<BeaconSeeker>(scene, seeker);
    seeking.far = high;

    game.run(1);

    CHECK(seeking.firstFound == 1);
    CHECK(seeking.order == std::vector<int>{1, 2});
    CHECK(seeking.farNumber == 2);
    CHECK(seeking.noneHere);
    CHECK(seeking.selfFound);
    CHECK(!seeking.absentFound);
    CHECK(seeking.gate == low);
}

TEST("destroy and spawn wait for the hook pass to end, and instantiate builds a prefab where it is told") {
    openProject();
    const PrefabRef ember = saveEmber();
    Game game;
    Scene& scene = game.scene();
    const EntityId maker   = named(scene, "SparkMaker");
    const EntityId doomed  = named(scene, "SelfDestroyer");
    const EntityId part    = named(scene, "SelfDestroyer's part");
    const EntityId witness = named(scene, "DoomWitness");
    HierarchyOperations::setParent(scene, part, doomed);
    SparkMaker& making = addBehavior<SparkMaker>(scene, maker);
    making.ember = ember;
    addBehavior<SelfDestroyer>(scene, doomed);
    addBehavior<VerbClerk>(scene, doomed);
    const DoomWitness& watching = addBehavior<DoomWitness>(scene, witness);

    game.run(3, [&](int frame) { journal().push_back("frame " + std::to_string(frame)); });

    // Its own hook destroyed it on tick 2. It stays for the rest of that pass, and then goes with its child.
    CHECK(watching.alive == std::vector<bool>{true, true, false});
    CHECK(!scene.isAlive(doomed));
    CHECK(!scene.isAlive(part));
    CHECK(find(at("destroy", doomed)) < find("frame 2"));
    CHECK(find(at("destroy", doomed), find(at("destroy", doomed)) + 1) == journal().size());

    // Spawned on tick 2 and there at once. Its behavior starts on the next pass, which is the frame's.
    REQUIRE(scene.isAlive(making.made));
    CHECK(std::string(scene.get<Name>(making.made).value) == "Spark");
    CHECK(scene.get<Hierarchy>(making.made).parent() == maker);
    CHECK(find(at("start", making.made)) > find(at("destroy", doomed)));
    CHECK(find(at("start", making.made)) < find("frame 2"));

    REQUIRE(scene.isAlive(making.built));
    CHECK(std::string(scene.get<Name>(making.built).value) == "Ember");
    CHECK(scene.get<Transform>(making.built).position == glm::vec3(4.0f, 5.0f, 6.0f));
    int glows = 0;
    HierarchyOperations::forEachChild(scene, making.built, [&](EntityId child) {
        glows += std::string(scene.get<Name>(child).value) == "Ember glow";
    });
    CHECK(glows == 1);
}

TEST("instantiate onto a body stands it where it is told in the world, and it rides with the body from there") {
    openProject();
    Game game;
    Scene& scene = game.scene();
    // Turned and away from the origin, so a pose read as the cart's local one would land elsewhere.
    const EntityId cart = named(scene, "Cart");
    scene.get<Transform>(cart).position = {10.0f, 0.0f, 0.0f};
    scene.get<Transform>(cart).rotation = glm::angleAxis(glm::radians(90.0f), Math::WORLD_UP);
    Splatter& splatting = addBehavior<Splatter>(scene, named(scene, "Splatter"));
    splatting.ember       = saveEmber();
    splatting.at.position = {1.0f, 2.0f, 3.0f};
    splatting.at.rotation = glm::angleAxis(glm::radians(30.0f), Math::WORLD_UP);
    splatting.onto        = cart;

    game.run(2);

    REQUIRE(scene.isAlive(splatting.riding));
    CHECK(HierarchyOperations::parentOf(scene, splatting.riding) == cart);
    const glm::mat4 told   = Transform::computeModelMatrix(splatting.at);
    const glm::mat4 placed = HierarchyOperations::computeWorldMatrix(scene, splatting.riding);
    for (int column = 0; column < 4; ++column) {
        CHECK_NEAR(glm::vec3(placed[column]), glm::vec3(told[column]), 1e-4f);
    }

    scene.get<Transform>(cart).position.z += 5.0f;
    const glm::vec3 carried(HierarchyOperations::computeWorldMatrix(scene, splatting.riding)[3]);
    CHECK_NEAR(carried, glm::vec3(1.0f, 2.0f, 8.0f), 1e-4f);
}

TEST("loadScene replaces the world once the frame's hooks have run, and restartScene starts that scene over") {
    openProject();
    {
        World author;
        const EntityId next = named(author.scene, "Next");
        addBehavior<VerbClerk>(author.scene, next);
        addBehavior<SceneRestarter>(author.scene, next);
        REQUIRE(
            SceneSerializer::save(author.scene, author.resources, (Roots::scenes() / "next.json").string())
        );
    }
    Game game;
    Scene& scene = game.scene();
    const EntityId traveler = named(scene, "SceneTraveler");
    addBehavior<SceneTraveler>(scene, traveler).next = "scenes/next.json";
    const EntityId stayer = named(scene, "Stayer");
    addBehavior<VerbClerk>(scene, stayer);

    game.run(6, [&](int frame) { journal().push_back("frame " + std::to_string(frame)); });

    // Asked for on tick 3, before the Stayer's tick. The Stayer still runs that tick and the frame, and ends with its world at the frame's end.
    const size_t frame2 = find("frame 2");
    const size_t frame3 = find("frame 3");
    CHECK(find(at("fixed", stayer), frame2) < frame3);
    CHECK(find(at("update", stayer), frame2) < frame3);
    CHECK(find(at("realtime", stayer), frame2) < frame3);
    CHECK(find(at("destroy", stayer), frame2) > frame3);
    CHECK(find(at("destroy", stayer), frame2) < find("frame 4"));

    // The SceneRestarter starts the new world over once, on its second tick.
    const EntityId next = findNamed(scene, "Next");
    REQUIRE(next);
    CHECK(!findNamed(scene, "SceneTraveler"));
    const size_t started   = find(at("start", next), frame3);
    const size_t restarted = find(at("start", next), started + 1);
    CHECK(started < find("frame 4"));
    CHECK(find(at("destroy", next), started) > find("frame 5"));
    CHECK(restarted > find(at("destroy", next), started));
    CHECK(restarted < find("frame 6"));
    CHECK(SceneRestarter::restarts == 1);
}

TEST("after and destroyAfter wait out their time in ticks, and a call goes with its behavior") {
    Game game;
    Scene& scene = game.scene();
    const EntityId doomed = named(scene, "Doomed later");
    TickTimer& timing = addBehavior<TickTimer>(scene, named(scene, "Timer"));
    timing.target = doomed;
    const EntityId brief = named(scene, "Brief");
    addBehavior<TickTimer>(scene, brief);

    int doomedAt = 0;
    game.run(90, [&](int frame) {
        if (frame == 10) scene.destroyEntity(brief);
        if (doomedAt == 0 && !scene.isAlive(doomed)) doomedAt = frame;
    });

    // Half a second is 30 ticks at 60 a second. The destroyed timer never called.
    CHECK(g_called == std::vector<int>{30});
    CHECK(doomedAt == 30);
}

TEST("a replayed tick asks no after() and restarts no destroyAfter: each is asked once, by the live tick") {
    Match match;
    Scene& client    = match.client.scene();
    JumpTimer& timer = addBehavior<JumpTimer>(client, match.walkers[0]);
    match.play(150, [&](int frame) {
        if (frame == 40) timer.flare = client.createEntity();
        // Each snapshot corrects the client, which then replays the ticks since, the press among them.
        Scene& server = match.server.scene();
        if (frame >= 70 && frame < 110) server.get<Transform>(match.walkers[0]).position.z += 0.02f;
        if (frame == 80) match.hold(Key::Space);
        if (frame == 81) match.hold(Key::Space, false);
    });

    REQUIRE(timer.pressedAt > 0);
    REQUIRE(timer.replayedPresses > 0);
    CHECK(timer.shots == 1);
    CHECK(timer.diedAt - timer.pressedAt == 30);
}

TEST("a behavior added between frames starts on a live tick and not in the replay before it, so what its onStart asks happens") {
    Match match;
    Scene& client      = match.client.scene();
    LateComer* late    = nullptr;
    int replayedBefore = 0;
    bool replayedNext  = false;
    match.play(120, [&](int frame) {
        // Each snapshot corrects the client, which then replays the ticks since at the start of its next frame.
        Scene& server = match.server.scene();
        if (frame >= 70 && frame < 110) server.get<Transform>(match.walkers[0]).position.z += 0.02f;
        if (frame == 90) {
            late           = &addBehavior<LateComer>(client, match.walkers[0]);
            replayedBefore = Walker::replayed;
        }
        if (frame == 91) replayedNext = Walker::replayed > replayedBefore;
    });

    REQUIRE(late);
    REQUIRE(replayedNext);
    CHECK(!late->startedReplaying);
    CHECK(late->called == 1);
}

TEST("subscribe hears the event its lambda takes, until its behavior goes") {
    Game game;
    Scene& scene = game.scene();
    const EntityId ear = named(scene, "Ear");
    addBehavior<PingListener>(scene, ear);

    int beforeEnd = 0;
    game.run(5, [&](int frame) {
        if (frame == 2) game.events().emit(Ping{5});
        if (frame == 3) scene.destroyEntity(ear);
        if (frame == 4) {
            game.events().emit(Ping{100});
            beforeEnd = g_heard;
        }
    });

    CHECK(beforeEnd == 5);
}

TEST("offline, every question a networked behavior asks answers yes, and the tick's command is the player's") {
    Game game;
    game.engine().input().setActions({{"Jump", {InputBinding::key(Key::Space)}}});
    OfflineAsker& asking = addBehavior<OfflineAsker>(game.scene(), named(game.scene(), "OfflineAsker"));

    game.run(10, [&](int frame) {
        game.engine().device().setKey(Key::Space, frame == 4);
    });

    CHECK(asking.simulated);
    CHECK(asking.mine);
    CHECK(asking.authority);
    CHECK(!asking.replaying);
    CHECK(asking.jumped);
    // The authority's world clock is its own, which has run ten ticks.
    CHECK_NEAR(asking.worldClock, 10.0 / 60.0, 1e-6);
}

TEST("alongView turns an axis pair into a level move along where the camera looks, never longer than one") {
    for (const float pitch : {-40.0f, -90.0f}) {
        Game game;
        Scene& scene = game.scene();
        const EntityId eye = named(scene, "Eye");
        scene.add(eye, Camera{});
        const glm::quat yaw  = glm::angleAxis(glm::radians(90.0f), Math::WORLD_UP);
        const glm::quat tilt = glm::angleAxis(glm::radians(pitch), Math::WORLD_RIGHT);
        scene.get<Transform>(eye).rotation = yaw * tilt;
        ViewSteerer& steering = addBehavior<ViewSteerer>(scene, named(scene, "Walker"));

        game.run(3);

        // After a quarter turn left the camera faces -X and its right is -Z. Looking straight down, ahead is the top of the screen.
        CHECK_NEAR(steering.ahead, glm::vec3(-1.0f, 0.0f, 0.0f), 1e-5f);
        CHECK_NEAR(steering.right, glm::vec3(0.0f, 0.0f, -1.0f), 1e-5f);
        CHECK_NEAR(steering.corner, glm::normalize(glm::vec3(-1.0f, 0.0f, -1.0f)), 1e-5f);
        CHECK_NEAR(steering.back, glm::vec3(0.5f, 0.0f, 0.0f), 1e-5f);
    }
}

TEST("a behavior found before its first tick answers its accessors, as one made this pass is") {
    Game game;
    CourierMaker& making = addBehavior<CourierMaker>(game.scene(), named(game.scene(), "CourierMaker"));

    game.run(3);

    CHECK(making.found);
    CHECK(making.walked);
}

namespace {

void addClip(ResourceManager& resources, const std::string& name) {
    AudioClipAsset clip;
    REQUIRE(Vkm::Audio::Clip::make(22050, 1, std::vector<int16_t>(64, 0), clip) == "");
    resources.add(std::move(clip), name);
}

} // namespace

TEST("playSound sends a request from its entity, playSoundAt one from a point varied by its spread, and a clip not loaded none") {
    Game game;
    Scene& scene = game.scene();
    addClip(game.resources(), "test:thud");
    const EntityId maker = named(scene, "Thudder");
    scene.get<Transform>(maker).position = {4.0f, 0.0f, 0.0f};
    Thudder& thudding = addBehavior<Thudder>(scene, maker);
    thudding.thud = game.resources().findByName<AudioClipAsset>("test:thud");
    std::vector<PlaySoundEvent> heard;
    game.events().subscribe<PlaySoundEvent>([&](const PlaySoundEvent& sound) { heard.push_back(sound); });

    game.run(3);

    REQUIRE(heard.size() == 2u);
    CHECK(heard[0].clip == game.resources().findByName<AudioClipAsset>("test:thud"));
    CHECK(heard[0].from == maker);
    CHECK(heard[0].params.position == glm::vec3(4.0f, 0.0f, 0.0f));
    CHECK(heard[0].params.volume == 1.0f);
    CHECK(heard[0].params.pitch == 1.0f);
    CHECK(!heard[1].from);
    CHECK(heard[1].params.position == glm::vec3(1.0f, 2.0f, 3.0f));
    CHECK(heard[1].params.volume >= 0.45f);
    CHECK(heard[1].params.volume <= 0.55f);
    CHECK(heard[1].params.pitch >= 0.9f);
    CHECK(heard[1].params.pitch <= 1.1f);
}

TEST("playAnimation starts its clip on the nearest Animator under its entity, as it loops or holds, and refuses a clip not loaded") {
    Game game;
    Scene& scene = game.scene();
    const AnimationClipHandle dance = game.resources().add(AnimationClipAsset{}, "test:dance");
    const EntityId dancer = named(scene, "Dancer");
    const EntityId body   = named(scene, "Body");
    HierarchyOperations::setParent(scene, body, dancer);
    scene.add(body, Animator{});
    Dancer& dancing = addBehavior<Dancer>(scene, dancer);
    dancing.dance = dance;

    game.run(3);

    CHECK(dancing.took);
    CHECK(dancing.refused);
    CHECK(scene.get<Animator>(body).clip == dance);
    CHECK(!scene.get<Animator>(body).looping);
}

TEST("playBySpeed plays the nearest Animator under its entity by the speed given: idle, walk and run in one call") {
    Game game;
    Scene& scene = game.scene();
    const AnimationClipHandle idle = game.resources().add(AnimationClipAsset{}, "test:idle");
    const AnimationClipHandle walk = game.resources().add(AnimationClipAsset{}, "test:walk");
    const AnimationClipHandle run  = game.resources().add(AnimationClipAsset{}, "test:run");
    const EntityId strider = named(scene, "Strider");
    const EntityId body    = named(scene, "Body");
    HierarchyOperations::setParent(scene, body, strider);
    Animator rig;
    rig.speedClips = {{idle, 0.0f}, {walk, 1.0f}, {run, 4.0f}};
    scene.add(body, rig);
    Strider& striding = addBehavior<Strider>(scene, strider);

    std::vector<AnimationClipHandle> played;
    game.run(3, [&](int frame) {
        played.push_back(scene.get<Animator>(body).clip);
        striding.speed = frame == 1 ? 2.0f : 6.0f;
    });

    CHECK(striding.took);
    CHECK(played == std::vector<AnimationClipHandle>({idle, walk, run}));
    CHECK(scene.get<Animator>(body).looping);
}

TEST("a behavior's pose is its world pose, as another's is theirs, its casts pass over its own body, and a host with no window gives no pointer") {
    Game game;
    Scene& scene = game.scene();
    // Turned a quarter about up, so a child at 1 m along the base's X is at 1 m along -Z, and one at 2 m along its Z is at 2 m along X.
    const EntityId base = named(scene, "Base");
    scene.get<Transform>(base).position = {10.0f, 0.0f, 0.0f};
    scene.get<Transform>(base).rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    const ColliderPart cube = box(glm::vec3(0.5f));
    const EntityId self     = addBody(scene, {1.0f, 0.0f, 0.0f}, cube, Physics::Motion::Static);
    HierarchyOperations::setParent(scene, self, base);
    const EntityId mark = named(scene, "Mark");
    scene.get<Transform>(mark).position = {0.0f, 0.0f, 2.0f};
    HierarchyOperations::setParent(scene, mark, base);
    const EntityId other = addBody(scene, {12.0f, 0.0f, -1.0f}, cube, Physics::Motion::Static);
    Prober& probing = addBehavior<Prober>(scene, self);
    probing.mark = mark;

    game.run(2);

    CHECK_NEAR(probing.at, glm::vec3(10.0f, 0.0f, -1.0f), 1e-5f);
    CHECK_NEAR(probing.turn, scene.get<Transform>(base).rotation, 1e-5f);
    CHECK_NEAR(probing.markAt, glm::vec3(12.0f, 0.0f, 0.0f), 1e-5f);
    CHECK_NEAR(probing.markTurn, scene.get<Transform>(base).rotation, 1e-5f);
    CHECK(probing.nowhereAt == glm::vec3(0.0f));
    CHECK(probing.struck == other);
    CHECK(probing.near == std::vector<EntityId>{other});
    CHECK(!probing.pointed);
}

TEST("a replayed tick plays no sound, sent through playSound or as an event of the game's: each is heard once, from the live tick") {
    Match match;
    Scene& client = match.client.scene();
    addClip(match.client.resources(), "test:click");
    JumpClicker& clicking = addBehavior<JumpClicker>(client, match.walkers[0]);
    clicking.click = match.client.resources().findByName<AudioClipAsset>("test:click");
    addBehavior<JumpChimer>(client, match.walkers[0]).chime = clicking.click;
    // A device that mixes nothing out, so every voice stays and the highest count is the number of sounds.
    REQUIRE(match.client.systems().audio.device().openOffline(22050, 2));
    size_t voices = 0;
    match.play(150, [&](int frame) {
        voices = std::max(voices, match.client.systems().audio.device().voiceCount());
        // Each snapshot corrects the client, which then replays the ticks since, the press among them.
        Scene& server = match.server.scene();
        if (frame >= 70 && frame < 110) server.get<Transform>(match.walkers[0]).position.z += 0.02f;
        if (frame == 80) match.hold(Key::Space);
        if (frame == 81) match.hold(Key::Space, false);
    });

    REQUIRE(clicking.replayedPresses > 0);
    CHECK(voices == 2u);
}

TEST("a behavior attached in code by another answers its accessors at once, before its first tick") {
    Game game;
    Attacher& attaching = addBehavior<Attacher>(game.scene(), game.scene().createEntity());
    game.run(1);
    CHECK(attaching.heard == 2u);
}

TEST("a second behavior under a name registered already is refused, the first kept") {
    BehaviorRegistry::clear();
    CHECK(BehaviorRegistry::add("Twin", [] { return std::make_unique<Counted>(); }));
    CHECK(!BehaviorRegistry::add("Twin", [] { return std::make_unique<Attacher>(); }));
    CHECK(dynamic_cast<Counted*>(BehaviorRegistry::create("Twin").get()) != nullptr);
    CHECK(countInLog("Two behaviors are named 'Twin'") == 1);
}
