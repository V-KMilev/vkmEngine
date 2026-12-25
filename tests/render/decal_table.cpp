// The decal table: a scene's decals kept between frames, each record redone only when what it is made from changes, in the order the decals were added, and what a reader takes to bring its copy up to date.

#include <cstdint>
#include <cstring>
#include <vector>

#include "vkm_platform/threading/thread_pool.h"

#include "core/frame/hidden_set.h"
#include "ecs/component/effect/decal.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "resource/resource_manager.h"
#include "system/hierarchy/hierarchy_system.h"
#include "system/render/decal_table.h"
#include "system/render/render_limits.h"

#include "harness/check.h"
#include "harness/scratch.h"
#include "harness/workers.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

struct Table {
    World          frame;
    DecalTable     table;
    MaterialHandle paint;

    Table() { paint = frame.resources.add(MaterialAsset{}, "test:paint"); }

    // A decal at @p at, told apart by @p red in its color.
    EntityId decal(float red, const glm::vec3& at = glm::vec3(0.0f)) {
        const EntityId id = frame.scene.createEntity();
        Transform pose;
        pose.position = at;
        frame.scene.add(id, pose);
        Decal made;
        made.material = paint;
        made.color    = glm::vec3(red, 0.0f, 0.0f);
        frame.scene.add(id, made);
        return id;
    }

    DecalSet update(const HiddenSet* hidden = nullptr) {
        table.update(frame.scene, hidden);
        return table.set();
    }
};

// The reds of the records, a gap as -1.
std::vector<float> redsOf(const DecalSet& set) {
    std::vector<float> reds;
    for (const DecalData& record : *set.records) reds.push_back(record.landsOn == 0 ? -1.0f : record.tint.x);
    return reds;
}

} // namespace

TEST("a decal that lies still is not written again, and one changed is the one range a reader takes") {
    Table t;
    t.decal(0.1f);
    const EntityId second = t.decal(0.2f);
    t.decal(0.3f);
    const DecalSet first = t.update();
    REQUIRE(first.records);
    CHECK(first.version == 1u);
    CHECK(first.changedFirst == 0u);
    CHECK(first.changedEnd == 3u);
    CHECK(first.laying == 3u);

    CHECK(t.update().version == 1u);

    t.frame.scene.get<Decal>(second).strength = 0.5f;
    const DecalSet changed = t.update();
    CHECK(changed.version == 2u);
    CHECK(changed.changedFirst == 1u);
    CHECK(changed.changedEnd == 2u);
    CHECK((*changed.records)[1].tint.w == 0.5f);
    CHECK(changed.source == first.source);
}

TEST("a parent moved places its child's decal again") {
    Table t;
    HierarchySystem hierarchy;
    const EntityId parent = t.frame.scene.createEntity();
    t.frame.scene.add(parent, Transform{});
    const EntityId child = t.decal(0.5f, {0.0f, 0.0f, 1.0f});
    HierarchyOperations::setParent(t.frame.scene, child, parent);
    hierarchy.update(t.frame);
    const DecalSet before = t.update();
    const glm::vec4 was   = (*before.records)[0].toBox[0];

    t.frame.scene.get<Transform>(parent).position.x = 4.0f;
    hierarchy.update(t.frame);
    const DecalSet after = t.update();
    CHECK(after.version == before.version + 1);
    CHECK((*after.records)[0].toBox[0] != was);
    CHECK(after.bounds.max.x >= 4.5f);
}

TEST("decals keep the order they were added in: one removed leaves a gap, a new one goes last, and packing keeps the order") {
    Table t;
    std::vector<EntityId> ids;
    for (const float red : {0.1f, 0.2f, 0.3f, 0.4f, 0.5f}) ids.push_back(t.decal(red));
    t.update();

    t.frame.scene.destroyEntity(ids[1]);
    const EntityId sixth  = t.decal(0.6f);
    const DecalSet gapped = t.update();
    CHECK(redsOf(gapped) == std::vector<float>{0.1f, -1.0f, 0.3f, 0.4f, 0.5f, 0.6f});
    CHECK(gapped.laying == 5u);
    CHECK(gapped.changedFirst == 1u);
    CHECK(gapped.changedEnd == 6u);

    // Gaps past the entries left: packed.
    for (const size_t i : {0u, 2u, 3u}) t.frame.scene.destroyEntity(ids[i]);
    const DecalSet packed = t.update();
    CHECK(redsOf(packed) == std::vector<float>{0.5f, 0.6f});
    CHECK(packed.changedFirst == 0u);
    CHECK(packed.changedEnd == 2u);

    t.frame.scene.get<Decal>(sixth).strength = 0.5f;
    const DecalSet moved = t.update();
    CHECK(moved.changedFirst == 1u);
    CHECK(moved.changedEnd == 2u);
}

TEST("a hidden decal is a gap that keeps its place, and lays again once shown") {
    Table t;
    t.decal(0.1f);
    const EntityId hidden = t.decal(0.2f);
    t.decal(0.3f);
    HiddenSet set;
    set.fill(t.frame.scene, {});
    t.update(&set);

    t.frame.scene.add(hidden, Hidden{});
    set.fill(t.frame.scene, {});
    const DecalSet gone = t.update(&set);
    CHECK(redsOf(gone) == std::vector<float>{0.1f, -1.0f, 0.3f});
    CHECK(gone.laying == 2u);

    t.frame.scene.remove<Hidden>(hidden);
    set.fill(t.frame.scene, {});
    const DecalSet back = t.update(&set);
    CHECK(redsOf(back) == std::vector<float>{0.1f, 0.2f, 0.3f});
    CHECK(back.changedFirst == 1u);
    CHECK(back.changedEnd == 2u);
}

TEST("a material's place is free once no decal lays it, and the next material takes it") {
    Table t;
    const MaterialHandle other = t.frame.resources.add(MaterialAsset{}, "test:other");
    const MaterialHandle third = t.frame.resources.add(MaterialAsset{}, "test:third");
    const EntityId first  = t.decal(0.1f);
    const EntityId second = t.decal(0.2f);
    t.frame.scene.get<Decal>(second).material = other;
    const DecalSet both = t.update();
    REQUIRE(both.materials);
    CHECK(both.materials->size() == 2u);
    CHECK((*both.records)[1].material == 1u);

    t.frame.scene.destroyEntity(first);
    const DecalSet freed = t.update();
    CHECK(!(*freed.materials)[0]);
    CHECK((*freed.materials)[1] == other);

    const EntityId fresh = t.decal(0.3f);
    t.frame.scene.get<Decal>(fresh).material = third;
    const DecalSet taken = t.update();
    CHECK(taken.materials->size() == 2u);
    CHECK((*taken.materials)[0] == third);
    CHECK(taken.records->back().material == 0u);
}

TEST("an entity's slot used again is a new decal: the old one's place is a gap, the new one goes last") {
    Table t;
    const EntityId old = t.decal(0.1f);
    t.decal(0.2f);
    t.update();

    t.frame.scene.destroyEntity(old);
    const EntityId reused = t.frame.scene.createEntityAt(old.slot());
    REQUIRE(reused);
    REQUIRE(reused != old);
    Transform pose;
    t.frame.scene.add(reused, pose);
    Decal made;
    made.material = t.paint;
    made.color    = glm::vec3(0.3f, 0.0f, 0.0f);
    t.frame.scene.add(reused, made);
    const DecalSet set = t.update();
    CHECK(redsOf(set) == std::vector<float>{-1.0f, 0.2f, 0.3f});
}

TEST("a new world in the scene, or another scene, starts the table empty under a new source") {
    Table t;
    t.decal(0.1f);
    t.decal(0.2f);
    const DecalSet first = t.update();

    t.frame.scene.clear();
    t.decal(0.3f);
    const DecalSet cleared = t.update();
    CHECK(cleared.source != first.source);
    CHECK(redsOf(cleared) == std::vector<float>{0.3f});

    Scene elsewhere;
    const EntityId id = elsewhere.createEntity();
    elsewhere.add(id, Transform{});
    Decal made;
    made.material = t.paint;
    made.color    = glm::vec3(0.4f, 0.0f, 0.0f);
    elsewhere.add(id, made);
    t.table.update(elsewhere, nullptr);
    const DecalSet moved = t.table.set();
    CHECK(moved.source != cleared.source);
    CHECK(redsOf(moved) == std::vector<float>{0.4f});
}

TEST("past MAX_DECALS a reader draws the newest, and the log says once that the oldest are not") {
    Table t;
    constexpr uint32_t PAST = 5;
    for (uint32_t i = 0; i < Config::MAX_DECALS + PAST; ++i) t.decal(0.5f);
    const DecalSet set = t.update();
    CHECK(set.records->size() == Config::MAX_DECALS + PAST);
    CHECK(set.first == PAST);
    CHECK(set.drawn() == Config::MAX_DECALS);
    t.decal(0.5f);
    t.update();
    CHECK(countInLog("the oldest are no longer drawn") == 1);
}

TEST("the table is the same, frame by frame, with the pool's workers busy as with them free, and lying still allocates nothing") {
    constexpr int DECALS = 20000;
    constexpr int FRAMES = 6;
    Table alone;
    Table shared;
    std::vector<EntityId> made[2];
    for (int i = 0; i < DECALS; ++i) {
        const auto at = glm::vec3(static_cast<float>(i % 100), 0.0f, static_cast<float>(i / 100));
        made[0].push_back(alone.decal(0.001f * static_cast<float>(i % 997), at));
        made[1].push_back(shared.decal(0.001f * static_cast<float>(i % 997), at));
    }
    for (int frame = 0; frame < FRAMES; ++frame) {
        // Each frame some move, some go and some come, alike in both.
        for (int side = 0; side < 2; ++side) {
            Table& t = side == 0 ? alone : shared;
            for (int i = frame; i < DECALS; i += 37) {
                const EntityId id = made[side][static_cast<size_t>(i)];
                if (t.frame.scene.isAlive(id)) t.frame.scene.get<Transform>(id).position.y += 1.0f;
            }
            if (frame % 2 == 1) t.frame.scene.destroyEntity(made[side][static_cast<size_t>(frame * 101)]);
            t.decal(0.9f, glm::vec3(static_cast<float>(frame)));
        }
        DecalSet a;
        {
            const HeldWorkers held;
            a = alone.update();
        }
        const DecalSet b = shared.update();
        REQUIRE(a.records->size() == b.records->size());
        CHECK(std::memcmp(a.records->data(), b.records->data(), a.records->size() * sizeof(DecalData)) == 0);
        CHECK(*a.materials == *b.materials);
        CHECK(a.version == b.version);
        CHECK(a.changedFirst == b.changedFirst);
        CHECK(a.changedEnd == b.changedEnd);
        CHECK(a.laying == b.laying);
    }

    shared.update();
    const uint64_t before = allocations();
    shared.update();
    CHECK(allocations() - before == 0);
}
