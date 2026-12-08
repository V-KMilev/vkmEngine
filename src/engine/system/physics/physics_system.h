#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_physics/body.h"
#include "vkm_physics/joint.h"
#include "vkm_physics/part.h"
#include "vkm_physics/stepper.h"

#include "base/container/disjoint_sets.h"
#include "core/system.h"
#include "debug/error/fault_latch.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

class NetSession;

struct PhysicsSettings;

class EventBus;
class Scene;

struct Joint;
struct Rigidbody;

/**
 * @brief How many steps a tick is simulated in: the fewest of which none is longer than Physics::MAX_DT.
 *
 * @param tick The tick's length in seconds.
 * @return At least 1.
 */
int stepsIn(float tick);

/**
 * @brief The parameters of each step of a tick.
 *
 * @param physics Gives the gravity and the sub-steps, which are held to its range.
 * @param tick    The tick's length in seconds.
 * @return For a step that is not replayed.
 */
Physics::StepParams stepParamsOf(const PhysicsSettings& physics, float tick);

/**
 * @brief Make the body that the step takes for @p id.
 *
 * @param scene Holds its collider and its controller.
 * @param id    The entity. Its slot is the body's id.
 * @param rb    Its Rigidbody.
 * @param posed Whether it is a bone that an inactive ragdoll poses. It is then Kinematic and collides with nothing.
 * @param parts The body's own are added.
 * @return The body. Its pose and `simulated` are not set.
 */
Physics::Body stepBodyOf(
    const Scene& scene,
    EntityId id,
    const Rigidbody& rb,
    bool posed,
    std::vector<Physics::Part>& parts
);

/**
 * @brief Gives the scene's bodies and joints to vkmPhysics on each tick, and writes the result back. See docs/physics/inside.md.
 *
 * The pose of a body's parent is read once for a tick, and must have no scale.
 */
class PhysicsSystem : public System {
    public:
        PhysicsSystem() = default;
        ~PhysicsSystem() override = default;

        PhysicsSystem(const PhysicsSystem& other) = delete;
        PhysicsSystem& operator=(const PhysicsSystem& other) = delete;

        PhysicsSystem(PhysicsSystem && other) = delete;
        PhysicsSystem& operator=(PhysicsSystem && other) = delete;

    public:
        void fixedUpdate(FrameContext& ctx) override;

        /**
         * @brief Whether a replay runs this system again.
         *
         * @return Always true.
         */
        bool isReplayed() const override { return true; }

    private:
        /// What the contacts say about one body.
        struct Support {
            glm::vec3 normal  = {0.0f, -2.0f, 0.0f};  ///< The one that points most upward. Starts below any real normal.
            glm::vec3 block   = {0.0f, 1.0f, 0.0f};   ///< The most horizontal one. World up has no horizontal part.
            uint32_t  body    = Physics::NO_BODY;     ///< The index of the body that gave `normal`.
            bool      touched = false;                ///< Whether the body has a contact.
        };

        /**
         * @brief Two colliders that touch in a tick, also where one is a trigger. An entity may be destroyed by now.
         */
        struct TrackedPair {
            EntityId  a;                                       ///< Has the lower slot.
            EntityId  b;
            bool      aTrigger = false;
            bool      bTrigger = false;
            glm::vec3 point    = glm::vec3(0.0f);
            glm::vec3 normal   = glm::vec3(0.0f, 1.0f, 0.0f);  ///< From a to b.
            float     speed    = 0.0f;                         ///< How fast the two moved toward each other along `normal`, in m/s.

            /**
             * @brief The order in which pairs are kept and reported. Two pairs of which neither comes first are the same contact.
             *
             * @param x The pair that may come first.
             * @param y The other pair.
             * @return True when @p x comes before @p y.
             */
            static bool before(const TrackedPair& x, const TrackedPair& y) {
                if (x.a.slot() != y.a.slot())             return x.a.slot() < y.a.slot();
                if (x.b.slot() != y.b.slot())             return x.b.slot() < y.b.slot();
                if (x.a.generation() != y.a.generation()) return x.a.generation() < y.a.generation();
                if (x.b.generation() != y.b.generation()) return x.b.generation() < y.b.generation();
                if (x.aTrigger != y.aTrigger)             return y.aTrigger;
                return !x.bTrigger && y.bTrigger;
            }
        };

        /// A body that a client's live tick found over ground that had moved. A replay of the tick wakes it again.
        struct Woken {
            uint32_t tick = 0;
            EntityId body;
        };

        /// A part of a Static or Kinematic body that is made of ground, as the last live tick found it.
        struct GroundPart {
            EntityId      body;
            uint32_t      part     = 0;                                  ///< Its index in the body.
            uintptr_t     ground   = 0;                                  ///< The address of the triangles or the heights.
            uint64_t      serial   = 0;                                  ///< Changes with their shape (Physics::TriangleMesh::serial, Physics::HeightGrid::serial).
            Physics::AABB bounds;                                        ///< In the body's space.
            glm::vec3     position = glm::vec3(0.0f);
            glm::quat     rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        };

    private:
        /**
         * @brief Fill m_bodies and m_parts from the scene's Rigidbody components, in the storage's order.
         *
         * @param scene  Holds the bodies.
         * @param net    Says which bodies this end simulates. The others are gathered too.
         * @param params Each body is checked against them.
         * @param tick   The tick's length in seconds.
         * @return False when there are no bodies.
         */
        bool gatherBodies(Scene& scene, const NetSession& net, const Physics::StepParams& params, float tick);

        /**
         * @brief Run the steps of one tick on the gathered bodies.
         *
         * @param params  For each step.
         * @param steps   How many steps the tick has.
         * @param leasing Whether to note which bodies pushed each other, for leaseContacts().
         */
        void stepTick(const Physics::StepParams& params, int steps, bool leasing);

        /**
         * @brief Gather one body. It is left out without a Transform, or when the step cannot take it (Physics::unfit), which is logged.
         *
         * @param scene  Holds the body's other components.
         * @param net    Says whether this end simulates the body.
         * @param params The step's parameters.
         * @param tick   The tick's length in seconds.
         * @param id     The body's entity.
         * @param rb     Its Rigidbody. The velocity of a kinematic one is measured here, except in a replay.
         */
        void gatherBody(
            Scene& scene,
            const NetSession& net,
            const Physics::StepParams& params,
            float tick,
            EntityId id,
            Rigidbody& rb
        );

        /**
         * @brief Gather each Joint. The other end may be an entity without a body, which counts as a fixed point in the world.
         *
         * @param scene Holds the joints.
         */
        void gatherJoints(Scene& scene);

        /**
         * @brief Wake each body whose ground has moved since the last live tick (docs/physics/inside.md, "Waking what lies on moved ground").
         *
         * @param tick        The tick being run.
         * @param replayTicks How long the bodies are kept for wakeAgain() (NetSession::replayTicks).
         */
        void wakeOnMovedGround(uint32_t tick, uint32_t replayTicks);

        /**
         * @brief Wake each Dynamic body under which the ground of one part may have moved.
         *
         * @param was    As the last live tick found it; null for a new part.
         * @param ground The part's body in this tick; null when the part is gone or is no longer ground.
         * @param part   Null when @p ground is.
         * @param tick   The tick being run.
         */
        void wakeOnGround(
            const GroundPart* was,
            const Physics::Body* ground,
            const Physics::Part* part,
            uint32_t tick
        );

        /// Before a replayed tick, wake the bodies that its live run woke, if this end simulates them.
        void wakeAgain(Scene& scene, const NetSession& net);

        /// Fill the table of bodyIndexOf().
        void indexBodiesBySlot();

        /// The index of the body with entity slot @p slot, or Physics::NO_BODY.
        uint32_t bodyIndexOf(uint32_t slot) const;

        /**
         * @brief Gather one joint. One that names its own entity, or that the step cannot take (Physics::unfit), is left out and logged.
         *
         * @param scene Holds the entity that @p joint connects to.
         * @param self  The joint's entity.
         * @param joint writeback() writes the result to it.
         */
        void gatherJoint(Scene& scene, EntityId self, Joint& joint);

        /**
         * @brief Log a number of sub-steps outside the range of PhysicsSettings.
         *
         * @param physics The scene's settings.
         * @param held    The number that is used instead.
         */
        void reportSubSteps(const PhysicsSettings& physics, int held);

        /**
         * @brief Whether a step can be run with @p params. One whose gravity is not finite cannot, which is logged.
         *
         * @param params The step's parameters.
         * @return False when nothing moves in this tick.
         */
        bool steps(const Physics::StepParams& params);

        /**
         * @brief Take each body that the last step carried out of the world's limits out of the tick's remaining steps (docs/physics/inside.md, "Drawn between ticks").
         *
         * @param params For each step of the tick.
         */
        void parkCarriedOut(const Physics::StepParams& params);

        /**
         * @brief Write the result of the step back to the components.
         *
         * @param scene     Holds the components.
         * @param replaying Whether the tick is a replay. A body that this end does not simulate then keeps its contacts.
         */
        void writeback(Scene& scene, bool replaying);

        /// Fill m_support from the contacts of the last step.
        void findSupport();

        /**
         * @brief Write one body's result to its Rigidbody, and its pose to its Transform when it moved.
         *
         * @param scene     Holds the body's Transform.
         * @param k         The body's index.
         * @param replaying As in writeback().
         */
        void writeBody(Scene& scene, size_t k, bool replaying);

        /**
         * @brief Send an event for each pair that touches now or touched in the last live tick, and remember this tick's pairs. Not for a replay.
         *
         * @param scene   Says whether a pair's bodies rest. Such a pair sends no Stayed.
         * @param events  The events are queued on it.
         * @param touches The pairs that touched in any step of the tick, each once.
         */
        void reportContacts(const Scene& scene, EventBus& events, const std::vector<Physics::Touch>& touches);

        /**
         * @brief Tell the network session which bodies a client's own character pushes (docs/net/inside.md, "Leasing").
         *
         * @param scene Holds the bodies.
         * @param net   The session to tell.
         */
        void leaseContacts(Scene& scene, NetSession& net);

        /**
         * @brief Draw this tick's contacts while DebugCategory::Contacts is shown. An arrow points into the body that is pushed, and is longer the harder the push.
         *
         * @param ctx Gives the DebugDraw and the tick's length.
         */
        void drawContacts(FrameContext& ctx) const;

    private:
        Physics::Stepper m_stepper;
        uint64_t         m_worldEpoch = 0;  ///< The Scene::epoch() that the stepper's memory belongs to.

        std::vector<GroundPart> m_groundMet;    ///< Every part made of ground, as the last live tick found it.
        std::vector<bool>       m_groundKnown;  ///< By part index, whether m_groundMet had it.
        std::vector<Woken>      m_woken;        ///< As far back as a replay can go.

        // For one tick. Members so that they keep their memory.
        std::vector<Physics::Body>  m_bodies;
        std::vector<Physics::Body>  m_tickEnd;          ///< As gathered, in a tick of several steps. A body that its caller moves ends the tick there.
        std::vector<Physics::Body>  m_stepStart;        ///< As the present step began, in a tick of several steps.
        std::vector<Physics::Part>  m_parts;            ///< The parts of all bodies, one body after another.
        std::vector<Physics::Joint> m_joints;
        std::vector<EntityId>       m_entities;         ///< By body index.
        std::vector<Rigidbody*>     m_rigidbodies;      ///< By body index.
        std::vector<glm::mat4>      m_parents;          ///< By body index, the world matrix of its parent.
        std::vector<Joint*>         m_jointOf;          ///< By joint index.
        std::vector<uint32_t>       m_bodyIndexBySlot;  ///< NO_BODY for a slot without one.
        std::vector<bool>           m_posedBone;        ///< By entity slot, whether the animation poses the body.
        std::vector<EntityId>       m_leased;           ///< The bodies that leaseContacts() gives the session.
        std::vector<uint8_t>        m_leaseCarries;     ///< By body index, whether a push passes on through it.
        DisjointSets                m_leaseIslands;     ///< The groups of bodies that push each other.

        std::vector<Support> m_support;  ///< By body index.

        std::vector<Physics::Touch>                   m_tickTouches;  ///< The pairs that touched in any step of this tick, each once.
        std::vector<std::pair<uint32_t, uint32_t>>    m_tickPushes;   ///< On a client, the pairs that pushed each other in any step of this tick.
        std::vector<std::pair<size_t, Physics::Body>> m_carriedOut;   ///< By body index, the bodies that left the world's limits in this tick, as they were then.

        std::vector<TrackedPair> m_touching;          ///< In this tick.
        std::vector<TrackedPair> m_touchingLastTick;  ///< In the last live tick, in the order of TrackedPair::before.

        FaultLatch m_unfit;            ///< A body that the step cannot take.
        FaultLatch m_unfitStep;        ///< A tick that the physics cannot step.
        FaultLatch m_subStepsOutside;  ///< The scene's subSteps are out of range.
        FaultLatch m_selfJoint;        ///< A Joint that names its own entity.
        FaultLatch m_unfitJoint;       ///< A Joint that the step cannot take.
};

} // namespace Vkm::Engine
