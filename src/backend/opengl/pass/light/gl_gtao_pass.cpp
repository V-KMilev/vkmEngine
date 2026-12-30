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

void GLGTAOPass::execute(GLFrameContext& ctx) {
    if (!ctx.view.settings->gtao) {
        release();
        return;
    }

    const RenderView& view = ctx.view;
    const bool held = !m_depths.resize(view.sceneWidth(), view.sceneHeight());
    // Under the cap the last result is read again (GLRateCap).
    if (!m_cap.due(view.camera.viewProjection, view.frameSeconds, held && ctx.continues)) {
        ctx.ao = &m_ao;
        return;
    }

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
    m_depths.release();
    m_raw.release();
    m_blurred.release();
    m_ao.release();
}

void GLGTAOPass::buildDepthChain(GLFrameContext& ctx) {
    PROFILE_GPU_SCOPE_NAMED("GTAO/Chain");
    for (uint32_t mip = 0; mip < m_depths.levels(); ++mip) {
        if (mip == 0) ctx.sceneHDR.bindTexture(GLTarget::Attachment::Depth, Slots::AO_DEPTH);
        else          m_depths.level(mip - 1).bindSlot(Slots::AO_DEPTH);
        m_prefilter.setUniform1i("u_level", static_cast<int>(mip));
        m_depths.dispatch(m_prefilter, mip, GL_WRITE_ONLY);
        Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
    }
}

void GLGTAOPass::search(GLFrameContext& ctx, uint32_t halfWidth, uint32_t halfHeight) {
    m_raw.resize(halfWidth, halfHeight);
    m_blurred.resize(halfWidth, halfHeight);
    m_raw.bind();

    m_shader.bind();
    m_depths.texture().bindSlot(Slots::AO_DEPTH);
    ctx.sceneHDR.bindTexture(GLTarget::Attachment::GBuffer, Slots::SCENE_GBUFFER);
    m_shader.setUniform1f("u_maxMip", static_cast<float>(m_depths.levels() - 1));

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
