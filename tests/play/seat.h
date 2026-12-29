#pragma once

// A player at a game of their own: an engine without a window, what its screen says, and the keys and the mouse under their hands.

#include <string>
#include <string_view>

#include <glm/glm.hpp>

#include "ecs/entity.h"
#include "input/input_binding.h"

#include "harness/game.h"

namespace Vkm::Engine {
struct Project;
}

namespace Vkm::Test {

/// End the test as failed, and say @p why.
[[noreturn]] void giveUp(const std::string& why);

/**
 * @brief One player's engine, set up as vkm_runtime sets it up, but without a window.
 *
 * A path names a part of the screen by the names on the way to it from the top, divided by '/', each anywhere under the one before.
 */
class Seat {
    public:
        /// Open @p project at its entry scene.
        explicit Seat(const Engine::Project& project);
        ~Seat();

        Seat(const Seat& other) = delete;
        Seat& operator=(const Seat& other) = delete;

        Seat(Seat && other) = delete;
        Seat& operator=(Seat && other) = delete;

    public:
        Game&          game()  { return m_game; }
        Engine::Scene& scene() { return m_game.scene(); }

        /// The entity at @p path; null when there is none.
        Engine::EntityId find(std::string_view path);

        /// Whether the part at @p path is there and nothing hides it.
        bool shows(std::string_view path);

        /// The words at @p path; empty while they do not show.
        std::string words(std::string_view path);

        /// Point at the middle of the part at @p path, or fail the test when it is not on the screen.
        void pointAt(std::string_view path);

        /// Hold a key or a button of the mouse, or let it go.
        void hold(Engine::InputControl control, bool down = true);

        /// Turn the view to look along @p way.
        void look(const glm::vec3& way);

        /// Where the view is seen from.
        glm::vec3 eye();

    private:
        Game m_game;
};

} // namespace Vkm::Test
