#include "core/frame/screen_view.h"

#include <glm/gtc/constants.hpp>

#include "core/host_chrome.h"
#include "core/frame_context.h"
#include "core/player_settings.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/scene.h"

namespace Vkm::Engine {

ScreenView ScreenView::of(const FrameContext& ctx) {
    ScreenView view;
    const HostChrome::ViewportRect rect = ctx.chrome.viewportIn(ctx.window.get());
    if (rect.width == 0 || rect.height == 0) return view;

    // The frame's view, at the viewport's aspect for an auto-aspect lens.
    const float aspect = static_cast<float>(rect.width) / static_cast<float>(rect.height);
    const std::optional<CameraView> seen = viewThrough(ctx.scene, ctx.camera.of(ctx.scene), aspect, ctx.player.settings().fieldOfView);
    if (!seen) return view;
    view.m_origin         = {static_cast<float>(rect.x), static_cast<float>(rect.y)};
    view.m_size           = {static_cast<float>(rect.width), static_cast<float>(rect.height)};
    view.m_view           = seen->view;
    view.m_projection     = seen->projection;
    view.m_pointerScale   = ctx.framebufferScale();
    view.m_valid          = true;
    return view;
}

std::optional<Math::Ray> ScreenView::rayThrough(const glm::vec2& windowPoint) const {
    if (!m_valid) return std::nullopt;
    const glm::vec2 inView = windowPoint * m_pointerScale - m_origin;
    const bool off = inView.x < 0.0f || inView.y < 0.0f || inView.x >= m_size.x || inView.y >= m_size.y;
    if (off) return std::nullopt;
    const glm::vec2 ndc = {inView.x / m_size.x * 2.0f - 1.0f, 1.0f - inView.y / m_size.y * 2.0f};
    return Math::rayThroughNdc(glm::inverse(m_view), glm::inverse(m_projection), ndc);
}

std::optional<glm::vec2> ScreenView::toCanvas(const glm::vec3& world, const UICanvas& canvas) const {
    if (!m_valid) return std::nullopt;
    const glm::vec4 clip = m_projection * (m_view * glm::vec4(world, 1.0f));
    if (clip.w <= glm::epsilon<float>()) return std::nullopt;
    const glm::vec2 ndc   = glm::vec2(clip) / clip.w;
    const glm::vec2 pixel = {(ndc.x * 0.5f + 0.5f) * m_size.x, (0.5f - ndc.y * 0.5f) * m_size.y};
    return pixel / UICanvas::scaleIn(canvas, m_size.y);
}

} // namespace Vkm::Engine
