#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/texture/texture.h"
#include "vkm_opengl/texture/texture_view.h"

namespace Vkm::OpenGL {
    class ComputeShader;
}

namespace Vkm::Engine {

/// A texture whose levels compute shaders write one from another, each level also a view of its own, as none may be read through the texture while another is written.
class GLMipChain {
    public:
        /**
         * @brief An empty chain; resize() gives it storage.
         *
         * @param label    The texture's name in a GPU debugger. A level's is the same with "_level" after it.
         * @param format   The texture's sized format.
         * @param filter   How the whole chain is read where it is shrunk, a GL_*_MIPMAP_* filter. A level alone is read by the filter's first half.
         * @param shortest The last level's shorter edge at the least, as mipLevelsDownTo() takes it.
         */
        GLMipChain(std::string label, GLenum format, GLenum filter, uint32_t shortest);
        ~GLMipChain();

        GLMipChain(const GLMipChain& other) = delete;
        GLMipChain& operator=(const GLMipChain& other) = delete;

        GLMipChain(GLMipChain && other) = delete;
        GLMipChain& operator=(GLMipChain && other) = delete;

    public:
        /// Make the chain with this size at level 0, and say whether that was needed: a new one holds no picture yet.
        bool resize(uint32_t width, uint32_t height);

        /// Free the storage; the next resize() makes it again.
        void release();

        /// Run @p shader over every texel of level @p mip, which it writes through image unit 0, bound for @p access.
        void dispatch(const Vkm::OpenGL::ComputeShader& shader, uint32_t mip, GLenum access) const;

        const Vkm::OpenGL::Texture& texture() const { return m_texture; }
        const Vkm::OpenGL::TextureView& level(uint32_t mip) const { return m_levels[mip]; }
        uint32_t levels() const { return m_texture.shape().levels; }

    private:
        std::string m_label;
        GLenum      m_format;
        GLenum      m_filter;
        uint32_t    m_shortest;

        Vkm::OpenGL::Texture                  m_texture;
        std::vector<Vkm::OpenGL::TextureView> m_levels;
};

} // namespace Vkm::Engine
