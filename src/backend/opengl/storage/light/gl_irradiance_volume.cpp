#include "storage/light/gl_irradiance_volume.h"

#include <utility>

#include "vkm_log/assert.h"
#include "vkm_opengl/shader/shader_base.h"
#include "vkm_opengl/texture/texture.h"

#include "convention/gl_bindings.h"
#include "system/render/data/irradiance_volume_data.h"

namespace Vkm::Engine {

GLIrradianceVolume::GLIrradianceVolume()  = default;
GLIrradianceVolume::~GLIrradianceVolume() = default;

void GLIrradianceVolume::resize(uint32_t x, uint32_t y, uint32_t z) {
    if (x == 0 || y == 0 || z == 0 || isSized(x, y, z)) return;

    for (int i = 0; i < SH_COEFFS; ++i) {
        // Linear, to blend between probes; clamped, so the box edge holds the border probe: the library's default sampling.
        m_sh[i] = std::make_unique<Vkm::OpenGL::Texture>(
            "irradiance_sh",
            Vkm::OpenGL::TextureShape{GL_TEXTURE_3D, GL_RGBA16F, x, y, z}
        );
    }

    // Contents are undefined until a bake fills every cell.
    m_ready = false;
}

bool GLIrradianceVolume::isSized(uint32_t x, uint32_t y, uint32_t z) const {
    return m_sh[0] && x == m_sh[0]->width() && y == m_sh[0]->height() && z == m_sh[0]->layers();
}

void GLIrradianceVolume::release() {
    for (auto& sh : m_sh) sh.reset();
    m_ready = false;
}

void GLIrradianceVolume::setBaked(const IrradianceVolumeData& box) {
    m_ready       = true;
    m_center      = box.center;
    m_halfExtents = box.halfExtents;
    ++m_bakeId;
}

IrradianceVolumeData GLIrradianceVolume::placed(const IrradianceVolumeData& asked) const {
    IrradianceVolumeData box = asked;
    box.center      = m_center;
    box.halfExtents = m_halfExtents;
    return box;
}

void GLIrradianceVolume::swapGrid(GLIrradianceVolume& other) {
    for (int i = 0; i < SH_COEFFS; ++i) std::swap(m_sh[i], other.m_sh[i]);
    ++m_lightId;
}

void GLIrradianceVolume::bindImage(int i, uint32_t unit, GLenum access) const {
    VKM_ASSERT(i >= 0 && i < SH_COEFFS, "SH coefficient %d of %d", i, SH_COEFFS);
    if (i >= 0 && i < SH_COEFFS && m_sh[i]) m_sh[i]->bindImage(unit, access);
}

void GLIrradianceVolume::bindSlot(int i, uint32_t slot) const {
    VKM_ASSERT(i >= 0 && i < SH_COEFFS, "SH coefficient %d of %d", i, SH_COEFFS);
    if (i >= 0 && i < SH_COEFFS && m_sh[i]) m_sh[i]->bindSlot(slot);
}

void GLIrradianceVolume::bindForShading(
    Vkm::OpenGL::ShaderBase& shader,
    const IrradianceVolumeData& box
) const {
    bindSlot(0, GLBindings::IrradianceVolumeSlots::SH0);
    bindSlot(1, GLBindings::IrradianceVolumeSlots::SH1);
    bindSlot(2, GLBindings::IrradianceVolumeSlots::SH2);
    bindSlot(3, GLBindings::IrradianceVolumeSlots::SH3);
    shader.setUniform1i("u_hasIrradianceVolume", 1);
    shader.setUniform3fv("u_ivMin", box.center - box.halfExtents);
    shader.setUniform3fv("u_ivSize", box.halfExtents * 2.0f);
    shader.setUniform1f("u_ivIntensity", box.intensity);
    shader.setUniform1f("u_ivBlend", box.blendDistance);
}

} // namespace Vkm::Engine
