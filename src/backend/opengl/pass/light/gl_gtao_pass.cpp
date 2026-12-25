#include "pass/light/gl_gtao_pass.h"

#include <algorithm>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/shader/shader.h"

#include "gl_screen_triangle.h"

#include "pass/gl_frame_context.h"
#include "gl_profiler.h"
#include "storage/gl_target.h"
#include "convention/gl_bindings.h"
#include "convention/gl_mip_levels.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

namespace Slots  = GLBindings::PostTextureSlots;
namespace Groups = GLBindings::ComputeGroups;

} // namespace

GLGTAOPass::GLGTAOPass()
    : m_prefilter("light/gtao/prefilter")
    , m_shader("light/gtao")
    , m_denoise("light/gtao/denoise")
    , m_upsample("light/gtao/upsample") {}

GLGTAOPass::~GLGTAOPass() = default;

void GLGTAOPass::ensureDepthMips(uint32_t width, uint32_t height) {
    if (m_depthMips.id() != 0 && width == m_depthMips.width(0) && height == m_depthMips.height(0)) {
        return;
    }

    // Nearest: a sample wants one texel's depth, not a blend of two surfaces.
    Vkm::OpenGL::Sampling nearest;
    nearest.minFilter = GL_NEAREST_MIPMAP_NEAREST;
    nearest.magFilter = GL_NEAREST;
    const uint32_t mips = mipLevelsDownTo(width, height, 2);
    m_depthMips = Vkm::OpenGL::Texture(
        "gtao_depth",
        {GL_TEXTURE_2D, GL_R32F, width, height, 1, mips},
        nearest
    );
    // A level read alone, as level 0 of a view of its own, while the next is written from it.
    Vkm::OpenGL::Sampling level = nearest;
    level.minFilter = GL_NEAREST;
    m_depthLevels.clear();
    for (uint32_t mip = 0; mip < m_depthMips.shape().levels; ++mip) {
        m_depthLevels.emplace_back("gtao_depth_level", m_depthMips, GL_R32F, mip, 1, level);
    }
}

void GLGTAOPass::execute(GLFrameContext& ctx) {
    if (!ctx.view.settings->gtao) {
        release();
        return;
    }

    const RenderView& view = ctx.view;
    // Under the cap the last result is read again (GLRateCap).
    const bool sized = m_depthMips.id() != 0
        && m_depthMips.width(0) == view.sceneWidth()
        && m_depthMips.height(0) == view.sceneHeight();
    if (!m_cap.due(view.camera.viewProjection, view.frameSeconds, m_drawn && sized && ctx.continues)) {
        ctx.ao = &m_ao;
        return;
    }
    m_drawn = true;

    ensureDepthMips(view.sceneWidth(), view.sceneHeight());
    m_ao.resize(view.sceneWidth(), view.sceneHeight());
    buildDepthChain(ctx);

    const uint32_t halfWidth  = (view.sceneWidth() + 1) / 2;
    const uint32_t halfHeight = (view.sceneHeight() + 1) / 2;
    Vkm::OpenGL::setDepthTest(false);
    search(ctx, halfWidth, halfHeight);
    // The depth chain stays bound; its level 0 is the scene's depth.
    denoise(halfWidth, halfHeight);
    upsample(view.sceneWidth(), view.sceneHeight());
    ctx.ao = &m_ao;
}

void GLGTAOPass::release() {
    m_drawn = false;
    m_depthLevels.clear();
    m_depthMips = Vkm::OpenGL::Texture();
    m_raw.release();
    m_blurred.release();
    m_ao.release();
}

void GLGTAOPass::buildDepthChain(GLFrameContext& ctx) {
    PROFILE_GPU_SCOPE_NAMED("GTAO/Chain");
    for (uint32_t mip = 0; mip < m_depthMips.shape().levels; ++mip) {
        if (mip == 0) ctx.sceneHDR.bindTexture(GLTarget::Attachment::Depth, Slots::AO_DEPTH);
        else          m_depthLevels[mip - 1].bindSlot(Slots::AO_DEPTH);
        m_prefilter.setUniform1i("u_level", static_cast<int>(mip));
        m_depthMips.bindImage(0, GL_WRITE_ONLY, mip);
        m_prefilter.dispatch(
            Groups::covering(m_depthMips.width(mip),  Groups::IMAGE),
            Groups::covering(m_depthMips.height(mip), Groups::IMAGE)
        );
        Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
    }
}

void GLGTAOPass::search(GLFrameContext& ctx, uint32_t halfWidth, uint32_t halfHeight) {
    m_raw.resize(halfWidth, halfHeight);
    m_blurred.resize(halfWidth, halfHeight);
    m_raw.bind();

    m_shader.bind();
    m_depthMips.bindSlot(Slots::AO_DEPTH);
    ctx.sceneHDR.bindTexture(GLTarget::Attachment::GBuffer, Slots::SCENE_GBUFFER);
    m_shader.setUniform1f("u_maxMip", static_cast<float>(m_depthMips.shape().levels - 1));

    PROFILE_GPU_SCOPE_NAMED("GTAO/Search");
    ctx.screenTri.draw();
}

void GLGTAOPass::denoise(uint32_t halfWidth, uint32_t halfHeight) {
    PROFILE_GPU_SCOPE_NAMED("GTAO/Denoise");
    m_raw.bindTexture(GLTarget::Attachment::Color, Slots::AO);
    m_blurred.bindImage(GLTarget::Attachment::Color, 0, GL_WRITE_ONLY);
    m_denoise.dispatch(
        Groups::covering(halfWidth,  Groups::IMAGE),
        Groups::covering(halfHeight, Groups::IMAGE)
    );
    Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
}

void GLGTAOPass::upsample(uint32_t width, uint32_t height) {
    PROFILE_GPU_SCOPE_NAMED("GTAO/Upsample");
    m_blurred.bindTexture(GLTarget::Attachment::Color, Slots::AO);
    m_ao.bindImage(GLTarget::Attachment::Color, 0, GL_WRITE_ONLY);
    m_upsample.dispatch(Groups::covering(width,  Groups::IMAGE), Groups::covering(height, Groups::IMAGE));
    Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
}

} // namespace Vkm::Engine
