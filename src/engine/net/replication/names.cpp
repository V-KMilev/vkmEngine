#define VKM_LOG_CATEGORY "NET"

#include "net/replication/names.h"

#include "vkm_log/logger.h"

#include "base/container/slot_allocator.h"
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

    // When the server's slot is not free here, an entity of this end's own is in it.
    EntityId made = scene.liveAt(slot) ? EntityId{} : scene.createEntityAt(slot);
    if (!made) {
        if (slot == 0 || slot > SlotAllocator::MAX_CLAIMED_INDEX) return {};
        made = scene.createEntity();
        if (!m_crowded) {
            LOG_WARNING(
                "The server named slot %u, where this end's own entity stands: it is made at slot %u "
                "instead, out of the server's slot order, as the server has made more entities than the room "
                "a client leaves it",
                slot,
                made.slot()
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
    // With its subtree, as the children of an instance have no name on the wire.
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
