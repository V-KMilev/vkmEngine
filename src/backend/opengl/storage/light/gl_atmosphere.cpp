#include "storage/light/gl_atmosphere.h"

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/shader/shader_base.h"
#include "vkm_opengl/target/frame_buffer.h"
#include "vkm_opengl/texture/texture.h"

namespace Vkm::Engine {

GLAtmosphere::GLAtmosphere()  = default;
GLAtmosphere::~GLAtmosphere() = default;

void GLAtmosphere::setExtinction(Vkm::OpenGL::ShaderBase& shader, const Atmosphere::Coefficients& air) {
    shader.setUniform3fv("u_rayleighScattering", air.rayleighScattering);
    shader.setUniform3fv("u_mieExtinction",      air.mieExtinction);
}

void GLAtmosphere::setAir(Vkm::OpenGL::ShaderBase& shader, const Atmosphere::Coefficients& air) {
    setExtinction(shader, air);
    shader.setUniform3fv("u_mieScattering", air.mieScattering);
}

void GLAtmosphere::setSky(Vkm::OpenGL::ShaderBase& shader, const SkyParams& sky, float intensity) {
    setAir(shader, sky.air);
    shader.setUniform3fv("u_sunIlluminance", sky.sunIlluminance * intensity);
    shader.setUniform4fv("u_closedSky", glm::vec4(glm::vec3(sky.closed) * intensity, sky.closed.w));
}

void GLAtmosphere::createAir() {
    if (m_transmittance) return;
    m_fbo = std::make_unique<Vkm::OpenGL::FrameBuffer>("atmosphere.fbo");
    // RGBA16F, as GL makes RGB16F color-renderable only optionally.
    m_transmittance = std::make_unique<Vkm::OpenGL::Texture>(
        "sky_transmittance_lut",
        Vkm::OpenGL::TextureShape{GL_TEXTURE_2D, GL_RGBA16F, TRANSMITTANCE_WIDTH, TRANSMITTANCE_HEIGHT}
    );
    m_multiScattering = std::make_unique<Vkm::OpenGL::Texture>(
        "sky_multiscattering_lut",
        Vkm::OpenGL::TextureShape{GL_TEXTURE_2D, GL_RGBA16F, MULTISCATTERING_SIZE, MULTISCATTERING_SIZE}
    );
}

void GLAtmosphere::createView() {
    if (m_skyView) return;
    m_skyView = std::make_unique<Vkm::OpenGL::Texture>(
        "sky_view_lut",
        Vkm::OpenGL::TextureShape{GL_TEXTURE_2D, GL_RGBA16F, SKY_VIEW_WIDTH, SKY_VIEW_HEIGHT}
    );
    const uint32_t side = AERIAL_PERSPECTIVE_SIZE;
    m_aerialPerspective = std::make_unique<Vkm::OpenGL::Texture>(
        "sky_aerial_perspective",
        Vkm::OpenGL::TextureShape{GL_TEXTURE_3D, GL_RGBA16F, side, side, side}
    );
}

void GLAtmosphere::bindFbo() const {
    if (m_fbo) m_fbo->bind();
}

void GLAtmosphere::attachTransmittance() const {
    m_fbo->attach(GL_COLOR_ATTACHMENT0, *m_transmittance);
    Vkm::OpenGL::setViewport(0, 0, TRANSMITTANCE_WIDTH, TRANSMITTANCE_HEIGHT);
}

void GLAtmosphere::attachMultiScattering() const {
    m_fbo->attach(GL_COLOR_ATTACHMENT0, *m_multiScattering);
    Vkm::OpenGL::setViewport(0, 0, MULTISCATTERING_SIZE, MULTISCATTERING_SIZE);
}

void GLAtmosphere::bindTransmittance(uint32_t slot) const {
    if (m_transmittance) m_transmittance->bindSlot(slot);
}

void GLAtmosphere::bindMultiScattering(uint32_t slot) const {
    if (m_multiScattering) m_multiScattering->bindSlot(slot);
}

void GLAtmosphere::bindSkyView(uint32_t slot) const {
    if (m_skyView) m_skyView->bindSlot(slot);
}

void GLAtmosphere::bindAerialPerspective(uint32_t slot) const {
    if (m_aerialPerspective) m_aerialPerspective->bindSlot(slot);
}

void GLAtmosphere::bindSkyViewImage(uint32_t unit, GLenum access) const {
    if (m_skyView) m_skyView->bindImage(unit, access, 0);
}

void GLAtmosphere::bindAerialPerspectiveImage(uint32_t unit, GLenum access) const {
    if (m_aerialPerspective) m_aerialPerspective->bindImage(unit, access);
}

} // namespace Vkm::Engine
