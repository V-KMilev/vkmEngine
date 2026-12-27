#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/buffer.h"
#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/shader/shader.h"
#include "vkm_opengl/target/frame_buffer.h"
#include "vkm_opengl/texture/texture.h"

#include "base/math/aabb.h"
#include "frame/draw/gl_draw_list.h"
#include "frame/snow/gl_snow_drawing.h"
#include "resource/asset/mesh_asset.h"

namespace Vkm::Engine {

class GLMesh;
struct RenderObjects;
struct RenderView;

/**
 * @brief What snow lies on round the eye, as it is seen from above: the top of each place, and the ground under what covers it (docs/weather/inside.md, "Deep snow").
 *
 * What stands still is ground, whether or not it may move, and is no more from when it moves. Once it has moved on from its place it carries no snow, or a cap of the whole winter's would jump onto a cart whenever that halts. The map wraps, as the eye carries its window along, and is drawn in tiles: those that come into the window, and those in which something changed.
 */
class GLSnowGround {
    public:
        static constexpr uint32_t TILE  = 128;           ///< The texels along each side of a tile.
        static constexpr uint32_t TILES = 10;            ///< And the tiles along each side of the map.
        static constexpr uint32_t RES   = TILE * TILES;
        static constexpr float    TEXEL = 0.1f;          ///< In meters.
        static constexpr uint32_t BLOWN = 16;            ///< How many texels snow is blown in under a cover at the most.
        static constexpr float    NONE  = -1e6f;         ///< The height where there is nothing.

        static constexpr float REACH = 0.5f * TEXEL * static_cast<float>(RES - TILE);  ///< How far from the eye the map is sure to know the ground, along X and along Z, in meters.

        /// Something that stood on the ground and moved on.
        struct Gone {
            MeshHandle mesh;
            glm::mat4  stood = glm::mat4(1.0f);  ///< Its model matrix there.
            Math::AABB box;
        };

    public:
        GLSnowGround();
        ~GLSnowGround();

        GLSnowGround(const GLSnowGround& other) = delete;
        GLSnowGround& operator=(const GLSnowGround& other) = delete;

        GLSnowGround(GLSnowGround && other) = delete;
        GLSnowGround& operator=(GLSnowGround && other) = delete;

    public:
        /**
         * @brief Follow what stands on the ground: the tiles that are not as it is now are stale, until draw() has drawn them.
         *
         * @param view    Its objects, camera and clock.
         * @param drawing What it draws through.
         * @param whole   Draws them all here, for a world that nothing was shown of before.
         */
        void follow(const RenderView& view, const SnowDrawing& drawing, bool whole);

        /// How many tiles are stale.
        uint32_t stale() const;

        /**
         * @brief Draw those of the stale tiles that are the nearest to the eye of the last follow().
         *
         * @param drawing What it draws through, of the same frame.
         * @param most    How many, if there are as many.
         * @return How many it drew.
         */
        uint32_t draw(const SnowDrawing& drawing, uint32_t most);

        /// Drops the map: it shows another world.
        void forget();

        /// Drops it, with its textures into @p spent.
        void release(GLSpentTextures& spent);

        /// Bind the map, for what reads shaders/opengl/include/snow_ground.glsl.
        void bind() const;

        /// Whether the last draw(), or the follow() after it, drew a tile that lies within @p reach meters of the eye.
        bool drewNear(float reach) const;

        /// Whether the map has object @p object as ground, which is not posed: it stands, or its tiles are not drawn without it yet.
        bool isGround(uint32_t object) const;

        /// What has moved on, once the ground it stood on is drawn without it: each for one follow().
        const std::vector<Gone>& gone() const { return m_gone; }

    private:
        enum class State : uint8_t {
            Away,  ///< No ground: gone, posed, bent by the wind, water, or light alone.
            Moves,
            Stands
        };

        /// What RenderObjects::scene says of an object.
        enum class Listed : uint8_t { No, Shadowless, Casts };

        /// An object as the last follow() saw it.
        struct Stood {
            uint64_t   key   = 0;                    ///< RenderObjects::keys.
            uint64_t   drawn = 0;                    ///< GLCasterLook::drawn.
            State      state = State::Away;
            bool       fixed = false;                ///< ObjectDraw::fixed.
            bool       sheet = false;                ///< Its material shows both sides, so it need not close round a volume.
            bool       bare  = false;                ///< It has come away from where it first stood, and carries no snow.
            double     since = 0.0;                  ///< When it last moved, on the world's clock.
            glm::mat4  model = glm::mat4(1.0f);      ///< Where it stood then,
            glm::mat4  first = glm::mat4(1.0f);      ///< and where it stood first.
            Math::AABB box   = Math::AABB::empty();
            MeshHandle mesh;
        };

        /// What a follow() goes by.
        struct Moment {
            const RenderObjects& objects;
            const GLAssetMirror& mirror;
            double               seconds;  ///< The world's clock.
            bool                 still;    ///< It stands still or is new, so what is put somewhere stands there at once.
        };

        /// Those of a tile drawn from one page of the mesh pool, as commands of m_list.
        struct Run {
            const GLMesh* mesh  = nullptr;  ///< The first one's.
            bool          sheet = false;
            bool          bare  = false;
            uint32_t      first = 0;
            uint32_t      count = 0;
        };

        /// How a tile's objects are drawn: the top of each place, the highest ground under the level, or what covers it.
        enum Look : uint8_t { TOPS, GROUND, COVERS, LOOKS };

    private:
        void followObjects(const Moment& now);

        /**
         * @brief Give each object what is known of it, where its index named another one before, and clear the ground of those that are gone.
         *
         * @param follows Whether RenderObjects::changed and the count of the objects say all that differs. Otherwise every index may name another.
         */
        void renumber(const Moment& now, bool follows);

        /// Have the ground drawn without @p stood, which leaves its shape in the snow if it @p left and was not fixed (gone()).
        void clear(const Stood& stood, bool left);

        void note(const Moment& now, uint32_t object);

        /// What object @p object is now.
        Stood lookAt(const Moment& now, uint32_t object) const;

        /// Have the tiles drawn again that @p box touches, and those that look so far.
        void markStale(const Math::AABB& box);

        /// Whether each tile round @p box is as the world is.
        bool isFresh(const Math::AABB& box) const;

        /**
         * @brief Move the window along, and empty what comes into it.
         *
         * @return Whether the eye leapt, so that nothing is known of the ground round it.
         */
        bool moveToEye();

        /// List the tiles to draw now in m_turn, @p most of them.
        void pickTiles(uint32_t most);

        void makeTargets();

        /// List what stands on each tile of m_turn, in m_list and m_runs.
        void gather(const SnowDrawing& drawing);

        void drawTile(size_t turn);

        void drawRuns(size_t turn, Look look);

        /// The place in the map of the tile @p tile of the world.
        static size_t slotOf(const glm::ivec2& tile);

    private:
        Vkm::OpenGL::Shader        m_programs[LOOKS];
        Vkm::OpenGL::ComputeShader m_level;
        Vkm::OpenGL::ComputeShader m_keep;

        Vkm::OpenGL::Buffer m_map;  ///< A SnowGround a texel (shaders/opengl/include/snow_ground.glsl). None until snow lies.

        // What a tile is drawn into, with BLOWN texels more on each side.
        std::unique_ptr<Vkm::OpenGL::Texture> m_depth;
        std::unique_ptr<Vkm::OpenGL::Texture> m_drawn[LOOKS];
        Vkm::OpenGL::FrameBuffer              m_targets[LOOKS] = {Vkm::OpenGL::FrameBuffer{"snow_tops"}, Vkm::OpenGL::FrameBuffer{"snow_ground"}, Vkm::OpenGL::FrameBuffer{"snow_covers"}};
        std::unique_ptr<Vkm::OpenGL::Texture> m_levels[2];  ///< Up to where a place is ground, on its way along X and then done.

        struct Tile {
            glm::ivec2 shows = glm::ivec2(0);  ///< The tile of the world.
            bool       stale = true;
        };
        std::array<Tile, TILES * TILES> m_tiles;

        glm::vec3  m_eye   = glm::vec3(0.0f);  ///< Of the last follow().
        glm::ivec2 m_from  = glm::ivec2(0);    ///< The window's first tile.
        bool       m_empty = true;             ///< Nothing in the map is of this world.

        std::optional<uint64_t> m_serial;               ///< RenderObjects::serial of the last follow(); none before the first.
        uint64_t                m_castersRevision = 0;  ///< GLAssetMirror::castersRevision() then.
        double                  m_seconds         = 0.0;
        std::vector<Stood>      m_stood;                ///< By object index.
        std::vector<uint32_t>   m_moving;               ///< Those of them that State::Moves.
        std::vector<Listed>     m_listed;               ///< By object index, while the objects are followed.
        std::vector<Gone>       m_leaving;              ///< Those whose tiles are still to be drawn without them.
        std::vector<Gone>       m_gone;

        std::vector<glm::ivec2>            m_turn;   ///< The tiles that the last draw() drew.
        std::vector<std::vector<uint32_t>> m_over;   ///< The objects on each of them,
        std::vector<Math::AABB>            m_round;  ///< the box round those,
        std::vector<std::vector<Run>>      m_runs;   ///< and how they are drawn.
        GLDrawList                         m_list;
};

} // namespace Vkm::Engine
