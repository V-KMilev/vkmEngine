#include "pass/light/gl_fog_pass.h"

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/compute_shader.h"

#include "pass/gl_frame_context.h"
#include "storage/light/gl_shadow_atlas.h"
#include "convention/gl_bindings.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

GLFogPass::GLFogPass()
    : m_inject("light/fog/inject")
    , m_integrate("light/fog/integrate") {}

GLFogPass::~GLFogPass() = default;

void GLFogPass::execute(GLFrameContext& ctx) {
    const RenderView& view = ctx.view;
    // None is held without fog (docs/render/gpu-memory.md).
    if (!view.weather.haze().any()) {
        m_drawn = false;
        m_volume.release(ctx.spent);
        return;
    }

    m_volume.make();

    // The volume is laid out in the eye's view, so it is read again only while the eye holds still.
    if (!m_cap.due(view.camera.viewProjection, view.frameSeconds, m_drawn && ctx.continues)) {
        ctx.fog = &m_volume;
        return;
    }
    m_drawn = true;

    namespace Groups  = GLBindings::ComputeGroups;
    const uint32_t gx = Groups::covering(GLFogVolume::ACROSS, Groups::IMAGE);
    const uint32_t gy = Groups::covering(GLFogVolume::DOWN, Groups::IMAGE);

    // Lights, cluster grid and ShadowBlock are bound already.
    ctx.shadowAtlas.bind2D(GLBindings::ShadowTextureSlots::ATLAS_2D);
    ctx.shadowAtlas.bindCubes(GLBindings::ShadowTextureSlots::CUBE);

    m_volume.bindScatterImage(0, GL_WRITE_ONLY);
    bindAmbient(ctx).set(m_inject);
    m_inject.dispatch(gx, gy, GLFogVolume::SLICES);

    Vkm::OpenGL::memoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);

    m_volume.bindScatterImage(0, GL_READ_ONLY);
    m_volume.bindIntegratedImage(1, GL_WRITE_ONLY);
    m_integrate.dispatch(gx, gy, 1);

    // Order the integrated writes before the passes that fog sample the volume.
    Vkm::OpenGL::memoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);

    ctx.fog = &m_volume;
}

} // namespace Vkm::Engine
