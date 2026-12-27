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
        static constexpr size_t COUNT = 12;  ///< The eleven variants and water.

        /**
         * @brief Which lit program a material draws with, before skinning and baking pick among them.
         *
         * GLInstanceBatcher sorts runs by it.
         */
        enum class Kind : uint8_t {
            Plain   = 0,  ///< GLMaterial::plain: without the optional features.
            Whole   = 1,  ///< Every feature; a run with no material draws so too.
            Layered = 2   ///< GLMaterial::layered, static only and opaque: a posed one draws as its plain() says.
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
         * @param baked    Whether a static run reads the lightmaps. A layered one's program does either way, where the frame has them.
         * @param cells    Whether it lays the frame's decals from their cells, which no baked or layered run does.
         * @return The program.
         */
        Vkm::OpenGL::Shader& programFor(const GLMaterial* material, bool skinned, bool baked, bool cells);

        /// The water program (InstanceDraw::water): shaders/opengl/scene/forward/water.
        Vkm::OpenGL::Shader& water();

        /// The program that draws deep snow (GLSnow::draw): the plain one, whose vertex stage places it.
        Vkm::OpenGL::Shader& snow();

    private:
        /// Every variant: whole and plain, static, posed and baked; the static and the posed laying decals from their cells; layered; and water.
        struct Programs {
            Programs();

            Vkm::OpenGL::Shader pbr;
            Vkm::OpenGL::Shader plain;
            Vkm::OpenGL::Shader skinned;
            Vkm::OpenGL::Shader plainSkinned;
            Vkm::OpenGL::Shader baked;
            Vkm::OpenGL::Shader bakedPlain;
            Vkm::OpenGL::Shader layered;
            Vkm::OpenGL::Shader pbrCells;
            Vkm::OpenGL::Shader plainCells;
            Vkm::OpenGL::Shader skinnedCells;
            Vkm::OpenGL::Shader plainSkinnedCells;
            Vkm::OpenGL::Shader water;
        };

    private:
        Programs m_programs;
};

} // namespace Vkm::Engine
