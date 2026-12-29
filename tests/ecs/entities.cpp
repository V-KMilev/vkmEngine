// Entities and components as a game uses them.

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "vkm_log/assert.h"

#include "ecs/scene.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/name.h"
#include "ecs/hierarchy_operations.h"

#include "harness/check.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

struct Health {
    int hp = 100;
};

struct Poisoned {
    float perSecond = 1.0f;
};

struct Shield {};

class Watcher : public ISceneObserver {
    public:
        Watcher()  = default;
        ~Watcher() override = default;

        Watcher(const Watcher& other) = delete;
        Watcher& operator=(const Watcher& other) = delete;

        Watcher(Watcher && other) = delete;
        Watcher& operator=(Watcher && other) = delete;

    public:
        void onEntityDestroyed(EntityId) override { ++m_heard; }

        int heard() const { return m_heard; }

    private:
        int m_heard = 0;
};

} // namespace

TEST("any plain struct is a component, added, found and removed with no registration") {
    Scene scene;
    const EntityId hero = scene.createEntity();
    const EntityId foe  = scene.createEntity();
    scene.add(hero, Health{80});
    scene.add(foe, Health{20});
    scene.add(foe, Poisoned{3.0f});

    CHECK(scene.has<Health>(hero));
    CHECK(!scene.has<Poisoned>(hero));
    CHECK(scene.get<Health>(hero).hp == 80);
    CHECK(scene.tryGet<Poisoned>(foe)->perSecond == 3.0f);
    CHECK(scene.tryGet<Shield>(hero) == nullptr);
    CHECK(scene.count<Health>() == 2u);

    scene.get<Health>(foe).hp -= 5;
    CHECK(scene.get<Health>(foe).hp == 15);

    scene.remove<Health>(hero);
    CHECK(!scene.has<Health>(hero));
    CHECK(scene.tryGet<Health>(hero) == nullptr);
    CHECK(scene.count<Health>() == 1u);
    CHECK(scene.get<Health>(foe).hp == 15);
    scene.getOrAdd<Health>(hero).hp = 5;
    CHECK(scene.get<Health>(hero).hp == 5);
}

TEST("a destroyed entity's handle and its free slot name nothing, and the next entity in the slot is not it") {
    Scene scene;
    const EntityId first = scene.createEntity();
    scene.add(first, Health{1});
    scene.add(first, Shield{});
    scene.destroyEntity(first);

    CHECK(!scene.isAlive(first));
    CHECK(scene.tryGet<Health>(first) == nullptr);
    CHECK(!scene.has<Shield>(first));
    CHECK(scene.entityCount() == 0u);
    CHECK(!scene.liveAt(first.slot()));
    CHECK(!scene.liveAt(0));
    CHECK(!scene.liveAt(1000));

    const EntityId next = scene.createEntity();
    CHECK(next.slot() == first.slot());
    CHECK(next != first);
    CHECK(scene.liveAt(first.slot()) == next);
    CHECK(scene.isAlive(next));
    CHECK(!scene.isAlive(first));
    CHECK(!scene.has<Health>(next));
    CHECK(!scene.has<Shield>(next));
    CHECK(scene.count<Health>() == 0u);

    CHECK(!EntityId{});
    CHECK(!scene.isAlive(EntityId{}));
}

TEST("a change asked of a dead entity touches no other: it stops at an assert, or is refused where asserts are out") {
    // Whether the program stopped, or the entity now in the dead one's slot is as it was.
    const auto harmless = [](auto change) {
        const auto changed = [&] {
            Scene scene;
            const EntityId gone = scene.createEntity();
            scene.destroyEntity(gone);
            const EntityId next = scene.createEntity();
            scene.add(next, Health{20});
            change(scene, gone, next);
            const Health* health = scene.tryGet<Health>(next);
            return next.slot() == gone.slot() && health && health->hp == 20 && scene.count<Health>() == 1u && !scene.has<Hierarchy>(next);
        };
        return Vkm::Log::ASSERTS ? inChild([&] { changed(); }) == Ended::Stopped : changed();
    };
    CHECK(harmless([](Scene& scene, EntityId gone, EntityId) { scene.add(gone, Health{80}).hp = 5; }));
    CHECK(harmless([](Scene& scene, EntityId, EntityId) { scene.add(EntityId{}, Health{80}).hp = 5; }));
    CHECK(harmless([](Scene& scene, EntityId gone, EntityId) { scene.remove<Health>(gone); }));
    CHECK(harmless([](Scene& scene, EntityId gone, EntityId) { scene.destroyEntity(gone); }));
    CHECK(harmless([](Scene& scene, EntityId gone, EntityId next) { HierarchyOperations::setParent(scene, gone, next); }));
    CHECK(harmless([](Scene& scene, EntityId gone, EntityId next) { HierarchyOperations::setParent(scene, next, gone); }));
    if (!Vkm::Log::ASSERTS) {
        CHECK(countInLog("gets no component") == 2);
        CHECK(countInLog("is dead") == 6);
    }
}

TEST("forEach visits every entity that holds every type asked, once, and no other") {
    Scene scene;
    std::vector<EntityId> made;
    for (int i = 0; i < 40; ++i) {
        const EntityId id = scene.createEntity();
        made.push_back(id);
        if (i % 2 == 0) scene.add(id, Health{i});
        if (i % 3 == 0) scene.add(id, Poisoned{static_cast<float>(i)});
        if (i % 4 == 0) scene.add(id, Shield{});
    }
    // Removals change the order of a walk, but not what it finds.
    for (const int gone : {0, 6, 13, 22}) scene.destroyEntity(made[gone]);
    scene.remove<Health>(made[30]);

    const auto holding = [&](int every) {
        std::map<uint32_t, int> slots;
        for (int i = 0; i < 40; ++i) {
            const bool gone = i == 0 || i == 6 || i == 13 || i == 22 || i == 30;
            if (!gone && i % every == 0) slots[made[i].slot()] = 1;
        }
        return slots;
    };
    std::map<uint32_t, int> visits;
    scene.forEach<Health, Poisoned>([&](EntityId id, Health& health, Poisoned& poison) {
        ++visits[id.slot()];
        CHECK(health.hp == static_cast<int>(poison.perSecond));
    });
    CHECK(visits == holding(6));
    visits.clear();
    scene.forEach<Health, Poisoned, Shield>(
        [&](EntityId id, Health&, Poisoned&, Shield&) { ++visits[id.slot()]; }
    );
    CHECK(visits == holding(12));

    int healthy = 0;
    scene.forEach<Health>([&](EntityId, Health&) { ++healthy; });
    CHECK(healthy == static_cast<int>(scene.count<Health>()));
}

TEST("a walk that removes or adds the type it walks stops at an assert, not past an element") {
    // Only a build with asserts stops at this mistake.
    if (!Vkm::Log::ASSERTS) skip("asserts do not run in this build");
    const auto walkChanging = [](bool adding) {
        Scene scene;
        for (int i = 0; i < 4; ++i) scene.add(scene.createEntity(), Health{i});
        scene.forEach<Health>([&](EntityId id, Health&) {
            if (adding && scene.count<Health>() < 8) scene.add(scene.createEntity(), Health{});
            else        scene.remove<Health>(id);
        });
    };
    CHECK(inChild([&] { walkChanging(false); }) == Ended::Stopped);
    CHECK(inChild([&] { walkChanging(true); }) == Ended::Stopped);
}

TEST("a tie is broken by the lowest slot, however the entities were made and removed") {
    Scene scene;
    std::vector<EntityId> made;
    for (int i = 0; i < 8; ++i) made.push_back(scene.createEntity());
    // From the highest slot down, so the storage order is the reverse of the slot order.
    for (int i = 7; i >= 2; --i) scene.add(made[i], Health{i});
    scene.remove<Health>(made[4]);

    const auto lowestHealthy = [&](int above) {
        return findLowestSlot<Health>(scene, [&](EntityId, const Health& h) { return h.hp > above; });
    };
    CHECK(lowestHealthy(0) == made[2]);
    CHECK(lowestHealthy(3) == made[5]);
    CHECK(!lowestHealthy(10));
    CHECK(findLowestSlot<Health>(scene, [&](EntityId id, const Health&) { return id != made[2]; }) == made[3]);

    scene.add(made[0], Health{9});
    CHECK(lowestHealthy(0) == made[0]);
}

TEST("a cleared or swapped scene keeps its observers, and its state goes with the clear or the swap") {
    Watcher watcher;
    Scene scene;
    scene.addObserver(&watcher);
    scene.reserveSlotsBelow(10);
    scene.createEntity();
    CHECK(!scene.findState<Health>());
    scene.state<Health>().hp = 7;
    REQUIRE(scene.findState<Health>());
    CHECK(scene.findState<Health>()->hp == 7);
    CHECK(!scene.findState<Shield>());
    scene.clear();
    CHECK(!scene.findState<Health>());
    CHECK(scene.slotFloor() == 10u);
    CHECK(scene.createEntity().slot() >= 10u);

    scene.state<Health>().hp = 7;
    Scene other;
    scene.swap(other);
    CHECK(!scene.findState<Health>());
    CHECK(other.state<Health>().hp == 7);
    scene.destroyEntity(scene.createEntity());
    other.destroyEntity(other.createEntity());
    CHECK(watcher.heard() == 1);
    scene.removeObserver(&watcher);
}

TEST("a destroyed entity revived comes back under its own id, and no other entity is ever given that id") {
    Scene scene;
    const EntityId first = scene.createEntity();
    scene.destroyEntity(first);
    const EntityId second = scene.createEntity();
    REQUIRE(second.slot() == first.slot());
    scene.destroyEntity(second);

    // In the order of an undo: the entity that was destroyed last comes first.
    REQUIRE(scene.revive(second));
    CHECK(scene.isAlive(second));
    CHECK(!scene.revive(first));
    scene.destroyEntity(second);
    REQUIRE(scene.revive(first));
    CHECK(scene.isAlive(first));
    CHECK(!scene.isAlive(second));
    scene.add(first, Health{3});
    CHECK(scene.get<Health>(first).hp == 3);

    // A slot gives out each id once.
    scene.destroyEntity(first);
    const EntityId third = scene.createEntity();
    CHECK(third.slot() == first.slot());
    CHECK(third != first);
    CHECK(third != second);
}

TEST("a shelved entity and its children come back whatever was made since, and a plain destroy or clear() frees their slots again") {
    Scene scene;
    // The highest first, so that the slots below it were free before their entities took them.
    scene.createEntityAt(3);
    const EntityId hero  = scene.createEntityAt(1);
    const EntityId sword = scene.createEntityAt(2);
    HierarchyOperations::setParent(scene, sword, hero);
    scene.add(hero, Health{80});
    scene.shelve(hero);
    CHECK(!scene.isAlive(hero));
    CHECK(!scene.isAlive(sword));
    for (int made = 0; made < 3; ++made) CHECK(scene.createEntity().slot() > 3u);

    REQUIRE(scene.revive(hero));
    REQUIRE(scene.revive(sword));
    CHECK(!scene.has<Health>(hero));
    scene.destroyEntity(hero);
    CHECK(scene.createEntity().slot() == hero.slot());

    scene.shelve(sword);
    scene.clear();
    CHECK(scene.createEntity().slot() == hero.slot());
    CHECK(scene.createEntity().slot() == sword.slot());
}

TEST("a scene copied holds every entity under its id and a copy of every component, and its own states") {
    Scene scene;
    scene.destroyEntity(scene.createEntity());
    const EntityId hero  = scene.createEntity();
    const EntityId crate = scene.createEntity();
    const EntityId freed = scene.createEntity();
    scene.destroyEntity(freed);
    scene.add(hero, Health{40});
    scene.add(hero, Shield{});
    scene.add(crate, Health{5});
    scene.add(crate, Poisoned{2.0f});
    scene.state<Health>().hp = 9;
    REQUIRE(hero.generation() > 0);

    Scene copy;
    copy.copyFrom(scene);
    CHECK(copy.isAlive(hero));
    CHECK(copy.isAlive(crate));
    CHECK(!copy.isAlive(freed));
    CHECK(copy.entityCount() == 2u);
    CHECK(copy.get<Health>(hero).hp == 40);
    CHECK(copy.has<Shield>(hero));
    CHECK(copy.get<Poisoned>(crate).perSecond == 2.0f);
    CHECK(!copy.findState<Health>());

    // The copy's free slot does not give out an old id again either.
    scene.get<Health>(hero).hp = 1;
    CHECK(copy.get<Health>(hero).hp == 40);
    const EntityId next = copy.createEntity();
    CHECK(next.slot() == freed.slot());
    CHECK(next != freed);
    CHECK(!scene.isAlive(next));
}

TEST("a name longer than a Name holds is cut after its last whole character, and says so") {
    // A Name holds 63 bytes, so the cut would fall inside the three-byte character.
    const std::string text = std::string(62, 'a') + "\xE2\x82\xAC" + "tail";
    CHECK(std::string(makeName(text.c_str()).value) == std::string(62, 'a'));
    CHECK(countInLog("longer than") == 1);

    CHECK(std::string(makeName("Gate").value) == "Gate");
    CHECK(countInLog("longer than") == 1);
}
