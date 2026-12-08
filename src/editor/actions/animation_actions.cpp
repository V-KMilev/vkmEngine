#include "actions/animation_actions.h"

#include <memory>
#include <utility>

#include "ecs/scene.h"
#include "editor_core_context.h"
#include "editor_state.h"
#include "session/play_session.h"
#include "system/animation/animation_system.h"
#include "undo/component_edit.h"
#include "undo/composite_command.h"

namespace Vkm::Engine::EditorActions {

void poseAtPlayhead(EditorCoreContext& ec, EntityId id, const char* label) {
    Scene& scene = ec.frame.scene;
    const Animation& anim = scene.get<Animation>(id);
    Transform& pose = scene.get<Transform>(id);
    const Transform was = pose;
    AnimationSystem::poseAt(anim, anim.time, pose);
    const bool playing = ec.play.isPlaying();
    if (auto step = poseStep({scene, ec.frame.resources, id, was, pose, label}, playing)) {
        ec.state.document.commands.push(std::move(step));
    }
}

void editAnimation(EditorCoreContext& ec, EntityId id, const AnimationEdit& edit, const char* label) {
    Scene& scene = ec.frame.scene;
    ResourceManager& resources = ec.frame.resources;
    Animation& anim = scene.get<Animation>(id);
    Transform& pose = scene.get<Transform>(id);
    const Animation was = anim;
    const Transform from = pose;
    if (edit.keyed) {
        anim = edit.anim;
    } else {
        anim.time    = edit.anim.time;
        anim.playing = edit.anim.playing;
    }
    pose = edit.pose;
    // One composite, because CommandStack::push merges only into the top step.
    auto step = std::make_unique<CompositeCommand>(label);
    if (edit.keyed) step->add(editStep<Animation>({scene, resources, id, was, anim, label}));
    if (auto posed = poseStep({scene, resources, id, from, pose, label}, ec.play.isPlaying())) {
        step->add(std::move(posed));
    }
    if (!step->empty()) ec.state.document.commands.push(std::move(step));
}

} // namespace Vkm::Engine::EditorActions
