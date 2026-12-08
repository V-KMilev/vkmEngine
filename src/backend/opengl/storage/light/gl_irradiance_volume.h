#pragma once

#include <cstdint>
#include <memory>

#include "vkm_opengl/core/gl.h"
#include <glm/glm.hpp>

namespace Vkm::OpenGL {
    class ShaderBase;
    class Texture;
}

namespace Vkm::Engine {

struct IrradianceVolumeData;

/**
 * @brief GPU storage for one baked irradiance volume: SH-L1 on a probe grid.
 *
 * An RGBA16F 3D texture per coefficient, so hardware trilinear blends between probes, not between coefficients. GLIrradianceBaker writes them.
 */
class GLIrradianceVolume {
    public:
        static constexpr int SH_COEFFS = 4;  ///< SH-L1: 1 constant + 3 linear, a texture each.

        GLIrradianceVolume();
        ~GLIrradianceVolume();

        GLIrradianceVolume(const GLIrradianceVolume& other) = delete;
        GLIrradianceVolume& operator=(const GLIrradianceVolume& other) = delete;

        GLIrradianceVolume(GLIrradianceVolume && other) = delete;
        GLIrradianceVolume& operator=(GLIrradianceVolume && other) = delete;

    public:
        /**
         * @brief Allocates the four volumes for a probe grid; nothing changes when the dimensions match.
         *
         * @param x Probes along X.
         * @param y Probes along Y.
         * @param z Probes along Z.
         */
        void resize(uint32_t x, uint32_t y, uint32_t z);

        /// Whether the four volumes are there, of a grid of @p x by @p y by @p z probes.
        bool isSized(uint32_t x, uint32_t y, uint32_t z) const;

        /// Frees the four volumes, leaving it not ready.
        void release();

        /**
         * @brief Binds one SH coefficient volume as a compute image.
         *
         * @param i      Coefficient index (0..SH_COEFFS-1).
         * @param unit   Image unit to bind on.
         * @param access GL access flag.
         */
        void bindImage(int i, uint32_t unit, GLenum access) const;

        /**
         * @brief Binds one SH coefficient volume for sampling (sampler3D).
         *
         * @param i    Coefficient index (0..SH_COEFFS-1).
         * @param slot Texture unit.
         */
        void bindSlot(int i, uint32_t slot) const;

        /**
         * @brief Binds the grid for sampling over @p box, in a shader that includes shaders/opengl/include/irradiance_volume.glsl, and sets u_hasIrradianceVolume to 1.
         *
         * A caller with no volume sets it to 0 itself.
         *
         * @param shader Program whose uniforms are set; bound by the caller.
         * @param box    The world box the grid fills, what its light is scaled by, and how far inside the box it fades in.
         */
        void bindForShading(Vkm::OpenGL::ShaderBase& shader, const IrradianceVolumeData& box) const;

        /**
         * @brief Records that the grid holds a finished bake of @p box, with a new bakeId().
         *
         * @param box The volume the bake filled the grid for.
         */
        void setBaked(const IrradianceVolumeData& box);

        /// Records that the grid holds no bake to show.
        void setUnbaked() { m_ready = false; }

        /**
         * @brief @p asked, placed where the grid was baked: a grid shown while its box moves stays where its light was gathered.
         *
         * @param asked The volume as the frame asks for it, its intensity and fade.
         * @return @p asked over the baked box.
         */
        IrradianceVolumeData placed(const IrradianceVolumeData& asked) const;

        /**
         * @brief Trades grids with @p other, which may differ in size.
         *
         * Readiness and bakeId() stay with each; this takes a new lightId().
         *
         * @param other The grid traded with.
         */
        void swapGrid(GLIrradianceVolume& other);

        bool isReady() const { return m_ready; }

        /// Which finished bake the grid holds: a new value with every one, 0 before the first.
        uint32_t bakeId() const { return m_bakeId; }

        /// Which light the grid holds: a new value with every grid swapGrid() trades in.
        uint32_t lightId() const { return m_lightId; }

    private:
        std::unique_ptr<Vkm::OpenGL::Texture> m_sh[SH_COEFFS];
        bool                                  m_ready   = false;
        glm::vec3                             m_center{0.0f};  ///< The baked box, which placed() puts the grid over.
        glm::vec3                             m_halfExtents{0.0f};
        uint32_t                              m_bakeId  = 0;
        uint32_t                              m_lightId = 0;
};

} // namespace Vkm::Engine
