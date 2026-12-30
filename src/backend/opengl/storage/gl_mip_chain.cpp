#include "storage/gl_mip_chain.h"

#include <utility>

#include "vkm_opengl/shader/compute_shader.h"

#include "convention/gl_bindings.h"
#include "convention/gl_mip_levels.h"

namespace Vkm::Engine {

GLMipChain::GLMipChain(std::string label, GLenum format, GLenum filter, uint32_t shortest)
    : m_label(std::move(label))
    , m_format(format)
    , m_filter(filter)
    , m_shortest(shortest) {}

GLMipChain::~GLMipChain() = default;

bool GLMipChain::resize(uint32_t width, uint32_t height) {
    if (m_texture.id() != 0 && width == m_texture.width(0) && height == m_texture.height(0)) return false;

    const bool nearest    = m_filter == GL_NEAREST_MIPMAP_NEAREST || m_filter == GL_NEAREST_MIPMAP_LINEAR;
    const uint32_t levels = mipLevelsDownTo(width, height, m_shortest);
    Vkm::OpenGL::Sampling sampling;
    sampling.minFilter = m_filter;
    sampling.magFilter = nearest ? GL_NEAREST : GL_LINEAR;
    m_texture = Vkm::OpenGL::Texture(m_label, {GL_TEXTURE_2D, m_format, width, height, 1, levels}, sampling);

    sampling.minFilter = sampling.magFilter;
    m_levels.clear();
    for (uint32_t mip = 0; mip < levels; ++mip) {
        m_levels.emplace_back(m_label + "_level", m_texture, m_format, mip, 1, sampling);
    }
    return true;
}

void GLMipChain::release() {
    m_levels.clear();
    m_texture = Vkm::OpenGL::Texture();
}

void GLMipChain::dispatch(const Vkm::OpenGL::ComputeShader& shader, uint32_t mip, GLenum access) const {
    namespace Groups = GLBindings::ComputeGroups;
    m_texture.bindImage(0, access, mip);
    shader.dispatch(
        Groups::covering(m_texture.width(mip),  Groups::IMAGE),
        Groups::covering(m_texture.height(mip), Groups::IMAGE)
    );
}

} // namespace Vkm::Engine
