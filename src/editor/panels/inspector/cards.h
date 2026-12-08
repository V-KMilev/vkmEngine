#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <glm/gtc/quaternion.hpp>

#include "core/frame_context.h"
#include "ecs/entity.h"
#include "io/scene/scene_components.h"
#include "system/physics/authoring/ragdoll_build.h"

#include "panels/inspector/card_info.h"
#include "ui/editor_context.h"
#include "ui/rows.h"
#include "ui/file_picker.h"
#include "ui/style/editor_icons.h"
#include "ui/euler_cache.h"

namespace Vkm::Engine {

class ResourceManager;
class Scene;
struct EditorState;

/// What the cards remember between frames for the entity they show.
struct CardMemory {
    EulerCache<EntityId>                                  transformEuler;         ///< The angles of the Transform's rotation.
    EulerCache<EntityId>                                  socketEuler;            ///< The angles of the Bone Socket's offset.
    std::unordered_map<const glm::quat*, EulerCache<int>> behaviorEulers;         ///< The angles of each rotation in a behavior, by the address of its quaternion.
    std::vector<std::string>                              prefabs;                ///< Read from the disk when the list of a Prefab field opens.
    FilePicker                                            environmentHdr;         ///< For the World's sky image.
    RagdollSettings                                       ragdollSettings{};
    EntityId                                              meshColliderEmpty;      ///< The entity whose last Make Mesh Collider found no whole triangle in its mesh.
    int                                                   colliderFitDetail = 4;  ///< The `detail` that Fit to Mesh gives fitBoxesToMesh().
    int                                                   lodLevels         = 2;  ///< How many levels the LOD card's Generate builds below the mesh.
};

/// What the Inspector gives each card besides its component.
struct CardContext {
    EditorContext&        ec;
    EntityId              id;
    EntityId              gameEye;  ///< The camera that the game renders through, or the one that a play session would start with.
    CardMemory&           memory;
    std::function<void()> after;    ///< Run after the card's undo step is pushed. For an action that replaces the component, or changes more than it.

    const Scene&     scene() const { return ec.world(); }
    ResourceManager& resources() const { return ec.frame.resources; }
    EditorState&     state() const { return ec.state; }
};

// A component that has rows does not link without its drawCard. Name needs none, because the Inspector's header edits it.
#define VKM_CARD(Type, Key) void drawCard(Rows<Type>& rows, CardContext& card);
VKM_SCENE_VALUE_COMPONENTS(VKM_CARD)
#undef VKM_CARD

/**
 * @brief Draw the three rows of a Transform: position, rotation as Euler angles, and scale.
 *
 * @param c     The rows of the Transform, which can be a part of another component.
 * @param euler Keeps the angles of the rotation between frames.
 * @param id    The entity of the Transform. When it changes, the angles in @p euler are read again.
 */
void transformRows(Rows<Transform>& c, EulerCache<EntityId>& euler, EntityId id);

/**
 * @brief Draw a card for each behavior of the entity.
 *
 * Each change is one undo step.
 *
 * @param card Its entity must have a ScriptComponent.
 */
void drawBehaviorCards(CardContext& card);

/**
 * @brief Draw the cards of the World, which edit the scene's Environment and its physics settings.
 *
 * @param card Its `id` is empty.
 */
void drawWorldCards(CardContext& card);

} // namespace Vkm::Engine
