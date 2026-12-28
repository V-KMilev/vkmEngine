#pragma once

/**
 * @brief The components that a scene file can hold, with one row X(Type, "Key") for each.
 *
 * The key is part of the file format.
 *
 * Hierarchy has no row, because its parent may not exist yet when an entity is read. VKM_SCENE_VALUE_COMPONENTS leaves out ScriptComponent, whose behaviors are of the game's own types.
 *
 * The types are only declared here, so a file that names a key or a row pays for no component. A .cpp that expands the list against the types themselves includes io/scene/scene_component_types.h.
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
    X(CharacterEye,        "CharacterEye")        \
    X(Buoyancy,            "Buoyancy")            \
    X(Joint,               "Joint")               \
    X(Ragdoll,             "Ragdoll")             \
    X(Animation,           "Animation")           \
    X(Animator,            "Animator")            \
    X(BoneSocket,          "BoneSocket")          \
    X(AudioSource,         "AudioSource")         \
    X(AudioListener,       "AudioListener")       \
    X(GroundSound,         "GroundSound")         \
    X(Footsteps,           "Footsteps")           \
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
    X(UISetting,           "UISetting")           \
    X(UIKeyBinding,        "UIKeyBinding")        \
    X(UITextField,         "UITextField")         \
    X(UIStats,             "UIStats")             \
    X(UIHint,              "UIHint")              \
    X(UITab,               "UITab")               \
    X(NetLocal,            "NetLocal")

namespace Vkm::Engine {

#define VKM_SCENE_FORWARD_DECL(Type, Key) struct Type;
VKM_SCENE_COMPONENTS(VKM_SCENE_FORWARD_DECL)
#undef VKM_SCENE_FORWARD_DECL
class Hierarchy;

/**
 * @brief The key under which a scene or a prefab file stores a @p T.
 *
 * Hierarchy has one too.
 */
template<typename T>
constexpr const char* sceneKey();

#define VKM_SCENE_KEY_OF(Type, Key) \
    template<>                      \
    constexpr const char* sceneKey<Type>() { return Key; }
VKM_SCENE_COMPONENTS(VKM_SCENE_KEY_OF)
VKM_SCENE_KEY_OF(Hierarchy, "Hierarchy")
#undef VKM_SCENE_KEY_OF

} // namespace Vkm::Engine
