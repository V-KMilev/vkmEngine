#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "vkm_physics/body.h"
#include "vkm_physics/part.h"
#include "vkm_physics/stepper.h"

#include "core/frame/body_pose.h"
#include "ecs/component/scene/transform.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

class NetSession;
class Scene;
struct Rigidbody;

/**
 * @brief Draws every moving body where it is at the moment of the frame, instead of where the last tick left it (docs/physics/inside.md, "Drawn between ticks").
 */
class DrawnAhead {
    public:
        DrawnAhead();
        ~DrawnAhead();

        DrawnAhead(const DrawnAhead& other) = delete;
        DrawnAhead& operator=(const DrawnAhead& other) = delete;

        DrawnAhead(DrawnAhead && other) = delete;
        DrawnAhead& operator=(DrawnAhead && other) = delete;

    public:
        /**
         * @brief Move each body that this end simulates to where it is @p ahead seconds after its last tick, and remember where that tick placed each bone socket.
         *
         * @param scene The scene that is about to be drawn.
         * @param net   Says which bodies this end simulates.
         * @param ahead Seconds since the last tick, at most @p tick. With 0 nothing moves.
         * @param tick  The tick's length in seconds.
         */
        void carry(Scene& scene, const NetSession& net, float ahead, float tick);

        /**
         * @brief Put every body and every bone socket back to where the last tick left it.
         *
         * What the frame itself wrote to a body stays, such as a teleport. So does a socket that the frame took off its bone.
         *
         * @param scene The scene that carry() was given.
         */
        void putBack(Scene& scene);

    private:
        struct Carried {
            EntityId  entity;
            Transform tick;   ///< As the last tick left it.
            Transform drawn;  ///< As carry() left it.
        };

        struct Placed {
            EntityId  entity;
            EntityId  parent;  ///< When carry() ran.
            Transform tick;    ///< Where the last tick's pose put it.
        };

        /// A body that carry() is about to move.
        struct Due {
            EntityId         entity;
            EntityId         parent;         ///< Null for a root.
            uint32_t         depth = 0;      ///< How many entities are above it.
            const Rigidbody* rb    = nullptr;
            BodyPose         pose;           ///< In the world, as its tick left it.
            bool             posed = false;  ///< Whether it is a bone that an inactive ragdoll poses.
        };

        /// A body that the step moves, kept from frame to frame while `from`, `parts` and `params` stay the same.
        struct Coasting {
            Physics::Body              from;           ///< As its tick left it.
            std::vector<Physics::Part> parts;
            Physics::StepParams        params;
            int                        whole = 0;      ///< How many whole steps were computed.
            Physics::Body              after;          ///< The body after those steps.
            bool                       stays = false;  ///< The step would leave the body out where `after` is (Physics::unfit), so it goes no further.
            bool                       seen  = false;  ///< Whether it was used in this frame.
        };

        /// Fill m_due with the bodies that carry() is to move, each parent before its children. @p net says which bodies this end simulates.
        void listDue(Scene& scene, const NetSession& net);

        /// Where to draw @p due, a body that the step moves, @p steps steps of @p params after its tick.
        Physics::Body coasted(
            const Scene& scene,
            const Due& due,
            const Physics::StepParams& params,
            float steps
        );

    private:
        std::vector<Carried>                   m_carried;
        std::vector<Placed>                    m_sockets;
        uint64_t                               m_epoch = 0;  ///< The Scene::epoch() when carry() ran.
        std::vector<bool>                      m_posed;      ///< By entity slot, whether the animation poses the body.
        std::vector<Physics::Part>             m_parts;      ///< Of the body being computed.
        std::vector<Due>                       m_due;
        std::unordered_map<uint32_t, Coasting> m_coasting;   ///< By entity slot.
};

} // namespace Vkm::Engine
