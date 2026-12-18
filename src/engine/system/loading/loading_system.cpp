#include "system/loading/loading_system.h"

#include <algorithm>
#include <cmath>

#include "base/profiler.h"
#include "core/clock.h"
#include "core/host_chrome.h"
#include "core/frame/loading_bar.h"
#include "core/frame/scene_change.h"
#include "core/frame/splash_frame.h"
#include "ecs/component/ui/ui_canvas.h"

namespace Vkm::Engine {

LoadingSystem::LoadingSystem() {
    m_line.pixelSize = LINE_SIZE;
    m_line.color     = glm::vec4(1.0f, 1.0f, 1.0f, LINE_ALPHA);
    m_line.shadow    = glm::vec4(0.0f);
    m_line.align     = UIText::Align::Center;
    m_line.valign    = UIText::VAlign::Bottom;
}

LoadingSystem::~LoadingSystem() = default;

void LoadingSystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("LoadingSystem");

    const Arrival& arrival = ctx.sceneChange.arrival();
    const float delta = ctx.clock.deltaTime();
    static_cast<Arrival&>(m_frame) = arrival;
    m_frame.opacity = arrival.waiting() ? 1.0f : std::max(m_frame.opacity - delta / FADE_SECONDS, 0.0f);
    ctx.sceneChange.setScreenCovers(m_frame.covers());

    const bool splashing = ctx.splash && ctx.splash->isShowing();
    m_frame.content = splashing ? 0.0f : std::min(m_frame.content + delta / CONTENT_SECONDS, 1.0f);
    ctx.loading     = &m_frame;

    if (m_frame.isShowing() && !ctx.chrome.drawsCover) layOutLine(ctx);
}

void LoadingSystem::layOutLine(FrameContext& ctx) {
    const HostChrome::ViewportRect vp = ctx.chrome.viewportIn(ctx.window.get());
    if (vp.width == 0 || vp.height == 0) return;
    const glm::vec2 screen(static_cast<float>(vp.width), static_cast<float>(vp.height));
    const float scale = screen.y / UICanvas::REFERENCE_HEIGHT;

    const LoadingBarRect bar = loadingBar(screen.x, screen.y);
    const UIRect above{glm::vec2(bar.x, 0.0f), glm::vec2(bar.width, bar.y - LINE_GAP * scale)};

    char line[96];
    statusLine(m_frame, line, sizeof(line));
    m_line.text.assign(line);

    m_cover.clear();
    const UIRect whole{glm::vec2(0.0f), screen};
    m_writer.addText(
        m_cover,
        UIPlace{above, whole, scale, m_frame.opacity * m_frame.content},
        m_line,
        ctx.resources
    );
    ctx.cover = &m_cover;
}

} // namespace Vkm::Engine
