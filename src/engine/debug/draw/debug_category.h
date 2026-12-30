#pragma once

#include <cstdint>

#include "base/reflect/enum_names.h"

namespace Vkm::Engine {

/**
 * @brief What a debug drawing is about.
 *
 * General is for gameplay code and tools, and the engine draws the others.
 */
enum class DebugCategory : uint8_t {
    General,
    Colliders,  ///< Colliders and joints
    Contacts,   ///< Where bodies touched in the last tick, and how hard the solver pushed
    Audio,      ///< How far the audio sources reach, and which way the listeners face
    Acoustics,  ///< The rays of the listener: those that measure the room, and the one to each sound
    Lights,
    Probes,     ///< Reflection probes and irradiance volumes
    Cameras,
    Skeletons,
    Decals,     ///< The box of each decal, and the way it lays its material
    Emitters,   ///< Where each particle emitter sends its particles from
    Bounds,     ///< The world bounding box of every mesh that is drawn
    Selection,  ///< The entities in the focus (DebugDraw::setFocus): a box around the mesh of each and those of the entities below it, and its other shapes while their own category is not shown
    FrameRate,  ///< The frame rate as text on the screen of the game (FrameRateReadout)

    Count  ///< Keep last.
};

} // namespace Vkm::Engine

VKM_ENUM_NAMES(
    ::Vkm::Engine::DebugCategory,
    "General",
    "Colliders",
    "Contacts",
    "Audio",
    "Acoustics",
    "Lights",
    "Probes",
    "Cameras",
    "Skeletons",
    "Decals",
    "Emitters",
    "Bounds",
    "Selection",
    "FrameRate"
)
