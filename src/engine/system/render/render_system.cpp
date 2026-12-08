#define VKM_LOG_CATEGORY "RENDER"

#include "system/render/render_system.h"

#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "vkm_log/logger.h"

#include "core/graphics.h"
#include "core/host_chrome.h"
#include "core/input_map.h"
#include "core/player_settings.h"
#include "vkm_platform/window/window.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "debug/draw/debug_draw.h"
#include "base/profiler.h"
#include "core/clock.h"
#include "core/frame/frame_times.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame/terrain_frame.h"
#include "system/render/screenshot.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "io/project/render_settings.h"
#include "io/asset/texture_uses.h"

namespace Vkm::Engine {

void RenderSystem::init(FrameContext& ctx) {
    ctx.uploads  = m_backend.get();
    ctx.presents = m_backend.get();
}

void RenderSystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("RenderSystem");

    // What the world still makes before it can be drawn, such as a terrain.
    const uint32_t making = ctx.terrain ? ctx.terrain->owed : 0u;
    if (!m_backend || !ctx.visibility) {
        ctx.readiness        = m_backend ? m_backend->readiness() : RenderReadiness{};
        ctx.readiness.making = making;
        putTimes(ctx);
        return;
    }

    const Platform::Window* window = ctx.window.get();
    const HostChrome::ViewportRect vp = ctx.chrome.viewportIn(window);
    const float scale = ctx.framebufferScale();

    m_drawnWith           = ctx.graphics.drawnWith(ctx.player.settings().graphics);
    m_view.viewportX      = vp.x;
    m_view.viewportY      = vp.y;
    m_view.viewportWidth  = vp.width;
    m_view.viewportHeight = vp.height;
    m_view.surfaceWidth   = window ? static_cast<uint32_t>(window->width()) : 0u;
    m_view.surfaceHeight  = window ? static_cast<uint32_t>(window->height()) : 0u;
    m_view.settings       = &m_drawnWith;
    m_view.display        = ctx.chrome.display;
    m_view.frameSeconds   = ctx.clock.deltaTime();
    m_view.work           = &ctx.work;
    m_view.worldSeconds   = worldTime(ctx.net, ctx.clock);
    m_view.debug          = {};
    if (ctx.debug) {
        // Last of the frame's drawers but the editor, whose lines join the next frame's.
        ctx.debug->collect(ctx.clock.simDelta(), ctx.scene.epoch());
        m_view.debug.lines      = &ctx.debug->lines();
        m_view.debug.pointScale = scale * ctx.debug->pointScale();
    }

    m_view.build(ctx.scene, ctx, m_decals);
    // Only behind a whole screen; where none hides the world, its frames are play's from the first.
    m_view.arrival = m_view.loadingCovers() ? ctx.sceneChange.arriving() : nullptr;
    const SkySettings& sky = ctx.scene.environment().sky;
    const RenderSettings& settings = *m_view.settings;
    m_view.skyImage = m_skyImage.follow(sky.hdrPath, textureUseOf(sky, "hdrPath"), ctx.resources);
    m_view.grading  = m_grading.follow(
        settings.gradingLut,
        textureUseOf(settings, "gradingLut"),
        ctx.resources
    );
    m_backend->render(m_view, ctx.resources);
    // Read after drawing, so the next frame's systems see what this one left owed.
    ctx.readiness        = m_backend->readiness();
    ctx.readiness.making = making;
    putTimes(ctx);
    if (std::string path = ctx.graphics.consumeScreenshotRequest(); !path.empty()) {
        readScreenshot(std::move(path));
    }
    writeFinishedScreenshots(false);
    if (m_freesUploadedPixels) freeUploadedPixels(ctx.resources);
}

void RenderSystem::shutdown(FrameContext&) {
    if (!m_backend) return;
    writeFinishedScreenshots(true);
    m_screenshots.finish();
}

void RenderSystem::putTimes(FrameContext& ctx) const {
    ctx.times.gpu     = m_backend ? m_backend->gpuSeconds() : std::nullopt;
    ctx.times.latency = m_backend ? m_backend->latency() : std::nullopt;
}

void RenderSystem::readScreenshot(std::string path) {
    if (!m_backend->readFrame(m_view)) {
        LOG_WARNING("Screenshot not written to %s: the viewport is empty", path.c_str());
        return;
    }
    m_reading.push_back(std::move(path));
}

void RenderSystem::writeFinishedScreenshots(bool wait) {
    FramePixels frame;
    while (!m_reading.empty() && m_backend->collectFrame(frame, wait)) {
        m_screenshots.write(std::move(m_reading.front()), std::move(frame));
        m_reading.pop_front();
    }
}

void RenderSystem::freeUploadedPixels(ResourceManager& resources) const {
    // Gathered first: the walk iterates the storage the edits write to.
    std::vector<TextureHandle> uploaded;
    resources.forEachOfType<TextureAsset>([&](TextureHandle handle, const TextureAsset& texture) {
        if (texture.loading || texture.pixelData.empty() || !texture.isAsRead()) return;
        if (m_backend->isUploaded(handle, texture.version())) uploaded.push_back(handle);
    });
    // Not a commit: the version must still match the backend's copy.
    for (const TextureHandle& handle : uploaded) {
        std::vector<uint8_t>().swap(resources.edit(handle).pixelData);
    }
}

void RenderSystem::setBackend(std::unique_ptr<RenderBackend> backend, Platform::Window* window) {
    if (!backend || !backend->init(window)) throw std::runtime_error("The render backend failed to init");
    m_backend = std::move(backend);
    LOG_INFO("Render backend active: %s", m_backend->info().api.c_str());
}

} // namespace Vkm::Engine
