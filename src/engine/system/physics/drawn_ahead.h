#pragma once

#include <cstdint>
#include <vector>

#include "vkm_physics/stepper.h"

#include "core/frame/body_pose.h"
#include "ecs/component/scene/transform.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

class NetSession;
class Scene;
struct Rigidbody;

/// An entity that an Animation or a CharacterEye moves, and the pose that it has at the moment of the frame.
struct DrawnPose {
    EntityId  entity;
    Transform local;
};

/**
 * @brief Draws moving bodies, and what an Animation or a CharacterEye moves, where they are at the moment of the frame, instead of where the last tick left them (docs/physics/inside.md, "Drawn between ticks").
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
         * @brief Move each body that this end simulates to where it is @p ahead seconds after its last tick, and each entity of @p animated into its pose.
         *
         * A body below one of @p animated is drawn under it there. A kinematic body, or one that a ragdoll takes out of the physics, below what the server moves (NetSession::isInterpolated) stays under it as its tick left it. Where the tick placed each bone socket is remembered for putBack().
         *
         * @param scene    The scene that is about to be drawn.
         * @param net      Says which bodies this end simulates.
         * @param ahead    Seconds since the last tick, at most @p tick. With 0 nothing moves.
         * @param tick     The tick's length in seconds.
         * @param animated Each has a Transform. Of an entity that comes twice, the last pose is drawn (AnimationSystem::gatherDrawnPoses, CharacterControllerSystem::gatherDrawnEyes).
         */
        void carry(
            Scene& scene,
            const NetSession& net,
            float ahead,
            float tick,
            const std::vector<DrawnPose>& animated
        );

        /**
         * @brief Put everything that carry() moved, and every bone socket, back to where the last tick left it.
         *
         * What the frame itself wrote stays, such as a teleport. So does a socket that the frame took off its bone.
         *
         * @param scene The scene that carry() was given.
         */
        void putBack(Scene& scene);

    private:
        /// An entity that an Animation or a CharacterEye moves.
        struct Animated {
            EntityId  entity;
            Transform tick;   ///< Where its last tick put it.
            Transform drawn;  ///< Where carry() put it.
        };

        struct Placed {
            EntityId  entity;
            EntityId  parent;  ///< When carry() ran.
            Transform tick;    ///< Where the last tick's pose put it.
        };

        /// A body that carry() is about to move, and where it put it.
        struct Due {
            EntityId         entity;
            EntityId         parent;               ///< Null for a root.
            uint32_t         depth       = 0;      ///< How many entities are above it.
            const Rigidbody* rb          = nullptr;
            BodyPose         pose;                 ///< In the world, as its tick left it.
            bool             callerMoves = false;  ///< Whether its own velocity carries it: a kinematic body, or one that a ragdoll takes out of the physics.
            bool             moved       = false;  ///< Whether carry() moved it from `tick` to `drawn`.
            Transform        tick;
            Transform        drawn;
        };

        /**
         * @brief Fill m_due with the bodies that carry() is to move, each parent before its children.
         *
         * @p net says which bodies this end simulates.
         */
        void listDue(Scene& scene, const NetSession& net);

        /**
         * @brief Move @p due to where it is @p ahead seconds, or @p stepsAhead steps of @p params, after its tick.
         *
         * It writes only its own Transform and @p due.
         */
        static void carryOne(
            Scene& scene,
            Due& due,
            const Physics::StepParams& params,
            float ahead,
            float stepsAhead
        );

    private:
        std::vector<Due>      m_due;        ///< Each parent before its children.
        std::vector<Animated> m_animated;
        std::vector<Placed>   m_sockets;
        uint64_t              m_epoch = 0;  ///< The Scene::epoch() when carry() ran.
        std::vector<bool>     m_inactive;   ///< By entity slot (markInactive).
};

} // namespace Vkm::Engine
