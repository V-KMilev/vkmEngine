#define VKM_LOG_CATEGORY "BACKEND::GL"

#include "editor/gl_editor_backend.h"

#include <functional>
#include <optional>
#include <string>
#include <utility>

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include "vkm_log/logger.h"
#include "vkm_opengl/core/version.h"
#include "vkm_opengl/shader/shader_builds.h"
#include "vkm_opengl/texture/texture.h"

#include "vkm_platform/glfw_api.h"
#include "vkm_platform/window/window.h"

#include "base/fnv1a.h"
#include "decoded_image.h"
#include "io/asset/engine_assets.h"
#include "ecs/settings/environment.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

GLEditorBackend::GLEditorBackend()  = default;
GLEditorBackend::~GLEditorBackend() = default;

void GLEditorBackend::render(const RenderView& view, const ResourceManager& resources) {
    // A window closed last frame drew its preview before it closed; that frame's UI has drawn now.
    m_preview.freeReleased();

    // A preview is tonemapped as this frame is, at the authored exposure: an adapting one would redraw it each frame.
    if (view.viewportWidth != 0 && view.viewportHeight != 0) {
        const LightData* key = view.lists.keyLight();
        m_look.sun          = key ? std::optional<LightData>(*key) : std::nullopt;
        m_look.skyIntensity = view.environment->sky.intensity;
        m_look.tonemap      = view.settings->tonemap;
        m_look.exposure     = view.settings->exposure;
    }
    GLBackend::render(view, resources);
}

GpuTextureId GLEditorBackend::renderPreview(const PreviewRequest& request, const ResourceManager& resources) {
    // Asked again later while its programs are unchecked. It binds its own camera and lights; the next frame binds the frame's again.
    const std::optional<PreviewParts> parts = previewParts();
    return parts ? m_preview.render(*parts, m_look, request, resources) : 0;
}

GpuTextureId GLEditorBackend::uploadPicture(uint64_t key, uint32_t side, const std::vector<uint8_t>& pixels) {
    return m_preview.upload(key, side, pixels);
}

GpuTextureId GLEditorBackend::renderTexturePicture(
    const TexturePictureRequest& request,
    const ResourceManager& resources
) {
    if (request.width == 0 || request.height == 0) return 0;
    mirror().ensureTexture(request.texture, resources);
    const GLAssetTexture* image = mirror().getTexture(request.texture);
    const TextureAsset* asset = resources.tryGet(request.texture);
    const std::optional<PreviewParts> parts = previewParts();
    if (!image || !asset || !parts) return 0;
    return m_preview.renderTexture(*parts, request, image->place(), asset->usage());
}

bool GLEditorBackend::readPicture(uint64_t key) {
    return m_preview.read(key);
}

bool GLEditorBackend::collectPicture(PictureRead& read) {
    return m_preview.collect(read);
}

uint64_t GLEditorBackend::previewLook(bool sky) const {
    // The studio is the editor's own: of the scene it takes the tonemap alone, so a sun that moves draws no tile again.
    uint64_t digest = fnv1a64Bytes(&m_look.tonemap, sizeof(m_look.tonemap));
    if (!sky) return digest;

    const uint32_t baked = ibl().isReady() ? ibl().version() : 0;
    digest = fnv1a64Bytes(&baked, sizeof(baked), digest);
    digest = fnv1a64Bytes(&m_look.skyIntensity, sizeof(m_look.skyIntensity), digest);
    digest = fnv1a64Bytes(&m_look.exposure, sizeof(m_look.exposure), digest);
    if (const std::optional<LightData>& sun = m_look.sun) {
        digest = fnv1a64Bytes(&sun->direction, sizeof(sun->direction), digest);
        digest = fnv1a64Bytes(&sun->color, sizeof(sun->color), digest);
        digest = fnv1a64Bytes(&sun->intensity, sizeof(sun->intensity), digest);
        digest = fnv1a64Bytes(&sun->sourceRadius, sizeof(sun->sourceRadius), digest);
    }
    return digest;
}

GpuTextureId GLEditorBackend::previewTexture(uint64_t key) const {
    return m_preview.texture(key);
}

void GLEditorBackend::releasePreview(uint64_t key) {
    m_preview.release(key);
}

void GLEditorBackend::releaseAllPreviews() {
    m_preview.releaseAll();
}

GpuTextureId GLEditorBackend::chromeImage(const std::string& path) {
    if (const auto it = m_chromeImages.find(path); it != m_chromeImages.end()) {
        return it->second ? static_cast<GpuTextureId>(it->second->id()) : 0;
    }

    // Kept when it fails too, so an undecodable path is not read again every frame.
    std::unique_ptr<Vkm::OpenGL::Texture>& slot = m_chromeImages[path];
    const DecodedImage image = decodeImageRGBA(path);
    if (!image.isValid()) {
        LOG_ERROR("Chrome image '%s' could not be decoded", path.c_str());
        return 0;
    }
    // Display values, as ImGui's renderer draws a texel as it reads it. A mip chain keeps an image drawn smaller than its pixels from shedding fine strokes.
    Vkm::OpenGL::Sampling trilinear;
    trilinear.minFilter = GL_LINEAR_MIPMAP_LINEAR;
    const Vkm::OpenGL::TextureShape shape = {
        GL_TEXTURE_2D,
        GL_RGBA8,
        image.width,
        image.height,
        1,
        Vkm::OpenGL::mipCount(image.width, image.height)
    };
    slot = std::make_unique<Vkm::OpenGL::Texture>(path, shape, trilinear);
    slot->upload(0, GL_RGBA, GL_UNSIGNED_BYTE, image.pixels.data());
    slot->generateMipmaps();

    return static_cast<GpuTextureId>(slot->id());
}

UploadedImage GLEditorBackend::engineImage(const EngineImage& image) {
    std::unique_ptr<GLImage>& slot = m_engineImages[std::string(image.name)];
    if (!slot) slot = std::make_unique<GLImage>(readEngineImage(image));
    if (!slot->hasPixels()) return {};
    const Vkm::OpenGL::Texture& texture = slot->texture();
    return {static_cast<GpuTextureId>(texture.id()), {texture.width(), texture.height()}};
}

std::function<uint32_t()> GLEditorBackend::lookAtShaders() {
    return [this, files = Vkm::OpenGL::lookAtShaderFiles()]() mutable {
        return rebuildChangedPrograms(std::move(files));
    };
}

void GLEditorBackend::initImGui(Platform::Window& window) {
    ImGui_ImplGlfw_InitForOpenGL(window.glfwWindow(), true);
    ImGui_ImplOpenGL3_Init(("#version " + std::to_string(Vkm::OpenGL::GLSL_VERSION)).c_str());
    // Now, not in its first frame: by then the driver compiles the renderer's programs, and one driver corrupts its heap when asked about another meanwhile.
    ImGui_ImplOpenGL3_CreateDeviceObjects();
}

void GLEditorBackend::beginImGuiFrame() {
    ImGui_ImplOpenGL3_NewFrame();
}

void GLEditorBackend::renderImGui(ImDrawData* data) {
    ImGui_ImplOpenGL3_RenderDrawData(data);

    // Panels dragged out of the main window: each draws into its own window, whose context it makes current, so the main one is made current again after.
    if ((ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable) != 0) {
        GLFWwindow* main = glfwGetCurrentContext();
        ImGui::UpdatePlatformWindows();
        ImGui::RenderPlatformWindowsDefault();
        glfwMakeContextCurrent(main);
    }
}

void GLEditorBackend::shutdownImGui() {
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
}

} // namespace Vkm::Engine
