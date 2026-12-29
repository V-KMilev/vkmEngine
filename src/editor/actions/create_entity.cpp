#include "actions/create_entity.h"

#include <memory>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include "actions/asset_actions.h"
#include "actions/prefab_actions.h"
#include "asset_labels.h"
#include "base/math/axes.h"
#include "base/math/ray.h"
#include "base/math/rotation.h"
#include "core/frame_context.h"
#include "ecs/component/audio/audio_listener.h"
#include "ecs/component/audio/audio_source.h"
#include "ecs/component/audio/footsteps.h"
#include "ecs/component/effect/decal.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/landscape/water.h"
#include "ecs/component/light/irradiance_volume.h"
#include "ecs/component/light/light.h"
#include "ecs/component/light/reflection_probe.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/component/ui/ui_image.h"
#include "ecs/component/ui/ui_scroll.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/prefab_instances.h"
#include "ecs/scene.h"
#include "ecs/ui_build.h"
#include "editor_core_context.h"
#include "editor_state.h"
#include "engine_defaults.h"
#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "io/asset/engine_assets.h"
#include "resource/asset/terrain_asset.h"
#include "resource/resource_manager.h"
#include "system/physics/authoring/collider_fit.h"
#include "system/physics/authoring/ragdoll_build.h"
#include "undo/entity_commands.h"
#include "undo/entity_snapshot.h"
#include "view/view_placement.h"

namespace Vkm::Engine::EditorActions {

struct CreateKit {
    EditorCoreContext& ec;
    Scene&             scene;
    ResourceManager&   resources;
    EditorState&       state;
};

namespace {

constexpr float SEA_SIZE = 200.0f;  ///< The width of Create > Sea's surface, in meters.
constexpr float ICE_GRIP = 0.05f;   ///< Rigidbody::friction of a new water's ice.

const glm::vec2 LINE(240.0f, 36.0f);  ///< A text, a button or a choice.
const glm::vec2 SLIDER(240.0f, 12.0f);
const glm::vec2 TOGGLE(64.0f, 32.0f);

constexpr const char* WATER_TIP = "A pool on a material of its own. Set its Flow and stretch it: a river.";
constexpr const char* SEA_TIP   = "Water taking all of the scene's waves";
constexpr const char* SENSE_TIP = "A box that reports what moves into it (TriggerEvent) and blocks nothing";
constexpr const char* READY_TIP = "A ready-made prefab, copied into the project's prefabs/effects: open it to change it";
constexpr const char* BLAST_TIP = "Plays once and removes itself. A behavior places it where something blew up: prefabs/effects/explosion.json";

void addTerrainBody(Scene& scene, EntityId entity, TerrainHandle terrain) {
    scene.add(entity, Terrain{terrain});
    Rigidbody body;
    body.motion = Physics::Motion::Static;
    scene.add(entity, std::move(body));
    ColliderPart part;
    part.shape = ColliderShape::Terrain;
    Collider collider;
    collider.parts = {part};
    scene.add(entity, std::move(collider));
}

template <typename... Ts>
EntityId made(CreateKit& kit) {
    const EntityId entity = kit.scene.createEntity();
    (kit.scene.add(entity, Ts{}), ...);
    return entity;
}

template <LightType TYPE>
EntityId light(CreateKit& kit) {
    const EntityId entity = made<Transform>(kit);
    kit.scene.add(entity, generateLight(TYPE));
    // Straight down, because it hangs above the floor and an entity that is not turned faces level.
    if constexpr (TYPE == LightType::Spot) {
        kit.scene.get<Transform>(entity).rotation = Math::fromYawPitch(0.0f, -glm::half_pi<float>());
    }
    return entity;
}

// The first use copies one of the engine's shape files into the project.
MeshHandle shapeMesh(CreateKit& kit, const char* file) {
    return EngineDefaults::load<MeshAsset>(AssetName::mesh(file, 0), kit.resources);
}

EntityId shape(CreateKit& kit, const char* file) {
    const EntityId entity     = made<Transform>(kit);
    const MaterialHandle look = EngineDefaults::load<MaterialAsset>(EngineDefaults::MATERIAL, kit.resources);
    kit.scene.add(entity, Mesh{shapeMesh(kit, file), look});
    return entity;
}

EntityId camera(CreateKit& kit) {
    const EntityId entity = made<Transform>(kit);
    Camera cam;
    // Active only when the scene has no active camera, so that it does not take over the game's view.
    cam.active         = !ActiveCamera{}.of(kit.scene);
    cam.takesPlayerFov = true;
    kit.scene.add(entity, cam);
    return entity;
}

// The cylinder is a child, so that the character's own origin stays at its feet.
EntityId character(CreateKit& kit) {
    const EntityId entity = made<Transform>(kit);
    ColliderPart part;
    part.shape      = ColliderShape::Capsule;
    part.radius     = 0.3f;
    part.halfHeight = 0.6f;
    part.center     = {0.0f, part.halfHeight + part.radius, 0.0f};
    Collider collider;
    collider.parts = { part };
    kit.scene.add(entity, std::move(collider));

    Rigidbody body;
    body.mass = RagdollSettings{}.mass;
    kit.scene.add(entity, std::move(body));

    kit.scene.add(entity, CharacterController{});
    kit.scene.add(entity, Footsteps{});

    const float width  = 2.0f * part.radius;
    const float height = 2.0f * (part.halfHeight + part.radius);

    const EntityId shown = shape(kit, EngineShapes::CYLINDER);
    Transform& pose = kit.scene.get<Transform>(shown);
    pose.position   = part.center;
    pose.scale      = glm::vec3(width, height, width);
    kit.scene.add(shown, makeName("Body"));
    HierarchyOperations::setParent(kit.scene, shown, entity);
    return entity;
}

EntityId staticBody(CreateKit& kit) {
    const EntityId entity = shape(kit, EngineShapes::CUBE);
    kit.scene.get<Mesh>(entity).movable = false;
    Rigidbody body;
    body.motion = Physics::Motion::Static;
    kit.scene.add(entity, std::move(body));
    kit.scene.add(entity, Collider{});
    return entity;
}

EntityId trigger(CreateKit& kit) {
    const EntityId entity = made<Transform>(kit);
    Rigidbody body;
    body.motion = Physics::Motion::Static;
    kit.scene.add(entity, std::move(body));
    Collider collider;
    collider.isTrigger = true;
    kit.scene.add(entity, std::move(collider));
    return entity;
}

EntityId terrain(CreateKit& kit) {
    const EntityId entity = made<Transform>(kit);
    addTerrainBody(kit.scene, entity, createNewTerrain(kit.resources));
    openTerrain(kit.state, entity);
    return entity;
}

// Read from the engine's folder, because no scene names it.
MaterialHandle engineLook(CreateKit& kit, const char* name) {
    return loadAsset<MaterialAsset>(name, Loader::engine(kit.resources).readingNow());
}

EntityId waterSurface(CreateKit& kit, const char* file, const char* look, const char* name) {
    const EntityId entity     = made<Transform>(kit);
    const MaterialHandle base = engineLook(kit, look);
    Mesh surface{shapeMesh(kit, file), base ? copyMaterial(kit.resources, base, name) : MaterialHandle{}};
    surface.castShadows = false;
    surface.movable     = false;
    kit.scene.add(entity, surface);
    return entity;
}

EntityId water(CreateKit& kit) {
    const EntityId entity = waterSurface(kit, EngineShapes::POOL, EngineDefaults::WATER_LOOK, "Water");
    kit.scene.add(entity, Water{});
    // Its ice, once it is frozen over (docs/water.md).
    Rigidbody body;
    body.motion   = Physics::Motion::Static;
    body.friction = ICE_GRIP;
    kit.scene.add(entity, std::move(body));
    Collider collider;
    collider.parts.clear();
    addMeshCollider(kit.resources, collider, kit.scene.get<Mesh>(entity).mesh);
    kit.scene.add(entity, std::move(collider));
    return entity;
}

// Waves are drawn on a grid of the engine's own (docs/water.md), so the mesh only says where the sea is.
EntityId sea(CreateKit& kit) {
    const EntityId entity = waterSurface(kit, EngineShapes::PLANE, EngineDefaults::SEA_LOOK, "Sea");
    kit.scene.get<Transform>(entity).scale = glm::vec3(SEA_SIZE, 1.0f, SEA_SIZE);
    // A depth of 0 means no bottom.
    Water open;
    open.waves     = 1.0f;
    open.ripples   = 1.0f;
    open.depth     = 0.0f;
    open.foam      = 0.5f;
    open.waterline = 0.6f;
    kit.scene.add(entity, open);
    return entity;
}

EntityId effect(CreateKit& kit, const char* file) {
    return buildInstance(kit.ec, EngineDefaults::effect(file));
}

UIElement centered(const glm::vec2& size) {
    return UIElement::at({0.5f, 0.5f}, {0.0f, 0.0f}, size);
}

EntityId panel(CreateKit& kit) {
    return UI::panel(kit.scene, {}, UIElement{}, UIImage{}.color);
}

// A scroll view draws nothing, so it gets a panel.
EntityId scrollView(CreateKit& kit) {
    const EntityId view = panel(kit);
    kit.scene.add(view, UIScroll{});
    return view;
}

using K = EntityKind;
using I = EditorIcon;
using G = CreateGroup;

// In EntityKind's order.
constexpr std::array<EntityKindRow, static_cast<size_t>(EntityKind::Count)> KINDS = {{
    {K::Empty,            "Empty",             I::Empty,      G::Basics,    nullptr,   made<Transform>},
    {K::Camera,           "Camera",            I::Camera,     G::Basics,    nullptr,   camera},
    {K::DirectionalLight, "Directional Light", I::LightDir,   G::Lights,    nullptr,   light<LightType::Directional>},
    {K::PointLight,       "Point Light",       I::LightPoint, G::Lights,    nullptr,   light<LightType::Point>},
    {K::SpotLight,        "Spot Light",        I::LightSpot,  G::Lights,    nullptr,   light<LightType::Spot>},
    {K::ReflectionProbe,  "Reflection Probe",  I::Probe,      G::Lights,    nullptr,   made<Transform, ReflectionProbe>},
    {K::IrradianceVolume, "Irradiance Volume", I::Volume,     G::Lights,    nullptr,   made<Transform, IrradianceVolume>},
    {K::Cube,             "Cube",              I::Cube,       G::Shapes,    nullptr,   [](CreateKit& kit) { return shape(kit, EngineShapes::CUBE); }},
    {K::Sphere,           "Sphere",            I::Sphere,     G::Shapes,    nullptr,   [](CreateKit& kit) { return shape(kit, EngineShapes::SPHERE); }},
    {K::Cylinder,         "Cylinder",          I::Cylinder,   G::Shapes,    nullptr,   [](CreateKit& kit) { return shape(kit, EngineShapes::CYLINDER); }},
    {K::Plane,            "Plane",             I::Plane,      G::Shapes,    nullptr,   [](CreateKit& kit) { return shape(kit, EngineShapes::PLANE); }},
    {K::Cone,             "Cone",              I::Cone,       G::Shapes,    nullptr,   [](CreateKit& kit) { return shape(kit, EngineShapes::CONE); }},
    {K::Pyramid,          "Pyramid",           I::Pyramid,    G::Shapes,    nullptr,   [](CreateKit& kit) { return shape(kit, EngineShapes::PYRAMID); }},
    {K::Triangle,         "Triangle",          I::Triangle,   G::Shapes,    nullptr,   [](CreateKit& kit) { return shape(kit, EngineShapes::TRIANGLE); }},
    {K::Character,        "Character",         I::Character,  G::Physics,   nullptr,   character},
    {K::StaticBody,       "Static Body",       I::Colliders,  G::Physics,   nullptr,   staticBody},
    {K::Trigger,          "Trigger",           I::Colliders,  G::Physics,   SENSE_TIP, trigger},
    {K::ParticleEmitter,  "Particle Emitter",  I::Particle,   G::Effects,   nullptr,   made<Transform, ParticleEmitter>},
    {K::Decal,            "Decal",             I::Decal,      G::Effects,   nullptr,   made<Transform, Decal>},
    {K::Campfire,         "Campfire",          I::Particle,   G::Effects,   READY_TIP, [](CreateKit& kit) { return effect(kit, EngineDefaults::Effects::CAMPFIRE); }},
    {K::Torch,            "Torch",             I::Particle,   G::Effects,   READY_TIP, [](CreateKit& kit) { return effect(kit, EngineDefaults::Effects::TORCH); }},
    {K::Smoke,            "Smoke",             I::Particle,   G::Effects,   READY_TIP, [](CreateKit& kit) { return effect(kit, EngineDefaults::Effects::SMOKE); }},
    {K::Explosion,        "Explosion",         I::Particle,   G::Effects,   BLAST_TIP, [](CreateKit& kit) { return effect(kit, EngineDefaults::Effects::EXPLOSION); }},
    {K::AudioSource,      "Audio Source",      I::Audio,      G::Audio,     nullptr,   made<Transform, AudioSource>},
    {K::AudioListener,    "Audio Listener",    I::Listener,   G::Audio,     nullptr,   made<Transform, AudioListener>},
    {K::UICanvas,         "UI Canvas",         I::UICanvas,   G::UI,        nullptr,   [](CreateKit& kit) { return UI::canvas(kit.scene, {}); }},
    {K::UIPanel,          "UI Panel",          I::UIImage,    G::UI,        nullptr,   panel},
    {K::UIScrollView,     "UI Scroll View",    I::UIScroll,   G::UI,        nullptr,   scrollView},
    {K::UIText,           "UI Text",           I::UIText,     G::UI,        nullptr,   [](CreateKit& kit) { return UI::text(kit.scene, {}, centered(LINE), "Text"); }},
    {K::UIButton,         "UI Button",         I::UIButton,   G::UI,        nullptr,   [](CreateKit& kit) { return UI::button(kit.scene, {}, centered(LINE), "Button"); }},
    {K::UISlider,         "UI Slider",         I::UISlider,   G::UI,        nullptr,   [](CreateKit& kit) { return UI::slider(kit.scene, {}, centered(SLIDER), 0.0f, 1.0f, 0.5f); }},
    {K::UIToggle,         "UI Toggle",         I::UIToggle,   G::UI,        nullptr,   [](CreateKit& kit) { return UI::toggle(kit.scene, {}, centered(TOGGLE), false); }},
    {K::UIChoice,         "UI Choice",         I::UIChoice,   G::UI,        nullptr,   [](CreateKit& kit) { return UI::choice(kit.scene, {}, centered(LINE), {"Low", "Medium", "High"}, 1); }},
    {K::UITextField,      "UI Text Field",     I::UIText,     G::UI,        nullptr,   [](CreateKit& kit) { return UI::textField(kit.scene, {}, centered(LINE), ""); }},
    {K::Terrain,          "Terrain",           I::Terrain,    G::Landscape, nullptr,   terrain},
    {K::Water,            "Water",             I::Plane,      G::Landscape, WATER_TIP, water},
    {K::Sea,              "Sea",               I::Plane,      G::Landscape, SEA_TIP,   sea},
}};

constexpr bool rowsInOrder() {
    for (size_t i = 0; i < KINDS.size(); ++i) {
        if (static_cast<size_t>(KINDS[i].kind) != i) return false;
    }
    return true;
}
static_assert(rowsInOrder(), "every EntityKind has its row in KINDS, in order");

EntityId build(CreateKit& kit, EntityKind kind) {
    const EntityKindRow& row = KINDS[static_cast<size_t>(kind)];
    const EntityId entity    = row.build(kit);
    if (!entity) return {};
    // Replaces a name that the builder gave.
    kit.scene.getOrAdd<Name>(entity) = makeName(row.name);
    return entity;
}

// The selected canvas or element, or else the scene's first canvas that shows and is not in a prefab instance. Null when there is none.
EntityId canvasFor(const Scene& scene, const EditorState& state) {
    const EntityId active = state.document.selection.active();
    if (scene.has<UICanvas>(active) || scene.has<UIElement>(active)) return active;
    EntityId first{};
    scene.forEach<UICanvas>([&](EntityId id, const UICanvas&) {
        if (Prefab::instanceRootOf(scene, id) || isHidden(scene, id)) return;
        if (!first || id.slot() < first.slot()) first = id;
    });
    return first;
}

void recordCreated(Scene& scene, EditorState& state, EntityId entity) {
    SubtreeSnapshot made = SubtreeSnapshot::capture(scene, entity);
    state.document.commands.push(std::make_unique<CreateSubtreeCommand>(std::move(made), "Create Entity"));
}

EntityId namedEntity(Scene& scene, const std::string& name) {
    const EntityId entity = scene.createEntity();
    scene.add(entity, Transform{});
    scene.add(entity, makeName(name.empty() ? "Entity" : name));
    return entity;
}

EntityId meshEntity(Scene& scene, ResourceManager& resources, MeshHandle mesh) {
    const MeshAsset* asset = resources.tryGet(mesh);
    if (!asset) return {};
    const std::string own   = asset->material;
    const EntityId entity   = namedEntity(scene, assetShortName(asset->name()));
    MaterialHandle material = own.empty() ? MaterialHandle{} : loadAsset<MaterialAsset>(own, resources);
    if (!material) material = EngineDefaults::load<MaterialAsset>(EngineDefaults::MATERIAL, resources);
    scene.add(entity, Mesh{mesh, material});
    return entity;
}

EntityId soundEntity(Scene& scene, const ResourceManager& resources, AudioClipHandle clip) {
    const AudioClipAsset* asset = resources.tryGet(clip);
    if (!asset) return {};
    const EntityId entity = namedEntity(scene, assetShortName(asset->name()));
    AudioSource source;
    source.clip = clip;
    scene.add(entity, std::move(source));
    return entity;
}

EntityId terrainEntity(Scene& scene, const ResourceManager& resources, TerrainHandle terrain) {
    if (!resources.tryGet(terrain)) return {};
    const EntityId entity = namedEntity(scene, "Terrain");
    addTerrainBody(scene, entity, terrain);
    return entity;
}

// Null for a kind that makesEntity() refuses, and for an asset that is not loaded.
EntityId assetEntity(Scene& scene, ResourceManager& resources, AssetType type, StorageIndex key) {
    switch (type) {
        case AssetType::Mesh:      return meshEntity(scene, resources, MeshHandle{key});
        case AssetType::AudioClip: return soundEntity(scene, resources, AudioClipHandle{key});
        case AssetType::Terrain:   return terrainEntity(scene, resources, TerrainHandle{key});
        default:                   return {};
    }
}

// LAMP_HEIGHT above the surface that the lamp is at, or halfway up to a ceiling that is too low for it.
void hangLamp(Scene& scene, const ResourceManager& resources, EntityId entity) {
    Light& lamp = scene.get<Light>(entity);
    glm::vec3& position = scene.get<Transform>(entity).position;
    // The ray starts above the surface by the bulb's size. From the surface itself it could meet that surface.
    const float bulb   = lamp.sourceRadius;
    const auto ceiling = ViewPlacement::firstSurface(scene, resources, {position + Math::WORLD_UP * bulb, Math::WORLD_UP});
    const bool low     = ceiling && ceiling->t <= Light::LAMP_HEIGHT;
    const float height = low ? 0.5f * (bulb + ceiling->t) : Light::LAMP_HEIGHT;
    position.y += height;
    // Light falls off with the square of the distance, so a lamp that hangs lower needs less to light what is under it alike.
    const float share = height / Light::LAMP_HEIGHT;
    lamp.intensity *= share * share;
}

// On what is below it. A little over it, as the two would show in stripes on one plane.
void layPool(Scene& scene, const ResourceManager& resources, EntityId entity) {
    constexpr float LIES_OVER = 0.05f;
    glm::vec3& position = scene.get<Transform>(entity).position;
    position.y += LIES_OVER;
    if (const std::optional<float> drop = ViewPlacement::dropBelow(scene, resources, entity)) position.y += LIES_OVER - *drop;
}

} // namespace

EntityId createEntity(EditorCoreContext& ec, EntityKind kind, const ViewAim& aim, EntityId parent) {
    Scene& scene = ec.frame.scene;
    ResourceManager& resources = ec.frame.resources;
    EditorState& state = ec.state;
    CreateKit kit{ec, scene, resources, state};
    const EntityId entity = build(kit, kind);
    if (!entity) return {};

    Transform* placed = scene.tryGet<Transform>(entity);
    if (placed && !parent && kind != EntityKind::Terrain && kind != EntityKind::Sea) {
        if (kind == EntityKind::Camera && aim.known) {
            placed->position = aim.ray.origin;
            placed->rotation = aim.rotation;
        } else {
            const bool atSurface = ViewPlacement::place(scene, resources, entity, aim);
            const Light* light   = scene.tryGet<Light>(entity);
            const bool isLamp    = light && light->type != LightType::Directional;
            // A surface seen from below is a ceiling, and a lamp above it would light another room.
            if (isLamp && atSurface && aim.ray.direction.y < 0.0f) hangLamp(scene, resources, entity);
            if (kind == EntityKind::Water) layPool(scene, resources, entity);
        }
    }

    // A UI element is drawn only below a UICanvas that shows, so a scene without one gets it in the same step.
    EntityId top = entity;
    if (!parent && scene.has<UIElement>(entity)) {
        parent = canvasFor(scene, state);
        if (!parent) {
            parent = build(kit, EntityKind::UICanvas);
            top    = parent;
        }
    }
    if (parent) HierarchyOperations::setParent(scene, entity, parent);

    recordCreated(scene, state, top);
    state.document.selection.select(entity);
    return entity;
}

const std::array<EntityKindRow, static_cast<size_t>(EntityKind::Count)>& entityKinds() {
    return KINDS;
}

bool makesEntity(AssetType type) {
    return type == AssetType::Mesh || type == AssetType::AudioClip || type == AssetType::Terrain;
}

EntityId placeAsset(EditorCoreContext& ec, AssetType type, StorageIndex key, const ViewAim& aim) {
    Scene& scene = ec.frame.scene;
    ResourceManager& resources = ec.frame.resources;
    const EntityId entity = assetEntity(scene, resources, type, key);
    if (!entity) return {};
    // A terrain stays at the origin, as one made with Create does.
    if (type != AssetType::Terrain) ViewPlacement::place(scene, resources, entity, aim);
    recordCreated(scene, ec.state, entity);
    ec.state.document.selection.select(entity);
    return entity;
}

} // namespace Vkm::Engine::EditorActions
