#pragma once

#include <algorithm>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <utility>

#include "vkm_opengl/texture/texture.h"
#include "vkm_opengl/texture/texture_view.h"

#include "asset/gl_upload_sizes.h"
#include "core/frame_job.h"
#include "resource/asset/texture_params.h"

namespace Vkm::Engine {

/**
 * @brief The textures out of use, each freed once no frame in flight reads it, and one a frame at the most.
 *
 * A texture's deletion may hold the driver for a frame.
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
        /**
         * @brief Take @p texture, with @p view where it is read through one.
         *
         * Nothing where it holds none.
         */
        void add(Vkm::OpenGL::Texture && texture, Vkm::OpenGL::TextureView && view = {}) {
            if (texture.id() == 0) return;
            m_spent.push_back({std::move(texture), std::move(view)});
            ++m_added;
        }

        /// Take the texture that @p owner holds, if any, and leave it empty.
        void retire(std::unique_ptr<Vkm::OpenGL::Texture>& owner) {
            if (owner) add(std::move(*owner));
            owner.reset();
        }

        /// End a frame: a texture added RETIRE_FRAMES frame ends ago is due, and the next frame may free one.
        void endFrame() {
            for (Spent& spent : m_spent) spent.framesLeft -= std::min(spent.framesLeft, 1u);
            m_freed = false;
        }

        /// Whether a texture is due, though this frame may have freed one.
        bool due() const { return !m_spent.empty() && m_spent.front().framesLeft == 0; }

        /// How many it holds, due or not.
        uint32_t count() const { return static_cast<uint32_t>(m_spent.size()); }

        /// How many were ever added to it.
        uint64_t added() const { return m_added; }

        /// How many of the first @p mark that were added (added()) are still to be freed.
        uint32_t leftUpTo(uint64_t mark) const {
            const uint64_t freed = m_added - m_spent.size();
            return static_cast<uint32_t>(mark - std::min(mark, freed));
        }

        /// The oldest texture out of use that is due to be freed, in its texels; none where this frame freed one.
        std::optional<FrameJob::Piece> next() {
            if (m_freed || !due()) return std::nullopt;
            return FrameJob::Piece{0, texelsOf(m_spent.front().texture), false};
        }

        /**
         * @brief Free that texture.
         *
         * @return Its texels.
         */
        uint64_t run(uint64_t) {
            const uint64_t texels = texelsOf(m_spent.front().texture);
            m_spent.pop_front();
            m_freed = true;
            return texels;
        }

    private:
        struct Spent {
            Vkm::OpenGL::Texture     texture;
            Vkm::OpenGL::TextureView view;
            uint32_t                 framesLeft = RETIRE_FRAMES;  ///< The frames' ends till no frame in flight reads it.
        };

        /// The texels of every level and layer of @p texture.
        static uint64_t texelsOf(const Vkm::OpenGL::Texture& texture) {
            uint64_t texels = 0;
            for (uint32_t level = 0; level < texture.shape().levels; ++level) {
                texels += uint64_t{mipExtent(texture.width(), level)} * mipExtent(texture.height(), level) * texture.layers(level);
            }
            return texels;
        }

    private:
        std::deque<Spent> m_spent;          ///< The oldest first.
        uint64_t          m_added = 0;      ///< See added().
        bool              m_freed = false;  ///< Whether this frame freed one.
};

} // namespace Vkm::Engine
