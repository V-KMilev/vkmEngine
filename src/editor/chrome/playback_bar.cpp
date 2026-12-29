#include "chrome/playback_bar.h"

#include <cmath>
#include <cstdio>

#include <imgui.h>

#include "actions/editor_commands.h"
#include "core/clock.h"
#include "core/frame_context.h"
#include "editor_state.h"
#include "session/play_session.h"
#include "ui/editor_context.h"
#include "ui/editor_keys.h"
#include "ui/style/editor_icons.h"
#include "ui/style/editor_style.h"
#include "ui/style/editor_tips.h"

namespace Vkm::Engine::PlaybackBar {

namespace {

constexpr int CONTROLS = 4;  ///< Play or Pause, Step, Stop and Eject.

constexpr float SPEEDS[] = {0.1f, 0.25f, 0.5f, 1.0f, 2.0f, 4.0f};

constexpr float RULE = 12.0f;  ///< The height of the line between the buttons and the speed, in design pixels.

struct SpeedLabel {
    char buf[16];
};

SpeedLabel speedLabel(float speed) {
    SpeedLabel label;
    std::snprintf(label.buf, sizeof(label.buf), "%gx", speed);
    return label;
}

struct Parts {
    float control = 0.0f;  ///< The side of a button.
    float pad     = 0.0f;  ///< Between an end of the plate and its content.
    float gap     = 0.0f;  ///< Between two buttons.
    float rule    = 0.0f;  ///< The line between the buttons and the speed, with a gutter on each side.
    float speed   = 0.0f;  ///< The speed's text, with the padding of its highlight.

    float width() const { return pad * 2.0f + control * CONTROLS + gap * (CONTROLS - 1) + rule + speed; }
};

Parts measure(const char* speed) {
    Parts parts;
    parts.control = ImGui::GetFrameHeight();
    parts.pad     = EditorStyle::px(EditorStyle::PAD);
    parts.gap     = EditorStyle::px(EditorStyle::PAD);
    parts.rule    = 2.0f * EditorStyle::px(EditorStyle::GUTTER);
    parts.speed   = ImGui::CalcTextSize(speed).x + 2.0f * EditorStyle::px(EditorStyle::PAD);
    return parts;
}

// A speed other than 1x has the warning color, so that a slowed session is not mistaken for a slow game.
void drawSpeed(Clock& clock, const char* text, ImVec2 size) {
    const float  speed = clock.hostScale();
    const ImVec2 at    = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("##speed", size)) ImGui::OpenPopup("##Speeds");
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl     = ImGui::GetWindowDrawList();
    if (hovered) {
        const ImVec2 end(at.x + size.x, at.y + size.y);
        const ImU32 plate = ImGui::GetColorU32(ImGuiCol_ButtonHovered);
        dl->AddRectFilled(at, end, plate, ImGui::GetStyle().FrameRounding);
    }
    const ImVec4& rest = hovered ? EditorStyle::TEXT : EditorStyle::TEXT_LABEL;
    const ImVec4& ink  = speed != 1.0f ? EditorStyle::WARNING : rest;
    const float textY  = at.y + (size.y - ImGui::GetTextLineHeight()) * 0.5f;
    dl->AddText(ImVec2(at.x + EditorStyle::px(EditorStyle::PAD), textY), ImGui::GetColorU32(ink), text);
    itemTip("Playback speed; the game's own time scale is untouched");
    if (ImGui::BeginPopup("##Speeds")) {
        for (const float choice : SPEEDS) {
            if (ImGui::MenuItem(speedLabel(choice).buf, nullptr, choice == speed)) clock.setHostScale(choice);
        }
        ImGui::EndPopup();
    }
}

struct Session {
    bool playing = false;
    bool running = false;  ///< Playing and not paused.
    bool ejected = false;
};

ImVec2 drawPlate(const Parts& parts) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 cursor = ImGui::GetCursorScreenPos();
    const ImVec2 at(std::floor(cursor.x), std::floor(cursor.y));
    const ImVec2 end(at.x + parts.width(), at.y + parts.control);
    const float round = parts.control * 0.5f;
    dl->AddRectFilled(at, end, ImGui::GetColorU32(EditorStyle::RAISED), round);
    dl->AddRect(at, end, ImGui::GetColorU32(EditorStyle::HAIRLINE), round);
    return at;
}

void drawPlayButton(EditorContext& ec, const Session& session, float control) {
    const EditorKeybinds& kb = ec.state.person.prefs.keybinds;
    char simTip[128];
    const char* simAction = !session.playing ? "Play - snapshot the scene and run the simulation"
        : session.running ? "Playing. Pause - freeze the simulation"
        : "Paused. Resume - continue the simulation";
    const KeyLabel simKey = keyLabel(!session.playing ? kb.playStop : kb.pauseResume);
    std::snprintf(simTip, sizeof(simTip), "%s  (%s)", simAction, simKey.buf);
    const ImVec4& simInk = session.playing ? EditorStyle::SESSION : EditorStyle::ACCENT;
    if (signButton("sim", session.running ? Sign::Pause : Sign::Play, simTip, control, &simInk)) {
        runCommand(ec, session.playing ? EditorCommand::PauseResume : EditorCommand::PlayStop);
    }
}

void drawStepButton(EditorContext& ec, const Session& session, float control) {
    const char* stepTip = session.playing ? "Step one fixed tick (while paused)"
        : "Step - start the game paused, one fixed tick in";
    ImGui::BeginDisabled(!canRun(ec, EditorCommand::StepPlay));
    if (signButton("step", Sign::Step, stepTip, control, nullptr)) {
        runCommand(ec, EditorCommand::StepPlay);
    }
    ImGui::EndDisabled();
}

void drawStopButton(EditorContext& ec, float control) {
    char stopTip[160];
    std::snprintf(
        stopTip,
        sizeof(stopTip),
        "Stop - restore the scene and return to Edit mode; edits made in play are discarded  (%s)",
        keyLabel(ec.state.person.prefs.keybinds.playStop).buf
    );
    ImGui::BeginDisabled(!canRun(ec, EditorCommand::StopPlay));
    if (signButton("stop", Sign::Stop, stopTip, control, nullptr)) {
        runCommand(ec, EditorCommand::StopPlay);
    }
    ImGui::EndDisabled();
}

void drawEjectButton(EditorContext& ec, const Session& session, float control) {
    char ejectTip[160];
    const char* ejectAction = session.ejected
        ? "Ejected: the game hears no input. Return - look through the game's camera again"
        : "Eject - fly the editor's view while the game runs";
    const KeyLabel ejectKey = keyLabel(ec.state.person.prefs.keybinds.ejectView);
    std::snprintf(ejectTip, sizeof(ejectTip), "%s  (%s)", ejectAction, ejectKey.buf);
    const ImVec4* ejectInk = session.ejected ? &EditorStyle::SESSION : nullptr;
    ImGui::BeginDisabled(!canRun(ec, EditorCommand::EjectView));
    if (signButton("eject", Sign::Eject, ejectTip, control, ejectInk)) {
        runCommand(ec, EditorCommand::EjectView);
    }
    ImGui::EndDisabled();
}

void drawRule(const Parts& parts, float top) {
    const ImVec2 ruleAt = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(parts.rule, parts.control));
    const float ruleX    = std::floor(ruleAt.x + parts.rule * 0.5f) + 0.5f;
    const float middle   = top + parts.control * 0.5f;
    const float ruleHalf = EditorStyle::px(RULE) * 0.5f;
    const ImU32 ruleInk = ImGui::GetColorU32(EditorStyle::HAIRLINE_STRONG);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddLine(ImVec2(ruleX, middle - ruleHalf), ImVec2(ruleX, middle + ruleHalf), ruleInk);
}

} // namespace

float width(const EditorContext& ec) {
    return measure(speedLabel(ec.frame.clock.hostScale()).buf).width();
}

void draw(EditorContext& ec) {
    Clock& clock = ec.frame.clock;
    const bool playing = ec.play.isPlaying();
    const Session    session{playing, playing && !clock.isPaused(), ec.play.isEjected()};
    const SpeedLabel speed = speedLabel(clock.hostScale());
    const Parts parts = measure(speed.buf);

    ImGui::BeginDisabled(ec.opening);
    const ImVec2 at = drawPlate(parts);
    ImGui::PushStyleColor(ImGuiCol_Button, EditorStyle::CLEAR);
    ImGui::SetCursorScreenPos(ImVec2(at.x + parts.pad, at.y));
    drawPlayButton(ec, session, parts.control);
    ImGui::SameLine(0.0f, parts.gap);
    drawStepButton(ec, session, parts.control);
    ImGui::SameLine(0.0f, parts.gap);
    drawStopButton(ec, parts.control);
    ImGui::SameLine(0.0f, parts.gap);
    drawEjectButton(ec, session, parts.control);
    ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, 0.0f);
    drawRule(parts, at.y);
    ImGui::SameLine(0.0f, 0.0f);
    drawSpeed(clock, speed.buf, ImVec2(parts.speed, parts.control));
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::Dummy(ImVec2(parts.pad, parts.control));
    ImGui::EndDisabled();
}

} // namespace Vkm::Engine::PlaybackBar
