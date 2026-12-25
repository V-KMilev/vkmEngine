#pragma once

#include <cstddef>
#include <functional>
#include <unordered_map>

#include "ecs/entity.h"
#include "ui/euler_cache.h"

namespace Vkm::Engine {

struct Animation;
struct EditorContext;
struct Transform;

/// A drag on the timeline, of a keyframe's dot or of the playhead.
struct TimelineDrag {
    int    track = -1;    ///< The lane of the dot: 0 position, 1 rotation, 2 scale. -1 while no dot is dragged.
    size_t index = 0;     ///< The keyframe's index in its track.
    float  fromX = 0.0f;  ///< The pointer's x when the drag began, in screen pixels.
    float  from  = 0.0f;  ///< The time of the dot or the playhead when the drag began, in seconds.
    float  span  = 0.0f;  ///< The time that the ruler showed when the drag began, in seconds. 0 while nothing is dragged.
};

/**
 * @brief The Animation panel.
 *
 * It edits the keyframes of the selected entity's Animation component, and the playhead poses the entity's Transform.
 */
class AnimationPanel {
    public:
        AnimationPanel()  = default;
        ~AnimationPanel() = default;

        AnimationPanel(const AnimationPanel& other) = delete;
        AnimationPanel& operator=(const AnimationPanel& other) = delete;

        AnimationPanel(AnimationPanel && other) = delete;
        AnimationPanel& operator=(AnimationPanel && other) = delete;

    public:
        /**
         * @brief The height of one of the timeline's three lanes: at least a row of a list, and at most twice that.
         *
         * @param room The height for the ruler and the lanes, in screen pixels.
         * @return Screen pixels.
         */
        static float laneHeight(float room);

        /**
         * @brief Draw the panel: the editor for the selected entity, or a text that says what is missing.
         *
         * @param ec The editor context.
         */
        void draw(EditorContext& ec);

    private:
        /**
         * @brief Draw the whole editor on a copy of an Animation and a Transform.
         *
         * @param anim     Edited in place.
         * @param pose     Posed when the playhead moves.
         * @param simDelta This frame's simulation step, as in animationHead.
         * @return Whether a saved field of the animation changed. Playing, pausing and moving the playhead are not such a change.
         */
        bool drawEditor(Animation& anim, Transform& pose, float simDelta);

        /**
         * @brief Draw the buttons that play the clip (clipTransport), and the Set Key button.
         *
         * @param anim The animation being edited.
         * @param pose Stop poses it, and Set Key reads it.
         * @return Whether Set Key was pressed.
         */
        bool drawTransport(Animation& anim, Transform& pose);

        /**
         * @brief Draw the timeline: the ruler, a lane of keyframes for each track, and the playhead.
         *
         * Dragging a dot changes the time of its keyframe, and past the end the ruler shows more. A press anywhere else moves the playhead, which stays on the ruler.
         *
         * @param anim     The animation being edited.
         * @param laneSize The height of each lane, in screen pixels.
         * @param pose     Called when the playhead or a keyframe may have moved.
         * @return Whether a keyframe's time changed.
         */
        bool drawTimeline(Animation& anim, float laneSize, const std::function<void()>& pose);

        /// What the section of one track needs, besides the track itself.
        struct TrackSection {
            const char*                  label;  ///< The text of its header.
            const char*                  tag;    ///< A short text for its ImGui ids, different for each track.
            float                        time;   ///< The time that an added keyframe gets: the playhead's.
            const std::function<void()>& pose;   ///< Called when the track has changed.
        };

        /**
         * @brief Draw the section of one track, which can be folded: its buttons, its easing and the table of its keyframes.
         *
         * @tparam Track The type of the position, the rotation or the scale track.
         * @tparam Edit  Callable as bool(index, in, out): draws one value and returns whether it was edited.
         * @param section The label, the ids, the time of the playhead and the pose callback.
         * @param track   The track to edit.
         * @param live    The value that an added keyframe gets: the transform's now.
         * @param edit    Draws the value of one keyframe and edits it.
         * @return Whether the track was changed.
         */
        template<typename Track, typename Value, typename Edit>
        bool drawTrack(const TrackSection& section, Track& track, const Value& live, Edit edit);

        /**
         * @brief Draw a track's Add and Clear buttons and its easing.
         *
         * @return Whether the track changed.
         */
        template<typename Track, typename Value>
        bool drawTrackButtons(const TrackSection& section, Track& track, const Value& live);

        /**
         * @brief Draw the table of a track's keyframes.
         *
         * @return Whether the track changed.
         */
        template<typename Track, typename Edit>
        bool drawKeys(const TrackSection& section, Track& track, Edit edit);

        /**
         * @brief Draw a disabled editor, with a button over it that adds an Animation to the entity.
         *
         * @param ec        The scene and the history take the new component.
         * @param entity    The selected entity, which has no Animation.
         * @param transform The disabled editor works on a copy of it.
         */
        void drawAddOffer(EditorContext& ec, EntityId entity, const Transform& transform);

    private:
        TimelineDrag m_drag;
        float        m_timeHeld = 0.0f;  ///< The value of a Time cell while it is dragged. The track gets it when the drag ends.

        std::unordered_map<int, EulerCache<int>> m_rotationEulers;  ///< By the keyframe's index.
};

} // namespace Vkm::Engine
