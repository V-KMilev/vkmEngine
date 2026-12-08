#include "net/latency/state_copy.h"

#include "vkm_network/bit_stream.h"

#include "ecs/scene.h"
#include "io/scene/entity_mapping.h"
#include "net/wire/schema.h"

namespace Vkm::Engine {

void NetStateCopy::add(const Scene& scene, EntityId entity) {
    const Transform* at = scene.tryGet<Transform>(entity);
    if (!at) return;
    Body& copy = m_bodies.emplace_back();
    copy.entity    = entity;
    copy.transform = *at;
    if (const Rigidbody* body = scene.tryGet<Rigidbody>(entity)) copy.body = *body;
    if (const CharacterController* walk = scene.tryGet<CharacterController>(entity)) copy.controller = *walk;

    const std::vector<NetType>& types = NetSchema::types();
    for (uint32_t type = 0; type < types.size(); ++type) {
        if (!types[type].predicted || !types[type].has(scene, entity)) continue;
        Network::BitWriter writer(m_encoded, MAX_COMPONENT_BYTES);
        types[type].encode(scene, entity, writer);
        copy.types |= 1u << type;
        m_components.push_back({entity, type, m_wire.size(), m_encoded.size()});
        m_wire.insert(m_wire.end(), m_encoded.begin(), m_encoded.end());
    }
}

void NetStateCopy::restore(Scene& scene) const {
    // This end wrote these bytes, so a slot in them is one of its own.
    auto bySlot = [&](uint32_t slot) { return scene.liveAt(slot); };
    const EntityResolver resolve(bySlot);
    const std::vector<NetType>& types = NetSchema::types();
    for (const Bytes& component : m_components) {
        if (!scene.isAlive(component.entity)) continue;
        Network::BitReader reader(m_wire.data() + component.begin, component.size);
        types[component.type].decode(scene, component.entity, reader, resolve);
    }

    for (const Body& copy : m_bodies) {
        Transform* at = scene.tryGet<Transform>(copy.entity);
        if (!at) continue;
        for (uint32_t type = 0; type < types.size(); ++type) {
            const bool lacks = types[type].predicted && !(copy.types & (1u << type));
            if (lacks && types[type].has(scene, copy.entity)) types[type].remove(scene, copy.entity);
        }
        *at = copy.transform;
        Rigidbody* body = scene.tryGet<Rigidbody>(copy.entity);
        if (body && copy.body) *body = *copy.body;
        CharacterController* walk = scene.tryGet<CharacterController>(copy.entity);
        if (walk && copy.controller) *walk = *copy.controller;
    }
}

void NetStateCopy::clear() {
    m_bodies.clear();
    m_components.clear();
    m_wire.clear();
}

} // namespace Vkm::Engine
