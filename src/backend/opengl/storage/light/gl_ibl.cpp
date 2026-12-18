#define VKM_LOG_CATEGORY "BACKEND::GL"

#include "storage/light/gl_ibl.h"

#include "vkm_log/logger.h"
#include "vkm_opengl/core/context.h"

#include "io/asset/engine_images.h"

namespace Vkm::Engine {

GLIBL::GLIBL() : m_brdf(readEngineImage(EngineImages::BRDF_TABLE)) {}

GLIBL::~GLIBL() = default;

Vkm::OpenGL::Sampling GLIBL::cubeSampling(uint32_t mips) {
    Vkm::OpenGL::Sampling sampling;
    sampling.minFilter = mips > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR;
    return sampling;
}

void GLIBL::createTargets() {
    if (m_cubes[0].env.id() != 0) return;

    // RGBA16F: rendered into, and RGB16F is color-renderable only optionally. Not R11F_G11F_B10F: a sky gradient bands at 6-bit mantissas.
    for (Cubes& set : m_cubes) {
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

    LOG_INFO(
        "Targets allocated, two sets (env %d, irr %d, prefilter %d/%d mips)",
        ENV_SIZE,
        IRRADIANCE_SIZE,
        PREFILTER_SIZE,
        PREFILTER_MIPS
    );
}

void GLIBL::attachFace(const Vkm::OpenGL::Texture& cube, int face, int mip, int size) {
    m_captureFbo.attachLayer(GL_COLOR_ATTACHMENT0, cube, mip, face);
    Vkm::OpenGL::setViewport(0, 0, size, size);
}

} // namespace Vkm::Engine
