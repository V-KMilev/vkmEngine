#pragma once

// Light the Town's player, and the ways through its two levels.

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_platform/input/key.h"

#include "play/seat.h"

namespace Vkm::Test {

class Watch;

/// One leg of a way through a level.
struct Leg {
    enum class Does : uint8_t { Walk, Hop, Lamp, Lantern };  ///< A Hop jumps at each landing, as up a stair of crates.

    Does      does   = Does::Walk;
    glm::vec2 to     = glm::vec2(0.0f);  ///< Its x and z.
    float     within = 0.4f;             ///< How near ends the leg, in meters.
};

using Way = std::vector<Leg>;

inline constexpr float POLE = 2.2f;  ///< How near a lamp stands for the pole, in meters. A leg to one with another beside it comes nearer, as E lights the nearest.

/// The square by its lamps, the shortest way round.
extern const Way SQUARE;

/// The harbor by its lamps, up the crates from their side, whose hops need a sprint.
extern const Way HARBOR;

/**
 * @brief Light the Town and its player, from the main menu on.
 *
 * Each call runs the frames that it needs, one tick each and none while a menu holds the game, and the test fails when it does not come to what it was asked for.
 */
class Lamplighter : public Seat {
    public:
        /// Start the game.
        explicit Lamplighter(const Engine::Project& project);
        ~Lamplighter();

        Lamplighter(const Lamplighter& other) = delete;
        Lamplighter& operator=(const Lamplighter& other) = delete;

        Lamplighter(Lamplighter && other) = delete;
        Lamplighter& operator=(Lamplighter && other) = delete;

    public:
        /// Run one frame.
        void frame();

        /// Run the frames of @p seconds.
        void wait(float seconds);

        /**
         * @brief Run frames until @p done, and say whether it came.
         *
         * It is not asked while a loading screen covers the world, and those frames do not count.
         *
         * @param most The most seconds it may take.
         * @param done Asked before each frame.
         */
        bool until(float most, const std::function<bool()>& done);

        /// The name of the menu on top; empty in play.
        std::string menu();

        /// Press @p control and let it go.
        void tap(Engine::InputControl control);

        /// Click the part at @p path.
        void click(std::string_view path);

        /// Click the part at @p path, which leads to the menu @p to; an empty one is play.
        void go(std::string_view path, std::string_view to);

        /// Play the level in the row @p row of LEVELS, from the main menu.
        void playAlone(std::string_view row);

        /// Where the character's feet stand.
        glm::vec3 feet();

        /**
         * @brief Run toward the end of @p leg.
         *
         * @return False when it came no nearer for a while.
         */
        bool reach(const Leg& leg, bool sprint = false);

        /// Walk @p way and light every lamp and lantern on it.
        void walk(const Way& way, bool sprint = false);

        /// Walk to @p to, its x and z.
        void walkTo(const glm::vec2& to, bool sprint = false) { walk({{Leg::Does::Walk, to}}, sprint); }

        /// Leave the square by its gate, into the harbor.
        void throughTheGate();

    public:
        std::function<void()> seen;  ///< Called after each frame.

    private:
        Watch& m_watch;
};

} // namespace Vkm::Test
