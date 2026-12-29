#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/block.h"
#include "vkm_opengl/target/frame_buffer.h"
#include "vkm_opengl/texture/sampler.h"

#include "base/math/aabb.h"
#include "frame/light/gl_lights.h"
#include "frame/light/gl_shadow_block.h"
#include "offline/capture/gl_caster_depth.h"
#include "offline/capture/gl_lamp_cubes.h"
#include "system/render/data/light_data.h"

namespace Vkm::OpenGL {
    class Texture;
}

namespace Vkm::Engine {

class GLSpentTextures;
struct GLBakeFrame;

/**
 * @brief The lights of a capture and what casts for them: the depth of the fixed casters as the shadowed sun sees them over the capture's box (ShadedRegion), and round each lamp (GLLampCubes).
 *
 * A capture goes on over many frames. It takes the lights once, so its faces and its bounces agree, and a lamp that is carried asks for one cube a capture. The volume has one of these and the probes share another, so a capture of each may be under way at once.
 */
class GLCaptureShadow {
    public:
        /**
         * @brief The maps are made on first use.
         *
         * @param casters What the maps are drawn through; outlives this.
         */
        explicit GLCaptureShadow(GLCasterDepth& casters);
        ~GLCaptureShadow();

        GLCaptureShadow(const GLCaptureShadow& other) = delete;
        GLCaptureShadow& operator=(const GLCaptureShadow& other) = delete;

        GLCaptureShadow(GLCaptureShadow && other) = delete;
        GLCaptureShadow& operator=(GLCaptureShadow && other) = delete;

    public:
        /**
         * @brief Takes the lights as they stand, for a capture that begins.
         *
         * @param frame Its lights and its casters.
         * @param box   World box the capture describes, which the sun's map covers.
         */
        void setLights(const GLBakeFrame& frame, const Math::AABB& box);

        /// What step() does next for the lamps taken; none once bind() may run.
        std::optional<GLLampCubes::Step> nextStep() const { return m_lamps.nextStep(); }

        /**
         * @brief Makes the lamps' cubes, or draws one of them.
         *
         * @param frame Its casters.
         * @return The units of the step that nextStep() named.
         */
        uint64_t step(const GLBakeFrame& frame) { return m_lamps.step(frame, m_taken); }

        /**
         * @brief Binds the lights taken with what they cast through, for a capture's draws in this frame.
         *
         * @param frame Its casters, which the sun's map is drawn from where they changed.
         */
        void bind(const GLBakeFrame& frame);

        /// Keeps no map and no cube, as for a replaced world.
        void forget();

        /// Lets go of the maps and the cubes, into @p spent, and of the blocks; a capture makes them again.
        void release(GLSpentTextures& spent);

        /// The lights taken.
        const std::vector<LightData>& lights() const { return m_taken; }

    private:
        /// What the sun's map was drawn for.
        struct SunKey {
            Math::AABB box{};
            glm::vec3  sun{0.0f};  ///< shadingSun()'s.
            uint64_t   shade = 0;  ///< GLFixedWorld::shadeDigest's.

            bool operator==(const SunKey& other) const {
                return box.min == other.box.min && box.max == other.box.max && sun == other.sun && shade == other.shade;
            }
        };

        /// The sun's map, and the ShadowBlock that reads it.
        struct SunMap {
            std::optional<SunKey>                 key;            ///< None where nothing is kept.
            bool                                  casts = false;  ///< Whether anything shades the box; else no map was drawn.
            std::unique_ptr<Vkm::OpenGL::Texture> map;            ///< Made on first use.
            Vkm::OpenGL::Block<ShadowUBOData>     block{"capture_shadow"};
        };

        /**
         * @brief Draws the sun's map and its ShadowBlock; nothing when nothing shades the box.
         *
         * @param frame Its casters.
         * @param key   The sun and the box.
         */
        void drawSun(const GLBakeFrame& frame, const SunKey& key);

    private:
        GLCasterDepth& m_casters;  ///< Not owned.

        std::vector<LightData> m_taken;  ///< As they stood at setLights().
        Math::AABB             m_box{};  ///< setLights()'s.

        GLLampCubes              m_lamps;
        SunMap                   m_sun;
        Vkm::OpenGL::FrameBuffer m_fbo{"capture_shadow.fbo"};
        Vkm::OpenGL::Sampler     m_sampler;
        std::optional<GLLights>  m_lights;  ///< The lights taken, as the capture's programs read them; from a bind() until release().

        std::vector<uint32_t> m_overBox;  ///< The casters the sun's map is drawn from.
        std::vector<int>      m_slots;    ///< Per light: 0 for the sun while it casts, a lamp's cube, or -1.
};

} // namespace Vkm::Engine
