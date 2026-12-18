#pragma once

#include <cstdint>
#include <future>
#include <memory>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/stream_ring.h"
#include "vkm_opengl/shader/shader.h"

#include "asset/gl_image.h"
#include "core/frame/splash_frame.h"
#include "pass/gl_pass.h"
#include "resource/asset/texture_asset.h"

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

        /// Whether an image the splash shows is still being read or uploaded.
        bool pending() const;

    private:
        /// An image the splash draws, read once for the name it was read from.
        struct Picture {
            SplashImage                     image;    ///< What it is of; no name when none is held.
            std::future<TextureAsset>       reading;  ///< Its read on a worker, until it is done.
            TextureAsset                    read;     ///< What the worker read, until its texture is made.
            std::unique_ptr<GLImage>        texture;  ///< Null when none, until made, or one that did not read.

            /// Whether its texture is still in the making: on the worker, or here.
            bool making() const { return reading.valid() || !read.pixelData.empty(); }

            /// Whether it is drawn: read and up.
            bool shown() const { return texture && !making(); }
        };

    private:
        /**
         * @brief Start reading @p image into @p picture on a worker, replacing whatever it held; an image with no name leaves it empty.
         */
        static void adopt(Picture& picture, const SplashImage& image);

        /**
         * @brief Make @p picture's texture from what the worker read of it, once it is done.
         *
         * @return Whether a texture was made.
         */
        static bool makeTexture(Picture& picture);

        /// Free the images once the splash is over and the frames in flight are done drawing them.
        void releaseImages();

        /// Read the images @p splash names that are not yet read, and make one texture a frame of what was.
        void readImages(const SplashFrame& splash);

        /// Set the logo's rectangle on a surface of aspect @p screen, its images and the ident's time.
        void bindLogo(const SplashFrame& splash, float screen);

        /// Set the caption's line, centered at the foot of a surface of aspect @p screen, and its image.
        void bindCaption(float screen);

        /// What takes the logo's uv to its glow's: xy a scale, zw an offset.
        glm::vec4 glowRect() const;

    private:
        static constexpr uint32_t RELEASE_FRAMES = Vkm::OpenGL::StreamRing::FRAMES_IN_FLIGHT;  ///< Frames the images are kept once the splash is over, so freeing them does not wait on the GPU.
        static constexpr float    GLOW_SCALE     = 8.0f;   ///< The ident's glow file is its coverage at this share of its logo's size...
        static constexpr float    GLOW_PAD       = 48.0f;  ///< ...padded by this many of its texels on each side.

        Vkm::OpenGL::Shader m_shader;
        Picture             m_logo;
        Picture             m_shape;              ///< An ident's.
        Picture             m_glow;               ///< An ident's.
        Picture             m_caption;
        uint32_t            m_releaseIn = 0;      ///< Frames before they are freed, once the splash is over.
        bool                m_logoDrawn = false;  ///< Whether the last frame drew the logo.
};

} // namespace Vkm::Engine
