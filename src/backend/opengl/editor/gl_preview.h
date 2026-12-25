#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/readback_buffer.h"
#include "vkm_opengl/buffer/buffer.h"
#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/target/frame_buffer.h"

#include "editor/gl_studio.h"
#include "gl_backend.h"
#include "gl_screen_triangle.h"

#include "storage/gl_target.h"
#include "frame/gl_camera.h"
#include "frame/light/gl_lights.h"
#include "frame/draw/gl_instance_batcher.h"
#include "frame/draw/gl_lit_draw.h"
#include "frame/gl_object_buffer.h"
#include "frame/gl_skin_palette.h"
#include "pass/post/gl_composite_pass.h"
#include "base/math/aabb.h"
#include "system/render/data/light_data.h"
#include "core/frame/render_objects.h"
#include "io/project/render_settings.h"
#include "resource/asset/texture_params.h"

namespace Vkm::OpenGL {
    class Shader;
    class Texture;
}

namespace Vkm::Engine {

class ResourceManager;
struct PictureRead;
struct PreviewRequest;
struct TexturePictureRequest;

/**
 * @brief What a preview under the scene's sky borrows from the scene, so an asset looks as it will there.
 *
 * A preview in the studio takes the tonemap alone.
 */
struct PreviewScene {
    std::optional<LightData> sun;                                       ///< The key light, shadowless; a scene with none takes the request's lights under its sky.
    float                    skyIntensity = 1.0f;                       ///< Environment's sky.intensity.
    Tonemap                  tonemap      = RenderSettings{}.tonemap;
    float                    exposure     = RenderSettings{}.exposure;  ///< In stops.
};

/**
 * @brief Renders editor previews offscreen: a material on a shape, a mesh, a model's meshes.
 *
 * A request's meshes stand in the studio's room (GLStudio) with a pool of light and a contact shadow under them, or in the scene's sky and sun with no ground. They draw through drawLit into an HDR target at twice the picture's size, are tonemapped by the project's operator, then are laid over the backdrop and reduced into the key's own texture (shaders/opengl/editor/stage). It rebinds the camera UBO and lights SSBO, so it runs outside the frame's passes. Its programs and targets are built on the first request.
 */
class GLPreview {
    public:
        GLPreview();
        ~GLPreview();

        GLPreview(const GLPreview& other) = delete;
        GLPreview& operator=(const GLPreview& other) = delete;

        GLPreview(GLPreview && other) = delete;
        GLPreview& operator=(GLPreview && other) = delete;

    public:
        /**
         * @brief Renders @p req into its per-key target.
         *
         * @param parts     The backend's, drawn with: the mirror, the stream, the scene's sky and the convolver the studio is made with.
         * @param scene     The tonemap, and what a preview under the scene's sky takes of the scene.
         * @param req       What to draw, at what size, under which key.
         * @param resources Resolves the request's handles.
         * @return The LDR texture id, or 0 while assets are missing or the studio is being made.
         */
        uint32_t render(
            const GLBackend::PreviewParts& parts,
            const PreviewScene& scene,
            const PreviewRequest& req,
            const ResourceManager& resources
        );

        /**
         * @brief Lays @p pixels as @p key's picture, with its levels.
         *
         * @param key    The request key.
         * @param side   Their edge, in pixels.
         * @param pixels side x side RGBA8, rows bottom-up.
         * @return The picture's texture id, or 0 when the pixels are not side x side.
         */
        uint32_t upload(uint64_t key, uint32_t side, const std::vector<uint8_t>& pixels);

        /**
         * @brief Draws @p image into the request's key's picture as the request shows it (shaders/opengl/editor/swatch).
         *
         * @param parts   The backend's, drawn with.
         * @param request Which part of the image, which channels, and over what.
         * @param image   The request's texture, mirrored: its page and layer.
         * @param usage   What its texels mean: a color is encoded for the display again, and a normal gets its blue back.
         * @return The picture's texture id.
         */
        uint32_t renderTexture(
            const GLBackend::PreviewParts& parts,
            const TexturePictureRequest& request,
            const GLTexturePlace& image,
            TextureUsage usage
        );

        /**
         * @brief Starts reading @p key's picture back without waiting: collect() hands it over once it is back.
         *
         * @param key The request key.
         * @return False, reading nothing, when it holds no square picture.
         */
        bool read(uint64_t key);

        /**
         * @brief Hands over a read that has landed.
         *
         * @param read Replaced with its key, edge and pixels, rows bottom-up.
         * @return False while none has.
         */
        bool collect(PictureRead& read);

        /**
         * @brief The texture last rendered for @p key.
         *
         * @param key The request key.
         * @return Its texture id, or 0 when none exists.
         */
        uint32_t texture(uint64_t key) const;

        /**
         * @brief Drops one key's target, as when its asset is destroyed or its window closed.
         *
         * The next freeReleased() frees it, as this frame's UI may have drawn it.
         *
         * @param key The request key; an unknown key changes nothing.
         */
        void release(uint64_t key);

        /// Drops every cached target, as release() does.
        void releaseAll();

        /// Frees what was released, once the frame's UI has drawn.
        void freeReleased() { m_released.clear(); }

    private:
        /// Per-key output: the picture in its own FBO, and the targets of a request that is no square thumbnail.
        struct Entry {
            std::unique_ptr<Vkm::OpenGL::Texture> ldr;
            Vkm::OpenGL::FrameBuffer              fbo{"preview.fbo"};
            uint32_t                              width  = 0;
            uint32_t                              height = 0;
            bool                                  levels = false;  ///< Whether ldr has a mip chain, as a thumbnail drawn smaller than it is.
            std::unique_ptr<GLTarget>             scene;           ///< The asset alone, in HDR.
            std::unique_ptr<GLTarget>             display;         ///< It tonemapped, with its coverage.
            std::unique_ptr<GLTarget>             behind;          ///< What its glass shows, with storage from the first glass on.
        };

        /// A texture to draw into and read back: a step of the contact shadow's blur.
        struct Plane {
            std::unique_ptr<Vkm::OpenGL::Texture> texture;
            Vkm::OpenGL::FrameBuffer              fbo{"preview.fbo"};
        };

        /// What a request draws, which places its floor's light and its shadow.
        struct Shot {
            Math::AABB box    = Math::AABB::empty();  ///< What is drawn, in the preview's space.
            glm::vec3  center{0.0f};                  ///< The box's middle, under which the floor's light and the shadow lie.
            float      radius = 1.0f;                 ///< Half the box's diagonal, which sizes the floor's light and the shadow's reach.
            glm::mat4  ground{1.0f};                  ///< The contact shadow's world-to-clip matrix (drawGround()); identity with no floor.
            bool       floor  = false;                ///< Whether it stands on the studio's floor; under a sky there is none.
        };

        /// Where a request draws: its entry, and its targets, its own or the shared ones.
        struct Targets {
            Entry&     entry;
            GLTarget&  scene;    ///< The asset alone, in HDR.
            GLTarget&  display;  ///< It tonemapped, with its coverage.
            GLTarget&  behind;   ///< What its glass shows (copyBehind()).
            glm::uvec2 size;     ///< Of each, in pixels.
        };

    private:
        /**
         * @brief Whether a picture of @p width by @p height is a tile's, square and drawn smaller than it is: it takes levels, and its scene shares the fixed targets.
         *
         * @param width  Pixels.
         * @param height Pixels.
         * @return True for a tile's.
         */
        static bool thumbnail(uint32_t width, uint32_t height);

        /**
         * @brief The entry for @p key, its texture sized @p width by @p height.
         *
         * @param key    The request key.
         * @param width  Pixels.
         * @param height Pixels.
         * @param levels Whether the texture takes a mip chain.
         * @return The entry, made or resized as needed.
         */
        Entry& ensureEntry(uint64_t key, uint32_t width, uint32_t height, bool levels);

        /**
         * @brief Builds the programs and the targets every request shares, at the first render(), where a live GL context is sure.
         */
        void init();

        /**
         * @brief Mirrors @p req's assets onto the GPU and lists them as the objects to draw, opaque apart from transparent.
         *
         * @param req       What to draw.
         * @param mirror    The GPU mirror.
         * @param resources Resolves the request's handles.
         * @return The box they fill, or nothing when an asset is missing.
         */
        std::optional<Math::AABB> gather(
            const PreviewRequest& req,
            GLAssetMirror& mirror,
            const ResourceManager& resources
        );

        /// What a batch of the objects gather() listed is built from.
        BatchSource batchSource(const GLBackend::PreviewParts& parts) const;

        /**
         * @brief Draws the objects in @p list lit, as the frame draws them, through the bound camera.
         *
         * @param parts  The backend's, drawn with.
         * @param list   Objects gather() listed, by index.
         * @param lit    The room's or the sky's light, its cubes bound.
         * @param culled False draws every face, whatever the material.
         */
        void drawObjects(
            const GLBackend::PreviewParts& parts,
            const std::vector<uint32_t>& list,
            const LitInputs& lit,
            bool culled
        );

        /// The entry @p req draws into, sized, and its targets: a thumbnail's the shared ones, a viewport's its own with as many samples as its size leaves room for.
        Targets targetsFor(const PreviewRequest& req);

        /// What a picture of @p drawn frames: its box, its middle and its radius.
        static Shot shotOf(const Math::AABB& drawn);

        /**
         * @brief Draws what gather() listed into @p targets' scene, lit by the studio's room, or by the scene's sky and over it.
         *
         * @param parts   The backend's, drawn with.
         * @param scene   The scene's sky strength.
         * @param req     The camera, and whether the picture is under the sky.
         * @param targets The request's; the scene target is cleared here.
         * @return The light it was drawn with, which the ground's draw takes too.
         */
        LitInputs drawAsset(
            const GLBackend::PreviewParts& parts,
            const PreviewScene& scene,
            const PreviewRequest& req,
            const Targets& targets
        );

        /// Draws what gather() listed: the opaque first, then the transparent blended over them, farthest first, which may refract them.
        void drawGathered(
            const GLBackend::PreviewParts& parts,
            const PreviewRequest& req,
            const Targets& targets,
            LitInputs lit
        );

        /// Copies what is drawn so far, with the studio's room around it where there is no sky, and binds the copy for glass to refract.
        void copyBehind(
            const GLBackend::PreviewParts& parts,
            const PreviewRequest& req,
            const Targets& targets
        );

        /// Tonemaps @p targets' scene into its display target as @p shown says.
        void tonemap(
            const GLBackend::PreviewParts& parts,
            const GLCompositePass::Display& shown,
            const Targets& targets
        );

        /// Lays the backdrop, the floor's light and @p shot's shadow, and the tonemapped asset over them, into the entry's picture.
        void drawStage(const PreviewRequest& req, const Targets& targets, const Shot& shot);

        /**
         * @brief Draws what was gathered from under the ground @p shot stands on, and blurs it into the contact shadow.
         *
         * @param parts The backend's, drawn with.
         * @param shot  What is drawn: the ground is its box's foot.
         * @param lit   As drawObjects takes it.
         * @return The shadow's world-to-clip matrix.
         */
        glm::mat4 drawGround(const GLBackend::PreviewParts& parts, const Shot& shot, const LitInputs& lit);

    private:
        static constexpr uint32_t SCENE_SIZE  = 512;  ///< The shared scene target's edge: a square request up to half of it renders at this size and is reduced, so the target never reallocates.
        static constexpr uint32_t GROUND_SIZE = 256;  ///< The contact shadow's edge, in texels.

    private:
        std::unique_ptr<Vkm::OpenGL::Shader> m_composite;  ///< The scene's tonemap, built to write the scene's alpha too.
        std::unique_ptr<Vkm::OpenGL::Shader> m_stage;      ///< Backdrop, floor and shadow, and the asset over them.
        std::unique_ptr<Vkm::OpenGL::Shader> m_blur;       ///< One direction of the contact shadow's blur.
        std::unique_ptr<Vkm::OpenGL::Shader> m_swatch;     ///< A texture's picture.
        std::unique_ptr<GLScreenTriangle>    m_tri;        ///< The fullscreen draws.

        GLStudio m_studio;  ///< The room and lights of every backdrop but the scene's sky.

        GLTarget m_scratch{GLTarget::Layout::ColorDepth};       ///< The square thumbnails' shared HDR scene target; no G-buffer, as a preview runs no screen-space passes.
        GLTarget m_display{GLTarget::Layout::Color, GL_RGBA8};  ///< And what the tonemap makes of it.
        GLTarget m_behind{GLTarget::Layout::ColorDepth};        ///< And what their glass shows, with storage from the first glass on.
        GLTarget m_under{GLTarget::Layout::ColorDepth, GL_R8};  ///< The asset from under its ground; its depth is what is read.
        Plane    m_across;                                      ///< The contact shadow blurred across,
        Plane    m_ground;                                      ///< then down, with levels: what the stage reads.

        GLCamera          m_camera;   ///< Orbit camera UBO.
        GLLights          m_lights;   ///< The request's lights SSBO.
        GLInstanceBatcher m_batcher;  ///< The request's instanced draws.

        RenderObjects  m_object;  ///< The objects a request draws. The preview's own: it draws between frames, and the frame's buffer holds the scene's.
        GLObjectBuffer m_objectBuffer;

        std::vector<glm::mat4> m_bones;  ///< The request's palettes end to end, as skinFirst addresses them.
        GLSkinPalette          m_skin;   ///< They, in the buffer the skinned programs read.

        std::vector<uint32_t>  m_opaque;       ///< The request's objects drawn first.
        std::vector<uint32_t>  m_transparent;  ///< Then those blended over them.
        std::vector<LightData> m_sun;          ///< The scene's sun, shadowless, where it lights a request under the sky.

        /// A picture on its way back from the GPU.
        struct Reader {
            std::unique_ptr<Vkm::OpenGL::ReadbackBuffer> landing;       ///< The picture's texels, read by the CPU once the fence passes.
            uint64_t                                     key  = 0;
            uint32_t                                     side = 0;
            bool                                         busy = false;  ///< Read, and not yet collected.
        };

        std::vector<Reader> m_readers;  ///< One per picture on its way back at once; free again once collected.

        std::unordered_map<uint64_t, std::unique_ptr<Entry>> m_entries;
        std::vector<std::unique_ptr<Entry>>                  m_released;  ///< Until the UI drew them.
};

} // namespace Vkm::Engine
