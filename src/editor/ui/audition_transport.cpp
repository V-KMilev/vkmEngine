#include "ui/audition_transport.h"

#include <cstdio>

#include <imgui.h>

#include "base/math/axes.h"
#include "resource/asset/audio_clip_asset.h"
#include "ui/style/editor_icons.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/fields.h"

namespace Vkm::Engine {

void auditionTransport(
    const char* idStr,
    Audio::Device& device,
    Audition& audition,
    const AuditionSource& source,
    float size
) {
    const AudioClipAsset* clip = source.clip;
    const Audio::VoiceId voice = audition.voice;
    const bool open     = device.isPlaying();
    const bool live     = audition.owner == source.owner && device.isVoiceActive(voice);
    const bool held     = live && device.isVoicePaused(voice);
    const bool sounding = live && !held;

    char id[48];

    snprintf(id, sizeof(id), "%sPlay", idStr);
    const Sign  sign    = sounding ? Sign::Pause : Sign::Play;
    const bool  enabled = open && (clip != nullptr || live);
    const char* tooltip = !open ? "No audio device is playing now, so this cannot be heard"
        : sounding ? "Pause the audition"
        : held ? "Resume the audition"
        : "Audition the clip (does not change the scene)";
    ImGui::BeginDisabled(!enabled);
    const bool pressed = signButton(id, sign, tooltip, size, sounding ? &EditorStyle::ACCENT : nullptr);
    ImGui::EndDisabled();
    if (pressed) {
        if (sounding) {
            device.pauseVoice(voice);
        } else if (held) {
            device.resumeVoice(voice);
        } else if (clip != nullptr) {
            audition.stop(device);
            Audio::VoiceParams flat;
            flat.spatial = false;
            audition     = Audition{device.play(*clip, flat), source.owner};
        }
    }

    ImGui::SameLine(0, EditorStyle::px(EditorStyle::PAD));
    snprintf(id, sizeof(id), "%sStop", idStr);
    ImGui::BeginDisabled(!live);
    if (signButton(id, Sign::Stop, "Stop the audition", size)) audition.stop(device);
    ImGui::EndDisabled();
}

void auditionScrubber(
    const char* idStr,
    Audio::Device& device,
    const Audition& audition,
    const AuditionSource& source,
    float width
) {
    const float duration = source.clip ? source.clip->duration() : 0.0f;
    if (duration <= 0.0f) return;

    const Audio::VoiceId voice = audition.voice;
    const bool live = audition.owner == source.owner && device.isVoiceActive(voice);

    char label[48];
    snprintf(label, sizeof(label), "##%s", idStr);
    float cursor = live ? device.voiceCursor(voice) : 0.0f;
    ImGui::BeginDisabled(!live);
    if (playhead(label, cursor, duration, width)) device.seekVoice(voice, cursor);
    ImGui::EndDisabled();
}

} // namespace Vkm::Engine
