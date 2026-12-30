#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/system.h"
#include "debug/error/fault_latch.h"
#include "ecs/entity.h"
#include "core/frame/pose_buffer.h"
#include "system/animation/pose/clip_pose.h"
#include "system/animation/pose/ragdoll_pose.h"
#include "system/animation/playback.h"

namespace Vkm::Engine {

struct Animator;
struct Ragdoll;

class ResourceManager;
class Scene;
struct AnimationClipAsset;
struct SkeletonAsset;

/**
 * @brief Moves every Animator's clips on, poses its rig and publishes the poses as FrameProducts::poses.
 */
class SkeletalAnimationSystem : public System {
    public:
        SkeletalAnimationSystem() = default;
        ~SkeletalAnimationSystem() override = default;

        SkeletalAnimationSystem(const SkeletalAnimationSystem& other) = delete;
        SkeletalAnimationSystem& operator=(const SkeletalAnimationSystem& other) = delete;

        SkeletalAnimationSystem(SkeletalAnimationSystem && other) = delete;
        SkeletalAnimationSystem& operator=(SkeletalAnimationSystem && other) = delete;

    public:
        void update(FrameContext& ctx) override;
        void fixedUpdate(FrameContext& ctx) override;

    private:
        /**
         * @brief One rig to pose, with its assets already looked up.
         */
        struct RigWork {
            uint32_t animatorIndex = 0;  ///< Into the component's storage.
            uint32_t entityIndex   = 0;  ///< Of the rig's entity.
            uint32_t slice         = 0;  ///< Of the pose buffer.

            const SkeletonAsset* skeleton = nullptr;

            const Ragdoll* ragdoll   = nullptr;          ///< Moves this rig; null when a clip does.
            uint32_t       firstBody = 0;                ///< Into m_ragdollBodies.
            glm::mat4      toRig     = glm::mat4(1.0f);  ///< From the world into the space of the rig's entity.

            const AnimationClipAsset* clip     = nullptr;  ///< Null for the bind pose.
            const AnimationClipAsset* fadeClip = nullptr;  ///< The one being faded out; null when none is.

            uint32_t firstOverlay = 0;  ///< Into m_overlays.
            uint32_t overlayCount = 0;

            PlaybackStep step;
        };

        /**
         * @brief Pose every rig, after moving the clips on by @p step.
         *
         * @param ctx             Receives the pose buffer.
         * @param step            Seconds, 0 outside a tick.
         * @param announceMarkers Whether to send an event for each marker passed.
         */
        void run(FrameContext& ctx, float step, bool announceMarkers);

        /**
         * @brief Pose the rigs of the active ragdolls again from their bodies.
         *
         * @param ctx Gives the scene with the bodies and the rigs.
         * @return False when a rig gained or lost a ragdoll since the tick, or changed its skeleton.
         */
        bool reposeRagdolls(FrameContext& ctx);

        /**
         * @brief Pose the rigs that a clip or a behavior moves as they are @p seconds after the last tick, for drawing only.
         *
         * @param ctx     Gives the scene and the assets.
         * @param seconds With 0 the tick's poses stay.
         */
        void poseBetweenTicks(FrameContext& ctx, float seconds);

        /**
         * @brief Pose every rig into the buffer, which is empty.
         *
         * @param ctx  Gives the scene and the assets.
         * @param step Seconds to move the clips on by, 0 outside a tick.
         */
        void poseRigs(FrameContext& ctx, float step);

        /**
         * @brief Fill m_work with every rig whose skeleton has bones, in the order of their entity slots.
         *
         * @param ctx  Gives the scene and the assets.
         * @param step Seconds to move the overlays' fades on by, 0 outside a tick, when no clip goes on to its next one either.
         */
        void gatherRigs(FrameContext& ctx, float step);

        /**
         * @brief Look up the clips of an Animator's overlays, for @p work.
         *
         * @param resources Holds the clips.
         * @param animator  Has the overlays.
         * @param work      Gets its range of m_overlays.
         * @param seconds   Seconds after the last tick at which they are shown.
         */
        void gatherOverlays(
            const ResourceManager& resources,
            const Animator& animator,
            RigWork& work,
            float seconds
        );

        /// What @p work's rig shows @p seconds after its last tick.
        PoseSample sampleOf(const RigWork& work, const Animator& animator, float seconds) const;

        /// Move each rig of m_work on by @p step seconds and pose it, the rigs in parallel.
        void evaluateRigs(FrameContext& ctx, float step);

        /**
         * @brief The clip that @p handle names, if it fits the rig.
         *
         * One that does not is logged.
         *
         * @param resources Holds the clip.
         * @param handle    May be null.
         * @param skeleton  The skeleton of the rig.
         * @return Null when there is none, or when it does not fit.
         */
        const AnimationClipAsset* resolveClip(
            const ResourceManager& resources,
            const AnimationClipHandle& handle,
            const SkeletonAsset& skeleton
        );

        /**
         * @brief Give every descendant of @p entity the pose of @p work, down to any with an Animator of its own.
         *
         * @param scene     Holds the hierarchy.
         * @param resources Holds the meshes.
         * @param entity    Does not get the pose itself.
         * @param work      The rig whose pose it is.
         */
        void stampDescendants(
            Scene& scene,
            const ResourceManager& resources,
            EntityId entity,
            const RigWork& work
        );

        /**
         * @brief Queue an AnimationEvent for every marker passed in this tick.
         *
         * @param ctx Gives the scene and the event bus.
         */
        void publishMarkers(FrameContext& ctx);

        /**
         * @brief Log a skinned mesh made for another rig, or one that is not at its rig's origin.
         *
         * @param scene     Holds the components.
         * @param resources Holds the mesh.
         * @param entity    Has the mesh.
         * @param skeleton  The skeleton of the rig that poses it.
         * @param onRig     Whether @p entity has the Animator itself, so that its Transform is the rig's.
         */
        void checkSkinnedMesh(
            const Scene& scene,
            const ResourceManager& resources,
            EntityId entity,
            const SkeletonAsset& skeleton,
            bool onRig
        );

    private:
        PoseBuffer                  m_poses;
        std::vector<RigWork>        m_work;
        std::vector<const RigWork*> m_betweenTicks;
        std::vector<OverlayClip>    m_overlays;      ///< Those of one rig after another.

        std::vector<RagdollBodyPose> m_ragdollBodies;  ///< Those of one rig after another.
        std::vector<EntityId>        m_stamping;       ///< What stampDescendants() still has to visit.

        uint64_t m_epoch = 0;  ///< The Scene::epoch() of the poses.

        FaultLatch m_clipMismatch;
        FaultLatch m_rigMismatch;
        FaultLatch m_meshOffset;
};

} // namespace Vkm::Engine
