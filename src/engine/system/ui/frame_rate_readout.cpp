#include "system/ui/frame_rate_readout.h"

#include <cstdio>

#include "core/clock.h"
#include "core/frame_context.h"
#include "core/host_chrome.h"
#include "debug/draw/debug_draw.h"
#include "ecs/component/ui/ui_canvas.h"
#include "system/ui/ui_draw_writer.h"

namespace Vkm::Engine {

FrameRateReadout::FrameRateReadout() {
    m_text.pixelSize = SIZE;
    m_text.color     = DebugPalette::of(DebugCategory::FrameRate).value();
    m_text.shadow    = glm::vec4(0.0f, 0.0f, 0.0f, 0.85f);
    m_text.align     = UIText::Align::Right;
}

bool FrameRateReadout::shown(const FrameContext& ctx) {
    return ctx.debug && ctx.debug->shown(DebugCategory::FrameRate) && !ctx.chrome.authoring;
}

void FrameRateReadout::write(
    const FrameContext& ctx,
    UIDrawWriter& writer,
    UIDrawData& out,
    const UIRect& viewport
) {
    m_age += ctx.clock.deltaTime();
    if (m_text.text.empty() || m_age >= REFRESH) {
        m_age = 0.0f;
        char line[48];
        const double rate = static_cast<double>(ctx.clock.frameRate());
        const double time = static_cast<double>(ctx.clock.frameTime());
        std::snprintf(line, sizeof(line), "%.0f FPS  %.1f ms", rate, time);
        m_text.text = line;
    }

    const float     scale = viewport.size.y / UICanvas::REFERENCE_HEIGHT;
    const glm::vec2 inset = glm::vec2(INSET * scale);
    writer.addText(
        out,
        UIPlace{UIRect{inset, viewport.size - 2.0f * inset}, viewport, scale, 1.0f},
        m_text,
        ctx.resources
    );
}

} // namespace Vkm::Engine
