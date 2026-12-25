#define VKM_LOG_CATEGORY "BACKEND::GL"

#include "pass/overlay/gl_splash_pass.h"

#include <algorithm>
#include <cstdint>

#include "vkm_log/logger.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/shader/shader.h"
#include "vkm_opengl/target/frame_buffer.h"
#include "vkm_opengl/texture/texture.h"

#include "gl_screen_triangle.h"

#include "pass/gl_frame_context.h"
#include "convention/gl_bindings.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

constexpr float LOGO_EXTENT = 0.42f;  ///< How much of each screen axis a logo may span.
// The caption's line: its height, its widest and its gap to the screen's foot, as shares of the screen.
constexpr float CAPTION_HEIGHT = 0.02f;
constexpr float CAPTION_WIDEST = 0.9f;
constexpr float CAPTION_FOOT   = 0.04f;

constexpr float IDENT_HEIGHT = 0.3f;  ///< An ident's logo: how tall it stands, as a share of the screen's height.

float aspectOf(const GLNamedImage& picture) {
    const glm::vec2 size = picture.size();
    return size.x / size.y;
}

} // namespace

GLSplashPass::GLSplashPass()
    : m_shader("overlay/splash") {}

GLSplashPass::~GLSplashPass() = default;

bool GLSplashPass::pending() const {
    return m_logo.making() || m_shape.making() || m_glow.making() || m_caption.making();
}

glm::vec4 GLSplashPass::glowRect() const {
    const glm::vec2 cells  = m_glow.size();
    const glm::vec2 inside = m_logo.size() / GLOW_SCALE;
    return glm::vec4(inside / cells, glm::vec2(GLOW_PAD) / cells);
}

void GLSplashPass::execute(GLFrameContext& ctx) {
    if (!ctx.view.splashShows()) {
        // A later splash reads them again.
        for (GLNamedImage* image : images()) image->follow({});
        return;
    }
    // Only an ident is lit, so only it names the shape and glow it is drawn from.
    const SplashFrame& splash = *ctx.view.splash;
    m_logo.follow(splash.logo);
    m_shape.follow(splash.shape);
    m_glow.follow(splash.glow);
    m_caption.follow(splash.caption);

    // The whole surface, not the viewport: in the editor the viewport is only a panel.
    ctx.window.bind();
    Vkm::OpenGL::setViewport(
        0,
        0,
        static_cast<int32_t>(ctx.view.surfaceWidth),
        static_cast<int32_t>(ctx.view.surfaceHeight)
    );
    Vkm::OpenGL::setDepthTest(false);

    const float surfaceW = static_cast<float>(std::max(ctx.view.surfaceWidth, 1u));
    const float surfaceH = static_cast<float>(std::max(ctx.view.surfaceHeight, 1u));
    const float screen   = surfaceW / surfaceH;
    m_shader.bind();
    bindLogo(splash, screen);
    bindCaption(screen);
    ctx.screenTri.draw();
}

void GLSplashPass::bindLogo(const SplashFrame& splash, float screen) {
    // Fit the logo inside LOGO_EXTENT of each axis, keeping its proportions; an ident's stands IDENT_HEIGHT tall. An ident is drawn once its shape and glow are up too.
    const bool logo    = m_logo.shown() && (!splash.reveal || (m_shape.shown() && m_glow.shown()));
    const float aspect = logo ? aspectOf(m_logo) : 1.0f;
    // Its first frame drawn is said: when a start shows its first picture.
    if (logo && !m_logoDrawn) LOG_INFO("Splash image '%s' drawn", splash.logo.name.c_str());
    m_logoDrawn = logo;

    float width  = LOGO_EXTENT;
    float height = LOGO_EXTENT * screen / aspect;
    if (height > LOGO_EXTENT) {
        height = LOGO_EXTENT;
        width  = LOGO_EXTENT * aspect / screen;
    }
    if (splash.reveal) {
        height = IDENT_HEIGHT;
        width  = IDENT_HEIGHT * aspect / screen;
    }

    m_shader.setUniform4fv("u_rect", glm::vec4(0.5f - width * 0.5f, 0.5f - height * 0.5f, width, height));
    m_shader.setUniform1f("u_opacity", splash.opacity);
    m_shader.setUniform1i("u_hasLogo", logo ? 1 : 0);
    if (logo) {
        bindImage(m_logo, "u_logoLayer", GLBindings::OverlayTextureSlots::SPLASH_LOGO);
        if (splash.reveal) {
            bindImage(m_shape, "u_shapeLayer", GLBindings::OverlayTextureSlots::SPLASH_SHAPE);
            bindImage(m_glow, "u_glowLayer", GLBindings::OverlayTextureSlots::SPLASH_GLOW);
            m_shader.setUniform4fv("u_glowRect", glowRect());
        }
    }
    m_shader.setUniform1i("u_ident", splash.reveal ? 1 : 0);
    m_shader.setUniform1f("u_logoAspect", aspect);
    m_shader.setUniform1f("u_time", splash.time);
}

void GLSplashPass::bindImage(const GLNamedImage& image, const char* layer, uint32_t unit) {
    image.place().bind(unit);
    m_shader.setUniform1f(layer, static_cast<float>(image.place().layer));
}

void GLSplashPass::bindCaption(float screen) {
    // The caption's line, centered at the foot, as high as CAPTION_HEIGHT unless that is too wide.
    const bool caption = m_caption.shown();
    const float lineAspect = caption ? aspectOf(m_caption) : 1.0f;
    const float lineW      = std::min(CAPTION_HEIGHT * lineAspect / screen, CAPTION_WIDEST);
    const float lineH      = lineW * screen / lineAspect;
    m_shader.setUniform4fv("u_captionRect", glm::vec4(0.5f - lineW * 0.5f, CAPTION_FOOT, lineW, lineH));
    m_shader.setUniform1i("u_hasCaption", caption ? 1 : 0);
    if (caption) bindImage(m_caption, "u_captionLayer", GLBindings::OverlayTextureSlots::SPLASH_CAPTION);
}

} // namespace Vkm::Engine
