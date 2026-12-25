#include "asset/gl_image.h"

#include <string>

#include "vkm_opengl/core/gl.h"

#include "asset/gl_texture_conversion.h"

#include "resource/asset/texture_asset.h"
#include "resource/asset/font_asset.h"

namespace Vkm::Engine {

namespace {

// Blocks must go up a level at a time.
bool uploadsByLevel(const TextureParams& params) {
    return params.mipLevels > 1 || isCompressedFormat(params.internalFormat);
}

void uploadLevels(Vkm::OpenGL::Texture& texture, const TextureAsset& asset) {
    const TextureParams& params = asset.params;
    const bool blocks = isCompressedFormat(params.internalFormat);

    const uint8_t* level = asset.pixelData.data();
    for (uint32_t index = 0; index < params.mipLevels; ++index) {
        const uint64_t bytes = textureLevelBytes(params, index);
        const TextureInternalFormat format = params.internalFormat;
        if (blocks) texture.uploadCompressed(index, level, static_cast<uint32_t>(bytes));
        else        texture.upload(index, uploadLayoutOf(format), uploadTypeOf(format), level);

        level += bytes;
    }
}

void upload(Vkm::OpenGL::Texture& texture, const TextureAsset& asset) {
    if (uploadsByLevel(asset.params)) {
        uploadLevels(texture, asset);
        return;
    }
    const TextureInternalFormat format = asset.params.internalFormat;
    texture.upload(0, uploadLayoutOf(format), uploadTypeOf(format), asset.pixelData.data());
    if (buildsMipsAtUpload(asset.params)) texture.generateMipmaps();
}

} // namespace

GLImage::GLImage(const TextureAsset& texture) {
    if (texture.pixelData.empty()) return;
    const std::string name = texture.name().empty()
        ? ("texture_" + std::to_string(texture.version()))
        : texture.name();
    m_texture = Vkm::OpenGL::Texture(name, toGLShape(texture.params), toGLSampling(texture.params));
    upload(m_texture, texture);
    // Every channel of a one-channel map reads as its gray, as a gray color file would.
    if (channelsOf(texture.params.internalFormat) == 1) m_texture.setSwizzle({GL_RED, GL_RED, GL_RED, GL_ONE});
}

GLImage::GLImage(const FontAsset& font) {
    if (font.atlasPixels.empty()) return;
    // Only as many levels as the baker left a gutter for, or the smallest would blend neighboring glyphs.
    const Vkm::OpenGL::TextureShape shape = {
        GL_TEXTURE_2D,
        GL_R8,
        font.atlasWidth,
        font.atlasHeight,
        1,
        FontAsset::MIP_LEVELS
    };
    Vkm::OpenGL::Sampling trilinear;
    trilinear.minFilter = GL_LINEAR_MIPMAP_LINEAR;
    m_texture           = Vkm::OpenGL::Texture(font.name() + ":atlas", shape, trilinear);
    m_texture.upload(0, GL_RED, GL_UNSIGNED_BYTE, font.atlasPixels.data());
    m_texture.generateMipmaps();
}

} // namespace Vkm::Engine
