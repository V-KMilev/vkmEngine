#pragma once

#include <cstddef>
#include <cstdint>
#include <future>
#include <optional>
#include <vector>

#include "vkm_opengl/target/frame_buffer.h"
#include "vkm_opengl/texture/texture.h"

#include "core/frame_job.h"
#include "frame/gl_gpu_timer.h"
#include "gl_backend.h"
#include "offline/capture/gl_cube_convolver.h"
#include "resource/asset/texture_asset.h"

namespace Vkm::Engine {

/**
 * @brief The previews' studio: the room an asset is lit by and reflects.
 *
 * Its lights are the editor's, carried by each request.
 *
 * The room is the engine's image (EngineImages::STUDIO), read on a worker, painted into a cube and convolved as an HDR sky is (GLCubeConvolver), in pieces of the frame's work. The image and the painted cube are let go once the room is whole.
 */
class GLStudio {
    public:
        GLStudio();
        ~GLStudio();

        GLStudio(const GLStudio& other) = delete;
        GLStudio& operator=(const GLStudio& other) = delete;

        GLStudio(GLStudio && other) = delete;
        GLStudio& operator=(GLStudio && other) = delete;

    public:
        /**
         * @brief Makes as much of the room as the frame's work leaves time for.
         *
         * @param parts The backend's: the textures' pages, the convolver, the frame's work, and the window, bound again before it returns.
         * @return Whether the room is whole, and bind() has something to bind.
         */
        bool bake(const GLBackend::PreviewParts& parts);

        /// Binds the room where the sky's cubes are read: its irradiance and roughness chain for the forward programs, and the room itself for GLSceneCapture::drawSky.
        void bind() const;

    private:
        static constexpr int ENV_SIZE        = 256;  ///< The room's face, in texels: soft lights, so a small one.
        static constexpr int IRRADIANCE_SIZE = 32;

        static constexpr uint8_t PAINT_METER = GLCubeConvolver::METERS;  ///< The painting's meter, after the convolution's.

    private:
        /// The painting of the room, once its image is read, then the next step of its convolution.
        std::optional<FrameJob::Piece> next();
        uint64_t run(uint64_t most);

        /// Paints @p room, uploaded into @p pages, into the environment cube's six faces.
        void paint(GLCubeConvolver& convolver, GLTexturePages& pages, const TextureAsset& room);

        /// Binds the bake's framebuffer, and the state its draws rely on.
        void bindTarget();

    private:
        std::future<TextureAsset> m_reading;  ///< The room's image, read on a worker until it is painted.

        Vkm::OpenGL::Texture     m_env;  ///< The room as painted, until it is convolved.
        Vkm::OpenGL::Texture     m_irradiance;
        Vkm::OpenGL::Texture     m_prefilter;
        Vkm::OpenGL::FrameBuffer m_fbo{"studio.fbo"};

        std::vector<GLCubeConvolver::Step> m_steps;            ///< The convolution, after the painting.
        size_t                             m_next    = 0;      ///< The next of m_steps; past the last once the room is whole.
        bool                               m_painted = false;  ///< Whether the room is in m_env, its convolution begun.

        const GLBackend::PreviewParts* m_parts = nullptr;  ///< For the lane's run in bake().
        GLGpuTimer                     m_timer;
        FrameLane                      m_lane{&m_timer};   ///< Its one job makes the room (next()).
};

} // namespace Vkm::Engine
