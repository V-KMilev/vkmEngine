#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/scene/transform.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;

/**
 * @brief What a client simulates of some entities, set aside to be put back: the pose, the body and the controller exactly, and the game's predicted types as the wire writes them (NetType::predicted).
 */
class NetStateCopy {
    public:
        /// The engine's part of one entity.
        struct Body {
            EntityId                           entity;
            Transform                          transform;
            std::optional<Rigidbody>           body;
            std::optional<CharacterController> controller;
            uint32_t                           types = 0;  ///< The game's predicted types that it has, one bit for each type of the schema.
        };

    public:
        /**
         * @brief Set aside the state of @p entity as it is in @p scene.
         *
         * One with no Transform is left out.
         */
        void add(const Scene& scene, EntityId entity);

        /**
         * @brief Put everything back into @p scene, and take off what of the game's predicted types an entity did not have.
         *
         * One that is gone is skipped.
         */
        void restore(Scene& scene) const;

        void clear();

        const std::vector<Body>& bodies() const { return m_bodies; }

    private:
        /// One of the game's predicted types on one of the entities.
        struct Bytes {
            EntityId entity;
            uint32_t type  = 0;  ///< Its index in the schema.
            size_t   begin = 0;  ///< Where its bytes start in m_wire.
            size_t   size  = 0;
        };

    private:
        std::vector<Body>    m_bodies;
        std::vector<Bytes>   m_components;
        std::vector<uint8_t> m_wire;     ///< What m_components point into.
        std::vector<uint8_t> m_encoded;  ///< One component, kept so its buffer is reused.
};

} // namespace Vkm::Engine
