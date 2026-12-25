#include "pass/post/gl_bloom_pass.h"

#include <cmath>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/compute_shader.h"

#include "pass/gl_frame_context.h"
#include "convention/gl_bindings.h"
#include "storage/gl_target.h"
#include "convention/gl_mip_levels.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

GLBloomPass::GLBloomPass()
    : m_down("post/bloom/down")
    , m_up("post/bloom/up") {}

GLBloomPass::~GLBloomPass() = default;

void GLBloomPass::execute(GLFrameContext& ctx) {
    // None is held while it is off (docs/render/gpu-memory.md).
    if (!ctx.view.settings->bloom) {
        m_levels.clear();
        m_chain = Vkm::OpenGL::Texture();
        return;
    }

    // Half the scene, made again when that changes.
    const uint32_t width  = ctx.view.sceneWidth() / 2;
    const uint32_t height = ctx.view.sceneHeight() / 2;
    if (width == 0 || height == 0) return;
    if (m_chain.id() == 0 || width != m_chain.width(0) || height != m_chain.height(0)) {
        makeChain(width, height);
    }

    constexpr uint32_t SOURCE = GLBindings::BloomTextureSlots::SOURCE;
    constexpr uint32_t TARGET = 0;  // the image unit both shaders write through
    const uint32_t mips = m_chain.shape().levels;

    // A level written as an image is read next through a sampler, or through the image again by an upsample adding into it.
    const auto dispatchLevel = [&](Vkm::OpenGL::ComputeShader& shader, uint32_t mip) {
        namespace Groups = GLBindings::ComputeGroups;
        shader.dispatch(
            Groups::covering(m_chain.width(mip),  Groups::IMAGE),
            Groups::covering(m_chain.height(mip), Groups::IMAGE)
        );
        Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT | GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
    };

    // Down: the first tap soft-knee prefilters and Karis-averages the scene as the frame shows it; the rest are plain 13-tap, each reading the level above it.
    m_down.setUniform1f("u_threshold", THRESHOLD);
    m_down.setUniform1f("u_knee",      KNEE);
    m_down.setUniform1f("u_exposure",  std::exp2(ctx.exposure));
    for (uint32_t mip = 0; mip < mips; ++mip) {
        if (mip == 0) ctx.scene->bindTexture(GLTarget::Attachment::Color, SOURCE);
        else          m_levels[mip - 1].bindSlot(SOURCE);
        m_down.setUniform1i("u_karis", mip == 0 ? 1 : 0);
        m_chain.bindImage(TARGET, GL_WRITE_ONLY, mip);
        dispatchLevel(m_down, mip);
    }

    // Up: each level is tent-filtered and added into the one below it.
    for (uint32_t mip = mips - 1; mip > 0; --mip) {
        m_levels[mip].bindSlot(SOURCE);
        m_chain.bindImage(TARGET, GL_READ_WRITE, mip - 1);
        dispatchLevel(m_up, mip - 1);
    }

    ctx.bloom = &m_chain;
}

void GLBloomPass::makeChain(uint32_t width, uint32_t height) {
    Vkm::OpenGL::Sampling blurred;
    blurred.minFilter = GL_LINEAR_MIPMAP_NEAREST;
    const uint32_t mips = mipLevelsDownTo(width, height, LAST_LEVEL_TEXELS);
    m_chain = Vkm::OpenGL::Texture("bloom_chain", {GL_TEXTURE_2D, GL_RGBA16F, width, height, 1, mips}, blurred);
    // A level read alone, as level 0 of a view of its own, while the next is written from it.
    Vkm::OpenGL::Sampling level = blurred;
    level.minFilter = GL_LINEAR;
    m_levels.clear();
    for (uint32_t mip = 0; mip < mips; ++mip) {
        m_levels.emplace_back("bloom_chain_level", m_chain, GL_RGBA16F, mip, 1, level);
    }
}

} // namespace Vkm::Engine
