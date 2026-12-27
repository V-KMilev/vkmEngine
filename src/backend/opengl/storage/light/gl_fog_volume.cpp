#include "storage/light/gl_fog_volume.h"

#include <utility>

#include "vkm_opengl/texture/texture.h"

#include "asset/gl_spent_textures.h"

namespace Vkm::Engine {

namespace {
std::unique_ptr<Vkm::OpenGL::Texture> makeVolume(const char* name) {
    // Filtered and clamped: the library's default sampling.
    return std::make_unique<Vkm::OpenGL::Texture>(
        name,
        Vkm::OpenGL::TextureShape{GL_TEXTURE_3D, GL_RGBA16F, GLFogVolume::ACROSS, GLFogVolume::DOWN, 2 * GLFogVolume::SLICES}
    );
}
} // namespace

GLFogVolume::GLFogVolume()  = default;
GLFogVolume::~GLFogVolume() = default;

void GLFogVolume::make() {
    if (m_scatter) return;
    m_scatter    = makeVolume("fog_scatter");
    m_integrated = makeVolume("fog_integrated");
}

void GLFogVolume::release(GLSpentTextures& spent) {
    spent.retire(m_scatter);
    spent.retire(m_integrated);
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
