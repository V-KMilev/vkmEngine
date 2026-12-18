#pragma once

#include <array>
#include <cstdint>
#include <memory>

#include <glm/vec2.hpp>

#include "vkm_opengl/target/frame_buffer.h"
#include "vkm_opengl/texture/multisample_texture.h"
#include "vkm_opengl/texture/texture.h"

namespace Vkm::Engine {

/**
 * @brief An off-screen target: HDR color and sampleable depth in one FBO, and for the scene the G-buffer, the sky shut out of each surface and the reflection inputs.
 *
 * The layout is fixed at construction. With samples > 1 every attachment is multisample, and GLResolvePass fills a single-sample target for the screen-space passes.
 */
class GLTarget {
    public:
        /**
         * @brief What attachments this target carries. A pass needing depth samples the scene target's, so `Color` carries none.
         */
        enum class Layout {
            Color,       ///< Color only.
            Depth,       ///< Sampleable depth only: a copy of another target's.
            ColorDepth,  ///< Color + sampleable depth.
            Scene,       ///< Both, plus the G-buffer, the sky shut out of each surface and the reflection inputs.
        };

        /**
         * @brief One image a target can carry, in the order a Scene target attaches them. Every layout but Depth carries a prefix of this list.
         */
        enum class Attachment {
            Color,          ///< Color 0: the lit HDR color, or a color-only target's image.
            Depth,          ///< The sampleable depth.
            GBuffer,        ///< Color 1: oct view normal.
            SkyShut,        ///< Color 4: the share of the sky the fixed meshes shut out of each surface (1 - lightmapSky), 0 where open.
            ReflectWeight,  ///< Color 2: the environment reflection's weight (rgb) and roughness (a).
            ReflectEnv,     ///< Color 3: that weight times the environment radiance.
            Count,
        };

        /// A rectangle of a target's pixels: its lower-left corner, and the corner past its upper right.
        struct PixelBox {
            glm::ivec2 low{0};
            glm::ivec2 high{0};
        };

        /**
         * @brief Builds an unallocated target of @p layout; resize() gives it storage.
         *
         * @param layout      Which attachments it will carry, for its whole life.
         * @param colorFormat The color's sized format: HDR by default.
         */
        explicit GLTarget(Layout layout, GLenum colorFormat = GL_RGBA16F);
        ~GLTarget();

        GLTarget(const GLTarget& other) = delete;
        GLTarget& operator=(const GLTarget& other) = delete;

        GLTarget(GLTarget && other) = delete;
        GLTarget& operator=(GLTarget && other) = delete;

    public:
        /**
         * @brief Allocates the attachments at this size and sample count. Nothing changes when nothing differs, so a pass may call it every frame.
         *
         * @param width         Width in pixels; zero allocates nothing.
         * @param height        Height in pixels; zero allocates nothing.
         * @param samples       Per-pixel samples, clamped to what the driver holds for every carried format.
         * @param reflectInputs Whether a Scene target carries the reflection inputs; other layouts ignore it.
         */
        void resize(uint32_t width, uint32_t height, uint32_t samples, bool reflectInputs);

        /**
         * @brief Allocates at this size, keeping the last sample count and attachments.
         *
         * @param width  Width in pixels; zero allocates nothing.
         * @param height Height in pixels; zero allocates nothing.
         */
        void resize(uint32_t width, uint32_t height);

        /**
         * @brief Frees the attachment storage and keeps the FBO; the next resize allocates again.
         */
        void release();

        /**
         * @brief Binds for drawing into color 0.
         */
        void bind();

        /**
         * @brief Binds for blending into color 0 alone, so a pass may sample this target's depth and G-buffer while it draws.
         */
        void bindColorAlone();

        /**
         * @brief Binds color, and the reflection inputs while carried, at fragment outputs 0, 2 and 3.
         */
        void bindForwardPass();

        /**
         * @brief Binds what the forward pass's surfaces write: bindForwardPass's, and the sky shut out of each at fragment output 4.
         */
        void bindSurfacePass();

        /**
         * @brief Binds for writing depth and the G-buffer: color 1 is the only color drawn.
         */
        void bindGBufferPass();

        /**
         * @brief Clears every color attachment and the depth, for a new frame.
         */
        void clearForFrame();

        /// Clears the depth to the eye's far plane, inside the scissor where it is on. No color is cleared.
        void clearDepth();

        /**
         * @brief Binds one attachment to a texture unit: a multisample one as GL_TEXTURE_2D_MULTISAMPLE. Nothing binds for an uncarried attachment, or before storage exists.
         *
         * @param attachment Which image.
         * @param slot       Texture unit to bind it to.
         */
        void bindTexture(Attachment attachment, uint32_t slot) const;

        /**
         * @brief Binds one attachment to an image unit for a compute pass. Nothing binds for a multisample target or an uncarried attachment.
         *
         * @param attachment Which image.
         * @param unit       Image unit the shader names.
         * @param access     GL_READ_ONLY, GL_WRITE_ONLY or GL_READ_WRITE.
         */
        void bindImage(Attachment attachment, uint32_t unit, GLenum access) const;

        /**
         * @brief Copies @p src's color into this target, both the scene's size.
         *
         * @param src The target copied from, resolved if it is multisample.
         * @param box The pixels copied, the same in both; the rest keep what they held.
         */
        void blitColorFrom(const GLTarget& src, const PixelBox& box);

        /**
         * @brief Copies @p src's depth into this target, both the scene's size: one sample of each multisample pixel. For a pass that samples the depth of the target it draws into.
         *
         * @param src The target copied from.
         * @param box The pixels copied, the same in both; the rest keep what they held.
         */
        void blitDepthFrom(const GLTarget& src, const PixelBox& box);

        /// Every pixel of this target.
        PixelBox pixels() const { return {glm::ivec2(0), glm::ivec2(m_width, m_height)}; }

        /**
         * @brief Sample count in effect (1 = single-sample).
         *
         * @return The clamped sample count.
         */
        uint32_t samples() const { return m_samples; }

        /**
         * @brief Whether this target carries the reflection inputs now.
         *
         * @return True for a Scene target whose last resize() asked for them.
         */
        bool hasReflectInputs() const { return carries(Attachment::ReflectWeight); }

    private:
        static constexpr size_t ATTACHMENT_COUNT = static_cast<size_t>(Attachment::Count);

        /// Whether this target's layout carries @p attachment.
        bool carries(Attachment attachment) const;

        /**
         * @brief One attachment's storage: the single-sample texture, or the multisampled one while the target is multisampled.
         */
        struct Image {
            Vkm::OpenGL::Texture            single;
            Vkm::OpenGL::MultisampleTexture multi;
        };

        /// Frees @p attachment's storage, which every framebuffer holding it lets go of.
        void detach(Attachment attachment);

        /// Allocates @p attachment at the target's size and samples, and attaches it.
        void allocate(Attachment attachment);

        /**
         * @brief Binds the FBO to draw into @p buffers, sized to the viewport.
         *
         * @param buffers Draw buffers, indexed by fragment output location.
         * @param count   How many of them.
         */
        void bindDrawing(const GLenum* buffers, uint32_t count);

        /// Copies @p box of @p src's @p mask into this target's at the same pixels.
        void blitFrom(const GLTarget& src, const PixelBox& box, GLbitfield mask);

        /**
         * @brief Binds the FBO with @p buffers as its draw buffers.
         *
         * @param buffers Draw buffers, indexed by fragment output location.
         * @param count   How many of them, at most five.
         */
        void bindDrawBuffers(const GLenum* buffers, uint32_t count);

    private:
        uint32_t m_width            = 0;
        uint32_t m_height           = 0;
        uint32_t m_samples          = 1;
        uint32_t m_requestedSamples = 1;  ///< What resize() was last asked for, before the clamp.
        bool     m_reflectInputs    = false;
        Layout   m_layout           = Layout::Color;
        GLenum   m_colorFormat      = GL_RGBA16F;

        Vkm::OpenGL::FrameBuffer m_fbo{"target.fbo"};
        Vkm::OpenGL::FrameBuffer m_colorFbo{"target.colorFbo"};  ///< The color attachment alone (bindColorAlone).

        std::array<Image, ATTACHMENT_COUNT> m_images;  ///< Empty where not carried or not allocated.

};

} // namespace Vkm::Engine
