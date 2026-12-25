#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "base/math/random.h"
#include "system/script/behavior_api.h"

#include "paint.h"

namespace Paintball {

namespace Engine = Vkm::Engine;

/// One of the spheres that a Loader's shape is the hull of, in the Loader's frame.
struct Bulge {
    glm::vec3 middle = {0.0f, 0.0f, 0.0f};
    float     radius = 0.0f;
};

/**
 * @brief The balls in the loader in view, which is as full as the hopper is: they roll, heap and sink as the marker moves.
 *
 * It moves them itself (position based dynamics, Muller et al. 2007), at a small part of what as many bodies that rest on each other would cost a physics step: they are all one size, in one smooth shell. A shot takes the lowest ball, at the neck. A reload opens the lid and pours balls in from the arms' `pour` marker. Only its player's own end has it, and nothing of it is sent.
 */
class Loader : public Engine::Behavior<Loader> {
    public:
        void onStart() override;
        void onUpdate(float dt) override;

    public:
        Engine::PrefabRef  ball;
        int                full       = 30;
        float              ballRadius = 0.00865f;
        std::vector<Bulge> inside;
        float              friction   = 0.3f;
        float              hardest    = 25.0f;
        glm::vec3          mouth      = {0.0f, 0.0f, 0.0f};
        float              mouthWidth = 0.034f;
        float              pourSpeed  = 2.0f;
        float              lidTurn    = 100.0f;

    private:
        struct Ball {
            Engine::EntityId shell;
            glm::vec3        at       = {0.0f, 0.0f, 0.0f};
            glm::vec3        before   = {0.0f, 0.0f, 0.0f};  ///< As the last step began.
            glm::vec3        aimed    = {0.0f, 0.0f, 0.0f};  ///< Where the last step would have carried it alone.
            glm::vec3        velocity = {0.0f, 0.0f, 0.0f};
        };

        /// The side of the shape round two of its spheres: each of its normals leans off the axis from one to the other alike.
        struct Cone {
            size_t    from;   ///< The one's index.
            glm::vec3 axis;
            float     along;  ///< A normal's part along the axis.
            float     out;    ///< And its part away from it.
        };

        /// A wall that a ball is near, flat where the ball would touch it: its middle stays where dot(normal, at) <= reach.
        struct Wall {
            size_t    index;  ///< The ball's.
            glm::vec3 normal;
            float     reach;
        };

    private:
        /// What pulls the balls in the loader's frame: @p gravity, and the loader's own speeding up, as a hand passes it on.
        glm::vec3 pull(const glm::vec3& gravity, float dt);

        /// Take balls out at the neck, or let some more in at the mouth, toward @p wanted of them.
        void match(size_t wanted);

        /// Move the balls on by STEP under @p pull.
        void step(const glm::vec3& pull);

        /// Work out the sides of the shape that touch two of its spheres at once, and three.
        void findSides();

        /// List what each ball may touch in a step: other balls, and walls.
        void findNear();

        /// Push apart the balls that overlap, and those outside the shell back in.
        void separate();

        void openLid(bool open, float dt);
        void paintAll(const PaintMaterials& each, PaintColor paint);

    private:
        Engine::EntityId                       m_arms;
        Engine::EntityId                       m_lid;
        std::vector<Cone>                      m_cones;
        std::vector<glm::vec3>                 m_flats;                         ///< Where the shape's flat sides, over three spheres, face.
        std::vector<Ball>                      m_balls;
        std::vector<std::pair<size_t, size_t>> m_pairs;                         ///< Balls near each other, by index.
        std::vector<Wall>                      m_walls;
        float                                  m_owed    = 0.0f;                ///< Seconds not yet stepped, less than a step.
        float                                  m_open    = 0.0f;                ///< How far the lid is open, 0 to 1.
        std::optional<glm::vec3>               m_place;                         ///< In the world, as the last update found it.
        float                                  m_frame   = 0.0f;                ///< Seconds the frame of that update lasts.
        glm::vec3                              m_carried = {0.0f, 0.0f, 0.0f};  ///< The loader's velocity as the balls have felt it, m/s in the world.
        int                                    m_pouring = 0;                   ///< The reload's balls, from its pour marker until it ends.
        std::optional<PaintColor>              m_paint;                         ///< The paint the balls have.
        Engine::Math::Rng                      m_draw;
};

} // namespace Paintball

VKM_REFLECT_BEGIN(::Paintball::Bulge)
    VKM_F(middle)
    VKM_F(radius, 0.0f, 1.0f, "Meters")
VKM_REFLECT_END()

VKM_BEHAVIOR(::Paintball::Loader)
    VKM_F(ball, "What one ball looks like")
    VKM_F(full, 1.0f, 200.0f, "Balls shown in the loader while the hopper is full, however many the hopper holds")
    VKM_F(ballRadius, 0.001f, 0.1f, "A ball's radius, meters")
    VKM_F(inside, "The spheres whose hull is the loader's inside")
    VKM_F(friction, 0.0f, 2.0f, "How well a ball holds on to what it lies on, Coulomb's coefficient")
    VKM_F(hardest, 0.0f, 1000.0f, "The most the loader's own motion pushes the balls, m/s^2")
    VKM_F(mouth, "Where a reload's balls fall in, under the lid")
    VKM_F(mouthWidth, 0.001f, 0.2f, "How far apart they fall in, meters")
    VKM_F(pourSpeed, 0.0f, 10.0f, "How fast they fall in, m/s")
    VKM_F(lidTurn, 0.0f, 180.0f, "How far the Lid opens while a reload pours, degrees")
VKM_REFLECT_END()
