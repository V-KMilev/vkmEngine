// What a behavior can ask of the world.

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <glm/gtc/quaternion.hpp>

#include "vkm_platform/input/input_state.h"

#include "base/event/event_bus.h"
#include "base/math/axes.h"
#include "base/math/rotation.h"
#include "core/frame/ui_events.h"
#include "core/input_map.h"
#include "debug/draw/debug_draw.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/effect/decal.h"
#include "ecs/component/light/light.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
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
#include "harness/game.h"
#include "harness/match.h"
#include "harness/projects.h"
#include "harness/scratch.h"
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

// Asks each tick for two parts that a chest has, one that it lacks, a part of that one, and an entity that the scene lacks.
class PartFinder : public Behavior<PartFinder> {
    public:
        void onFixedUpdate(float) override {
            lid   = findPart("Lid");
            knob  = findPart(lid, "Knob");
            hinge = findPart("Hinge");
            pin   = findPart(hinge, "Pin");
            key   = findNamed("Key");
        }

    public:
        EntityId lid;
        EntityId knob;
        EntityId hinge;
        EntityId pin;
        EntityId key;
};

// Notes the nearest light at or below its entity, and every one there as it switches it off.
class LampPost : public Behavior<LampPost> {
    public:
        void onStart() override {
            nearest = findPartWith<Light>();
            forEachPartWith<Light>([this](EntityId part, Light& light) {
                light.intensity = 0.0f;
                lights.push_back(part);
            });
        }

    public:
        EntityId              nearest;
        std::vector<EntityId> lights;
};

// Changes to its camera on its second tick, and notes the one in use after each.
class Director : public Behavior<Director> {
    public:
        void onFixedUpdate(float) override {
            if (++ticks == 2) setCamera(lens);
            used.push_back(camera());
        }

    public:
        EntityId              lens;
        std::vector<EntityId> used;

    private:
        int ticks = 0;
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

// Hangs something on another entity in each tick: an instance of its prefab, or a spawned flame when it names none.
class Hanger : public Behavior<Hanger> {
    public:
        void onFixedUpdate(float) override {
            ++ticks;
            if (charm.path.empty()) spawn("Flame", on);
            else                    instantiate(charm, {}, on);
        }

    public:
        PrefabRef charm;
        EntityId  on;
        int       ticks = 0;
};

// Marks each of its hits on its second tick, as a gun's hits would be.
class HitMarker : public Behavior<HitMarker> {
    public:
        struct Hit {
            EntityId  struck;
            glm::vec3 point;
            glm::vec3 normal;
        };

        void onFixedUpdate(float) override {
            if (++ticks != 2) return;
            for (const Hit& hit : hits) made.push_back(instantiateOn(mark, hit.struck, hit.point, hit.normal));
        }

    public:
        PrefabRef             mark;
        std::vector<Hit>      hits;
        std::vector<EntityId> made;

    private:
        int ticks = 0;
};

// Marks the ground where its player stands at each press of Jump, in the tick, as a predicted shot would.
class JumpMarker : public Behavior<JumpMarker> {
    public:
        void onFixedUpdate(float) override {
            if (!pressed("Jump")) return;
            if (isReplaying()) ++replayedPresses;
            if (instantiateOn(mark, {}, worldPosition(), Math::WORLD_UP)) ++made;
        }

    public:
        PrefabRef mark;
        int       made            = 0;
        int       replayedPresses = 0;
};

// Makes a spark and a shell at each press of Jump, in the tick, sets both up at once, and keeps the newest shell.
class JumpEjector : public Behavior<JumpEjector> {
    public:
        void onFixedUpdate(float) override {
            if (!pressed("Jump")) return;
            if (isReplaying()) ++replayedPresses;
            const EntityId spark = spawn("Spark", entity());
            addBehavior<VerbClerk>(spark);
            const EntityId ejected = instantiate(shell, {});
            get<Transform>(ejected).position = worldPosition();
            keepNewest(ejected, 1);
        }

    public:
        PrefabRef shell;
        int       replayedPresses = 0;
};

// Makes one of its prefab a tick until it has made `count`, and keeps the newest `most`.
class MarkKeeper : public Behavior<MarkKeeper> {
    public:
        void onFixedUpdate(float) override {
            if (static_cast<int>(made.size()) >= count) return;
            made.push_back(instantiate(prefab, Transform{}));
            keepNewest(made.back(), static_cast<size_t>(most));
        }

    public:
        PrefabRef             prefab;
        int                   most  = 0;
        int                   count = 0;
        std::vector<EntityId> made;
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

// Hears one control of each kind, as a settings screen does.
class FormReader : public Behavior<FormReader> {
    public:
        void onStart() override {
            onClick(button, [this] { ++clicks; });
            onChange(slider, [this](float value) { values.push_back(value); });
            onSubmit(field, [this](const std::string& text) { texts.push_back(text); });
        }

    public:
        EntityId                 button;
        EntityId                 slider;
        EntityId                 field;
        int                      clicks = 0;
        std::vector<float>       values;
        std::vector<std::string> texts;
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
            worldCount = worldTick();
        }

    public:
        bool     simulated  = true;
        bool     mine       = true;
        bool     authority  = true;
        bool     replaying  = false;
        bool     jumped     = false;
        double   worldClock = 0.0;
        uint64_t worldCount = 0;
};

// Asks of each player's character what a behavior asks of its own entity.
class Onlooker : public Behavior<Onlooker> {
    public:
        struct Heard {
            bool  simulated = false;
            bool  mine      = false;
            float move      = 0.0f;
        };

        void onFixedUpdate(float) override {
            for (size_t i = 0; i < of.size(); ++i) {
                heard[i] = {isSimulated(of[i]), isMine(of[i]), input().axis(command(of[i]), "Move/Right")};
            }
        }

    public:
        std::array<EntityId, 2> of;
        std::array<Heard, 2>    heard;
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
            playFlatSound(thud, 0.25f);
            playFlatSound(missing);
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
            took    = playAnimation(dance, 0.3f, AnimationEnd::Hold, lasting);
            refused = !playAnimation(missing);
        }

    public:
        AssetRef<AnimationClipAsset> dance;
        AssetRef<AnimationClipAsset> missing;
        float                        lasting = 0.0f;
        bool                         took    = false;
        bool                         refused = false;
};

class Strider : public Behavior<Strider> {
    public:
        void onFixedUpdate(float) override { took = playBySpeed(speed, stance); }

    public:
        float  speed  = 0.0f;
        Stance stance = Stance::Standing;
        bool   took   = false;
};

class Rifleman : public Behavior<Rifleman> {
    public:
        void onFixedUpdate(float) override {
            took    = overlayPose(pose, 0.0f);
            refused = !overlayPose(missing);
        }

    public:
        AnimationClipHandle          pose;
        AssetRef<AnimationClipAsset> missing;
        bool                         took    = false;
        bool                         refused = false;
};

class Blinker : public Behavior<Blinker> {
    public:
        void onStart() override {
            teleport(to);
            if (other) teleport(other, to);
        }

    public:
        Transform to;
        EntityId  other;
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

// On a part that has no body, as a gun in a hand.
class Gun : public Behavior<Gun> {
    public:
        void onStart() override {
            QueryFilter others;
            others.ignore = holder;
            if (const auto hit = cast(worldPosition(), {1.0f, 0.0f, 0.0f}, 20.0f, others)) struck = hit->entity;
            overlapSphere(worldPosition(), 3.0f, near, others);
        }

    public:
        EntityId              holder;
        EntityId              struck;
        std::vector<EntityId> near;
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

VKM_BEHAVIOR(::ScriptVerbs::PartFinder)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::LampPost)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::Director)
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

VKM_BEHAVIOR(::ScriptVerbs::Hanger)
    VKM_F(charm)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::HitMarker)
    VKM_F(mark)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::JumpMarker)
    VKM_F(mark)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::JumpEjector)
    VKM_F(shell)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::MarkKeeper)
    VKM_F(prefab)
    VKM_F(most)
    VKM_F(count)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::SceneTraveler)
    VKM_F(next)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::SceneRestarter)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::PingListener)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::FormReader)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::OfflineAsker)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::Onlooker)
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

VKM_BEHAVIOR(::ScriptVerbs::Rifleman)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::Blinker)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::Prober)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::Gun)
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

// A mark with two decals under its root: Paint on Scenery, as by default, and Sheen on All.
PrefabRef saveMark() {
    World author;
    const EntityId mark  = named(author.scene, "Mark");
    const EntityId paint = named(author.scene, "Paint");
    const EntityId sheen = named(author.scene, "Sheen");
    author.scene.add(paint, Decal{});
    Decal both;
    both.landsOn = LandsOn::All;
    author.scene.add(sheen, both);
    HierarchyOperations::setParent(author.scene, paint, mark);
    HierarchyOperations::setParent(author.scene, sheen, mark);
    REQUIRE(Prefab::save(author.scene, mark, "prefabs/mark.json", author.resources));
    return PrefabRef{"prefabs/mark.json"};
}

// What the decal called @p name at or below @p root lands on.
LandsOn landsOnOf(const Scene& scene, EntityId root, std::string_view name) {
    const Decal* decal = scene.tryGet<Decal>(HierarchyOperations::findNamed(scene, root, name));
    return decal ? decal->landsOn : LandsOn::Count;
}

// How many instances of @p prefab the scene holds.
int instancesOf(Scene& scene, const PrefabRef& prefab) {
    int found = 0;
    scene.forEach<PrefabInstance>([&](EntityId, PrefabInstance& instance) { found += instance.source == prefab.path; });
    return found;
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

TEST("findPart and findNamed warn once a session of a name that is not there, however many ask for it, and never of a part of that one") {
    Game game;
    Scene& scene = game.scene();
    struct Chest {
        EntityId          lid;
        EntityId          knob;
        const PartFinder* finder;
    };
    std::vector<Chest> chests;
    for (const char* name : {"Chest", "Other chest"}) {
        const EntityId chest = named(scene, name);
        const EntityId lid   = named(scene, "Lid");
        const EntityId knob  = named(scene, "Knob");
        HierarchyOperations::setParent(scene, lid, chest);
        HierarchyOperations::setParent(scene, knob, lid);
        chests.push_back({lid, knob, &addBehavior<PartFinder>(scene, chest)});
    }
    const std::string noHinge = "PartFinder finds nothing called 'Hinge' at or below 'Chest'";
    const std::string noKey   = "PartFinder finds nothing called 'Key' in the scene";

    game.run(6, [&](int frame) {
        if (frame != 3) return;
        CHECK(countInLog(noHinge) == 1);
        CHECK(countInLog(noKey) == 1);
        game.engine().carried().clear();  // As the end of a session does
    });

    for (const Chest& chest : chests) {
        CHECK(chest.finder->lid == chest.lid);
        CHECK(chest.finder->knob == chest.knob);
        CHECK(!chest.finder->hinge);
        CHECK(!chest.finder->pin);
        CHECK(!chest.finder->key);
    }
    CHECK(countInLog(noHinge) == 2);
    CHECK(countInLog(noKey) == 2);
    CHECK(countInLog("finds nothing called") == 4);
}

TEST("findPartWith finds the nearest part that has the component, and forEachPartWith reaches every one, a parent before its children") {
    Game game;
    Scene& scene = game.scene();
    const auto partOf = [&](EntityId parent, const char* name) {
        const EntityId id = named(scene, name);
        HierarchyOperations::setParent(scene, id, parent);
        return id;
    };
    const EntityId post = named(scene, "Post");
    const EntityId bulb = partOf(partOf(post, "Arm"), "Bulb");
    const EntityId sign = partOf(post, "Sign");
    const EntityId glow = partOf(sign, "Glow");
    const EntityId moon = named(scene, "Moon");
    for (const EntityId id : {bulb, sign, glow, moon}) scene.add(id, generateLight(LightType::Point));
    const float shining  = scene.get<Light>(moon).intensity;
    const LampPost& lamp = addBehavior<LampPost>(scene, post);

    game.run(1);

    CHECK(lamp.nearest == sign);
    CHECK(lamp.lights == std::vector<EntityId>{sign, bulb, glow});
    for (const EntityId id : lamp.lights) CHECK(scene.get<Light>(id).intensity == 0.0f);
    CHECK(scene.get<Light>(moon).intensity == shining);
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

TEST("instantiate under a parent stands the prefab where it is told under it, as any child, and it moves with the parent from there") {
    openProject();
    Game game;
    Scene& scene = game.scene();
    // Turned and away from the origin, so a place read as the world's would be elsewhere.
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
    CHECK(scene.get<Transform>(splatting.riding).position == splatting.at.position);
    CHECK(scene.get<Transform>(splatting.riding).rotation == splatting.at.rotation);
    const auto inWorld = [&] { return glm::vec3(HierarchyOperations::computeWorldMatrix(scene, splatting.riding)[3]); };
    CHECK_NEAR(inWorld(), glm::vec3(13.0f, 2.0f, -1.0f), 1e-4f);

    scene.get<Transform>(cart).position.z += 5.0f;
    CHECK_NEAR(inWorld(), glm::vec3(13.0f, 2.0f, 4.0f), 1e-4f);
}

TEST("spawn and instantiate under a parent that is gone make nothing, and the error names the parent and what was to be made") {
    openProject();
    Game game;
    Scene& scene = game.scene();
    const EntityId gone = scene.createEntity();
    scene.destroyEntity(gone);
    Hanger& spawning      = addBehavior<Hanger>(scene, scene.createEntity());
    Hanger& instantiating = addBehavior<Hanger>(scene, scene.createEntity());
    spawning.on         = gone;
    instantiating.on    = gone;
    instantiating.charm = saveEmber();
    const size_t before = scene.entityCount();

    game.run(3);

    CHECK(scene.entityCount() == before);
    CHECK(spawning.ticks == 1);
    CHECK(instantiating.ticks == 1);
    const std::vector<EngineErrorLog::Entry>& errors = game.engine().errors().entries();
    REQUIRE(errors.size() == 2u);
    const std::string parent = "entity " + std::to_string(gone.slot()) + ", which is destroyed, cannot be the parent of ";
    CHECK(errors[0].message.find(parent + "'Flame'") == 0u);
    CHECK(errors[1].message.find(parent + "'prefabs/ember.json'") == 0u);
}

TEST("instantiateOn stands a prefab where it hit, its forward into the surface and turned at random about it, on a wall and a floor alike") {
    openProject();
    Game game;
    Scene& scene = game.scene();
    const EntityId floor = addFloor(scene);
    const EntityId wall = addBody(scene, {5.0f, 2.0f, 0.0f}, box({0.5f, 2.0f, 4.0f}), Physics::Motion::Static);
    HitMarker& marking = addBehavior<HitMarker>(scene, named(scene, "HitMarker"));
    marking.mark = saveMark();
    // Normals of other lengths than one, as a game may pass them.
    for (int i = 0; i < 4; ++i) {
        const auto along = static_cast<float>(i);
        marking.hits.push_back({wall, {4.5f, 1.0f, along}, {-2.0f, 0.0f, 0.0f}});
        marking.hits.push_back({floor, {along, 0.0f, 1.0f}, {0.0f, 0.5f, 0.0f}});
    }

    game.run(2);

    REQUIRE(marking.made.size() == marking.hits.size());
    std::vector<glm::vec3> ups;
    for (size_t i = 0; i < marking.hits.size(); ++i) {
        const HitMarker::Hit& hit = marking.hits[i];
        REQUIRE(scene.isAlive(marking.made[i]));
        CHECK(!HierarchyOperations::parentOf(scene, marking.made[i]));
        const glm::mat4 world = HierarchyOperations::computeWorldMatrix(scene, marking.made[i]);
        const glm::quat turn  = Math::worldRotationOf(world);
        CHECK_NEAR(glm::vec3(world[3]), hit.point, 1e-4f);
        CHECK_NEAR(Math::computeForward(turn), -glm::normalize(hit.normal), 1e-4f);
        ups.push_back(Math::computeUp(turn));
    }
    // The four on the wall share their normal, and not all their turn about it.
    CHECK((glm::distance(ups[0], ups[2]) > 1e-3f || glm::distance(ups[0], ups[4]) > 1e-3f));
}

TEST("instantiateOn rides a body that moves, and its decals on Scenery land on what moves, so the ground beneath stays clean, and on one that stands still they stay as the prefab says") {
    openProject();
    Game game;
    Scene& scene = game.scene();
    const glm::quat turned = glm::angleAxis(glm::radians(90.0f), Math::WORLD_UP);
    const EntityId cart = addBody(scene, {10.0f, 1.0f, 0.0f}, box(glm::vec3(1.0f)), Physics::Motion::Kinematic, turned);
    const EntityId wall = addBody(scene, {-5.0f, 1.0f, 0.0f}, box(glm::vec3(0.5f)), Physics::Motion::Static);
    HitMarker& marking = addBehavior<HitMarker>(scene, named(scene, "HitMarker"));
    marking.mark = saveMark();
    marking.hits = {{cart, {9.0f, 1.0f, 0.0f}, {-1.0f, 0.0f, 0.0f}}, {wall, {-4.5f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}}};

    game.run(2);

    REQUIRE(marking.made.size() == 2u);
    const EntityId worn  = marking.made[0];
    const EntityId stuck = marking.made[1];
    REQUIRE(scene.isAlive(worn));
    REQUIRE(scene.isAlive(stuck));
    CHECK(HierarchyOperations::parentOf(scene, worn) == cart);
    CHECK(!HierarchyOperations::parentOf(scene, stuck));
    CHECK(landsOnOf(scene, worn, "Paint") == LandsOn::Movable);
    CHECK(landsOnOf(scene, worn, "Sheen") == LandsOn::All);
    CHECK(landsOnOf(scene, stuck, "Paint") == LandsOn::Scenery);
    CHECK(landsOnOf(scene, stuck, "Sheen") == LandsOn::All);

    // It stood where it hit, facing in, and goes where the cart goes.
    const glm::mat4 stood = HierarchyOperations::computeWorldMatrix(scene, worn);
    CHECK_NEAR(glm::vec3(stood[3]), glm::vec3(9.0f, 1.0f, 0.0f), 1e-4f);
    CHECK_NEAR(Math::computeForward(Math::worldRotationOf(stood)), glm::vec3(1.0f, 0.0f, 0.0f), 1e-4f);
    scene.get<Transform>(cart).position.z += 5.0f;
    CHECK_NEAR(glm::vec3(HierarchyOperations::computeWorldMatrix(scene, worn)[3]), glm::vec3(9.0f, 1.0f, 5.0f), 1e-4f);
}

TEST("instantiateOn makes nothing on an entity this end does not hold") {
    openProject();
    Game game;
    Scene& scene = game.scene();
    const EntityId gone = scene.createEntity();
    scene.destroyEntity(gone);
    HitMarker& marking = addBehavior<HitMarker>(scene, named(scene, "HitMarker"));
    marking.mark = saveMark();
    marking.hits = {{gone, {0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}}};

    game.run(2);

    REQUIRE(marking.made.size() == 1u);
    CHECK(!marking.made[0]);
    CHECK(instancesOf(scene, marking.mark) == 0);
}

TEST("keepNewest keeps the newest of each prefab apart, and one destroyed another way keeps its place until as many more are kept") {
    openProject();
    Game game;
    Scene& scene = game.scene();
    MarkKeeper& marks  = addBehavior<MarkKeeper>(scene, named(scene, "Marks"));
    MarkKeeper& embers = addBehavior<MarkKeeper>(scene, named(scene, "Embers"));
    marks.prefab   = saveMark();
    marks.most     = 3;
    marks.count    = 6;
    embers.prefab  = saveEmber();
    embers.most    = 2;
    embers.count   = 6;

    std::vector<int> standing;
    game.run(6, [&](int frame) {
        // The second mark goes another way once three are kept.
        if (frame == 3) scene.destroyEntity(marks.made[1]);
        standing.push_back(instancesOf(scene, marks.prefab));
        if (frame == 4) {
            CHECK(!scene.isAlive(marks.made[0]));
            CHECK(scene.isAlive(marks.made[2]));
            CHECK(scene.isAlive(marks.made[3]));
        }
    });

    // The fourth put out the first, as the second still held its place, and the fifth put out none.
    CHECK(standing == std::vector<int>{1, 2, 2, 2, 3, 3});
    for (size_t i = 0; i < 6; ++i) CHECK(scene.isAlive(marks.made[i]) == (i >= 3));
    for (size_t i = 0; i < 6; ++i) CHECK(scene.isAlive(embers.made[i]) == (i >= 4));
}

TEST("keepNewest starts over in a new scene: what the last scene kept never destroys an entity of the next") {
    openProject();
    const PrefabRef mark = saveMark();
    {
        World author;
        for (int i = 0; i < 16; ++i) named(author.scene, "Bystander");
        MarkKeeper& keeping = addBehavior<MarkKeeper>(author.scene, named(author.scene, "Keeper"));
        keeping.prefab  = mark;
        keeping.most    = 2;
        keeping.count   = 1;
        REQUIRE(
            SceneSerializer::save(author.scene, author.resources, (Roots::scenes() / "kept.json").string())
        );
    }
    Game game;
    Scene& scene = game.scene();
    MarkKeeper& keeping = addBehavior<MarkKeeper>(scene, named(scene, "Keeper"));
    keeping.prefab  = mark;
    keeping.most    = 2;
    keeping.count   = 2;
    addBehavior<SceneTraveler>(scene, named(scene, "SceneTraveler")).next = "scenes/kept.json";

    std::vector<EntityId> before;
    game.run(6, [&](int frame) { if (frame == 2) before = keeping.made; });

    REQUIRE(before.size() == 2u);
    REQUIRE(findNamed(scene, "Bystander"));
    // The ids the last scene kept name entities of this one, so a list that outlived its scene would destroy them.
    REQUIRE(scene.isAlive(before[0]));
    CHECK(scene.isAlive(before[1]));
    CHECK(instancesOf(scene, mark) == 1);
    int bystanders = 0;
    scene.forEach<Name>([&](EntityId, Name& name) { bystanders += std::string(name.value) == "Bystander"; });
    CHECK(bystanders == 16);
}

TEST("a replayed tick makes no mark through instantiateOn: each is made once, by the live tick") {
    openProject();
    const PrefabRef mark = saveMark();
    Match match;
    Scene& client = match.client.scene();
    JumpMarker& marking = addBehavior<JumpMarker>(client, match.walkers[0]);
    marking.mark = mark;
    match.play(150, [&](int frame) {
        // Each snapshot corrects the client, which then replays the ticks since, the press among them.
        Scene& server = match.server.scene();
        if (frame >= 70 && frame < 110) server.get<Transform>(match.walkers[0]).position.z += 0.02f;
        if (frame == 80) match.hold(Key::Space);
        if (frame == 81) match.hold(Key::Space, false);
    });

    REQUIRE(marking.replayedPresses > 0);
    CHECK(marking.made == 1);
    CHECK(instancesOf(client, mark) == 1);
}

TEST("what a replayed tick spawns or instantiates can be set up as ever, and goes at its end: the live tick's stays alone") {
    openProject();
    Match match;
    Scene& client = match.client.scene();
    JumpEjector& ejecting = addBehavior<JumpEjector>(client, match.walkers[0]);
    ejecting.shell = saveEmber();
    match.play(150, [&](int frame) {
        // Each snapshot corrects the client, which then replays the ticks since, the press among them.
        Scene& server = match.server.scene();
        if (frame >= 70 && frame < 110) server.get<Transform>(match.walkers[0]).position.z += 0.02f;
        if (frame == 80) match.hold(Key::Space);
        if (frame == 81) match.hold(Key::Space, false);
    });

    REQUIRE(ejecting.replayedPresses > 0);
    CHECK(match.client.engine().errors().entries().empty());
    CHECK(instancesOf(client, ejecting.shell) == 1);
    int sparks = 0;
    client.forEach<Name>([&](EntityId, const Name& name) { sparks += std::string(name.value) == "Spark"; });
    CHECK(sparks == 1);
    // A behavior on one that goes never starts.
    const auto begun = [](const std::string& line) { return line.rfind("start ", 0) == 0; };
    CHECK(std::count_if(journal().begin(), journal().end(), begun) == 1);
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
    Scene& client = match.client.scene();
    LateComer* late = nullptr;
    int replayedBefore = 0;
    bool replayedNext = false;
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

TEST("onClick, onChange and onSubmit hear the control that they are given and no other, with its value or its text") {
    Game game;
    Scene& scene     = game.scene();
    FormReader& form = addBehavior<FormReader>(scene, scene.createEntity());
    form.button = scene.createEntity();
    form.slider = scene.createEntity();
    form.field  = scene.createEntity();
    const EntityId other = scene.createEntity();

    game.run(1, [&](int) {
        for (const EntityId button : {form.button, other}) game.events().emit(UIClickEvent{button});
        game.events().emit(UIValueEvent{form.slider, 0.25f});
        game.events().emit(UIValueEvent{other, 0.75f});
        game.events().emit(UISubmitEvent{form.field, "Ada"});
        game.events().emit(UISubmitEvent{other, "Bob"});
    });

    CHECK(form.clicks == 1);
    CHECK(form.values == std::vector<float>{0.25f});
    CHECK(form.texts == std::vector<std::string>{"Ada"});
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
    CHECK(asking.worldCount == 10u);
}

TEST("a behavior asks of another entity what it asks of its own: who simulates it, whose it is and what drives it, as each end of a match has it") {
    std::vector<Onlooker*> ends;  // The server's, the first player's and the second's.
    Match match([&](Scene& scene) { ends.push_back(&addBehavior<Onlooker>(scene, scene.createEntity())); });
    for (Onlooker* one : ends) one->of = {match.walkers[0], match.walkers[1]};
    match.playTwo(120, [&](int frame) {
        if (frame == 60) {
            match.hold(Key::D);
            match.hold(Key::A, true, &match.second);
        }
        if (frame < 120) return;
        const auto hears = [&](size_t end, size_t player, bool simulated, bool mine, float move) {
            const Onlooker::Heard& heard = ends[end]->heard[player];
            CHECK(heard.simulated == simulated);
            CHECK(heard.mine == mine);
            CHECK(heard.move == move);
        };
        // The server runs both and is neither player.
        hears(0, 0, true, false, 1.0f);
        hears(0, 1, true, false, -1.0f);
        // A player's end has its own alone, and nobody else's keys.
        hears(1, 0, true, true, 1.0f);
        hears(1, 1, false, false, 0.0f);
        hears(2, 0, false, false, 0.0f);
        hears(2, 1, true, true, -1.0f);
    }, 1);
}

TEST("setCamera changes to the camera that it is given, however many are active") {
    Game game;
    Scene& scene = game.scene();
    const auto eye = [&](const char* name) {
        const EntityId made = named(scene, name);
        scene.add(made, Camera{});
        return made;
    };
    const EntityId first  = eye("First");
    const EntityId second = eye("Second");
    const EntityId third  = eye("Third");
    Director& directing   = addBehavior<Director>(scene, scene.createEntity());
    directing.lens = third;

    game.run(3);

    CHECK(directing.used == std::vector<EntityId>{first, third, third});
    CHECK(!scene.get<Camera>(first).active);
    CHECK(!scene.get<Camera>(second).active);
}

TEST("setCamera on an entity without a Camera changes no camera, and is reported") {
    Game game;
    Scene& scene = game.scene();
    const EntityId eye = named(scene, "Eye");
    scene.add(eye, Camera{});
    addBehavior<Director>(scene, scene.createEntity()).lens = named(scene, "Crate");

    game.run(3);

    CHECK(scene.get<Camera>(eye).active);
    const std::vector<EngineErrorLog::Entry>& errors = game.engine().errors().entries();
    REQUIRE(errors.size() == 1u);
    CHECK(errors[0].source == "Director / onFixedUpdate");
    CHECK(errors[0].message.find("has no Camera") != std::string::npos);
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

TEST("playSound sends a request from its entity, playSoundAt one from a point varied by its spread, playFlatSound one with no place, and a clip not loaded none") {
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

    REQUIRE(heard.size() == 3u);
    CHECK(heard[0].clip == game.resources().findByName<AudioClipAsset>("test:thud"));
    CHECK(heard[0].from == maker);
    CHECK(heard[0].params.spatial);
    CHECK(heard[0].params.position == glm::vec3(4.0f, 0.0f, 0.0f));
    CHECK(heard[0].params.volume == 1.0f);
    CHECK(heard[0].params.pitch == 1.0f);
    CHECK(!heard[1].from);
    CHECK(heard[1].params.position == glm::vec3(1.0f, 2.0f, 3.0f));
    CHECK(heard[1].params.volume >= 0.45f);
    CHECK(heard[1].params.volume <= 0.55f);
    CHECK(heard[1].params.pitch >= 0.9f);
    CHECK(heard[1].params.pitch <= 1.1f);
    CHECK(heard[2].clip == heard[0].clip);
    CHECK(!heard[2].params.spatial);
    CHECK(!heard[2].from);
    CHECK(heard[2].params.volume == 0.25f);
    CHECK(heard[2].params.pitch == 1.0f);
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

TEST("playAnimation paces its clip to last the seconds asked, up to MAX_PLAY_SPEED, and at its own length when none are asked, whether or not it plays already") {
    Game game;
    Scene& scene = game.scene();
    AnimationClipAsset clip;
    clip.duration = 1.6f;
    const EntityId dancer = named(scene, "Dancer");
    scene.add(dancer, Animator{});
    Dancer& dancing = addBehavior<Dancer>(scene, dancer);
    dancing.dance   = game.resources().add(std::move(clip), "test:dance");
    dancing.lasting = 0.8f;

    std::vector<float> paces;
    game.run(3, [&](int frame) {
        paces.push_back(scene.get<Animator>(dancer).pace);
        dancing.lasting = frame == 1 ? 0.1f : 0.0f;
    });

    CHECK(dancing.took);
    CHECK(paces == std::vector<float>({2.0f, MAX_PLAY_SPEED, 1.0f}));
}

TEST("playBySpeed plays the nearest Animator under its entity by the speed given and the stance, at the pace its feet keep up at: idle, walk, run and a crouch in one call") {
    Game game;
    Scene& scene = game.scene();
    const AnimationClipHandle idle  = game.resources().add(AnimationClipAsset{}, "test:idle");
    const AnimationClipHandle walk  = game.resources().add(AnimationClipAsset{}, "test:walk");
    const AnimationClipHandle run   = game.resources().add(AnimationClipAsset{}, "test:run");
    const AnimationClipHandle creep = game.resources().add(AnimationClipAsset{}, "test:creep");
    const EntityId strider = named(scene, "Strider");
    const EntityId body    = named(scene, "Body");
    HierarchyOperations::setParent(scene, body, strider);
    Animator rig;
    rig.speedClips = {
        {idle, 0.0f},
        {walk, 1.0f, Stance::Standing, 1.6f},
        {run, 4.0f, Stance::Standing, 5.0f},
        {creep, 0.0f, Stance::Crouched},
    };
    scene.add(body, rig);
    Strider& striding = addBehavior<Strider>(scene, strider);

    std::vector<AnimationClipHandle> played;
    std::vector<float>               paces;
    game.run(4, [&](int frame) {
        played.push_back(scene.get<Animator>(body).clip);
        paces.push_back(scene.get<Animator>(body).pace);
        striding.speed  = frame == 1 ? 2.0f : 6.0f;
        striding.stance = frame == 3 ? Stance::Crouched : Stance::Standing;
    });

    CHECK(striding.took);
    CHECK(played == std::vector<AnimationClipHandle>({idle, walk, run, creep}));
    CHECK(paces == std::vector<float>({1.0f, 2.0f / 1.6f, 6.0f / 5.0f, 1.0f}));
    CHECK(scene.get<Animator>(body).looping);
}

TEST("overlayPose lays a clip over the nearest Animator under its entity, takes it off for no clip, and changes nothing for one that is not loaded") {
    Game game;
    Scene& scene = game.scene();
    const AnimationClipHandle rifle = game.resources().add(AnimationClipAsset{}, "test:rifle");
    const AnimationClipHandle gone  = game.resources().add(AnimationClipAsset{}, "test:gone");
    game.resources().remove(gone);
    const EntityId soldier = named(scene, "Rifleman");
    const EntityId body    = named(scene, "Body");
    HierarchyOperations::setParent(scene, body, soldier);
    scene.add(body, Animator{});
    Rifleman& rifleman = addBehavior<Rifleman>(scene, soldier);
    rifleman.pose    = rifle;
    rifleman.missing = gone;

    std::vector<size_t> laid;
    game.run(4, [&](int frame) {
        laid.push_back(scene.get<Animator>(body).overlays.size());
        if (frame == 2) rifleman.pose = {};
    });

    CHECK(rifleman.took);
    CHECK(rifleman.refused);
    CHECK(laid == std::vector<size_t>({1, 1, 0, 0}));
}

TEST("a behavior teleports its own entity and another's to a place in the world") {
    Game game;
    Scene& scene = game.scene();
    const EntityId base = named(scene, "Base");
    scene.get<Transform>(base).position = {10.0f, 0.0f, 0.0f};
    const EntityId blinker = named(scene, "Blinker");
    const EntityId crate   = addCrate(scene, glm::vec3(0.0f));
    HierarchyOperations::setParent(scene, blinker, base);
    Blinker& blinking = addBehavior<Blinker>(scene, blinker);
    blinking.to.position = {1.0f, 2.0f, 3.0f};
    blinking.other       = crate;
    bodyOf(scene, crate).gravityScale = 0.0f;

    game.run(2);

    CHECK_NEAR(scene.get<Transform>(blinker).position, glm::vec3(-9.0f, 2.0f, 3.0f), 1e-5f);
    CHECK_NEAR(positionOf(scene, crate), glm::vec3(1.0f, 2.0f, 3.0f), 1e-5f);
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

TEST("a behavior's casts pass over the entity that their filter names, as those of a gun without a body pass over the player who holds it") {
    Game game;
    Scene& scene = game.scene();
    const ColliderPart cube = box(glm::vec3(0.5f));
    const EntityId player = addBody(scene, glm::vec3(0.0f), cube, Physics::Motion::Static);
    const EntityId target = addBody(scene, {3.0f, 0.0f, 0.0f}, cube, Physics::Motion::Static);
    const EntityId hand   = named(scene, "Hand");
    HierarchyOperations::setParent(scene, hand, player);
    Gun& gun = addBehavior<Gun>(scene, hand);
    gun.holder = player;

    game.run(2);

    CHECK(gun.struck == target);
    CHECK(gun.near == std::vector<EntityId>{target});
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
