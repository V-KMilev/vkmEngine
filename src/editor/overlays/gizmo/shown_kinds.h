#pragma once

#include <iterator>
#include <tuple>

#include "base/reflect/reflect.h"
#include "debug/draw/debug_category.h"
#include "project_view.h"

namespace Vkm::Engine {

/// One kind of drawing that View > Show turns on and off.
struct ShownKind {
    bool GizmoVisibility::* shown;
    DebugCategory           category;
    const char*             label;
    bool                    startsGroup = false;  ///< Whether the menu draws a line above it.
};

inline constexpr ShownKind SHOWN_KINDS[] = {
    {&GizmoVisibility::lights,    DebugCategory::Lights,    "Lights"},
    {&GizmoVisibility::cameras,   DebugCategory::Cameras,   "Cameras"},
    {&GizmoVisibility::audio,     DebugCategory::Audio,     "Audio"},
    {&GizmoVisibility::acoustics, DebugCategory::Acoustics, "Acoustics"},
    {&GizmoVisibility::probes,    DebugCategory::Probes,    "Probes and Volumes"},
    {&GizmoVisibility::effects,   DebugCategory::Effects,   "Decals and Emitters"},
    {&GizmoVisibility::colliders, DebugCategory::Colliders, "Colliders and Joints", true},
    {&GizmoVisibility::contacts,  DebugCategory::Contacts,  "Contacts"},
    {&GizmoVisibility::bounds,    DebugCategory::Bounds,    "Bounds"},
    {&GizmoVisibility::skeletons, DebugCategory::Skeletons, "Skeletons"},
};  ///< In the order of View > Show.

static_assert(
    std::size(SHOWN_KINDS) == std::tuple_size_v<decltype(Reflect::Traits<GizmoVisibility>::fields())>,
    "a kind for each switch View > Show keeps"
);

/**
 * @brief Whether @p gizmos show the drawings of @p category.
 *
 * @param gizmos   The switches of View > Show.
 * @param category General and Selection have no switch, and the answer for them is false.
 * @return What the switch of the category's kind is set to.
 */
inline bool shows(const GizmoVisibility& gizmos, DebugCategory category) {
    for (const ShownKind& kind : SHOWN_KINDS) {
        if (kind.category == category) return gizmos.*kind.shown;
    }
    return false;
}

/**
 * @brief The kinds to draw this frame.
 *
 * While the game has the view, only those that are off until a person turns them on, to see them in play.
 *
 * @param chosen      What View > Show has on.
 * @param gameHasView InputOwnership::gameHasViewport().
 * @return The switches as this frame takes them.
 */
inline GizmoVisibility displayedGizmos(GizmoVisibility chosen, bool gameHasView) {
    const GizmoVisibility atFirst;
    for (const ShownKind& kind : SHOWN_KINDS) {
        if (gameHasView && atFirst.*kind.shown) chosen.*kind.shown = false;
    }
    return chosen;
}

} // namespace Vkm::Engine
