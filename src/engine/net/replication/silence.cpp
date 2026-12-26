#include "net/replication/silence.h"

#include "debug/error/engine_error_log.h"
#include "ecs/component/net/net_local.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "net/wire/codecs.h"
#include "net/wire/schema.h"

namespace Vkm::Engine {

namespace {

// One made Static while it moves stands where only the server knows.
bool isFixedBody(const Scene& scene, EntityId entity) {
    const Rigidbody* body = scene.tryGet<Rigidbody>(entity);
    return body && body->motion == Physics::Motion::Static && !body->couldMove;
}

bool isFixedMesh(const Scene& scene, EntityId entity) {
    const Mesh* mesh = scene.tryGet<Mesh>(entity);
    return mesh && !mesh->movable && !scene.has<Rigidbody>(entity);
}

NetSilence classify(const Scene& scene, EntityId entity, bool posed) {
    if (runsAtEachEnd(scene, entity)) return NetSilence::Local;
    if (posed)                        return NetSilence::PosedByAnimation;
    if (isFixedBody(scene, entity))   return NetSilence::StaticBody;
    if (isFixedMesh(scene, entity))   return NetSilence::FixedMesh;
    return NetSilence::None;
}

void reportIfSilenced(const Scene& scene, EntityId holder, const std::string& type) {
    const NetSilenceText why = explain(netSilence(scene, holder));
    if (!why.label) return;
    const std::string said = "its " + type + " is replicated, but no other end is ever told of it: ";
    reportError(
        "Network",
        described(scene, holder),
        said + "move it to an entity on the wire. Off the wire: " + why.label + ". " + why.explanation
    );
}

} // namespace

bool runsAtEachEnd(const Scene& scene, EntityId entity) {
    bool own = false;
    HierarchyOperations::forSelfAndAncestors(scene, entity, [&](EntityId at) {
        own = scene.has<NetLocal>(at) || scene.has<Camera>(at);
        own = scene.has<NetLocal>(at) || scene.has<Camera>(at) || scene.has<CharacterEye>(at) || scene.has<UICanvas>(at);
        return !own;
    });
    return own;
}

void runPartsAtEachEnd(Scene& scene, EntityId root) {
    HierarchyOperations::forEachChild(scene, root, [&](EntityId part) { scene.getOrAdd<NetLocal>(part); });
}

bool movesAtEachEnd(const Scene& scene, EntityId entity) {
    // Without isPosedByAnimation(), which goes through every ragdoll: the physics asks this of each body in each tick.
    return classify(scene, entity, false) != NetSilence::None;
}

NetSilence netSilence(const Scene& scene, EntityId entity) {
    return classify(scene, entity, isPosedByAnimation(scene, entity));
}

void NetSilenceMap::build(const Scene& scene) {
    markPosedByAnimation(scene, m_posed);

    m_bySlot.clear();
    scene.forEachEntity([&](EntityId entity) {
        const uint32_t slot = entity.slot();
        const bool posed = slot < m_posed.size() && m_posed[slot];
        const NetSilence said = classify(scene, entity, posed);
        if (said == NetSilence::None) return;

        if (m_bySlot.size() <= slot) m_bySlot.resize(slot + 1, NetSilence::None);
        m_bySlot[slot] = said;
    });
}

NetSilence NetSilenceMap::of(EntityId entity) const {
    const uint32_t slot = entity.slot();
    return slot < m_bySlot.size() ? m_bySlot[slot] : NetSilence::None;
}

// No default case, so that the compiler warns about a new reason.
NetSilenceText explain(NetSilence reason) {
    switch (reason) {
        case NetSilence::PosedByAnimation:
            return {
                "the animation places it",
                "A ragdoll bone is placed from the animated pose every tick while the "
                    "ragdoll is inactive, and the clip is chosen from a velocity that does "
                    "replicate - so both ends work out the same skeleton. Switching the "
                    "ragdoll on puts every bone on the wire."
            };
        case NetSilence::StaticBody:
            return {
                "it cannot move",
                "A static body cannot move, so both ends hold it "
                    "exactly as the scene file wrote it. Sending it would replace that with "
                    "a quantized copy."
            };
        case NetSilence::FixedMesh:
            return {
                "its mesh never moves",
                "Its Mesh has movable off: it promises never to move, so both ends hold it "
                    "exactly as the scene file wrote it. Sending it would move it to a quantized copy."
            };
        case NetSilence::Local:
            return {
                "each end runs its own",
                "It or an entity above it is NetLocal, or a camera, which each end turns for its own "
                    "player: every end works it out for itself, so the server never describes it and a "
                    "client never draws it from a snapshot. What a behavior creates with spawn, "
                    "instantiate or instantiateOn is NetLocal; what it creates with instantiateShared or "
                    "scene().createEntity() is not."
                    "player, or a character's eye, which follows its stance, or a screen (UICanvas): every "
                    "end works it out for itself, so the server never describes it and a client never draws "
                    "it from a snapshot. What a behavior creates with spawn, "
            };
        case NetSilence::None:
            return {};
    }
    return {};
}

void NetSilenceWatch::report(const Scene& scene) {
    // The ids of a new world repeat those of the last one.
    if (scene.epoch() != m_world) {
        m_judged.clear();
        m_world = scene.epoch();
    }
    const std::vector<NetType>& types = NetSchema::types();
    m_judged.resize(types.size());
    for (size_t i = 0; i < types.size(); ++i) {
        Judged& judged = m_judged[i];
        if (judged.type != types[i].name) judged = {types[i].name, isEngineNetType(types[i]), {}};
        if (!judged.engine) judge(scene, types[i], judged);
    }
}

void NetSilenceWatch::judge(const Scene& scene, const NetType& type, Judged& judged) {
    m_holders.clear();
    type.appendHolders(scene, m_holders);
    for (const EntityId holder : m_holders) {
        const uint32_t slot = holder.slot();
        if (slot < judged.bySlot.size() && judged.bySlot[slot] == holder) continue;
        if (judged.bySlot.size() <= slot) judged.bySlot.resize(slot + 1);
        judged.bySlot[slot] = holder;
        reportIfSilenced(scene, holder, type.name);
    }
}

} // namespace Vkm::Engine
