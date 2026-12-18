#pragma once

#include <glm/glm.hpp>

#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/texture/texture.h"

namespace Vkm::Engine {

/**
 * @brief The backend's depth, once: clip z runs 0..w (glClipControl), the eye's reversed.
 *
 * The eye draws through eyeProjection: near at depth 1, far at 0, into a float buffer, so distant surfaces keep their precision. A shadow map draws through shadowProjection, near 0 and far 1: most are orthographic, whose linear depth gains nothing reversed. The shaders' side is shaders/opengl/include/depth.glsl.
 */
namespace GLDepth {
    inline constexpr float  EYE_NEAR        = 1.0f;         ///< The eye's near plane.
    inline constexpr float  EYE_CLEAR       = 0.0f;         ///< The eye's far plane.
    inline constexpr GLenum EYE_TEST        = GL_GREATER;   ///< Nearer is greater.
    inline constexpr GLenum EYE_TEST_EQUAL  = GL_GEQUAL;    ///< For a pass over the prepass's depth.
    inline constexpr GLenum EYE_FORMAT      = GL_DEPTH_COMPONENT32F;

    inline constexpr float  SHADOW_CLEAR    = 1.0f;         ///< A shadow map's far plane.
    inline constexpr GLenum SHADOW_TEST     = GL_LESS;
    inline constexpr float  FARTHEST_CLEAR  = 0.0f;         ///< A shadow map's near plane: what a map keeping what lies farthest clears to.
    inline constexpr GLenum FARTHEST_TEST   = GL_GREATER;   ///< Keeps what lies farthest, in a shadow map's depth.
    inline constexpr GLenum SHADOW_COMPARE = GL_LEQUAL;  ///< How a sampler compares a shadow map's depth: lit where nearer, as SHADOW_TEST drew it.

    /**
     * @brief @p projection with clip z remapped by @p zFromW and @p zFromZ, in double: the rows are near-equal where it matters, so they are subtracted before the rounding to float.
     *
     * @param projection The matrix whose clip z row is remapped.
     * @param zFromW     Clip w's share of the new clip z.
     * @param zFromZ     Clip z's share of the new clip z.
     * @return The remapped matrix, rounded to float once.
     */
    inline glm::mat4 remapClipZ(const glm::mat4& projection, double zFromW, double zFromZ) {
        glm::dmat4 out(projection);
        for (int column = 0; column < 4; ++column) {
            out[column][2] = zFromW * out[column][3] + zFromZ * out[column][2];
        }
        return glm::mat4(out);
    }

    /**
     * @brief A projection (or any matrix ending in one) as the eye draws: depth 1 near, 0 far.
     *
     * @param projection glm's, clip z in -w..w.
     * @return The same, clip z = (w - z) / 2.
     */
    inline glm::mat4 eyeProjection(const glm::mat4& projection) {
        return remapClipZ(projection, 0.5, -0.5);
    }

    /**
     * @brief A projection (or any matrix ending in one) as a shadow map draws: depth 0 near, 1 far.
     *
     * @param projection glm's, clip z in -w..w.
     * @return The same, clip z = (w + z) / 2.
     */
    inline glm::mat4 shadowProjection(const glm::mat4& projection) {
        return remapClipZ(projection, 0.5, 0.5);
    }

    inline constexpr float VIEWMODEL_SHARE = 0.05f;  ///< The share of the depth range nearest the eye that a viewmodel's depth is squashed into, under a perspective camera only (camera.glsl, intoViewmodelBand).
} // namespace GLDepth

} // namespace Vkm::Engine
