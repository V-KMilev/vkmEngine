#include "panels/inspector/cards.h"
#include "panels/inspector/component_cards.h"

#include <string>

#include <imgui.h>

#include "ecs/component/audio/audio_listener.h"
#include "ecs/component/audio/audio_source.h"
#include "ecs/component/audio/footsteps.h"
#include "ecs/component/audio/ground_sound.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/scene/transform.h"
#include "ecs/settings/environment.h"
#include "io/project/project.h"
#include "resource/asset/audio_clip_asset.h"
#include "ui/audition_transport.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "asset_labels.h"
#include "entity_labels.h"
#include "editor_state.h"
#include "system/audio/audio_system.h"

namespace Vkm::Engine {

namespace {

void noteSpatial(CardContext& card, const AudioSource& source, const AudioClipAsset* clip) {
    if (source.acoustics && !card.scene().environment().acoustics.enabled) {
        cardNote(Note::Info, "The scene's Acoustics are off.");
    }
    if (source.maxDistance <= source.minDistance) {
        cardNote(Note::Warning, "Max Distance is not past Min: nothing is attenuated.");
    }
    if (clip && clip->channels() > 1) {
        cardNote(Note::Warning, "This clip has %u channels: each sticks to one ear.", clip->channels());
    }
    if (!card.scene().has<Transform>(card.id)) {
        cardNote(Note::Warning, "A positioned sound needs a Transform to have a position.");
    }
    // Without a listener the active camera hears (AudioSystem::updateListener).
    if (!findActiveListener(card.scene()) && !card.ec.frame.camera.of(card.scene())) {
        cardNote(Note::Warning, "No active Audio Listener or camera in the scene: this is silent.");
    }
}

void showSourceVoice(CardContext& card, const AudioSource& source, Audio::Device& device) {
    const Audio::VoiceId sourceVoice = card.ec.audioSystem.voiceOf(card.id);
    if (device.isVoiceActive(sourceVoice)) {
        const char*  state  = device.isVoicePaused(sourceVoice) ? "held" : "playing";
        const double cursor = static_cast<double>(device.voiceCursor(sourceVoice));
        ImGui::TextDisabled("Source: %s %.2fs", state, cursor);
    } else {
        ImGui::TextDisabled("%s", source.playing ? "Source: playing" : "Source: idle");
    }
}

} // namespace

CardInfo cardInfo(Tag<AudioSource>) {
    return {"Audio Source", AddSection::Audio, "Plays a sound from here", EditorIcon::Audio};
}

void drawCard(Rows<AudioSource>& c, CardContext& card) {
    const AudioSource& source = c.value();
    c.row<&AudioSource::clip>();
    const AudioClipAsset* clip = card.resources().tryGet(source.clip);
    if (clip) ImGui::TextDisabled("%s", clipFacts(*clip).c_str());
    c.slider<&AudioSource::volume>();
    const Project& project     = card.ec.frame.project;
    const std::string fallback = project.defaultSoundBus.empty() ? "Master alone" : project.defaultSoundBus;
    const std::string none     = "Default: " + fallback;
    c.rowWith<&AudioSource::bus>([&](std::string& bus, const FieldInfo&, MixedParts mixed) {
        return nameCombo("##v", bus, project.soundBuses, none.c_str(), mixed);
    });
    if (!source.bus.empty() && !isAmong(source.bus, project.soundBuses)) {
        cardNote(Note::Warning, "None of the project's sound buses: it plays under the master alone.");
    }
    c.row<&AudioSource::pitch>("%.2fx");
    c.row<&AudioSource::loop>();
    c.row<&AudioSource::playOnStart>();
    c.row<&AudioSource::spatial>();
    if (source.spatial) {
        c.row<&AudioSource::minDistance>("%.2f m");
        c.row<&AudioSource::maxDistance>("%.1f m");
        c.row<&AudioSource::acoustics>();
        noteSpatial(card, source, clip);
    }
    Audio::Device& device = card.ec.audioSystem.device();
    if (device.masterGain() <= 0.0f) {
        cardNote(
            Note::Warning,
            "The mix is muted, by the Audio Listener's volume or the game's: nothing is heard, "
            "the audition too."
        );
    }

    ImGui::Spacing();
    const AuditionSource heard{{source.clip, card.id}, clip};
    auditionTransport("audition", device, card.state().document.audition, heard, ImGui::GetFrameHeight());
    ImGui::SameLine(0, EditorStyle::px(EditorStyle::PAD));
    ImGui::AlignTextToFramePadding();
    showSourceVoice(card, source, device);
    // Disabled without an audition and not hidden, so that the card keeps its height.
    auditionScrubber("auditionTime", device, card.state().document.audition, heard, -1.0f);
    c.more([&] {
        c.row<&AudioSource::priority>();
        if (source.spatial) c.row<&AudioSource::rolloff>();
    });
}

CardInfo cardInfo(Tag<AudioListener>) {
    const char* hint = "Where sound is heard from: usually the camera";
    return {"Audio Listener", AddSection::Audio, hint, EditorIcon::Listener};
}

void drawCard(Rows<AudioListener>& c, CardContext& card) {
    const AudioListener& listener = c.value();
    c.row<&AudioListener::active>();
    c.slider<&AudioListener::volume>();
    // findActiveListener finds only listeners with a Transform.
    const bool     placed = card.scene().has<Transform>(card.id);
    const EntityId heard  = findActiveListener(card.scene());
    if (listener.active && heard && heard != card.id && placed) {
        const EntityName winner = entityName(card.scene(), heard);
        cardNote(Note::Warning, "Not the ear: '%s' is heard from, the lower-numbered entity.", winner.buf);
    }
    if (listener.active && !placed) cardNote(Note::Warning, "It needs a Transform to have a position.");
}

CardInfo cardInfo(Tag<GroundSound>) {
    const char* hint = "What it sounds like underfoot, for every body at and below it";
    return {"Ground Sound", AddSection::Audio, hint, EditorIcon::Audio};
}

void drawCard(Rows<GroundSound>& c, CardContext&) {
    c.row<&GroundSound::step>();
    c.row<&GroundSound::land>();
}

CardInfo cardInfo(Tag<Footsteps>) {
    const char* hint = "Plays the Ground Sound underfoot as a character steps and lands";
    return {"Footsteps", AddSection::Audio, hint, EditorIcon::Audio};
}

void drawCard(Rows<Footsteps>& c, CardContext& card) {
    c.slider<&Footsteps::volume>();
    c.slider<&Footsteps::crouchedVolume>();
    c.slider<&Footsteps::spread>();
    if (!card.scene().has<CharacterController>(card.id)) {
        cardNote(Note::Danger, "No Character Controller: it stands on nothing, so it is silent.");
    }
}

VKM_COMPONENT_CARD(AudioSource)
VKM_COMPONENT_CARD(AudioListener)
VKM_COMPONENT_CARD(GroundSound)
VKM_COMPONENT_CARD(Footsteps)

} // namespace Vkm::Engine
