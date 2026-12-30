#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/target/frame_buffer.h"
#include "vkm_opengl/texture/sampler.h"

#include "base/math/aabb.h"
#include "offline/capture/gl_caster_depth.h"

namespace Vkm::OpenGL {
    class Texture;
}

namespace Vkm::Engine {

class GLSpentTextures;
struct GLBakeFrame;
struct LightData;

/**
 * @brief The depth of the fixed casters round each lamp that casts in a capture (castsLampCube), a cube a lamp.
 *
 * setLamps() names the lamps, and each step() makes the array or draws one cube, so that no frame draws them all. A cube stays for the next capture that the lamp reaches, unless its room is needed before. It is as fine as a probe's own faces (RenderSettings::probeResolution).
 */
class GLLampCubes {
    public:
        /// The next thing to do before the lamps taken can be bound.
        struct Step {
            bool     makes = false;  ///< Makes the array the cubes lie in; otherwise draws the cube of one lamp.
            uint64_t units = 1;      ///< That array's bytes, or the one cube.
        };

    public:
        /**
         * @brief The cubes are made on first use.
         *
         * @param casters What they are drawn through; outlives this.
         */
        explicit GLLampCubes(GLCasterDepth& casters);
        ~GLLampCubes();

        GLLampCubes(const GLLampCubes& other) = delete;
        GLLampCubes& operator=(const GLLampCubes& other) = delete;

        GLLampCubes(GLLampCubes && other) = delete;
        GLLampCubes& operator=(GLLampCubes && other) = delete;

    public:
        /**
         * @brief Takes the lamps that cast in a capture, each with its cube where one is kept as the lamp and its casters are now.
         *
         * @param frame  Its casters.
         * @param lights The capture's lights.
         * @param region What the capture reads (captureRegion).
         */
        void setLamps(const GLBakeFrame& frame, const std::vector<LightData>& lights, const Math::AABB& region);

        /// What step() does next; none once every lamp taken has its cube.
        std::optional<Step> nextStep() const;

        /**
         * @brief Does what nextStep() names.
         *
         * @param frame  Its casters, and where an array that is too small goes.
         * @param lights The lights given to setLamps().
         * @return The step's units.
         */
        uint64_t step(const GLBakeFrame& frame, const std::vector<LightData>& lights);

        /**
         * @brief Binds the cubes, with no step left.
         *
         * @param slots Per light: a lamp's becomes its cube's layer, and the others stay.
         */
        void bind(std::vector<int>& slots) const;

        /// Keeps no cube, as for a replaced world, so the lamps taken need theirs drawn again.
        void forget();

        /// Lets go of the array, into @p spent; a step makes it again.
        void release(GLSpentTextures& spent);

    private:
        static constexpr int NONE = -1;  ///< No cube.

        /// What a cube was drawn for.
        struct Lamp {
            glm::vec3 position{0.0f};
            float     range   = 0.0f;  ///< shadowRange()'s.
            uint64_t  casters = 0;     ///< GLFixedWorld::digest of lampBounds().

            bool operator==(const Lamp& other) const {
                return position == other.position && range == other.range && casters == other.casters;
            }
        };

        /// A light of the capture that casts through a cube.
        struct Wanted {
            size_t light = 0;     ///< Its index in the capture's lights.
            int    cube  = NONE;  ///< Its place in m_cubes, once drawn.
        };

        /// @p light as a cube drawn now would show it.
        static Lamp lampOf(const GLBakeFrame& frame, const LightData& light);

        /// Whether the array has a cube for each lamp taken, of the size asked for.
        bool isRoomy() const;

        /// What an array of a cube for each lamp taken holds.
        uint64_t bytes() const;

        /// Makes that array, and gives the one there was to @p spent.
        void make(GLSpentTextures& spent);

        /**
         * @brief Draws the six faces round a lamp.
         *
         * @param frame Its casters.
         * @param light The lamp.
         * @param cube  Which of m_cubes.
         */
        void draw(const GLBakeFrame& frame, const LightData& light, int cube);

    private:
        GLCasterDepth& m_casters;  ///< Not owned.

        std::unique_ptr<Vkm::OpenGL::Texture> m_depth;  ///< A cube array, a layer for each of m_cubes.
        Vkm::OpenGL::FrameBuffer              m_fbo{"lamp_cubes.fbo"};
        Vkm::OpenGL::Sampler                  m_sampler;

        std::vector<std::optional<Lamp>> m_cubes;     ///< What each was drawn for; none where nothing is kept.
        std::vector<Wanted>              m_wanted;    ///< The lamps taken.
        uint32_t                         m_side = 0;  ///< Texels along the edge of the cubes they need.

        std::vector<uint32_t> m_inReach;  ///< The casters round the lamp being drawn.
        std::vector<uint32_t> m_inFace;   ///< Those of them that a face sees.
};

} // namespace Vkm::Engine
