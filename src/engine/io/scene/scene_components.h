#pragma once

#include "ecs/component/animation/animation.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/animation/bone_socket.h"
#include "ecs/component/audio/audio_listener.h"
#include "ecs/component/audio/audio_source.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/physics/buoyancy.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/joint.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/follow_camera.h"
#include "ecs/component/effect/decal.h"
#include "ecs/component/render/outline.h"
#include "ecs/component/light/irradiance_volume.h"
#include "ecs/component/light/light.h"
#include "ecs/component/render/lod.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/light/reflection_probe.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/landscape/water.h"
#include "ecs/component/ui/ui_button.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/component/ui/ui_choice.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/component/ui/ui_image.h"
#include "ecs/component/net/net_local.h"
#include "ecs/component/ui/ui_scroll.h"
#include "ecs/component/ui/ui_slider.h"
#include "ecs/component/ui/ui_stack.h"
#include "ecs/component/ui/ui_toggle.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/component/script/script_component.h"

/**
 * @brief The components that a scene file can hold, with one row X(Type, "Key") for each. The key is part of the file format.
 *
 * Hierarchy has no row, because its parent may not exist yet when an entity is read. VKM_SCENE_VALUE_COMPONENTS leaves out ScriptComponent, which the editor changes as a whole.
 */
#define VKM_SCENE_COMPONENTS(X)   \
    VKM_SCENE_VALUE_COMPONENTS(X) \
    X(ScriptComponent, "Script")

#define VKM_SCENE_VALUE_COMPONENTS(X)             \
    X(Name,                "Name")                \
    X(Transform,           "Transform")           \
    X(Hidden,              "Hidden")              \
    X(Mesh,                "Mesh")                \
    X(LOD,                 "LOD")                 \
    X(Light,               "Light")               \
    X(Camera,              "Camera")              \
    X(FollowCamera,        "FollowCamera")        \
    X(Decal,               "Decal")               \
    X(Outline,             "Outline")             \
    X(ParticleEmitter,     "ParticleEmitter")     \
    X(ReflectionProbe,     "ReflectionProbe")     \
    X(IrradianceVolume,    "IrradianceVolume")    \
    X(Water,               "Water")               \
    X(Terrain,             "Terrain")             \
    X(Rigidbody,           "Rigidbody")           \
    X(Collider,            "Collider")            \
    X(CharacterController, "CharacterController") \
    X(Buoyancy,            "Buoyancy")            \
    X(Joint,               "Joint")               \
    X(Ragdoll,             "Ragdoll")             \
    X(Animation,           "Animation")           \
    X(Animator,            "Animator")            \
    X(BoneSocket,          "BoneSocket")          \
    X(AudioSource,         "AudioSource")         \
    X(AudioListener,       "AudioListener")       \
    X(UICanvas,            "UICanvas")            \
    X(UIElement,           "UIElement")           \
    X(UIImage,             "UIImage")             \
    X(UIText,              "UIText")              \
    X(UIButton,            "UIButton")            \
    X(UIScroll,            "UIScroll")            \
    X(UIStack,             "UIStack")             \
    X(UISlider,            "UISlider")            \
    X(UIToggle,            "UIToggle")            \
    X(UIChoice,            "UIChoice")            \
    X(NetLocal,            "NetLocal")

namespace Vkm::Engine {

/// The key under which a scene or a prefab file stores a @p T. Hierarchy has one too.
template<typename T>
constexpr const char* sceneKey();

#define VKM_SCENE_KEY_OF(Type, Key) \
    template<>                      \
    constexpr const char* sceneKey<Type>() { return Key; }
VKM_SCENE_COMPONENTS(VKM_SCENE_KEY_OF)
VKM_SCENE_KEY_OF(Hierarchy, "Hierarchy")
#undef VKM_SCENE_KEY_OF

} // namespace Vkm::Engine
