#pragma once

#include <algorithm>

#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/texture/texture.h"

#include "resource/asset/texture_params.h"

namespace Vkm::Engine {

// The engine's texture enums in GL terms. Each switch names every enumerator, so a new one warns under -Wswitch.

/**
 * @brief Three channels are stored as four, as GL does not promise a three-channel format can be drawn into and a texture's chain is drawn.
 *
 * Its pixels go up as three, the fourth read as 1.
 */
inline GLenum toGLenum(TextureInternalFormat fmt) {
    switch (fmt) {
        case TextureInternalFormat::R8:       return GL_R8;
        case TextureInternalFormat::RG8:      return GL_RG8;
        case TextureInternalFormat::RGB8:     return GL_RGBA8;
        case TextureInternalFormat::RGBA8:    return GL_RGBA8;
        case TextureInternalFormat::SRGB8:    return GL_SRGB8_ALPHA8;
        case TextureInternalFormat::SRGBA8:   return GL_SRGB8_ALPHA8;
        case TextureInternalFormat::R16F:     return GL_R16F;
        case TextureInternalFormat::RG16F:    return GL_RG16F;
        case TextureInternalFormat::RGBA16F:  return GL_RGBA16F;
        case TextureInternalFormat::BC4R:     return GL_COMPRESSED_RED_RGTC1;
        case TextureInternalFormat::BC5RG:    return GL_COMPRESSED_RG_RGTC2;
        case TextureInternalFormat::BC7RGBA:  return GL_COMPRESSED_RGBA_BPTC_UNORM;
        case TextureInternalFormat::BC7SRGBA: return GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM;
        case TextureInternalFormat::Count:    break;
    }
    return GL_RGBA8;
}

/// The rows of texels a row of a level stored as @p format is high: a block's four, or one.
inline uint32_t rowHeightOf(TextureInternalFormat format) {
    return isCompressedFormat(format) ? 4 : 1;
}

/// The bytes of one such row @p width texels wide, tightly packed: its texels', or the blocks' over them.
inline uint64_t rowBytesOf(TextureInternalFormat format, uint32_t width) {
    if (!isCompressedFormat(format)) return width * texelBytes(format);
    return (uint64_t{width} + 3) / 4 * blockBytes(format);
}

/// The layout an upload of a texture stored as @p format hands GL: its channels.
inline GLenum uploadLayoutOf(TextureInternalFormat format) {
    switch (channelsOf(format)) {
        case 1:  return GL_RED;
        case 2:  return GL_RG;
        case 3:  return GL_RGB;
        default: return GL_RGBA;
    }
}

/// The type of each channel an upload of a texture stored as @p format hands GL: a byte, or a half float.
inline GLenum uploadTypeOf(TextureInternalFormat format) {
    return isHalfFloatFormat(format) ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE;
}

inline GLenum toGLWrap(TextureWrapMode wrap) {
    switch (wrap) {
        case TextureWrapMode::Repeat:         return GL_REPEAT;
        case TextureWrapMode::MirroredRepeat: return GL_MIRRORED_REPEAT;
        case TextureWrapMode::ClampToEdge:    return GL_CLAMP_TO_EDGE;
        case TextureWrapMode::ClampToBorder:  return GL_CLAMP_TO_BORDER;
        case TextureWrapMode::Count:          break;
    }
    return GL_CLAMP_TO_EDGE;
}

inline constexpr float MAX_DATA_ANISOTROPY = 4.0f;  ///< The most anisotropy a map of normals or data takes: a slant's specular shows less of it than its color does.

/**
 * @brief The anisotropy a map takes of @p wanted, the frame's.
 *
 * @param color  Whether it holds color, not normals or data.
 * @param wanted The frame's anisotropy (RenderSettings::textureAnisotropy).
 * @return @p wanted for color, at most MAX_DATA_ANISOTROPY for the rest.
 */
inline float anisotropyFor(bool color, float wanted) {
    return color ? wanted : std::min(wanted, MAX_DATA_ANISOTROPY);
}

/// The GL sampler state one texture is drawn with.
struct GLTextureFilter {
    GLenum min        = GL_LINEAR_MIPMAP_LINEAR;
    GLenum mag        = GL_LINEAR;
    float  anisotropy = 1.0f;
};

/**
 * @brief How one texture is sampled.
 *
 * The asset's Nearest wins over the frame's filter, as it is a claim about the content.
 *
 * @param assetOverride TextureParams::filterOverride.
 * @param mipmapped     Whether the texture carries a mip chain.
 * @param maxAnisotropy The GL layer clamps it to the driver's ceiling.
 * @return The min filter, mag filter and anisotropy to apply.
 */
inline GLTextureFilter resolveTextureFilter(
    TextureFilterOverride assetOverride,
    bool mipmapped,
    float maxAnisotropy
) {
    GLTextureFilter out;
    if (assetOverride == TextureFilterOverride::Nearest) {
        out.min = mipmapped ? GL_NEAREST_MIPMAP_NEAREST : GL_NEAREST;
        out.mag = GL_NEAREST;
        return out;
    }
    out.min        = mipmapped ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR;
    out.anisotropy = maxAnisotropy;
    return out;
}

/**
 * @brief The storage engine TextureParams describe: the whole chain where GL builds it at upload (buildsMipsAtUpload), else the levels the asset carries.
 *
 * @param params The texture's description.
 * @return The shape Vkm::OpenGL::Texture is made with.
 */
inline Vkm::OpenGL::TextureShape toGLShape(const TextureParams& params) {
    const uint32_t levels = buildsMipsAtUpload(params)
        ? Vkm::OpenGL::mipCount(params.width, params.height)
        : std::max(params.mipLevels, 1u);
    return {GL_TEXTURE_2D, toGLenum(params.internalFormat), params.width, params.height, 1, levels};
}

/**
 * @brief How a texture of engine TextureParams reads: the asset's own filter; the frame's anisotropy is layered on after upload (GLAssetMirror::setTextureAnisotropy).
 *
 * @param params The texture's description.
 * @return The sampling Vkm::OpenGL::Texture is made with.
 */
inline Vkm::OpenGL::Sampling toGLSampling(const TextureParams& params) {
    const GLTextureFilter filter = resolveTextureFilter(params.filterOverride, isMipmapped(params), 1.0f);

    Vkm::OpenGL::Sampling sampling;
    sampling.wrapS         = toGLWrap(params.wrapS);
    sampling.wrapT         = toGLWrap(params.wrapT);
    sampling.minFilter     = filter.min;
    sampling.magFilter     = filter.mag;
    sampling.maxAnisotropy = filter.anisotropy;
    return sampling;
}

} // namespace Vkm::Engine
