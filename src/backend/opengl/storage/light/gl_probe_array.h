#pragma once

#include <cstdint>
#include <memory>
#include <optional>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/buffer.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/target/frame_buffer.h"
#include "vkm_opengl/texture/texture.h"

#include "io/project/render_settings.h"

namespace Vkm::Engine {

class GLSpentTextures;

/**
 * @brief Shared GPU storage for every reflection probe: two cube-map arrays, irradiance and prefiltered specular, and the sky each layer's center sees.
 *
 * Each probe is a layer, named by its ProbeBlock entry. One layer past the capacity is no probe's: a bake spread over frames fills it, and copyLayer() moves it whole, so no frame samples half a bake. The arrays change shape in steps (request(), step()).
 */
class GLProbeArray {
    public:
        static constexpr int      PREFILTER_MIPS = 5;   ///< Roughness mips per cube.
        static constexpr uint32_t MAX_PROBES     = 32;  ///< The arrays' most layers, a probe each, and the bits a cluster has for them (GLClusterGrid).

        /// The room the arrays have, and the size of what they hold.
        struct Shape {
            int capacity   = 0;  ///< Probes; the arrays hold one layer more, stagingLayer().
            int resolution = 0;  ///< The capture's face size, one of RenderSettings::PROBE_RESOLUTIONS.

            bool operator==(const Shape& other) const { return capacity == other.capacity && resolution == other.resolution; }
            bool operator!=(const Shape& other) const { return !(*this == other); }
        };

        /// The next step toward the shape asked for.
        struct Step {
            bool     copies = false;  ///< Whether it copies layers; else it makes a target, whole.
            uint64_t bytes  = 0;      ///< What the least of it takes: the target's bytes, or a layer's.
        };

        /**
         * @brief Makes the arrays at once.
         *
         * @param shape Their room and the size of what they hold.
         * @param spent Takes each texture that is replaced or let go of; outlives this.
         */
        GLProbeArray(const Shape& shape, GLSpentTextures& spent);
        ~GLProbeArray() = default;

        GLProbeArray(const GLProbeArray& other) = delete;
        GLProbeArray& operator=(const GLProbeArray& other) = delete;

        GLProbeArray(GLProbeArray && other) = delete;
        GLProbeArray& operator=(GLProbeArray && other) = delete;

    public:
        /// The prefilter's mirror-level face size for a capture of @p resolution: half of it.
        static constexpr int prefilterOf(int resolution) { return resolution / 2; }

        /**
         * @brief Asks for arrays of @p shape, which step() then makes; steps toward another shape are dropped.
         *
         * Arrays of the same resolution keep the layers they have room for.
         *
         * @param shape The room and the resolution wanted.
         */
        void request(const Shape& shape);

        /// The shape last asked for: the arrays' own once no step is left.
        const Shape& requested() const { return m_requested; }

        /**
         * @brief The next step toward the shape asked for; none once the arrays have it.
         *
         * No bake may be under way while one is left: the last step replaces what a bake draws into.
         */
        std::optional<Step> nextStep() const;

        /**
         * @brief Takes the next step.
         *
         * @param most The bytes it may take: nextStep()'s at the fewest.
         * @return The bytes it took.
         */
        uint64_t step(uint64_t most);

        /// Makes the capture's cube and depth at the arrays' resolution where none is held, as a bake begins.
        void ensureCapture();

        /// Lets go of the capture's cube and depth, as no bake is under way or owed (docs/render/gpu-memory.md).
        void releaseCapture();

        /// The framebuffer a bake's faces and layers are attached to, each sized to its viewport.
        Vkm::OpenGL::FrameBuffer& captureFbo() const { return *m_fbo; }

        /**
         * @brief Attaches face @p face of the transient env cube as color 0.
         *
         * @param face Cube face, 0..5.
         */
        void attachEnvFace(int face) const {
            m_fbo->attachLayer(GL_COLOR_ATTACHMENT0, m_env, 0, face);
            Vkm::OpenGL::setViewport(0, 0, resolution(), resolution());
        }
        void generateEnvMips() { m_env.generateMipmaps(); }

        /**
         * @brief Attaches one face of irradiance-array @p layer as color 0.
         *
         * @param layer Cube-array layer being baked: a probe's slot, or stagingLayer().
         * @param face  Cube face, 0..5.
         */
        void attachIrradianceFace(int layer, int face) const {
            m_fbo->attachLayer(GL_COLOR_ATTACHMENT0, m_cubes.irradiance, 0, layer * 6 + face);
            Vkm::OpenGL::setViewport(0, 0, irradianceSize(), irradianceSize());
        }

        /**
         * @brief Attaches one face and mip of prefilter-array @p layer as color 0.
         *
         * @param layer Cube-array layer being baked: a probe's slot, or stagingLayer().
         * @param face  Cube face, 0..5.
         * @param mip   Roughness mip; the viewport halves per level.
         */
        void attachPrefilterFace(int layer, int face, int mip) const {
            m_fbo->attachLayer(GL_COLOR_ATTACHMENT0, m_cubes.prefilter, mip, layer * 6 + face);
            const int s = prefilterSize() >> mip;
            Vkm::OpenGL::setViewport(0, 0, s, s);
        }

        // Sampler binds: the arrays, the env cube a bake convolves, and the capture's depth the sky is measured from.
        void bindIrradiance(uint32_t slot) const { m_cubes.irradiance.bindSlot(slot); }
        void bindPrefilter(uint32_t slot)  const { m_cubes.prefilter.bindSlot(slot); }
        void bindEnvCube(uint32_t slot)    const { m_env.bindSlot(slot); }
        void bindDepth(uint32_t slot)      const { m_depth.bindSlot(slot); }

        /// Binds the sky each layer's center sees, for the frames to read (UBOBindingPoints::PROBE_SKY).
        void bindSky() const;

        /// Binds the same for a capture to write (SSBOBindingPoints::PROBE_SKY).
        void bindSkyToMeasure() const;

        /**
         * @brief Copies layer @p from of both arrays, every level, and its sky into layer @p to.
         *
         * @param from The layer copied, the staging layer for a bake spread over frames.
         * @param to   The layer it replaces.
         */
        void copyLayer(int from, int to);

        /// The layer no probe holds, which a bake spread over frames fills.
        int stagingLayer() const { return capacity(); }

        int capacity() const   { return m_cubes.shape.capacity; }
        int resolution() const { return m_cubes.shape.resolution; }

        // The convolved faces, from the capture's.
        int prefilterSize() const  { return prefilterOf(resolution()); }
        int irradianceSize() const { return irradianceOf(resolution()); }

    private:
        /// Of a layer: x the sky's weight that its capture showed, y every direction's above the horizon, and the rest fills an element of a uniform block's array.
        using Sky = glm::vec4;

        /// What holds the probes, a layer a probe and one for staging.
        struct Cubes {
            Shape                                shape;
            Vkm::OpenGL::Texture                 irradiance;  ///< Diffuse irradiance, 1 mip per cube.
            Vkm::OpenGL::Texture                 prefilter;   ///< GGX specular, PREFILTER_MIPS per cube.
            std::unique_ptr<Vkm::OpenGL::Buffer> sky;         ///< A Sky for each layer that there can be, the staging one too.
        };

        /// The irradiance's face size for a capture of @p resolution.
        static constexpr int irradianceOf(int resolution) { return resolution / 8; }

        /// Makes the env cube and its depth at @p resolution, replacing the old.
        void makeCapture(int resolution);

        /**
         * @brief Makes @p cubes' irradiance array with its zeroed sky shares, or its prefilter array, at its shape.
         *
         * Layers hold nothing until a copy or a bake fills them.
         */
        void makeIrradiance(Cubes& cubes) const;
        void makePrefilter(Cubes& cubes) const;

        /// Draws into @p cubes once while it holds nothing: a driver lays a texture out again at its first draw, and the CPU would wait for that where a copy wrote to it.
        void drawFirst(const Vkm::OpenGL::Texture& cubes) const;

        /// Whether the arrays asked for take over what the layers hold, those they have room for.
        bool copiesLayers() const { return m_requested.resolution == resolution(); }

        /// Copies @p count layers of @p source, every level and its sky, from @p from on, over @p target's from @p to on.
        static void copyLayers(const Cubes& source, Cubes& target, uint32_t from, uint32_t to, uint32_t count);

    private:
        std::unique_ptr<Vkm::OpenGL::FrameBuffer> m_fbo;
        Vkm::OpenGL::Texture                      m_depth;
        Vkm::OpenGL::Texture                      m_env;    ///< Transient capture cube, reused per bake while bakes follow.
        Cubes                                     m_cubes;  ///< What the frames read and the bakes fill.

        Shape                                     m_requested;   ///< See requested().
        Cubes                                     m_next;        ///< What the steps have made of the shape asked for.
        uint32_t                                  m_copied = 0;  ///< How many layers of m_cubes the copy in m_next holds.
        GLSpentTextures&                          m_spent;       ///< Takes what is replaced or let go of.
};

static_assert(
    (
        GLProbeArray::prefilterOf(
            static_cast<int>(RenderSettings::PROBE_RESOLUTIONS[0])
        ) >> (GLProbeArray::PREFILTER_MIPS - 1)
    ) >= 1,
    "the smallest probe resolution a project may ask keeps the prefilter's last mip above a texel"
);

} // namespace Vkm::Engine
