#include "pass/overlay/gl_ui_pass.h"

#include <cstddef>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "vkm_opengl/buffer/stream_ring.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/shader.h"
#include "vkm_opengl/target/frame_buffer.h"
#include "vkm_opengl/texture/texture.h"
#include "vkm_opengl/vertex/vertex_array.h"

#include "pass/gl_frame_context.h"
#include "asset/gl_asset_mirror.h"
#include "convention/gl_backbuffer.h"
#include "convention/gl_bindings.h"
#include "system/render/render_view.h"
#include "resource/asset/texture_asset.h"
#include "core/frame/ui_draw_data.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t QUAD_BINDING = 0;  ///< The vertex buffer binding point the attributes read, a namespace apart from their locations.

} // namespace

GLUIPass::GLUIPass()
    : m_shader("overlay/ui")
    , m_vao(std::make_unique<Vkm::OpenGL::VertexArray>("ui.vao"))
{
    const uint8_t zero = 0;
    m_noAtlas = std::make_unique<Vkm::OpenGL::Texture>(
        "ui_no_atlas",
        Vkm::OpenGL::TextureShape{GL_TEXTURE_2D, GL_R8, 1, 1}
    );
    m_noAtlas->upload(0, GL_RED, GL_UNSIGNED_BYTE, &zero);

    // The quad's format once, an instance a quad; each frame's quads are bound from the frame's stream.
    static_assert(
        sizeof(UIQuad) == (4 + 4 + 4 + 4 + 4 + 3) * sizeof(float),
        "UIQuad no longer matches the attributes below"
    );
    const auto attribute = [this](uint32_t index, int32_t count, uint32_t at) {
        m_vao->setAttribute(index, QUAD_BINDING, count, GL_FLOAT, at);
    };
    namespace Attributes = GLBindings::UIAttributes;
    attribute(Attributes::RECT, 4, offsetof(UIQuad, rect));
    attribute(Attributes::UV, 4, offsetof(UIQuad, uv));
    attribute(Attributes::TOP, 4, offsetof(UIQuad, top));
    attribute(Attributes::BOTTOM, 4, offsetof(UIQuad, bottom));
    attribute(Attributes::BORDER, 4, offsetof(UIQuad, border));
    attribute(Attributes::STYLE, 3, offsetof(UIQuad, style));
    m_vao->setDivisor(QUAD_BINDING, 1);
}

GLUIPass::~GLUIPass() = default;

void GLUIPass::execute(GLFrameContext& ctx) {
    draw(ctx, ctx.view.ui);
}

void GLUIPass::draw(GLFrameContext& ctx, const UIDrawData* list) {
    if (!list || list->quads.empty() || list->commands.empty()) return;
    const RenderView& view = ctx.view;
    const UIDrawData& ui   = *list;

    const auto bytes = static_cast<uint32_t>(ui.quads.size() * sizeof(UIQuad));
    const Vkm::OpenGL::BufferSpan quads = ctx.stream.write(ui.quads.data(), bytes);

    // Draw into the same backbuffer rect Composite resolved to.
    bindBackbufferViewport(ctx);

    Vkm::OpenGL::setDepthTest(false);
    Vkm::OpenGL::setBlending(true);
    Vkm::OpenGL::setBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // Pixel space (top-left origin) -> clip space over the viewport rect.
    const glm::mat4 proj = glm::ortho(
        0.0f,
        static_cast<float>(view.viewportWidth),
        static_cast<float>(view.viewportHeight),
        0.0f
    );

    m_shader.bind();
    m_shader.setUniformMatrix4fv("u_proj", proj);

    // On for the whole pass; each command sets its own box.
    Vkm::OpenGL::setScissorTest(true);

    for (const UIDrawCmd& cmd : ui.commands) {
        // Text and solids share a run; the vertex says which.
        const Vkm::OpenGL::Texture* atlas = ctx.mirror.getFontAtlas(cmd.font);
        (atlas ? *atlas : *m_noAtlas).bindSlot(GLBindings::OverlayTextureSlots::UI_ATLAS);
        bindImage(ctx, cmd.image);
        setScissorRect(ctx, cmd.clip);
        // The run's quads from its first, a corner of two triangles each vertex (shaders/opengl/overlay/ui).
        const auto at  = static_cast<uint32_t>(cmd.firstQuad * sizeof(UIQuad));
        const auto run = static_cast<uint32_t>(cmd.quadCount * sizeof(UIQuad));
        m_vao->setVertexBuffer(QUAD_BINDING, {quads.buffer, quads.offset + at, run}, sizeof(UIQuad));
        m_vao->drawArraysInstanced(GL_TRIANGLES, 0, 6, static_cast<int32_t>(cmd.quadCount));
    }
}

void GLUIPass::bindImage(GLFrameContext& ctx, const TextureHandle& image) {
    // A run with no image binds no texture.
    if (!image) {
        GLTexturePlace{}.bind(GLBindings::OverlayTextureSlots::UI_IMAGE);
        return;
    }
    // A loading or failed image shows the missing-texture checker, as a material's map would.
    const GLAssetTexture& shown = ctx.mirror.textureOrMissing(image);
    shown.place().bind(GLBindings::OverlayTextureSlots::UI_IMAGE);
    m_shader.setUniform1i("u_imageLayer", static_cast<int>(shown.place().layer));

    // The UI blends in display space, so an sRGB texture's linear samples are encoded back before the tint.
    m_shader.setUniform1i("u_imageSrgb", shown.isColor() ? 1 : 0);
}

void GLUIPass::setScissorRect(GLFrameContext& ctx, const UIRect& clip) const {
    const RenderView& view = ctx.view;
    // From viewport-local, top-left, to window space. Edges round outward.
    const glm::ivec2 lo(glm::floor(clip.pos));
    const glm::ivec2 hi(glm::ceil(clip.max()));
    Vkm::OpenGL::setScissor(
        static_cast<int32_t>(view.viewportX) + lo.x,
        backbufferBottom(view, lo.y, hi.y - lo.y),
        hi.x - lo.x,
        hi.y - lo.y
    );
}

} // namespace Vkm::Engine
