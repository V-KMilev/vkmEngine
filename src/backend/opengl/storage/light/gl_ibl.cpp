#include "storage/light/gl_ibl.h"

#include <utility>

#include "vkm_opengl/core/context.h"

#include "asset/gl_spent_textures.h"
#include "convention/gl_bindings.h"
#include "io/asset/engine_assets.h"

namespace Vkm::Engine {

GLIBL::GLIBL() : m_brdf(readEngineImage(EngineImages::BRDF_TABLE)) {}

GLIBL::~GLIBL() = default;

Vkm::OpenGL::Sampling GLIBL::cubeSampling(uint32_t mips) {
    Vkm::OpenGL::Sampling sampling;
    sampling.minFilter = mips > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR;
    return sampling;
}

void GLIBL::makeBack() {
    Cubes& set = back();
    if (set.env.id() != 0) return;

    // RGBA16F: rendered into, and RGB16F is color-renderable only optionally. Not R11F_G11F_B10F: a sky gradient bands at 6-bit mantissas.
    set.env        = Vkm::OpenGL::Texture(
        "ibl_env",
        {GL_TEXTURE_CUBE_MAP, GL_RGBA16F, ENV_SIZE, ENV_SIZE, 1, ENV_MIPS},
        GLIBL::cubeSampling(ENV_MIPS)
    );
    set.irradiance = Vkm::OpenGL::Texture(
        "ibl_irradiance",
        {GL_TEXTURE_CUBE_MAP, GL_RGBA16F, IRRADIANCE_SIZE, IRRADIANCE_SIZE, 1, 1},
        GLIBL::cubeSampling(1)
    );
    set.prefilter  = Vkm::OpenGL::Texture(
        "ibl_prefilter",
        {GL_TEXTURE_CUBE_MAP, GL_RGBA16F, PREFILTER_SIZE, PREFILTER_SIZE, 1, PREFILTER_MIPS},
        GLIBL::cubeSampling(PREFILTER_MIPS)
    );
}

void GLIBL::releaseBack(GLSpentTextures& spent) {
    spend(std::exchange(back(), {}), spent);
}

void GLIBL::fade(float share) {
    m_fade.setUniform1f("u_share", share);
    fadeMip(front().irradiance, back().irradiance, 0);
    for (int mip = 0; mip < PREFILTER_MIPS; ++mip) fadeMip(front().prefilter, back().prefilter, mip);
    Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT | GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_FRAMEBUFFER_BARRIER_BIT);
}

void GLIBL::warm() {
    const Vkm::OpenGL::Texture texel("ibl_warm_fade", {GL_TEXTURE_CUBE_MAP, GL_RGBA16F, 1, 1, 1, 1});
    fadeMip(texel, texel, 0);
}

void GLIBL::release(GLSpentTextures& spent) {
    spend(std::exchange(m_cubes[0], {}), spent);
    spend(std::exchange(m_cubes[1], {}), spent);
    m_ready = false;
}

void GLIBL::spend(Cubes && cubes, GLSpentTextures& spent) {
    spent.add(std::move(cubes.env));
    spent.add(std::move(cubes.irradiance));
    spent.add(std::move(cubes.prefilter));
}

void GLIBL::attachFace(const Vkm::OpenGL::Texture& cube, int face, int mip, int size) {
    m_captureFbo.attachLayer(GL_COLOR_ATTACHMENT0, cube, mip, face);
    Vkm::OpenGL::setViewport(0, 0, size, size);
}

void GLIBL::fadeMip(const Vkm::OpenGL::Texture& shown, const Vkm::OpenGL::Texture& next, int mip) const {
    namespace Groups = GLBindings::ComputeGroups;
    constexpr uint32_t FACES = 6;
    const uint32_t groups = Groups::covering(shown.width(mip), Groups::IMAGE);
    shown.bindImage(0, GL_READ_WRITE, mip);
    next.bindImage(1, GL_READ_ONLY, mip);
    m_fade.dispatch(groups, groups, FACES);
}

} // namespace Vkm::Engine
