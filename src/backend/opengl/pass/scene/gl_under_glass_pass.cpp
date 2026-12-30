#include "pass/scene/gl_under_glass_pass.h"

#include <algorithm>

#include "pass/gl_frame_context.h"
#include "pass/scene/gl_depth_prepass.h"
#include "pass/scene/gl_particle_pass.h"
#include "frame/gl_skin_palette.h"
#include "core/frame/render_objects.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

GLUnderGlassPass::GLUnderGlassPass(GLParticlePass& particles, GLDepthPrepass& prepass)
    : m_particles(particles)
    , m_prepass(prepass) {}

GLUnderGlassPass::~GLUnderGlassPass() = default;

void GLUnderGlassPass::execute(GLFrameContext& ctx) {
    listBefore(ctx);
    if (m_before.empty()) return;

    m_depth.resize(ctx.view.sceneWidth(), ctx.view.sceneHeight(), 1, false);
    m_depth.bind();
    m_depth.clearDepth();
    m_batcher.buildGrouped(
        m_before,
        {*ctx.view.objects, ctx.mirror, ctx.stream, ctx.skinPalette.count()},
        ctx.meshes()
    );
    m_prepass.layDepth(ctx, m_batcher);

    ctx.seeThroughDepth = &m_depth;
    m_particles.drawBehind(ctx);
}

void GLUnderGlassPass::listBefore(const GLFrameContext& ctx) {
    m_before.clear();
    if (ctx.transparent.empty()) return;
    if (ctx.draw == GLFrameContext::Draw::StandIns) {
        m_before = ctx.transparent;
        return;
    }

    const CameraData& eye = ctx.view.camera;
    bool held = false;
    m_emitters.clear();
    for (const ParticleLists& blend : ctx.view.lists.particles) {
        held = held || blend.viewmodel;
        for (const Math::AABB& box : blend.boxes) {
            m_emitters.push_back(GLScreenBox::of(box, eye.view, eye.viewProjection));
        }
    }
    if (m_emitters.empty() && !held) return;

    const RenderObjects& objects = *ctx.view.objects;
    for (const uint32_t object : ctx.transparent) {
        const bool viewmodel = objects.draws[object].viewmodel;
        const glm::mat4& viewProjection = viewmodel ? eye.viewmodelViewProjection : eye.viewProjection;
        const GLScreenBox surface = GLScreenBox::of(objects.bounds[object], eye.view, viewProjection);
        const auto hides  = [&](const GLScreenBox& particles) { return surface.mayHide(particles); };
        const bool before = (viewmodel && held) || std::any_of(m_emitters.begin(), m_emitters.end(), hides);
        if (before) m_before.push_back(object);
    }
}

} // namespace Vkm::Engine
