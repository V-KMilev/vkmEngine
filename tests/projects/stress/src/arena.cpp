#include "arena.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "base/math/axes.h"
#include "base/math/easing.h"
#include "base/math/float_range.h"
#include "base/math/rotation.h"
#include "ecs/component/animation/animation.h"
#include "ecs/component/effect/decal.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/light/irradiance_volume.h"
#include "ecs/component/light/light.h"
#include "ecs/component/light/reflection_probe.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/render/lod.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/component/ui/ui_image.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/settings/environment.h"
#include "resource/asset/texture_asset.h"
#include "resource/asset/texture_params.h"
#include "resource/resource_manager.h"

using namespace Vkm::Engine;

namespace Arena {

namespace {

constexpr float ARENA_HALF = 150.0f;  ///< Half the arena's width. It is a square around the origin.
constexpr float GROUND_Y   = 0.0f;

// The pit in the middle holds the pile of bodies.
constexpr float PIT_HALF  = 14.0f;
constexpr float PIT_DEPTH = 3.0f;

constexpr float GROUND_BAND = (ARENA_HALF - PIT_HALF) * 0.5f;

// The placement zones, from the center out. The camera flies the clear lane between the props and the towers.
constexpr float PROP_ZONE_INNER  = PIT_HALF + 6.0f;
constexpr float PROP_ZONE_OUTER  = 92.0f;
constexpr float TOWER_ZONE_INNER = 118.0f;
constexpr float TOWER_ZONE_OUTER = ARENA_HALF - 8.0f;

constexpr float CAM_RADIUS     = 104.0f;
constexpr float CAM_HEIGHT     = 26.0f;
constexpr float CAM_HEIGHT_AMP = 11.0f;
constexpr float CAM_LOOK_Y     = 4.0f;

constexpr int MOVING_SHADOW_CASTERS = 2;  ///< The drones' lamps that cast a shadow, redrawn in every frame as they move.

constexpr uint64_t ARENA_SEED   = 0xC0FFEEu;
constexpr uint64_t CHURN_STREAM = 0x51ED2701u;  ///< The second random stream, for play, so the layout never changes with it.

constexpr const char* ACTION_LIGHTS    = "Toggle/Lights";
constexpr const char* ACTION_SHADOWS   = "Toggle/Shadows";
constexpr const char* ACTION_PROPS     = "Toggle/Props";
constexpr const char* ACTION_PARTICLES = "Toggle/Particles";
constexpr const char* ACTION_PHYSICS   = "Toggle/Physics";
constexpr const char* ACTION_ANIM      = "Toggle/Animation";
constexpr const char* ACTION_DECALS    = "Toggle/Decals";
constexpr const char* ACTION_FOG       = "Toggle/Fog";
constexpr const char* ACTION_UI        = "Toggle/UI";
constexpr const char* ACTION_RESET     = "Toggle/Reset";
constexpr const char* ACTION_CAMERA    = "Toggle/Camera";

constexpr uint32_t GROUND_TEXTURE_SIZE = 512;
constexpr uint32_t GROUND_SLABS        = 4;     ///< Slabs along each edge of the texture.
constexpr float    GROUND_TILE_WORLD   = 7.5f;  ///< World units one repeat covers.

TextureAsset makeGroundTexture() {
    constexpr uint32_t SIZE  = GROUND_TEXTURE_SIZE;
    constexpr uint32_t SLAB  = SIZE / GROUND_SLABS;
    constexpr uint32_t GROUT = 4;

    TextureAsset texture;
    texture.params.width          = SIZE;
    texture.params.height         = SIZE;
    texture.params.internalFormat = TextureInternalFormat::SRGBA8;
    texture.params.wrapS          = TextureWrapMode::Repeat;
    texture.params.wrapT          = TextureWrapMode::Repeat;
    texture.pixelData.resize(static_cast<size_t>(SIZE) * SIZE * 4);

    Math::Rng rng(ARENA_SEED);
    float slabTint[GROUND_SLABS * GROUND_SLABS];
    for (float& tint : slabTint) tint = rng.nextFloat(0.38f, 0.54f);

    for (uint32_t y = 0; y < SIZE; ++y) {
        for (uint32_t x = 0; x < SIZE; ++x) {
            const bool grout  = (x % SLAB) < GROUT || (y % SLAB) < GROUT;
            const float base  = grout ? 0.13f : slabTint[(y / SLAB) * GROUND_SLABS + (x / SLAB)];
            const float value = glm::clamp(base + rng.nextFloat(-0.045f, 0.045f), 0.0f, 1.0f);

            uint8_t* pixel = &texture.pixelData[(static_cast<size_t>(y) * SIZE + x) * 4];
            pixel[0] = static_cast<uint8_t>(value * 255.0f);
            pixel[1] = static_cast<uint8_t>(value * 251.0f);
            pixel[2] = static_cast<uint8_t>(value * 244.0f);
            pixel[3] = 255;
        }
    }
    return texture;
}

MaterialAsset pavingOf(MaterialAsset paving, const glm::vec3& extents) {
    paving.uvScale = glm::vec2(extents.x / GROUND_TILE_WORLD, extents.z / GROUND_TILE_WORLD);
    return paving;
}

// Vogel's golden-angle spiral, which spreads the points evenly by area.
glm::vec3 scatterOnGround(
    int index,
    int count,
    float inner,
    float outer,
    Math::Rng& rng,
    float jitter = 0.4f
) {
    constexpr float GOLDEN_ANGLE = 2.39996323f;

    const int total = std::max(1, count);
    const float u      = (static_cast<float>(index) + 0.5f) / static_cast<float>(total);
    const float radius = std::sqrt(inner * inner + u * (outer * outer - inner * inner));

    // The mean distance between neighbors.
    const float spacing = (outer - inner) / std::sqrt(static_cast<float>(total));

    const float radial   = rng.nextFloat(-1.0f, 1.0f) * spacing * jitter;
    const float jittered = glm::clamp(radius + radial, inner, outer);
    // The same distance as an angle, so the spacing does not tighten toward the middle.
    const float angular = rng.nextFloat(-1.0f, 1.0f) * spacing * jitter / std::max(1.0f, jittered);

    const float theta = static_cast<float>(index) * GOLDEN_ANGLE + angular;
    return {std::cos(theta) * jittered, 0.0f, std::sin(theta) * jittered};
}

// Keys 120 degrees apart, so each slerp takes the short way round at a constant rate.
Animation makeSpin(float period, float phase) {
    Animation anim;
    anim.rotation.easing = Math::Easing::Linear;
    for (int k = 0; k <= 3; ++k) {
        anim.rotation.addKeyframe(
            period * static_cast<float>(k) / 3.0f,
            glm::angleAxis(glm::two_pi<float>() * static_cast<float>(k) / 3.0f, Math::WORLD_UP)
        );
    }
    anim.time    = phase;
    anim.playing = true;
    anim.looping = true;
    return anim;
}

Animation makeBob(float period, float height, float phase) {
    Animation anim;
    anim.position.easing = Math::Easing::EaseInOutSine;
    anim.position.addKeyframe(0.0f,          {0.0f, 0.0f, 0.0f});
    anim.position.addKeyframe(period * 0.5f, {0.0f, height, 0.0f});
    anim.position.addKeyframe(period,        {0.0f, 0.0f, 0.0f});
    anim.time    = phase;
    anim.playing = true;
    anim.looping = true;
    return anim;
}

Animation makePulse(float period, float amount, float phase) {
    Animation anim;
    anim.scale.easing = Math::Easing::EaseInOutSine;
    anim.scale.addKeyframe(0.0f,          glm::vec3(1.0f));
    anim.scale.addKeyframe(period * 0.5f, glm::vec3(1.0f + amount));
    anim.scale.addKeyframe(period,        glm::vec3(1.0f));
    anim.time    = phase;
    anim.playing = true;
    anim.looping = true;
    return anim;
}

Animation makeOrbitHop(float period, float radius, float height, float phase) {
    Animation anim;
    anim.position.easing = Math::Easing::EaseInOutSine;
    anim.rotation.easing = Math::Easing::Linear;
    anim.scale.easing    = Math::Easing::EaseInOutSine;

    for (int k = 0; k <= 4; ++k) {
        const float t     = period * static_cast<float>(k) / 4.0f;
        const float angle = glm::half_pi<float>() * static_cast<float>(k);
        anim.position.addKeyframe(
            t,
            {std::cos(angle) * radius, (k % 2 == 0) ? 0.0f : height, std::sin(angle) * radius}
        );
    }
    for (int k = 0; k <= 3; ++k) {
        anim.rotation.addKeyframe(
            period * static_cast<float>(k) / 3.0f,
            glm::angleAxis(glm::two_pi<float>() * static_cast<float>(k) / 3.0f, Math::WORLD_UP)
        );
    }
    anim.scale.addKeyframe(0.0f,          glm::vec3(1.0f));
    anim.scale.addKeyframe(period * 0.25f, glm::vec3(0.8f, 1.25f, 0.8f));
    anim.scale.addKeyframe(period * 0.5f,  glm::vec3(1.0f));
    anim.scale.addKeyframe(period * 0.75f, glm::vec3(1.2f, 0.78f, 1.2f));
    anim.scale.addKeyframe(period,         glm::vec3(1.0f));

    anim.time    = phase;
    anim.playing = true;
    anim.looping = true;
    return anim;
}

} // namespace

void StressArena::onStart() {
    // When a scene load fails, this behavior starts again in the arena it already built.
    if (m_built) return;
    m_built = true;

    m_rng.seed(ARENA_SEED);
    m_churnRng.seed(ARENA_SEED, CHURN_STREAM);

    m_camera = camera();
    m_fogOn  = scene().environment().fog.enabled;

    buildMaterials();
    buildGround();
    buildTowers();
    buildProps();
    buildLights();
    buildEmitters();
    buildDecals();
    buildProbes();
    buildPhysics();
    buildDrones();
    buildUI();

    LOG_INFO(
        "built: %zu props, %zu lights (%zu shadowed, %zu moving), %zu emitters, "
        "%zu decals, %zu bodies, %zu animated, %zu drones, %d materials",
        m_props.size(),
        m_lights.size(),
        m_shadowCasters.size(),
        m_patrol.size(),
        m_emitters.size(),
        m_decals.size(),
        m_bodies.size(),
        m_spinners.size(),
        m_drones.size(),
        uniqueMaterials
    );
}

MaterialHandle StressArena::makeMaterial(const MaterialAsset& source, const char* name) {
    MaterialAsset material = source;
    return resources().add(std::move(material), name);
}

void StressArena::buildMaterials() {
    m_cube      = cube;
    m_sphere    = sphere;
    m_cylinder  = cylinder;
    m_sphereMid = sphereMid;
    m_sphereLow = sphereLow;
    m_cylMid    = cylinderMid;
    m_cylLow    = cylinderLow;

    // Mid-gray, because darker surfaces would hide the shadows and the GI.
    MaterialAsset base;
    base.roughness = 0.85f;
    base.metallic  = 0.0f;

    // White, because it multiplies the texture.
    MaterialAsset ground = base;
    ground.albedo        = {1.0f, 1.0f, 1.0f, 1.0f};
    ground.albedoTexture = resources().add(makeGroundTexture(), "stress:ground_albedo");
    // One material for each slab shape, so the texture meets cleanly at the seams.
    m_matGroundBand = makeMaterial(
        pavingOf(ground, {ARENA_HALF * 2.0f, 1.0f, GROUND_BAND * 2.0f}),
        "stress:ground_band"
    );
    m_matGroundSide = makeMaterial(
        pavingOf(ground, {GROUND_BAND * 2.0f, 1.0f, PIT_HALF * 2.0f}),
        "stress:ground_side"
    );

    base.albedo    = {0.55f, 0.54f, 0.51f, 1.0f};
    base.roughness = 0.7f;
    m_matTower     = makeMaterial(base, "stress:tower");

    const int paletteSize = std::max(1, uniqueMaterials);
    m_propMaterials.reserve(static_cast<size_t>(paletteSize));
    for (int i = 0; i < paletteSize; ++i) {
        MaterialAsset m;
        const float red   = frand(0.15f, 0.9f);
        const float green = frand(0.15f, 0.9f);
        const float blue  = frand(0.15f, 0.9f);
        m.albedo    = glm::vec4(red, green, blue, 1.0f);
        m.metallic  = (i % 3 == 0) ? frand(0.7f, 1.0f) : frand(0.0f, 0.25f);
        m.roughness = frand(0.12f, 0.85f);

        if (i % 4 == 0) {
            m.clearcoat          = frand(0.4f, 1.0f);
            m.clearcoatRoughness = frand(0.05f, 0.4f);
        }
        if (i % 7 == 0) {
            const float sheenRed   = frand(0.2f, 0.8f);
            const float sheenGreen = frand(0.2f, 0.8f);
            const float sheenBlue  = frand(0.2f, 0.8f);
            m.sheenColor     = glm::vec3(sheenRed, sheenGreen, sheenBlue);
            m.sheenRoughness = frand(0.2f, 0.6f);
        }

        const std::string name = "stress:prop_" + std::to_string(i);
        m_propMaterials.push_back(makeMaterial(m, name.c_str()));
    }

    MaterialAsset glass;
    glass.type            = MaterialType::Transparent;
    glass.albedo          = {0.75f, 0.85f, 0.95f, 0.32f};
    glass.roughness       = 0.08f;
    glass.metallic        = 0.0f;
    glass.transmission    = 0.85f;
    glass.ior             = 1.45f;
    glass.thicknessFactor = 0.4f;
    m_matGlass            = makeMaterial(glass, "stress:glass");

    MaterialAsset chrome;
    chrome.albedo    = {0.92f, 0.93f, 0.96f, 1.0f};
    chrome.metallic  = 1.0f;
    chrome.roughness = 0.06f;
    m_matChrome      = makeMaterial(chrome, "stress:chrome");

    // Above the bloom threshold in daylight.
    MaterialAsset emissive;
    emissive.albedo           = {1.0f, 0.88f, 0.62f, 1.0f};
    emissive.emission         = {1.0f, 0.80f, 0.45f};
    emissive.emissiveStrength = 6.0f;
    emissive.roughness        = 0.4f;
    m_matEmissive             = makeMaterial(emissive, "stress:emissive");

    // The projector blends by the albedo's alpha.
    MaterialAsset decal;
    decal.type      = MaterialType::Transparent;
    decal.albedo    = {0.05f, 0.06f, 0.09f, 0.8f};
    decal.roughness = 0.9f;
    m_matDecal      = makeMaterial(decal, "stress:decal");
}

EntityId StressArena::spawnMesh(
    MeshHandle mesh,
    MaterialHandle material,
    const char* name,
    const glm::vec3& position,
    const glm::vec3& scale
) {
    EntityId entity = spawn(name);
    scene().add(entity, Mesh{mesh, material});

    Transform transform;
    transform.position = position;
    transform.scale    = scale;
    scene().add(entity, std::move(transform));
    return entity;
}

void StressArena::buildGround() {
    // Four slabs around an opening, so things can fall into the pit.
    const glm::vec3 slabs[4] = {
        { 0.0f, GROUND_Y - 0.5f,  PIT_HALF + GROUND_BAND},
        { 0.0f, GROUND_Y - 0.5f, -PIT_HALF - GROUND_BAND},
        { PIT_HALF + GROUND_BAND, GROUND_Y - 0.5f, 0.0f},
        {-PIT_HALF - GROUND_BAND, GROUND_Y - 0.5f, 0.0f},
    };
    const glm::vec3 halves[4] = {
        {ARENA_HALF,  0.5f, GROUND_BAND}, {ARENA_HALF,  0.5f, GROUND_BAND},
        {GROUND_BAND, 0.5f, PIT_HALF},    {GROUND_BAND, 0.5f, PIT_HALF},
    };

    for (int i = 0; i < 4; ++i) {
        EntityId ground = spawnMesh(
            m_cube,
            i < 2 ? m_matGroundBand : m_matGroundSide,
            "Ground",
            slabs[i],
            halves[i] * 2.0f
        );
        scene().get<Mesh>(ground).castShadows = false;

        Rigidbody rb;
        rb.motion = Vkm::Physics::Motion::Static;
        scene().add(ground, std::move(rb));

        Collider col;
        col.parts = {ColliderPart{ColliderShape::Box, {0.0f, 0.0f, 0.0f}, halves[i]}};
        scene().add(ground, std::move(col));
    }

    EntityId floor = spawnMesh(
        m_cube,
        m_matTower,
        "Pit Floor",
        {0.0f, GROUND_Y - PIT_DEPTH, 0.0f},
        {PIT_HALF * 2.0f, 0.5f, PIT_HALF * 2.0f}
    );
    scene().get<Mesh>(floor).castShadows = false;

    Rigidbody floorBody;
    floorBody.motion = Vkm::Physics::Motion::Static;
    scene().add(floor, std::move(floorBody));

    Collider floorCol;
    floorCol.parts = {ColliderPart{ColliderShape::Box, {0.0f, 0.0f, 0.0f}, {PIT_HALF, 0.25f, PIT_HALF}}};
    scene().add(floor, std::move(floorCol));

    for (int i = 0; i < 4; ++i) {
        const bool alongX = (i % 2) == 0;
        const float sign = (i < 2) ? 1.0f : -1.0f;
        const glm::vec3 position = alongX
            ? glm::vec3(sign * PIT_HALF, GROUND_Y - PIT_DEPTH * 0.5f, 0.0f)
            : glm::vec3(0.0f, GROUND_Y - PIT_DEPTH * 0.5f, sign * PIT_HALF);
        const glm::vec3 half = alongX
            ? glm::vec3(0.5f, PIT_DEPTH * 0.5f, PIT_HALF)
            : glm::vec3(PIT_HALF, PIT_DEPTH * 0.5f, 0.5f);

        EntityId wall = spawnMesh(m_cube, m_matTower, "Pit Wall", position, half * 2.0f);
        scene().get<Mesh>(wall).castShadows = false;

        Rigidbody wallBody;
        wallBody.motion = Vkm::Physics::Motion::Static;
        scene().add(wall, std::move(wallBody));

        Collider wallCol;
        wallCol.parts = {ColliderPart{ColliderShape::Box, {0.0f, 0.0f, 0.0f}, half}};
        scene().add(wall, std::move(wallCol));
    }
}

void StressArena::buildTowers() {
    // Stacked boxes with bands of glass and a glowing crown.
    for (int i = 0; i < towerCount; ++i) {
        const glm::vec3 base = scatterOnGround(
            i,
            towerCount,
            TOWER_ZONE_INNER,
            TOWER_ZONE_OUTER,
            m_rng,
            0.55f
        );

        const int floors = m_rng.nextInt(2, 7);
        const float width = frand(4.0f, 9.0f);
        const float depth = frand(4.0f, 9.0f);
        float y = GROUND_Y;

        for (int f = 0; f < floors; ++f) {
            const float height = frand(3.0f, 6.0f);
            const MaterialHandle material = (f % 3 == 1) ? m_matGlass : m_matTower;

            spawnMesh(m_cube, material, "Tower", {base.x, y + height * 0.5f, base.z}, {width, height, depth});
            y += height;
        }

        spawnMesh(
            m_cube,
            m_matEmissive,
            "Tower Crown",
            {base.x, y + 0.4f, base.z},
            {width * 0.55f, 0.8f, depth * 0.55f}
        );
    }
}

void StressArena::buildProps() {
    m_props.reserve(static_cast<size_t>(propCount));
    m_spinners.reserve(static_cast<size_t>(animatedCount));

    for (int i = 0; i < propCount; ++i) {
        const glm::vec3 spot = scatterOnGround(i, propCount, PROP_ZONE_INNER, PROP_ZONE_OUTER, m_rng);
        const float scale    = frand(0.5f, 2.2f);

        const int shape = i % 3;
        const MeshHandle mesh = (shape == 0) ? m_cube : (shape == 1) ? m_sphere : m_cylinder;

        const MaterialHandle material = (i % 23 == 0)
            ? m_matChrome
            : m_propMaterials[static_cast<size_t>(i) % m_propMaterials.size()];

        EntityId prop = spawnMesh(
            mesh,
            material,
            "Prop",
            {spot.x, GROUND_Y + scale * 0.5f, spot.z},
            glm::vec3(scale)
        );

        m_props.push_back(prop);

        // Short distances, so the camera crosses them on its loop.
        if (lodEnabled && shape != 0) {
            LOD lod;
            if (shape == 1) lod.levels = { {m_sphere,   35.0f}, {m_sphereMid, 70.0f}, {m_sphereLow, 0.0f} };
            else            lod.levels = { {m_cylinder, 35.0f}, {m_cylMid,    70.0f}, {m_cylLow,    0.0f} };
            scene().add(prop, std::move(lod));
        }

        if (static_cast<int>(m_spinners.size()) < animatedCount) {
            switch (i % 4) {
                case 0: {
                    const float period = frand(2.0f, 6.0f);
                    const float phase  = frand(0.0f, 4.0f);
                    scene().add(prop, makeSpin(period, phase));
                    break;
                }
                case 1: {
                    const float period = frand(1.5f, 4.0f);
                    const float height = frand(0.5f, 2.5f);
                    const float phase  = frand(0.0f, 3.0f);
                    scene().add(prop, makeBob(period, height, phase));
                    break;
                }
                case 2: {
                    const float period = frand(1.2f, 3.5f);
                    const float amount = frand(0.2f, 0.7f);
                    const float phase  = frand(0.0f, 3.0f);
                    scene().add(prop, makePulse(period, amount, phase));
                    break;
                }
                default: {
                    const float period = frand(3.0f, 7.0f);
                    const float radius = frand(0.6f, 2.4f);
                    const float height = frand(0.8f, 2.6f);
                    const float phase  = frand(0.0f, 5.0f);
                    scene().add(prop, makeOrbitHop(period, radius, height, phase));
                    break;
                }
            }
            m_spinners.push_back(prop);
        }
    }
}

void StressArena::buildLights() {
    m_lights.reserve(static_cast<size_t>(lightCount));

    // Not the light's index, because only point lights take the static shadow tiles (see shadowLights).
    int pointCasters = 0;

    for (int i = 0; i < lightCount; ++i) {
        const bool inField   = (i % 3) != 0;
        const glm::vec3 spot = inField
            ? scatterOnGround(i, lightCount, PIT_HALF, PROP_ZONE_OUTER, m_rng, 0.5f)
            : scatterOnGround(i, lightCount, TOWER_ZONE_INNER, TOWER_ZONE_OUTER, m_rng, 0.5f);
        const float height = inField ? frand(4.0f, 18.0f) : frand(8.0f, 34.0f);
        const glm::vec3 position(spot.x, GROUND_Y + height, spot.z);

        EntityId entity = spawn("Light");

        Transform transform;
        transform.position = position;
        // Only spots use the rotation. It is negative because forward is -Z, and a positive turn about X would tilt the light up.
        transform.rotation = glm::angleAxis(-frand(0.6f, 1.4f), Math::WORLD_RIGHT);
        scene().add(entity, std::move(transform));

        const float red   = frand(0.5f, 1.0f);
        const float green = frand(0.5f, 1.0f);
        const float blue  = frand(0.6f, 1.0f);

        Light light;
        light.type           = (i % 3 == 0) ? LightType::Spot : LightType::Point;
        light.color          = glm::vec3(red, green, blue);
        light.intensity      = frand(8.0f, 22.0f);
        light.radius         = frand(10.0f, 24.0f);
        light.innerConeAngle = 0.35f;
        light.outerConeAngle = 0.7f;
        // The lights that patrol cast none.
        const bool casts = light.type == LightType::Point && i >= movingLights && pointCasters < shadowLights;
        light.shadows = casts ? LightShadows::Live : LightShadows::None;
        if (casts) ++pointCasters;
        scene().add(entity, std::move(light));

        // A visible fixture at the light.
        EntityId fixture = spawnMesh(m_sphere, m_matEmissive, "Light Fixture", position, glm::vec3(0.45f));
        scene().get<Mesh>(fixture).castShadows = false;

        m_lights.push_back(entity);
        if (casts) m_shadowCasters.push_back(entity);

        if (i < movingLights) {
            PatrolLight patrol{
                entity,
                fixture,
                glm::length(glm::vec2(spot.x, spot.z)),
                height,
                frand(0.10f, 0.55f) * (i % 2 == 0 ? 1.0f : -1.0f),
                frand(0.0f, glm::two_pi<float>()),
                frand(1.0f, 4.0f)
            };
            m_patrol.push_back(patrol);
        }
    }

    EntityId sun = spawn("Sun");

    Transform sunTransform;
    // With the procedural sky on, SkySystem aims the sun from its angles, and the sky gives its color and intensity.
    scene().add(sun, std::move(sunTransform));

    Light sunLight;
    sunLight.type           = LightType::Directional;
    sunLight.shadows        = LightShadows::Live;
    sunLight.shadowDistance = 280.0f;
    scene().add(sun, std::move(sunLight));

    m_lights.push_back(sun);
    m_shadowCasters.push_back(sun);
}

void StressArena::buildEmitters() {
    m_emitters.reserve(static_cast<size_t>(emitterCount));

    for (int i = 0; i < emitterCount; ++i) {
        const glm::vec3 spot = scatterOnGround(i, emitterCount, PIT_HALF + 4.0f, PROP_ZONE_OUTER, m_rng);

        EntityId entity = spawn("Emitter");

        Transform transform;
        transform.position = {spot.x, GROUND_Y + 1.0f, spot.z};
        scene().add(entity, std::move(transform));

        ParticleEmitter emitter;
        // Additive sparks and alpha smoke by turns.
        const bool sparks = (i % 2) == 0;
        // Keep the order of these draws. The rest of the arena's placement follows from it.
        const float rate = sparks ? frand(60.0f, 140.0f) : frand(20.0f, 50.0f);
        const float life = sparks ? frand(0.8f, 1.8f) : frand(2.5f, 4.5f);
        const float size = sparks ? 0.18f : 1.2f;
        emitter.blend             = sparks ? ParticleBlend::Additive : ParticleBlend::Alpha;
        emitter.rate              = rate;
        emitter.lifetime          = {life, life};
        emitter.maxParticles      = sparks ? 320 : 200;
        emitter.angle             = glm::radians(sparks ? 28.0f : 22.0f);
        emitter.speed             = sparks ? Math::FloatRange{4.5f, 5.5f} : Math::FloatRange{1.3f, 1.9f};
        emitter.acceleration      = sparks ? glm::vec3(0.0f, -6.0f, 0.0f) : glm::vec3(0.0f, 0.5f, 0.0f);
        emitter.size              = {size, size};
        emitter.sizeOverLife.keys = {{0.0f, 1.0f}, {1.0f, sparks ? 0.11f : 2.83f}};
        emitter.softness          = sparks ? 0.3f : 1.0f;
        if (sparks) {
            emitter.color.keys = {{0.0f, {1.0f, 0.75f, 0.3f, 1.0f}}, {1.0f, {1.0f, 0.2f, 0.05f, 0.0f}}};
        } else {
            emitter.color.keys = {{0.0f, {0.55f, 0.58f, 0.65f, 0.5f}}, {1.0f, {0.3f, 0.32f, 0.38f, 0.0f}}};
        }
        scene().add(entity, std::move(emitter));

        EntityId source = spawnMesh(
            m_cylinder,
            m_matEmissive,
            "Brazier",
            {spot.x, GROUND_Y + 0.4f, spot.z},
            {1.1f, 0.8f, 1.1f}
        );
        scene().get<Mesh>(source).castShadows = false;

        m_emitters.push_back(entity);
    }
}

void StressArena::buildDecals() {
    m_decals.reserve(static_cast<size_t>(decalCount));

    for (int i = 0; i < decalCount; ++i) {
        const glm::vec3 spot = scatterOnGround(i, decalCount, PIT_HALF, PROP_ZONE_OUTER, m_rng);

        EntityId entity = spawn("Decal");

        const float turn  = frand(0.0f, glm::two_pi<float>());
        const float width = frand(3.0f, 8.0f);
        const float depth = frand(3.0f, 8.0f);

        Transform transform;
        // A decal projects along its forward, so the box faces down, and its height, how deep it projects, reaches the ground.
        transform.position = {spot.x, GROUND_Y + 2.0f, spot.z};
        transform.rotation = Math::fromYawPitch(turn, -glm::half_pi<float>());
        transform.scale    = glm::vec3(width, depth, 5.0f);
        scene().add(entity, std::move(transform));

        Decal decal;
        decal.material  = m_matDecal;
        decal.angleFade = 0.6f;
        decal.strength  = frand(0.35f, 0.9f);
        scene().add(entity, std::move(decal));

        m_decals.push_back(entity);
    }
}

void StressArena::buildProbes() {
    // Each probe bakes its six faces when it is first seen, so the first frames are long.
    for (int i = 0; i < reflectionProbes; ++i) {
        const float angle = glm::two_pi<float>() * static_cast<float>(i)
            / static_cast<float>(std::max(1, reflectionProbes));
        const float radius = ARENA_HALF * 0.45f;

        EntityId entity = spawn("Reflection Probe");

        Transform transform;
        transform.position = {std::cos(angle) * radius, GROUND_Y + 10.0f, std::sin(angle) * radius};
        scene().add(entity, std::move(transform));

        ReflectionProbe probe;
        probe.halfExtents = glm::vec3(ARENA_HALF * 0.5f, 22.0f, ARENA_HALF * 0.5f);
        scene().add(entity, std::move(probe));
    }

    EntityId volume = spawn("Irradiance Volume");

    Transform transform;
    transform.position = {0.0f, GROUND_Y + 14.0f, 0.0f};
    scene().add(volume, std::move(transform));

    IrradianceVolume irradiance;
    irradiance.halfExtents = glm::vec3(ARENA_HALF, 20.0f, ARENA_HALF);
    irradiance.resolutionX = 12;
    irradiance.resolutionY = 4;
    irradiance.resolutionZ = 12;
    scene().add(volume, std::move(irradiance));
}

void StressArena::buildPhysics() {
    m_bodies.reserve(static_cast<size_t>(physicsBodies));

    for (int i = 0; i < physicsBodies; ++i) {
        const float size = frand(0.6f, 1.4f);
        const float x    = frand(-PIT_HALF + 2.0f, PIT_HALF - 2.0f);
        const float y    = GROUND_Y + frand(2.0f, 40.0f);
        const float z    = frand(-PIT_HALF + 2.0f, PIT_HALF - 2.0f);
        const glm::vec3 position(x, y, z);

        const MaterialHandle material =
            m_propMaterials[static_cast<size_t>(i) % m_propMaterials.size()];

        EntityId entity = spawnMesh(m_cube, material, "Body", position, glm::vec3(size));

        Rigidbody rb;
        rb.mass        = size * size * size * 8.0f;
        rb.restitution = 0.35f;
        rb.friction    = 0.45f;
        // The solver skips every pair a sleeping body rests in.
        rb.canSleep = false;
        scene().add(entity, std::move(rb));

        Collider col;
        col.parts = {ColliderPart{ColliderShape::Box, {0.0f, 0.0f, 0.0f}, glm::vec3(size * 0.5f)}};
        scene().add(entity, std::move(col));

        m_bodies.push_back(entity);
    }
}

void StressArena::buildDrones() {
    m_drones.reserve(static_cast<size_t>(droneCount));

    for (int i = 0; i < droneCount; ++i) {
        const float radius = frand(PIT_HALF + 10.0f, PROP_ZONE_OUTER);
        const float height = frand(10.0f, 30.0f);

        EntityId body = spawnMesh(m_cube, m_matChrome, "Drone", {radius, height, 0.0f}, {1.6f, 0.5f, 2.4f});

        EntityId arm = spawnMesh(m_cube, m_matTower, "Drone Arm", {0.0f, 0.0f, 0.0f}, {0.25f, 0.9f, 0.25f});
        scene().get<Transform>(arm).position = {0.0f, 0.6f, 0.0f};
        HierarchyOperations::setParent(scene(), arm, body);

        EntityId rotor = spawnMesh(
            m_cylinder,
            m_matEmissive,
            "Drone Rotor",
            {0.0f, 0.0f, 0.0f},
            {2.6f, 0.08f, 2.6f}
        );
        scene().get<Transform>(rotor).position = {0.0f, 0.55f, 0.0f};
        HierarchyOperations::setParent(scene(), rotor, arm);
        scene().add(rotor, makeSpin(0.35f, frand(0.0f, 0.35f)));

        Drone drone{
            body,
            EntityId{},
            radius,
            height,
            frand(0.12f, 0.42f) * (i % 2 == 0 ? 1.0f : -1.0f),
            frand(0.0f, glm::two_pi<float>())
        };
        if (i % 4 == 0) {
            EntityId lamp = spawn("Drone Lamp", body);

            Transform lampTransform;
            lampTransform.position = {0.0f, -0.4f, 0.0f};
            // Straight down. Forward is -Z, so the turn about X is negative.
            lampTransform.rotation =
                glm::angleAxis(-glm::half_pi<float>(), Math::WORLD_RIGHT);
            scene().add(lamp, std::move(lampTransform));

            Light spot;
            spot.type           = LightType::Spot;
            spot.color          = {1.0f, 0.85f, 0.6f};
            spot.intensity      = 30.0f;
            spot.radius         = 45.0f;
            spot.innerConeAngle = 0.25f;
            spot.outerConeAngle = 0.5f;
            spot.shadows        = LightShadows::None;  // shadows are given out below
            scene().add(lamp, std::move(spot));
            drone.lamp = lamp;
        }

        m_drones.push_back(drone);
    }

    // A caster without a tile draws unshadowed.
    int promoted = 0;
    for (Drone& drone : m_drones) {
        if (promoted >= MOVING_SHADOW_CASTERS) break;
        Light* lamp = scene().tryGet<Light>(drone.lamp);
        if (!lamp) continue;
        lamp->shadows = LightShadows::Live;
        m_shadowCasters.push_back(drone.lamp);
        ++promoted;
    }
}

void StressArena::updatePatrolLights() {
    for (PatrolLight& light : m_patrol) {
        Transform* at = scene().tryGet<Transform>(light.entity);
        if (!at) continue;

        const float angle = light.phase + m_motionTime * light.speed;
        const glm::vec3 position(
            std::cos(angle) * light.radius,
            GROUND_Y + light.height + std::sin(angle * 2.3f) * light.bobAmp,
            std::sin(angle) * light.radius
        );

        at->position = position;
        if (Transform* fixture = scene().tryGet<Transform>(light.fixture)) {
            fixture->position = position;
        }
    }
}

void StressArena::updateDrones() {
    for (Drone& drone : m_drones) {
        Transform* held = scene().tryGet<Transform>(drone.body);
        if (!held) continue;

        const float angle    = drone.phase + m_motionTime * drone.speed;
        Transform& transform = *held;
        transform.position = {
            std::cos(angle) * drone.radius,
            GROUND_Y + drone.height + std::sin(angle * 1.9f) * 2.5f,
            std::sin(angle) * drone.radius
        };
        // Along the orbit and banked. The last half turn is there because the yaw faces +Z and forward is -Z.
        transform.rotation = glm::angleAxis(-angle, Math::WORLD_UP)
            * glm::angleAxis(std::sin(angle * 1.9f) * 0.25f, -Math::WORLD_FORWARD)
            * glm::angleAxis(glm::pi<float>(), Math::WORLD_UP);
    }
}

void StressArena::updateDebris(float dt) {
    // Pieces that destroyAfter has removed do not count against the cap.
    const auto gone = [this](EntityId piece) { return !scene().isAlive(piece); };
    m_debris.erase(std::remove_if(m_debris.begin(), m_debris.end(), gone), m_debris.end());

    if (debrisRate <= 0.0f) return;

    constexpr size_t MAX_LIVE = 900;

    m_debrisAccum += debrisRate * dt;
    while (m_debrisAccum >= 1.0f) {
        // At the cap, keep only the fraction. Otherwise the spawns owed would burst out once pieces expire.
        if (m_debris.size() >= MAX_LIVE) {
            m_debrisAccum -= std::floor(m_debrisAccum);
            break;
        }
        m_debrisAccum -= 1.0f;

        // A direction drawn in the disc, not by sin and cos: their last bit differs between math libraries, and a body must start alike on every platform.
        float dirX     = 0.0f;
        float dirZ     = 0.0f;
        float lengthSq = 0.0f;
        while (lengthSq == 0.0f || lengthSq > 1.0f) {
            dirX     = m_churnRng.nextFloat(-1.0f, 1.0f);
            dirZ     = m_churnRng.nextFloat(-1.0f, 1.0f);
            lengthSq = dirX * dirX + dirZ * dirZ;
        }
        const float radius = m_churnRng.nextFloat(PIT_HALF, PROP_ZONE_OUTER);
        const float scale  = radius / std::sqrt(lengthSq);
        const float size   = m_churnRng.nextFloat(0.25f, 0.8f);

        EntityId piece = spawnMesh(
            m_cube,
            m_propMaterials[static_cast<size_t>(m_debris.size()) % m_propMaterials.size()],
            "Debris",
            {dirX * scale, GROUND_Y + m_churnRng.nextFloat(14.0f, 26.0f), dirZ * scale},
            glm::vec3(size)
        );

        scene().get<Mesh>(piece).castShadows = false;

        Rigidbody rb;
        rb.mass            = size * 4.0f;
        rb.restitution     = 0.4f;
        rb.friction        = 0.4f;
        rb.canSleep        = false;
        rb.linearVelocity  = {
            m_churnRng.nextFloat(-6.0f, 6.0f),
            m_churnRng.nextFloat(-2.0f, 4.0f),
            m_churnRng.nextFloat(-6.0f, 6.0f)
        };
        rb.angularVelocity = {
            m_churnRng.nextFloat(-6.0f, 6.0f),
            m_churnRng.nextFloat(-6.0f, 6.0f),
            m_churnRng.nextFloat(-6.0f, 6.0f)
        };
        scene().add(piece, std::move(rb));

        Collider col;
        col.parts   = {ColliderPart{ColliderShape::Box, {0.0f, 0.0f, 0.0f}, glm::vec3(size * 0.5f)}};
        col.enabled = m_physicsOn;
        scene().add(piece, std::move(col));

        destroyAfter(piece, m_churnRng.nextFloat(2.5f, 5.0f));
        m_debris.push_back(piece);
    }
}

void StressArena::updateBlast(float dt) {
    if (blastInterval <= 0.0f || !m_physicsOn) return;

    m_blastTimer -= dt;
    if (m_blastTimer > 0.0f) return;
    m_blastTimer = blastInterval;

    // Away from the middle of the pit's floor.
    const glm::vec3 origin(0.0f, GROUND_Y - PIT_DEPTH, 0.0f);
    for (EntityId body : m_bodies) {
        const Transform* at = scene().tryGet<Transform>(body);
        Rigidbody* held     = at ? scene().tryGet<Rigidbody>(body) : nullptr;
        if (!held) continue;

        const glm::vec3 offset = at->position - origin;
        const float dist = std::max(1.0f, glm::length(offset));

        Rigidbody& rb = *held;
        rb.linearVelocity  += (offset / dist) * (28.0f / dist) + glm::vec3(0.0f, 9.0f, 0.0f);
        const float spinX = m_churnRng.nextFloat(-5.0f, 5.0f);
        const float spinY = m_churnRng.nextFloat(-5.0f, 5.0f);
        const float spinZ = m_churnRng.nextFloat(-5.0f, 5.0f);
        rb.angularVelocity += glm::vec3(spinX, spinY, spinZ);
        Rigidbody::wake(rb);
    }
}

void StressArena::updateMaterialPulse() {
    if (pulsingMaterials <= 0 || m_propMaterials.empty()) return;

    const int count = std::min(pulsingMaterials, static_cast<int>(m_propMaterials.size()));
    for (int i = 0; i < count; ++i) {
        const MaterialHandle handle = m_propMaterials[static_cast<size_t>(i)];
        const float phase = m_motionTime * 2.0f + static_cast<float>(i) * 0.7f;
        const float glow  = 0.5f + 0.5f * std::sin(phase);

        MaterialAsset& material = resources().edit(handle);
        material.emission         = glm::vec3(0.9f, 0.45f, 0.15f) * glow;
        material.emissiveStrength = 1.0f + glow * 3.0f;
        // commit raises the material's version, so the renderer uploads it again.
        resources().commit(handle);
    }
}

void StressArena::buildUI() {
    const EntityId canvas = instantiate(hud, Transform{});
    m_hudCanvas = canvas;
    m_uiStats   = HierarchyOperations::findNamed(scene(), canvas, "Stats");
    m_uiToggles = HierarchyOperations::findNamed(scene(), canvas, "Toggles");

    // Filler widgets, to load the UI's layout and its draw pass.
    m_uiWidgets.reserve(static_cast<size_t>(uiWidgetCount));
    for (int i = 0; i < uiWidgetCount; ++i) {
        EntityId widget    = spawn("Widget", canvas);
        const float column = static_cast<float>(i % 6);
        const float row    = static_cast<float>(i / 6);
        const glm::vec2 position{-20.0f - column * 108.0f, 20.0f + row * 40.0f};
        scene().add(widget, UIElement::at({1.0f, 0.0f}, position, {100.0f, 32.0f}));

        if (i % 2 == 0) {
            UIImage image;
            image.color = {frand(0.2f, 0.9f), frand(0.2f, 0.9f), frand(0.4f, 1.0f), 0.55f};
            scene().add(widget, std::move(image));
        } else {
            UIText text;
            text.text      = "SLOT " + std::to_string(i);
            text.pixelSize = 18.0f;
            text.color     = {0.75f, 0.85f, 1.0f, 0.9f};
            scene().add(widget, std::move(text));
        }
        m_uiWidgets.push_back(widget);
    }
}

void StressArena::onFixedUpdate(float dt) {
    // On the fixed tick, so the world is the same however many ticks a frame holds. The toggles too, because one of them turns colliders off.
    readInput();
    updateDebris(dt);
    updateBlast(dt);
    updatePhysics();
}

void StressArena::onUpdate(float dt) {
    m_motionTime += dt;

    updateCamera(dt);
    updatePatrolLights();
    updateDrones();
    updateMaterialPulse();
    refreshUI(dt);
}

void StressArena::readInput() {
    if (pressed(ACTION_LIGHTS)) {
        m_lightsOn = !m_lightsOn;
        setLightsEnabled(m_lightsOn);
    }
    if (pressed(ACTION_SHADOWS)) {
        m_shadowsOn = !m_shadowsOn;
        setShadowsEnabled(m_shadowsOn);
    }
    if (pressed(ACTION_PROPS)) {
        m_propsOn = !m_propsOn;
        setPropsVisible(m_propsOn);
    }
    if (pressed(ACTION_PARTICLES)) {
        m_particlesOn = !m_particlesOn;
        setParticlesEnabled(m_particlesOn);
    }
    if (pressed(ACTION_PHYSICS)) {
        m_physicsOn = !m_physicsOn;
        setPhysicsEnabled(m_physicsOn);
    }
    if (pressed(ACTION_ANIM)) {
        m_animationsOn = !m_animationsOn;
        setAnimationsEnabled(m_animationsOn);
    }
    if (pressed(ACTION_DECALS)) {
        m_decalsOn = !m_decalsOn;
        setDecalsEnabled(m_decalsOn);
    }
    if (pressed(ACTION_FOG)) {
        m_fogOn = !m_fogOn;
        scene().environment().fog.enabled = m_fogOn;
    }
    if (pressed(ACTION_UI)) {
        m_uiOn = !m_uiOn;
        setUIVisible(m_uiOn);
    }

    if (pressed(ACTION_RESET)) {
        m_lightsOn  = m_shadowsOn = m_propsOn = m_particlesOn = true;
        m_physicsOn = m_animationsOn = m_decalsOn = m_fogOn = m_uiOn = true;
        setLightsEnabled(true);
        setShadowsEnabled(true);
        setPropsVisible(true);
        setParticlesEnabled(true);
        setPhysicsEnabled(true);
        setAnimationsEnabled(true);
        setDecalsEnabled(true);
        setUIVisible(true);
        scene().environment().fog.enabled = true;
    }

    if (pressed(ACTION_CAMERA)) {
        scriptedCamera = !scriptedCamera;
        LOG_INFO("camera: %s", scriptedCamera ? "scripted" : "held");
    }
}

void StressArena::updateCamera(float dt) {
    if (!scriptedCamera) return;
    Transform* view = scene().tryGet<Transform>(m_camera);
    if (!view) return;

    m_camTime += dt;

    if (cameraCutInterval > 0.0f) {
        m_cutTimer -= dt;
        if (m_cutTimer <= 0.0f) {
            m_cutTimer = cameraCutInterval;
            m_camTime += cameraLoopTime * 0.41f;   // not a clean fraction, so poses do not repeat
        }
    }

    const float loop = (cameraLoopTime > 0.1f) ? cameraLoopTime : 0.1f;
    const float t    = m_camTime / loop * glm::two_pi<float>();

    // Another rate than the lap's, so laps do not repeat.
    const glm::vec3 position(
        std::cos(t) * CAM_RADIUS,
        GROUND_Y + CAM_HEIGHT + std::sin(t * 1.7f) * CAM_HEIGHT_AMP,
        std::sin(t) * CAM_RADIUS
    );

    const glm::vec3 target(0.0f, GROUND_Y + CAM_LOOK_Y, 0.0f);
    const glm::vec3 forward = glm::normalize(target - position);

    view->position = position;
    view->rotation = Math::lookRotation(forward);
}

void StressArena::updatePhysics() {
    if (!m_physicsOn) return;

    // Launch again any body that has left the pit.
    for (EntityId body : m_bodies) {
        Transform* held = scene().tryGet<Transform>(body);
        if (!held) continue;

        Transform& transform = *held;
        const bool escaped   = std::abs(transform.position.x) > PIT_HALF + 6.0f
            || std::abs(transform.position.z) > PIT_HALF + 6.0f
            || transform.position.y < GROUND_Y - PIT_DEPTH - 6.0f;
        if (!escaped) continue;

        transform.position = {
            m_churnRng.nextFloat(-PIT_HALF + 2.0f, PIT_HALF - 2.0f),
            GROUND_Y + m_churnRng.nextFloat(25.0f, 45.0f),
            m_churnRng.nextFloat(-PIT_HALF + 2.0f, PIT_HALF - 2.0f)
        };

        Rigidbody& rb = scene().get<Rigidbody>(body);
        rb.linearVelocity  = {m_churnRng.nextFloat(-2.0f, 2.0f), 0.0f, m_churnRng.nextFloat(-2.0f, 2.0f)};
        rb.angularVelocity = {
            m_churnRng.nextFloat(-3.0f, 3.0f),
            m_churnRng.nextFloat(-3.0f, 3.0f),
            m_churnRng.nextFloat(-3.0f, 3.0f)
        };
        Rigidbody::wake(rb);
    }
}

void StressArena::refreshUI(float dt) {
    ++m_frames;
    m_statsTimer += dt;
    if (m_statsTimer < 1.0f) return;

    const float fps = static_cast<float>(m_frames) / m_statsTimer;
    const float ms  = 1000.0f / (fps > 0.001f ? fps : 0.001f);
    m_statsTimer = 0.0f;
    m_frames     = 0;

    char buffer[256];

    if (UIText* stats = scene().tryGet<UIText>(m_uiStats)) {
        std::snprintf(
            buffer,
            sizeof(buffer),
            "%.1f fps   %.2f ms   %zu entities   %zu debris   camera:%s [%s]",
            static_cast<double>(fps),
            static_cast<double>(ms),
            scene().entityCount(),
            m_debris.size(),
            scriptedCamera ? "scripted" : "held",
            input().keyName(ACTION_CAMERA).c_str()
        );
        stats->text = buffer;
    }

    if (UIText* toggles = scene().tryGet<UIText>(m_uiToggles)) {
        const auto toggle = [this](const char* action, const char* name, bool on) {
            return input().keyName(action) + " " + name + (on ? ":on  " : ":OFF  ");
        };
        toggles->text = toggle(ACTION_LIGHTS, "light", m_lightsOn)
            + toggle(ACTION_SHADOWS, "shadow", m_shadowsOn) + toggle(ACTION_PROPS, "props", m_propsOn)
            + toggle(ACTION_PARTICLES, "fx", m_particlesOn) + toggle(ACTION_PHYSICS, "phys", m_physicsOn)
            + toggle(ACTION_ANIM, "anim", m_animationsOn) + toggle(ACTION_DECALS, "decal", m_decalsOn)
            + toggle(ACTION_FOG, "fog", m_fogOn) + toggle(ACTION_UI, "ui", m_uiOn)
            + input().keyName(ACTION_RESET) + " reset";
    }
}

void StressArena::setLightsEnabled(bool enabled) {
    for (EntityId light : m_lights) setHidden(light, !enabled);
    // The drone lamps are not in m_lights.
    for (Drone& drone : m_drones) setHidden(drone.lamp, !enabled);
}

void StressArena::setShadowsEnabled(bool enabled) {
    for (EntityId caster : m_shadowCasters) {
        if (Light* held = scene().tryGet<Light>(caster)) {
            held->shadows = enabled ? LightShadows::Live : LightShadows::None;
        }
    }
}

void StressArena::setPropsVisible(bool visible) {
    for (EntityId prop : m_props) setHidden(prop, !visible);
}

void StressArena::setParticlesEnabled(bool enabled) {
    for (EntityId emitter : m_emitters) {
        if (ParticleEmitter* e = scene().tryGet<ParticleEmitter>(emitter)) e->emitting = enabled;
    }
}

void StressArena::setPhysicsEnabled(bool enabled) {
    // A body with a disabled collider still falls. When physics is back on, updatePhysics launches it again.
    for (EntityId body : m_bodies) {
        if (Collider* col = scene().tryGet<Collider>(body)) col->enabled = enabled;
    }
    // New pieces read m_physicsOn when they spawn.
    for (EntityId piece : m_debris) {
        if (Collider* col = scene().tryGet<Collider>(piece)) col->enabled = enabled;
    }
}

void StressArena::setAnimationsEnabled(bool enabled) {
    for (EntityId spinner : m_spinners) {
        if (Animation* anim = scene().tryGet<Animation>(spinner)) anim->playing = enabled;
    }
    // The rotors are not in m_spinners.
    for (Drone& drone : m_drones) {
        if (!scene().isAlive(drone.body)) continue;
        HierarchyOperations::forEachChild(scene(), drone.body, [&](EntityId arm) {
            HierarchyOperations::forEachChild(scene(), arm, [&](EntityId rotor) {
                if (Animation* anim = scene().tryGet<Animation>(rotor)) anim->playing = enabled;
            });
        });
    }
}

void StressArena::setDecalsEnabled(bool enabled) {
    for (EntityId decal : m_decals) setHidden(decal, !enabled);
}

void StressArena::setUIVisible(bool visible) {
    setHidden(m_hudCanvas, !visible);
}

} // namespace Arena
