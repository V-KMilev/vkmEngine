#include "storage/gl_decal_layers.h"

#include <utility>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"

#include "asset/gl_spent_textures.h"

namespace Vkm::Engine {

namespace {

struct LayerSpec {
    GLenum      format;
    const char* name;
};

// A normal's sum is signed; the surface's values lie in 0..1, where a byte holds them.
constexpr LayerSpec SPECS[] = {
    {GL_RGBA16F, "decal_layers.albedo"},
    {GL_RGBA16F, "decal_layers.normal"},
    {GL_RGBA8,   "decal_layers.surface"},
};  ///< In image-unit and draw-buffer order, as decals.glsl reads them.

} // namespace

GLDecalLayers::GLDecalLayers()  = default;
GLDecalLayers::~GLDecalLayers() = default;

void GLDecalLayers::resize(uint32_t width, uint32_t height) {
    if (width == m_width && height == m_height) return;
    m_width  = width;
    m_height = height;
    Vkm::OpenGL::Sampling nearest;
    nearest.minFilter = GL_NEAREST;
    nearest.magFilter = GL_NEAREST;
    for (size_t i = 0; i < LAYERS; ++i) {
        m_layers[i] = Vkm::OpenGL::Texture(SPECS[i].name, {GL_TEXTURE_2D, SPECS[i].format, width, height}, nearest);
        m_fbo.attach(GL_COLOR_ATTACHMENT0 + static_cast<GLenum>(i), m_layers[i]);
    }
}

void GLDecalLayers::release(GLSpentTextures& spent) {
    for (Vkm::OpenGL::Texture& layer : m_layers) spent.add(std::move(layer));
    m_width  = 0;
    m_height = 0;
}

void GLDecalLayers::bindForLaying() {
    const GLenum buffers[LAYERS] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2};
    m_fbo.bind();
    m_fbo.setDrawBuffers(buffers, LAYERS);
    Vkm::OpenGL::setViewport(0, 0, static_cast<int32_t>(m_width), static_cast<int32_t>(m_height));
    for (uint32_t i = 0; i < LAYERS; ++i) m_fbo.clearColor(i, glm::vec4(0.0f));
}

void GLDecalLayers::bindImages() const {
    for (size_t i = 0; i < LAYERS; ++i) m_layers[i].bindImage(static_cast<uint32_t>(i), GL_READ_ONLY);
}

} // namespace Vkm::Engine
