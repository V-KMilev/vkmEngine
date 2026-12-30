#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/shader/shader.h"
#include "vkm_opengl/target/frame_buffer.h"
#include "vkm_opengl/texture/texture.h"

#include "frame/draw/gl_draw_list.h"
#include "frame/snow/gl_snow_drawing.h"

namespace Vkm::Engine {

class GLMesh;
class GLSnowGround;
struct RenderView;
struct WeatherData;

/**
 * @brief What moves leaves in the deep snow round the eye: how far each place of it was pressed down.
 *
 * What casts a shadow and is no ground now is drawn from above into a map that is kept, and each texel keeps the deepest. What was ground until it moved on is drawn once more where it stood. So a foot, a wheel and a ball each leave their own shape, and nothing says what they are. Under what is posed the snow gives way slowly at first, so that a foot which stands leaves a print and one that swings by hardly marks it. The map wraps, as the eye carries its window along.
 */
class GLSnowTracks {
    public:
        static constexpr uint32_t RES   = 1536;      ///< The edge of the map.
        static constexpr float    TEXEL = 0.03125f;  ///< In meters: a shoe is three or four wide.
        static constexpr uint32_t LASTS = 4096;      ///< How often snow may fill a track while the map keeps its count.

    public:
        GLSnowTracks();
        ~GLSnowTracks();

        GLSnowTracks(const GLSnowTracks& other) = delete;
        GLSnowTracks& operator=(const GLSnowTracks& other) = delete;

        GLSnowTracks(GLSnowTracks && other) = delete;
        GLSnowTracks& operator=(GLSnowTracks && other) = delete;

    public:
        /**
         * @brief Press what moves into the snow, and let what falls and blows fill what was pressed before.
         *
         * @param view    Its objects, weather, camera and clock, as this frame drew them.
         * @param drawing What it draws through.
         * @param ground  What the snow lies on, which leaves no track in it.
         * @param snow    GLSnow's heights.
         * @param eye     The texel of GLSnow's finest ring that the map was worked out round.
         */
        void press(const RenderView& view, const SnowDrawing& drawing, const GLSnowGround& ground, const Vkm::OpenGL::Texture& snow, const glm::ivec2& eye);

        /// Drops them all.
        void forget() { m_empty = true; }

        /// Drops them all, and their map into @p spent.
        void release(GLSpentTextures& spent);

        /// Bind the map and tell @p program of it, which reads shaders/opengl/include/snow_tracks.glsl.
        void bind(Vkm::OpenGL::ShaderBase& program) const;

    private:
        /// Those drawn with one program from one page of the mesh pool, as commands of m_list.
        struct Run {
            const GLMesh* mesh  = nullptr;  ///< The first one's.
            bool          posed = false;
            uint32_t      first = 0;
            uint32_t      count = 0;
        };

    private:
        /// Makes @p map, which @p target draws into, unless it is there.
        static void make(const char* name, GLenum format, std::unique_ptr<Vkm::OpenGL::Texture>& map, Vkm::OpenGL::FrameBuffer& target);

        /// Moves the window to @p from, its first texel, and empties what it did not show before.
        void moveTo(const glm::ivec2& from);

        /// Empties the texels of the world from @p from up to @p to, wherever they wrap to.
        void empty(const glm::ivec2& from, const glm::ivec2& to);

        /// Lists what moves over the window, in m_list and m_runs.
        void gather(const RenderView& view, const SnowDrawing& drawing, const GLSnowGround& ground);

        /// Lists there what stood on @p ground until now, with its matrices in m_stood in place of the objects'.
        void gatherGone(const SnowDrawing& drawing, const GLSnowGround& ground);

        /// Adds an instance of @p mesh to the lists, which reads the matrix @p matrix.
        void add(const GLMesh& mesh, bool posed, uint32_t matrix);

        /// Presses what is listed into the window, through the matrices that are bound.
        void drawListed(const SnowDrawing& drawing);

        /// Lets @p seconds of @p weather fill the tracks.
        void fill(const WeatherData& weather, double seconds);

        /// Draws the runs into the copy of the map that begins at the texel @p copy of the world, as far as the window shows it.
        void drawInto(const glm::ivec2& copy);

        /// Copies what the texels of the map from @p from up to @p to hold where something posed stands, as a program cannot read what it draws into.
        void copyBefore(const glm::ivec2& copy, const glm::ivec2& from, const glm::ivec2& to);

    private:
        Vkm::OpenGL::Shader m_programs[2];  ///< Stored and posed.

        std::unique_ptr<Vkm::OpenGL::Texture> m_map;     ///< A depth map, so that each texel keeps the greatest: how full of snow the tracks were when it was pressed, and how far that was, in LASTS. 0 where nothing was.
        std::unique_ptr<Vkm::OpenGL::Texture> m_at;      ///< How high the foot of what pressed each texel stood, in meters, by which a track shows in that snow alone and not in what lies over or under it.
        Vkm::OpenGL::FrameBuffer              m_target{"snow_tracks"};
        std::unique_ptr<Vkm::OpenGL::Texture> m_before;  ///< The map as it was before this frame, where something posed stands.
        Vkm::OpenGL::FrameBuffer              m_beforeTarget{"snow_tracks_before"};

        glm::ivec2 m_from    = glm::ivec2(0);  ///< The window's first texel, from the world's zero.
        bool       m_empty   = true;           ///< Nothing in the map is of this world.
        double     m_filled  = 0.0;            ///< How often the snow since then would have filled a track.
        double     m_seconds = 0.0;            ///< The world's clock at the last press().

        GLDrawList             m_list;
        std::vector<Run>       m_runs;
        std::vector<glm::mat4> m_stood;                    ///< Where each of what has moved on stood.
        glm::vec4              m_posed = glm::vec4(0.0f);  ///< Round all that is posed of them: xy the least X and Z, zw the greatest.
};

} // namespace Vkm::Engine
