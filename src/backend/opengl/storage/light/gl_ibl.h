#pragma once

#include <cstdint>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/target/frame_buffer.h"
#include "vkm_opengl/texture/texture.h"

#include "asset/gl_image.h"
#include "resource/asset/texture_params.h"

namespace Vkm::Engine {

class GLSpentTextures;

/**
 * @brief The image-based lighting set (split-sum): the environment, irradiance and prefiltered cubes, the BRDF table and the capture FBO.
 *
 * The environment cube is also an HDR sky's skybox.
 *
 * The cubes come in two sets: readers bind the front, a bake fills the back and swap() makes it the front, so a bake spread over frames never shows a half-made set. fade() can take the front's light toward the new one's over some frames before that. The back set is held only while a bake is under way or another follows it. isReady() is false until a bake swaps; once the scene asks for no environment it is false again and no set is held.
 *
 * The BRDF table depends on no environment: it is the engine's file (EngineImages::BRDF_TABLE), bound by bindBrdf whether or not a sky was baked; an empty one stands in where the engine's folder lacks it. Construct the set where a context is current.
 */
class GLIBL {
    public:
        static constexpr int ENV_SIZE        = 512;                                      ///< Environment cubemap face size
        static constexpr int ENV_MIPS        = int(mipChainLength(ENV_SIZE, ENV_SIZE));  ///< The whole chain: the widest lobes' rarest samples reach the last level, which a cut chain would clamp.
        static constexpr int IRRADIANCE_SIZE = 32;                                       ///< Diffuse irradiance face size
        static constexpr int PREFILTER_SIZE  = 512;                                      ///< Prefiltered specular base face size
        static constexpr int PREFILTER_MIPS  = 7;                                        ///< Roughness mip count, 512 down to 8.

        GLIBL();
        ~GLIBL();

        GLIBL(const GLIBL& other) = delete;
        GLIBL& operator=(const GLIBL& other) = delete;

        GLIBL(GLIBL && other) = delete;
        GLIBL& operator=(GLIBL && other) = delete;

    public:
        /**
         * @brief How a cube of the lighting reads: clamped, trilinear across its levels, bilinear with one.
         *
         * @param mips Its levels.
         * @return The sampler state a reader binds it with.
         */
        static Vkm::OpenGL::Sampling cubeSampling(uint32_t mips);

    public:
        /// Makes the back set's cubes where it holds none, so a scene with no sky holds none.
        void makeBack();

        /// Hands the back set to @p spent, once no bake follows the one that ended: until the swap it was the front, which frames in flight still read.
        void releaseBack(GLSpentTextures& spent);

        /// Makes the back set the one readers bind, and the IBL ready.
        void swap() {
            m_front = 1 - m_front;
            m_ready = true;
            ++m_version;
        }

        /**
         * @brief Takes the irradiance and the prefiltered light that readers bind toward the back set's, once that holds a whole bake.
         *
         * @param share How much of the way, 1 for all of it.
         */
        void fade(float share);

        /// Runs the program of fade() once, on a texel of its own.
        void warm();

        /// Hands both sets to @p spent, for a scene that asks for no environment.
        void release(GLSpentTextures& spent);

        /// Binds the framebuffer a bake draws every face and level through.
        void bindCaptureFbo() const { m_captureFbo.bind(); }

        /**
         * @brief Attaches face @p face of the back env cube as color 0, sized to its viewport.
         *
         * @param face Cube face, 0..5.
         */
        void attachEnvFace(int face) {
            attachFace(back().env, face, 0, ENV_SIZE);
        }

        /// Generates the back env cube's mip chain, the prefilter's source.
        void generateEnvMips() { back().env.generateMipmaps(); }

        /**
         * @brief Attaches face @p face of the back irradiance cube as color 0, sized to its viewport.
         *
         * @param face Cube face, 0..5.
         */
        void attachIrradianceFace(int face) {
            attachFace(back().irradiance, face, 0, IRRADIANCE_SIZE);
        }

        /**
         * @brief Attaches face @p face and mip @p mip of the back prefilter cube as color 0, sized to its viewport.
         *
         * @param face Cube face, 0..5.
         * @param mip  Roughness mip; the viewport halves per level.
         */
        void attachPrefilterFace(int face, int mip) {
            attachFace(back().prefilter, face, mip, PREFILTER_SIZE >> mip);
        }

        /// Binds the back env cube, the source its convolutions read.
        void bindBackEnvCube(uint32_t slot) const { back().env.bindSlot(slot); }

        // Sampler binds, of the front set.
        void bindEnvCube(uint32_t slot)    const { front().env.bindSlot(slot); }
        void bindIrradiance(uint32_t slot) const { front().irradiance.bindSlot(slot); }
        void bindPrefilter(uint32_t slot)  const { front().prefilter.bindSlot(slot); }
        void bindBrdf(uint32_t slot)       const { m_brdf.texture().bindSlot(slot); }

        bool isReady() const { return m_ready; }

        /// Which finished bake readers bind: a new value with every swap(), 0 before the first.
        uint32_t version() const { return m_version; }

    private:
        /// One complete product: what a bake fills and readers bind.
        struct Cubes {
            Vkm::OpenGL::Texture env;
            Vkm::OpenGL::Texture irradiance;
            Vkm::OpenGL::Texture prefilter;
        };

    private:
        const Cubes& front() const { return m_cubes[m_front]; }
        const Cubes& back()  const { return m_cubes[1 - m_front]; }
        Cubes&       back()        { return m_cubes[1 - m_front]; }

        void attachFace(const Vkm::OpenGL::Texture& cube, int face, int mip, int size);

        /// Takes the mip @p mip of the cube @p shown toward that of @p next, as the program's share says.
        void fadeMip(const Vkm::OpenGL::Texture& shown, const Vkm::OpenGL::Texture& next, int mip) const;

        /// Hands @p cubes to @p spent, which frees each once no frame in flight reads it.
        static void spend(Cubes && cubes, GLSpentTextures& spent);

    private:
        Cubes                      m_cubes[2];
        GLImage                    m_brdf;
        Vkm::OpenGL::FrameBuffer   m_captureFbo{"ibl.captureFbo"};
        Vkm::OpenGL::ComputeShader m_fade{"offline/ibl/fade"};

        int      m_front   = 0;
        bool     m_ready   = false;
        uint32_t m_version = 0;
};

} // namespace Vkm::Engine
