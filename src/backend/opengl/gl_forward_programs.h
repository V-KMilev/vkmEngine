#pragma once

#include <cstddef>
#include <cstdint>

#include "vkm_opengl/shader/shader.h"

namespace Vkm::Engine {

class GLMaterial;

/**
 * @brief Every variant of the forward PBR ubershader and the water program, each compiled once, and the rule for which a run draws with.
 *
 * Callers draw through drawLit (frame/draw/gl_lit_draw.h), which sets what each caller decides on every program it binds, so none reads what another caller left.
 */
class GLForwardPrograms {
    public:
        static constexpr size_t COUNT = 9;  ///< The eight variants and water.

        /// Which lit program a material draws with, before skinning and baking pick among them. GLInstanceBatcher sorts runs by it.
        enum class Kind : uint8_t {
            Plain   = 0,  ///< GLMaterial::plain: without the optional features.
            Whole   = 1,  ///< Every feature; a run with no material draws so too.
            Layered = 2   ///< GLMaterial::layered, static only: a posed one draws as its plain() says.
        };

    public:
        GLForwardPrograms();
        ~GLForwardPrograms();

        GLForwardPrograms(const GLForwardPrograms& other) = delete;
        GLForwardPrograms& operator=(const GLForwardPrograms& other) = delete;

        GLForwardPrograms(GLForwardPrograms && other) = delete;
        GLForwardPrograms& operator=(GLForwardPrograms && other) = delete;

    public:
        /**
         * @brief The kind of lit program a run of @p material draws with: layered over plain over whole.
         *
         * @param material The run's material; null draws as a whole one.
         * @param skinned  Whether the run is posed by the frame's palette.
         * @return The kind programFor picks within.
         */
        static Kind kindOf(const GLMaterial* material, bool skinned);

        /**
         * @brief The lit program a run of @p material draws with; a water run draws with water().
         *
         * @param material The run's material; null draws as a whole one.
         * @param skinned  Whether the run is posed by the frame's palette.
         * @param baked    Whether a static run reads the lightmaps.
         * @return The program.
         */
        Vkm::OpenGL::Shader& programFor(const GLMaterial* material, bool skinned, bool baked);

        /// The water program (InstanceDraw::water): shaders/opengl/scene/forward/water.
        Vkm::OpenGL::Shader& water();

    private:
        /// Every variant: whole, plain and layered, static; whole and plain posed; the three static ones baked; and water.
        struct Programs {
            Programs();

            Vkm::OpenGL::Shader pbr;
            Vkm::OpenGL::Shader plain;
            Vkm::OpenGL::Shader layered;
            Vkm::OpenGL::Shader skinned;
            Vkm::OpenGL::Shader plainSkinned;
            Vkm::OpenGL::Shader baked;
            Vkm::OpenGL::Shader bakedPlain;
            Vkm::OpenGL::Shader bakedLayered;
            Vkm::OpenGL::Shader water;
        };

    private:
        Programs m_programs;
};

} // namespace Vkm::Engine
