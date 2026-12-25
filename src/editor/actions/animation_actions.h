#pragma once

#include "ecs/component/animation/animation.h"
#include "ecs/component/scene/transform.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

struct EditorCoreContext;

namespace EditorActions {

/**
 * @brief Pose the Transform of @p id as its Animation is now.
 *
 * This is one undo step, but none during play.
 *
 * @param ec    The frame.
 * @param id    An entity with an Animation and a Transform.
 * @param label The text of the history entry. The command keeps the pointer.
 */
void poseAtPlayhead(EditorCoreContext& ec, EntityId id, const char* label);

/// What the Animation panel made of an entity in one frame.
struct AnimationEdit {
    Animation anim;
    Transform pose;
    bool      keyed = false;  ///< Whether a saved field of the clip changed, and not only its time or play state.
};

/**
 * @brief Set the Animation and the Transform of @p id, as one undo step.
 *
 * No step records the clip's time or play state.
 *
 * @param ec    The frame.
 * @param id    An entity with an Animation and a Transform.
 * @param edit  The new values.
 * @param label The text of the history entry. The command keeps the pointer.
 */
void editAnimation(EditorCoreContext& ec, EntityId id, const AnimationEdit& edit, const char* label);

} // namespace EditorActions

} // namespace Vkm::Engine
