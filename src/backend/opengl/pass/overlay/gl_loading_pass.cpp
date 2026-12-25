#include "pass/overlay/gl_loading_pass.h"

#include <algorithm>

#include "vkm_opengl/core/context.h"

#include "asset/gl_texture_pages.h"
#include "pass/gl_frame_context.h"
#include "pass/overlay/gl_ui_pass.h"
#include "gl_screen_triangle.h"
#include "convention/gl_bindings.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

GLLoadingPass::GLLoadingPass(GLUIPass& ui)
    : m_ui(ui)
    , m_shader("overlay/loading")
{}

GLLoadingPass::~GLLoadingPass() = default;

void GLLoadingPass::execute(GLFrameContext& ctx) {
    const RenderView& view = ctx.view;
    if (!view.loading) return;
    m_picture.follow(view.loading->backdrop.picture);
    if (!view.loadingShows()) return;
    drawBackdrop(ctx, *view.loading);
    m_ui.draw(ctx, view.cover);
}

glm::vec4 GLLoadingPass::pictureUV(
    const LoadingBackdrop& backdrop,
    const glm::vec2& picture,
    const glm::vec2& viewport
) {
    const float aspect = picture.x / std::max(picture.y, 1.0f);
    const UIRect box   = backdrop.fills ? UIRect{glm::vec2(0.0f), viewport} : backdrop.pictureBox;
    // Filling, it covers the box, cropped along one side; standing in it, it fits the box whole.
    const bool wider = box.size.x > box.size.y * aspect;
    const glm::vec2 byWidth  = glm::vec2(box.size.x, box.size.x / aspect);
    const glm::vec2 byHeight = glm::vec2(box.size.y * aspect, box.size.y);
    const glm::vec2 shown    = glm::max(wider == backdrop.fills ? byWidth : byHeight, glm::vec2(1.0f));
    // Its corner at the foot, from the viewport's bottom left, where vUV starts.
    const glm::vec2 middle = box.pos + box.size * 0.5f;
    const glm::vec2 corner(middle.x - shown.x * 0.5f, viewport.y - middle.y - shown.y * 0.5f);
    return glm::vec4(viewport / shown, -corner / shown);
}

void GLLoadingPass::drawBackdrop(GLFrameContext& ctx, const LoadingFrame& loading) {
    const RenderView& view = ctx.view;
    const LoadingBackdrop& backdrop = loading.backdrop;
    // Over the viewport, as its draw list is.
    bindBackbufferViewport(ctx);
    Vkm::OpenGL::setDepthTest(false);
    Vkm::OpenGL::setBlending(true);
    Vkm::OpenGL::setBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    const glm::vec2 size(
        static_cast<float>(std::max(view.viewportWidth, 1u)),
        static_cast<float>(std::max(view.viewportHeight, 1u))
    );
    // A picture on its way, or one that did not read, leaves the shade under the steps.
    const bool shown = m_picture.shown();

    m_shader.bind();
    m_shader.setUniform2fv("u_size", size);
    m_shader.setUniform3fv("u_shade", glm::vec3(backdrop.shade));
    m_shader.setUniform4fv("u_glow", backdrop.glow);
    m_shader.setUniform4fv("u_glowPlace", glm::vec4(backdrop.glowMiddle, backdrop.glowReach));
    m_shader.setUniform1i("u_hasPicture", shown ? 1 : 0);
    if (shown) {
        m_shader.setUniform1f("u_pictureLayer", static_cast<float>(m_picture.place().layer));
        m_shader.setUniform4fv("u_pictureUV", pictureUV(backdrop, m_picture.size(), size));
        m_picture.place().bind(GLBindings::OverlayTextureSlots::LOADING_PICTURE);
    }
    m_shader.setUniform4fv("u_tint", backdrop.tint);
    m_shader.setUniform1f("u_opacity", loading.opacity);
    ctx.screenTri.draw();
}

} // namespace Vkm::Engine
