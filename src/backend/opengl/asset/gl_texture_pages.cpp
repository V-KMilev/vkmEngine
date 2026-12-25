#include "asset/gl_texture_pages.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

#include "vkm_log/assert.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"

#include "asset/gl_texture_conversion.h"
#include "asset/gl_upload_sizes.h"
#include "convention/gl_bindings.h"
#include "resource/asset/texture_asset.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t WORD = 0;  ///< What is written to have the driver make what a first write makes.

constexpr uint64_t WIDEST_TEXEL_BYTES = 16;  ///< The widest texel of any format: four 32-bit channels.

static_assert(MAX_TEXTURE_EDGE * WIDEST_TEXEL_BYTES <= BAND_BYTES, "a row of the widest texture fits a band, so no write grows the stream");

} // namespace

void GLTexturePlace::bind(uint32_t unit) const {
    if (page) page->bindSlot(unit);
    else      Vkm::OpenGL::Texture().bindSlot(unit);
}

GLTexturePages::Kind GLTexturePages::kindOf(const TextureParams& params) {
    return {
        params.internalFormat,
        params.width,
        params.height,
        toGLShape(params).levels,
        params.wrapS,
        params.wrapT,
        params.filterOverride
    };
}

uint32_t GLTexturePages::mostLayers(const Kind& kind) {
    const uint64_t fit = PAGE_BYTES / std::max<uint64_t>(layerBytes(kind), 1);
    return static_cast<uint32_t>(std::clamp<uint64_t>(fit, 1, MOST_LAYERS));
}

uint64_t GLTexturePages::layerBytes(const Kind& kind) {
    // At what the GPU holds: three channels as four (toGLenum).
    TextureParams params;
    params.width          = kind.width;
    params.height         = kind.height;
    params.internalFormat = channelsOf(kind.format) == 3 ? (isSrgbFormat(kind.format) ? TextureInternalFormat::SRGBA8 : TextureInternalFormat::RGBA8) : kind.format;
    params.mipLevels      = kind.levels;
    uint64_t bytes = 0;
    for (uint32_t level = 0; level < kind.levels; ++level) bytes += textureLevelBytes(params, level);
    return bytes;
}

GLTexturePages::GLTexturePages(float anisotropy, Vkm::OpenGL::Shader& levels)
    : m_anisotropy(anisotropy)
    , m_levels(levels)
    , m_target("texture_page_level")
    , m_stream(REGION_BANDS * BAND_BYTES)
{
    // The stream is made at its first write: here, not in a frame.
    m_stream.write(&WORD, sizeof(WORD));
}

GLTexturePages::~GLTexturePages() = default;

GLTexturePlace GLTexturePages::allocate(const Kind& kind) {
    const auto room = [&](const std::unique_ptr<Page>& page) { return page->kind == kind && !page->free.empty(); };
    const auto found = std::find_if(m_pages.begin(), m_pages.end(), room);
    Page& page = found != m_pages.end() ? **found : makePage(kind);
    const uint32_t layer = page.free.back();
    page.free.pop_back();
    noteCrowded(kind);
    return {&page.texture, layer};
}

void GLTexturePages::release(const GLTexturePlace& place) {
    if (pageOf(place) == m_pages.end()) return;
    m_retired.push_back({place});
}

void GLTexturePages::endFrame() {
    m_stream.endFrame();
    for (Retired& retired : m_retired) {
        if (--retired.framesLeft == 0) giveBack(retired.place);
    }
    const auto freed = [](const Retired& retired) { return retired.framesLeft == 0; };
    m_retired.erase(std::remove_if(m_retired.begin(), m_retired.end(), freed), m_retired.end());
}

bool GLTexturePages::fits(uint64_t bytes, uint32_t writes) const {
    return m_stream.fits(Vkm::OpenGL::StreamRing::roomFor(bytes, writes));
}

void GLTexturePages::giveBack(const GLTexturePlace& place) {
    const auto found = pageOf(place);
    if (found == m_pages.end()) return;
    (*found)->free.push_back(place.layer);
    const Kind kind = (*found)->kind;
    const auto alike = [&](const std::unique_ptr<Page>& page) { return page->kind == kind; };
    const auto holds = [&](const std::unique_ptr<Page>& page) { return alike(page) && !page->isEmpty(); };
    if (std::none_of(m_pages.begin(), m_pages.end(), holds)) {
        // Nothing else lets go of a page made ahead that no texture entered.
        m_pages.erase(std::remove_if(m_pages.begin(), m_pages.end(), alike), m_pages.end());
    } else if ((*found)->isEmpty() && !crowdedWithout(kind, found->get())) {
        m_pages.erase(found);
    }
    noteCrowded(kind);
}

bool GLTexturePages::grows(const Kind& kind) const {
    const auto room = [&](const std::unique_ptr<Page>& page) { return page->kind == kind && !page->free.empty(); };
    return std::none_of(m_pages.begin(), m_pages.end(), room);
}

std::optional<GLTexturePages::Kind> GLTexturePages::crowded() const {
    if (m_crowded.empty()) return std::nullopt;
    return m_crowded.front();
}

uint64_t GLTexturePages::pageBytes(const Kind& kind) const {
    return uint64_t{std::clamp(layersOf(kind), 1u, mostLayers(kind))} * layerBytes(kind);
}

void GLTexturePages::grow(const Kind& kind) {
    makePage(kind);
    noteCrowded(kind);
}

void GLTexturePages::write(
    const GLTexturePlace& place,
    const Vkm::OpenGL::TextureRegion& region,
    const uint8_t* pixels,
    uint32_t width
) {
    const auto page = pageOf(place);
    if (page == m_pages.end()) return;
    const TextureInternalFormat format = (*page)->kind.format;
    const uint32_t height = rowHeightOf(format);
    const uint64_t row   = rowBytesOf(format, region.size.x);
    const uint64_t pitch = rowBytesOf(format, width);
    const uint32_t most = static_cast<uint32_t>(std::max<uint64_t>(BAND_BYTES / row, 1)) * height;
    for (uint32_t y = 0; y < region.size.y; y += most) {
        Vkm::OpenGL::TextureRegion band = region;
        band.layer = place.layer;
        band.offset.y += y;
        band.size.y = std::min(most, region.size.y - y);
        const uint64_t rows = (band.size.y + height - 1) / height;
        const uint8_t* from = pixels + y / height * pitch;
        if (pitch != row) {
            // What the rectangle holds alone is carried, not the rest of the rows it lies in.
            m_packed.resize(rows * row);
            for (uint64_t r = 0; r < rows; ++r) std::copy_n(from + r * pitch, row, m_packed.data() + r * row);
            from = m_packed.data();
        }
        const Vkm::OpenGL::BufferSpan held = stream(from, static_cast<uint32_t>(rows * row));
        if (isCompressedFormat(format)) (*page)->texture.uploadCompressedRegion(band, held);
        else                            (*page)->texture.uploadRegion(band, uploadLayoutOf(format), uploadTypeOf(format), held, band.size.x);
    }
}

Vkm::OpenGL::BufferSpan GLTexturePages::stream(const uint8_t* pixels, uint32_t bytes) {
    if (!m_stream.fits(bytes)) m_stream.endFrame();
    return m_stream.write(pixels, bytes);
}

void GLTexturePages::build(const GLTexturePlace& place, Vkm::OpenGL::TextureRegion region) {
    const auto page = pageOf(place);
    if (page == m_pages.end()) return;
    VKM_ASSERT(region.level > 0, "a page's level 0 is written, not built");
    // The level above alone, so the draw reads no level it writes; decoded where it holds sRGB.
    (*page)->levels[region.level - 1].bindSlot(GLBindings::PageTextureSlots::LEVEL_SOURCE);
    m_levels.bind();
    m_levels.setUniform1i("u_layer", static_cast<int32_t>(place.layer));
    m_levels.setUniform1i("u_srgb", isSrgbFormat((*page)->kind.format) ? 1 : 0);
    m_target.attachLayer(GL_COLOR_ATTACHMENT0, (*page)->texture, region.level, place.layer);
    m_target.bind();
    Vkm::OpenGL::setDefaultState(GL_ALWAYS, GL_BACK);
    Vkm::OpenGL::setViewport(0, 0, (*page)->texture.width(region.level), (*page)->texture.height(region.level));
    Vkm::OpenGL::setScissorTest(true);
    Vkm::OpenGL::setScissor(
        static_cast<int32_t>(region.offset.x),
        static_cast<int32_t>(region.offset.y),
        region.size.x,
        region.size.y
    );
    m_triangle.draw();
    Vkm::OpenGL::setScissorTest(false);
}

void GLTexturePages::setAnisotropy(float anisotropy) {
    m_anisotropy = anisotropy;
    for (const std::unique_ptr<Page>& page : m_pages) page->texture.setSampling(samplingOf(page->kind, anisotropy));
}

uint32_t GLTexturePages::layersOf(const Kind& kind) const {
    uint32_t layers = 0;
    for (const std::unique_ptr<Page>& page : m_pages) {
        if (page->kind == kind) layers += page->texture.layers();
    }
    return layers;
}

Vkm::OpenGL::Sampling GLTexturePages::samplingOf(const Kind& kind, float anisotropy) {
    const GLTextureFilter filter = resolveTextureFilter(kind.filter, kind.levels > 1, anisotropyFor(isSrgbFormat(kind.format), anisotropy));
    Vkm::OpenGL::Sampling sampling;
    sampling.wrapS         = toGLWrap(kind.wrapS);
    sampling.wrapT         = toGLWrap(kind.wrapT);
    sampling.minFilter     = filter.min;
    sampling.magFilter     = filter.mag;
    sampling.maxAnisotropy = filter.anisotropy;
    return sampling;
}

GLTexturePages::Page& GLTexturePages::makePage(const Kind& kind) {
    // As many layers as the kind holds already, so its layers double and none moves.
    const uint32_t layers = std::clamp(layersOf(kind), 1u, mostLayers(kind));
    const Vkm::OpenGL::TextureShape shape = {
        GL_TEXTURE_2D_ARRAY,
        toGLenum(kind.format),
        kind.width,
        kind.height,
        layers,
        kind.levels
    };
    auto page = std::make_unique<Page>(Page{
        kind,
        Vkm::OpenGL::Texture("texture_page", shape, samplingOf(kind, m_anisotropy)),
        {},
        {}
    });
    // Every channel of a one-channel map reads as its gray, as a gray color file would.
    if (channelsOf(kind.format) == 1) page->texture.setSwizzle({GL_RED, GL_RED, GL_RED, GL_ONE});
    // Drawn into once while empty: the driver lays a texture out again at its first draw, at no cost only while it is empty (docs/render/gpu-memory.md, "Textures").
    if (!isCompressedFormat(kind.format)) {
        Vkm::OpenGL::setDefaultState(GL_ALWAYS, GL_BACK);
        m_target.attachLayer(GL_COLOR_ATTACHMENT0, page->texture, 0, 0);
        m_target.clearColor(0, glm::vec4(0.0f));
        for (uint32_t level = 0; level + 1 < kind.levels; ++level) {
            page->levels.emplace_back("texture_page_level", page->texture, shape.format, level, 1);
        }
    }
    for (uint32_t layer = layers; layer-- > 0;) page->free.push_back(layer);
    m_pages.push_back(std::move(page));
    return *m_pages.back();
}

bool GLTexturePages::crowdedWithout(const Kind& kind, const Page* without) const {
    if (mostLayers(kind) == 1) return false;
    uint64_t layers = 0;
    uint64_t taken  = 0;
    for (const std::unique_ptr<Page>& page : m_pages) {
        if (page->kind != kind || page.get() == without) continue;
        layers += page->texture.layers();
        taken  += page->texture.layers() - page->free.size();
    }
    // A kind of one layer grows only for what takes its next, as most kinds hold one texture.
    return layers > 1 && pastFillMark(taken, layers);
}

void GLTexturePages::noteCrowded(const Kind& kind) {
    const auto listed  = std::find(m_crowded.begin(), m_crowded.end(), kind);
    const bool crowded = crowdedWithout(kind, nullptr);
    if (crowded && listed == m_crowded.end()) m_crowded.push_back(kind);
    if (!crowded && listed != m_crowded.end()) m_crowded.erase(listed);
}

std::vector<std::unique_ptr<GLTexturePages::Page>>::iterator GLTexturePages::pageOf(const GLTexturePlace& place) {
    const auto holds = [&](const std::unique_ptr<Page>& page) { return &page->texture == place.page; };
    const auto found = std::find_if(m_pages.begin(), m_pages.end(), holds);
    VKM_GUARD(found != m_pages.end(), "texture page %p is none of these pages'", static_cast<const void*>(place.page));
    return found;
}

} // namespace Vkm::Engine
