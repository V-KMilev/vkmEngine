#include "asset/gl_asset_texture.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "vkm_opengl/core/gl.h"

#include "asset/gl_texture_conversion.h"
#include "asset/gl_upload_id.h"
#include "asset/gl_upload_sizes.h"

#include "resource/asset/texture_asset.h"
#include "resource/resource.h"

namespace Vkm::Engine {

namespace {

uint64_t levelOffset(const TextureParams& params, uint32_t level) {
    uint64_t offset = 0;
    for (uint32_t above = 0; above < level; ++above) offset += textureLevelBytes(params, above);
    return offset;
}

uint32_t rowsOf(const TextureParams& params, uint32_t level) {
    const uint32_t height = rowHeightOf(params.internalFormat);
    return (mipExtent(params.height, level) + height - 1) / height;
}

uint64_t rowBytes(const TextureParams& params, uint32_t level) {
    return rowBytesOf(params.internalFormat, mipExtent(params.width, level));
}

// A row counts as written: its bytes where carried, its texels where built.
uint64_t rowUnits(const TextureParams& params, uint32_t level) {
    if (level < params.mipLevels) return rowBytes(params, level);
    return uint64_t{mipExtent(params.width, level)} * rowHeightOf(params.internalFormat);
}

// Texel i is made from 2i and 2i + 1 of the level above, and across an odd side from 2i + 2 (shaders/opengl/offline/page_level).
std::pair<int64_t, int64_t> madeFrom(int64_t first, int64_t last, int64_t extent, int64_t above) {
    const int64_t from = above % 2 == 0 ? first / 2 : (first + 1) / 2 - 1;
    return {std::max<int64_t>(from, 0), std::min<int64_t>(last / 2, extent - 1)};
}

std::vector<Vkm::OpenGL::TextureRegion> rectanglesOf(const TextureParams& params, uint32_t levels, const GridRegion& region) {
    std::vector<Vkm::OpenGL::TextureRegion> rectangles;
    if (region.empty()) return rectangles;
    const auto lastOf = [](uint32_t extent) { return static_cast<int64_t>(extent) - 1; };
    std::pair<int64_t, int64_t> across = {std::clamp<int64_t>(region.i0, 0, lastOf(params.width)), std::clamp<int64_t>(region.i1, 0, lastOf(params.width))};
    std::pair<int64_t, int64_t> down   = {std::clamp<int64_t>(region.j0, 0, lastOf(params.height)), std::clamp<int64_t>(region.j1, 0, lastOf(params.height))};
    for (uint32_t level = 0; level < levels; ++level) {
        if (level > 0) {
            across = madeFrom(across.first, across.second, mipExtent(params.width, level), mipExtent(params.width, level - 1));
            down   = madeFrom(down.first, down.second, mipExtent(params.height, level), mipExtent(params.height, level - 1));
        }
        Vkm::OpenGL::TextureRegion rectangle;
        rectangle.level  = level;
        rectangle.offset = {static_cast<uint32_t>(across.first), static_cast<uint32_t>(down.first)};
        rectangle.size   = {static_cast<uint32_t>(across.second - across.first + 1), static_cast<uint32_t>(down.second - down.first + 1)};
        rectangles.push_back(rectangle);
    }
    return rectangles;
}

} // namespace

uint64_t GLAssetTexture::carriedBytes(const TextureAsset& texture, const GridRegion& region) {
    const std::vector<Vkm::OpenGL::TextureRegion> rectangles = rectanglesOf(texture.params, 1, region);
    if (rectangles.empty()) return 0;
    const Vkm::OpenGL::TextureRegion& first = rectangles.front();
    return uint64_t{first.size.x} * first.size.y * textureUnitBytes(texture.params);
}

uint64_t GLAssetTexture::leastOf(const TextureAsset& texture) {
    return rowUnits(texture.params, 0);
}

bool GLAssetTexture::makesPage(
    const GLTexturePages& pages,
    const GLAssetTexture* copy,
    const TextureAsset& texture
) {
    const GLTexturePages::Kind kind = GLTexturePages::kindOf(texture.params);
    return !(copy && copy->placedAs(kind)) && pages.grows(kind);
}

GLAssetTexture::GLAssetTexture(GLTexturePages& pages) : m_pages(pages) {}

GLAssetTexture::GLAssetTexture(GLTexturePages& pages, const TextureAsset& texture) : m_pages(pages) {
    update(texture);
}

GLAssetTexture::~GLAssetTexture() {
    if (m_place.page) m_pages.release(m_place);
}

void GLAssetTexture::update(const TextureAsset& texture) {
    if (texture.pixelData.empty()) return;
    begin(texture);
    while (!written()) put(texture, UINT64_MAX);
}

bool GLAssetTexture::canWriteRegion(const TextureAsset& texture) const {
    const TextureParams& params = texture.params;
    return written() && placedAs(GLTexturePages::kindOf(params)) && params.mipLevels == 1 && !isCompressedFormat(params.internalFormat)
        && !texture.pixelData.empty();
}

void GLAssetTexture::update(const TextureAsset& texture, const GridRegion& region) {
    const TextureParams& params = texture.params;
    const std::vector<Vkm::OpenGL::TextureRegion> rectangles = rectanglesOf(params, kind().levels, region);
    if (rectangles.empty()) return;
    const Vkm::OpenGL::TextureRegion& first = rectangles.front();
    const uint64_t pitch  = rowBytes(params, 0);
    const uint8_t* corner = texture.pixelData.data() + first.offset.y * pitch + first.offset.x * textureUnitBytes(params);
    m_pages.write(m_place, first, corner, params.width);
    for (size_t level = 1; level < rectangles.size(); ++level) m_pages.build(m_place, rectangles[level]);
    m_uploadId = newUploadId();
}

void GLAssetTexture::begin(const TextureAsset& texture) {
    if (m_place.page && !placedAs(GLTexturePages::kindOf(texture.params))) {
        m_pages.release(m_place);
        m_place = {};
    }
    m_params = texture.params;
    m_next   = {};
}

uint64_t GLAssetTexture::least() const {
    return written() ? 0 : rowUnits(m_params, m_next.level);
}

uint64_t GLAssetTexture::put(const TextureAsset& texture, uint64_t most) {
    if (written()) return 0;
    if (!m_place.page) m_place = m_pages.allocate(kind());
    const uint32_t level  = m_next.level;
    const uint32_t height = rowHeightOf(m_params.internalFormat);
    const uint64_t units  = rowUnits(m_params, level);
    const uint64_t band   = std::max<uint64_t>(BAND_BYTES / rowBytes(m_params, level), 1);
    const uint64_t left   = rowsOf(m_params, level) - m_next.row;
    const auto     rows   = static_cast<uint32_t>(std::min({std::max<uint64_t>(most / units, 1), band, left}));
    Vkm::OpenGL::TextureRegion rectangle;
    rectangle.level  = level;
    rectangle.offset = {0, m_next.row * height};
    rectangle.size   = {mipExtent(m_params.width, level), std::min(rows * height, mipExtent(m_params.height, level) - rectangle.offset.y)};
    if (builds()) m_pages.build(m_place, rectangle);
    else          m_pages.write(m_place, rectangle, texture.pixelData.data() + levelOffset(m_params, level) + m_next.row * rowBytes(m_params, level), rectangle.size.x);
    m_next.row += rows;
    if (m_next.row == rowsOf(m_params, level)) m_next = {level + 1, 0};
    if (written()) m_uploadId = newUploadId();
    return rows * units;
}

} // namespace Vkm::Engine
