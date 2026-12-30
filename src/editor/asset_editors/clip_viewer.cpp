#include "asset_editors/clip_viewer.h"

#include <algorithm>
#include <cstdio>
#include <utility>

#include <imgui.h>

#include "preview/preview_cache.h"
#include "core/clock.h"
#include "base/fnv1a.h"
#include "core/frame_context.h"
#include "ui/editor_context.h"
#include "preview/asset_pictures.h"
#include "preview/preview_assets.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/resource_manager.h"
#include "system/animation/playback.h"
#include "ui/style/editor_style.h"
#include "ui/style/editor_tips.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/text_lines.h"
#include "ui/clip_transport.h"
#include "system/animation/pose/clip_pose.h"

namespace Vkm::Engine {

namespace {

constexpr float SLOWEST = 0.05f;  ///< A factor of the clip's own speed.

void drawNothingPlays(const char* why) {
    const ImVec2 room  = ImGui::GetContentRegionAvail();
    const ImVec2 words = ImGui::CalcTextSize(why);
    const float x = ImGui::GetCursorPosX() + std::max(0.0f, (room.x - words.x) * 0.5f);
    const float y = ImGui::GetCursorPosY() + std::max(0.0f, (room.y - words.y) * 0.5f);
    ImGui::SetCursorPos(ImVec2(x, y));
    ImGui::TextDisabled("%s", why);
}

} // namespace

ClipViewer::ClipViewer(StorageIndex key)
    : AssetEditor(AssetType::AnimationClip, key)
    , m_viewport(PreviewCache::viewportKey(AssetType::AnimationClip, key))
{}

const Resource* ClipViewer::asset(const ResourceManager& resources) const {
    return resources.tryGet(AnimationClipHandle{key()});
}

void ClipViewer::draw(EditorContext& ec) {
    ResourceManager& resources = ec.frame.resources;
    const AnimationClipAsset& clip = resources.get(AnimationClipHandle{key()});
    const SkeletonHandle rig = resources.findByName<SkeletonAsset>(clip.skeleton);
    const SkeletonAsset* skeleton = resources.tryGet(rig);

    const char* nothing = nullptr;
    if (!skeleton) {
        nothing = "Its skeleton is not loaded";
    } else if (!clipFitsRig(clip, *skeleton)) {
        nothing = "It does not fit its skeleton";
    }

    if (m_head.playing && !nothing) {
        const float step    = ec.frame.clock.deltaTime() * m_head.speed;
        const HeadMove move = advanceHead(m_head.time, clip.duration, step, m_head.looping);
        if (move == HeadMove::RanOut) m_head.playing = false;
    }

    const auto view = [&] {
        std::vector<PreviewDraw> draws;
        if (!nothing) {
            const PoseSample head{&clip, m_head.time};
            draws = posedFigure(resources, *skeleton, head, m_pose);
            for (PreviewDraw& draw : draws) {
                const MaterialHandle own = ownMaterial(resources, resources.get(draw.mesh).material);
                draw.material = own ? own : neutralPreviewMaterial(resources);
            }
            if (draws.empty()) nothing = "No mesh is rigged to its skeleton";
        }
        m_meshes = draws.size();
        if (nothing) {
            drawNothingPlays(nothing);
        } else {
            uint64_t version = fnv1a64Bytes(&m_head.time, sizeof(m_head.time), clip.version());
            for (const PreviewDraw& draw : draws) {
                const uint64_t stamps[] = {
                    resources.get(draw.mesh).version(),
                    resources.get(draw.material).version(),
                    draw.material.id()
                };
                version = fnv1a64Bytes(stamps, sizeof(stamps), version);
            }
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            const ImVec2 room   = ImGui::GetContentRegionAvail();
            m_viewport.draw(ec, std::move(draws), version, glm::vec2(0.0f));
            drawUsedBy(ec, origin, ImVec2(origin.x + room.x, origin.y + room.y));
        }
    };
    viewAndDetails(view, [&] { drawDetails(clip, skeleton); });
}

void ClipViewer::drawDetails(const AnimationClipAsset& clip, const SkeletonAsset* skeleton) {
    sectionLabel("Play");
    clipTransport("clip", m_head);
    propDrag(&m_head.speed, {"Speed", SLOWEST, MAX_PLAY_SPEED, 0.005f, "%.2fx", "Of the clip's own speed"});
    propCheckbox("Loop", &m_head.looping, "Wraps at the clip's end rather than stopping");
    // A clip that has ended starts again when it is played.
    if (m_head.playing && !m_head.looping && m_head.time >= clip.duration) m_head.time = 0.0f;
    drawPropertyLabel("Time");
    // Dragging the time pauses the clip.
    if (playhead("##time", m_head.time, std::max(clip.duration, 0.0f))) m_head.playing = false;

    ImGui::Spacing();
    sectionLabel("Clip");
    char line[96];
    std::snprintf(line, sizeof(line), "%.2f s", static_cast<double>(clip.duration));
    factRow("Length", line);
    factRow("Skeleton", clip.skeleton.empty() ? "(none)" : clip.skeleton.c_str());
    std::snprintf(line, sizeof(line), "%zu", skeleton ? skeleton->bones.size() : clip.bones.size());
    factRow("Bones", line);
    std::snprintf(line, sizeof(line), "%zu", clip.markers.size());
    factRow("Markers", line);
    std::snprintf(line, sizeof(line), "%zu mesh(es)", m_meshes);
    factRow("Played on", line);
    itemTip("The meshes rigged to its skeleton, each in its model's material where that is known");
}

} // namespace Vkm::Engine
