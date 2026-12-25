#pragma once

// A player of Paintball who plays by themselves, by the keys and the mouse.

#include <cstddef>
#include <vector>

#include <glm/glm.hpp>

#include "ecs/entity.h"

#include "play/yard.h"

namespace Vkm::Test {

/**
 * @brief Runs after the nearest of the others, stands to shoot whom it sees, reloads, and fetches pods as its own run out.
 */
class Marksman {
    public:
        /// Hold the keys of player @p which of @p yard.
        Marksman(Yard& yard, size_t which);
        ~Marksman() = default;

        Marksman(const Marksman& other) = delete;
        Marksman& operator=(const Marksman& other) = delete;

        Marksman(Marksman && other) = default;
        Marksman& operator=(Marksman && other) = delete;

    public:
        /// Look round, and set the keys for the next frame.
        void play();

        /// Run toward @p to in the next frame.
        void runTo(const glm::vec3& to);

        /// Let every key go.
        void rest() { press({}); }

    private:
        struct Keys {
            bool run    = false;
            bool fire   = false;
            bool reload = false;
        };

        /// Set the keys for the next frame, once a frame.
        void press(const Keys& keys);

        Engine::EntityId me();
        Engine::EntityId nearest(bool seen);
        void aimAt(Engine::EntityId player);

    private:
        Yard&                  m_yard;
        Seat&                  m_seat;
        int                    m_frame = 0;  ///< Those pressed so far.
        Engine::EntityId       m_target;     ///< Whom it saw at its last look; null for nobody.
        std::vector<glm::vec3> m_way;        ///< What is left of the way it found last.
};

} // namespace Vkm::Test
