#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "system/render/editor_render_hooks.h"

#include "editor/gl_preview.h"
#include "frame/gl_gpu_timer.h"
#include "gl_backend.h"

namespace Vkm::OpenGL {
    class Texture;
}

namespace Vkm::Engine {

/**
 * @brief GLBackend with what only authoring asks of it (EditorRenderHooks): the previews, ImGui's renderer and the rest.
 *
 * Its own target (vkm_backend_gl_editor), so a game links none of it.
 */
class GLEditorBackend final : public GLBackend, public EditorRenderHooks {
    public:
        GLEditorBackend();
        ~GLEditorBackend() override;

        GLEditorBackend(const GLEditorBackend& other) = delete;
        GLEditorBackend& operator=(const GLEditorBackend& other) = delete;

        GLEditorBackend(GLEditorBackend && other) = delete;
        GLEditorBackend& operator=(GLEditorBackend && other) = delete;

    public:
        EditorRenderHooks* editorHooks() override { return this; }

        /// Draws the frame, after noting what a preview borrows from it: its tonemap, and its key light and sky.
        void render(const RenderView& view, const ResourceManager& resources) override;

        GpuTextureId renderPreview(const PreviewRequest& request, const ResourceManager& resources) override;
        GpuTextureId uploadPicture(uint64_t key, uint32_t side, const std::vector<uint8_t>& pixels) override;
        GpuTextureId renderTexturePicture(
            const TexturePictureRequest& request,
            const ResourceManager& resources
        ) override;
        bool         readPicture(uint64_t key) override;
        bool         collectPicture(PictureRead& read) override;
        uint64_t     previewLook(bool sky) const override;
        GpuTextureId previewTexture(uint64_t key) const override;
        void         releasePreview(uint64_t key) override;
        void         releaseAllPreviews() override;
        GpuTimer*    pictureTimer() override { return &m_pictureTimer; }

        BakedLightSize bakedLight() const override {
            const uint32_t pages = lightmaps().pageCount();
            return {pages, pages * GLLightmaps::pageBytes(), bakedDetail()};
        }

        GpuTextureId  chromeImage(const std::string& path) override;
        UploadedImage engineImage(const EngineImage& image) override;

        std::function<uint32_t()> lookAtShaders() override;

        void initImGui(Platform::Window& window) override;
        void beginImGuiFrame() override;
        void renderImGui(ImDrawData* data) override;
        void shutdownImGui() override;

    private:
        GLPreview    m_preview;
        PreviewScene m_look;  ///< The last frame's light and tonemap, which a preview takes.
        GLGpuTimer   m_pictureTimer;

        std::unordered_map<std::string, std::unique_ptr<Vkm::OpenGL::Texture>> m_chromeImages;  ///< By path, uploaded once and kept across a project open; null for one that did not decode.
        std::unordered_map<std::string, std::unique_ptr<GLImage>>              m_engineImages;  ///< By name, read once for the program's life.
};

} // namespace Vkm::Engine
