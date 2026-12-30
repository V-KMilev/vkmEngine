#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "vkm_opengl/shader/shader.h"

#include "offline/capture/gl_cube_convolver.h"
#include "storage/light/gl_atmosphere.h"
#include "storage/light/gl_ibl.h"

namespace Vkm::Engine {

class GLClouds;

/**
 * @brief Bakes the split-sum IBL set.
 *
 * A bake fills GLIBL's back set a step at a time, the env cube first, a sky's a face a step and an image's in one, and then GLCubeConvolver::slices's steps. GLSky shows the set once it is whole, so no frame shows half a bake.
 */
class GLIBLBaker {
    public:
        static constexpr uint8_t PAINT_METER = GLCubeConvolver::METERS;  ///< The meter of a bake's first steps, its env cube painted from the sky, in the cube's texels.

        /**
         * @brief Compiles the bake programs, borrowing @p convolver for the convolution.
         *
         * @param convolver The backend's; outlives every baker that borrows it.
         */
        explicit GLIBLBaker(GLCubeConvolver& convolver);
        ~GLIBLBaker();

        GLIBLBaker(const GLIBLBaker& other) = delete;
        GLIBLBaker& operator=(const GLIBLBaker& other) = delete;

        GLIBLBaker(GLIBLBaker && other) = delete;
        GLIBLBaker& operator=(GLIBLBaker && other) = delete;

    public:
        /**
         * @brief Starts baking the procedural sky @p sky, ending any bake under way.
         *
         * @param sky The atmosphere, and the sun and moon it is lit by.
         */
        void begin(const SkyParams& sky);

        /**
         * @brief Starts baking an HDR sky from @p image, ending any bake under way.
         *
         * The image is a GPU copy that a later frame may make again or free, so its owner ends the bake (end()) when the copy is gone before the first step paints from it (GLSky::follow).
         *
         * @param image The sky's image's page and layer, an equirect of light.
         * @param name  What the sky names it, for the log.
         */
        void begin(const GLTexturePlace& image, std::string name);

        /// Ends the bake under way, if any; the cubes shown stay.
        void end() { m_next = idle(); }

        /**
         * @brief Takes the next step of the bake under way.
         *
         * @param ibl        The product set whose back is baked into.
         * @param atmosphere Holds the air tables a procedural sky is painted from, made for the bake's air.
         * @param clouds     The clouds painted over that sky.
         * @return Whether that was the last step, so that the back set of @p ibl holds the whole bake.
         */
        bool advance(GLIBL& ibl, const GLAtmosphere& atmosphere, const GLClouds& clouds);

        /**
         * @brief Runs every program of a bake once, into cubes of one texel of its own, touching neither a bake under way nor the light shown.
         *
         * @param sky        A procedural sky.
         * @param atmosphere Holds the air tables of that sky.
         * @param clouds     The clouds over it.
         */
        void warm(const SkyParams& sky, const GLAtmosphere& atmosphere, const GLClouds& clouds);

        /// The next step as a piece of the sky's job (GLSky): its meter and its units, taken whole.
        FrameJob::Piece nextPiece() const;

        /// Whether a bake has steps left.
        bool baking() const { return m_next < idle(); }

        /// Whether the bake under way still reads its sky: a step past the env cube reads the cube alone.
        bool painting() const { return m_next < FACES; }

        /// Whether the bake under way, or the last, is of an HDR image rather than the procedural sky.
        bool fromImage() const { return m_fromImage; }

        /// The procedural sky the bake under way makes, or the last made.
        const SkyParams& target() const { return m_target; }

        /// Steps the bake under way has taken.
        uint32_t stepsDone() const { return static_cast<uint32_t>(m_next); }

        /// Steps a bake takes in all.
        uint32_t steps() const { return static_cast<uint32_t>(idle()); }

    private:
        static constexpr int FACES = 6;  ///< Of a cube.

    private:
        /// m_next past the last step: the env cube's faces, then m_steps.
        int idle() const { return FACES + static_cast<int>(m_steps.size()); }

        /// Paints @p sky, with @p clouds over it, into the face @p face of @p target's source cube, from its air tables in @p atmosphere.
        void paintSky(
            int face,
            const SkyParams& sky,
            const GLAtmosphere& atmosphere,
            const GLClouds& clouds,
            GLCubeConvolver::Target& target
        );

    private:
        Vkm::OpenGL::Shader m_sky;

        GLCubeConvolver& m_convolver;  ///< The image's painting, irradiance + prefilter convolution, and the unit cube.

        std::vector<GLCubeConvolver::Step> m_steps;  ///< The convolution's share of a bake, after the env cube's steps.

        int       m_next      = 0;      ///< The next step, the first FACES the env cube's; idle() when none is under way.
        bool      m_fromImage = false;  ///< Whether the bake paints its env cube from m_image.
        SkyParams m_target;             ///< The procedural sky the bake makes.

        GLTexturePlace m_image;      ///< The HDR image the bake makes, until its first step paints it.
        std::string    m_imageName;  ///< What the sky names it.
};

} // namespace Vkm::Engine
