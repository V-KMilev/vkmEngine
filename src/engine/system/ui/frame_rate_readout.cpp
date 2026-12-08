#include "system/ui/frame_rate_readout.h"

#include <vector>

#include "core/frame_context.h"
#include "core/host_chrome.h"
#include "debug/draw/debug_draw.h"
#include "ecs/component/ui/ui_canvas.h"
#include "system/ui/stats_window.h"
#include "system/ui/ui_draw_writer.h"

namespace Vkm::Engine {

namespace {

const std::vector<UIStats::Read> READS = {UIStats::Read::FrameRate, UIStats::Read::FrameTime};

} // namespace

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
    const StatsWindow& stats,
    UIDrawWriter& writer,
    UIDrawData& out,
    const UIRect& viewport
) {
    stats.write(READS, false, m_text.text);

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
