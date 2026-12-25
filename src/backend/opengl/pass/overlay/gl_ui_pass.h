#pragma once

#include <memory>

#include "vkm_opengl/shader/shader.h"

#include "pass/gl_pass.h"

namespace Vkm::OpenGL {
    class Texture;
    class VertexArray;
}

namespace Vkm::Engine {

struct UIRect;
struct UIDrawData;
struct TextureAsset;
template <typename ResourceType> struct Handle;

/**
 * @brief Draws the game's UI (RenderView::ui) over the composited scene, alpha-blended, each command scissored to its rect.
 *
 * GLLoadingPass draws the loading screen's steps and words (RenderView::cover) through draw().
 */
class GLUIPass : public GLPass {
    public:
        GLUIPass();
        ~GLUIPass() override;

        GLUIPass(const GLUIPass& other) = delete;
        GLUIPass& operator=(const GLUIPass& other) = delete;

        GLUIPass(GLUIPass && other) = delete;
        GLUIPass& operator=(GLUIPass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

        /**
         * @brief Draw @p list as execute() draws the game's UI, leaving the scissor on at the last command's clip.
         *
         * @param ctx  The frame.
         * @param list The draw list; null or empty draws nothing.
         */
        void draw(GLFrameContext& ctx, const UIDrawData* list);

    private:
        /**
         * @brief Bind a command's image to its unit, and say whether it is stored as sRGB.
         *
         * @param ctx   For the texture table.
         * @param image The run's image; empty when nothing in it samples one.
         */
        void bindImage(GLFrameContext& ctx, const Handle<TextureAsset>& image);

        /**
         * @brief Set the scissor box from a command's viewport-local clip rect.
         *
         * @param ctx  For the viewport rect the clip is relative to.
         * @param clip Clip rect in UI pixels, top-left origin.
         */
        void setScissorRect(GLFrameContext& ctx, const UIRect& clip) const;

    private:
        Vkm::OpenGL::Shader                       m_shader;
        std::unique_ptr<Vkm::OpenGL::VertexArray> m_vao;  ///< The formats; the frame's stream holds the vertices.

        std::unique_ptr<Vkm::OpenGL::Texture> m_noAtlas;  ///< One texel of zero distance, bound where a command has no atlas: a glyph whose atlas is not up draws nothing, and solids still draw.
};

} // namespace Vkm::Engine
