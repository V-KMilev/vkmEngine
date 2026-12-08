#pragma once

#include <cmath>
#include <limits>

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
            m_degrees = shorter(glm::degrees(anglesOf(q)));
            m_seen    = q;
            m_key     = key;
            m_haveKey = true;
        }

        float* degrees() { return &m_degrees.x; }

        /**
         * @brief The edited angles as a rotation to store.
         *
         * The next sync() knows it as its own.
         */
        glm::quat toQuat() {
            m_seen = glm::normalize(glm::quat(glm::radians(m_degrees)));
            return m_seen;
        }

    private:
        // The turns about X, then Y, then Z that make @p q, in radians. Near a quarter turn about Y, where X and Z turn as one, glm::eulerAngles can give another rotation's.
        static glm::vec3 anglesOf(const glm::quat& q) {
            // A value that float cannot tell from zero counts as zero. Rounding would otherwise pick -180 instead of 180, and at that quarter turn any angle for Z.
            const auto angleOf = [](float sine, float cosine) {
                constexpr float NOISE = 8.0f * std::numeric_limits<float>::epsilon();
                return std::atan2(std::abs(sine) < NOISE ? 0.0f : sine, std::abs(cosine) < NOISE ? 0.0f : cosine);
            };
            const glm::mat3 axes = glm::mat3_cast(q);
            const float z = angleOf(axes[0].y, axes[0].x);
            const float y = angleOf(-axes[0].z, std::hypot(axes[0].x, axes[0].y));
            const float x = angleOf(std::sin(z) * axes[2].x - std::cos(z) * axes[2].y, std::cos(z) * axes[1].y - std::sin(z) * axes[1].x);
            return {x, y, z};
        }

        // Two sets of angles say one rotation: a half turn about Y is 180, 0, 180 too, and a person reads 0, 180, 0.
        static glm::vec3 shorter(const glm::vec3& angles) {
            const auto halfTurnOn = [](float angle) {
                const float turned = angle > 0.0f ? angle - 180.0f : angle + 180.0f;
                return turned > -180.0f ? turned : 180.0f;
            };
            const glm::vec3 other(halfTurnOn(angles.x), halfTurnOn(-angles.y), halfTurnOn(angles.z));
            const auto turns = [](const glm::vec3& v) { return glm::abs(v.x) + glm::abs(v.y) + glm::abs(v.z); };
            return turns(other) < turns(angles) ? other : angles;
        }

    private:
        glm::vec3 m_degrees{0.0f};
        glm::quat m_seen{1.0f, 0.0f, 0.0f, 0.0f};  ///< The rotation last read or written here.
        Key       m_key{};
        bool      m_haveKey = false;
};

} // namespace Vkm::Engine
