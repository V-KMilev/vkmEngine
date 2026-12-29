#pragma once

#include <cstdint>
#include <memory>
#include <optional>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/block.h"
#include "vkm_opengl/buffer/buffer.h"
#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/shader/shader.h"
#include "vkm_opengl/texture/texture.h"
#include "vkm_opengl/vertex/vertex_array.h"

#include "asset/gl_material.h"
#include "convention/gl_bindings.h"
#include "core/frame_job.h"
#include "frame/snow/gl_snow_ground.h"
#include "frame/snow/gl_snow_tracks.h"
#include "frame/water/gl_level_waters.h"

namespace Vkm::Engine {

/**
 * @brief The snow that lies deep round the eye, as a surface of its own over what it lies on.
 *
 * It is laid out in rings of cells round the eye, each twice as coarse as the one inside it. It follows from what it lies on (GLSnowGround) alone, so it stands still in the world as the eye moves. Past the rings, and where it is thin, snow is painted on what it covers (shaders/opengl/include/snow.glsl).
 */
class GLSnow {
    public:
        static constexpr uint32_t RINGS        = 4;
        static constexpr uint32_t TRACKS_RINGS = 2;                                             ///< Those whose surface tracks are pressed into; past them they are shading alone.
        static constexpr uint32_t CELLS        = 128;                                           ///< Along each side of a ring.
        static constexpr uint32_t MARGIN       = 4;                                             ///< The corners worked out past them, by which the outermost know their slope.
        static constexpr uint32_t MAP_RES      = CELLS + 2 * MARGIN;
        static constexpr uint32_t BLOCK        = GLBindings::ComputeGroups::IMAGE;              ///< The cells along each side of what is drawn or left out as one.
        static constexpr uint32_t FINE         = 4;                                             ///< In how many parts a cell is cut along each side where something trod or it has a rim.
        static constexpr uint32_t LAYERS       = 3;                                             ///< The surfaces over each other that a cell has at the most, as on the ground, a table and the awning over both.
        static constexpr uint32_t SURFACES     = LAYERS * CELLS * CELLS * (3 * RINGS + 1) / 4;  ///< That all its cells have at the most, none where the ring inside it lies.
        static constexpr float    TEXEL        = GLSnowGround::TEXEL;                           ///< Between the corners of the finest ring, in meters.

    public:
        GLSnow();
        ~GLSnow();

        GLSnow(const GLSnow& other) = delete;
        GLSnow& operator=(const GLSnow& other) = delete;

        GLSnow(GLSnow && other) = delete;
        GLSnow& operator=(GLSnow && other) = delete;

    public:
        /**
         * @brief Work out the surface for the next frame, where the eye, the depth of the snow, what it lies on or a water beside it changed.
         *
         * Call it once the frame is drawn, as every pass of a frame has to draw the same surface.
         *
         * @param view    Its objects, weather, camera and clock.
         * @param drawing What the work draws through.
         * @param whole   Nothing of this world was shown before, so all of the ground is worked out here and not by run().
         */
        void follow(const RenderView& view, const SnowDrawing& drawing, bool whole);

        /// The next piece, in tiles, of the ground that is not known as it is now (GLSnowGround::draw()).
        std::optional<FrameJob::Piece> next() const;

        /**
         * @brief Works out that piece, for the next follow().
         *
         * @param drawing What the work draws through, of the frame that was followed last.
         * @param most    The most tiles it may take.
         * @return The tiles done.
         */
        uint64_t run(const SnowDrawing& drawing, uint64_t most);

        /// Drops all of it: it lies in another world.
        void forget();

        /// Whether shaders/opengl/include/snow_ground.glsl may be read in this frame, once bindGround() has bound it.
        bool knowsGround() const { return m_knows; }

        void bindGround() const { m_ground.bind(); }

        /// Whether there is any to draw.
        bool lies() const { return m_deep > 0.0f; }

        /// List what of it the camera that is bound may see, for each draw() until the next, while it lies().
        void look();

        /**
         * @brief Draw what look() listed, while it lies().
         *
         * @param program Bound, with a vertex stage that takes shaders/opengl/include/snow_surface.glsl. The material of snow is bound for it.
         */
        void draw(Vkm::OpenGL::Shader& program) const;

        /// Tell @p program where each ring worked out round the texel @p eye begins, as shaders/opengl/include/snow_rings.glsl reads it.
        static void tellRings(Vkm::OpenGL::ShaderBase& program, const glm::ivec2& eye);

    private:
        /// Work out the rings round the texel @p eye that are not @p deep there yet, or all of them @p anew.
        void work(const RenderView& view, const SnowDrawing& drawing, const glm::ivec2& eye, float deep, bool anew);

        void makeSurface();

        /// The first corner of @p ring's cells over the texel @p eye, in texels of the finest ring from the world's zero.
        static glm::ivec2 firstCell(uint32_t ring, const glm::ivec2& eye);

    private:
        Vkm::OpenGL::ComputeShader m_raise;   ///< How high it stands at each corner of a ring,
        Vkm::OpenGL::ComputeShader m_tie;     ///< what each corner joins,
        Vkm::OpenGL::ComputeShader m_layOut;  ///< the cells between them,
        Vkm::OpenGL::ComputeShader m_look;    ///< and which of those a frame draws.

        GLSnowGround m_ground;
        GLSnowTracks m_tracks;

        std::unique_ptr<Vkm::OpenGL::Texture> m_heights;  ///< Of the corners (shaders/opengl/include/snow_corners.glsl). None until snow lies deep.
        Vkm::OpenGL::Buffer                   m_knots;    ///< What the surface hangs on (shaders/opengl/include/snow_knots.glsl).
        Vkm::OpenGL::Buffer                   m_blocks;   ///< Its cells (shaders/opengl/include/snow_cells.glsl).
        Vkm::OpenGL::Buffer                   m_drawn;    ///< What look() listed (shaders/opengl/include/snow_drawn.glsl).
        Vkm::OpenGL::Buffer                   m_corners;  ///< The indices of a cell drawn whole, then those of one cut finely.

        bool       m_knows = false;
        bool       m_anew  = false;          ///< The ground under it is known better since it was worked out.
        float      m_deep  = 0.0f;           ///< What the surface shows, in meters; 0 for nothing.
        float      m_shows = 0.0f;           ///< How far it has faded in over what is painted under it, 0 to 1.
        glm::ivec2 m_eye   = glm::ivec2(0);  ///< The texel of the ground that it was worked out round.

        GLLevelWaters m_waters;  ///< Those that it was worked out by, which snow sinks into.

        Vkm::OpenGL::Block<MaterialUBO> m_material{"snow_material"};
        Vkm::OpenGL::VertexArray        m_vao{"snow.vao"};
};

} // namespace Vkm::Engine
