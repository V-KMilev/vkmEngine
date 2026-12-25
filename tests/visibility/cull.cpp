// The cull: what the camera sees, which level of detail it draws, what it writes of every object, what it keeps of a mesh that promises never to move, and what is hidden.

#include <algorithm>
#include <cmath>
#include <functional>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <glm/gtc/constants.hpp>

#include "base/math/frustum.h"
#include "core/clock.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame/host_view.h"
#include "core/frame/terrain_frame.h"
#include "core/host_chrome.h"
#include "ecs/component/landscape/water.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/lod.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "io/asset/engine_assets.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "system/hierarchy/hierarchy_system.h"
#include "system/visibility/culling.h"
#include "system/visibility/visibility_system.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

struct Seen {
    World            frame;
    HierarchySystem  hierarchy;
    VisibilitySystem cull;
    MeshHandle       cube;
    MaterialHandle   stone;
    EntityId         eye;

    Seen() {
        frame.chrome.viewport = {0, 0, 320, 180};
        cube                  = frame.resources.add(engineShape(EngineShapes::CUBE), "test:cube");
        stone                 = frame.resources.add(MaterialAsset{}, "test:stone");
        eye                   = frame.scene.createEntity();
        frame.scene.add(eye, Transform{});
        Camera lens;
        lens.fovY = glm::radians(60.0f);
        frame.scene.add(eye, lens);
    }

    EntityId mesh(const glm::vec3& at, bool movable = true) {
        const EntityId id = frame.scene.createEntity();
        Transform pose;
        pose.position = at;
        frame.scene.add(id, pose);
        Mesh drawn;
        drawn.mesh     = cube;
        drawn.material = stone;
        drawn.movable  = movable;
        frame.scene.add(id, drawn);
        return id;
    }

    const Visibility& look() {
        beginWork(frame);
        hierarchy.update(frame);
        cull.update(frame);
        return *frame.visibility;
    }

    // A frame later on a pinned clock, one fixed step long, so what moves with time moves alike every run.
    const Visibility& step() {
        frame.clock.setPaused(true);
        frame.clock.requestStep(1);
        frame.clock.beginFrame();
        while (frame.clock.consumeFixedStep()) {}
        return look();
    }

    static int objectOf(const Visibility& seen, EntityId entity) {
        for (size_t i = 0; i < seen.entities.size(); ++i) {
            if (seen.entities[i] == entity) return static_cast<int>(i);
        }
        return -1;
    }

    static std::vector<EntityId> entitiesOf(const Visibility& seen, const std::vector<uint32_t>& list) {
        std::vector<EntityId> out;
        for (const uint32_t i : list) out.push_back(seen.entities[i]);
        return out;
    }
};

bool listed(const std::vector<uint32_t>& list, int object) {
    return object >= 0 && std::find(list.begin(), list.end(), static_cast<uint32_t>(object)) != list.end();
}

constexpr const char* BROKEN = " has Movable off on its Mesh, but";  ///< What the log says of a fixed mesh that changed, after the entity.

// Makes @p change in play to a mesh that may move, then to two that promised not to: the log names the first of these alone.
void changeInPlay(bool startsHidden, const std::function<void(Seen& seen, EntityId id)>& change) {
    Seen seen;
    Scene& scene = seen.frame.scene;
    const EntityId mover = seen.mesh({3.0f, 0.0f, -10.0f});
    const EntityId pod   = seen.mesh({0.0f, 0.0f, -10.0f}, false);
    const EntityId other = seen.mesh({-3.0f, 0.0f, -10.0f}, false);
    scene.add(pod, makeName("Pod"));
    for (const EntityId id : {mover, pod, other}) {
        if (startsHidden) scene.add(id, Hidden{});
    }
    for (int i = 0; i < 3; ++i) seen.look();

    change(seen, mover);
    seen.look();
    CHECK(countInLog(BROKEN) == 0);

    change(seen, pod);
    seen.look();
    CHECK(countInLog(described(scene, pod) + BROKEN) == 1);

    change(seen, other);
    for (int i = 0; i < 3; ++i) seen.look();
    CHECK(countInLog(BROKEN) == 1);
}

} // namespace

TEST("the camera sees what lies in its view, and every drawn mesh is in the scene's list: the fixed casters, the other casters, then what casts nothing") {
    Seen seen;
    Scene& scene = seen.frame.scene;
    const EntityId ahead  = seen.mesh({0.0f, 0.0f, -10.0f});
    const EntityId behind = seen.mesh({0.0f, 0.0f, 10.0f});
    const EntityId aside  = seen.mesh({100.0f, 0.0f, -10.0f}, false);
    const EntityId faint  = seen.mesh({1.0f, 0.0f, -10.0f});
    scene.get<Mesh>(faint).castShadows = false;
    const EntityId hidden = seen.mesh({-1.0f, 0.0f, -10.0f});
    scene.add(hidden, Hidden{});
    const EntityId bare = seen.mesh({-2.0f, 0.0f, -10.0f});
    scene.get<Mesh>(bare).material = {};
    // A meter's cube 2 km off covers well under the screen-size cull's few pixels.
    const EntityId speck = seen.mesh({0.0f, 0.0f, -2000.0f});
    // Seen by all but the eye: a first-person body, casting its shadow.
    const EntityId body = seen.mesh({0.0f, -1.0f, -3.0f});
    scene.get<Mesh>(body).seenBy = SeenBy::AllButEye;

    const Visibility& v = seen.look();

    REQUIRE(v.hasCamera);
    CHECK(v.cameraEntity == seen.eye);
    // In object order: the Meshes' as they were added.
    CHECK(Seen::entitiesOf(v, v.objects.visible) == std::vector<EntityId>({ahead, faint}));
    std::vector<EntityId> listedAll = Seen::entitiesOf(v, v.objects.scene);
    CHECK(v.objects.fixedCasterCount == 1);
    CHECK(v.objects.casterCount == 5);
    CHECK(listedAll.front() == aside);
    CHECK(listedAll.size() == 6);
    CHECK(listedAll.back() == faint);
    for (const EntityId id : {ahead, behind, aside, speck, body}) {
        CHECK(std::find(listedAll.begin(), listedAll.begin() + 5, id) != listedAll.begin() + 5);
    }
    CHECK(!listed(v.objects.scene, Seen::objectOf(v, hidden)));
    CHECK(!listed(v.objects.scene, Seen::objectOf(v, bare)));
}

TEST("on a viewmodel in view cast its own parts, which cast on nothing else, and what moves but for the body that the eye does not see, and nothing is listed with none in view") {
    Seen seen;
    Scene& scene = seen.frame.scene;
    const EntityId wall = seen.mesh({0.0f, 0.0f, -10.0f}, false);
    const EntityId door = seen.mesh({0.0f, 0.0f, 10.0f});
    const auto seenBy = [&](SeenBy who, const glm::vec3& at) {
        const EntityId id = seen.mesh(at);
        scene.get<Mesh>(id).seenBy = who;
        return id;
    };
    const EntityId body  = seenBy(SeenBy::AllButEye, {0.0f, -1.0f, 0.0f});
    const EntityId gun   = seenBy(SeenBy::Viewmodel, {0.0f, 0.0f, -2.0f});
    const EntityId glass = seenBy(SeenBy::Viewmodel, {0.0f, 0.0f, -2.0f});
    scene.get<Mesh>(glass).castShadows = false;
    // Behind the eye, it casts on what is before it.
    const EntityId stock = seenBy(SeenBy::Viewmodel, {0.0f, 0.0f, 2.0f});
    seenBy(SeenBy::EyeOnly, {0.0f, 0.0f, -2.0f});

    const Visibility& v = seen.look();
    CHECK(Seen::entitiesOf(v, v.objects.scene) == std::vector<EntityId>({wall, door, body}));
    CHECK(v.objects.casterCount == 3);
    CHECK(Seen::entitiesOf(v, v.objects.viewmodels) == std::vector<EntityId>({gun, glass}));
    CHECK(Seen::entitiesOf(v, v.objects.viewmodelCasters) == std::vector<EntityId>({gun, stock, door}));

    seen.look();
    REQUIRE(v.objects.changed.empty());
    const auto stockAt = static_cast<uint32_t>(Seen::objectOf(v, stock));
    scene.add(stock, Hidden{});
    seen.look();
    CHECK(v.objects.changed == std::vector<uint32_t>{stockAt});
    CHECK(Seen::entitiesOf(v, v.objects.viewmodelCasters) == std::vector<EntityId>({gun, door}));

    for (const EntityId part : {gun, glass}) scene.get<Transform>(part).position.z = 2.0f;
    seen.look();
    CHECK(v.objects.viewmodels.empty());
    CHECK(v.objects.viewmodelCasters.empty());
}

TEST("a LOD draws the Mesh up close and its levels by distance, fading each in across the band past its start") {
    Seen seen;
    Scene& scene = seen.frame.scene;
    const MeshHandle mid = seen.frame.resources.add(engineShape(EngineShapes::CUBE), "test:mid");
    const MeshHandle far = seen.frame.resources.add(engineShape(EngineShapes::CUBE), "test:far");
    const EntityId tree = seen.mesh({0.0f, 0.0f, -5.0f});
    LOD lod;
    lod.levels = {{mid, 10.0f}, {far, 30.0f}};
    scene.add(tree, lod);
    const auto at = [&](float distance) {
        scene.get<Transform>(tree).position.z = -distance;
        const Visibility& v = seen.look();
        const int i = Seen::objectOf(v, tree);
        return std::pair{v.objects.draws[i].mesh, v.objects.fades[i]};
    };

    CHECK(at(5.0f).first == seen.cube);
    CHECK(!at(5.0f).second.next);
    // Halfway through the band past 10 m, the next level has half the samples, which this one gives up.
    const auto [handing, fade] = at(10.0f * (1.0f + 0.5f * Culling::FADE_BAND));
    CHECK(handing == seen.cube);
    CHECK(fade.next == mid);
    CHECK_NEAR(fade.amount, 0.5f, 1e-3f);
    CHECK(at(20.0f).first == mid);
    CHECK(at(50.0f).first == far);
    CHECK(at(500.0f).first == far);
    // A bias of 2 keeps each level twice as far.
    scene.get<LOD>(tree).bias = 2.0f;
    CHECK(at(18.0f).first == seen.cube);
}

TEST("a mesh that promises never to move is kept, and one moved anyway is drawn where it went within the stride, said once and by its name") {
    Seen seen;
    Scene& scene = seen.frame.scene;
    const EntityId rock  = seen.mesh({0.0f, 0.0f, -10.0f}, false);
    scene.add(rock, makeName("Rock"));
    const EntityId other = seen.mesh({3.0f, 0.0f, -10.0f}, false);
    for (int i = 0; i < 3; ++i) seen.look();
    const int index = Seen::objectOf(seen.look(), rock);
    CHECK(seen.frame.visibility->objects.draws[index].fixed);

    scene.get<Transform>(rock).position.x = 5.0f;
    int frames     = 0;
    bool keptFirst = false;
    while (frames <= static_cast<int>(VisibilitySystem::FIXED_CHECK_STRIDE) + 1) {
        const Visibility& v = seen.look();
        ++frames;
        const float x = v.objects.models[index][3].x;
        if (frames == 1) keptFirst = x == 0.0f;
        if (x == 5.0f) break;
    }
    CHECK(keptFirst);
    CHECK(frames <= static_cast<int>(VisibilitySystem::FIXED_CHECK_STRIDE) + 1);
    CHECK(countInLog(described(scene, rock) + BROKEN) == 1);

    // Another broken promise in the same world is drawn right too, and not said again.
    scene.get<Transform>(other).position.x = -3.0f;
    for (uint32_t i = 0; i <= VisibilitySystem::FIXED_CHECK_STRIDE + 1; ++i) seen.look();
    CHECK(seen.frame.visibility->objects.models[Seen::objectOf(
        *seen.frame.visibility,
        other
    )][3].x == -3.0f);
    CHECK(countInLog(BROKEN) == 1);
}

TEST("a mesh that promises never to move is said by its name as it is hidden in play, once a world, and one that may move is not") {
    changeInPlay(false, [](Seen& seen, EntityId id) { seen.frame.scene.add(id, Hidden{}); });
}

TEST("a mesh that promises never to move is said by its name as it is shown in play, once a world, and one that may move is not") {
    changeInPlay(true, [](Seen& seen, EntityId id) { seen.frame.scene.remove<Hidden>(id); });
}

TEST("a mesh that promises never to move is said by its name as it is given another mesh in play, once a world, and one that may move is not") {
    changeInPlay(false, [](Seen& seen, EntityId id) {
        const MeshHandle sphere = seen.frame.resources.add(engineShape(EngineShapes::SPHERE), "test:sphere");
        for (int i = 0; i < 2; ++i) seen.look();
        seen.frame.scene.get<Mesh>(id).mesh = sphere;
    });
}

TEST("a mesh made in play that promises never to move, or that promises it from then on, broke no promise") {
    Seen seen;
    const EntityId wall = seen.mesh({0.0f, 0.0f, -10.0f});
    for (int i = 0; i < 3; ++i) seen.look();
    seen.frame.scene.get<Mesh>(wall).movable = false;
    const EntityId built = seen.mesh({3.0f, 0.0f, -10.0f}, false);
    for (int i = 0; i < 3; ++i) seen.look();

    const RenderObjects& objects = seen.frame.visibility->objects;
    CHECK(objects.draws[Seen::objectOf(*seen.frame.visibility, wall)].fixed);
    CHECK(objects.draws[Seen::objectOf(*seen.frame.visibility, built)].fixed);
    CHECK(countInLog(BROKEN) == 0);
}

TEST("a fixed mesh without lightmap charts, as one fixed by code alone in a game, is named once as lit live, and one with them is not") {
    Seen seen;
    MeshAsset bare = engineShape(EngineShapes::CUBE);
    bare.lightmapUVs.clear();
    const MeshHandle uncharted = seen.frame.resources.add(std::move(bare), "test:bare");
    const auto bareAt = [&](const glm::vec3& at) { seen.frame.scene.get<Mesh>(seen.mesh(at, false)).mesh = uncharted; };
    bareAt({-3.0f, 0.0f, -10.0f});
    bareAt({3.0f, 0.0f, -10.0f});
    seen.mesh({0.0f, 0.0f, -10.0f}, false);
    for (int i = 0; i < 3; ++i) seen.look();
    // One more of it, frames later.
    bareAt({0.0f, 2.0f, -10.0f});
    seen.look();
    CHECK(countInLog("is lit live") == 1);
    CHECK(countInLog("'test:bare' is lit live: it has no lightmap coordinates, which vkm run makes") == 1);
}

TEST("a fixed mesh given another material is drawn with it within the stride, and given another mesh or made water at once") {
    Seen seen;
    Scene& scene = seen.frame.scene;
    const MaterialHandle brass = seen.frame.resources.add(MaterialAsset{}, "test:brass");
    MeshAsset sphere = engineShape(EngineShapes::SPHERE);
    const MeshHandle ball = seen.frame.resources.add(std::move(sphere), "test:ball");
    const EntityId rock = seen.mesh({0.0f, 0.0f, -10.0f}, false);
    for (int i = 0; i < 3; ++i) seen.look();
    const int index = Seen::objectOf(*seen.frame.visibility, rock);

    scene.get<Mesh>(rock).material = brass;
    int frames = 0;
    while (frames <= static_cast<int>(VisibilitySystem::FIXED_CHECK_STRIDE) + 1) {
        ++frames;
        if (seen.look().objects.draws[index].material == brass) break;
    }
    CHECK(frames > 1);
    CHECK(frames <= static_cast<int>(VisibilitySystem::FIXED_CHECK_STRIDE) + 1);

    // Another mesh given is another object: worked out whole, the frame it is given.
    for (int i = 0; i < 3; ++i) seen.look();
    scene.get<Mesh>(rock).mesh = ball;
    CHECK(seen.look().objects.draws[index].mesh == ball);
    for (int i = 0; i < 3; ++i) seen.look();
    scene.add(rock, Water{});
    CHECK(seen.look().objects.draws[index].water == 1);
}

TEST("a hidden subtree is neither seen nor listed, a kept fixed mesh from the frame it is hidden, and it is back the frame it is shown") {
    Seen seen;
    Scene& scene = seen.frame.scene;
    const EntityId post  = seen.mesh({0.0f, 0.0f, -10.0f}, false);
    const EntityId glass = seen.mesh({0.0f, 1.0f, 0.0f}, false);
    const EntityId other = seen.mesh({3.0f, 0.0f, -10.0f}, false);
    HierarchyOperations::setParent(scene, glass, post);
    const auto drawn = [&](const Visibility& v, EntityId id) {
        const int object = Seen::objectOf(v, id);
        return listed(v.objects.visible, object) || listed(v.objects.scene, object);
    };
    for (int i = 0; i < 3; ++i) seen.look();
    const uint64_t kept = seen.frame.visibility->objects.fixedSerial;

    scene.add(post, Hidden{});
    const Visibility& hidden = seen.look();
    CHECK(!drawn(hidden, post));
    CHECK(!drawn(hidden, glass));
    CHECK(listed(hidden.objects.visible, Seen::objectOf(hidden, other)));
    // What the fixed objects draw changed: a shadow kept of them is drawn again.
    CHECK(hidden.objects.fixedSerial > kept);

    scene.remove<Hidden>(post);
    const Visibility& shown = seen.look();
    CHECK(listed(shown.objects.visible, Seen::objectOf(shown, post)));
    CHECK(listed(shown.objects.visible, Seen::objectOf(shown, glass)));
}

TEST("a world emptied lists nothing, with a camera to see it through or none") {
    for (const bool hosted : {false, true}) {
        Seen seen;
        Scene& scene = seen.frame.scene;
        seen.mesh({0.0f, 0.0f, -5.0f}, false);
        CHECK(!seen.look().objects.scene.empty());

        // Emptied, as a host empties its world for the next: its camera gone with it, or a host's own view left over nothing.
        HostView free;
        if (hosted) seen.frame.hostView = &free;
        scene.clear();
        const Visibility& none = seen.look();
        CHECK(none.hasCamera == hosted);
        CHECK(none.objects.scene.empty());
    }
}

TEST("the cull writes every column of each object as it stands: a mesh, a fixed mesh, a terrain chunk and a plant") {
    Seen seen;
    Scene& scene = seen.frame.scene;
    ResourceManager& resources = seen.frame.resources;
    const EntityId moving = seen.mesh({0.0f, 1.0f, -10.0f});
    scene.get<Transform>(moving).scale = {2.0f, 1.0f, 1.0f};
    const EntityId fixed = seen.mesh({3.0f, 0.0f, -10.0f}, false);

    // A terrain's chunk and its plant, as TerrainSystem publishes them.
    const EntityId ground = scene.createEntity();
    TerrainFrame terrain;
    TerrainChunk chunk;
    chunk.entity = ground;
    for (size_t level = 0; level < TerrainChunks::LEVELS; ++level) {
        MeshAsset cube = engineShape(EngineShapes::CUBE);
        chunk.levels[level] = resources.add(std::move(cube), "test:chunk" + std::to_string(level));
    }
    chunk.material = resources.add(MaterialAsset{}, "test:ground");
    chunk.model    = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -2.0f, -10.0f));
    chunk.bounds   = {{-16.0f, -3.0f, -26.0f}, {16.0f, -1.0f, 6.0f}};
    chunk.width    = 32.0f;
    terrain.chunks.push_back(chunk);
    // Its plant in the terrain's space, which its placement puts in the world.
    const glm::mat4 placed = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, -2.0f));
    TerrainPlantDraw plant;
    plant.mesh         = resources.add(engineShape(EngineShapes::CUBE), "test:bush");
    plant.material     = resources.add(MaterialAsset{}, "test:leaf");
    plant.model        = glm::translate(glm::mat4(1.0f), glm::vec3(1.0f, -1.5f, -6.0f));
    plant.bounds       = {{0.5f, -2.0f, -6.5f}, {1.5f, -1.0f, -5.5f}};
    plant.maxDistance  = 50.0f;
    plant.levels[0]    = resources.add(engineShape(EngineShapes::CUBE), "test:bush:lod1");
    plant.levelFrom[0] = 30.0f;
    terrain.plants.push_back(plant);
    terrain.plantGroups.push_back({0, 1, 1, plant.bounds, 50.0f, 50.0f, 1, 0});
    terrain.placements.push_back({ground, placed, true, true, 1});
    seen.frame.terrain = &terrain;

    const Visibility& v    = seen.look();
    const RenderObjects& o = v.objects;
    REQUIRE(o.models.size() == 4);
    const auto sizes = {o.bounds.size(), o.draws.size(), o.skinFirst.size(), o.keys.size(),
                        o.bases.size(), o.levels.size(), o.fades.size(), v.entities.size()};
    for (const size_t size : sizes) CHECK(size == 4);

    for (const EntityId id : {moving, fixed}) {
        const int i = Seen::objectOf(v, id);
        REQUIRE(i >= 0);
        const glm::mat4 model = Transform::computeModelMatrix(scene.get<Transform>(id));
        const Math::AABB box  = Math::transform(model, resources.get(seen.cube).bounds);
        CHECK(o.models[i] == model);
        CHECK(o.bounds[i].min == box.min);
        CHECK(o.bounds[i].max == box.max);
        CHECK(o.draws[i] == ObjectDraw{seen.cube, seen.stone, 0, 0, false, id == fixed});
        CHECK(o.skinFirst[i] == 0u);
        CHECK(o.bases[i] == seen.cube);
    }
    // The terrain's before the meshes: its plant, then its chunk.
    CHECK(v.entities[0] == ground);
    CHECK(v.entities[1] == ground);
    CHECK(o.models[1] == chunk.model);
    CHECK(o.bounds[1].min == chunk.bounds.min);
    CHECK(o.bounds[1].max == chunk.bounds.max);
    CHECK(o.draws[1] == ObjectDraw{chunk.levels[0], chunk.material, 0, 0, false, true});
    CHECK(o.bases[1] == chunk.levels[0]);
    CHECK(o.models[0] == placed * plant.model);
    CHECK(o.bounds[0].min == glm::vec3(0.5f, -2.0f, -8.5f));
    CHECK(o.bounds[0].max == glm::vec3(1.5f, -1.0f, -7.5f));
    CHECK(o.draws[0] == ObjectDraw{plant.mesh, plant.material, 0, 0, false, true});
    CHECK(o.bases[0] == plant.mesh);
    // The levels each picks among, as the eye does: the chunk's past its finest, the plant's past its mesh.
    std::vector<ObjectLevel> coarser;
    for (uint32_t level = 1; level < TerrainChunks::LEVELS; ++level) {
        coarser.push_back({chunk.levels[level], TerrainChunks::levelFrom(level, chunk.width)});
    }
    CHECK(o.levels[1] == coarser);
    CHECK(o.levels[0] == (std::vector<ObjectLevel>{{plant.levels[0], 30.0f}}));
    for (const EntityId id : {moving, fixed}) CHECK(o.levels[Seen::objectOf(v, id)].empty());
    for (int i = 0; i < 4; ++i) CHECK(listed(o.visible, i));
    // Each named apart, and by the same name the next frame.
    const std::vector<uint64_t> keys(o.keys.begin(), o.keys.end());
    CHECK(std::set<uint64_t>(keys.begin(), keys.end()).size() == 4);
    seen.look();
    const PagedArray<uint64_t>& again = seen.frame.visibility->objects.keys;
    CHECK(std::vector<uint64_t>(again.begin(), again.end()) == keys);
}

TEST("a changed mesh is listed as changed, and as remade where more than its place did, a steady frame lists nothing, and a frame that compares nothing says all changed") {
    Seen seen;
    Scene& scene = seen.frame.scene;
    const EntityId crate = seen.mesh({0.0f, 0.0f, -10.0f});
    const EntityId still = seen.mesh({3.0f, 0.0f, -10.0f});
    const MaterialHandle brass = seen.frame.resources.add(MaterialAsset{}, "test:brass");
    MeshAsset sphere = engineShape(EngineShapes::SPHERE);
    const MeshHandle ball = seen.frame.resources.add(std::move(sphere), "test:ball");

    CHECK(seen.look().objects.allChanged);
    const Visibility& steady = seen.look();
    CHECK(!steady.objects.allChanged);
    CHECK(steady.objects.changed.empty());

    const std::vector<EntityId> none;
    const std::vector<EntityId> justCrate = {crate};
    using Lists = std::pair<std::vector<EntityId>, std::vector<EntityId>>;
    const auto listsAfter = [&](auto&& change) {
        change();
        const Visibility& v = seen.look();
        return Lists{Seen::entitiesOf(v, v.objects.changed), Seen::entitiesOf(v, v.objects.remade)};
    };
    const Lists moved{justCrate, none};
    const Lists remade{justCrate, justCrate};
    CHECK(listsAfter([&] { scene.get<Transform>(crate).position.x = 1.0f; }) == moved);
    CHECK(listsAfter([&] { scene.get<Transform>(crate).scale = glm::vec3(2.0f); }) == moved);
    CHECK(listsAfter([&] { scene.get<Mesh>(crate).material = brass; }) == remade);
    CHECK(listsAfter([&] { scene.get<Mesh>(crate).mesh = ball; }) == remade);
    CHECK(listsAfter([&] { scene.get<Mesh>(crate).castShadows = false; }) == remade);
    CHECK(listsAfter([&] { scene.add(crate, Hidden{}); }) == remade);
    CHECK(listsAfter([&] { scene.remove<Hidden>(crate); }) == remade);
    CHECK(listsAfter([&] { scene.get<Mesh>(crate).movable = false; }) == remade);
    CHECK(listsAfter([] {}) == Lists{});
    (void)still;

    // No camera for a frame: the one after compares nothing with it.
    scene.get<Camera>(seen.eye).active = false;
    CHECK(!seen.look().hasCamera);
    scene.get<Camera>(seen.eye).active = true;
    CHECK(seen.look().objects.allChanged);
    CHECK(!seen.look().objects.allChanged);
}

TEST("a fixed mesh given another mesh that shares the level of detail it draws is listed as remade, as what is baked from it and what it draws nearer change") {
    Seen seen;
    Scene& scene = seen.frame.scene;
    ResourceManager& resources = seen.frame.resources;
    const MeshHandle other  = resources.add(engineShape(EngineShapes::SPHERE), "test:other");
    const MeshHandle coarse = resources.add(engineShape(EngineShapes::CUBE), "test:coarse");
    const EntityId rock = seen.mesh({0.0f, 0.0f, -30.0f}, false);
    LOD lod;
    lod.levels.push_back({AssetRef<MeshAsset>(coarse), 10.0f});
    scene.add(rock, lod);
    seen.look();
    REQUIRE(seen.look().objects.changed.empty());
    const uint64_t kept = seen.frame.visibility->objects.fixedSerial;

    scene.get<Mesh>(rock).mesh = other;
    const Visibility& v = seen.look();
    const int object    = Seen::objectOf(v, rock);
    REQUIRE(object >= 0);
    REQUIRE(v.objects.draws[object].mesh == coarse);
    CHECK(v.objects.bases[object] == other);
    CHECK(listed(v.objects.changed, object));
    CHECK(listed(v.objects.remade, object));
    CHECK(v.objects.fixedSerial > kept);
}

TEST("a fixed mesh that draws another level of detail is listed as remade and leaves the fixed world as it was, in play and in an authoring host, and given another mesh as it does so it does not") {
    for (const bool authoring : {false, true}) {
        Seen seen;
        seen.frame.chrome.authoring = authoring;
        Scene& scene = seen.frame.scene;
        const MeshHandle coarse = seen.frame.resources.add(engineShape(EngineShapes::CUBE), "test:coarse");
        const MeshHandle other  = seen.frame.resources.add(engineShape(EngineShapes::CUBE), "test:other");
        const EntityId rock = seen.mesh({0.0f, 0.0f, -30.0f}, false);
        LOD lod;
        lod.levels.push_back({AssetRef<MeshAsset>(coarse), 20.0f});
        scene.add(rock, lod);
        seen.look();
        seen.look();
        const RenderObjects& o = seen.frame.visibility->objects;
        const int object = Seen::objectOf(*seen.frame.visibility, rock);
        REQUIRE(object >= 0);
        REQUIRE(o.draws[object].mesh == coarse);
        REQUIRE(o.changed.empty());
        const uint64_t kept = o.fixedSerial;

        scene.get<Transform>(seen.eye).position.z = -20.0f;
        seen.look();
        REQUIRE(o.draws[object].mesh == seen.cube);
        CHECK(listed(o.changed, object));
        CHECK(listed(o.remade, object));
        CHECK(o.fixedSerial == kept);

        scene.get<Transform>(seen.eye).position.z = 0.0f;
        scene.get<Mesh>(rock).mesh = other;
        seen.look();
        REQUIRE(o.draws[object].mesh == coarse);
        CHECK(listed(o.remade, object));
        CHECK(o.fixedSerial > kept);
    }
}

TEST("a fixed mesh's coarser levels are written as its LOD has them, its bias in their distances, one changed while the eye's pick stands lists it as remade within the frames that check what is cached, and made movable it has none") {
    for (const bool authoring : {false, true}) {
        Seen seen;
        seen.frame.chrome.authoring = authoring;
        const MeshHandle coarse = seen.frame.resources.add(engineShape(EngineShapes::CUBE), "test:coarse");
        const EntityId rock     = seen.mesh({0.0f, 0.0f, -30.0f}, false);
        LOD lod;
        lod.levels.push_back({AssetRef<MeshAsset>(coarse), 20.0f});
        lod.levels.push_back({AssetRef<MeshAsset>(), 1000.0f});
        lod.bias = 0.5f;
        seen.frame.scene.add(rock, lod);
        seen.look();
        seen.look();
        const RenderObjects& o = seen.frame.visibility->objects;
        const int object = Seen::objectOf(*seen.frame.visibility, rock);
        REQUIRE(object >= 0);
        REQUIRE(o.changed.empty());
        CHECK(o.levels[object] == (std::vector<ObjectLevel>{{coarse, 10.0f}, {seen.cube, 500.0f}}));

        seen.frame.scene.get<LOD>(rock).levels[1].fromDistance = 2000.0f;
        uint32_t remade = 0;
        for (uint32_t frame = 0; frame < VisibilitySystem::FIXED_CHECK_STRIDE; ++frame) {
            seen.look();
            remade += listed(o.remade, object) ? 1u : 0u;
        }
        CHECK(o.levels[object][1].from == 1000.0f);
        CHECK(remade == 1);

        seen.frame.scene.get<Mesh>(rock).movable = true;
        for (uint32_t frame = 0; frame <= VisibilitySystem::FIXED_CHECK_STRIDE; ++frame) seen.look();
        REQUIRE(!o.draws[object].fixed);
        CHECK(o.levels[object].empty());
    }
}

TEST("a fixed mesh hidden, made movable and shown again changes the fixed world as it hides and not as it shows") {
    Seen seen;
    Scene& scene = seen.frame.scene;
    const EntityId rock = seen.mesh({0.0f, 0.0f, -10.0f}, false);
    seen.look();
    const RenderObjects& o = seen.look().objects;
    const int object = Seen::objectOf(*seen.frame.visibility, rock);
    const uint64_t kept = o.fixedSerial;
    scene.add(rock, Hidden{});
    seen.look();
    const uint64_t hidden = o.fixedSerial;
    CHECK(hidden > kept);

    scene.get<Mesh>(rock).movable = true;
    seen.look();
    scene.remove<Hidden>(rock);
    seen.look();
    REQUIRE(listed(o.visible, object));
    CHECK(listed(o.remade, object));
    CHECK(o.fixedSerial == hidden);
}

TEST("a terrain's chunk is listed as remade as it draws another level or another terrain's chunk takes its index") {
    Seen seen;
    ResourceManager& resources = seen.frame.resources;
    TerrainFrame terrain;
    TerrainChunk chunk;
    chunk.entity = seen.frame.scene.createEntity();
    for (size_t level = 0; level < TerrainChunks::LEVELS; ++level) {
        chunk.levels[level] = resources.add(engineShape(EngineShapes::CUBE), "test:chunk" + std::to_string(level));
    }
    chunk.material = seen.stone;
    chunk.bounds   = {{-16.0f, -3.0f, -16.0f}, {16.0f, -1.0f, 16.0f}};
    chunk.width    = 32.0f;
    terrain.chunks.push_back(chunk);
    seen.frame.terrain = &terrain;
    glm::vec3& eye = seen.frame.scene.get<Transform>(seen.eye).position;
    eye = {0.0f, 2.0f, 5000.0f};
    seen.look();
    REQUIRE(seen.look().objects.changed.empty());
    const uint64_t kept = seen.frame.visibility->objects.fixedSerial;

    eye = {0.0f, 2.0f, 20.0f};
    const RenderObjects& nearer = seen.look().objects;
    REQUIRE(nearer.draws[0].mesh == chunk.levels[0]);
    CHECK(nearer.remade == std::vector<uint32_t>{0});
    // A level alone draws none of the fixed world's shadows again.
    CHECK(nearer.fixedSerial == kept);

    terrain.chunks[0].entity = seen.frame.scene.createEntity();
    const RenderObjects& renamed = seen.look().objects;
    CHECK(renamed.remade == std::vector<uint32_t>{0});
    CHECK(renamed.fixedSerial > kept);
}

TEST("a mesh spawned or gone beside a terrain's plants moves none of them, so none is listed as changed") {
    Seen seen;
    Scene& scene = seen.frame.scene;
    ResourceManager& resources = seen.frame.resources;
    seen.mesh({0.0f, 0.0f, -10.0f});
    const EntityId ground = scene.createEntity();
    TerrainFrame terrain;
    TerrainPlantDraw plant;
    plant.mesh        = resources.add(engineShape(EngineShapes::CUBE), "test:bush");
    plant.material    = resources.add(MaterialAsset{}, "test:leaf");
    plant.maxDistance = 50.0f;
    for (int p = 0; p < 4; ++p) {
        const float x = static_cast<float>(p);
        plant.model  = glm::translate(glm::mat4(1.0f), glm::vec3(x, -1.5f, -8.0f));
        plant.bounds = {{x - 0.5f, -2.0f, -8.5f}, {x + 0.5f, -1.0f, -7.5f}};
        terrain.plants.push_back(plant);
    }
    terrain.plantGroups.push_back(
        {0, 4, 4, {{-0.5f, -2.0f, -8.5f}, {3.5f, -1.0f, -7.5f}}, 50.0f, 50.0f, 1, 0}
    );
    terrain.placements.push_back({ground, glm::mat4(1.0f), true, true, 1});
    seen.frame.terrain = &terrain;
    seen.look();
    REQUIRE(seen.look().objects.changed.empty());

    const EntityId spawned  = seen.mesh({3.0f, 0.0f, -10.0f});
    const Visibility& grown = seen.look();
    CHECK(Seen::entitiesOf(grown, grown.objects.changed) == std::vector<EntityId>{spawned});
    scene.destroyEntity(spawned);
    const Visibility& shrunk = seen.look();
    bool plantsStill = true;
    for (const uint32_t o : shrunk.objects.changed) plantsStill = plantsStill && o >= 4u;
    CHECK(plantsStill);
}

TEST("a terrain hidden or gone, or its plants' space given back, moves no mesh, and the objects it leaves list nothing, until the terrains take more than they did") {
    Seen seen;
    ResourceManager& resources = seen.frame.resources;
    std::vector<EntityId> kept;
    for (int m = 0; m < 3; ++m) kept.push_back(seen.mesh({static_cast<float>(m), 0.0f, -10.0f}, false));
    const EntityId ground = seen.frame.scene.createEntity();
    TerrainFrame terrain;
    TerrainChunk chunk;
    chunk.entity = ground;
    chunk.levels.fill(seen.cube);
    chunk.material = seen.stone;
    chunk.width    = 4.0f;
    for (int c = 0; c < 4; ++c) {
        const glm::vec3 at(static_cast<float>(c) * 4.0f - 8.0f, -3.0f, -10.0f);
        chunk.model  = glm::translate(glm::mat4(1.0f), at);
        chunk.bounds = {at - glm::vec3(2.0f, 0.5f, 2.0f), at + glm::vec3(2.0f, 0.5f, 2.0f)};
        terrain.chunks.push_back(chunk);
    }
    TerrainPlantDraw plant;
    plant.mesh        = resources.add(engineShape(EngineShapes::CUBE), "test:bush");
    plant.material    = resources.add(MaterialAsset{}, "test:leaf");
    plant.maxDistance = 50.0f;
    for (int p = 0; p < 4; ++p) {
        const float x = static_cast<float>(p);
        plant.model  = glm::translate(glm::mat4(1.0f), glm::vec3(x, -1.5f, -8.0f));
        plant.bounds = {{x - 0.5f, -2.0f, -8.5f}, {x + 0.5f, -1.0f, -7.5f}};
        terrain.plants.push_back(plant);
    }
    terrain.plants.extend(8);
    terrain.plantGroups.push_back(
        {0, 4, 4, {{-0.5f, -2.0f, -8.5f}, {3.5f, -1.0f, -7.5f}}, 50.0f, 50.0f, 1, 0}
    );
    terrain.placements.push_back({ground, glm::mat4(1.0f), true, true, 1});
    seen.frame.terrain = &terrain;
    seen.look();
    REQUIRE(seen.look().objects.changed.empty());

    // Where each kept mesh is, that no mesh is listed as changed, and how many of the terrain's objects the scene lists.
    std::vector<int> at;
    for (const EntityId id : kept) at.push_back(Seen::objectOf(seen.look(), id));
    const auto meshesStay = [&](const Visibility& now) {
        bool still = now.meshFirst == 12u;
        for (size_t m = 0; m < kept.size(); ++m) {
            still = still && now.entities[at[m]] == kept[m] && at[m] == static_cast<int>(now.meshFirst + m);
        }
        for (const uint32_t o : now.objects.changed) still = still && now.entities[o] == ground;
        return still;
    };
    const auto groundListed = [&](const Visibility& now) {
        const std::vector<EntityId> drawn = Seen::entitiesOf(now, now.objects.scene);
        return std::count(drawn.begin(), drawn.end(), ground);
    };
    REQUIRE(groundListed(seen.look()) == 8);

    const std::vector<TerrainChunk> chunks = terrain.chunks;
    terrain.chunks.resize(2);
    const Visibility& hidden = seen.look();
    CHECK(meshesStay(hidden));
    CHECK(groundListed(hidden) == 6);
    CHECK(!hidden.objects.allChanged);

    terrain.plants.extend(4);
    const Visibility& givenBack = seen.look();
    CHECK(meshesStay(givenBack));
    CHECK(groundListed(givenBack) == 6);
    CHECK(seen.look().objects.changed.empty());

    terrain.plants.extend(8);
    terrain.chunks = chunks;
    const Visibility& back = seen.look();
    CHECK(meshesStay(back));
    CHECK(groundListed(back) == 8);

    // Past what they took, the meshes begin past them again, every one listed where it went.
    terrain.plants.extend(16);
    const Visibility& grown = seen.look();
    CHECK(grown.meshFirst == 20u);
    CHECK(grown.entities[20] == kept[0]);
    CHECK(listed(grown.objects.changed, 20));
    CHECK(groundListed(grown) == 8);
}

TEST("a terrain's plants pick their levels as the eye comes near and hand them over alike, their terrain still or moving every frame, from before the eye came or partway through") {
    Seen seen;
    ResourceManager& resources = seen.frame.resources;
    TerrainPlantDraw plant;
    plant.mesh         = resources.add(engineShape(EngineShapes::CUBE), "test:tuft");
    plant.material     = seen.stone;
    plant.maxDistance  = 1000.0f;
    plant.levels[0]    = resources.add(engineShape(EngineShapes::CUBE), "test:tuft_coarse");
    plant.levelFrom[0] = 40.0f;
    // Three terrains' groups alike in their own space: the first lies still, the second moves every frame, the third from partway through.
    constexpr uint32_t PLANTS = 4;
    TerrainFrame terrain;
    for (uint32_t t = 0; t < 3; ++t) {
        for (uint32_t p = 0; p < PLANTS; ++p) {
            const float x = static_cast<float>(p);
            plant.model  = glm::translate(glm::mat4(1.0f), glm::vec3(x, 0.0f, -15.0f));
            plant.bounds = {{x - 0.5f, -0.5f, -15.5f}, {x + 0.5f, 0.5f, -14.5f}};
            terrain.plants.push_back(plant);
        }
        const Math::AABB spans{{-0.5f, -0.5f, -15.5f}, {3.5f, 0.5f, -14.5f}};
        terrain.plantGroups.push_back({t * PLANTS, PLANTS, PLANTS, spans, 1000.0f, 1000.0f, 1, t});
        const float along    = 8.0f * static_cast<float>(t) - 10.0f;
        const glm::mat4 lies = glm::translate(glm::mat4(1.0f), glm::vec3(along, 0.0f, 0.0f));
        terrain.placements.push_back({seen.frame.scene.createEntity(), lies, true, true, 1});
    }
    seen.frame.terrain = &terrain;
    seen.frame.scene.get<Transform>(seen.eye).position = {0.0f, 2.0f, 200.0f};
    const auto move = [&](uint32_t t) {
        TerrainPlacement& placement = terrain.placements[t];
        placement.model = glm::translate(placement.model, glm::vec3(0.0f, 0.0f, -0.001f));
        ++placement.revision;
    };
    seen.step();
    move(1);
    seen.step();

    // Each frame from the one the eye comes over them to the hand-over's end, the moving groups draw what the still one does, each plant where its terrain lies.
    seen.frame.scene.get<Transform>(seen.eye).position = {0.0f, 2.0f, 0.0f};
    bool alike  = true;
    bool placed = true;
    bool said   = true;  // whether each plant that draws another level than the frame before is listed as remade
    bool handed = false;
    bool ended  = false;
    // The still group a third through its hand-over, from which the third group moves too.
    bool third = false;
    for (int f = 0; f < 1000 && !ended; ++f) {
        move(1);
        if (third) move(2);
        const PagedArray<ObjectDraw> before = seen.frame.visibility->objects.draws;
        const RenderObjects& o = seen.step().objects;
        for (uint32_t p = 0; p < 3 * PLANTS; ++p) {
            said = said && (o.draws[p].mesh == before[p].mesh || listed(o.remade, static_cast<int>(p)));
        }
        third = third || o.fades[0].amount >= 1.0f / 3.0f;
        ended = o.draws[0].mesh == plant.mesh && !o.fades[0].next;
        for (uint32_t p = 0; p < PLANTS; ++p) {
            handed = handed || (o.fades[p].next && o.fades[p].amount > 0.0f && o.fades[p].amount < 1.0f);
            for (uint32_t t = 1; t < 3; ++t) {
                const uint32_t q = t * PLANTS + p;
                alike = alike && o.draws[q].mesh == o.draws[p].mesh && o.fades[q].next == o.fades[p].next
                    && o.fades[q].amount == o.fades[p].amount && o.fades[q].taken == o.fades[p].taken;
                placed = placed && o.models[q] == terrain.placements[t].model * terrain.plants[q].model
                    && listed(o.visible, static_cast<int>(q)) && listed(o.scene, static_cast<int>(q));
            }
        }
    }
    REQUIRE(ended);
    CHECK(handed);
    CHECK(alike);
    CHECK(placed);
    CHECK(said);
    // Handed over whole: every plant draws its own mesh.
    const RenderObjects& done = seen.frame.visibility->objects;
    for (uint32_t p = 0; p < 3 * PLANTS; ++p) {
        CHECK(done.draws[p].mesh == plant.mesh);
        CHECK(!done.fades[p].next);
    }

    // Moved, its plants keep their names; placed for another entity, they take its.
    const std::vector<uint64_t> named(done.keys.begin(), done.keys.end());
    move(1);
    const Visibility& moved = seen.step();
    CHECK(std::vector<uint64_t>(moved.objects.keys.begin(), moved.objects.keys.end()) == named);
    terrain.placements[1].entity = seen.frame.scene.createEntity();
    ++terrain.placements[1].revision;
    const Visibility& renamed = seen.step();
    for (uint32_t p = 0; p < 3 * PLANTS; ++p) {
        const bool other = p / PLANTS == 1;
        CHECK((renamed.entities[p] == terrain.placements[1].entity) == other);
        CHECK((renamed.objects.keys[p] != named[p]) == other);
    }
    const std::vector<uint64_t> keys(renamed.objects.keys.begin(), renamed.objects.keys.end());
    CHECK(std::set<uint64_t>(keys.begin(), keys.end()).size() == keys.size());
}

TEST("a hidden terrain lists none of its plants, though a group of it is listed anew or it moves meanwhile, and the frame it shows lists each where it lies, at the level its distance picks") {
    Seen seen;
    ResourceManager& resources = seen.frame.resources;
    TerrainPlantDraw plant;
    plant.mesh         = resources.add(engineShape(EngineShapes::CUBE), "test:bush");
    plant.material     = seen.stone;
    plant.maxDistance  = 1000.0f;
    plant.levels[0]    = resources.add(engineShape(EngineShapes::CUBE), "test:bush_coarse");
    plant.levelFrom[0] = 40.0f;
    // Two groups of two plants, and room past them for the second to be listed again in.
    TerrainFrame terrain;
    for (int p = 0; p < 4; ++p) {
        const float x = static_cast<float>(p);
        plant.model  = glm::translate(glm::mat4(1.0f), glm::vec3(x, 0.0f, -10.0f));
        plant.bounds = {{x - 0.5f, -0.5f, -10.5f}, {x + 0.5f, 0.5f, -9.5f}};
        terrain.plants.push_back(plant);
    }
    terrain.plants.extend(8);
    const EntityId ground = seen.frame.scene.createEntity();
    const Math::AABB first{{-0.5f, -0.5f, -10.5f}, {1.5f, 0.5f, -9.5f}};
    const Math::AABB second{{1.5f, -0.5f, -10.5f}, {3.5f, 0.5f, -9.5f}};
    terrain.plantGroups.push_back({0, 2, 2, first, 1000.0f, 1000.0f, 1, 0});
    terrain.plantGroups.push_back({2, 2, 2, second, 1000.0f, 1000.0f, 2, 0});
    terrain.placements.push_back({ground, glm::mat4(1.0f), true, true, 1});
    seen.frame.terrain = &terrain;
    const auto groundListed = [&](const Visibility& now) {
        const std::vector<EntityId> drawn = Seen::entitiesOf(now, now.objects.scene);
        return std::count(drawn.begin(), drawn.end(), ground);
    };
    REQUIRE(groundListed(seen.step()) == 4);
    REQUIRE(seen.step().objects.changed.empty());

    TerrainPlacement& placement = terrain.placements[0];
    placement.shown = false;
    ++placement.revision;
    const uint64_t before    = seen.frame.visibility->objects.fixedSerial;
    const Visibility& hidden = seen.step();
    CHECK(groundListed(hidden) == 0);
    CHECK(hidden.objects.visible.empty());
    CHECK(hidden.objects.changed.size() == 4u);
    CHECK(hidden.objects.fixedSerial > before);
    const Visibility& still = seen.step();
    CHECK(groundListed(still) == 0);
    CHECK(still.objects.changed.empty());

    // Hidden, the second group listed again past the first's run, and the terrain moved, its eye now far: nothing is listed, and nothing changes.
    for (uint32_t p = 0; p < 2; ++p) terrain.plants[4 + p] = terrain.plants[2 + p];
    terrain.plantGroups[1].first    = 4;
    terrain.plantGroups[1].revision = 3;
    placement.model                 = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, -100.0f));
    ++placement.revision;
    const Visibility& moved = seen.step();
    CHECK(groundListed(moved) == 0);
    CHECK(moved.objects.changed.empty());

    // Shown: each plant listed where its terrain lies, drawn whole at the level that far picks, none handed over; the slots the second group left list nothing.
    placement.shown = true;
    ++placement.revision;
    const Visibility& shown = seen.step();
    CHECK(groundListed(shown) == 4);
    for (const uint32_t p : {0u, 1u, 4u, 5u}) {
        CHECK(listed(shown.objects.visible, static_cast<int>(p)));
        CHECK(shown.objects.models[p] == placement.model * terrain.plants[p].model);
        CHECK(shown.objects.draws[p] == ObjectDraw{plant.levels[0], plant.material, 0, 0, false, true});
        CHECK(shown.objects.bases[p] == plant.mesh);
        CHECK(!shown.objects.fades[p].next);
    }
    CHECK(!listed(shown.objects.scene, 2));
    CHECK(!listed(shown.objects.scene, 3));
}

TEST("a plant fades out over the band before its layer's reach, both its levels alike across a hand-over, and still casts its shadow past it") {
    Seen seen;
    constexpr float REACH = 40.0f;
    constexpr float BAND  = Culling::FADE_BAND;
    TerrainPlantDraw plant;
    plant.mesh         = seen.cube;
    plant.material     = seen.stone;
    plant.bounds       = {glm::vec3(-0.1f), glm::vec3(0.1f)};
    plant.maxDistance  = REACH;
    plant.castShadows  = true;
    plant.levels[0]    = seen.frame.resources.add(engineShape(EngineShapes::CUBE), "test:tuft_coarse");
    plant.levelFrom[0] = 30.0f;
    TerrainFrame terrain;
    terrain.plants.push_back(plant);
    terrain.plantGroups.push_back({0, 1, 1, plant.bounds, REACH, REACH, 1, 0});
    terrain.placements.push_back({seen.frame.scene.createEntity(), glm::mat4(1.0f), true, true, 1});
    seen.frame.terrain = &terrain;
    // Where the plant's reach is @p over times its distance, as the cull counts it.
    const auto stand = [&](float over) { seen.frame.scene.get<Transform>(seen.eye).position.z = REACH / over; };
    const auto drawnAt = [&](float over) {
        stand(over);
        const RenderObjects& o = seen.look().objects;
        return listed(o.visible, 0) ? 1.0f - o.fades[0].amount : 0.0f;
    };

    CHECK(drawnAt(2.0f) == 1.0f);
    CHECK_NEAR(drawnAt(1.0f + 0.5f * BAND), 0.5f, 1e-3f);
    // Steps too short for its group to pick a level again.
    CHECK(drawnAt(1.0f + 1.1f * BAND) == 1.0f);
    CHECK_NEAR(drawnAt(1.0f + 0.1f * BAND), 0.1f, 1e-3f);
    // Listed anew there, as when its ground is painted, and then at rest.
    ++terrain.plantGroups[0].revision;
    CHECK_NEAR(drawnAt(1.0f + 0.1f * BAND), 0.1f, 1e-3f);
    CHECK_NEAR(drawnAt(1.0f + 0.1f * BAND), 0.1f, 1e-3f);
    CHECK(seen.frame.visibility->objects.changed.empty());
    CHECK(drawnAt(0.99f) == 0.0f);
    CHECK(listed(seen.frame.visibility->objects.scene, 0));

    // Its level changes there too: half of it stays undrawn, and of the other half the new level takes ever more. The clock's first frame takes no time, so it is run before.
    seen.step();
    REQUIRE(drawnAt(2.0f) == 1.0f);
    stand(1.0f + 0.5f * BAND);
    bool  half  = true;
    bool  rises = true;
    float taken = 0.0f;
    ObjectFade fade;
    for (int f = 0; f < 1000; ++f) {
        fade = seen.step().objects.fades[0];
        half = half && std::abs(fade.amount - fade.taken - 0.5f) < 1e-3f;
        if (!fade.next) break;
        rises = rises && fade.next == plant.levels[0] && fade.taken >= taken;
        taken = fade.taken;
    }
    CHECK(half);
    CHECK(rises);
    CHECK(taken > 0.4f);
    CHECK(!fade.next);
    CHECK(seen.frame.visibility->objects.draws[0].mesh == plant.levels[0]);
}

TEST("the cull sees and fades each plant as a test of every plant does while the eye walks and turns, a group wholly in view and drawn whole untested, one out of view passed over") {
    Seen seen;
    ResourceManager& resources = seen.frame.resources;
    const MeshHandle bush = resources.add(engineShape(EngineShapes::CUBE), "test:bush");
    const MaterialHandle leaf = resources.add(MaterialAsset{}, "test:leaf");

    // A terrain turned and moved off the eye's start: 16 x 16 groups 8 m apart, each 32 plants of its square reaching 10 to 70 m, some groups all far-reaching.
    const glm::mat4 placed = glm::translate(glm::mat4(1.0f), glm::vec3(5.0f, 0.0f, -3.0f))
        * glm::rotate(glm::mat4(1.0f), 0.4f, glm::vec3(0.0f, 1.0f, 0.0f));
    std::mt19937 random(7);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    TerrainFrame terrain;
    terrain.placements.push_back({seen.frame.scene.createEntity(), placed, true, true, 1});
    const int side     = 16;
    const uint32_t per = 32;
    uint64_t revision  = 1;
    for (int gz = 0; gz < side; ++gz) {
        for (int gx = 0; gx < side; ++gx) {
            TerrainPlantGroup group;
            group.first = static_cast<uint32_t>(terrain.plants.size());
            group.room  = per;
            const bool far = (gx + gz) % 5 == 0;
            for (uint32_t p = 0; p < per; ++p) {
                const float x = static_cast<float>(gx) * 8.0f - 64.0f + 8.0f * unit(random);
                const float z = static_cast<float>(gz) * 8.0f - 64.0f + 8.0f * unit(random);
                const float s = 0.2f + 0.8f * unit(random);

                TerrainPlantDraw plant;
                plant.mesh        = bush;
                plant.material    = leaf;
                plant.model       = glm::translate(glm::mat4(1.0f), glm::vec3(x, 0.0f, z));
                plant.bounds      = {glm::vec3(x, 0.0f, z) - 0.5f * s, glm::vec3(x, 0.0f, z) + 0.5f * s};
                plant.maxDistance = far ? 500.0f : 10.0f + 60.0f * unit(random);
                terrain.plants.push_back(plant);
                if (group.count == 0) {
                    group.bounds           = plant.bounds;
                    group.leastMaxDistance = plant.maxDistance;
                }
                group.bounds.expand(plant.bounds);
                group.maxDistance      = std::max(group.maxDistance, plant.maxDistance);
                group.leastMaxDistance = std::min(group.leastMaxDistance, plant.maxDistance);
                ++group.count;
            }
            group.revision = ++revision;
            terrain.plantGroups.push_back(group);
        }
    }
    seen.frame.terrain = &terrain;

    int wrong     = 0;
    int misdrawn  = 0;
    int fading    = 0;
    int wholly    = 0;
    int outOfView = 0;
    const int walks = 300;
    for (int f = 0; f < walks; ++f) {
        // A loop through the groups, turning, now and then looking up and away from all of them, and now and then a group listed again.
        const float t  = static_cast<float>(f) / static_cast<float>(walks) * glm::two_pi<float>();
        Transform& eye = seen.frame.scene.get<Transform>(seen.eye);
        eye.position = {50.0f * std::cos(t), 1.5f + (f % 97 < 20 ? 30.0f : 0.0f), 50.0f * std::sin(2.0f * t)};
        const float pitch = f % 71 < 10 ? 1.4f : -0.15f;
        eye.rotation = glm::angleAxis(3.0f * t, glm::vec3(0.0f, 1.0f, 0.0f))
            * glm::angleAxis(pitch, glm::vec3(1.0f, 0.0f, 0.0f));
        if (f % 37 == 0) terrain.plantGroups[(f * 13) % terrain.plantGroups.size()].revision = ++revision;

        const Visibility& v = seen.look();
        const Math::Frustum frustum = Math::extractFrustum(v.camera.viewProjection);
        const glm::vec3 at = v.camera.position;
        std::set<uint32_t> expected;
        for (const TerrainPlantGroup& group : terrain.plantGroups) {
            const Math::AABB box = Math::transform(placed, group.bounds);
            const glm::vec3 far  = glm::max(glm::abs(at - box.min), glm::abs(at - box.max));
            const bool inView    = Math::frustumIntersectsAABB(frustum, box);
            wholly    += inView && Math::frustumContainsAABB(
                frustum,
                box
            ) && glm::length(far) * Culling::WHOLE <= group.leastMaxDistance;
            outOfView += !inView;
            for (uint32_t p = group.first; p < group.first + group.count; ++p) {
                const TerrainPlantDraw& plant = terrain.plants[p];
                const Math::AABB world = Math::transform(placed, plant.bounds);
                const glm::vec3 center = 0.5f * (world.min + world.max);
                const float away = glm::distance(center, at);
                const bool reached = away <= plant.maxDistance;
                if (!reached || !Math::frustumIntersectsAABB(frustum, world)) continue;
                expected.insert(p);
                // Whole up to the band before its reach, and not drawn at all past it.
                const float shown = std::min((plant.maxDistance / away - 1.0f) / Culling::FADE_BAND, 1.0f);
                fading   += shown < 1.0f;
                misdrawn += std::abs(1.0f - v.objects.fades[p].amount - shown) > 1e-4f;
            }
        }
        std::set<uint32_t> got;
        for (const uint32_t i : v.objects.visible) {
            if (i < terrain.plants.size()) got.insert(i);
        }
        wrong += got != expected;
    }
    // Both short cuts were taken, often, and many plants were fading.
    REQUIRE(wholly > walks);
    REQUIRE(outOfView > walks);
    REQUIRE(fading > walks);
    CHECK(wrong == 0);
    CHECK(misdrawn == 0);
}

TEST("a world with no camera says so once it has run, not while it is on its way in under the splash") {
    Seen seen;
    seen.frame.scene.get<Camera>(seen.eye).active = false;
    seen.frame.tick(seen.cull);

    seen.frame.sceneChange.setSplashShows(true);
    CHECK(!seen.look().hasCamera);
    CHECK(countInLog("No active camera found for visibility") == 0);

    seen.frame.sceneChange.setSplashShows(false);
    seen.look();
    CHECK(countInLog("No active camera found for visibility") == 1);
}
