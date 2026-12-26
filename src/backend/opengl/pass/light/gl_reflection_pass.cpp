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
#include "ecs/settings/environment.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

namespace Post  = GLBindings::PostTextureSlots;
namespace Slots = GLBindings::ReflectionTextureSlots;

} // namespace

GLReflectionPass::GLReflectionPass()
    : m_downsample("light/reflection/downsample")
    , m_trace("light/reflection/trace")
    , m_streak("light/reflection/streak")
    , m_resolve("light/reflection/resolve") {}

GLReflectionPass::~GLReflectionPass() = default;

void GLReflectionPass::ensureTargets(uint32_t width, uint32_t height, uint32_t step, bool film) {
    if (m_found.id() == 0) m_found = Vkm::OpenGL::Texture("reflection_found", {GL_TEXTURE_2D, GL_R32UI, 1, 1});
    m_hits.resize((width + step - 1) / step, (height + step - 1) / step);
    if (film) {
        m_filmHits.resize((width + 1) / 2, (height + 1) / 2);
        m_streaks.resize((width + 1) / 2, (height + 1) / 2);
    } else {
        m_filmHits.release();
        m_streaks.release();
    }
    m_chain.resize((width + 1) / 2, (height + 1) / 2);
}

void GLReflectionPass::release() {
    m_chain.release();
    m_found = Vkm::OpenGL::Texture();
    m_hits.release();
    m_filmHits.release();
    m_streaks.release();
    m_resolved.release();
}

void GLReflectionPass::execute(GLFrameContext& ctx) {
    const RenderView& view = ctx.view;
    // With no sky baked the environment reflection is zero, so the traced one only adds.
    if (!view.settings->ssr) {
        release();
        return;
    }

    const int  step = view.settings->ssrHalfResolution ? 2 : 1;
    const bool film = step == 1 && view.weather.rain.shows();
    ensureTargets(view.sceneWidth(), view.sceneHeight(), static_cast<uint32_t>(step), film);
    Vkm::OpenGL::setDepthTest(false);
    ctx.scene->bindTexture(GLTarget::Attachment::Color, Post::SCENE_COLOR);
    ctx.sceneHDR.bindTexture(GLTarget::Attachment::Depth, Post::SCENE_DEPTH);
    ctx.sceneHDR.bindTexture(GLTarget::Attachment::GBuffer, Post::SCENE_GBUFFER);
    ctx.sceneHDR.bindTexture(GLTarget::Attachment::ReflectWeight, Slots::WEIGHT);
    trace(ctx, step, film);
    if (film) drawStreaks(ctx);

    // Into a scene of its own, which the later passes take. The color, depth, G-buffer, weight and chain are still bound.
    m_resolved.resize(view.sceneWidth(), view.sceneHeight());
    m_resolved.bind();
    m_resolve.bind();
    m_resolve.setUniform1f("u_maxLod",    static_cast<float>(m_chain.levels()));
    m_resolve.setUniform1i("u_traceStep", step);
    m_resolve.setUniform1i("u_film",      static_cast<int>(film ? Film::Left : Film::None));
    ctx.sceneHDR.bindTexture(GLTarget::Attachment::ReflectEnv, Slots::ENV);
    m_hits.bindTexture(GLTarget::Attachment::Color, Slots::TRACE);
    (film ? m_streaks : m_hits).bindTexture(GLTarget::Attachment::Color, Slots::FILM);
    {
        PROFILE_GPU_SCOPE("Reflections/Resolve");
        ctx.screenTri.draw();
    }

    ctx.scene = &m_resolved;
}

void GLReflectionPass::trace(GLFrameContext& ctx, int step, bool film) {
    constexpr uint32_t FOUND = 1;  // the trace marks a hit through it: shaders/opengl/light/reflection/found.glsl

    // Where each glossy pixel's ray meets the scene, and whether any did.
    m_found.clear(0, GL_RED_INTEGER, GL_UNSIGNED_INT, nullptr);
    m_found.bindImage(FOUND, GL_READ_WRITE);
    m_trace.bind();
    m_trace.setUniform1f("u_maxLod", static_cast<float>(m_chain.levels()));
    const auto march = [&](GLTarget& hits, int pixels, Film of) {
        hits.bind();
        m_trace.setUniform1i("u_film",      static_cast<int>(of));
        m_trace.setUniform1i("u_traceStep", pixels);
        ctx.screenTri.draw();
    };
    {
        PROFILE_GPU_SCOPE("Reflections/Trace");
        march(m_hits, step, film ? Film::Left : Film::None);
        if (film) march(m_filmHits, 2, Film::Alone);
    }
    Vkm::OpenGL::memoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_UPDATE_BARRIER_BIT);

    // Each level filtered from the one before it, the first from the lit scene. On a frame whose trace met nothing, each dispatch returns at once.
    PROFILE_GPU_SCOPE("Reflections/Chain");
    ctx.scene->bindTexture(GLTarget::Attachment::Color, Slots::CHAIN);
    m_downsample.setUniform1f("u_exposure", std::exp2(ctx.exposure));
    for (uint32_t mip = 0; mip < m_chain.levels(); ++mip) {
        m_downsample.setUniform1i("u_first", mip == 0 ? 1 : 0);
        if (mip > 0) m_chain.level(mip - 1).bindSlot(Slots::CHAIN);
        m_chain.dispatch(m_downsample, mip, GL_WRITE_ONLY);
        Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
    }
    m_chain.texture().bindSlot(Slots::CHAIN);
}

void GLReflectionPass::drawStreaks(GLFrameContext& ctx) {
    PROFILE_GPU_SCOPE("Reflections/Streaks");
    m_streaks.bind();
    m_streak.bind();
    const bool sky = ctx.ibl.isReady();
    if (sky) ctx.ibl.bindPrefilter(GLBindings::IBLTextureSlots::PREFILTER);
    m_streak.setUniform1f("u_skyLight", sky ? ctx.view.environment->sky.intensity : 0.0f);
    m_streak.setUniform1f("u_maxLod",   static_cast<float>(m_chain.levels()));
    m_filmHits.bindTexture(GLTarget::Attachment::Color, Slots::FILM);
    ctx.screenTri.draw();
}

} // namespace Vkm::Engine
