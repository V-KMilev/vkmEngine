#pragma once

#include <glm/glm.hpp>

#include "vkm_opengl/shader/shader.h"

#include "asset/gl_named_image.h"
#include "core/frame/arrival/loading_frame.h"
#include "pass/gl_pass.h"

namespace Vkm::Engine {

class GLUIPass;

/// The loading screen, while it shows and no splash does: its backdrop (LoadingFrame::backdrop) and over it its steps and words (RenderView::cover).
class GLLoadingPass : public GLPass {
    public:
        /**
         * @brief Draws the steps and words through @p ui, which it borrows.
         *
         * @param ui The backend's UI pass; outlives this.
         */
        explicit GLLoadingPass(GLUIPass& ui);
        ~GLLoadingPass() override;

        GLLoadingPass(const GLLoadingPass& other) = delete;
        GLLoadingPass& operator=(const GLLoadingPass& other) = delete;

        GLLoadingPass(GLLoadingPass && other) = delete;
        GLLoadingPass& operator=(GLLoadingPass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

        /// The one picture it holds, the backdrop's, from the frame that names it, whether or not the screen shows.
        GLNamedImage& picture() { return m_picture; }

        /// Whether its picture is still being read or put up.
        bool pending() const { return m_picture.making(); }

    private:
        /// Draw @p loading's backdrop over the viewport.
        void drawBackdrop(GLFrameContext& ctx, const LoadingFrame& loading);

        /**
         * @brief What takes the viewport's uv to @p picture's, placed as @p backdrop says.
         *
         * @param backdrop It fills the viewport, or stands in its box.
         * @param picture  Its size, in texels.
         * @param viewport In pixels.
         * @return xy a scale, zw an offset.
         */
        static glm::vec4 pictureUV(
            const LoadingBackdrop& backdrop,
            const glm::vec2& picture,
            const glm::vec2& viewport
        );

    private:
        GLUIPass&           m_ui;
        Vkm::OpenGL::Shader m_shader;  ///< shaders/opengl/overlay/loading
        GLNamedImage        m_picture;
};

} // namespace Vkm::Engine
