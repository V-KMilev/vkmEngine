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
#include "ecs/component/net/net_local.h"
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

// Looks for beacons and a gate, and goes through every PartFinder for each beacon.
class BeaconSeeker : public Behavior<BeaconSeeker> {
    public:
        void onStart() override {
            if (const SceneBeacon* first = findInScene<SceneBeacon>()) firstFound = first->number;
            forEachBehavior<SceneBeacon>([&](EntityId beacon, SceneBeacon&) {
                forEachBehavior<PartFinder>([&](EntityId finder, PartFinder&) { walked.push_back(finder); });
                walked.push_back(beacon);
            });
            const SceneBeacon* onFar = findBehavior<SceneBeacon>(far);
            farNumber   = onFar ? onFar->number : -1;
            noneHere    = findBehavior<SceneBeacon>() == nullptr;
            selfFound   = findBehavior<BeaconSeeker>() == this;
            absentFound = findInScene<NeverCarried>() != nullptr;
            gate        = findNamed("Gate");
        }

    public:
        EntityId              far;
        int                   firstFound  = -1;
        int                   farNumber   = -1;
        bool                  noneHere    = false;
        bool                  selfFound   = false;
        bool                  absentFound = true;
        EntityId              gate;
        std::vector<EntityId> walked;  ///< The PartFinders, then the beacon that they were gone through for.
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
            built = instantiate(ember, at);
            under = instantiate(ember, at, parent);
        }

    public:
        PrefabRef ember;
        Transform at;
        EntityId  parent;
        EntityId  made;
        EntityId  built;  ///< With no parent.
        EntityId  under;  ///< Under `parent`.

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

// Does at each press of Jump, in the tick, what a predicted shot would: it marks the ground, makes a spark and a shell, plays its sound twice and starts two timers.
class Marksman : public Behavior<Marksman> {
    public:
        void onFixedUpdate(float) override {
            if (!isReplaying()) {
                ++liveTicks;
                if (flare && diedAt < 0 && !scene().isAlive(flare)) diedAt = liveTicks;
            }
            if (!pressed("Jump")) return;
            if (isReplaying()) ++replayedPresses;
            else               pressedAt = liveTicks;

            if (instantiateOn(mark, {}, worldPosition(), Math::WORLD_UP)) ++marked;
            const EntityId spark = spawn("Spark", entity());
            addBehavior<VerbClerk>(spark);
            const EntityId ejected = instantiate(shell, {});
            get<Transform>(ejected).position = worldPosition();
            keepNewest(ejected, 1);

            playSound(bang);
            events().emit(PlaySoundEvent::at(bang, worldPosition()));

            after(0.5f, [this] { ++called; });
            destroyAfter(flare, 0.5f);
        }

    public:
        PrefabRef                mark;
        PrefabRef                shell;
        AssetRef<AudioClipAsset> bang;
        EntityId                 flare;
        int                      marked          = 0;
        int                      called          = 0;
        int                      liveTicks       = 0;
        int                      pressedAt       = -1;
        int                      diedAt          = -1;
        int                      replayedPresses = 0;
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
            bool     simulated = false;
            bool     mine      = false;
            float    move      = 0.0f;
            PlayerId driver    = NO_PLAYER;
        };

        void onFixedUpdate(float) override {
            for (size_t i = 0; i < of.size(); ++i) {
                const float move = input().axis(command(of[i]), "Move/Right");
                heard[i] = {isSimulated(of[i]), isMine(of[i]), move, net().playerOf(of[i])};
            }
        }

    public:
        std::array<EntityId, 4> of;
        std::array<Heard, 4>    heard;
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
            added = addBehavior<Courier>(made).here();
            found = findBehavior<Courier>(made)->here();
            forEachBehavior<Courier>([&](EntityId, Courier& courier) { walked = courier.here(); });
        }

    public:
        bool added  = false;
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
            plays       = playAnimation(dance, 0.3f, AnimationEnd::Hold, lasting);
            playsGone   = playAnimation(gone) || playAnimationThen(dance, gone) || playAnimationThen(gone, dance);
            overlays    = overlayPose(pose, 0.0f);
            overlayGone = overlayPose(gone);
        }

    public:
        AnimationClipHandle dance;
        AnimationClipHandle pose;
        AnimationClipHandle gone;
        float               lasting     = 0.0f;
        bool                plays       = false;
        bool                playsGone   = true;
        bool                overlays    = false;
        bool                overlayGone = true;
};

class Strider : public Behavior<Strider> {
    public:
        void onFixedUpdate(float) override { took = playBySpeed(speed, stance); }

    public:
        float  speed  = 0.0f;
        Stance stance = Stance::Standing;
        bool   took   = false;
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

} // namespace ScriptVerbs

VKM_BEHAVIOR(::ScriptVerbs::VerbClerk)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::SceneBeacon)
    VKM_F(number)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::NeverCarried)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::PartFinder)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::BeaconSeeker)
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

VKM_BEHAVIOR(::ScriptVerbs::Hanger)
    VKM_F(charm)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::HitMarker)
    VKM_F(mark)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::Marksman)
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

VKM_BEHAVIOR(::ScriptVerbs::LateComer)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::Thudder)
    VKM_F(thud)
    VKM_F(missing)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::Dancer)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::Strider)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::Blinker)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::Prober)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptVerbs::Gun)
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

void addClip(ResourceManager& resources, const std::string& name) {
    AudioClipAsset clip;
    REQUIRE(Vkm::Audio::Clip::make(22050, 1, std::vector<int16_t>(64, 0), clip) == "");
    resources.add(std::move(clip), name);
}

// How many instances of @p prefab the scene holds.
int instancesOf(Scene& scene, const PrefabRef& prefab) {
    int found = 0;
    scene.forEach<PrefabInstance>([&](EntityId, PrefabInstance& instance) { found += instance.source == prefab.path; });
    return found;
}

} // namespace

TEST("a behavior finds others by name, by behavior and among its parts, lowest slot first, and a name that is not there is said once a session") {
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

    struct Chest {
        EntityId          root;
        EntityId          bulb;
        EntityId          lid;
        EntityId          knob;
        const PartFinder* finder = nullptr;
    };
    const auto addChest = [&](const char* name) {
        const auto partOf = [&](EntityId parent, const char* part) {
            const EntityId id = named(scene, part);
            HierarchyOperations::setParent(scene, id, parent);
            return id;
        };
        Chest chest;
        chest.root   = named(scene, name);
        chest.bulb   = partOf(partOf(chest.root, "Arm"), "Bulb");
        chest.lid    = partOf(chest.root, "Lid");
        chest.knob   = partOf(chest.lid, "Knob");
        chest.finder = &addBehavior<PartFinder>(scene, chest.root);
        for (const EntityId id : {chest.bulb, chest.lid, chest.knob}) scene.add(id, generateLight(LightType::Point));
        return chest;
    };
    const Chest chest = addChest("Chest");
    const Chest other = addChest("Other chest");
    const LampPost& lamp = addBehavior<LampPost>(scene, chest.root);
    const float shining = scene.get<Light>(other.lid).intensity;
    const std::string noHinge = "PartFinder finds nothing called 'Hinge' at or below 'Chest'";
    const std::string noKey   = "PartFinder finds nothing called 'Key' in the scene";

    game.run(6, [&](int frame) {
        if (frame != 3) return;
        CHECK(countInLog(noHinge) == 1);
        CHECK(countInLog(noKey) == 1);
        game.engine().carried().clear();  // As the end of a session does
    });

    CHECK(seeking.firstFound == 1);
    CHECK(seeking.walked == std::vector<EntityId>{chest.root, other.root, low, chest.root, other.root, high});
    CHECK(seeking.farNumber == 2);
    CHECK(seeking.noneHere);
    CHECK(seeking.selfFound);
    CHECK(!seeking.absentFound);
    CHECK(seeking.gate == low);

    for (const Chest& one : {chest, other}) {
        CHECK(one.finder->lid == one.lid);
        CHECK(one.finder->knob == one.knob);
        CHECK(!one.finder->hinge);
        CHECK(!one.finder->pin);
        CHECK(!one.finder->key);
    }
    CHECK(countInLog(noHinge) == 2);
    CHECK(countInLog(noKey) == 2);
    CHECK(countInLog("finds nothing called") == 4);

    CHECK(lamp.nearest == chest.lid);
    CHECK(lamp.lights == std::vector<EntityId>{chest.lid, chest.bulb, chest.knob});
    for (const EntityId id : lamp.lights) CHECK(scene.get<Light>(id).intensity == 0.0f);
    CHECK(scene.get<Light>(other.lid).intensity == shining);
}

TEST("what a behavior destroys goes once the tick's hooks have run, and what it makes is there at once, under the parent that it names") {
    openProject();
    const PrefabRef ember = saveEmber();
    Game game;
    Scene& scene = game.scene();
    const EntityId maker   = named(scene, "SparkMaker");
    const EntityId doomed  = named(scene, "SelfDestroyer");
    const EntityId part    = named(scene, "SelfDestroyer's part");
    const EntityId witness = named(scene, "DoomWitness");
    // Turned and away from the origin, so a place read as the world's would be elsewhere.
    const EntityId cart = named(scene, "Cart");
    scene.get<Transform>(cart).position = {10.0f, 0.0f, 0.0f};
    scene.get<Transform>(cart).rotation = glm::angleAxis(glm::radians(90.0f), Math::WORLD_UP);
    HierarchyOperations::setParent(scene, part, doomed);
    SparkMaker& making = addBehavior<SparkMaker>(scene, maker);
    making.ember       = ember;
    making.at.position = {1.0f, 2.0f, 3.0f};
    making.at.rotation = glm::angleAxis(glm::radians(30.0f), Math::WORLD_UP);
    making.parent      = cart;
    addBehavior<SelfDestroyer>(scene, doomed);
    addBehavior<VerbClerk>(scene, doomed);
    const DoomWitness& watching = addBehavior<DoomWitness>(scene, witness);
    Hanger& spawning      = addBehavior<Hanger>(scene, scene.createEntity());
    Hanger& instantiating = addBehavior<Hanger>(scene, scene.createEntity());
    const EntityId gone = scene.createEntity();
    scene.destroyEntity(gone);
    spawning.on         = gone;
    instantiating.on    = gone;
    instantiating.charm = ember;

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

    // A prefab stands at the same place under its parent as in the world without one.
    for (const EntityId built : {making.built, making.under}) {
        REQUIRE(scene.isAlive(built));
        CHECK(std::string(scene.get<Name>(built).value) == "Ember");
        CHECK(HierarchyOperations::parentOf(scene, built) == (built == making.under ? cart : EntityId{}));
        CHECK(scene.get<Transform>(built).position == making.at.position);
        CHECK(scene.get<Transform>(built).rotation == making.at.rotation);
        int glows = 0;
        HierarchyOperations::forEachChild(scene, built, [&](EntityId child) {
            glows += std::string(scene.get<Name>(child).value) == "Ember glow";
        });
        CHECK(glows == 1);
    }
    const auto inWorld = [&] { return glm::vec3(HierarchyOperations::computeWorldMatrix(scene, making.under)[3]); };
    CHECK_NEAR(inWorld(), glm::vec3(13.0f, 2.0f, -1.0f), 1e-4f);
    scene.get<Transform>(cart).position.z += 5.0f;
    CHECK_NEAR(inWorld(), glm::vec3(13.0f, 2.0f, 4.0f), 1e-4f);

    // Under a parent that is gone nothing is made, and the behavior is turned off with an error.
    CHECK(spawning.ticks == 1);
    CHECK(instantiating.ticks == 1);
    CHECK(!findNamed(scene, "Flame"));
    CHECK(instancesOf(scene, ember) == 2);
    const std::vector<EngineErrorLog::Entry>& errors = game.engine().errors().entries();
    REQUIRE(errors.size() == 2u);
    const std::string parent = "entity " + std::to_string(gone.slot()) + ", which is destroyed, cannot be the parent of ";
    CHECK(errors[0].message.find(parent + "'Flame'") == 0u);
    CHECK(errors[1].message.find(parent + "'prefabs/ember.json'") == 0u);
}

TEST("instantiateOn stands a prefab where it hit, facing into the surface, and it rides what moves") {
    openProject();
    Game game;
    Scene& scene = game.scene();
    const EntityId floor = addFloor(scene);
    const EntityId wall = addBody(scene, {5.0f, 2.0f, 0.0f}, box({0.5f, 2.0f, 4.0f}), Physics::Motion::Static);
    const glm::quat turned = glm::angleAxis(glm::radians(90.0f), Math::WORLD_UP);
    const EntityId cart = addBody(scene, {10.0f, 1.0f, 0.0f}, box(glm::vec3(1.0f)), Physics::Motion::Kinematic, turned);
    HitMarker& marking = addBehavior<HitMarker>(scene, named(scene, "HitMarker"));
    marking.mark = saveMark();
    // Normals of other lengths than one, as a game may pass them.
    for (int i = 0; i < 4; ++i) {
        const auto along = static_cast<float>(i);
        marking.hits.push_back({wall, {4.5f, 1.0f, along}, {-2.0f, 0.0f, 0.0f}});
        marking.hits.push_back({floor, {along, 0.0f, 1.0f}, {0.0f, 0.5f, 0.0f}});
    }
    marking.hits.push_back({cart, {9.0f, 1.0f, 0.0f}, {-1.0f, 0.0f, 0.0f}});
    const EntityId gone = scene.createEntity();
    scene.destroyEntity(gone);
    marking.hits.push_back({gone, {0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}});

    game.run(2);

    REQUIRE(marking.made.size() == marking.hits.size());
    std::vector<glm::vec3> ups;
    for (size_t i = 0; i + 1 < marking.hits.size(); ++i) {
        const HitMarker::Hit& hit = marking.hits[i];
        const EntityId made = marking.made[i];
        const bool rides = hit.struck == cart;
        REQUIRE(scene.isAlive(made));
        CHECK(HierarchyOperations::parentOf(scene, made) == (rides ? cart : EntityId{}));
        // On what moves, its decals for the scenery land on what moves alone, so the ground beneath stays clean.
        CHECK(landsOnOf(scene, made, "Paint") == (rides ? LandsOn::Movable : LandsOn::Scenery));
        CHECK(landsOnOf(scene, made, "Sheen") == LandsOn::All);
        const glm::mat4 world = HierarchyOperations::computeWorldMatrix(scene, made);
        const glm::quat turn  = Math::worldRotationOf(world);
        CHECK_NEAR(glm::vec3(world[3]), hit.point, 1e-4f);
        CHECK_NEAR(Math::computeForward(turn), -glm::normalize(hit.normal), 1e-4f);
        ups.push_back(Math::computeUp(turn));
    }
    // The four on the wall share their normal, and not all their turn about it.
    CHECK((glm::distance(ups[0], ups[2]) > 1e-3f || glm::distance(ups[0], ups[4]) > 1e-3f));

    // The last hit was on an entity that this end does not hold.
    CHECK(!marking.made.back());
    CHECK(instancesOf(scene, marking.mark) == static_cast<int>(marking.hits.size()) - 1);

    const EntityId worn = marking.made[marking.made.size() - 2];
    scene.get<Transform>(cart).position.z += 5.0f;
    CHECK_NEAR(glm::vec3(HierarchyOperations::computeWorldMatrix(scene, worn)[3]), glm::vec3(9.0f, 1.0f, 5.0f), 1e-4f);
}

TEST("keepNewest keeps the newest of each prefab, counted anew in each scene") {
    openProject();
    const PrefabRef mark  = saveMark();
    const PrefabRef ember = saveEmber();
    const auto addKeeper = [](Scene& scene, const char* name, const PrefabRef& prefab, int most, int count) -> MarkKeeper& {
        MarkKeeper& keeping = addBehavior<MarkKeeper>(scene, named(scene, name));
        keeping.prefab = prefab;
        keeping.most   = most;
        keeping.count  = count;
        return keeping;
    };
    {
        World author;
        for (int i = 0; i < 16; ++i) named(author.scene, "Bystander");
        addKeeper(author.scene, "Marks", mark, 3, 6);
        addKeeper(author.scene, "Embers", ember, 2, 6);
        REQUIRE(
            SceneSerializer::save(author.scene, author.resources, (Roots::scenes() / "kept.json").string())
        );
    }
    Game game;
    Scene& scene = game.scene();
    const MarkKeeper& first = addKeeper(scene, "Keeper", mark, 2, 2);
    addBehavior<SceneTraveler>(scene, named(scene, "SceneTraveler")).next = "scenes/kept.json";
    const auto keeperCalled = [&](const char* name) {
        const EntityId holder = findNamed(scene, name);
        REQUIRE(holder);
        return static_cast<const MarkKeeper*>(scene.get<ScriptComponent>(holder).behaviors[0].get());
    };

    std::vector<EntityId> before;
    std::vector<int> standing;
    game.run(9, [&](int frame) {
        if (frame == 2) before = first.made;
        // The second scene's first tick is the fourth.
        if (frame <= 3) return;
        const std::vector<EntityId>& marks = keeperCalled("Marks")->made;
        // The second mark goes another way once three are kept.
        if (frame == 6) scene.destroyEntity(marks[1]);
        standing.push_back(instancesOf(scene, mark));
        if (frame == 7) {
            CHECK(!scene.isAlive(marks[0]));
            CHECK(scene.isAlive(marks[2]));
            CHECK(scene.isAlive(marks[3]));
        }
        if (frame < 9) return;
        const std::vector<EntityId>& embers = keeperCalled("Embers")->made;
        REQUIRE(marks.size() == 6u);
        REQUIRE(embers.size() == 6u);
        for (size_t i = 0; i < 6; ++i) CHECK(scene.isAlive(marks[i]) == (i >= 3));
        for (size_t i = 0; i < 6; ++i) CHECK(scene.isAlive(embers[i]) == (i >= 4));
    });

    // The fourth put out the first, as the second still held its place, and the fifth put out none.
    CHECK(standing == std::vector<int>{1, 2, 2, 2, 3, 3});

    // The ids that the first scene kept name bystanders of the second, so a list that outlived its scene would destroy them.
    REQUIRE(before.size() == 2u);
    for (const EntityId id : before) CHECK(scene.isAlive(id));
    int bystanders = 0;
    scene.forEach<Name>([&](EntityId, Name& name) { bystanders += std::string(name.value) == "Bystander"; });
    CHECK(bystanders == 16);
}

TEST("what a behavior does in a tick happens once, however often a client replays that tick") {
    openProject();
    Match match;
    Scene& client    = match.client.scene();
    Marksman& marksman = addBehavior<Marksman>(client, match.walkers[0]);
    addClip(match.client.resources(), "test:bang");
    marksman.mark  = saveMark();
    marksman.shell = saveEmber();
    marksman.bang  = match.client.resources().findByName<AudioClipAsset>("test:bang");
    // A device that mixes nothing out, so every voice stays and the highest count is the number of sounds.
    REQUIRE(match.client.systems().audio.device().openOffline(22050, 2));
    size_t voices = 0;
    match.play(150, [&](int frame) {
        voices = std::max(voices, match.client.systems().audio.device().voiceCount());
        if (frame == 40) marksman.flare = client.createEntity();
        // Each snapshot corrects the client, which then replays the ticks since, the press among them.
        Scene& server = match.server.scene();
        if (frame >= 70 && frame < 110) server.get<Transform>(match.walkers[0]).position.z += 0.02f;
        if (frame == 80) match.hold(Key::Space);
        if (frame == 81) match.hold(Key::Space, false);
    });

    REQUIRE(marksman.pressedAt > 0);
    REQUIRE(marksman.replayedPresses > 0);
    CHECK(match.client.engine().errors().entries().empty());
    CHECK(marksman.marked == 1);
    CHECK(instancesOf(client, marksman.mark) == 1);
    CHECK(instancesOf(client, marksman.shell) == 1);
    int sparks = 0;
    client.forEach<Name>([&](EntityId, const Name& name) { sparks += std::string(name.value) == "Spark"; });
    CHECK(sparks == 1);
    // A behavior on a spark that goes with its replay never starts.
    const auto begun = [](const std::string& line) { return line.rfind("start ", 0) == 0; };
    CHECK(std::count_if(journal().begin(), journal().end(), begun) == 1);
    // One through playSound, and one as an event of the game's.
    CHECK(voices == 2u);
    CHECK(marksman.called == 1);
    CHECK(marksman.diedAt - marksman.pressedAt == 30);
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

TEST("a behavior hears the events that it subscribes to, and its own controls alone, until it goes") {
    Game game;
    Scene& scene = game.scene();
    const EntityId ear = named(scene, "Ear");
    addBehavior<PingListener>(scene, ear);
    FormReader& form = addBehavior<FormReader>(scene, scene.createEntity());
    form.button = scene.createEntity();
    form.slider = scene.createEntity();
    form.field  = scene.createEntity();
    const EntityId other = scene.createEntity();

    int beforeEnd = 0;
    game.run(5, [&](int frame) {
        if (frame == 1) {
            for (const EntityId button : {form.button, other}) game.events().emit(UIClickEvent{button});
            game.events().emit(UIValueEvent{form.slider, 0.25f});
            game.events().emit(UIValueEvent{other, 0.75f});
            game.events().emit(UISubmitEvent{form.field, "Ada"});
            game.events().emit(UISubmitEvent{other, "Bob"});
        }
        if (frame == 2) game.events().emit(Ping{5});
        if (frame == 3) scene.destroyEntity(ear);
        if (frame == 4) {
            game.events().emit(Ping{100});
            beforeEnd = g_heard;
        }
    });

    CHECK(beforeEnd == 5);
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

TEST("a behavior asks of another entity what it asks of its own: who simulates it, whose it is and what drives it, as each end of a match has it, also of a player's gun and of who rides on them") {
    std::vector<Onlooker*> ends;  // The server's, the first player's and the second's.
    EntityId gun, rider;          // On the first player.
    Match match([&](Scene& scene) {
        ends.push_back(&addBehavior<Onlooker>(scene, scene.createEntity()));
        EntityId player;
        scene.forEach<CharacterController>([&](EntityId id, const CharacterController&) {
            if (!player) player = id;
        });
        for (EntityId* on : {&gun, &rider}) {
            *on = scene.createEntity();
            scene.add(*on, Transform{});
            HierarchyOperations::setParent(scene, *on, player);
        }
        scene.add(gun, NetLocal{});
    });
    for (Onlooker* one : ends) one->of = {match.walkers[0], match.walkers[1], gun, rider};
    match.playTwo(120, [&](int frame) {
        if (frame == 60) {
            match.hold(Key::D);
            match.hold(Key::A, true, &match.second);
        }
        if (frame < 120) return;
        const auto hears = [&](size_t end, size_t of, bool simulated, bool mine, float move, PlayerId driver) {
            const Onlooker::Heard& heard = ends[end]->heard[of];
            CHECK(heard.simulated == simulated);
            CHECK(heard.mine == mine);
            CHECK(heard.move == move);
            CHECK(heard.driver == driver);
        };
        // The server runs both and is neither player.
        hears(0, 0, true, false, 1.0f, 1);
        hears(0, 1, true, false, -1.0f, 2);
        // A player's end has its own alone, and nobody else's keys.
        hears(1, 0, true, true, 1.0f, 1);
        hears(1, 1, false, false, 0.0f, NO_PLAYER);
        hears(2, 0, false, false, 0.0f, NO_PLAYER);
        hears(2, 1, true, true, -1.0f, 2);
        // Each end has a gun of its own, and the server tells of the rider.
        hears(0, 2, true, false, 1.0f, 1);
        hears(1, 2, true, true, 1.0f, 1);
        hears(2, 2, true, false, 0.0f, NO_PLAYER);
        hears(0, 3, true, false, 0.0f, NO_PLAYER);
        hears(1, 3, false, false, 0.0f, NO_PLAYER);
    }, 1);
}

TEST("setCamera changes to the camera that it is given, and to nothing without one, which is reported") {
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
    addBehavior<Director>(scene, scene.createEntity()).lens = named(scene, "Crate");

    game.run(3);

    CHECK(directing.used == std::vector<EntityId>{first, third, third});
    CHECK(!scene.get<Camera>(first).active);
    CHECK(!scene.get<Camera>(second).active);
    CHECK(scene.get<Camera>(third).active);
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

TEST("a behavior made this tick answers its accessors before its own first tick, however another reaches it") {
    Game game;
    CourierMaker& making = addBehavior<CourierMaker>(game.scene(), named(game.scene(), "CourierMaker"));

    game.run(3);

    CHECK(making.added);
    CHECK(making.found);
    CHECK(making.walked);
}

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

TEST("a behavior plays a clip on the nearest Animator under it, in the seconds asked, and lays a pose over it") {
    Game game;
    Scene& scene = game.scene();
    AnimationClipAsset clip;
    clip.duration = 1.6f;
    const EntityId dancer = named(scene, "Dancer");
    const EntityId body   = named(scene, "Body");
    HierarchyOperations::setParent(scene, body, dancer);
    scene.add(body, Animator{});
    Dancer& dancing = addBehavior<Dancer>(scene, dancer);
    dancing.dance   = game.resources().add(std::move(clip), "test:dance");
    dancing.pose    = game.resources().add(AnimationClipAsset{}, "test:pose");
    dancing.gone    = game.resources().add(AnimationClipAsset{}, "test:gone");
    dancing.lasting = 0.8f;
    game.resources().remove(dancing.gone);

    std::vector<float>  paces;
    std::vector<size_t> laid;
    game.run(4, [&](int frame) {
        paces.push_back(scene.get<Animator>(body).pace);
        laid.push_back(scene.get<Animator>(body).overlays.size());
        dancing.lasting = frame == 1 ? 0.1f : 0.0f;
        if (frame == 2) dancing.pose = {};
    });

    CHECK(dancing.plays);
    CHECK(scene.get<Animator>(body).clip == dancing.dance);
    CHECK(!scene.get<Animator>(body).looping);
    // A clip that is asked for no seconds plays at its own length.
    CHECK(paces == std::vector<float>({2.0f, MAX_PLAY_SPEED, 1.0f, 1.0f}));
    // No pose takes the last one off.
    CHECK(dancing.overlays);
    CHECK(laid == std::vector<size_t>({1, 1, 0, 0}));
    CHECK(!dancing.playsGone);
    CHECK(!dancing.overlayGone);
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

TEST("where a behavior stands, teleports and casts is in the world, whatever its parents, and its casts pass over who holds it") {
    Game game;
    Scene& scene = game.scene();
    // Turned a quarter about up, so a child at 1 m along the base's X is at 1 m along -Z, and one at 2 m along its Z is at 2 m along X.
    const EntityId base = named(scene, "Base");
    scene.get<Transform>(base).position = {10.0f, 0.0f, 0.0f};
    scene.get<Transform>(base).rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    const auto child = [&](EntityId parent, const char* name) {
        const EntityId id = named(scene, name);
        HierarchyOperations::setParent(scene, id, parent);
        return id;
    };
    const ColliderPart cube = box(glm::vec3(0.5f));
    const EntityId self     = addBody(scene, {1.0f, 0.0f, 0.0f}, cube, Physics::Motion::Static);
    HierarchyOperations::setParent(scene, self, base);
    const EntityId mark = child(base, "Mark");
    scene.get<Transform>(mark).position = {0.0f, 0.0f, 2.0f};
    const EntityId other = addBody(scene, {12.0f, 0.0f, -1.0f}, cube, Physics::Motion::Static);
    Prober& probing = addBehavior<Prober>(scene, self);
    probing.mark = mark;
    // A gun in the hand of the body that holds it.
    Gun& gun = addBehavior<Gun>(scene, child(self, "Hand"));
    gun.holder = self;
    const EntityId blinker = child(base, "Blinker");
    const EntityId crate   = addCrate(scene, {0.0f, 20.0f, 0.0f});
    bodyOf(scene, crate).gravityScale = 0.0f;
    Blinker& blinking = addBehavior<Blinker>(scene, blinker);
    blinking.to.position = {1.0f, 2.0f, 3.0f};
    blinking.other       = crate;

    game.run(2);

    CHECK_NEAR(probing.at, glm::vec3(10.0f, 0.0f, -1.0f), 1e-5f);
    CHECK_NEAR(probing.turn, scene.get<Transform>(base).rotation, 1e-5f);
    CHECK_NEAR(probing.markAt, glm::vec3(12.0f, 0.0f, 0.0f), 1e-5f);
    CHECK_NEAR(probing.markTurn, scene.get<Transform>(base).rotation, 1e-5f);
    CHECK(probing.nowhereAt == glm::vec3(0.0f));
    // Headless, there is no pointer.
    CHECK(!probing.pointed);

    CHECK(probing.struck == other);
    CHECK(probing.near == std::vector<EntityId>{other});
    CHECK(gun.struck == other);
    CHECK(gun.near == std::vector<EntityId>{other});

    const glm::vec3 blinkerAt = glm::vec3(HierarchyOperations::computeWorldMatrix(scene, blinker)[3]);
    CHECK_NEAR(blinkerAt, blinking.to.position, 1e-5f);
    CHECK_NEAR(positionOf(scene, crate), blinking.to.position, 1e-5f);
}

TEST("a second behavior under a name registered already is refused, the first kept") {
    BehaviorRegistry::clear();
    CHECK(BehaviorRegistry::add("Twin", [] { return std::make_unique<Courier>(); }));
    CHECK(!BehaviorRegistry::add("Twin", [] { return std::make_unique<NeverCarried>(); }));
    CHECK(dynamic_cast<Courier*>(BehaviorRegistry::create("Twin").get()) != nullptr);
    CHECK(countInLog("Two behaviors are named 'Twin'") == 1);
}
