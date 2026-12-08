#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace Vkm::Engine {

/**
 * @brief Keeps the Euler angles that a person edits steady, while the rotation is stored as a quaternion.
 *
 * Converting a quaternion again each frame would make the typed axes jump. So the angles are read again only when something else changed the rotation: `cache.sync(key, q); if (drawVec3Control(..., cache.degrees(), ...)) q = cache.toQuat();`
 *
 * @tparam Key Says whose rotation is edited, such as an EntityId. A new key reads the angles again.
 */
template<class Key>
class EulerCache {
    public:
        EulerCache() = default;
        ~EulerCache() = default;

        EulerCache(const EulerCache& other) = default;
        EulerCache& operator=(const EulerCache& other) = default;

        EulerCache(EulerCache && other) = default;
        EulerCache& operator=(EulerCache && other) = default;

    public:
        /**
         * @brief Read the angles again when the key changed, or when @p q is not the rotation last read or written here.
         *
         * @param key Whose rotation is edited this frame.
         * @param q   The stored rotation.
         */
        void sync(const Key& key, const glm::quat& q) {
            if (m_haveKey && m_key == key && q == m_seen) return;
            m_degrees = glm::degrees(glm::eulerAngles(q));
            m_seen    = q;
            m_key     = key;
            m_haveKey = true;
        }

        float* degrees() { return &m_degrees.x; }

        /// The edited angles as a rotation to store. The next sync() knows it as its own.
        glm::quat toQuat() {
            m_seen = glm::normalize(glm::quat(glm::radians(m_degrees)));
            return m_seen;
        }

    private:
        glm::vec3 m_degrees{0.0f};
        glm::quat m_seen{1.0f, 0.0f, 0.0f, 0.0f};  ///< The rotation last read or written here.
        Key       m_key{};
        bool      m_haveKey = false;
};

} // namespace Vkm::Engine
