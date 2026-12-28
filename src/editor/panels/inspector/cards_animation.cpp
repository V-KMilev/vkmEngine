#include "panels/inspector/cards.h"
#include "panels/inspector/component_cards.h"

#include <string>
#include <vector>

#include <imgui.h>

#include "ecs/component/animation/animation.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/animation/bone_socket.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/transform.h"
#include "actions/animation_actions.h"
#include "actions/component_actions.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "ui/style/editor_tips.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/lists.h"
#include "ui/widgets/text_lines.h"
#include "editor_state.h"
#include "core/clock.h"
#include "ui/clip_transport.h"

namespace Vkm::Engine {

namespace {

constexpr float ADDED_SPEED_STEP = 1.0f;  ///< How much faster than the last one a new speed clip starts to play, in meters per second.

bool pickBone(const SkeletonAsset* skeleton, std::string& bone, MixedParts mixed) {
    ImGui::BeginDisabled(skeleton == nullptr);
    const int picked = searchCombo("##v", bone.empty() ? "(none)" : bone.c_str(), [&] {
        std::vector<ComboRow> rows;
        rows.push_back({"(none)", bone.empty()});
        // The skeleton can go away while the list is open.
        if (!skeleton) {
            ImGui::CloseCurrentPopup();
            return rows;
        }
        // One pass is enough, because a parent always comes before its children.
        std::vector<int> depth(skeleton->bones.size(), 0);
        for (size_t i = 0; i < skeleton->bones.size(); ++i) {
            const Bone& joint = skeleton->bones[i];
            depth[i] = joint.parent < 0 ? 0 : depth[static_cast<size_t>(joint.parent)] + 1;
            rows.push_back({joint.name, joint.name == bone, false, depth[i]});
        }
        return rows;
    }, EditorIcon::None, mixed);
    ImGui::EndDisabled();
    if (picked < 0) return false;
    bone = picked == 0 ? std::string() : skeleton->bones[static_cast<size_t>(picked) - 1].name;
    return true;
}

void speedClipRows(Rows<Animator>& c) {
    std::vector<SpeedClip>& clips = c.value().speedClips;
    bool ordered = true;
    const auto sameStanceBefore = [&](size_t i) -> const SpeedClip* {
        for (size_t k = i; k-- > 0;) {
            if (clips[k].stance == clips[i].stance) return &clips[k];
        }
        return nullptr;
    };
    c.each<&Animator::speedClips>([&](Rows<SpeedClip>& entry, size_t i) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("Speed clip %zu", i + 1);
        const bool remove = removeButton("remove", "Remove this clip");
        entry.row<&SpeedClip::clip>();
        entry.row<&SpeedClip::fromSpeed>("%.2f m/s");
        entry.row<&SpeedClip::stance>();
        entry.row<&SpeedClip::naturalSpeed>("%.2f m/s");
        const SpeedClip* before = sameStanceBefore(i);
        if (before && entry.value().fromSpeed <= before->fromSpeed) ordered = false;
        return remove;
    });
    if (!ordered) {
        cardNote(Note::Warning, "Each stance's speed clips run slow to fast: each faster than the last.");
    }
    if (ImGui::Button("+  Add Speed Clip", ImVec2(-1.0f, 0.0f))) {
        SpeedClip next;
        if (!clips.empty()) {
            next.fromSpeed = clips.back().fromSpeed + ADDED_SPEED_STEP;
            next.stance    = clips.back().stance;
        }
        clips.push_back(next);
        c.edited();
    }
}

} // namespace

CardInfo cardInfo(Tag<Animation>) {
    const char* hint = "Plays a clip on its transform: a door, a bob";
    return {"Animation", AddSection::Animation, hint, EditorIcon::Anim};
}

void drawCard(Rows<Animation>& c, CardContext& card) {
    Animation& anim = c.value();

    bool moved = clipTransport("anim", anim);
    c.row<&Animation::speed>("%.2fx");
    c.row<&Animation::looping>();
    c.row<&Animation::length>("%.2f s");
    c.row<&Animation::playOnStart>();
    moved |= animationHead(anim, card.ec.frame.clock.simDelta());
    const auto keys = [&anim](const char* label, auto track) {
        const size_t count = (anim.*track).keyframes.size();
        ImGui::TextDisabled(
            "%s: %zu key%s, %.2fs",
            label,
            count,
            count == 1 ? "" : "s",
            (anim.*track).duration()
        );
    };
    keys("Position", &Animation::position);
    keys("Rotation", &Animation::rotation);
    keys("Scale", &Animation::scale);
    cardNote(Note::Info, "Its keyframes are the Animation panel's.");

    // Posed after the card has pushed its own undo step.
    if (!moved || !card.scene().has<Transform>(card.id)) return;
    EditorCoreContext& ec = card.ec;
    const EntityId     id = card.id;
    card.after = [&ec, id] { EditorActions::poseAtPlayhead(ec, id, "Scrub Animation"); };
}

CardInfo cardInfo(Tag<Animator>) {
    return {"Animator", AddSection::Animation, "Poses a rigged mesh with clips", EditorIcon::Skeleton};
}

void drawCard(Rows<Animator>& c, CardContext& card) {
    Animator& animator = c.value();
    c.row<&Animator::skeleton>();
    c.row<&Animator::clip>();
    const SkeletonAsset* rig = card.resources().tryGet(animator.skeleton);
    const AnimationClipAsset* clip = card.resources().tryGet(animator.clip);
    if (rig) ImGui::TextDisabled("%zu bones", rig->bones.size());
    // SkeletalAnimationSystem::resolveClip refuses a clip of another rig.
    if (rig && clip && clip->skeleton != rig->name()) {
        const char* owner = clip->skeleton.c_str();
        cardNote(Note::Danger, "The clip is for rig '%s': the bind pose holds until they match.", owner);
    }

    clipTransport("rig", animator);
    c.row<&Animator::speed>("%.2fx");
    c.row<&Animator::looping>();
    c.row<&Animator::playOnStart>();

    clipHead(animator, clip ? clip->duration : 0.0f, card.ec.frame.clock.simDelta());
    if (!clip && animator.skeleton) cardNote(Note::Info, "No clip: holding the bind pose.");
    speedClipRows(c);
    if (clip && !clip->markers.empty()) {
        for (const ClipMarker& marker : clip->markers) {
            ImGui::TextDisabled("Marker %s at %.2fs", marker.name.c_str(), static_cast<double>(marker.time));
        }
        cardNote(Note::Info, "Markers fire as AnimationEvent; they are set in its file's .import.");
    }
}

CardInfo cardInfo(Tag<BoneSocket>) {
    const char* hint = "Follows a bone of a rig: a sword in a hand";
    return {"Bone Socket", AddSection::Animation, hint, EditorIcon::Socket};
}

void drawCard(Rows<BoneSocket>& c, CardContext& card) {
    BoneSocket& socket = c.value();
    // BoneSocketSystem writes the local Transform in the rig's space, so the rig must be the direct parent.
    const Hierarchy* node = card.scene().tryGet<Hierarchy>(card.id);
    const Animator* animator = card.scene().tryGet<Animator>(node ? node->parent() : EntityId{});
    const SkeletonAsset* skeleton = animator ? card.resources().tryGet(animator->skeleton) : nullptr;
    if (!animator) {
        cardNote(Note::Danger, "The parent is not a rig: drag this onto the entity with the Animator.");
    } else if (!skeleton) {
        cardNote(Note::Danger, "The rig above names no skeleton: pick one on its Animator.");
    }

    const auto bones = [&](std::string& bone, const FieldInfo&, MixedParts mixed) {
        return pickBone(skeleton, bone, mixed);
    };
    c.rowWith<&BoneSocket::bone>(bones);
    if (skeleton && !socket.bone.empty() && skeleton->indexOf(socket.bone) < 0) {
        const char* rig = skeleton->name().c_str();
        cardNote(Note::Danger, "Rig '%s' has no bone '%s': it stays put.", rig, socket.bone.c_str());
    }

    // BoneSocketSystem writes the Transform from the offset.
    sectionLabel("Offset");
    itemTip("%s", c.infoOf<&BoneSocket::offset>().tip);
    c.nested<&BoneSocket::offset>([&](Rows<Transform>& offset) {
        transformRows(offset, card.memory.socketEuler, card.id);
    });
}

VKM_COMPONENT_CARD(Animation)
VKM_COMPONENT_CARD(Animator)
VKM_COMPONENT_CARD(BoneSocket)

} // namespace Vkm::Engine
