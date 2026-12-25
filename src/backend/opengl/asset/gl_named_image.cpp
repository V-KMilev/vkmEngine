#include "asset/gl_named_image.h"

#include <chrono>
#include <utility>

#include "vkm_opengl/texture/texture.h"

#include "asset/gl_texture_pages.h"
#include "asset/gl_upload_sizes.h"
#include "base/profiler.h"
#include "io/asset/asset_loader.h"
#include "vkm_platform/threading/thread_pool.h"

namespace Vkm::Engine {

void GLNamedImage::follow(const NamedImage& image) {
    if (image == m_image) return;
    m_image = image;
    m_texture.reset();
    m_read    = {};
    m_reading = {};
    if (image.name.empty()) return;
    // The worker is handed values alone: a read that nobody waits for any more runs on into a result nobody takes.
    std::packaged_task<TextureAsset()> reading([folder = image.folder, name = image.name, use = image.use] {
        PROFILE_SCOPE("Overlay/ReadImage");
        return readTexture(*folder, name, use);
    });
    m_reading = reading.get_future();
    Platform::addTask(std::move(reading));
}

std::optional<FrameJob::Piece> GLNamedImage::next(GLTexturePages& pages) {
    if (m_reading.valid() && m_reading.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        m_read = m_reading.get();
        if (!m_read.pixelData.empty()) m_texture.emplace(pages).begin(m_read);
    }
    if (m_read.pixelData.empty()) return std::nullopt;

    // The CPU's time alone: a region of the pages' stream bounds what a frame gives the GPU.
    const auto piece = [](Meter meter, uint64_t least) { return FrameJob::Piece{static_cast<uint8_t>(meter), least, false}; };
    if (GLAssetTexture::makesPage(pages, &*m_texture, m_read)) {
        return piece(Meter::Page, pages.pageBytes(GLTexturePages::kindOf(m_read.params)));
    }
    if (m_texture->builds())        return piece(Meter::Built, m_texture->least());
    if (!pages.fits(BAND_BYTES, 1)) return std::nullopt;
    return piece(Meter::Carried, m_texture->least());
}

uint64_t GLNamedImage::run(GLTexturePages& pages, uint64_t most) {
    if (GLAssetTexture::makesPage(pages, &*m_texture, m_read)) {
        const GLTexturePages::Kind kind = GLTexturePages::kindOf(m_read.params);
        const uint64_t bytes = pages.pageBytes(kind);
        pages.grow(kind);
        return bytes;
    }
    const uint64_t done = m_texture->put(m_read, most);
    if (m_texture->written()) m_read = {};
    return done;
}

glm::vec2 GLNamedImage::size() const {
    const Vkm::OpenGL::Texture& page = *place().page;
    return glm::vec2(page.width(), page.height());
}

} // namespace Vkm::Engine
