#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "core/system.h"
#include "debug/error/fault_latch.h"
#include "ecs/entity.h"
#include "ecs/scene.h"

namespace Vkm::Engine {

class Scene;
struct Ragdoll;

/**
 * @brief Places the bodies of an inactive ragdoll on the animated pose, and lets the physics move those of an active one.
 */
class RagdollSystem : public System, public ISceneObserver {
    public:
        RagdollSystem() = default;
        ~RagdollSystem() override = default;

        RagdollSystem(const RagdollSystem& other) = delete;
        RagdollSystem& operator=(const RagdollSystem& other) = delete;

        RagdollSystem(RagdollSystem && other) = delete;
        RagdollSystem& operator=(RagdollSystem && other) = delete;

    public:
        void init(FrameContext& ctx) override;
        void fixedUpdate(FrameContext& ctx) override;

        /// Stop observing the scene.
        void shutdown(FrameContext& ctx) override;

        /**
         * @brief Destroy a ragdoll's bones together with the entity it belongs to.
         *
         * A bone may have been moved out from under it.
         *
         * @param id The entity being destroyed.
         */
        void onEntityDestroyed(EntityId id) override;

    private:
        /**
         * @brief While @p ragdoll is active, keep its group entity where it was in the world.
         *
         * Afterwards, put it back.
         */
        static void pinRoot(Scene& scene, Ragdoll& ragdoll);

        /// When @p ragdoll becomes active, wake its bodies once.
        static void wakeHandedOver(Scene& scene, Ragdoll& ragdoll);

        /**
         * @brief Place each body of an inactive @p ragdoll on the animated pose.
         *
         * @param ctx     Gives the scene and the tick's poses.
         * @param self    The ragdoll's entity.
         * @param ragdoll `held` is set, and each bone's `posed` says whether the bone was placed.
         */
        void poseBones(FrameContext& ctx, EntityId self, Ragdoll& ragdoll);

        /// Log that @p ragdoll was built while its rig had another scale than @p rigWorld has now.
        void warnIfRescaled(
            const Scene& scene,
            EntityId self,
            const Ragdoll& ragdoll,
            const glm::mat4& rigWorld
        );

    private:
        Scene*     m_scene = nullptr;  ///< The scene that is observed.
        FaultLatch m_scaled;           ///< A ragdoll that was built for another scale of its rig.
};

} // namespace Vkm::Engine
