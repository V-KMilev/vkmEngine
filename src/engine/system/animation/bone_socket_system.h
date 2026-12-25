#pragma once

#include <glm/glm.hpp>

#include "core/system.h"
#include "debug/error/fault_latch.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

struct BoneSocket;
struct SkeletonAsset;

/**
 * @brief Places every entity with a BoneSocket on its bone, from the latest poses.
 */
class BoneSocketSystem : public System {
    public:
        BoneSocketSystem() = default;
        ~BoneSocketSystem() override = default;

        BoneSocketSystem(const BoneSocketSystem& other) = delete;
        BoneSocketSystem& operator=(const BoneSocketSystem& other) = delete;

        BoneSocketSystem(BoneSocketSystem && other) = delete;
        BoneSocketSystem& operator=(BoneSocketSystem && other) = delete;

    public:
        void fixedUpdate(FrameContext& ctx) override;
        void update(FrameContext& ctx) override;

    private:
        /**
         * @brief Write every socket's local Transform from its bone, then end the pass for each FaultLatch.
         *
         * @param ctx Gives the scene, the assets and the poses.
         */
        void place(FrameContext& ctx);

        /**
         * @brief Write every socket's local Transform from its bone.
         *
         * @param ctx Gives the scene, the assets and the poses.
         */
        void placeSockets(FrameContext& ctx);

        /**
         * @brief The pose of the bone that @p socket names, relative to the rig, which is the parent of @p entity.
         *
         * @return Null when there is no such bone, which is logged, or when the rig has no pose yet.
         */
        const glm::mat4* bonePose(const FrameContext& ctx, EntityId entity, const BoneSocket& socket);

        /**
         * @brief The skeleton of @p rig, the parent of socket @p entity.
         *
         * Null, and logged, when it has none with bones.
         */
        const SkeletonAsset* rigSkeleton(const FrameContext& ctx, EntityId entity, EntityId rig);

    private:
        // One each, so that no fault hides another.
        FaultLatch m_noTransform;
        FaultLatch m_unrooted;          ///< No parent, or one without an Animator.
        FaultLatch m_noSkeleton;
        FaultLatch m_bonelessSkeleton;
        FaultLatch m_noBone;
};

} // namespace Vkm::Engine
