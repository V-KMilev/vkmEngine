#include "pass/gl_pass.h"

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/shader/shader.h"
#include "vkm_opengl/target/frame_buffer.h"

#include "pass/gl_frame_context.h"
#include "storage/gl_target.h"
#include "convention/gl_backbuffer.h"
#include "convention/gl_bindings.h"
#include "storage/light/gl_atmosphere.h"
#include "storage/light/gl_fog_volume.h"
#include "storage/light/gl_ibl.h"
#include "storage/light/gl_irradiance_volume.h"
#include "ecs/settings/environment.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

void bindBackbufferViewport(GLFrameContext& ctx) {
    const RenderView& view   = ctx.view;
    const int32_t     height = static_cast<int32_t>(view.viewportHeight);
    ctx.window.bind();
    Vkm::OpenGL::setViewport(
        static_cast<int32_t>(view.viewportX),
        backbufferBottom(view, 0, height),
        static_cast<int32_t>(view.viewportWidth),
        height
    );
}

FogInputs bindFog(GLFrameContext& ctx) {
    FogInputs inputs;
    if (ctx.fog) {
        ctx.fog->bindIntegratedSlot(GLBindings::PostTextureSlots::FOG_VOLUME);
        inputs.fog = ctx.fog->depth();
    }
    if (ctx.aerialPerspective) {
        ctx.aerialPerspective->bindAerialPerspective(GLBindings::PostTextureSlots::AERIAL_PERSPECTIVE);
        inputs.air = ctx.aerialPerspective->aerialDepth();
    }
    return inputs;
}

void bindAO(GLFrameContext& ctx, Vkm::OpenGL::Shader& shader) {
    if (ctx.ao) ctx.ao->bindTexture(GLTarget::Attachment::Color, GLBindings::PostTextureSlots::AO);
    shader.setUniform1i("u_hasAO", ctx.ao ? 1 : 0);
}

AmbientInputs bindAmbient(GLFrameContext& ctx) {
    const RenderView& view = ctx.view;

    AmbientInputs inputs;
    inputs.ibl          = ctx.ibl.isReady();
    inputs.iblIntensity = view.environment->sky.intensity;
    if (inputs.ibl) ctx.ibl.bindIrradiance(GLBindings::IBLTextureSlots::IRRADIANCE);
    if (ctx.irradiance.isReady() && view.lists.irradianceVolume) {
        inputs.volume    = &ctx.irradiance;
        inputs.volumeBox = ctx.irradiance.placed(*view.lists.irradianceVolume);
    }
    return inputs;
}

void protectReflectRoughness() {
    // A draw-buffer index, which is the output location.
    constexpr uint32_t WEIGHT = GLBindings::FragmentOutputs::REFLECT_WEIGHT;
    Vkm::OpenGL::setColorMask(WEIGHT, true, true, true, false);
}

} // namespace Vkm::Engine
