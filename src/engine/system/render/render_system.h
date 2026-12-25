#pragma once

#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "core/system.h"
#include "system/render/decal_table.h"
#include "system/render/named_texture.h"
#include "system/render/render_backend.h"
#include "system/render/render_view.h"
#include "system/render/screenshot.h"

namespace Vkm::Engine {

/**
 * @brief Builds the RenderView each frame from Visibility's product and hands it to the backend it owns.
 *
 * Nothing here is API-specific.
 */
class RenderSystem : public System {
    public:
        RenderSystem() = default;
        ~RenderSystem() override = default;

        RenderSystem(const RenderSystem& other) = delete;
        RenderSystem& operator=(const RenderSystem& other) = delete;

        RenderSystem(RenderSystem && other) = delete;
        RenderSystem& operator=(RenderSystem && other) = delete;

    public:
        /// Hands the frame the backend, for the systems ahead of this one that ask what it holds (FrameContext::uploads), and for the Engine, which tells it how far a frame is (FrameContext::presents).
        void init(FrameContext& ctx) override;

        /**
         * @brief Draws the frame, where there is a backend, and then frees the pixels that setFreesPixels asks it to.
         *
         * @param ctx The frame: its scene, Visibility product and window.
         */
        void update(FrameContext& ctx) override;

        /// Writes every screenshot still being read or written, waiting for each, as a closing host needs.
        void shutdown(FrameContext& ctx) override;

        /**
         * @brief Brings a backend up against the window and draws through it.
         *
         * Called once at startup, with the window's API context current. Throws std::runtime_error when init fails, so the host exits rather than run a black window.
         *
         * @param backend The backend to install.
         * @param window  The window it draws into; null where the host shows nothing.
         */
        void setBackend(std::unique_ptr<RenderBackend> backend, Platform::Window* window);

        /**
         * @brief Whether a texture's CPU pixels are freed once nothing is left to read them: the backend has its own copy, or there is no backend.
         *
         * For a host that never reads pixels itself. Only textures as their file gave them (Resource::isAsRead) are freed; one made or changed in code keeps its pixels, as its maker may write them again.
         *
         * @param frees Whether to free them.
         */
        void setFreesPixels(bool frees) { m_freesPixels = frees; }

        /**
         * @brief The active backend, or nullptr before setBackend().
         *
         * @return The backend (non-owning), or nullptr.
         */
        RenderBackend* backend() const { return m_backend.get(); }

    private:
        /**
         * @brief Builds the frame's RenderView and draws it.
         *
         * Also starts reading back a frame Graphics::saveScreenshot asked for, and has each read that landed written on a worker.
         *
         * @param ctx The frame, with a Visibility product.
         */
        void draw(FrameContext& ctx);

        /**
         * @brief Starts reading back the frame the backend just drew, written to @p path once it lands.
         *
         * @param path From the game's request: a `.png`, or a `.rgb` for its bare rows.
         */
        void readScreenshot(std::string path);

        /**
         * @brief Hands each finished read to the writer, oldest first.
         *
         * @param wait Waits for the reads still on their way, instead of leaving them for a later frame.
         */
        void writeFinishedScreenshots(bool wait);

        /**
         * @brief Frees the CPU pixels of each texture that is as its file gave it, once the backend has uploaded its version, or at once with no backend.
         *
         * @param resources The graph whose textures lose their CPU pixels.
         */
        void freePixels(ResourceManager& resources) const;

        /// Put the backend's times into ctx.times: what the GPU took for a frame, and the latency.
        void putTimes(FrameContext& ctx) const;

    private:
        std::unique_ptr<RenderBackend> m_backend;

        RenderSettings m_drawnWith;  ///< What m_view.settings names.
        RenderView     m_view;
        DecalTable     m_decals;     ///< The scene's decals as m_view.build() last saw them, so that a frame writes only those that changed.

        std::deque<std::string> m_reading;   ///< Each screenshot's path, in the order its frame was read.
        ScreenshotWriter        m_screenshots;
        NamedTexture            m_skyImage;  ///< The image the scene's sky names.
        NamedTexture            m_grading;   ///< The strip the settings grade by.

        bool m_freesPixels = false;
};

} // namespace Vkm::Engine
