#include "storage/light/gl_fog_volume.h"

#include <utility>

#include "vkm_opengl/texture/texture.h"

#include "asset/gl_spent_textures.h"

namespace Vkm::Engine {

namespace {
std::unique_ptr<Vkm::OpenGL::Texture> makeVolume(const char* name, uint32_t x, uint32_t y, uint32_t z) {
    // Filtered and clamped: the library's default sampling.
    return std::make_unique<Vkm::OpenGL::Texture>(
        name,
        Vkm::OpenGL::TextureShape{GL_TEXTURE_3D, GL_RGBA16F, x, y, z}
    );
}
} // namespace

GLFogVolume::GLFogVolume()  = default;
GLFogVolume::~GLFogVolume() = default;

void GLFogVolume::resize(uint32_t x, uint32_t y, uint32_t z) {
    if (m_scatter && x == m_scatter->width() && y == m_scatter->height()
        && z == m_scatter->layers()) return;
    m_scatter    = makeVolume("fog_scatter", x, y, z);
    m_integrated = makeVolume("fog_integrated", x, y, z);
}

void GLFogVolume::release(GLSpentTextures& spent) {
    for (std::unique_ptr<Vkm::OpenGL::Texture>* texture : {&m_scatter, &m_integrated}) {
        if (*texture) spent.add(std::move(**texture));
        texture->reset();
    }
}

void GLFogVolume::bindScatterImage(uint32_t unit, GLenum access) const {
    if (m_scatter) m_scatter->bindImage(unit, access);
}

void GLFogVolume::bindIntegratedImage(uint32_t unit, GLenum access) const {
    if (m_integrated) m_integrated->bindImage(unit, access);
}

void GLFogVolume::bindIntegratedSlot(uint32_t slot) const {
    if (m_integrated) m_integrated->bindSlot(slot);
}

} // namespace Vkm::Engine
