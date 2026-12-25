// What gameplay asks of the world without moving it.

#include <cmath>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

#include <glm/gtc/constants.hpp>

#include "ecs/scene.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "system/physics/query.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace Physics = Vkm::Physics;

TEST("a ray finds the nearest body it strikes, where and facing which way") {
    World frame;
    Scene& scene = frame.scene;
    // In the lower slot, so the query sees it first.
    addBody(scene, {9.0f, 0.0f, 0.0f}, box(glm::vec3(0.5f)), Physics::Motion::Static);
    const EntityId near = addBody(scene, {5.0f, 0.0f, 0.0f}, box(glm::vec3(0.5f)), Physics::Motion::Static);

    const std::optional<RayHit> hit = raycast(scene, {0.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}, 100.0f);
    REQUIRE(hit);
    CHECK(hit->entity == near);
    CHECK_NEAR(hit->distance, 4.5f, 1e-4f);
    CHECK_NEAR(hit->point, glm::vec3(4.5f, 0.0f, 0.0f), 1e-4f);
    CHECK_NEAR(hit->normal, glm::vec3(-1.0f, 0.0f, 0.0f), 1e-4f);

    CHECK(!raycast(scene, {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, 4.4f));
    CHECK(!raycast(scene, {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, 0.0f));
}

TEST("a ray's direction may be any length a float can normalize, and one it cannot finds nothing") {
    World frame;
    Scene& scene = frame.scene;
    const EntityId wall = addBody(scene, {5.0f, 0.0f, 0.0f}, box(glm::vec3(0.5f)), Physics::Motion::Static);

    // Its square is the smallest normal float. A particle can travel that little in a frame.
    const float shortest = std::sqrt(std::numeric_limits<float>::min());
    for (const float length : {1e-4f, 1e-12f, shortest}) {
        const std::optional<RayHit> hit = raycast(scene, {0.0f, 0.0f, 0.0f}, {length, 0.0f, 0.0f}, 100.0f);
        REQUIRE(hit);
        CHECK(hit->entity == wall);
        CHECK_NEAR(hit->distance, 4.5f, 1e-4f);
    }
    CHECK(!raycast(scene, {0.0f, 0.0f, 0.0f}, glm::vec3(0.0f), 100.0f));
    CHECK(!raycast(scene, {0.0f, 0.0f, 0.0f}, {shortest / 4.0f, 0.0f, 0.0f}, 100.0f));
    CHECK(!raycast(scene, {0.0f, 0.0f, 0.0f}, {std::numeric_limits<float>::infinity(), 0.0f, 0.0f}, 100.0f));
    CHECK(!raycast(scene, {0.0f, 0.0f, 0.0f}, {std::nanf(""), 0.0f, 0.0f}, 100.0f));
}

TEST("a ray's filter decides what it sees: the caster, triggers, static or dynamic, layers") {
    World frame;
    Scene& scene = frame.scene;
    const EntityId self    = addBody(scene, {0.0f, 0.0f, 0.0f}, capsule(0.5f, 0.5f));
    const EntityId trigger = addBody(
        scene,
        {2.0f, 0.0f, 0.0f},
        box(glm::vec3(0.2f)),
        Physics::Motion::Static
    );
    scene.get<Collider>(trigger).isTrigger = true;
    const EntityId moving  = addBody(scene, {4.0f, 0.0f, 0.0f}, box(glm::vec3(0.2f)));
    const EntityId layered = addBody(
        scene,
        {6.0f, 0.0f, 0.0f},
        box(glm::vec3(0.2f)),
        Physics::Motion::Static
    );
    frame.scene.get<Rigidbody>(layered).layer = 1 << 5;
    const EntityId wall = addBody(scene, {8.0f, 0.0f, 0.0f}, box(glm::vec3(0.2f)), Physics::Motion::Static);
    const EntityId bare = scene.createEntity();
    Transform at;
    at.position = {1.0f, 0.0f, 0.0f};
    scene.add(bare, at);
    scene.add(bare, Collider{});

    auto first = [&](const QueryFilter& filter) {
        const std::optional<RayHit> hit = raycast(scene, glm::vec3(0.0f), {1.0f, 0.0f, 0.0f}, 50.0f, filter);
        return hit ? hit->entity : EntityId{};
    };
    QueryFilter filter;
    CHECK(first(filter) == self);  // Hit from inside, at distance zero.
    filter.ignore = self;
    CHECK(first(filter) == moving);
    filter.hitTriggers = true;
    CHECK(first(filter) == trigger);
    filter.hitTriggers = false;
    filter.hitDynamic  = false;
    CHECK(first(filter) == layered);
    filter.layerMask = ~(1 << 5);
    CHECK(first(filter) == wall);
    filter.hitStatic = false;
    CHECK(!first(filter));
    (void)bare;
}

TEST("a ray from inside a body hits it at distance zero, and ties go to the lower slot") {
    World frame;
    Scene& scene = frame.scene;
    const EntityId around = addBody(scene, {0.0f, 0.0f, 0.0f}, box(glm::vec3(1.0f)), Physics::Motion::Static);
    // Three twins, the lowest slot met second, so neither the first nor the last met wins by the order alone.
    const EntityId spare  = scene.createEntity();
    const EntityId middle = addBody(scene, {0.0f, 5.0f, 0.0f}, box(glm::vec3(0.5f)), Physics::Motion::Static);
    scene.destroyEntity(spare);
    const EntityId lowest = addBody(scene, {0.0f, 5.0f, 0.0f}, box(glm::vec3(0.5f)), Physics::Motion::Static);
    const EntityId last   = addBody(scene, {0.0f, 5.0f, 0.0f}, box(glm::vec3(0.5f)), Physics::Motion::Static);
    REQUIRE(lowest.slot() < middle.slot());
    REQUIRE(middle.slot() < last.slot());

    const std::optional<RayHit> inside = raycast(scene, {0.2f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 10.0f);
    REQUIRE(inside);
    CHECK(inside->entity == around);
    CHECK(inside->distance == 0.0f);

    QueryFilter past;
    past.ignore = around;
    const std::optional<RayHit> tied = raycast(scene, {0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 10.0f, past);
    REQUIRE(tied);
    CHECK(tied->entity == lowest);
}

TEST("a swept sphere stops at its first touch") {
    World frame;
    Scene& scene = frame.scene;
    const EntityId wall = addBody(
        scene,
        {5.0f, 0.0f, 0.0f},
        box({0.5f, 2.0f, 2.0f}),
        Physics::Motion::Static
    );
    // Off the ray's line but within the sphere's reach.
    const EntityId post = addBody(scene, {3.0f, 0.7f, 0.0f}, box(glm::vec3(0.2f)), Physics::Motion::Static);

    const glm::vec3 origin(0.0f, 0.0f, 0.0f);
    const glm::vec3 along(1.0f, 0.0f, 0.0f);
    const std::optional<RayHit> first = spherecast(scene, origin, 0.6f, along, 20.0f);
    REQUIRE(first);
    CHECK(first->entity == post);

    scene.destroyEntity(post);
    const std::optional<RayHit> hit = spherecast(scene, origin, 0.6f, along, 20.0f);
    REQUIRE(hit);
    CHECK(hit->entity == wall);
    CHECK_NEAR(hit->distance, 3.9f, 1e-3f);
    CHECK_NEAR(hit->normal, glm::vec3(-1.0f, 0.0f, 0.0f), 1e-3f);
    CHECK(!spherecast(scene, origin, 0.6f, along, 3.8f));
}

TEST("an overlap finds each body it reaches once, lowest slot first") {
    World frame;
    Scene& scene = frame.scene;
    // The lowest slot is met second, so only the sort puts it first.
    const EntityId spare  = scene.createEntity();
    const EntityId middle = addBody(scene, {1.0f, 0.0f, 0.0f}, box(glm::vec3(0.3f)));
    scene.destroyEntity(spare);
    const EntityId lowest = addBody(scene, {0.0f, 0.0f, 0.0f}, box(glm::vec3(0.3f)));
    const EntityId last   = addBody(scene, {2.0f, 0.0f, 0.0f}, box(glm::vec3(0.3f)));
    addBody(scene, {6.0f, 0.0f, 0.0f}, box(glm::vec3(0.3f)));
    scene.get<Collider>(middle).parts.push_back(box(glm::vec3(0.1f), {0.0f, 0.2f, 0.0f}));
    REQUIRE(lowest.slot() < middle.slot());
    REQUIRE(middle.slot() < last.slot());

    std::vector<EntityId> found;
    overlapSphere(scene, {1.0f, 0.0f, 0.0f}, 1.5f, found);
    CHECK(found == std::vector<EntityId>{lowest, middle, last});
    overlapSphere(scene, {1.0f, 0.0f, 0.0f}, 0.0f, found);
    CHECK(found.empty());
}

TEST("many rays at one moment through QueryParts answer as raycast does") {
    World frame;
    Scene& scene = frame.scene;
    for (int i = 0; i < 40; ++i) {
        const glm::vec3 at(std::sin(i * 2.1f) * 6.0f, std::cos(i * 1.3f) * 3.0f, std::sin(i * 0.7f) * 6.0f);
        const EntityId body = addBody(
            scene,
            at,
            i % 2 ? box(glm::vec3(0.4f, 0.6f, 0.3f)) : capsule(0.3f, 0.4f),
            Physics::Motion::Static,
            glm::angleAxis(i * 0.5f, glm::normalize(glm::vec3(0.3f, 1.0f, i % 4)))
        );
        if (i % 3 == 0) scene.get<Collider>(body).parts.push_back(box(glm::vec3(0.3f), {0.0f, 0.9f, 0.0f}));
    }
    QueryParts parts;
    parts.gather(scene, QueryFilter{}, Math::AABB{glm::vec3(-20.0f), glm::vec3(20.0f)});

    int hits = 0;
    for (int i = 0; i < 200; ++i) {
        const glm::vec3 origin(0.0f, 0.0f, 0.0f);
        const glm::vec3 direction(std::sin(i * 0.37f), std::sin(i * 0.11f) * 0.5f, std::cos(i * 0.37f));
        const std::optional<RayHit> one  = raycast(scene, origin, direction, 15.0f);
        const std::optional<RayHit> many = parts.raycast(origin, direction, 15.0f);
        CHECK(one.has_value() == many.has_value());
        if (!one || !many) continue;
        ++hits;
        CHECK(one->entity == many->entity);
        CHECK_NEAR(one->distance, many->distance, 1e-5f);
        CHECK_NEAR(one->normal, many->normal, 1e-5f);
    }
    CHECK(hits > 20);
}

TEST("a ray meets a mesh collider's triangles, and passes through a gap in them") {
    World frame;
    Scene& scene = frame.scene;
    // A flat ring from 1 m to 2 m out, in 32 steps around.
    MeshAsset band;
    constexpr uint32_t STEPS = 32;
    for (uint32_t i = 0; i <= STEPS; ++i) {
        const float turn = glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(STEPS);
        const glm::vec3 out(std::cos(turn), 0.0f, std::sin(turn));
        band.vertices.push_back({out, {0.0f, 1.0f, 0.0f}, {}, {}});
        band.vertices.push_back({out * 2.0f, {0.0f, 1.0f, 0.0f}, {}, {}});
        const uint32_t a = 2 * i;
        if (i < STEPS) band.indices.insert(band.indices.end(), {a, a + 2, a + 3, a, a + 3, a + 1});
    }
    band.computeAndSetBounds();
    const MeshHandle ring = frame.resources.add(std::move(band), "test:ring");
    const EntityId id     = scene.createEntity();
    scene.add(id, Transform{});
    Rigidbody body;
    body.motion = Physics::Motion::Static;
    scene.add(id, body);
    Collider collider;
    ColliderPart part;
    part.shape     = ColliderShape::Mesh;
    part.mesh      = ring;
    collider.parts = {part};
    scene.add(id, collider);
    // The engine's frames do this before the ticks run.
    awaitColliders(scene, frame.resources);

    const glm::vec3 down(0.0f, -1.0f, 0.0f);
    const std::optional<RayHit> hit = raycast(scene, {1.5f, 3.0f, 0.0f}, down, 10.0f);
    REQUIRE(hit);
    CHECK(hit->entity == id);
    CHECK_NEAR(hit->distance, 3.0f, 1e-4f);
    CHECK(!raycast(scene, {0.0f, 3.0f, 0.0f}, down, 10.0f));
    CHECK(!raycast(scene, {2.5f, 3.0f, 0.0f}, down, 10.0f));
}
