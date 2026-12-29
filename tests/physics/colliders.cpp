// Colliders made of triangles, and how a collider's parts follow a new scale.

#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

#include "core/clock.h"
#include "core/system.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/scene.h"
#include "io/asset/engine_assets.h"
#include "resource/asset/mesh_asset.h"
#include "resource/collision_meshes.h"
#include "resource/resource_manager.h"
#include "system/physics/authoring/collider_fit.h"
#include "system/physics/query.h"
#include "system/terrain/terrain_brush.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "harness/workers.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace Physics = Vkm::Physics;

namespace {

ColliderPart meshPart(MeshHandle mesh) {
    ColliderPart part;
    part.shape = ColliderShape::Mesh;
    part.mesh  = mesh;
    return part;
}

TerrainHandle terrainOf(Scene& scene, EntityId ground) { return scene.get<Terrain>(ground).terrain; }

TerrainBrush::Dab dabAt(const glm::vec2& center, float radius) {
    TerrainBrush::Dab dab;
    dab.center   = center;
    dab.radius   = radius;
    dab.hardness = 1.0f;
    return dab;
}

} // namespace

TEST("colliders on one mesh at one scale share its triangles, and a scale none holds any more is let go") {
    World frame;
    Scene& scene = frame.scene;
    const MeshHandle rock = frame.resources.add(engineShape(EngineShapes::SPHERE), "test:rock");
    std::vector<EntityId> rocks;
    for (int i = 0; i < 3; ++i) {
        const EntityId id = scene.createEntity();
        Collider collider;
        collider.parts.clear();
        REQUIRE(addMeshCollider(frame.resources, collider, rock) > 0u);
        scene.add(id, std::move(collider));
        rocks.push_back(id);
    }
    awaitColliders(scene, frame.resources);
    const auto meshOf = [&](EntityId body) {
        return physicsPartOf(scene, body, scene.get<Collider>(body).parts[0]).mesh;
    };
    const Physics::TriangleMesh* shared = meshOf(rocks[0]);
    REQUIRE(shared->triangleCount() > 0);
    CHECK(meshOf(rocks[1]) == shared);
    CHECK(meshOf(rocks[2]) == shared);

    // Twice, as a drag does. An old scale is let go once no collider has it.
    const CollisionMeshes& meshes = scene.state<CollisionMeshes>();
    for (const float factor : {2.0f, 3.0f}) {
        scene.get<Collider>(rocks[0]).parts[0].meshScale = glm::vec3(factor);
        buildColliderTriangles(scene, frame.resources);
    }
    awaitColliders(scene, frame.resources);
    CHECK(!meshes.find(rock, glm::vec3(2.0f)));
    CHECK(meshes.find(rock, glm::vec3(3.0f)));
    CHECK(meshes.find(rock, glm::vec3(1.0f)) == shared);
}

TEST("a mesh changed in place is met as it stood until its triangles are built again off the frame") {
    World frame;
    Scene& scene = frame.scene;
    const MeshHandle plane = frame.resources.add(engineShape(EngineShapes::POOL), "test:floor");
    const EntityId ground = addBody(scene, glm::vec3(0.0f), meshPart(plane), Physics::Motion::Static);
    awaitColliders(scene, frame.resources);
    const auto meshOf = [&] {
        return physicsPartOf(scene, ground, scene.get<Collider>(ground).parts[0]).mesh;
    };
    REQUIRE(meshOf()->triangleCount() > 0);
    const uint64_t serial = meshOf()->serial();
    const auto drop = [&] {
        const std::optional<RayHit> hit = raycast(scene, {1.0f, 3.0f, 1.0f}, {0.0f, -1.0f, 0.0f}, 10.0f);
        REQUIRE(hit);
        return hit->distance;
    };
    CHECK_NEAR(drop(), 3.0f, 1e-4f);

    // A query hits the old triangles while the new ones are being built.
    for (Vertex& vertex : frame.resources.edit(plane).vertices) vertex.position.y += 1.0f;
    frame.resources.commit(plane);
    HeldWorkers held;
    buildColliderTriangles(scene, frame.resources);
    CHECK_NEAR(drop(), 3.0f, 1e-4f);
    held.release();
    awaitColliders(scene, frame.resources);
    CHECK_NEAR(drop(), 2.0f, 1e-4f);
    CHECK(meshOf()->serial() != serial);
}

TEST("a body lands on a terrain as drawn, and follows it down after an edit") {
    Game game;
    Scene& scene = game.scene();
    const TerrainHandle ground = terrainOf(scene, addTerrain(scene, game.resources(), 2.0f));
    const EntityId crate = addCrate(scene, {3.0f, 2.52f, 3.0f});

    glm::vec3 restedFirst(0.0f);
    game.run(240, [&](int frame) {
        if (frame == 120) {
            restedFirst = positionOf(scene, crate);
            TerrainAsset& terrain = game.resources().edit(ground);
            TerrainBrush::raise(terrain, dabAt({3.0f, 3.0f}, 6.0f), -1.0f);
            game.resources().commit(ground);
        }
    });

    CHECK_NEAR(restedFirst, glm::vec3(3.0f, 2.5f, 3.0f), 0.01f);
    CHECK_NEAR(positionOf(scene, crate).y, 1.5f, 0.02f);
}

TEST("a terrain is collided from the first tick: a crate thrown at it then stops on it") {
    Game game;
    Scene& scene = game.scene();
    const EntityId terrain = addTerrain(scene, game.resources(), 2.0f);
    const EntityId crate   = addCrate(scene, {3.0f, 2.52f, 3.0f});

    // At two meters a tick, the crate would pass through a ground that is not there yet. A bounce would throw it back up.
    bodyOf(scene, terrain).restitution  = 0.0f;
    bodyOf(scene, crate).restitution    = 0.0f;
    bodyOf(scene, crate).linearVelocity = {0.0f, -120.0f, 0.0f};

    game.run(60);
    CHECK_NEAR(positionOf(scene, crate).y, 2.5f, 0.01f);
}

TEST("a terrain dug in every tick holds none back: the world keeps the clock's time, and each tick meets the ground the one before it left") {
    struct Digger : System {
        TerrainHandle ground;
        bool          says   = false;
        bool          met    = true;
        float         bottom = 2.0f;
        void fixedUpdate(FrameContext& ctx) override {
            const Physics::HeightGrid* grid = ctx.scene.state<CollisionMeshes>().find(ground);
            met = met && grid && grid->bounds().min.y == bottom;

            TerrainAsset& terrain = ctx.resources.edit(ground);
            bottom -= 0.01f;
            terrain.heights[20 * terrain.resolution + 10] = bottom;
            if (says) ctx.resources.commit(ground, GridRegion{10, 20, 10, 20});
            else ctx.resources.commit(ground);
        }
    };
    const int frames = 10, ticks = 4;
    for (const bool says : {true, false}) {
        Game game;
        Digger& digger = game.engine().addSystem<Digger>(SystemStage::Simulation);
        digger.ground  = terrainOf(game.scene(), addTerrain(game.scene(), game.resources(), digger.bottom));
        digger.says    = says;
        game.run(frames, {}, ticks);
        CHECK(game.clock().tick() == static_cast<uint32_t>(frames * ticks));
        CHECK(digger.met);
    }
}

TEST("a terrain's ground holds what its commits say moved, and is built anew on another grid") {
    World frame;
    Scene& scene = frame.scene;
    const EntityId ground = addTerrain(scene, frame.resources, 2.0f);
    const TerrainHandle handle = terrainOf(scene, ground);
    const CollisionMeshes& meshes = scene.state<CollisionMeshes>();
    buildColliderTriangles(scene, frame.resources);
    const Physics::HeightGrid* grid = meshes.find(handle);
    REQUIRE(grid);
    // Whether each triangle is the one that a grid built from @p heights has.
    const auto holds = [&](const TerrainAsset& terrain, const std::vector<float>& heights) {
        buildColliderTriangles(scene, frame.resources);
        const Physics::HeightGrid built(heights, terrain.resolution, terrain.spacing());
        bool same = grid->triangleCount() == built.triangleCount();
        for (uint32_t t = 0; same && t < built.triangleCount(); ++t) {
            glm::vec3 is[3], was[3];
            grid->corners(t, is);
            built.corners(t, was);
            same = is[0] == was[0] && is[1] == was[1] && is[2] == was[2];
        }
        return same;
    };

    // Two heights change but the commit names only one.
    TerrainAsset& terrain   = frame.resources.edit(handle);
    std::vector<float> said = terrain.heights;
    const size_t inside     = 20 * terrain.resolution + 10;
    const size_t outside    = 5 * terrain.resolution + 5;
    terrain.heights[inside]  = said[inside] = 3.0f;
    terrain.heights[outside] = 4.0f;
    frame.resources.commit(handle, GridRegion{10, 20, 10, 20});
    CHECK(holds(terrain, said));
    frame.resources.commit(handle);
    CHECK(holds(terrain, terrain.heights));

    // Two strokes far apart, before the ground is asked for again.
    for (const int at : {4, 28}) {
        terrain.heights[static_cast<size_t>(at) * (terrain.resolution + 1)] = 1.0f;
        frame.resources.commit(handle, GridRegion{at, at, at, at});
    }
    CHECK(holds(terrain, terrain.heights));

    // A region that goes past the edges of the grid, and then commits without any change.
    terrain.heights[0] = 5.0f;
    frame.resources.commit(handle, GridRegion{-4, -4, 99, 99});
    CHECK(holds(terrain, terrain.heights));
    const uint64_t serial = grid->serial();
    frame.resources.commit(handle, TerrainBrush::paint(terrain, dabAt({0.0f, 0.0f}, 8.0f), 1));
    CHECK(holds(terrain, terrain.heights));
    frame.resources.commit(handle);
    CHECK(holds(terrain, terrain.heights));
    CHECK(grid->serial() == serial);

    REQUIRE(terrain.resample(65));
    frame.resources.commit(handle, GridRegion{0, 0, 0, 0});
    CHECK(holds(terrain, terrain.heights));
    terrain.size = 64.0f;
    frame.resources.commit(handle);
    CHECK(holds(terrain, terrain.heights));
}

TEST("a body asleep on a mesh collider raised under it, its triangles built again, is lifted out") {
    Game game;
    Scene& scene = game.scene();
    const MeshHandle cube = game.resources().add(engineShape(EngineShapes::CUBE), "test:cube");
    ColliderPart part = meshPart(cube);
    part.meshScale = {10.0f, 1.0f, 10.0f};
    const EntityId floor = addBody(scene, {0.0f, 0.0f, 0.0f}, part, Physics::Motion::Static);
    const EntityId crate = addCrate(scene, {0.0f, 1.02f, 0.0f});

    bool asleep = false;
    game.run(240, [&](int frame) {
        if (frame != 120) return;
        asleep = bodyOf(scene, crate).sleeping;
        // The top goes up 0.3 m, into the crate. The triangles are built again in place.
        scene.get<Collider>(floor).parts[0].meshScale.y = 1.6f;
    });

    REQUIRE(asleep);
    CHECK_NEAR(positionOf(scene, crate).y, 1.3f, 0.02f);
}

TEST("Fit to Mesh covers a mesh's solid with boxes inside its bounds") {
    // Its base is 2 m wide at y = 0, and its apex is 2 m up.
    MeshAsset pyramid = engineShape(EngineShapes::PYRAMID);
    for (Vertex& v : pyramid.vertices) v.position *= 2.0f;
    pyramid.computeAndSetBounds();
    const std::vector<ColliderPart> parts = fitBoxesToMesh(pyramid, 8, glm::vec3(1.0f));
    REQUIRE(parts.size() > 4);

    float volume = 0.0f;
    for (const ColliderPart& part : parts) {
        CHECK(part.shape == ColliderShape::Box);
        const glm::vec3 low = part.center - part.halfExtents, high = part.center + part.halfExtents;
        CHECK((low.x >= -1.0001f && low.y >= -0.0001f && low.z >= -1.0001f));
        CHECK((high.x <= 1.0001f && high.y <= 2.0001f && high.z <= 1.0001f));
        volume += 8.0f * part.halfExtents.x * part.halfExtents.y * part.halfExtents.z;
    }
    // The pyramid's volume is 8/3 m^3, and eight cells a side come within a tenth of it.
    CHECK_NEAR(volume, 8.0f / 3.0f, 0.27f);

    // With one cell, the box is the bounds in the Transform's scale.
    const std::vector<ColliderPart> one = fitBoxesToMesh(pyramid, 1, glm::vec3(2.0f));
    REQUIRE(one.size() == 1);
    CHECK_NEAR(one[0].halfExtents, glm::vec3(2.0f, 2.0f, 2.0f), 1e-4f);

    MeshAsset empty;
    CHECK(fitBoxesToMesh(empty, 8, glm::vec3(1.0f)).size() == 1);

    // A detail past either end gives what the end gives.
    const auto boxes = [&](int detail) {
        std::vector<glm::vec3> corners;
        for (const ColliderPart& part : fitBoxesToMesh(pyramid, detail, glm::vec3(1.0f))) {
            corners.push_back(part.center - part.halfExtents);
            corners.push_back(part.center + part.halfExtents);
        }
        return corners;
    };
    for (const int under : {0, -3}) CHECK(boxes(under) == boxes(1));
    const std::vector<glm::vec3> finest = boxes(COLLIDER_FIT_MAX_DETAIL);
    for (const int over : {COLLIDER_FIT_MAX_DETAIL + 1, 1000}) CHECK(boxes(over) == finest);
}

TEST("Fit to Mesh makes one box of a mesh that is a box, and one more for each step in its outline") {
    const MeshAsset cube = engineShape(EngineShapes::CUBE);
    for (const int detail : {2, 4, 7, COLLIDER_FIT_MAX_DETAIL}) {
        const std::vector<ColliderPart> parts = fitBoxesToMesh(cube, detail, glm::vec3(2.0f, 1.0f, 1.0f));
        REQUIRE(parts.size() == 1);
        CHECK_NEAR(parts[0].center, glm::vec3(0.0f), 1e-4f);
        CHECK_NEAR(parts[0].halfExtents, glm::vec3(1.0f, 0.5f, 0.5f), 1e-4f);
    }

    // The cube stands on another one that is twice as wide.
    MeshAsset stair = cube;
    for (Vertex& v : stair.vertices) v.position.x *= 2.0f;
    const auto first = static_cast<uint32_t>(stair.vertices.size());
    for (Vertex v : cube.vertices) {
        v.position.y += 1.0f;
        stair.vertices.push_back(v);
    }
    for (const uint32_t index : cube.indices) stair.indices.push_back(first + index);
    stair.computeAndSetBounds();

    const std::vector<ColliderPart> steps = fitBoxesToMesh(stair, 4, glm::vec3(1.0f));
    REQUIRE(steps.size() == 2);
    CHECK_NEAR(steps[0].center, glm::vec3(0.0f), 1e-4f);
    CHECK_NEAR(steps[0].halfExtents, glm::vec3(1.0f, 0.5f, 0.5f), 1e-4f);
    CHECK_NEAR(steps[1].center, glm::vec3(0.0f, 1.0f, 0.0f), 1e-4f);
    CHECK_NEAR(steps[1].halfExtents, glm::vec3(0.5f), 1e-4f);
}

TEST("Fit to Mesh on flat geometry grows the box behind its faces, so what stands on a floor stands where it is drawn") {
    // A floor 4 m wide at y = 0, facing up, down, and both ways.
    const auto quad = [](bool up, bool down) {
        MeshAsset floor;
        const glm::vec2 corners[] = {{-2.0f, -2.0f}, {2.0f, -2.0f}, {2.0f, 2.0f}, {-2.0f, 2.0f}};
        for (const glm::vec2& corner : corners) {
            const glm::vec3 at(corner.x, 0.0f, corner.y);
            floor.vertices.push_back({at, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}});
        }
        if (up) floor.indices.insert(floor.indices.end(), {0, 2, 1, 0, 3, 2});
        if (down) floor.indices.insert(floor.indices.end(), {0, 1, 2, 0, 2, 3});
        floor.computeAndSetBounds();
        return floor;
    };
    for (const int detail : {1, 8}) {
        const std::vector<ColliderPart> floor = fitBoxesToMesh(quad(true, false), detail, glm::vec3(1.0f));
        REQUIRE(floor.size() == 1);
        CHECK_NEAR(floor[0].center.y + floor[0].halfExtents.y, 0.0f, 1e-6f);
        CHECK_NEAR(floor[0].halfExtents.y, Physics::MIN_SIZE, 1e-6f);
    }
    const ColliderPart ceiling = fitBoxesToMesh(quad(false, true), 8, glm::vec3(1.0f))[0];
    CHECK_NEAR(ceiling.center.y - ceiling.halfExtents.y, 0.0f, 1e-6f);
    const ColliderPart both = fitBoxesToMesh(quad(true, true), 8, glm::vec3(1.0f))[0];
    CHECK_NEAR(both.center.y, 0.0f, 1e-6f);
    const ColliderPart mirrored = fitBoxesToMesh(quad(true, false), 8, glm::vec3(1.0f, -1.0f, 1.0f))[0];
    CHECK_NEAR(mirrored.center.y - mirrored.halfExtents.y, 0.0f, 1e-6f);
}

TEST("a collider carried to a new scale grows as its entity does, a mirrored mesh staying mirrored, and back is the collider it was") {
    ColliderPart box;
    box.center      = {0.1f, 0.2f, -0.3f};
    box.halfExtents = {0.5f, 0.25f, 1.0f};
    ColliderPart capsule;
    capsule.shape      = ColliderShape::Capsule;
    capsule.radius     = 0.3f;
    capsule.halfHeight = 0.6f;
    ColliderPart mesh;
    mesh.shape = ColliderShape::Mesh;
    ColliderPart ground;
    ground.shape = ColliderShape::Terrain;
    const std::vector<ColliderPart> parts = {box, capsule, mesh, ground};

    // Twice as wide, three times as tall, and mirrored in Z.
    const std::vector<ColliderPart> grown = rescaleParts(parts, glm::vec3(1.0f), {2.0f, 3.0f, -1.0f});
    REQUIRE(grown.size() == 4);
    CHECK_NEAR(grown[0].center, glm::vec3(0.2f, 0.6f, 0.3f), 1e-6f);
    CHECK_NEAR(grown[0].halfExtents, glm::vec3(1.0f, 0.75f, 1.0f), 1e-6f);
    // The whole capsule is three times as tall. Its radius grows by X and Z together.
    CHECK_NEAR(grown[1].radius, 0.3f * std::sqrt(2.0f), 1e-6f);
    CHECK_NEAR((grown[1].halfHeight + grown[1].radius) * 2.0f, (0.6f + 0.3f) * 2.0f * 3.0f, 1e-5f);
    // As Make Mesh Collider would build it at the new scale.
    CHECK_NEAR(grown[2].meshScale, glm::vec3(2.0f, 3.0f, -1.0f), 1e-6f);
    CHECK(grown[3].center == ground.center);

    // A uniform scale keeps a capsule's shape, and scaling there and back gives the original parts.
    const std::vector<ColliderPart> doubled = rescaleParts(parts, glm::vec3(0.5f), glm::vec3(1.0f));
    CHECK_NEAR(doubled[1].radius, 0.6f, 1e-6f);
    CHECK_NEAR(doubled[1].halfHeight, 1.2f, 1e-6f);
    const std::vector<ColliderPart> back = rescaleParts(grown, {2.0f, 3.0f, -1.0f}, glm::vec3(1.0f));
    for (size_t i = 0; i < parts.size(); ++i) {
        CHECK_NEAR(back[i].center, parts[i].center, 1e-6f);
        CHECK_NEAR(back[i].halfExtents, parts[i].halfExtents, 1e-6f);
        CHECK_NEAR(back[i].radius, parts[i].radius, 1e-6f);
        CHECK_NEAR(back[i].halfHeight, parts[i].halfHeight, 1e-5f);
        CHECK_NEAR(back[i].meshScale, parts[i].meshScale, 1e-6f);
    }

    // A scale of zero does not say how big the part was, so it keeps its size on that axis.
    const std::vector<ColliderPart> flat = rescaleParts(parts, {0.0f, 1.0f, 1.0f}, glm::vec3(4.0f));
    CHECK_NEAR(flat[0].halfExtents, glm::vec3(0.5f, 1.0f, 4.0f), 1e-6f);

    // What Make Mesh Collider writes under an entity with a scale of -1 in Z.
    ColliderPart mirrored = mesh;
    mirrored.meshScale = {1.0f, 1.0f, -1.0f};
    const std::vector<ColliderPart> larger = rescaleParts({mirrored}, {1.0f, 1.0f, -1.0f}, {2.0f, 2.0f, -2.0f});
    REQUIRE(larger.size() == 1);
    CHECK_NEAR(larger[0].meshScale, glm::vec3(2.0f, 2.0f, -2.0f), 1e-6f);
}
