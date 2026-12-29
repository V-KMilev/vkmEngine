#pragma once

#include <array>
#include <cstddef>

#include "base/container/storage_index.h"
#include "ecs/entity.h"
#include "editor_icon.h"
#include "resource/asset_type.h"

namespace Vkm::Engine {

struct EditorCoreContext;
struct ViewAim;

namespace EditorActions {

/// The kinds of entity that Create makes, in the order of its list.
enum class EntityKind {
    Empty, Camera,
    DirectionalLight, PointLight, SpotLight, ReflectionProbe, IrradianceVolume,
    Cube, Sphere, Cylinder, Plane, Cone, Pyramid, Triangle,
    Character, StaticBody, Trigger,
    ParticleEmitter, Decal, Campfire, Torch, Smoke, Explosion,
    AudioSource, AudioListener,
    UICanvas, UIPanel, UIScrollView, UIText, UIButton, UISlider, UIToggle, UIChoice, UITextField,
    Terrain, Water, Sea,
    Count
};

/// The sections of Create's list.
enum class CreateGroup { Basics, Lights, Shapes, Physics, Effects, Audio, UI, Landscape, Count };

struct CreateKit;

using MakeEntity = EntityId (*)(CreateKit& kit);

/// A kind of entity and its item in Create's list.
struct EntityKindRow {
    EntityKind  kind;
    const char* name;   ///< The Name of the new entity, and the text of the item.
    EditorIcon  icon;
    CreateGroup group;
    const char* tip;    ///< The tooltip of the item, or null.
    MakeEntity  build;  ///< Makes the entity with its components and children. Null, with a toast, when it could not.
};

/// The rows of all kinds, indexed by EntityKind.
const std::array<EntityKindRow, static_cast<size_t>(EntityKind::Count)>& entityKinds();

/**
 * @brief Create an entity as one undo step, and select it.
 *
 * Without a parent it goes where @p aim looks, but a terrain and a sea go to the origin.
 *
 * @param ec     The frame.
 * @param kind   The kind to make.
 * @param aim    A view, or an unknown one for the origin.
 * @param parent The parent. With none, a UI element goes under the selected canvas or element, or else under the first canvas that shows and is in no prefab instance, which is made when there is none. The rest goes to the top of the scene.
 * @return The new entity, or null with a toast when an effect's prefab could not be built.
 */
EntityId createEntity(EditorCoreContext& ec, EntityKind kind, const ViewAim& aim, EntityId parent = {});

/**
 * @brief Whether placeAsset() makes an entity from an asset of @p type.
 *
 * @param type The asset's kind.
 * @return True for a mesh, a sound and a terrain.
 */
bool makesEntity(AssetType type);

/**
 * @brief Make an entity from an asset where @p aim looks and select it, as one undo step.
 *
 * @param ec   The frame.
 * @param type The asset's kind.
 * @param key  The asset handle's key.
 * @param aim  Where it goes (ViewPlacement::place). A terrain stays at the origin.
 * @return The new entity, or null when makesEntity() refuses the kind or the asset is not loaded.
 */
EntityId placeAsset(EditorCoreContext& ec, AssetType type, StorageIndex key, const ViewAim& aim);

} // namespace EditorActions

} // namespace Vkm::Engine
