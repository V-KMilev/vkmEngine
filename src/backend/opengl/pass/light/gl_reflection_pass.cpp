#include "pass/light/gl_reflection_pass.h"

#include <algorithm>
#include <cmath>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/shader/shader.h"

#include "gl_screen_triangle.h"

#include "pass/gl_frame_context.h"
#include "gl_profiler.h"
#include "convention/gl_bindings.h"
#include "storage/light/gl_ibl.h"
#include "convention/gl_mip_levels.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

namespace Post  = GLBindings::PostTextureSlots;
namespace Slots = GLBindings::ReflectionTextureSlots;

} // namespace

GLReflectionPass::GLReflectionPass()
    : m_downsample("light/reflection/downsample")
    , m_trace("light/reflection/trace")
    , m_resolve("light/reflection/resolve") {}

GLReflectionPass::~GLReflectionPass() = default;

void GLReflectionPass::ensureTargets(uint32_t width, uint32_t height, uint32_t step) {
    if (m_found.id() == 0) m_found = Vkm::OpenGL::Texture("reflection_found", {GL_TEXTURE_2D, GL_R32UI, 1, 1});
    m_hits.resize((width + step - 1) / step, (height + step - 1) / step);
    // From half size: level 0 of what a hit reads is the lit scene itself.
    const uint32_t w = (width + 1) / 2;
    const uint32_t h = (height + 1) / 2;
    if (m_chain.id() != 0 && w == m_chain.width(0) && h == m_chain.height(0)) return;
    Vkm::OpenGL::Sampling trilinear;
    trilinear.minFilter = GL_LINEAR_MIPMAP_LINEAR;

    const uint32_t mips = mipLevelsDownTo(w, h, 2);
    m_chain = Vkm::OpenGL::Texture("reflection_chain", {GL_TEXTURE_2D, GL_RGBA16F, w, h, 1, mips}, trilinear);
    // A level read alone, as level 0 of a view of its own, while the next is written from it.
    Vkm::OpenGL::Sampling level = trilinear;
    level.minFilter = GL_LINEAR;
    m_levels.clear();
    for (uint32_t mip = 0; mip < m_chain.shape().levels; ++mip) {
        m_levels.emplace_back("reflection_chain_level", m_chain, GL_RGBA16F, mip, 1, level);
    }
}

void GLReflectionPass::release() {
    m_levels.clear();
    m_chain = Vkm::OpenGL::Texture();
    m_found = Vkm::OpenGL::Texture();
    m_hits.release();
    m_resolved.release();
}

void GLReflectionPass::execute(GLFrameContext& ctx) {
    const RenderView& view = ctx.view;
    // With no sky baked the environment reflection is zero, so the traced one only adds.
    if (!view.settings->ssr) {
        release();
        return;
    }

    const int step = view.settings->ssrHalfResolution ? 2 : 1;
    ensureTargets(view.sceneWidth(), view.sceneHeight(), static_cast<uint32_t>(step));
    Vkm::OpenGL::setDepthTest(false);
    ctx.sceneHDR.bindTexture(GLTarget::Attachment::Depth, Post::SCENE_DEPTH);
    ctx.sceneHDR.bindTexture(GLTarget::Attachment::GBuffer, Post::SCENE_GBUFFER);
    ctx.sceneHDR.bindTexture(GLTarget::Attachment::ReflectWeight, Slots::WEIGHT);
    trace(ctx, step);

    // Into a scene of its own, which the later passes take. The depth, G-buffer, weight and chain are still bound.
    m_resolved.resize(view.sceneWidth(), view.sceneHeight());
    m_resolved.bind();
    m_resolve.bind();
    m_resolve.setUniform1f("u_maxLod",    static_cast<float>(m_chain.shape().levels));
    m_resolve.setUniform1i("u_traceStep", step);
    ctx.scene->bindTexture(GLTarget::Attachment::Color, Post::SCENE_COLOR);
    ctx.sceneHDR.bindTexture(GLTarget::Attachment::ReflectEnv, Slots::ENV);
    m_hits.bindTexture(GLTarget::Attachment::Color, Slots::TRACE);
    {
        PROFILE_GPU_SCOPE("Reflections/Resolve");
        ctx.screenTri.draw();
    }

    ctx.scene = &m_resolved;
}

void GLReflectionPass::trace(GLFrameContext& ctx, int step) {
    const float maxLod = static_cast<float>(m_chain.shape().levels);
    constexpr uint32_t TARGET = 0;  // the image unit both chain shaders write through
    constexpr uint32_t FOUND = 1;  // the trace marks a hit through it: shaders/opengl/light/reflection/found.glsl

    // Where each glossy pixel's ray meets the scene, and whether any did.
    m_found.clear(0, GL_RED_INTEGER, GL_UNSIGNED_INT, nullptr);
    m_found.bindImage(FOUND, GL_READ_WRITE);
    m_hits.bind();
    m_trace.bind();
    m_trace.setUniform1f("u_maxLod",      maxLod);
    m_trace.setUniform1i("u_traceStep",   step);
    {
        PROFILE_GPU_SCOPE("Reflections/Trace");
        ctx.screenTri.draw();
    }
    Vkm::OpenGL::memoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);

    // Each level filtered from the one before it, the first from the lit scene. On a frame whose trace met nothing, each dispatch returns at once.
    PROFILE_GPU_SCOPE("Reflections/Chain");
    ctx.scene->bindTexture(GLTarget::Attachment::Color, Slots::CHAIN);
    m_downsample.setUniform1f("u_exposure", std::exp2(ctx.exposure));
    for (uint32_t mip = 0; mip < m_chain.shape().levels; ++mip) {
        m_downsample.setUniform1i("u_first", mip == 0 ? 1 : 0);
        if (mip > 0) m_levels[mip - 1].bindSlot(Slots::CHAIN);
        m_chain.bindImage(TARGET, GL_WRITE_ONLY, mip);

        namespace Groups = GLBindings::ComputeGroups;
        m_downsample.dispatch(
            Groups::covering(m_chain.width(mip),  Groups::IMAGE),
            Groups::covering(m_chain.height(mip), Groups::IMAGE)
        );
        Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
    }
    m_chain.bindSlot(Slots::CHAIN);
}

} // namespace Vkm::Engine
