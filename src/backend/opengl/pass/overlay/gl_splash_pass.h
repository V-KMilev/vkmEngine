#pragma once

#include <array>
#include <cstdint>

#include <glm/glm.hpp>

#include "vkm_opengl/shader/shader.h"

#include "asset/gl_named_image.h"
#include "core/frame/splash_frame.h"
#include "pass/gl_pass.h"

namespace Vkm::Engine {

/**
 * @brief Draws the startup logo over black, covering everything under it, and its caption, if it has one, small at the foot of the screen.
 */
class GLSplashPass : public GLPass {
    public:
        /// Compile the program.
        GLSplashPass();
        ~GLSplashPass() override;

        GLSplashPass(const GLSplashPass& other) = delete;
        GLSplashPass& operator=(const GLSplashPass& other) = delete;

        GLSplashPass(GLSplashPass && other) = delete;
        GLSplashPass& operator=(GLSplashPass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

        /// The images it holds while the splash shows, the logo first.
        std::array<GLNamedImage*, 4> images() { return {&m_logo, &m_shape, &m_glow, &m_caption}; }

        /// Whether an image the splash shows is still being read or put up.
        bool pending() const;

    private:
        /// Set the logo's rectangle on a surface of aspect @p screen, its images and the ident's time.
        void bindLogo(const SplashFrame& splash, float screen);

        /// Set the caption's line, centered at the foot of a surface of aspect @p screen, and its image.
        void bindCaption(float screen);

        /**
         * @brief Bind @p image's page to @p unit and set @p layer, the uniform that names its layer of it.
         *
         * Only while it is shown.
         */
        void bindImage(const GLNamedImage& image, const char* layer, uint32_t unit);

        /// What takes the logo's uv to its glow's: xy a scale, zw an offset.
        glm::vec4 glowRect() const;

    private:
        static constexpr float GLOW_SCALE = 8.0f;   ///< The ident's glow file is its coverage at this share of its logo's size...
        static constexpr float GLOW_PAD   = 48.0f;  ///< ...padded by this many of its texels on each side.

        Vkm::OpenGL::Shader m_shader;
        GLNamedImage        m_logo;
        GLNamedImage        m_shape;              ///< An ident's.
        GLNamedImage        m_glow;               ///< An ident's.
        GLNamedImage        m_caption;
        bool                m_logoDrawn = false;  ///< Whether the last frame drew the logo.
};

} // namespace Vkm::Engine
