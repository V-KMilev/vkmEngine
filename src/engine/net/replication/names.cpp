#define VKM_LOG_CATEGORY "NET"

#include "net/replication/names.h"

#include "vkm_log/logger.h"

#include "base/container/slot_allocator.h"
#include "ecs/component/scene/name.h"
#include "ecs/scene.h"

namespace Vkm::Engine {

void NetNames::adoptWorld(const Scene& scene) {
    clear();
    m_epoch = scene.epoch();
    m_world.resize(scene.slotExtent());
    scene.forEachEntity([&](EntityId entity) { m_world[entity.slot()] = entity; });
}

uint32_t NetNames::slotOf(const Scene& scene, EntityId entity) const {
    if (!entity) return 0;
    const auto     claimed = m_server.find(entity.slot());
    const uint32_t slot    = claimed != m_server.end() ? claimed->second : entity.slot();
    return find(scene, slot) == entity ? slot : 0;
}

EntityId NetNames::find(const Scene& scene, uint32_t slot) const {
    const auto claimed = m_claimed.find(slot);
    if (claimed != m_claimed.end() && scene.isAlive(claimed->second)) return claimed->second;
    const EntityId loaded = slot < m_world.size() ? m_world[slot] : EntityId{};
    return loaded && scene.isAlive(loaded) ? loaded : EntityId{};
}

EntityId NetNames::claim(Scene& scene, uint32_t slot) {
    if (const EntityId known = find(scene, slot)) return known;

    // An entity of this end's own, such as one made before the join, can stand in the server's slot.
    EntityId made = scene.liveAt(slot) ? EntityId{} : scene.createEntityAt(slot);
    if (!made) {
        if (slot == 0 || slot > SlotAllocator::MAX_CLAIMED_INDEX) return {};
        made = scene.createEntity();
        if (!m_crowded) {
            LOG_INFO(
                "The server's entity at slot %u is made at slot %u here, as %s stands there",
                slot,
                made.slot(),
                described(scene, scene.liveAt(slot)).c_str()
            );
            m_crowded = true;
        }
    }
    m_claimed[slot] = made;
    m_server[made.slot()] = slot;
    m_epoch = scene.epoch();
    return made;
}

void NetNames::forget(Scene& scene, uint32_t slot) {
    // With its subtree, as what a spawned prefab has below its root has no name on the wire.
    if (const EntityId named = find(scene, slot)) {
        m_server.erase(named.slot());
        scene.destroyEntity(named);
    }
    m_claimed.erase(slot);
    if (slot < m_world.size()) m_world[slot] = {};
}

void NetNames::endSession() {
    for (const auto& [slot, entity] : m_claimed) {
        m_ended.push_back(entity);
        m_server.erase(entity.slot());
    }
    m_claimed.clear();
    // The next session logs it again, also when nothing is left to sweep.
    m_crowded = false;
}

void NetNames::sweepEnded(Scene& scene) {
    if (m_ended.empty()) return;
    if (scene.epoch() == m_epoch) {
        for (const EntityId entity : m_ended) {
            if (scene.isAlive(entity)) scene.destroyEntity(entity);
        }
    }
    m_ended.clear();
}

void NetNames::clear() {
    m_world.clear();
    m_claimed.clear();
    m_server.clear();
    m_ended.clear();
    m_crowded = false;
}

} // namespace Vkm::Engine
