// The decal table: a scene's decals kept between frames, each record redone only when what it is made from changes, in the order the decals were added, and what a reader takes to bring its copy up to date.

#include <cstdint>
#include <cstring>
#include <vector>

#include "vkm_platform/threading/thread_pool.h"

#include "core/frame/hidden_set.h"
#include "ecs/component/effect/decal.h"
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

    // Lays a decal at @p at on @p id, told apart by @p red in its color.
    void lay(Scene& scene, EntityId id, float red, const glm::vec3& at = glm::vec3(0.0f)) const {
        Transform pose;
        pose.position = at;
        scene.add(id, pose);
        Decal made;
        made.material = paint;
        made.color    = glm::vec3(red, 0.0f, 0.0f);
        scene.add(id, made);
    }

    EntityId decal(float red, const glm::vec3& at = glm::vec3(0.0f)) {
        const EntityId id = frame.scene.createEntity();
        lay(frame.scene, id, red, at);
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

TEST("a decal keeps its place in the table while others come, change and go, and a reader takes only the range that changed") {
    Table t;
    Scene& scene = t.frame.scene;
    HierarchySystem hierarchy;
    const MaterialHandle other = t.frame.resources.add(MaterialAsset{}, "test:other");
    const MaterialHandle third = t.frame.resources.add(MaterialAsset{}, "test:third");
    std::vector<EntityId> ids;
    for (const float red : {0.1f, 0.2f, 0.3f, 0.4f, 0.5f}) ids.push_back(t.decal(red));
    const EntityId parent = scene.createEntity();
    scene.add(parent, Transform{});
    HierarchyOperations::setParent(scene, ids[2], parent);
    hierarchy.update(t.frame);

    const DecalSet first = t.update();
    REQUIRE(first.records);
    CHECK(first.version == 1u);
    CHECK(first.changedFirst == 0u);
    CHECK(first.changedEnd == 5u);
    CHECK(first.laying == 5u);
    const glm::vec4 was = (*first.records)[2].toBox[0];
    CHECK(t.update().version == 1u);

    scene.get<Transform>(parent).position.x = 4.0f;
    hierarchy.update(t.frame);
    const DecalSet moved = t.update();
    CHECK(moved.version == 2u);
    CHECK(moved.changedFirst == 2u);
    CHECK(moved.changedEnd == 3u);
    CHECK((*moved.records)[2].toBox[0] != was);
    CHECK(moved.bounds.max.x >= 4.5f);

    // One removed leaves a gap, and a new one goes last.
    scene.destroyEntity(ids[1]);
    const EntityId sixth = t.decal(0.6f);
    scene.get<Decal>(sixth).material = other;
    const DecalSet gapped = t.update();
    CHECK(redsOf(gapped) == std::vector<float>{0.1f, -1.0f, 0.3f, 0.4f, 0.5f, 0.6f});
    CHECK(gapped.laying == 5u);
    CHECK(gapped.changedFirst == 1u);
    CHECK(gapped.changedEnd == 6u);
    CHECK(gapped.materials->size() == 2u);
    CHECK(gapped.records->back().material == 1u);

    // Gaps past the entries left: packed, in the order they had.
    for (const size_t i : {0u, 2u, 3u}) scene.destroyEntity(ids[i]);
    const DecalSet packed = t.update();
    CHECK(redsOf(packed) == std::vector<float>{0.5f, 0.6f});
    CHECK(packed.changedFirst == 0u);
    CHECK(packed.changedEnd == 2u);

    scene.get<Decal>(sixth).strength = 0.5f;
    const DecalSet faded = t.update();
    CHECK(faded.version == packed.version + 1);
    CHECK(faded.changedFirst == 1u);
    CHECK(faded.changedEnd == 2u);
    CHECK((*faded.records)[1].tint.w == 0.5f);
    CHECK(faded.source == first.source);

    // An entity's slot used again is a new decal, not the old one changed.
    scene.destroyEntity(ids[4]);
    const EntityId reused = scene.createEntityAt(ids[4].slot());
    REQUIRE(reused);
    REQUIRE(reused != ids[4]);
    t.lay(scene, reused, 0.3f);
    CHECK(redsOf(t.update()) == std::vector<float>{-1.0f, 0.6f, 0.3f});

    // A material's place is free once no decal lays it, and the next material takes it.
    scene.destroyEntity(reused);
    const DecalSet freed = t.update();
    CHECK(!(*freed.materials)[0]);
    CHECK((*freed.materials)[1] == other);
    scene.get<Decal>(t.decal(0.7f)).material = third;
    const DecalSet taken = t.update();
    CHECK(taken.materials->size() == 2u);
    CHECK((*taken.materials)[0] == third);
    CHECK(taken.records->back().material == 0u);

    // A new world in the scene, or another scene, starts the table empty.
    scene.clear();
    t.decal(0.8f);
    const DecalSet cleared = t.update();
    CHECK(cleared.source != first.source);
    CHECK(redsOf(cleared) == std::vector<float>{0.8f});
    Scene elsewhere;
    t.lay(elsewhere, elsewhere.createEntity(), 0.9f);
    t.table.update(elsewhere, nullptr);
    CHECK(t.table.set().source != cleared.source);
    CHECK(redsOf(t.table.set()) == std::vector<float>{0.9f});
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
