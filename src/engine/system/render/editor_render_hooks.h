#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "core/frame/camera_data.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/material_asset.h"
#include "system/render/data/light_data.h"
#include "system/render/render_backend.h"

struct ImDrawData;

namespace Vkm::Engine {

class GpuTimer;
class ResourceManager;
struct EngineImage;

/// One mesh a preview draws: with what, where in the preview's own space, and how it is posed.
struct PreviewDraw {
    MeshHandle             mesh;
    MaterialHandle         material;
    glm::mat4              model = glm::mat4(1.0f);
    std::vector<glm::mat4> bones = {};               ///< Its skin palette (PoseBuffer::palette); empty draws the bind pose.
    glm::vec3              color = glm::vec3(1.0f);  ///< Its Mesh::color.
};

/// What a preview's meshes stand against, in display values (each channel 0 to 1, as the screen shows it).
struct PreviewBackdrop {
    glm::vec3 edge{0.0f};   ///< At the picture's edges.
    glm::vec3 glow{0.0f};   ///< Behind the meshes, to set a dark mesh off from the edge.
    glm::vec3 floor{0.0f};  ///< The floor under them, where one is drawn.
};

/**
 * @brief One editor preview: meshes with their materials, seen by a camera, lit by lights, on a backdrop or under the scene's sky.
 *
 * Rendering the same key again overwrites its cached target. The editor frames and lights it (src/editor/preview/preview_framing.h).
 */
struct PreviewRequest {
    uint64_t                 key    = 0;      ///< Identifies the cached target.
    uint32_t                 width  = 256;    ///< Pixels.
    uint32_t                 height = 256;    ///< Pixels.
    std::vector<PreviewDraw> draws;
    CameraData               camera;          ///< In the preview's own space, as CameraData::from makes it.
    std::vector<LightData>   lights;          ///< Cast no shadow. Under the sky they light only where the scene has no sun.
    PreviewBackdrop          backdrop;        ///< Shown under the sky too, until the sky is baked.
    bool                     sky    = false;  ///< Lit by the scene's sky and sun, with no floor, instead of the backdrop and the studio room.
};

/**
 * @brief A texture's picture (EditorRenderHooks::renderTexturePicture): which part of its image, which of its channels, and over what.
 *
 * Colors are display values, as PreviewBackdrop's.
 */
struct TexturePictureRequest {
    uint64_t      key    = 0;                    ///< Identifies the cached target.
    uint32_t      width  = 256;                  ///< Pixels.
    uint32_t      height = 256;                  ///< Pixels.
    TextureHandle texture;
    glm::vec4     rect{0.0f, 0.0f, 1.0f, 1.0f};  ///< The image's UV at the picture's lower left corner (x, y) and its upper right (z, w); outside 0 to 1 is no image.
    glm::bvec4    channels{true};                ///< Red, green, blue and alpha shown; with alpha hidden the image is opaque.
    glm::vec2     checks{1.0f};                  ///< The checker's squares across and down the image, which its alpha shows against.
    glm::vec3     checkDark{0.0f};               ///< The checker's two shades.
    glm::vec3     checkLight{0.0f};
    glm::vec4     around{0.0f};                  ///< Outside the image, alpha included. Zero alpha lets what the picture is laid over show.
};

/// A preview's picture read back from the GPU (EditorRenderHooks::readPicture).
struct PictureRead {
    uint64_t             key  = 0;  ///< The preview key it was read from.
    uint32_t             side = 0;  ///< Its edge, in pixels.
    std::vector<uint8_t> pixels;    ///< side x side RGBA8 in display values, rows bottom-up, as EditorRenderHooks::uploadPicture takes them.
};

/**
 * @brief A GPU texture, as an opaque id the UI layer can hand back to the backend.
 *
 * Only the backend reads it; 0 is no texture. 64 bits, as ImGui's ImTextureID, so any backend's handle fits.
 */
using GpuTextureId = uint64_t;

/**
 * @brief An uploaded image the editor draws (EditorRenderHooks::engineImage).
 *
 * Its size gives the shape it is drawn at.
 */
struct UploadedImage {
    GpuTextureId texture = 0;  ///< 0 where it could not be read.
    glm::uvec2   size{0};      ///< Level 0's, in texels.
};

/// The memory the world's baked light takes (EditorRenderHooks::bakedLight).
struct BakedLightSize {
    uint32_t pages  = 0;
    uint64_t bytes  = 0;     ///< Of GPU memory, all the pages.
    float    detail = 0.0f;  ///< Texels a meter; under BakedLightSettings::detail where the pages would not hold that.
};

/**
 * @brief What a backend may offer an authoring tool beyond drawing the frame.
 *
 * Pictures of assets and textures, the chrome's images, shader reloads and the editor's ImGui renderer. A backend's editor half implements it and returns itself from RenderBackend::editorHooks(), so a game's backend links none of it; the editor will not start without it.
 */
class EditorRenderHooks {
    public:
        EditorRenderHooks() = default;
        virtual ~EditorRenderHooks() = default;

        EditorRenderHooks(const EditorRenderHooks& other) = delete;
        EditorRenderHooks& operator=(const EditorRenderHooks& other) = delete;

        EditorRenderHooks(EditorRenderHooks && other) = delete;
        EditorRenderHooks& operator=(EditorRenderHooks && other) = delete;

    public:
        /**
         * @brief Draws @p request offscreen and returns the texture to display.
         *
         * @param request   What to draw.
         * @param resources Resolves the request's handles.
         * @return The rendered preview, or 0 when it could not draw one.
         */
        virtual GpuTextureId renderPreview(
            const PreviewRequest& request,
            const ResourceManager& resources
        ) = 0;

        /**
         * @brief Keeps pixels made on the CPU as @p key's picture, as a preview's is kept: what a thumbnail with no stage shows.
         *
         * @param key    The preview key it is kept under, in place of any picture there before.
         * @param side   Their edge, in pixels: they are square.
         * @param pixels side x side RGBA8 in display values, rows bottom-up.
         * @return The picture.
         */
        virtual GpuTextureId uploadPicture(
            uint64_t key,
            uint32_t side,
            const std::vector<uint8_t>& pixels
        ) = 0;

        /**
         * @brief Draws a texture into the request's picture: a color image encoded for the display, data as stored.
         *
         * @param request   What to show, and how. Its texture is uploaded if it is not yet.
         * @param resources Resolves the texture.
         * @return The picture, or 0 while the texture has no pixels yet.
         */
        virtual GpuTextureId renderTexturePicture(
            const TexturePictureRequest& request,
            const ResourceManager& resources
        ) = 0;

        /**
         * @brief Starts reading @p key's picture back without waiting for the GPU; collectPicture hands it over.
         *
         * @param key A preview key holding a square picture.
         * @return False, reading nothing, when it holds none or every reader is busy.
         */
        virtual bool readPicture(uint64_t key) = 0;

        /**
         * @brief Hands over a picture readPicture started, once the GPU has written it.
         *
         * @param read Replaced with its key, its edge and its pixels.
         * @return False while none is back.
         */
        virtual bool collectPicture(PictureRead& read) = 0;

        /**
         * @brief A digest of what a preview borrows from the scene: the tonemap, and under the scene's sky its light too.
         *
         * A preview drawn under another digest is stale, though its asset is not.
         *
         * @param sky Whether the preview stands under the scene's sky (PreviewRequest::sky).
         * @return The digest; it changes when the tonemap does, and under the sky when the light, sky strength or exposure does, or when another baked sky lands.
         */
        virtual uint64_t previewLook(bool sky) const = 0;

        /**
         * @brief The texture last rendered for @p key, without rendering one.
         *
         * @param key The key its request was made under (PreviewRequest).
         * @return That preview, or 0 if there is none.
         */
        virtual GpuTextureId previewTexture(uint64_t key) const = 0;

        /**
         * @brief Drops the cached target held for @p key.
         *
         * @param key An unknown key is a no-op.
         */
        virtual void releasePreview(uint64_t key) = 0;

        /**
         * @brief Drops every cached preview target.
         *
         * For when the asset graph is replaced, as keys made from handles then mean other assets.
         */
        virtual void releaseAllPreviews() = 0;

        /**
         * @brief The timer of the previews' work, for one FrameLane.
         *
         * Null where none times it.
         */
        virtual GpuTimer* pictureTimer() = 0;

        /// The size of the baked light of the last frame's world, or of the bake under way.
        virtual BakedLightSize bakedLight() const = 0;

        /**
         * @brief Uploads an image read by path, for what no asset folder serves, such as a project's icon on the start screen.
         *
         * Cached by path. Held as display values, rows bottom-up.
         *
         * @param path Absolute path to an image on disk.
         * @return Its id, or 0 when it could not be decoded.
         */
        virtual GpuTextureId chromeImage(const std::string& path) = 0;

        /**
         * @brief The engine's own image @p image (EngineImages), uploaded once, such as the editor's mark.
         *
         * Read as its entry says; the editor's are display values.
         *
         * @param image One of EngineImages.
         * @return Its texture and size; no texture when the engine's folder does not serve it.
         */
        virtual UploadedImage engineImage(const EngineImage& image) = 0;

        /**
         * @brief Looks which shader sources changed on disk since the last look.
         *
         * It asks the disk about every one, which a frame must not wait for, so call it off the main thread, one look at a time.
         *
         * @return What to call next, on the main thread. It recompiles the shaders that read a changed source, and answers how many. A failing edit keeps the old program and logs. Never empty; without sources on disk it recompiles none.
         */
        virtual std::function<uint32_t()> lookAtShaders() = 0;

        /**
         * @brief Starts ImGui's renderer on @p window, and ImGui's platform half, which is started for a graphics API.
         *
         * Pairs with shutdownImGui().
         *
         * @param window The window the editor draws into.
         */
        virtual void initImGui(Platform::Window& window) = 0;

        /// Begins the renderer's half of an ImGui frame, before the platform's and ImGui's own.
        virtual void beginImGuiFrame() = 0;

        /**
         * @brief Draws ImGui's finished frame into the window, and each panel dragged out of it into its own.
         *
         * @param data ImGui::GetDrawData() after ImGui::Render().
         */
        virtual void renderImGui(ImDrawData* data) = 0;

        /// Stops the renderer and the platform half that initImGui() started.
        virtual void shutdownImGui() = 0;
};

} // namespace Vkm::Engine

