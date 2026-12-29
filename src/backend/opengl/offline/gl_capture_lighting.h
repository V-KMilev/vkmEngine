#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "base/math/aabb.h"
#include "offline/gl_capture_settle.h"

namespace Vkm::Engine {

struct GLBakeFrame;
struct LightData;

/**
 * @brief The ambient light that every capture takes alike: the sky's, and the volume's where one is lent.
 */
struct CaptureAmbient {
    uint32_t sky          = 0;      ///< GLIBL::version.
    bool     skyReady     = false;
    float    skyIntensity = 1.0f;   ///< SkySettings::intensity.
    uint32_t volumeLight  = 0;      ///< GLIrradianceVolume::lightId of the volume lighting it; 0 for none.

    bool operator==(const CaptureAmbient& other) const {
        return sky == other.sky && skyReady == other.skyReady && skyIntensity == other.skyIntensity
            && volumeLight == other.volumeLight;
    }
};

/**
 * @brief What lit a capture; one made under other light is out of date.
 */
struct CaptureLighting {
    uint64_t       lights = 0;  ///< lightingDigest of the lights that reach what the capture reads.
    uint64_t       shade  = 0;  ///< A digest of the fixed casters that shade the box it describes, from the sun and from its lamps.
    CaptureAmbient ambient;

    bool operator==(const CaptureLighting& other) const {
        return lights == other.lights && shade == other.shade && ambient == other.ambient;
    }

    bool operator!=(const CaptureLighting& other) const { return !(*this == other); }
};

/**
 * @brief A digest of the lights a capture reads: the directionals, and those whose radius reaches it.
 *
 * A directional counts by its sunStep() direction. A flicker's wave is left out, as a capture takes the light steady.
 *
 * @param lights The frame's lights.
 * @param region What the capture reads (captureRegion).
 * @return Equal for lights that light the capture alike.
 */
uint64_t lightingDigest(const std::vector<LightData>& lights, const Math::AABB& region);

/**
 * @brief The step (sunStep) of the one sun that casts shadows in a capture (lowestSlotDirectionalCaster).
 *
 * @param lights The frame's lights.
 * @return Zero where no sun casts, or the one that does is not in captures.
 */
glm::vec3 shadingSun(const std::vector<LightData>& lights);

/**
 * @brief Whether a light casts through a cube of its own in a capture (GLLampCubes): a lamp or a spot that casts shadows, is in captures and reaches it.
 *
 * @param light  A light of the frame.
 * @param region What the capture reads (captureRegion).
 * @return False for a directional light, which casts through the map of GLCaptureShadow or not at all.
 */
bool castsLampCube(const LightData& light, const Math::AABB& region);

/// The world box around all that @p light, a lamp or a spot, reaches with its shadows (shadowRange).
Math::AABB lampBounds(const LightData& light);

/**
 * @brief Whether no asset of what shades a capture is still coming: of the fixed casters toward its sun, and round its lamps.
 *
 * @param frame Its lights and its fixed casters.
 * @param box   World box the capture describes.
 * @return So too with no light that casts.
 */
bool isShadeUp(const GLBakeFrame& frame, const Math::AABB& box);

/**
 * @brief What lights a capture begun now.
 *
 * @param frame   Its lights and its fixed casters.
 * @param ambient The frame's, which every capture takes alike.
 * @param box     World box the capture describes.
 * @return @p ambient with the capture's own lights and shade.
 */
CaptureLighting lightOver(const GLBakeFrame& frame, const CaptureAmbient& ambient, const Math::AABB& box);

/**
 * @brief What lit one capture, and what lights it now.
 *
 * A change of its shade alone counts once it has rested (CaptureSettle), and at once behind the loading screen.
 */
class FollowedLight {
    public:
        FollowedLight()  = default;
        ~FollowedLight() = default;

        FollowedLight(const FollowedLight& other) = default;
        FollowedLight& operator=(const FollowedLight& other) = default;

        FollowedLight(FollowedLight && other) = default;
        FollowedLight& operator=(FollowedLight && other) = default;

    public:
        /**
         * @brief Looks at what lights the capture, once a frame.
         *
         * @param frame   Its lights and its fixed casters.
         * @param ambient The frame's, which every capture takes alike.
         * @param box     World box the capture describes, where it was captured.
         */
        void follow(const GLBakeFrame& frame, const CaptureAmbient& ambient, const Math::AABB& box);

        /**
         * @brief Notes what the capture was lit by.
         *
         * @param light lightOver() of the frame it took its lights in (GLCaptureShadow::setLights).
         */
        void setLitBy(const CaptureLighting& light) { m_litBy = light; }

        /// What lights it, as of the last follow().
        const CaptureLighting& now() const { return m_now; }

        /// Whether that is what it was lit by.
        bool isCurrent() const { return m_now == m_litBy; }

        /// Whether it is current, with no change of its shade still to rest.
        bool isResting() const { return isCurrent() && m_shade.last() == m_litBy.shade; }

    private:
        CaptureLighting         m_litBy;
        CaptureLighting         m_now;
        CaptureSettle<uint64_t> m_shade;
};

} // namespace Vkm::Engine
