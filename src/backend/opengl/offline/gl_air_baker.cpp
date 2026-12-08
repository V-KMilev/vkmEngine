#include "offline/gl_air_baker.h"

#include "vkm_opengl/core/context.h"

#include "convention/gl_bindings.h"

namespace Vkm::Engine {

GLAirBaker::GLAirBaker()
    : m_transmittance("offline/atmosphere/transmittance")
    , m_multiScattering("offline/atmosphere/multiscatter") {}

GLAirBaker::~GLAirBaker() = default;

void GLAirBaker::bake(GLAtmosphere& atmosphere, const Atmosphere::Coefficients& air) {
    atmosphere.createAir();
    Vkm::OpenGL::setDepthTest(false);
    Vkm::OpenGL::setFaceCulling(false);
    Vkm::OpenGL::setBlending(false);

    atmosphere.bindFbo();
    m_transmittance.bind();
    GLAtmosphere::setExtinction(m_transmittance, air);
    atmosphere.attachTransmittance();
    m_lutTri.draw();

    m_multiScattering.bind();
    GLAtmosphere::setAir(m_multiScattering, air);
    atmosphere.bindTransmittance(GLBindings::BakeTextureSlots::TRANSMITTANCE);
    atmosphere.attachMultiScattering();
    m_lutTri.draw();
}

} // namespace Vkm::Engine
