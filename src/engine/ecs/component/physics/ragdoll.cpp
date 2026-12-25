#include "ecs/component/physics/ragdoll.h"

#include "ecs/component/animation/animator.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"

namespace Vkm::Engine {

void destroyRagdollBodies(Scene& scene, const Ragdoll& ragdoll) {
    for (const RagdollBone& bone : ragdoll.bones) {
        if (bone.body && scene.isAlive(bone.body)) scene.destroyEntity(bone.body);
    }
    if (ragdoll.root && scene.isAlive(ragdoll.root)) scene.destroyEntity(ragdoll.root);
}

EntityId ragdollRig(const Scene& scene, EntityId owner) {
    return HierarchyOperations::findInSelfOrDescendants<Animator>(scene, owner);
}

namespace {

// A body passed to fn may be dead.
template<typename Fn>
void forEachPosedBody(const Scene& scene, Fn&& fn) {
    const auto* ragdolls = scene.storage<Ragdoll>();
    if (!ragdolls) return;

    for (size_t i = 0; i < ragdolls->size(); ++i) {
        const Ragdoll& ragdoll = ragdolls->dataAt(static_cast<uint32_t>(i));
        if (ragdoll.active) continue;
        for (const RagdollBone& bone : ragdoll.bones) fn(bone.body);
    }
}

} // namespace

bool isPosedByAnimation(const Scene& scene, EntityId entity) {
    bool posed = false;
    forEachPosedBody(scene, [&](EntityId body) { posed = posed || body == entity; });
    return posed && scene.isAlive(entity);
}

void markPosedByAnimation(const Scene& scene, std::vector<bool>& bySlot) {
    bySlot.clear();
    forEachPosedBody(scene, [&](EntityId body) {
        // The whole id, because the slot of a dead bone may hold another entity.
        if (!scene.isAlive(body)) return;
        if (bySlot.size() <= body.slot()) bySlot.resize(body.slot() + 1, false);
        bySlot[body.slot()] = true;
    });
}

} // namespace Vkm::Engine
