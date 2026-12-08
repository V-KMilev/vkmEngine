#pragma once

#include <algorithm>
#include <cstdint>
#include <deque>
#include <utility>

#include "vkm_opengl/texture/texture.h"
#include "vkm_opengl/texture/texture_view.h"

#include "asset/gl_upload_sizes.h"
#include "resource/asset/texture_params.h"

namespace Vkm::Engine {

/**
 * @brief Textures out of use, each freed once no frame in flight reads it. The owner frees what is due() before it adds another.
 */
class GLSpentTextures {
    public:
        GLSpentTextures() = default;
        ~GLSpentTextures() = default;

        GLSpentTextures(const GLSpentTextures& other) = delete;
        GLSpentTextures& operator=(const GLSpentTextures& other) = delete;

        GLSpentTextures(GLSpentTextures && other) = delete;
        GLSpentTextures& operator=(GLSpentTextures && other) = delete;

    public:
        /// Take @p texture, with @p view where it is read through one.
        void add(Vkm::OpenGL::Texture && texture, Vkm::OpenGL::TextureView && view = {}) {
            m_spent.push_back({std::move(texture), std::move(view)});
        }

        /// End a frame: a texture added RETIRE_FRAMES frame ends ago is due.
        void endFrame() {
            for (Spent& spent : m_spent) spent.framesLeft -= std::min(spent.framesLeft, 1u);
        }

        /// The texels of the oldest texture that is due, every level and layer: what freeOldest() frees. None while none is due.
        uint64_t due() const {
            if (m_spent.empty() || m_spent.front().framesLeft > 0) return 0;
            const Vkm::OpenGL::Texture& texture = m_spent.front().texture;
            uint64_t texels = 0;
            for (uint32_t level = 0; level < texture.shape().levels; ++level) {
                texels += uint64_t{mipExtent(texture.width(), level)} * mipExtent(texture.height(), level) * texture.layers(level);
            }
            return texels;
        }

        /// Free the oldest texture that is due: its texels, none where none is.
        uint64_t freeOldest() {
            const uint64_t texels = due();
            if (texels > 0) m_spent.pop_front();
            return texels;
        }

    private:
        struct Spent {
            Vkm::OpenGL::Texture     texture;
            Vkm::OpenGL::TextureView view;
            uint32_t                 framesLeft = RETIRE_FRAMES;  ///< The frames' ends till no frame in flight reads it.
        };

    private:
        std::deque<Spent> m_spent;  ///< The oldest first.
};

} // namespace Vkm::Engine
