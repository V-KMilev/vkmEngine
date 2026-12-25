#pragma once

#include "debug/draw/debug_category.h"
#include "editor_state.h"

namespace Vkm::Engine {

/// One kind of drawing that View > Show turns on and off.
struct ShownKind {
    DebugCategory category;
    const char*   label;
    bool          startsGroup = false;  ///< Whether the menu draws a line above it.
};

inline constexpr ShownKind SHOWN_KINDS[] = {
    {DebugCategory::Lights,    "Lights"},
    {DebugCategory::Cameras,   "Cameras"},
    {DebugCategory::Audio,     "Audio"},
    {DebugCategory::Acoustics, "Acoustics"},
    {DebugCategory::Probes,    "Probes and Volumes"},
    {DebugCategory::Decals,    "Decals"},
    {DebugCategory::Emitters,  "Emitters"},
    {DebugCategory::Colliders, "Colliders and Joints", true},
    {DebugCategory::Contacts,  "Contacts"},
    {DebugCategory::Bounds,    "Bounds"},
    {DebugCategory::Skeletons, "Skeletons"},
};  ///< In the order of View > Show.

/**
 * @brief Whether the viewport shows the drawings of @p kind.
 *
 * @param gizmos      What the person chose in View > Show.
 * @param kind        One of SHOWN_KINDS.
 * @param gameHasView InputOwnership::gameHasViewport().
 * @return The tick of the kind's row in the view as it is now.
 */
inline bool shows(const GizmoVisibility& gizmos, DebugCategory kind, bool gameHasView) {
    return gameHasView ? isIn(gizmos.overGame, kind) : !isIn(gizmos.hidden, kind);
}

/**
 * @brief Turn the drawings of @p kind on or off, in the view as it is now.
 *
 * @param gizmos      Takes the choice.
 * @param kind        One of SHOWN_KINDS.
 * @param gameHasView InputOwnership::gameHasViewport().
 */
inline void toggle(GizmoVisibility& gizmos, DebugCategory kind, bool gameHasView) {
    toggleIn(gameHasView ? gizmos.overGame : gizmos.hidden, kind);
}

} // namespace Vkm::Engine
