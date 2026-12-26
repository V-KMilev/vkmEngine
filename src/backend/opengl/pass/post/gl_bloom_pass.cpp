#include "pass/post/gl_bloom_pass.h"

#include <cmath>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/compute_shader.h"

#include "pass/gl_frame_context.h"
#include "convention/gl_bindings.h"
#include "storage/gl_target.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

GLBloomPass::GLBloomPass()
    : m_down("post/bloom/down")
    , m_up("post/bloom/up") {}

GLBloomPass::~GLBloomPass() = default;

void GLBloomPass::execute(GLFrameContext& ctx) {
    // None is held while it is off (docs/render/gpu-memory.md).
    if (!ctx.view.settings->bloom) {
        m_chain.release();
        return;
    }

    // Half the scene, made again when that changes.
    const uint32_t width  = ctx.view.sceneWidth() / 2;
    const uint32_t height = ctx.view.sceneHeight() / 2;
    if (width == 0 || height == 0) return;
    m_chain.resize(width, height);

    constexpr uint32_t SOURCE = GLBindings::BloomTextureSlots::SOURCE;

    // A level written as an image is read next through a sampler, or through the image again by an upsample adding into it.
    constexpr GLbitfield WRITTEN = GL_TEXTURE_FETCH_BARRIER_BIT | GL_SHADER_IMAGE_ACCESS_BARRIER_BIT;

    // Down: the first tap soft-knee prefilters and Karis-averages the scene as the frame shows it; the rest are plain 13-tap, each reading the level above it.
    m_down.setUniform1f("u_threshold", THRESHOLD);
    m_down.setUniform1f("u_knee",      KNEE);
    m_down.setUniform1f("u_exposure",  std::exp2(ctx.exposure));
    for (uint32_t mip = 0; mip < m_chain.levels(); ++mip) {
        if (mip == 0) ctx.scene->bindTexture(GLTarget::Attachment::Color, SOURCE);
        else          m_chain.level(mip - 1).bindSlot(SOURCE);
        m_down.setUniform1i("u_karis", mip == 0 ? 1 : 0);
        m_chain.dispatch(m_down, mip, GL_WRITE_ONLY);
        Vkm::OpenGL::memoryBarrier(WRITTEN);
    }

    // Up: each level is tent-filtered and added into the one below it.
    for (uint32_t mip = m_chain.levels() - 1; mip > 0; --mip) {
        m_chain.level(mip).bindSlot(SOURCE);
        m_chain.dispatch(m_up, mip - 1, GL_READ_WRITE);
        Vkm::OpenGL::memoryBarrier(WRITTEN);
    }

    ctx.bloom = &m_chain.texture();
}

} // namespace Vkm::Engine
