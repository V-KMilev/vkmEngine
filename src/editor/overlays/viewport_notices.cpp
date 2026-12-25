#include "overlays/viewport_notices.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <imgui.h>

#include "core/frame_context.h"
#include "core/frame/arrival/loading_frame.h"
#include "core/frame/visibility.h"
#include "ui/editor_context.h"
#include "editor_state.h"
#include "ui/editor_keys.h"
#include "overlays/overlay_strip.h"
#include "ui/style/editor_style.h"
#include "view/camera_controller_system.h"

namespace Vkm::Engine {

namespace {

constexpr float PROGRESS_WIDE = 240.0f;  ///< The least width of a notice that has a progress bar, in design pixels.

ImU32 faded(const ImVec4& color, float fade) {
    return ImGui::GetColorU32(ImVec4(color.x, color.y, color.z, color.w * fade));
}

} // namespace

ViewportNotices::ViewportNotices(const EditorContext& ec)
    : m_min(ec.viewportPos)
    , m_size(ec.viewportSize)
    , m_head(ec.viewportPos.y + OverlayStrip::inset())
{}

void ViewportNotices::show(Place place, const Notice& notice) {
    const ImVec2 pad(EditorStyle::px(EditorStyle::GUTTER), EditorStyle::px(EditorStyle::PAD));
    const float gap     = OverlayStrip::gap();
    const float lineGap = ImGui::GetTextLineHeightWithSpacing() - ImGui::GetTextLineHeight();
    const float barTall = EditorStyle::px(EditorStyle::TIGHT);

    const ImVec2 text   = ImGui::CalcTextSize(notice.text);
    const ImVec2 detail = notice.detail ? ImGui::CalcTextSize(notice.detail) : ImVec2(0.0f, 0.0f);
    float wide = std::max(text.x, detail.x);
    if (notice.progress) wide = std::max(wide, EditorStyle::px(PROGRESS_WIDE));
    float tall = text.y;
    if (notice.detail) tall += lineGap + detail.y;
    if (notice.progress) tall += pad.y + barTall;
    const ImVec2 box(wide + 2.0f * pad.x, tall + 2.0f * pad.y);

    float top = 0.0f;
    if (place == Place::Middle) {
        top      = m_middle < 0.0f ? m_min.y + (m_size.y - box.y) * 0.5f : m_middle;
        m_middle = top + box.y + gap;
    } else {
        top    = m_head;
        m_head = top + box.y + gap;
    }
    const ImVec2 min(m_min.x + (m_size.x - box.x) * 0.5f, top);
    const ImVec2 max(min.x + box.x, min.y + box.y);

    ImDrawList* dl    = ImGui::GetWindowDrawList();
    const float round = OverlayStrip::rounding();
    dl->AddRectFilled(min, max, faded(EditorStyle::OVERLAY_BG, notice.fade), round);
    dl->AddRect(min, max, faded(EditorStyle::OVERLAY_EDGE, notice.fade), round);

    const ImVec4 ink = notice.ink.value_or(ImGui::GetStyleColorVec4(ImGuiCol_Text));
    float y = min.y + pad.y;
    dl->AddText(ImVec2(min.x + (box.x - text.x) * 0.5f, y), faded(ink, notice.fade), notice.text);
    y += text.y;
    if (notice.detail) {
        y += lineGap;
        const ImVec4 dim = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
        dl->AddText(ImVec2(min.x + (box.x - detail.x) * 0.5f, y), faded(dim, notice.fade), notice.detail);
        y += detail.y;
    }
    if (notice.progress) {
        const ImVec2 track(min.x + pad.x, y + pad.y);
        const float  done   = std::round(wide * std::clamp(*notice.progress, 0.0f, 1.0f));
        const ImU32  empty  = faded(EditorStyle::FIELD, notice.fade);
        const ImU32  filled = faded(EditorStyle::ACCENT, notice.fade);
        dl->AddRectFilled(track, ImVec2(track.x + wide, track.y + barTall), empty, barTall * 0.5f);
        if (done > 0.0f) {
            dl->AddRectFilled(track, ImVec2(track.x + done, track.y + barTall), filled, barTall * 0.5f);
        }
    }
}

void showViewportNotices(
    ViewportNotices& notices,
    const EditorContext& ec,
    const CameraControllerSystem& camera
) {
    using Place = ViewportNotices::Place;
    const FrameContext& ctx = ec.frame;

    // Only in a play session, because the editor's view always has a camera.
    if (!ctx.visibility || !ctx.visibility->hasCamera) {
        char detail[160];
        std::snprintf(
            detail,
            sizeof(detail),
            "Entity > Create > Camera, or tick Active on a Camera card. %s ejects to the editor's view.",
            keyLabel(ec.state.person.prefs.keybinds.ejectView).buf
        );
        ViewportNotices::Notice none{"No active camera - the game has nothing to render from"};
        none.detail = detail;
        none.ink    = EditorStyle::WARNING;
        notices.show(Place::Middle, none);
    }

    if (ctx.loading && ctx.loading->waiting() && !ctx.loading->isShowing()) {
        char line[96];
        statusLine(*ctx.loading, line, sizeof(line));
        ViewportNotices::Notice loading{line};
        loading.progress = ctx.loading->progress;
        notices.show(Place::Head, loading);
    }

    // Fades during the last half second.
    if (const float shown = camera.speedShownFor(); shown > 0.0f) {
        char text[64];
        std::snprintf(text, sizeof(text), "Fly speed %.2g m/s (x%.2g)", camera.flySpeed(), camera.speedScale());
        ViewportNotices::Notice fly{text};
        fly.fade = std::min(shown * 2.0f, 1.0f);
        notices.show(Place::Head, fly);
    }
}

} // namespace Vkm::Engine
