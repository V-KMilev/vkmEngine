#include "storage/light/gl_ibl.h"

#include <utility>

#include "vkm_opengl/core/context.h"

#include "asset/gl_spent_textures.h"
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

} // namespace Vkm::Engine
