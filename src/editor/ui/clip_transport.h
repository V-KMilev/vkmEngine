#pragma once

#include <imgui.h>

#include "ecs/component/animation/animation.h"
#include "ui/style/editor_icons.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"

namespace Vkm::Engine {

/**
 * @brief Draw the buttons that play a clip: Play or Pause, then Stop, which also rewinds.
 *
 * @tparam Player Any type with the members playing and time.
 * @param id     Unique among these buttons in the window.
 * @param player The player that the buttons start, pause and stop.
 * @return Whether Stop was pressed. The player then stands at time zero.
 */
template <typename Player>
bool clipTransport(const char* id, Player& player) {
    bool rewound = false;
    const float gap    = EditorStyle::px(EditorStyle::PAD);
    const float height = ImGui::GetFrameHeight();

    ImGui::PushID(id);
    const Sign    playSign = player.playing ? Sign::Pause : Sign::Play;
    const char*   playTip  = player.playing ? "Pause" : "Play";
    const ImVec4* playInk  = player.playing ? &EditorStyle::ACCENT : nullptr;
    if (signButton("play", playSign, playTip, height, playInk)) {
        player.playing = !player.playing;
    }
    ImGui::SameLine(0, gap);
    if (signButton("stop", Sign::Stop, "Stop (rewind to start)", height)) {
        player.playing = false;
        player.time    = 0.0f;
        rewound        = true;
    }
    ImGui::PopID();
    return rewound;
}

/**
 * @brief Draw a clip's playhead, and a note while the player waits for the simulation to run.
 *
 * @tparam Player  Any type with the members playing and time.
 * @param player   The player that the playhead shows and moves.
 * @param duration The clip's length in seconds. At 0, no playhead is drawn.
 * @param simDelta This frame's simulation step, 0 while the simulation is stopped.
 * @return Whether the playhead was dragged.
 */
template <typename Player>
bool clipHead(Player& player, float duration, float simDelta) {
    if (player.playing && simDelta <= 0.0f) {
        cardNote(
            Note::Info,
            "Held at %.2fs: it advances while the world runs.",
            static_cast<double>(player.time)
        );
    }
    return duration > 0.0f && playhead("##time", player.time, duration);
}

/**
 * @brief Draw clipHead for an Animation.
 *
 * Dragging the playhead stops the animation, which then holds that pose.
 *
 * @param anim     The animation.
 * @param simDelta This frame's simulation step, 0 while the simulation is stopped.
 * @return Whether the playhead was dragged.
 */
inline bool animationHead(Animation& anim, float simDelta) {
    if (!clipHead(anim, Animation::computeDuration(anim), simDelta)) return false;
    anim.playing = false;
    return true;
}

} // namespace Vkm::Engine
