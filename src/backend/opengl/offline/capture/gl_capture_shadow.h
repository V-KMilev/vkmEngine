#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/block.h"
#include "vkm_opengl/target/frame_buffer.h"

#include "base/math/aabb.h"
#include "frame/light/gl_shadow_block.h"
#include "offline/capture/gl_caster_depth.h"

namespace Vkm::OpenGL {
    class Sampler;
    class Texture;
}

namespace Vkm::Engine {

class GLLights;
class GLSpentTextures;
struct GLBakeFrame;
struct RenderView;

/**
 * @brief The shadowed sun's depth over a capture's region (ShadedRegion), kept for the regions captures return to while they are under way.
 *
 * A caster that may move keeps the shadow it cast until a fixed one, the region or the sun changes.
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
         * @brief Binds the sun's map over a region, drawing it where none is kept, and the lights with the sun on it.
         *
         * @param frame  Its lights and its casters.
         * @param region World box the map covers.
         * @param lights The capture's lights; bound alone when no sun casts or nothing shades the region.
         */
        void bind(const GLBakeFrame& frame, const Math::AABB& region, GLLights& lights);

        /// Keeps no map, as for a replaced world.
        void forget();

        /// Keeps no map and lets go of the maps, into @p spent, and of their blocks; a bind() makes them again.
        void release(GLSpentTextures& spent);

    private:
        /// What a map was drawn for.
        struct ShadowKey {
            Math::AABB region{};
            glm::vec3  sun{0.0f};  ///< shadingSun()'s.
            uint64_t   shade = 0;  ///< GLFixedWorld::shadeDigest's.

            bool operator==(const ShadowKey& other) const {
                return region.min == other.region.min && region.max == other.region.max
                    && sun == other.sun && shade == other.shade;
            }
        };

        /// A map, and the ShadowBlock that reads it.
        struct ShadowSlot {
            std::optional<ShadowKey>                    key;            ///< None where nothing is kept.
            bool                                        casts = false;  ///< Whether anything shades the region; else no map was drawn.
            std::unique_ptr<Vkm::OpenGL::Texture>     map;            ///< Made on first use.
            Vkm::OpenGL::Block<ShadowUBOData> block{"capture_shadow"};
            uint64_t                                    used  = 0;      ///< m_clock when it was last bound.
        };

        static constexpr int SHADOW_SLOTS = 2;  ///< One for the volume and one for the probe, which may be captured in turns.

        /// The slot drawn for @p key, or else the one bound longest ago.
        int slotFor(const ShadowKey& key) const;

        /**
         * @brief Draws a slot's map and its ShadowBlock; nothing when nothing shades the region.
         *
         * @param frame  Its casters.
         * @param key    The sun and the region.
         * @param shadow The slot drawn into.
         */
        void draw(const GLBakeFrame& frame, const ShadowKey& key, ShadowSlot& shadow);

        /**
         * @brief Binds a slot's map and ShadowBlock while it casts, and the lights with the sun on it.
         *
         * @param slot   Which of m_slots.
         * @param view   Supplies the lights.
         * @param lights The capture's lights.
         */
        void use(int slot, const RenderView& view, GLLights& lights);

    private:
        GLCasterDepth& m_casters;  ///< Not owned.

        Vkm::OpenGL::FrameBuffer              m_fbo{"capture_shadow.fbo"};
        ShadowSlot                            m_slots[SHADOW_SLOTS];
        std::unique_ptr<Vkm::OpenGL::Sampler> m_sampler;    ///< Made on first use.
        uint64_t                              m_clock = 0;  ///< Counts binds.

        std::vector<uint32_t> m_overRegion;  ///< The casters a map is drawn from.
        std::vector<int>      m_lightSlots;  ///< Per light: 0 for the sun while it casts, else -1.
};

} // namespace Vkm::Engine
