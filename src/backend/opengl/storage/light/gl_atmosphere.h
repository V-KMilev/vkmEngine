#pragma once

#include <cstdint>
#include <memory>

#include "vkm_opengl/core/gl.h"
#include <glm/glm.hpp>

#include "convention/gl_sun_step.h"
#include "system/sky/atmosphere.h"

namespace Vkm::OpenGL {
    class FrameBuffer;
    class Texture;
    class ShaderBase;
}

namespace Vkm::Engine {

/// The procedural sky: its air and the sun and moon that light it.
struct SkyParams {
    glm::vec3 sunDir{0.0f, 1.0f, 0.0f};  ///< Direction TO the sun, normalized.
    glm::vec3 sunIlluminance{0.0f};      ///< Above the air (Atmosphere::solarIlluminance).
    Atmosphere::Coefficients air{};      ///< The air the sky scatters through, already under the sky's scales.

    // Night: the air is nearly black with the sun down, so a night's light is authored, a skyglow floor and a broad moon lobe.
    glm::vec3 nightRadiance{0.0f};
    glm::vec3 moonDir{0.0f, 1.0f, 0.0f};  ///< Direction TO the moon, normalized.
    float     moonHalo = 0.0f;            ///< Radiance of the glow around the moon, not the disc itself.

    glm::vec3 cloudLight{0.0f};    ///< The light of the sun or the moon on the clouds.
    glm::vec4 closed{0.0f};        ///< rgb: the light that a closed cover of clouds sends down. w: Clouds::closed().
    float     throughRain = 1.0f;  ///< The share of the light low in the sky that comes through the rain.
    uint64_t  clouds      = 0;     ///< The light of which dome of clouds is in it (GLClouds::lights()); 0 for none.

    /**
     * @brief Whether two skies bake the same: every term exact, but the sun and moon directions compared by sunStep, or a moving sun would bake every frame.
     *
     * @param other The sky to compare against.
     * @return Whether a bake of @p other would produce this one.
     */
    bool operator==(const SkyParams& other) const {
        return differsOnlyInDirections(other)
            && sunStep(sunDir) == sunStep(other.sunDir)
            && sunStep(moonDir) == sunStep(other.moonDir);
    }

    /// Whether every term but the sun's and the moon's directions is exactly @p other's.
    bool differsOnlyInDirections(const SkyParams& other) const {
        return sunIlluminance == other.sunIlluminance
            && air            == other.air
            && nightRadiance  == other.nightRadiance
            && moonHalo       == other.moonHalo
            && clouds         == other.clouds;
    }
};

/**
 * @brief The procedural sky's tables (Hillaire 2020).
 *
 * Two depend on the air alone and are baked when it changes (GLAirBaker::bake): the transmittance and the multiple scattering. Two follow the camera and the sun and are computed every frame (GLAtmospherePass): the sky-view table, and the aerial-perspective volume that shaders/opengl/include/fog.glsl lays over every surface.
 */
class GLAtmosphere {
    public:
        static constexpr int   TRANSMITTANCE_WIDTH      = 256;       ///< Transmittance table: view angles
        static constexpr int   TRANSMITTANCE_HEIGHT     = 64;        ///< Transmittance table: altitudes
        static constexpr int   MULTISCATTERING_SIZE     = 32;        ///< Multiple-scattering table, square
        static constexpr int   SKY_VIEW_WIDTH           = 192;       ///< Sky-view table: azimuths from the sun's
        static constexpr int   SKY_VIEW_HEIGHT          = 108;       ///< Sky-view table: zenith angles
        static constexpr int   AERIAL_PERSPECTIVE_SIZE  = 32;        ///< Aerial-perspective froxels across, down and deep (Hillaire's 32).
        static constexpr float AERIAL_PERSPECTIVE_REACH = 32000.0f;  ///< The deepest the aerial-perspective slices reach, in meters; a point beyond takes the last.

        GLAtmosphere();
        ~GLAtmosphere();

        GLAtmosphere(const GLAtmosphere& other) = delete;
        GLAtmosphere& operator=(const GLAtmosphere& other) = delete;

        GLAtmosphere(GLAtmosphere && other) = delete;
        GLAtmosphere& operator=(GLAtmosphere && other) = delete;

    public:
        /**
         * @brief Sets the air's extinction on @p shader: all of the air the transmittance table reads.
         *
         * @param shader The bound program.
         * @param air    The air.
         */
        static void setExtinction(Vkm::OpenGL::ShaderBase& shader, const Atmosphere::Coefficients& air);

        /**
         * @brief Sets the air's coefficients on @p shader, as shaders/opengl/include/atmosphere.glsl declares them.
         *
         * @param shader The bound program.
         * @param air    The air.
         */
        static void setAir(Vkm::OpenGL::ShaderBase& shader, const Atmosphere::Coefficients& air);

        /**
         * @brief Sets the air, its Mie phase, the sun's light and the cover of clouds over them on @p shader, for a program that marches the sky (integrateAir) and declares `u_sunIlluminance`.
         *
         * @param shader    The bound program.
         * @param sky       The sky.
         * @param intensity Scales the light of both: 1 for a program whose readers scale the sky themselves.
         */
        static void setSky(Vkm::OpenGL::ShaderBase& shader, const SkyParams& sky, float intensity);

        /**
         * @brief Allocates the transmittance and multiple-scattering tables and their FBO, once.
         */
        void createAir();

        /**
         * @brief Allocates the sky-view table and the aerial-perspective volume, once.
         */
        void createView();

        /// Binds the framebuffer the air's tables are attached to.
        void bindFbo() const;

        /**
         * @brief Attaches the transmittance table as color 0 of the FBO, sized to its viewport.
         */
        void attachTransmittance() const;

        /**
         * @brief Attaches the multiple-scattering table as color 0 of the FBO, sized to its viewport.
         */
        void attachMultiScattering() const;

        // Sampler binds.
        void bindTransmittance(uint32_t slot) const;
        void bindMultiScattering(uint32_t slot) const;
        void bindSkyView(uint32_t slot) const;
        void bindAerialPerspective(uint32_t slot) const;

        // Compute image binds, for the per-frame tables' writers.
        void bindSkyViewImage(uint32_t unit, GLenum access) const;
        void bindAerialPerspectiveImage(uint32_t unit, GLenum access) const;

        /**
         * @brief Records the view depth this frame's aerial-perspective slices reach.
         *
         * @param depth Meters; the camera's far plane or AERIAL_PERSPECTIVE_REACH, the nearer.
         */
        void setAerialDepth(float depth) { m_aerialDepth = depth; }
        float aerialDepth() const { return m_aerialDepth; }

    private:
        std::unique_ptr<Vkm::OpenGL::Texture>     m_transmittance;
        std::unique_ptr<Vkm::OpenGL::Texture>     m_multiScattering;
        std::unique_ptr<Vkm::OpenGL::Texture>     m_skyView;
        std::unique_ptr<Vkm::OpenGL::Texture>     m_aerialPerspective;
        std::unique_ptr<Vkm::OpenGL::FrameBuffer> m_fbo;

        float m_aerialDepth = AERIAL_PERSPECTIVE_REACH;
};

} // namespace Vkm::Engine
