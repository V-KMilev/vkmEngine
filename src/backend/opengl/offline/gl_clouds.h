#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include <glm/glm.hpp>

#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/texture/texture.h"

#include "core/frame/weather/clouds.h"
#include "core/frame_job.h"

namespace Vkm::OpenGL {
    class ShaderBase;
}

namespace Vkm::Engine {

class GLSpentTextures;
struct ShownClouds;

/// What a dome of clouds is drawn for.
struct CloudSky {
    Clouds     clouds;
    glm::dvec2 eye{0.0};                               ///< Where the sky is seen from, in meters along X and Z.
    glm::vec3  toLight = glm::vec3(0.0f, 1.0f, 0.0f);  ///< Toward the sun or the moon, of length 1.

    /// How far the clouds have moved over the eye.
    glm::dvec2 past() const { return clouds.travel - eye; }
};

/**
 * @brief The clouds as the sky shows them: domes of the sky over the eye, each a map of how the clouds are lit and what shines through them.
 *
 * A dome is drawn in tiles, the pieces of a job (next()), and shown once whole. The next one is drawn when the clouds have drifted, or the cover or the light has changed. The new one fades in over the old. So does a clear sky, which has no dome. Between them, each is read where its clouds have drifted to, so they move in every frame. See docs/weather/inside.md, "The clouds".
 */
class GLClouds {
    public:
        static constexpr float BODY_TILE  = 8 * 1500.0f;  ///< What the clouds' body repeats after, in meters.
        static constexpr int   EDGE_TILES = 5;            ///< How often the pattern of their edges repeats in that.
        static constexpr float SUN_MOST   = 8.0f;         ///< The most of the sun's light that a dome holds, per unit of the light.

        static constexpr float FADE_SECONDS = 1.0f;  ///< How long a new dome takes to fade in over the last, and the light of the sky to follow it (GLSky).

        static constexpr uint32_t DOME_LEAST = 1024;  ///< A dome's edge in texels, for a small picture.
        static constexpr uint32_t DOME_MOST  = 2048;  ///< And for a large one.

        GLClouds();
        ~GLClouds();

        GLClouds(const GLClouds& other) = delete;
        GLClouds& operator=(const GLClouds& other) = delete;

        GLClouds(GLClouds && other) = delete;
        GLClouds& operator=(GLClouds && other) = delete;

    public:
        /**
         * @brief Follow the sky's clouds, once a frame before anything reads them.
         *
         * @param sky     The clouds now. Once a cover of 0 has faded in, every texture is let go of.
         * @param height  The picture's, in pixels: the domes are as sharp as it needs.
         * @param seconds Since the last frame: how far the newest dome fades in.
         * @param spent   Where the textures go.
         */
        void follow(const CloudSky& sky, uint32_t height, float seconds, GLSpentTextures& spent);

        /// The next piece: a slice of the noise that the clouds are made of, or a tile of the dome under way; none while the sky shows them as they are.
        std::optional<FrameJob::Piece> next();

        /// Draw up to @p most of what next() named.
        uint64_t run(uint64_t most);

        /// Take another world's arrival: the clouds shown stay in the sky until its own are whole, which then show without a fade.
        void arrive();

        /// Run every program once, so that none is first used in play.
        void warm();

        /// Whether the world that arrived has clouds, of which no dome is whole yet.
        bool awaited() const { return !m_shown && m_sky.clouds.cover > 0.0f; }

        /// Whether the sky is still to show the clouds it should, after a change of their cover or of the light on them; a dome that only follows their drift does not count, as in a wind one always does.
        bool areChanging() const;

        /// The sky as follow() last saw it.
        const CloudSky& sky() const { return m_sky; }

        /// The clouds of the domes that the sky shows, whose shade lies on the ground.
        ShownClouds shown() const;

        /**
         * @brief Counts how often the clouds have come to light the world otherwise, by what the eye can tell.
         *
         * A closed cover sends down the same light wherever it has drifted, and less of it the harder it rains.
         *
         * @return 0 while the sky shows none.
         */
        uint64_t lights() const { return m_to == CLEAR ? 0 : m_lights; }

        /**
         * @brief Give @p shader the clouds that shaders/opengl/include/cloudy_sky.glsl lays over a sky, or tell it there are none.
         *
         * @param shader The bound program.
         * @param light  The light of the sun or the moon on them.
         * @param fades  Whether the last dome is still seen while the newest fades in. A bake takes the newest alone.
         */
        void set(Vkm::OpenGL::ShaderBase& shader, const glm::vec3& light, bool fades) const;

        /// Tell @p shader that its sky has no clouds.
        static void setNone(Vkm::OpenGL::ShaderBase& shader);

        /// Bind the pattern of where clouds stand, once it is drawn, for what lies in their shade.
        void bindCover() const;

    private:
        static constexpr int DOMES = 3;   ///< Two shown and one drawn.
        static constexpr int CLEAR = -1;  ///< The layer of a sky without clouds, which has no dome.

        /// The clouds' textures, held while the sky has or shows clouds.
        struct Maps {
            Vkm::OpenGL::Texture cover;  ///< Where clouds stand, and a slice of their body, for their shade.
            Vkm::OpenGL::Texture body;
            Vkm::OpenGL::Texture edge;
            Vkm::OpenGL::Texture domes;  ///< A layer each.
        };

        /// The edges of the maps, in texels.
        struct Sizes {
            uint32_t cover      = 1024;
            uint32_t bodyWidth  = 256;
            uint32_t bodyHeight = 48;
            uint32_t edge       = 128;
            uint32_t dome       = DOME_MOST;

            /// The pieces that the noise is drawn in: each slice of the body and of the edge, and the cover, which reads the body.
            uint32_t slices() const { return 1 + bodyHeight + edge; }
        };

        static Maps mapsOf(const Sizes& sizes);

        /// The domes' texture, of @p edge texels to a side.
        static Vkm::OpenGL::Texture domesOf(uint32_t edge);

        /// Let go of every texture.
        void release(GLSpentTextures& spent);

        /// Take the domes to @p edge texels and draw the newest again at once, so that the clouds never leave the sky.
        void resize(uint32_t edge, GLSpentTextures& spent);

        /// Draw a piece of the noise into @p maps.
        void drawNoise(const Maps& maps, const Sizes& sizes, uint32_t slice);

        /// Draw the tile whose first texel is @p corner of the dome @p layer, as @p sky has it.
        void drawTile(const Maps& maps, const CloudSky& sky, int layer, const glm::ivec2& corner);

        /// The tiles of a dome.
        uint32_t tiles() const;

        /// Whether the newest dome no longer shows the sky as it is.
        bool isDue() const;

        /// Counts the clouds shown as a light of their own (lights()) if they light the world otherwise than those last counted.
        void countLight();

    private:
        Vkm::OpenGL::ComputeShader m_coverShader;
        Vkm::OpenGL::ComputeShader m_bodyShader;
        Vkm::OpenGL::ComputeShader m_edgeShader;
        Vkm::OpenGL::ComputeShader m_domeShader;

        std::optional<Maps> m_maps;
        Sizes               m_sizes;

        CloudSky m_sky;  ///< As follow() last saw it.

        std::array<CloudSky, DOMES> m_drawnFor{};
        CloudSky                    m_litBy;  ///< The clouds that lights() last counted: what their dome was drawn for, and as dark as they were.

        uint32_t m_noise  = 0;      ///< The pieces of noise drawn.
        uint32_t m_tiles  = 0;      ///< The tiles of m_back drawn.
        int      m_from   = CLEAR;  ///< The dome that fades out.
        int      m_to     = CLEAR;  ///< The newest dome shown.
        int      m_back   = CLEAR;  ///< The dome under way; CLEAR for none.
        float    m_fade   = 1.0f;   ///< How far m_to has faded in.
        bool     m_shown  = false;  ///< Whether the current world has shown its sky.
        uint64_t m_lights = 0;
};

} // namespace Vkm::Engine
