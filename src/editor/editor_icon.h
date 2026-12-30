#pragma once

namespace Vkm::Engine {

/// The editor's icons, each a glyph of `assets/engine/fonts/lucide.ttf`.
enum class EditorIcon {
    Select, Move, Rotate, Scale,
    SpaceLocal, SpaceWorld, Snap,
    Focus, Trash,
    Key, Plus, Cross,
    Entity, Mesh, Camera, LightDir, LightPoint, LightSpot, Anim,
    Probe, Volume, Decal, Particle, UIWidget, Audio, Audio2D, Listener,
    UICanvas, UIText, UIImage, UIButton, UIScroll, UISlider, UIToggle, UIChoice,
    Cube, Sphere, Cylinder, Plane, Pyramid, Cone, Triangle,
    Empty, Import, Colliders, Material, Texture, Skeleton,
    Character, Ragdoll, Joint, Prefab, Socket,
    Frame, Perspective, Orthographic,
    Terrain, Raise, Lower, Smooth, Flatten, Paint, Plants,
    Info, Warning, Error, Check, More, Search, Copy, Terminal, ArrowDown, ArrowUp,
    ChevronDown, ChevronRight, Ellipsis, Weight, Script, Levels, Water, Fog, NetLocal,
    Eye, EyeOff, Lock, LockOpen,
    Display, Keyboard, Folder, Network, Gamepad,
    None,  ///< No glyph.
    Count
};

} // namespace Vkm::Engine
