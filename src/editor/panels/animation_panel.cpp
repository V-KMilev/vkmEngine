#include "panels/animation_panel.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "core/clock.h"
#include "ecs/component/ui/ui_element.h"
#include "actions/animation_actions.h"
#include "actions/component_actions.h"
#include "core/system.h"
#include "ecs/component/animation/animation.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "ui/editor_context.h"
#include "editor_state.h"
#include "ui/style/editor_icons.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/surfaces.h"
#include "ui/widgets/text_lines.h"
#include "entity_labels.h"
#include "ui/style/editor_style.h"
#include "system/animation/animation_system.h"
#include "ui/clip_transport.h"

namespace Vkm::Engine {

namespace {

constexpr int   RULER_TICKS = 10;    ///< How many parts the ruler is divided into.
constexpr float LEAST_SPAN  = 1.0f;  ///< The least time that the ruler shows, in seconds, so that a short animation has room to grow.

constexpr const char* LANES[3] = {"Position", "Rotation", "Scale"};  ///< From the top. TimelineDrag::track is an index into them.

// In design pixels.
constexpr float LANE_NAMES = 84.0f;   ///< The width of the column with the lanes' names.
constexpr float RULER      = 20.0f;
constexpr float TICK_DROP  = 2.0f;    ///< Between the top of the ruler and the text of a tick.
constexpr float KEY_REACH  = 7.0f;    ///< How near to a keyframe's dot a click must be to take it.
constexpr float KEY_DOT    = 3.5f;    ///< The radius of a keyframe's dot.
constexpr float KEY_LIT    = 5.5f;    ///< The radius of a keyframe's dot under the pointer or held.
constexpr float TIME_FIELD = 74.0f;   ///< The width of a keyframe's time field.
constexpr float ADD_WIDTH  = 240.0f;  ///< The width of the button that adds an Animation.
constexpr float ADD_RAISE  = 10.0f;   ///< How much taller than a field that button is.

struct KeyDot {
    int    lane  = -1;
    size_t index = 0;
};

using LaneTimes = std::array<std::vector<float>, 3>;  ///< The keyframes' times of each lane, in seconds.

struct Timeline {
    ImVec2    origin{0.0f, 0.0f};  ///< The top left corner, in screen pixels.
    float     width  = 0.0f;
    float     height = 0.0f;
    float     ruler  = 0.0f;       ///< The height of the ruler, which is above the lanes.
    float     lane   = 0.0f;
    float     left   = 0.0f;       ///< The x of 0 s, in screen pixels.
    float     along  = 1.0f;       ///< The width of `span` on the screen, in pixels. Never 0.
    float     span   = 1.0f;       ///< The time that the timeline shows, in seconds. Never 0.
    LaneTimes times;
    KeyDot    hot;                 ///< The dot under the pointer. Its lane is -1 when there is none.
};

float xOf(const Timeline& timeline, float t) {
    return timeline.left + (t / timeline.span) * timeline.along;
}

float timeAt(const Timeline& timeline, float x) {
    return ((x - timeline.left) / timeline.along) * timeline.span;
}

float laneY(const Timeline& timeline, int index) {
    const float above = timeline.lane * static_cast<float>(index);
    return timeline.origin.y + timeline.ruler + above + timeline.lane * 0.5f;
}

LaneTimes timesOf(const Animation& anim) {
    const auto times = [](const auto& track) {
        std::vector<float> out;
        out.reserve(track.keyframes.size());
        for (const auto& key : track.keyframes) out.push_back(key.t);
        return out;
    };
    return {times(anim.position), times(anim.rotation), times(anim.scale)};
}

void drawRuler(ImDrawList* draw, const Timeline& timeline) {
    const ImU32 faint = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const ImU32 line  = ImGui::GetColorU32(EditorStyle::HAIRLINE);
    const float gap   = EditorStyle::px(EditorStyle::TIGHT);
    for (int i = 0; i <= RULER_TICKS; ++i) {
        const float t = timeline.span * static_cast<float>(i) / RULER_TICKS;
        const float x = xOf(timeline, t);
        draw->AddLine(
            ImVec2(x, timeline.origin.y),
            ImVec2(x, timeline.origin.y + timeline.ruler * 0.4f),
            line
        );
        char tick[16];
        std::snprintf(tick, sizeof(tick), "%.2f", t);
        // The last label stays inside the timeline.
        const float textX = i == RULER_TICKS ? x - gap - ImGui::CalcTextSize(tick).x : x + gap;
        const ImVec2 at(textX, timeline.origin.y + EditorStyle::px(TICK_DROP));
        draw->AddText(at, faint, tick);
    }
}

KeyDot dotUnder(const Timeline& timeline, ImVec2 pointer) {
    const float reach = EditorStyle::px(KEY_REACH);
    const LaneTimes& times = timeline.times;
    KeyDot           hot;
    for (int lane = 0; lane < 3; ++lane) {
        const float y = laneY(timeline, lane);
        for (size_t k = 0; k < times[lane].size(); ++k) {
            const float dx = xOf(timeline, times[lane][k]) - pointer.x;
            const float dy = y - pointer.y;
            if (dx * dx + dy * dy <= reach * reach) hot = {lane, k};
        }
    }
    return hot;
}

// The ruler shows the whole animation. It does not shrink during a drag, or the last dot would slip from under the pointer.
void fitTimeline(Timeline& timeline, const Animation& anim, const TimelineDrag& drag) {
    timeline.span  = std::max({LEAST_SPAN, Animation::computeDuration(anim), drag.span});
    timeline.times = timesOf(anim);
    timeline.hot   = dotUnder(timeline, ImGui::GetIO().MousePos);
}

bool dragOnTimeline(
    TimelineDrag& drag,
    Animation& anim,
    const Timeline& timeline,
    const std::function<void()>& pose
) {
    if (!ImGui::IsItemActive()) {
        drag = {};
        return false;
    }
    const KeyDot hot    = timeline.hot;
    const float pointer = ImGui::GetIO().MousePos.x;
    if (ImGui::IsItemActivated()) {
        drag.track = hot.lane;
        drag.index = hot.index;
        drag.fromX = pointer;
        drag.from  = hot.lane >= 0 ? timeline.times[hot.lane][hot.index] : timeAt(timeline, pointer);
        drag.span  = timeline.span;
    }
    // By as much as the pointer has moved, so a dot that is clicked without moving keeps its time and makes no undo step. At the scale of the press, because the ruler's own changes as the drag goes past the end.
    const float moved = ((pointer - drag.fromX) / timeline.along) * drag.span;
    const float to    = std::max(drag.from + moved, 0.0f);
    // The track is sorted again when a keyframe is dragged past another one.
    const auto retime = [&](auto& track) {
        if (drag.index >= track.keyframes.size() || track.keyframes[drag.index].t == to) return false;
        drag.index = track.setKeyframeTime(drag.index, to);
        return true;
    };
    bool changed = false;
    switch (drag.track) {
        case 0:  changed = retime(anim.position); break;
        case 1:  changed = retime(anim.rotation); break;
        case 2:  changed = retime(anim.scale);    break;
        default:
            anim.time    = std::min(to, timeline.span);
            anim.playing = false;
            break;
    }
    pose();
    return changed;
}

void drawLanes(ImDrawList* draw, const Timeline& timeline, const TimelineDrag& drag) {
    const LaneTimes& times = timeline.times;
    const KeyDot hot = timeline.hot;
    const ImU32 label = ImGui::GetColorU32(EditorStyle::TEXT_LABEL);
    const ImU32 line  = ImGui::GetColorU32(EditorStyle::HAIRLINE);
    const ImU32 lit   = ImGui::GetColorU32(EditorStyle::ACCENT);
    const float right = timeline.origin.x + timeline.width;
    for (int lane = 0; lane < 3; ++lane) {
        const float y     = laneY(timeline, lane);
        const float top   = y - timeline.lane * 0.5f;
        const float nameX = timeline.origin.x + EditorStyle::px(EditorStyle::PAD);
        const ImVec2 name(nameX, y - ImGui::GetTextLineHeight() * 0.5f);
        draw->AddText(name, label, LANES[lane]);
        draw->AddLine(ImVec2(timeline.origin.x, top), ImVec2(right, top), line);
        draw->AddLine(ImVec2(timeline.left, y), ImVec2(xOf(timeline, timeline.span), y), line);
        for (size_t k = 0; k < times[lane].size(); ++k) {
            const bool   held = lane == drag.track && k == drag.index;
            const bool   lift = (lane == hot.lane && k == hot.index) || held;
            const ImU32  ink  = lift ? lit : ImGui::GetColorU32(ImGuiCol_Text);
            const ImVec2 dot(xOf(timeline, times[lane][k]), y);
            draw->AddCircleFilled(dot, EditorStyle::px(lift ? KEY_LIT : KEY_DOT), ink);
        }
    }
}

} // namespace

void AnimationPanel::draw(EditorContext& ec) {
    const Scene& scene = ec.world();
    const EntityId id  = ec.state.document.selection.active();

    // While a world opens, the selection is still the one of the old world.
    if (ec.opening || !scene.isAlive(id)) {
        const char* how = "Select an entity, in the view or the Hierarchy, to animate it.";
        emptyStateHeading(EditorIcon::Anim, "Nothing selected", how, 0);
        return;
    }

    ImGui::Text("Target: %s  (#%u)", entityName(scene, id).buf, id.slot());

    const Transform* transform = scene.tryGet<Transform>(id);
    if (!transform) {
        // A UI element has no Transform, because its canvas places it.
        if (scene.has<UIElement>(id)) {
            ImGui::TextDisabled(
                "This is a UI element: its canvas places it, so there is no "
                "Transform to animate."
            );
            ImGui::TextDisabled("Move it from a behavior by writing UIElement::position.");
        } else {
            ImGui::TextDisabled(
                "Animation drives a Transform - add one from the Inspector's "
                "Add Component menu."
            );
        }
        return;
    }

    const Animation* anim = scene.tryGet<Animation>(id);
    if (!anim) {
        drawAddOffer(ec, id, *transform);
        return;
    }
    // The editor works on a copy, which is given to the world as one undo step a frame. The steps of one gesture are merged.
    EditorActions::AnimationEdit edit{*anim, *transform};
    edit.keyed = drawEditor(edit.anim, edit.pose, ec.frame.clock.simDelta());
    EditorActions::editAnimation(ec, id, edit, edit.keyed ? "Edit Animation" : "Scrub Animation");
}

bool AnimationPanel::drawEditor(Animation& anim, Transform& pose, float simDelta) {
    const std::function<void()> poseHere = [&] { AnimationSystem::poseAt(anim, anim.time, pose); };

    bool keyed = drawTransport(anim, pose);
    if (animationHead(anim, simDelta)) poseHere();

    ImGui::Spacing();
    // The lanes take the height that is visible under the playhead, less one row. The tracks' tables are scrolled to.
    const float room = ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing();
    keyed |= drawTimeline(anim, laneHeight(room), poseHere);

    ImGui::Spacing();
    sectionLabel("Tracks");

    const auto vec3Cell = [](size_t, const glm::vec3& in, glm::vec3& out) {
        out = in;
        return vec3Fields(glm::value_ptr(out), {"##v", 0.0f, 0.0f, 0.01f, "%.3f"});
    };
    const auto quatCell = [this](size_t index, const glm::quat& in, glm::quat& out) {
        EulerCache<int>& cache = m_rotationEulers[static_cast<int>(index)];
        cache.sync(static_cast<int>(index), in);
        if (vec3Fields(cache.degrees(), {"##v", 0.0f, 0.0f, 0.25f, "%.1f"})) {
            out = cache.toQuat();
            return true;
        }
        out = in;
        return false;
    };

    keyed |= drawTrack({"Position", "P", anim.time, poseHere}, anim.position, pose.position, vec3Cell);
    keyed |= drawTrack({"Rotation", "R", anim.time, poseHere}, anim.rotation, pose.rotation, quatCell);
    keyed |= drawTrack({"Scale", "S", anim.time, poseHere}, anim.scale, pose.scale, vec3Cell);
    return keyed;
}

bool AnimationPanel::drawTransport(Animation& anim, Transform& pose) {
    const float height = ImGui::GetFrameHeight();
    const float gap    = EditorStyle::px(EditorStyle::PAD);

    if (clipTransport("an", anim)) AnimationSystem::poseAt(anim, anim.time, pose);

    ImGui::SameLine(0, gap);
    const char* setKeyTip = "Set Key: add/replace keyframes on all 3 tracks at the current time";
    if (!iconButton("ankey", EditorIcon::Key, setKeyTip, height)) return false;
    anim.position.setKeyframe(anim.time, pose.position);
    anim.rotation.setKeyframe(anim.time, pose.rotation);
    anim.scale.setKeyframe(anim.time, pose.scale);
    return true;
}

float AnimationPanel::laneHeight(float room) {
    const float least = EditorStyle::px(EditorStyle::LIST_ROW);
    const float share = (room - EditorStyle::px(RULER)) / 3.0f;
    return std::clamp(share, least, least * 2.0f);
}

bool AnimationPanel::drawTimeline(Animation& anim, float laneSize, const std::function<void()>& pose) {
    Timeline timeline;
    timeline.origin = ImGui::GetCursorScreenPos();
    timeline.width  = ImGui::GetContentRegionAvail().x;
    timeline.ruler  = EditorStyle::px(RULER);
    timeline.lane   = laneSize;
    timeline.height = timeline.ruler + laneSize * 3.0f;
    const float names = EditorStyle::px(LANE_NAMES);
    timeline.left  = timeline.origin.x + names;
    timeline.along = std::max(timeline.width - names - EditorStyle::px(EditorStyle::PAD), 1.0f);
    ImGui::InvisibleButton("##timeline", ImVec2(timeline.width, timeline.height));

    fitTimeline(timeline, anim, m_drag);
    const bool changed = dragOnTimeline(m_drag, anim, timeline, pose);
    fitTimeline(timeline, anim, m_drag);

    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 end(timeline.origin.x + timeline.width, timeline.origin.y + timeline.height);
    const float round = EditorStyle::px(EditorStyle::RADIUS_FIELD);
    draw->AddRectFilled(timeline.origin, end, ImGui::GetColorU32(ImGuiCol_FrameBg), round);
    drawRuler(draw, timeline);
    drawLanes(draw, timeline, m_drag);

    const ImU32 lit  = ImGui::GetColorU32(EditorStyle::ACCENT);
    // A last key that is pulled left of the playhead leaves it past the end.
    const float head = xOf(timeline, std::min(anim.time, timeline.span));
    draw->AddLine(
        ImVec2(head, timeline.origin.y),
        ImVec2(head, end.y),
        lit,
        EditorStyle::px(EditorStyle::MARK_LINE)
    );
    if (timeline.hot.lane >= 0 && ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    return changed;
}

template<typename Track, typename Value, typename Edit>
bool AnimationPanel::drawTrack(const TrackSection& section, Track& track, const Value& live, Edit edit) {
    char header[48];
    std::snprintf(
        header,
        sizeof(header),
        "%s  (%zu)###%s",
        section.label,
        track.keyframes.size(),
        section.tag
    );
    if (!beginFold(header, true)) return false;
    bool changed = drawTrackButtons(section, track, live);
    if (!track.keyframes.empty()) changed |= drawKeys(section, track, edit);
    endFold();
    return changed;
}

template<typename Track, typename Value>
bool AnimationPanel::drawTrackButtons(const TrackSection& section, Track& track, const Value& live) {
    const float side = ImGui::GetFrameHeight();
    bool changed     = false;
    char addId[16];
    std::snprintf(addId, sizeof(addId), "ka%s", section.tag);
    const char* addTip = "Add/replace a keyframe at the current time from the live transform";
    if (iconButton(addId, EditorIcon::Plus, addTip, side)) {
        track.setKeyframe(section.time, live);
        section.pose();
        changed = true;
    }
    ImGui::SameLine();

    char clearId[16];
    std::snprintf(clearId, sizeof(clearId), "kc%s", section.tag);
    ImGui::BeginDisabled(track.keyframes.empty());
    const bool clear = iconButton(clearId, EditorIcon::Trash, "Clear every keyframe on this track", side);
    ImGui::EndDisabled();
    if (clear) {
        track.keyframes.clear();
        changed = true;
    }
    ImGui::SameLine(0, EditorStyle::px(EditorStyle::GUTTER));

    char easingId[24];
    std::snprintf(easingId, sizeof(easingId), "##e%s", section.tag);
    return drawEnumCombo(easingId, track.easing) || changed;
}

template<typename Track, typename Edit>
bool AnimationPanel::drawKeys(const TrackSection& section, Track& track, Edit edit) {
    char tableId[16];
    std::snprintf(tableId, sizeof(tableId), "##kt%s", section.tag);
    const ImGuiTableFlags flags = ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit
        | ImGuiTableFlags_RowBg;
    if (!ImGui::BeginTable(tableId, 4, flags)) return false;
    ImGui::TableSetupColumn("#");
    ImGui::TableSetupColumn("Time");
    ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("##del");
    ImGui::TableHeadersRow();

    // After the loop, because each change alters the array that the rows read.
    using Value = decltype(track.keyframes.front().v);
    int   retimeIndex = -1;
    int   deleteIndex = -1;
    int   valueIndex  = -1;
    float retimeTo    = 0.0f;
    Value valueTo{};
    for (size_t k = 0; k < track.keyframes.size(); ++k) {
        const auto& key = track.keyframes[k];
        ImGui::TableNextRow();
        ImGui::PushID(static_cast<int>(k));
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%zu", k);

        ImGui::TableNextColumn();
        // Setting the time in the track would sort the rows again during the drag.
        float at = ImGui::GetActiveID() == ImGui::GetID("##t") ? m_timeHeld : key.t;
        ImGui::SetNextItemWidth(EditorStyle::px(TIME_FIELD));
        dragFloat(&at, {"##t", 0.0f, FLT_MAX, 0.005f});
        if (ImGui::IsItemActive()) m_timeHeld = at;
        if (ImGui::IsItemDeactivatedAfterEdit() && at != key.t) {
            retimeIndex = static_cast<int>(k);
            retimeTo    = at;
        }

        ImGui::TableNextColumn();
        Value edited{};
        if (edit(k, key.v, edited)) {
            valueIndex = static_cast<int>(k);
            valueTo    = edited;
        }
        ImGui::TableNextColumn();
        if (removeButton("kdel", "Delete this keyframe")) deleteIndex = static_cast<int>(k);
        ImGui::PopID();
    }
    ImGui::EndTable();

    if (deleteIndex >= 0) {
        track.removeKeyframe(static_cast<size_t>(deleteIndex));
    } else if (retimeIndex >= 0) {
        track.setKeyframeTime(static_cast<size_t>(retimeIndex), std::max(0.0f, retimeTo));
    } else if (valueIndex >= 0) {
        track.keyframes[static_cast<size_t>(valueIndex)].v = valueTo;
    } else {
        return false;
    }
    section.pose();
    return true;
}

void AnimationPanel::drawAddOffer(EditorContext& ec, EntityId entity, const Transform& transform) {
    Animation preview;
    Transform pose = transform;

    const ImVec2 start = ImGui::GetCursorScreenPos();
    const float  width = ImGui::GetContentRegionAvail().x;
    // Measured before the disabled editor is drawn, which is taller than the panel.
    const float visibleHeight = ImGui::GetContentRegionAvail().y;

    // The real editor, on copies that are thrown away. A disabled item takes the pointer from the button over it, unless it allows the overlap.
    ImGui::BeginDisabled();
    ImGui::PushItemFlag(ImGuiItemFlags_AllowOverlap, true);
    drawEditor(preview, pose, ec.frame.clock.simDelta());
    ImGui::PopItemFlag();
    ImGui::EndDisabled();

    const float endY         = std::min(ImGui::GetCursorScreenPos().y, start.y + visibleHeight);
    const float buttonWidth  = EditorStyle::px(ADD_WIDTH);
    const float buttonHeight = ImGui::GetFrameHeight() + EditorStyle::px(ADD_RAISE);
    const ImVec2 buttonOrigin(
        start.x + (width - buttonWidth) * 0.5f,
        (start.y + endY) * 0.5f - buttonHeight * 0.5f
    );

    const float halo = EditorStyle::px(EditorStyle::GUTTER);
    ImGui::GetWindowDrawList()->AddRectFilled(
        ImVec2(buttonOrigin.x - halo, buttonOrigin.y - halo),
        ImVec2(buttonOrigin.x + buttonWidth + halo, buttonOrigin.y + buttonHeight + halo),
        ImGui::GetColorU32(EditorStyle::OVERLAY_BG),
        EditorStyle::px(EditorStyle::RADIUS_FIELD)
    );

    ImGui::SetCursorScreenPos(buttonOrigin);
    if (!ImGui::Button("Add Animation Component", ImVec2(buttonWidth, buttonHeight))) return;

    EditorActions::addComponent(ec, {entity}, Animation{}, "Animation", "Add Animation");
}

} // namespace Vkm::Engine
