#pragma once

#include <array>
#include <cstdint>
#include <memory>

#include <glm/glm.hpp>

#include "ecs/settings/wave_settings.h"
#include "core/frame/water/wave_spectrum.h"

namespace Vkm::Engine {

class Swell;
class SwellMoment;

/// The water over a world point: its height above the surface's rest, and the surface's normal.
struct WaveSample {
    float     height = 0.0f;
    glm::vec3 normal = {0.0f, 1.0f, 0.0f};
};

/**
 * @brief The waves' surface at one moment: their swell and surges, and what they do to the water.
 *
 * The CPU's statement of the drawn sea (shaders/opengl/include/waves.glsl), so what floats rides what is drawn. Heights are above the moved surface's rest; points are on the XZ plane.
 *
 * displacement(rest) moves the water resting at `rest`, toward the crests as well as up. heightAt() and normalAt() answer for a point fixed in the world. Each takes the `share` of the waves a body shows (Water::waves).
 */
struct WaveSurface {
    static constexpr float SURGE_WHOLE = 0.6f;  ///< The share of a surge's length at full height, in the middle; each end tapers past it.

    static constexpr float    INVERSE_TOLERANCE = 1e-3f;  ///< Meters: how near a world point the water found resting under it must be carried.
    static constexpr uint32_t INVERSE_STEPS     = 16;     ///< The most Newton steps from a world point back to the water resting under it. Where the swell folds there is no one answer, and the nearest found stands.

    std::shared_ptr<const SwellMoment> swell;  ///< Null for a windless sea or an empty band.
    std::array<WaveSurge, WaveSettings::MAX_SURGES> surges{};  ///< As they stand this moment, each direction unit; one with none is left out.
    glm::vec2 center      = glm::vec2(0.0f);   ///< Where the waves are whole.
    float     calmRadius  = 0.0f;
    float     stillRadius = 0.0f;
    double    time        = 0.0;               ///< The moment: seconds into the sea's clock.

    /**
     * @brief The surface of @p waves, @p time seconds in, with its swell made for them (Swell::of).
     *
     * @param waves The scene's waves.
     * @param time  Seconds into the waves' clock.
     * @return The surface.
     */
    static WaveSurface at(const WaveSettings& waves, double time);

    /**
     * @brief The surface of @p waves, @p time seconds in.
     *
     * Every end that builds one from the same waves at the same time sees the same water. The swell is drawn only when the water is asked about.
     *
     * @param swell The waves' swell (Swell::of), made once per change of their shape.
     * @param waves The scene's waves.
     * @param time  Seconds, as NetSession::worldTime gives them; a double, so the loop's phase stays exact for hours.
     * @return With no swell for windless or bandless waves, whose surges still lift the water.
     */
    static WaveSurface at(std::shared_ptr<const Swell> swell, const WaveSettings& waves, double time);

    /// How far through WaveSpectrum::LOOP @p time seconds falls, 0..1.
    static float cycleOf(double time);

    /// The share of the waves left at @p rest as they fade out: 1 inside calmRadius, 0 from stillRadius out.
    float fadeAt(const glm::vec2& rest) const;

    /// Where the water resting at @p rest has been carried: X and Z across, Y up.
    glm::vec3 displacement(const glm::vec2& rest, float share = 1.0f) const;

    /// The water's height over the world point @p point, above the surface's rest.
    float heightAt(const glm::vec2& point, float share = 1.0f) const;

    /// The surface's unit normal over the world point @p point.
    glm::vec3 normalAt(const glm::vec2& point, float share = 1.0f) const;

    /// Both, finding the water over @p point once: what floating things ask.
    WaveSample sampleAt(const glm::vec2& point, float share = 1.0f) const;

    /// Spectral significant wave height, 4 sqrt(m0): the mean of the highest third of the waves.
    float significantHeight() const;

    /// The farthest the water can be carried: x across, y up or down, with every wave in step and every surge crossing there.
    glm::vec2 maxDisplacement() const;

    /// The same surface without its surges: the wind's sea alone.
    WaveSurface withoutSurges() const;
};

} // namespace Vkm::Engine
