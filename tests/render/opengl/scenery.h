#pragma once

// What the GPU tests' scenes are built of: shapes, materials, an eye, a sun and lamps.

#include <optional>
#include <string>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include "ecs/component/animation/animator.h"
#include "ecs/component/light/irradiance_volume.h"
#include "ecs/component/light/light.h"
#include "ecs/component/light/reflection_probe.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "io/asset/engine_assets.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/asset/texture_params.h"
#include "resource/resource_manager.h"

#include "render/opengl/gpu.h"

#include "harness/projects.h"

namespace Vkm::Test {

/**
 * @brief The engine's own unit shapes, added once to a test's resources.
 */
struct Shapes {
    Engine::MeshHandle cube;
    Engine::MeshHandle sphere;

    explicit Shapes(Engine::ResourceManager& resources)
        : cube(resources.add(engineShape(Engine::EngineShapes::CUBE), "test:cube"))
        , sphere(resources.add(engineShape(Engine::EngineShapes::SPHERE), "test:sphere"))
    {}
};

/// A cube that is drawn as @p level from @p from meters on, on an object of scale 1.
inline Engine::MeshHandle leveledCube(
    Engine::ResourceManager& resources,
    Engine::MeshHandle level,
    float from
) {
    resources.edit(level).drawnFrom = from;
    Engine::MeshAsset cube = engineShape(Engine::EngineShapes::CUBE);
    cube.levels = {level};
    return resources.add(std::move(cube), "test:leveled");
}

/// A plain material of one color.
inline Engine::MaterialHandle material(
    Engine::ResourceManager& resources,
    const std::string& name,
    const glm::vec3& albedo,
    float roughness = 0.6f,
    float metallic = 0.0f
) {
    Engine::MaterialAsset made;
    made.albedo    = glm::vec4(albedo, 1.0f);
    made.roughness = roughness;
    made.metallic  = metallic;
    return resources.add(std::move(made), name);
}

/// Half clear, in a light of its own of @p color, so no other light changes it.
inline Engine::MaterialHandle glowing(
    Engine::ResourceManager& resources,
    const std::string& name,
    const glm::vec3& color
) {
    Engine::MaterialAsset made;
    made.type     = Engine::MaterialType::Transparent;
    made.albedo   = {0.0f, 0.0f, 0.0f, 0.5f};
    made.emission = color;
    return resources.add(std::move(made), name);
}

/**
 * @brief A square texture made in code, repeating.
 *
 * @param resources Where it goes.
 * @param name      Its name.
 * @param size      Texels a side.
 * @param usage     Color (sRGB), a normal map (its X and Y) or data.
 * @param of        Each texel's value from its x and y, top row first: RGBA, or a normal's X and Y in 0..1.
 * @return Its handle.
 */
template<typename Of>
Engine::TextureHandle texture(
    Engine::ResourceManager& resources,
    const std::string& name,
    uint32_t size,
    Engine::TextureUsage usage,
    Of of
) {
    Engine::TextureAsset made;
    const uint32_t channels = usage == Engine::TextureUsage::Normal ? 2u : 4u;
    made.params.width          = size;
    made.params.height         = size;
    made.params.internalFormat = inferInternalFormat(static_cast<int>(channels), usage);
    made.params.wrapS          = Engine::TextureWrapMode::Repeat;
    made.params.wrapT          = Engine::TextureWrapMode::Repeat;
    made.pixelData.resize(static_cast<size_t>(size) * size * channels);
    for (uint32_t y = 0; y < size; ++y) {
        for (uint32_t x = 0; x < size; ++x) {
            const glm::vec4 value = glm::clamp(glm::vec4(of(x, y)), 0.0f, 1.0f);
            for (uint32_t c = 0; c < channels; ++c) {
                made.pixelData[(static_cast<size_t>(y) * size + x) * channels + c] =
                    static_cast<uint8_t>(value[static_cast<int>(c)] * 255.0f + 0.5f);
            }
        }
    }
    return resources.add(std::move(made), name);
}

/// @p mesh in @p look at @p at, scaled by @p scale.
inline Engine::EntityId place(
    Engine::Scene& scene,
    Engine::MeshHandle mesh,
    Engine::MaterialHandle look,
    const glm::vec3& at,
    const glm::vec3& scale = glm::vec3(1.0f),
    const glm::quat& rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f)
) {
    const Engine::EntityId id = scene.createEntity();
    Engine::Transform pose;
    pose.position = at;
    pose.scale    = scale;
    pose.rotation = rotation;
    scene.add(id, pose);
    Engine::Mesh drawn;
    drawn.mesh     = mesh;
    drawn.material = look;
    scene.add(id, drawn);
    return id;
}

/// Binds the engine's cube wholly to the one bone of a rig at rest, and has @p id show it.
inline void showPosed(Engine::Scene& scene, Engine::ResourceManager& resources, Engine::EntityId id) {
    Engine::SkeletonAsset rig;
    rig.bones       = {{"root", -1}};
    rig.inverseBind = {glm::mat4(1.0f)};
    rig.bindPose    = {Engine::BonePose{}};
    Engine::MeshAsset skinned = engineShape(Engine::EngineShapes::CUBE);
    skinned.skin.assign(skinned.vertices.size(), Engine::SkinVertex{{0, 0, 0, 0}, {255, 0, 0, 0}});
    skinned.skeleton = "test:rig";
    skinned.computeAndSetSkinRadius(rig);
    Engine::Animator posed;
    posed.skeleton = resources.add(std::move(rig), "test:rig");
    scene.get<Engine::Mesh>(id).mesh = resources.add(std::move(skinned), "test:skinned");
    scene.add(id, posed);
}

/// A slab 40 m across whose top is at 0.
inline Engine::EntityId addFloor(Engine::Scene& scene, const Shapes& shapes, Engine::MaterialHandle look) {
    return place(scene, shapes.cube, look, {0.0f, -0.5f, 0.0f}, {40.0f, 1.0f, 40.0f});
}

/// The scene's camera at @p eye, looking at @p target, @p up its frame's top.
inline Engine::EntityId addEye(
    Engine::Scene& scene,
    const glm::vec3& eye,
    const glm::vec3& target,
    const glm::vec3& up = glm::vec3(0.0f, 1.0f, 0.0f)
) {
    const Engine::EntityId id = scene.createEntity();
    Engine::Transform pose;
    pose.position = eye;
    pose.rotation = glm::quatLookAt(glm::normalize(target - eye), up);
    scene.add(id, pose);
    scene.add(id, Engine::Camera{});
    return id;
}

/// The key light, where the scene's sky puts the sun; the sky aims and colors it each frame.
inline Engine::EntityId addSun(Engine::Scene& scene, float intensity = 3.0f) {
    const Engine::EntityId id = scene.createEntity();
    Engine::Transform pose;
    pose.rotation = glm::quatLookAt(-scene.environment().sunDirection(), glm::vec3(0.0f, 1.0f, 0.0f));
    scene.add(id, pose);
    Engine::Light light;
    light.type      = Engine::LightType::Directional;
    light.intensity = intensity;
    light.shadows   = Engine::LightShadows::Live;
    scene.add(id, light);
    return id;
}

/// A point lamp at @p at, casting no shadow.
inline Engine::EntityId addLamp(
    Engine::Scene& scene,
    const glm::vec3& at,
    const glm::vec3& color,
    float intensity,
    float radius
) {
    const Engine::EntityId id = scene.createEntity();
    Engine::Transform pose;
    pose.position = at;
    scene.add(id, pose);
    Engine::Light light;
    light.type      = Engine::LightType::Point;
    light.color     = color;
    light.intensity = intensity;
    light.radius    = radius;
    light.shadows   = Engine::LightShadows::None;
    scene.add(id, light);
    return id;
}

/// Where @p world lands in the frame @p eye draws, in pixels from the top left.
inline glm::vec2 pixelOf(Engine::Scene& scene, Engine::EntityId eye, const glm::vec3& world) {
    const Engine::Transform& pose = scene.get<Engine::Transform>(eye);
    const glm::mat4 toEye = glm::inverse(
        glm::translate(glm::mat4(1.0f), pose.position) * glm::mat4_cast(pose.rotation)
    );
    const glm::mat4 lens = Engine::Camera::computeProjection(
        scene.get<Engine::Camera>(eye),
        float(WIDTH) / float(HEIGHT),
        std::nullopt
    );
    const glm::vec4 clip  = lens * toEye * glm::vec4(world, 1.0f);
    const glm::vec2 ndc   = glm::vec2(clip) / clip.w;
    return {(ndc.x * 0.5f + 0.5f) * float(WIDTH), (0.5f - ndc.y * 0.5f) * float(HEIGHT)};
}

/**
 * @brief What yard() puts in the scene.
 */
struct Yard {
    Engine::EntityId red;     ///< A red box, left of the middle.
    Engine::EntityId blue;    ///< A blue box, right of the middle.
    Engine::EntityId sphere;  ///< A white sphere between them.
    Engine::EntityId eye;
};

/**
 * @brief A gray floor under the sun and the default sky, with a red and a blue box and a white sphere on it, seen from 5 m away.
 *
 * @param roughness The floor's; a low one mirrors the shapes, best seen on a dark @p floor.
 * @param floor     The floor's color.
 */
inline Yard yard(
    Engine::Scene& scene,
    Engine::ResourceManager& resources,
    float roughness = 0.8f,
    const glm::vec3& floor = glm::vec3(0.5f)
) {
    const Shapes shapes(resources);
    addFloor(scene, shapes, material(resources, "test:floor", floor, roughness));
    Yard yard;
    yard.red    = place(
        scene,
        shapes.cube,
        material(resources, "test:red", {0.8f, 0.05f, 0.05f}),
        {-1.6f, 0.5f, 0.0f}
    );
    yard.blue   = place(
        scene,
        shapes.cube,
        material(resources, "test:blue", {0.05f, 0.1f, 0.8f}),
        {1.6f, 0.5f, 0.0f}
    );
    yard.sphere = place(
        scene,
        shapes.sphere,
        material(resources, "test:white", {0.9f, 0.9f, 0.9f}, 0.3f),
        {0.0f, 0.5f, 0.0f}
    );
    addSun(scene);
    yard.eye = addEye(scene, {0.0f, 1.6f, 5.0f}, {0.0f, 0.5f, 0.0f});
    return yard;
}

/**
 * @brief What bakedRoom() makes that a test may move.
 */
struct Room {
    Engine::EntityId volume;  ///< The irradiance volume filling it.
    Engine::EntityId probe;   ///< The reflection probe filling it.
    Engine::EntityId lamp;    ///< A fixed lamp in the far corner, its shadows baked.
    Engine::EntityId eye;
};

/**
 * @brief A room of fixed meshes under a fixed sun, 8 by 4 by 8 m inside, with a doorway toward the eye, a window to the east, a chrome ball and a lamp the captures leave out.
 *
 * Its light is baked into lightmaps, an irradiance volume and a reflection probe.
 */
inline Room bakedRoom(Engine::Scene& scene, Engine::ResourceManager& r) {
    const Shapes shapes(r);
    // A cube of its own, which the cook unwraps for a lightmap.
    const Engine::MeshHandle block = r.add(engineShape(Engine::EngineShapes::CUBE), "test:block");
    const Engine::MaterialHandle wall      = material(r, "test:wall", {0.8f, 0.78f, 0.72f}, 0.9f);
    const Engine::MaterialHandle floorLook = material(r, "test:boards", {0.6f, 0.4f, 0.25f}, 0.7f);
    const auto fixed = [&](
        Engine::MeshHandle mesh,
        Engine::MaterialHandle look,
        glm::vec3 at,
        glm::vec3 scale
    ) {
        scene.get<Engine::Mesh>(place(scene, mesh, look, at, scale)).movable = false;
    };
    fixed(block, floorLook, {0.0f, -0.2f, 0.0f}, {12.0f, 0.4f, 12.0f});
    fixed(block, wall, {0.0f, 4.2f, 0.0f}, {8.8f, 0.4f, 8.8f});
    fixed(block, wall, {0.0f, 2.0f, -4.2f}, {8.8f, 4.0f, 0.4f});
    fixed(block, wall, {-4.2f, 2.0f, 0.0f}, {0.4f, 4.0f, 8.8f});
    fixed(block, wall, {4.2f, 2.0f, -2.5f}, {0.4f, 4.0f, 3.8f});
    fixed(block, wall, {4.2f, 2.0f, 3.0f}, {0.4f, 4.0f, 2.8f});
    fixed(block, wall, {4.2f, 3.4f, 0.25f}, {0.4f, 1.2f, 2.7f});
    fixed(block, wall, {-2.6f, 2.0f, 4.2f}, {3.6f, 4.0f, 0.4f});
    fixed(block, wall, {2.6f, 2.0f, 4.2f}, {3.6f, 4.0f, 0.4f});
    fixed(block, material(
        r,
        "test:table",
        {0.3f, 0.5f, 0.3f},
        0.6f
    ), {-1.5f, 0.5f, -1.5f}, {1.5f, 1.0f, 1.0f});

    // In through the window.
    scene.environment().sky.sunAzimuth   = 100.0f;
    scene.environment().sky.sunElevation = 35.0f;
    scene.get<Engine::Light>(addSun(scene)).shadows = Engine::LightShadows::Baked;

    Room room;
    Engine::Transform filling;
    filling.position = {0.0f, 2.0f, 0.0f};
    room.volume      = scene.createEntity();
    scene.add(room.volume, filling);
    Engine::IrradianceVolume grid;
    grid.halfExtents = {4.0f, 2.0f, 4.0f};
    grid.spacing     = 1.0f;
    scene.add(room.volume, grid);
    room.probe = scene.createEntity();
    scene.add(room.probe, filling);
    Engine::ReflectionProbe captured;
    captured.halfExtents = {4.2f, 2.2f, 4.2f};
    scene.add(room.probe, captured);
    place(
        scene,
        shapes.sphere,
        material(r, "test:chrome", glm::vec3(0.95f), 0.05f, 1.0f),
        {1.0f, 0.6f, -1.0f},
        glm::vec3(1.2f)
    );

    room.lamp = addLamp(scene, {-3.2f, 3.0f, -3.2f}, {0.6f, 0.8f, 1.0f}, 10.0f, 5.0f);
    scene.get<Engine::Light>(room.lamp).shadows = Engine::LightShadows::Baked;
    // Its light reaches the wall it faces; no capture holds it.
    const Engine::EntityId glow = addLamp(scene, {-3.6f, 2.5f, 1.5f}, {1.0f, 0.5f, 0.2f}, 15.0f, 3.0f);
    scene.get<Engine::Light>(glow).inCaptures = false;

    room.eye = addEye(scene, {2.8f, 1.7f, 3.2f}, {-1.5f, 1.0f, -1.5f});
    return room;
}

/// bakedRoom() at the lowest quality, where neither screen-space reflections nor soft shadows hide a stale capture or tile, with fewer probes in its volume.
inline Room plainRoom(Screen& screen) {
    screen.drawAt(Engine::GraphicsPreset::Performance);
    const Room room = bakedRoom(screen.scene(), screen.resources());
    screen.scene().get<Engine::IrradianceVolume>(room.volume).spacing = 2.0f;
    return room;
}

} // namespace Vkm::Test
