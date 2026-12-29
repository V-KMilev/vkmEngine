// The Create menu: where a new entity stands, and the assets it shares.

#include <cmath>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>

#include <glm/gtc/quaternion.hpp>

#include "actions/asset_actions.h"
#include "actions/create_entity.h"
#include "actions/edit_actions.h"
#include "base/math/axes.h"
#include "base/math/rotation.h"
#include "ecs/component/effect/decal.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/light/light.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "io/asset/engine_assets.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "engine_defaults.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_names.h"
#include "io/asset/material_file.h"
#include "io/asset/texture_uses.h"
#include "io/project/roots.h"
#include "io/scene/prefab.h"
#include "io/scene/scene_names.h"
#include "io/scene/scene_serializer.h"
#include "system/async_loader/async_loader_system.h"
#include "undo/component_edit.h"
#include "view/editor_viewpoint.h"

#include "editor/desk.h"
#include "harness/art.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Engine::EditorActions;
namespace Physics = Vkm::Physics;
namespace fs = std::filesystem;

namespace {

void look(Desk& desk, const glm::vec3& from, const glm::vec3& at, float focus = 10.0f) {
    ViewAim& aim = desk.state.shell.viewAim;
    aim.ray      = {from, glm::normalize(at - from)};
    aim.rotation = glm::quatLookAt(aim.ray.direction, glm::vec3(0.0f, 1.0f, 0.0f));
    aim.focus    = focus;
    aim.known    = true;
}

EntityId block(Desk& desk, const glm::vec3& center, const glm::vec3& size) {
    const EntityId id = createEntity(desk.ec, EntityKind::Cube);
    {
        EditScope<Transform> pose(desk.ec, id, "Edit Transform");
        pose->position = center;
        pose->scale    = size;
    }
    desk.state.document.commands.endGesture();
    return id;
}

EntityId slab(Desk& desk, float top) { return block(desk, {0.0f, top - 0.5f, 0.0f}, {20.0f, 1.0f, 20.0f}); }

glm::vec3 at(Desk& desk, EntityId id) { return desk.scene().get<Transform>(id).position; }

} // namespace

TEST("a new entity stands on the first surface the view looks at, in front of a wall and under a ceiling, else on the ground near it, else ahead") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    const auto placeOf = [&](EntityKind kind) {
        const glm::vec3 place = at(desk, createEntity(desk.ec, kind));
        desk.state.document.commands.endGesture();
        undo(desk.ec);
        return place;
    };
    look(desk, {0.0f, 5.0f, 8.0f}, {0.0f, 0.0f, 0.0f});
    // In an empty scene it is at the origin until it is placed, where the view looks. A Character's mesh is on an entity under it.
    CHECK_NEAR(placeOf(EntityKind::Cube), glm::vec3(0.0f, 0.5f, 0.0f), 1e-4f);
    CHECK_NEAR(placeOf(EntityKind::Character), glm::vec3(0.0f), 1e-4f);

    slab(desk, 0.0f);
    const EntityId shelf = createEntity(desk.ec, EntityKind::Cube);
    {
        EditScope<Transform> pose(desk.ec, shelf, "Edit Transform");
        pose->position = {0.0f, 2.0f, 2.0f};
        pose->scale    = {4.0f, 1.0f, 4.0f};
    }

    look(desk, {0.0f, 10.0f, 10.0f}, {0.0f, 0.0f, 0.0f});
    const EntityId onShelf = createEntity(desk.ec, EntityKind::Cube);
    CHECK_NEAR(at(desk, onShelf), glm::vec3(0.0f, 3.0f, 2.5f), 1e-4f);
    look(desk, {0.0f, 10.0f, -10.0f}, {3.0f, 0.0f, 0.0f});
    const EntityId onFloor = createEntity(desk.ec, EntityKind::Cube);
    CHECK_NEAR(at(desk, onFloor), glm::vec3(3.0f, 0.5f, 0.0f), 1e-4f);

    // Beside the floor it lands on the ground plane as far as what the focus frames reaches, else ahead at the focus.
    look(desk, {100.0f, 3.0f, 0.0f}, {97.0f, 0.0f, 0.0f});
    const EntityId onGround = createEntity(desk.ec, EntityKind::Cube);
    CHECK_NEAR(at(desk, onGround), glm::vec3(97.0f, 0.5f, 0.0f), 1e-4f);
    const float edge = glm::length(glm::vec3(30.0f, 30.0f, 0.0f)) / EditorViewpoint::FRAMED_FARTHEST;
    look(desk, {100.0f, 30.0f, 0.0f}, {70.0f, 0.0f, 0.0f}, edge * 1.01f);
    CHECK_NEAR(at(desk, createEntity(desk.ec, EntityKind::PointLight)), glm::vec3(70.0f, Light::LAMP_HEIGHT, 0.0f), 1e-4f);
    look(desk, {100.0f, 30.0f, 0.0f}, {70.0f, 0.0f, 0.0f}, edge * 0.99f);
    const EntityId far = createEntity(desk.ec, EntityKind::PointLight);
    CHECK_NEAR(glm::length(at(desk, far) - glm::vec3(100.0f, 30.0f, 0.0f)), edge * 0.99f, 1e-3f);
    look(desk, {50.0f, 1.0f, 0.0f}, {50.0f, 2.0f, 1.0f}, 7.0f);
    const EntityId above = createEntity(desk.ec, EntityKind::PointLight);
    CHECK_NEAR(
        at(desk, above),
        glm::vec3(50.0f, 1.0f, 0.0f) + glm::normalize(glm::vec3(0.0f, 1.0f, 1.0f)) * 7.0f,
        1e-4f
    );

    // A wall whose face is at x = 200, looked at high up and just above the ground.
    block(desk, {200.5f, 5.0f, 0.0f}, {1.0f, 10.0f, 10.0f});
    look(desk, {190.0f, 6.0f, 0.0f}, {200.0f, 6.0f, 0.0f});
    CHECK_NEAR(placeOf(EntityKind::Cube), glm::vec3(199.5f, 6.5f, 0.0f), 1e-4f);
    CHECK_NEAR(placeOf(EntityKind::Character), glm::vec3(199.7f, 6.0f, 0.0f), 1e-4f);
    const EntityId lamp = createEntity(desk.ec, EntityKind::PointLight);
    const float bulb    = desk.scene().get<Light>(lamp).sourceRadius;
    CHECK_NEAR(at(desk, lamp), glm::vec3(200.0f - bulb, 6.0f, 0.0f), 1e-4f);
    look(desk, {190.0f, 3.0f, 0.0f}, {200.0f, 0.3f, 0.0f});
    CHECK_NEAR(placeOf(EntityKind::Cube), glm::vec3(199.5f, 0.5f, 0.0f), 1e-4f);

    // A ceiling whose underside is at y = 4.5, and a cube looked at as the first one of a new scene is.
    block(desk, {220.0f, 5.0f, 0.0f}, {10.0f, 1.0f, 10.0f});
    look(desk, {218.0f, 1.0f, 0.0f}, {220.0f, 4.5f, 0.0f});
    CHECK_NEAR(placeOf(EntityKind::Cube), glm::vec3(220.0f, 4.0f, 0.0f), 1e-4f);
    block(desk, {240.0f, 0.0f, 0.0f}, glm::vec3(1.0f));
    look(desk, {240.0f, 2.0f, 6.0f}, {240.0f, 0.0f, 0.0f});
    CHECK_NEAR(placeOf(EntityKind::Cube), glm::vec3(240.0f, 0.5f, 1.0f), 1e-4f);
}

TEST("a camera takes the view's pose and is the game's only when the scene has none, and ground and sea stay at the origin") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    look(desk, {4.0f, 3.0f, 9.0f}, {0.0f, 0.0f, 0.0f});

    const EntityId first = createEntity(desk.ec, EntityKind::Camera);
    CHECK(at(desk, first) == desk.state.shell.viewAim.ray.origin);
    CHECK_NEAR(
        Math::computeForward(scene.get<Transform>(first).rotation),
        desk.state.shell.viewAim.ray.direction,
        1e-5f
    );
    CHECK(scene.get<Camera>(first).active);
    const EntityId second = createEntity(desk.ec, EntityKind::Camera);
    CHECK(!scene.get<Camera>(second).active);

    const EntityId ground = createEntity(desk.ec, EntityKind::Terrain);
    const EntityId sea    = createEntity(desk.ec, EntityKind::Sea);
    CHECK(at(desk, ground) == glm::vec3(0.0f));
    CHECK(at(desk, sea) == glm::vec3(0.0f));

    const EntityId child = createEntity(desk.ec, EntityKind::PointLight, second);
    CHECK(scene.get<Hierarchy>(child).parent() == second);
    CHECK(at(desk, child) == glm::vec3(0.0f));
    undo(desk.ec);
    redo(desk.ec);
    REQUIRE(scene.liveAt(child.slot()));
    CHECK(scene.get<Hierarchy>(scene.liveAt(child.slot())).parent() == second);
}

TEST("a new water lies a little over what is below it wherever the view looks, and can be stood on once it is frozen over") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const auto lies = [&] {
        const float height = at(desk, createEntity(desk.ec, EntityKind::Water)).y;
        undo(desk.ec);
        return height;
    };
    look(desk, {0.0f, 2.0f, 8.0f}, {0.0f, 2.0f, 0.0f});
    CHECK_NEAR(lies(), 0.05f, 1e-4f);
    slab(desk, 1.0f);
    CHECK_NEAR(lies(), 1.05f, 1e-4f);
    look(desk, {0.0f, 6.0f, 8.0f}, {0.0f, 1.0f, 0.0f});
    CHECK_NEAR(lies(), 1.05f, 1e-4f);

    const EntityId water = createEntity(desk.ec, EntityKind::Water);
    CHECK(scene.get<Rigidbody>(water).motion == Physics::Motion::Static);
    const Collider& ice = scene.get<Collider>(water);
    REQUIRE(ice.parts.size() == 1u);
    CHECK(ice.parts[0].shape == ColliderShape::Mesh);
    CHECK(ice.parts[0].mesh == scene.get<Mesh>(water).mesh);
    CHECK(!ice.isTrigger);
}

TEST("primitives share one mesh and one material, and one given its own material leaves the rest") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    ResourceManager& resources = desk.resources();
    const EntityId a = createEntity(desk.ec, EntityKind::Cube);
    const EntityId b = createEntity(desk.ec, EntityKind::Cube);
    const EntityId c = createEntity(desk.ec, EntityKind::Cube);
    const MaterialHandle shared = scene.get<Mesh>(a).material;
    CHECK(scene.get<Mesh>(b).mesh == scene.get<Mesh>(a).mesh);
    CHECK(scene.get<Mesh>(c).mesh == scene.get<Mesh>(a).mesh);
    CHECK(scene.get<Mesh>(b).material == shared);
    CHECK(scene.get<Mesh>(c).material == shared);

    const std::string sharedName = resources.get(shared).name();
    const MaterialHandle own     = forkMaterial(desk.ec, b, shared);
    REQUIRE(own);
    CHECK(own != shared);
    CHECK(scene.get<Mesh>(b).material == own);
    CHECK(scene.get<Mesh>(a).material == shared);
    CHECK(scene.get<Mesh>(c).material == shared);
    CHECK(resources.get(shared).name() == sharedName);
    resources.edit(own).roughness = 0.1f;
    CHECK(resources.get(shared).roughness != 0.1f);

    // A copy of a copy gets a number, not "copy copy".
    CHECK(resources.get(own).name() == "assets/materials/Material.material");
    const MaterialHandle named = copyMaterial(resources, shared, "Brick");
    const MaterialHandle brick = forkMaterial(desk.ec, c, named);
    const MaterialHandle more  = forkMaterial(desk.ec, c, brick);
    CHECK(resources.get(brick).name() == "assets/materials/Brick copy.material");
    CHECK(resources.get(more).name() == "assets/materials/Brick copy (2).material");

    const MaterialHandle made  = createNewMaterial(resources, desk.state);
    const MaterialHandle again = createNewMaterial(resources, desk.state);
    CHECK(resources.get(made).name() == "assets/materials/Material (2).material");
    CHECK(resources.get(again).name() == "assets/materials/Material (3).material");
}

TEST("a mesh placed from its tile wears the material its model file gave it, and a mesh of no file the default") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    ResourceManager& resources = desk.resources();
    const MaterialHandle cloth = resources.add(MaterialAsset{}, "assets/models/chair.gltf:mat0");
    MeshAsset chair = engineShape(EngineShapes::CUBE);
    chair.material = "assets/models/chair.gltf:mat0";
    const MeshHandle dressed = resources.add(std::move(chair), "assets/models/chair.gltf:mesh0");
    MeshAsset bare = engineShape(EngineShapes::CUBE);
    bare.material.clear();
    const MeshHandle shape = resources.add(std::move(bare), "test:bare");

    const EntityId placed = placeAsset(desk.ec, AssetType::Mesh, dressed.key, {});
    REQUIRE(placed);
    CHECK(scene.get<Mesh>(placed).material == cloth);
    const EntityId plain = placeAsset(desk.ec, AssetType::Mesh, shape.key, {});
    REQUIRE(plain);
    CHECK(scene.get<Mesh>(plain).material == resources.findByName<MaterialAsset>(EngineDefaults::MATERIAL));
}

TEST("Create gives each physics entity the shape and the look that it needs, in one step") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId cube  = createEntity(desk.ec, EntityKind::Cube);
    const EntityId block = createEntity(desk.ec, EntityKind::StaticBody);
    const EntityId zone  = createEntity(desk.ec, EntityKind::Trigger);
    for (const EntityId body : {block, zone}) {
        REQUIRE(scene.has<Rigidbody>(body));
        CHECK(scene.get<Rigidbody>(body).motion == Physics::Motion::Static);
        REQUIRE(scene.has<Collider>(body));
        REQUIRE(scene.get<Collider>(body).parts.size() == 1u);
        CHECK(scene.get<Collider>(body).isTrigger == (body == zone));
    }
    REQUIRE(scene.has<Mesh>(block));
    CHECK(scene.get<Mesh>(block).mesh == scene.get<Mesh>(cube).mesh);
    CHECK(!scene.get<Mesh>(block).movable);
    CHECK(scene.get<Collider>(block).parts[0].shape == ColliderShape::Box);
    CHECK(scene.get<Collider>(block).parts[0].halfExtents == glm::vec3(0.5f));
    CHECK(!scene.has<Mesh>(zone));

    desk.state.document.commands.endGesture();
    const EntityId walker = createEntity(desk.ec, EntityKind::Character);
    REQUIRE(scene.has<Collider>(walker));
    const ColliderPart& capsule = scene.get<Collider>(walker).parts[0];
    const Hierarchy* link = scene.tryGet<Hierarchy>(walker);
    REQUIRE(link != nullptr);
    const EntityId body = link->firstChild();
    REQUIRE(scene.has<Mesh>(body));
    CHECK(scene.get<Transform>(body).position == capsule.center);
    // The engine's unit cylinder, scaled to fit the capsule.
    const Math::AABB bounds = desk.resources().get(scene.get<Mesh>(body).mesh).bounds;
    const glm::vec3 scale = scene.get<Transform>(body).scale;
    const float height = (bounds.max.y - bounds.min.y) * scale.y;
    CHECK(std::abs(height - 2.0f * (capsule.halfHeight + capsule.radius)) < 1e-4f);
    CHECK(std::abs(bounds.max.x * scale.x - capsule.radius) < 1e-4f);

    desk.state.document.commands.endGesture();
    for (const EntityId made : {walker, zone, block}) {
        undo(desk.ec);
        CHECK(!scene.isAlive(made));
    }
    CHECK(!scene.isAlive(body));
    CHECK(scene.isAlive(cube));
}

TEST("Drop to Ground rests what is selected on the surface that shows below it or that it is sunk into, as one step") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    slab(desk, 1.0f);
    look(desk, {30.0f, 20.0f, 0.0f}, {30.0f, 30.0f, 0.0f}, 5.0f);
    const EntityId high = createEntity(desk.ec, EntityKind::Cube);
    const EntityId bulb = createEntity(desk.ec, EntityKind::Sphere, high);
    look(desk, {5.0f, 600.0f, 5.0f}, {5.0f, 610.0f, 5.0f}, 5.0f);
    const EntityId over = createEntity(desk.ec, EntityKind::Cube);
    // Its middle is under the slab's top.
    const EntityId sunk     = block(desk, {-5.0f, 0.9f, -5.0f}, glm::vec3(1.0f));
    const glm::vec3 highWas = at(desk, high);

    desk.state.document.selection.select(high);
    desk.state.document.selection.add(over);
    desk.state.document.selection.add(sunk);
    dropToGround(desk.ec);
    // Beside the slab the ground is the grid, and over the slab it is the slab's top.
    CHECK_NEAR(at(desk, high).y, 0.5f, 1e-4f);
    CHECK_NEAR(at(desk, over).y, 1.5f, 1e-4f);
    CHECK_NEAR(at(desk, sunk).y, 1.5f, 1e-4f);
    CHECK_NEAR(glm::vec3(HierarchyOperations::computeWorldMatrix(scene, bulb)[3]).y, 0.5f, 1e-4f);
    undo(desk.ec);
    CHECK(at(desk, high) == highWas);
    CHECK(at(desk, over).y > 600.0f);

    const EntityId ground = createEntity(desk.ec, EntityKind::Terrain);
    desk.state.document.commands.endGesture();
    scene.get<Transform>(ground).position = {0.0f, 3.0f, 0.0f};
    desk.state.document.selection.select(over);
    dropToGround(desk.ec);
    CHECK_NEAR(at(desk, over).y, 3.5f, 1e-3f);
    undo(desk.ec);
    setHidden(scene, ground, true);
    dropToGround(desk.ec);
    CHECK_NEAR(at(desk, over).y, 1.5f, 1e-3f);

    // What stands on it, a mirrored thing too, is no ground.
    for (const float side : {1.0f, -1.0f}) {
        const EntityId under = block(desk, {30.0f * side, 2.5f, 9.0f}, glm::vec3(1.0f));
        const EntityId on    = block(desk, {30.0f * side, 3.5f, 9.0f}, {side, 1.0f, 1.0f});
        desk.state.document.selection.select(under);
        desk.state.document.selection.add(on);
        dropToGround(desk.ec);
        CHECK_NEAR(at(desk, under).y, 0.5f, 1e-4f);
        CHECK_NEAR(at(desk, on).y, 1.5f, 1e-4f);
    }

    // A level that is one mesh, whose beam lies on the crate, still has its floor below: 5 m up, under a beam at 8.
    const EntityId level = block(desk, {60.0f, 0.0f, 0.0f}, glm::vec3(1.0f));
    const EntityId crate = block(desk, {60.0f, 7.5f, 0.0f}, glm::vec3(1.0f));
    const MeshAsset& cube = desk.resources().get(scene.get<Mesh>(level).mesh);
    MeshAsset both;
    for (const float center : {4.5f, 8.5f}) {
        const auto first = static_cast<uint32_t>(both.vertices.size());
        for (Vertex vertex : cube.vertices) {
            vertex.position.y += center;
            both.vertices.push_back(vertex);
        }
        for (const uint32_t index : cube.indices) both.indices.push_back(first + index);
    }
    both.computeAndSetBounds();
    const MeshHandle room = desk.resources().add(std::move(both), "test:room");
    scene.get<Mesh>(level).mesh = room;
    desk.state.document.selection.select(crate);
    dropToGround(desk.ec);
    CHECK_NEAR(at(desk, crate).y, 5.5f, 1e-4f);
}

TEST("the first Create of a shape takes its file into the project, so that a scene of shapes opens again whole") {
    const fs::path root = openProject();
    // The project's own file at the path where the engine has its sphere: a box 2 m wide.
    const std::string own = boxGlb({-1.0f, -1.0f, -1.0f}, {1.0f, 1.0f, 1.0f});
    writeText(root / EngineShapes::SPHERE, own);

    Bench bench;
    Desk& desk = bench.desk;
    ResourceManager& resources = desk.resources();
    const EntityId cube = createEntity(desk.ec, EntityKind::Cube);
    const std::string file = EngineShapes::CUBE;
    CHECK(readText(root / file) == readText(AssetFolder::engine().resolve(file)));
    CHECK(fs::exists(root / EngineDefaults::MATERIAL));
    // The table row was copied too, so nothing was cooked.
    const std::optional<TableRow> row = AssetFolder::project().find(AssetName::mesh(file, 0), "");
    REQUIRE(row.has_value());
    CHECK(AssetFolder::project().isCurrent(*row));
    CHECK(fs::exists(AssetFolder::project().cookedFile(row->cooked)));
    const MeshAsset& mesh = resources.get(desk.scene().get<Mesh>(cube).mesh);
    CHECK(!mesh.loading);
    CHECK(mesh.name() == AssetName::mesh(file, 0));
    CHECK_NEAR(mesh.bounds.min, glm::vec3(-0.5f), 1e-5f);

    const EntityId sphere = createEntity(desk.ec, EntityKind::Sphere);
    CHECK(readText(root / EngineShapes::SPHERE) == own);
    CHECK_NEAR(resources.get(desk.scene().get<Mesh>(sphere).mesh).bounds.max, glm::vec3(1.0f), 1e-4f);

    createEntity(desk.ec, EntityKind::Character);
    createEntity(desk.ec, EntityKind::Plane);
    const std::string path = (root / Roots::Folder::scenes / "shapes.json").string();
    REQUIRE(SceneSerializer::save(desk.scene(), resources, path));
    Scene opened;
    ResourceManager assets;
    REQUIRE(SceneSerializer::load(opened, assets, path));
    REQUIRE(awaitAsyncLoads(assets));
    size_t meshes = 0;
    opened.forEach<Mesh>([&](EntityId, const Mesh& shape) {
        ++meshes;
        CHECK(static_cast<bool>(shape.mesh));
        CHECK(static_cast<bool>(shape.material));
        if (shape.mesh) CHECK(!assets.get(shape.mesh).vertices.empty());
    });
    CHECK(meshes == 4u);
}

TEST("a ready-made effect comes as a prefab of the project's own, with all that it names cooked, and one undo takes it back") {
    const fs::path root = openProject();
    Bench bench;
    Desk& desk = bench.desk;
    Scene& scene = desk.scene();
    ResourceManager& resources = desk.resources();
    const auto comesCooked = [&](const std::string& name, const std::string& use) {
        const std::optional<TableRow> row = AssetFolder::engine().find(name, use);
        return row && AssetFolder::engine().isCurrent(*row) && fs::exists(root / AssetName::fileOf(name));
    };
    const auto mapsComeCooked = [&](const MaterialAsset& material) {
        for (const TexField& map : MATERIAL_TEXTURE_FIELDS) {
            const TextureHandle texture = material.*map.member;
            if (!texture) continue;
            CHECK(comesCooked(resources.get(texture).name(), materialMapUse(map.member, material, resources).spelled()));
        }
    };
    for (const EntityKind kind : {EntityKind::Campfire, EntityKind::Torch, EntityKind::Smoke, EntityKind::Explosion}) {
        const EntityId effect = createEntity(desk.ec, kind);
        REQUIRE(static_cast<bool>(effect));
        const std::string file = scene.get<PrefabInstance>(effect).source;
        const auto prefab = Prefab::document(file);
        REQUIRE(prefab != nullptr);
        for (const auto& [type, name] : SceneSerializer::assetNames(*prefab)) CHECK(comesCooked(name, ""));
        REQUIRE(awaitAsyncLoads(resources));
        size_t emitters = 0;
        scene.forEach<ParticleEmitter>([&](EntityId, const ParticleEmitter& emitter) {
            ++emitters;
            if (emitter.texture) CHECK(comesCooked(resources.get(emitter.texture).name(), textureUseOf(emitter, "texture").spelled()));
            if (emitter.normalMap) CHECK(comesCooked(resources.get(emitter.normalMap).name(), textureUseOf(emitter, "normalMap").spelled()));
        });
        CHECK(emitters > 0u);
        scene.forEach<Mesh>([&](EntityId, const Mesh& shape) { mapsComeCooked(resources.get(shape.material)); });
        scene.forEach<Decal>([&](EntityId, const Decal& decal) { mapsComeCooked(resources.get(decal.material)); });
        undo(desk.ec);
        CHECK(!scene.isAlive(effect));
        CHECK(fs::exists(root / file));
    }

    // The project's own file at the path of an effect stays: here the torch is a plume of smoke.
    writeText(root / "prefabs/effects/torch.json", readText(root / "prefabs/effects/smoke.json"));
    CHECK(scene.has<ParticleEmitter>(createEntity(desk.ec, EntityKind::Torch)));
}
