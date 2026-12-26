#include "pass/post/gl_composite_pass.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/shader.h"
#include "vkm_opengl/target/frame_buffer.h"
#include "vkm_opengl/texture/texture.h"

#include "gl_screen_triangle.h"

#include "asset/gl_asset_mirror.h"
#include "asset/gl_texture_conversion.h"
#include "pass/gl_frame_context.h"
#include "storage/gl_target.h"
#include "pass/post/gl_bloom_pass.h"
#include "storage/light/gl_shadow_atlas.h"
#include "convention/gl_bindings.h"
#include "core/render_mode.h"
#include "debug/error/engine_error_log.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

// A strip stored in blocks has lost the texels a table is read by.
bool storesBlocks(GLenum format) {
    for (uint8_t i = 0; i < static_cast<uint8_t>(TextureInternalFormat::Count); ++i) {
        const auto stored = static_cast<TextureInternalFormat>(i);
        if (isCompressedFormat(stored) && toGLenum(stored) == format) return true;
    }
    return false;
}

} // namespace

GLCompositePass::GLCompositePass()
    : m_shader("post/composite") {}

GLCompositePass::~GLCompositePass() = default;

bool GLCompositePass::gradingUsable(const GLFrameContext& ctx) {
    const uint64_t upload = ctx.mirror.textureUploadId(ctx.view.grading);
    if (upload == 0) return false;
    if (upload == m_gradingJudged) return m_gradingUsable;
    m_gradingJudged = upload;

    // The project's to mend, as a splash image is; until then the frame goes ungraded.
    const Vkm::OpenGL::TextureShape& strip = ctx.mirror.getTexture(ctx.view.grading)->place().page->shape();
    const std::string& name = ctx.view.settings->gradingLut;
    m_gradingUsable = false;
    if (RenderSettings::gradingLutSize(strip.width, strip.height) == 0) {
        const std::string shape = std::to_string(strip.width) + " by " + std::to_string(strip.height);
        reportError(
            "Project",
            name,
            "is " + shape + ", not a strip of N squares N texels on a side; the frame is not graded"
        );
    } else if (storesBlocks(strip.format)) {
        reportError(
            "Project",
            name,
            "is compressed, which loses the texels a table is read by: its .import must say "
            "\"filter\": \"nearest\" and \"mips\": false; the frame is not graded"
        );
    } else {
        m_gradingUsable = true;
    }
    return m_gradingUsable;
}

void GLCompositePass::execute(GLFrameContext& ctx) {
    const RenderView& view = ctx.view;

    // A scene smaller than the viewport is left in the scratch at its own size, and GLUpscalePass widens it into the window.
    const bool upscaled = view.sceneWidth() < view.viewportWidth || view.sceneHeight() < view.viewportHeight;
    if (upscaled) {
        ctx.scratch->resize(view.sceneWidth(), view.sceneHeight());
        ctx.scratch->bind();
        ctx.upscaleSource = ctx.scratch;
    } else {
        bindBackbufferViewport(ctx);
    }
    Vkm::OpenGL::setDepthTest(false);

    // No table, or none of its color, skips the lookup rather than reading an identity.
    const bool graded = gradingUsable(ctx);
    Display display;
    display.tonemap         = view.settings->tonemap;
    display.exposure        = std::exp2(ctx.exposure);
    // Level 0 holds the sum of the chain's levels, whose count follows the height.
    display.bloomStrength   = ctx.bloom ? GLBloomPass::STRENGTH / static_cast<float>(ctx.bloom->shape().levels) : 0.0f;
    display.gradingStrength = graded ? std::clamp(view.settings->gradingStrength, 0.0f, 1.0f) : 0.0f;
    display.mode            = view.display.mode;
    display.dither          = !upscaled;
    bindDisplay(m_shader, display, ctx.shadowAtlas);
    ctx.scene->bindTexture(GLTarget::Attachment::Color, GLBindings::CompositeTextureSlots::SCENE);
    if (ctx.bloom) ctx.bloom->bindSlot(GLBindings::CompositeTextureSlots::BLOOM);
    if (display.gradingStrength > 0.0f) {
        const GLTexturePlace& grading = ctx.mirror.getTexture(view.grading)->place();
        grading.bind(GLBindings::CompositeTextureSlots::GRADING);
        m_shader.setUniform1i("u_gradingLayer", static_cast<int>(grading.layer));
    }

    // The debug views sample the intermediate buffers.
    if (display.mode != RenderMode::Lit) {
        ctx.sceneHDR.bindTexture(GLTarget::Attachment::Depth, GLBindings::PostTextureSlots::SCENE_DEPTH);
        ctx.sceneHDR.bindTexture(GLTarget::Attachment::GBuffer, GLBindings::PostTextureSlots::SCENE_GBUFFER);
        bindAO(ctx, m_shader);
        bindFog(ctx).set(m_shader);
    }

    ctx.screenTri.draw();
}

void GLCompositePass::bindDisplay(
    Vkm::OpenGL::Shader& shader,
    const Display& display,
    const GLShadowAtlas& atlas
) {
    shader.bind();
    shader.setUniform1i("u_tonemap", static_cast<int>(display.tonemap));
    shader.setUniform1f("u_exposure", display.exposure);
    shader.setUniform1f("u_bloomStrength", display.bloomStrength);
    shader.setUniform1f("u_gradingStrength", display.gradingStrength);
    shader.setUniform1i("u_renderMode", static_cast<int>(display.mode));
    shader.setUniform1i("u_dither", display.dither ? 1 : 0);
    atlas.bind2DRaw(GLBindings::ShadowTextureSlots::ATLAS_2D_RAW);
}

} // namespace Vkm::Engine
