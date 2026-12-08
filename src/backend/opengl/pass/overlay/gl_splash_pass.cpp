#define VKM_LOG_CATEGORY "BACKEND::GL"

#include "pass/overlay/gl_splash_pass.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <utility>

#include "vkm_log/logger.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/shader/shader.h"
#include "vkm_opengl/target/frame_buffer.h"
#include "vkm_opengl/texture/texture.h"

#include "gl_screen_triangle.h"

#include "pass/gl_frame_context.h"
#include "convention/gl_bindings.h"
#include "base/profiler.h"
#include "io/asset/asset_loader.h"
#include "vkm_platform/threading/thread_pool.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

constexpr float LOGO_EXTENT = 0.42f;  ///< How much of each screen axis a logo may span.
// The caption's line: its height, its widest and its gap to the screen's foot, as shares of the screen.
constexpr float CAPTION_HEIGHT = 0.02f;
constexpr float CAPTION_WIDEST = 0.9f;
constexpr float CAPTION_FOOT   = 0.04f;

constexpr float IDENT_HEIGHT = 0.3f;  ///< An ident's logo: how tall it stands, as a share of the screen's height.

float aspectOf(const GLImage& picture) {
    const Vkm::OpenGL::Texture& texture = picture.texture();
    return static_cast<float>(texture.width()) / static_cast<float>(std::max(texture.height(), 1u));
}

} // namespace

GLSplashPass::GLSplashPass()
    : m_shader("overlay/splash") {}

GLSplashPass::~GLSplashPass() = default;

void GLSplashPass::adopt(Picture& picture, const SplashImage& image) {
    picture       = Picture{};
    picture.image = image;
    if (image.name.empty()) return;

    // The worker is handed values alone, so a replaced image's read runs on into a result nobody takes.
    std::packaged_task<TextureAsset()> reading([folder = image.folder, name = image.name, use = image.use] {
        PROFILE_SCOPE("Splash/ReadImage");
        return readTexture(*folder, name, use);
    });
    picture.reading = reading.get_future();
    Platform::addTask(std::move(reading));
}

bool GLSplashPass::makeTexture(Picture& picture) {
    if (picture.reading.valid()) {
        if (picture.reading.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        picture.read = picture.reading.get();
    }
    if (picture.read.pixelData.empty()) return false;
    // One texture a frame.
    picture.texture = std::make_unique<GLImage>(picture.read);
    picture.read    = TextureAsset{};
    return true;
}

bool GLSplashPass::pending() const {
    return m_logo.making() || m_shape.making() || m_glow.making() || m_caption.making();
}

glm::vec4 GLSplashPass::glowRect() const {
    const Vkm::OpenGL::Texture& logo = m_logo.texture->texture();
    const Vkm::OpenGL::Texture& glow = m_glow.texture->texture();
    const glm::vec2 cells(static_cast<float>(glow.width()), static_cast<float>(glow.height()));
    const glm::vec2 inside = glm::vec2(
        static_cast<float>(logo.width()),
        static_cast<float>(logo.height())
    ) / GLOW_SCALE;
    return glm::vec4(inside / cells, glm::vec2(GLOW_PAD) / cells);
}

void GLSplashPass::execute(GLFrameContext& ctx) {
    if (!ctx.view.splashShows()) {
        releaseImages();
        return;
    }
    m_releaseIn = RELEASE_FRAMES;
    const SplashFrame& splash = *ctx.view.splash;
    readImages(splash);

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

void GLSplashPass::releaseImages() {
    // Freed once the frames in flight are done drawing them; a later splash reads them again.
    if (m_logo.image.name.empty() && m_caption.image.name.empty()) return;
    if (m_releaseIn > 0) {
        --m_releaseIn;
        return;
    }
    for (Picture* picture : {&m_logo, &m_shape, &m_glow, &m_caption}) adopt(*picture, {});
}

void GLSplashPass::readImages(const SplashFrame& splash) {
    // Only an ident is lit, so only it names the shape and glow it is drawn from.
    if (splash.logo != m_logo.image) adopt(m_logo, splash.logo);
    if (splash.shape != m_shape.image) adopt(m_shape, splash.shape);
    if (splash.glow != m_glow.image) adopt(m_glow, splash.glow);
    if (splash.caption != m_caption.image) adopt(m_caption, splash.caption);
    for (Picture* picture : {&m_logo, &m_shape, &m_glow, &m_caption}) {
        if (makeTexture(*picture)) break;
    }
}

void GLSplashPass::bindLogo(const SplashFrame& splash, float screen) {
    // Fit the logo inside LOGO_EXTENT of each axis, keeping its proportions; an ident's stands IDENT_HEIGHT tall. An ident is drawn once its shape and glow are up too.
    const bool logo    = m_logo.shown() && (!splash.reveal || (m_shape.shown() && m_glow.shown()));
    const float aspect = logo ? aspectOf(*m_logo.texture) : 1.0f;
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

    m_shader.setUniform4f("u_rect", 0.5f - width * 0.5f, 0.5f - height * 0.5f, width, height);
    m_shader.setUniform1f("u_opacity", splash.opacity);
    m_shader.setUniform1i("u_hasLogo", logo ? 1 : 0);
    if (logo) {
        m_logo.texture->texture().bindSlot(GLBindings::OverlayTextureSlots::SPLASH_LOGO);
        if (splash.reveal) {
            m_shape.texture->texture().bindSlot(GLBindings::OverlayTextureSlots::SPLASH_SHAPE);
            m_glow.texture->texture().bindSlot(GLBindings::OverlayTextureSlots::SPLASH_GLOW);
            m_shader.setUniform4fv("u_glowRect", glowRect());
        }
    }
    m_shader.setUniform1i("u_ident", splash.reveal ? 1 : 0);
    m_shader.setUniform1f("u_logoAspect", aspect);
    m_shader.setUniform1f("u_time", splash.time);
}

void GLSplashPass::bindCaption(float screen) {
    // The caption's line, centered at the foot, as high as CAPTION_HEIGHT unless that is too wide.
    const bool caption = m_caption.shown();
    const float lineAspect = caption ? aspectOf(*m_caption.texture) : 1.0f;
    const float lineW      = std::min(CAPTION_HEIGHT * lineAspect / screen, CAPTION_WIDEST);
    const float lineH      = lineW * screen / lineAspect;
    m_shader.setUniform4f("u_captionRect", 0.5f - lineW * 0.5f, CAPTION_FOOT, lineW, lineH);
    m_shader.setUniform1i("u_hasCaption", caption ? 1 : 0);
    if (caption) m_caption.texture->texture().bindSlot(GLBindings::OverlayTextureSlots::SPLASH_CAPTION);
}

} // namespace Vkm::Engine
