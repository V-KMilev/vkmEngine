#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#include "input/input_command.h"

namespace Vkm::Engine {

/**
 * @brief The commands one player has sent that the server has not yet run.
 *
 * The server runs one per tick, in the player's order, each exactly once.
 *
 * When none waits, the tick runs on a repeat: the last command without its edges. When too many stay waiting, the oldest are skipped and their edges kept.
 */
class NetCommandBuffer {
    public:
        /**
         * @brief Make an empty queue.
         *
         * @param most How many commands may stay waiting, and how many ticks in a row a repeat moves the body (queueMost).
         * @param kept How many are held at once (historyTicks).
         */
        NetCommandBuffer(uint32_t most, uint32_t kept) : m_most(most), m_kept(kept) {}
        ~NetCommandBuffer() = default;

        NetCommandBuffer(const NetCommandBuffer& other) = delete;
        NetCommandBuffer& operator=(const NetCommandBuffer& other) = delete;

        NetCommandBuffer(NetCommandBuffer && other) = default;
        NetCommandBuffer& operator=(NetCommandBuffer && other) = default;

    public:
        /**
         * @brief Take the commands of one packet.
         *
         * One that was already heard is ignored.
         *
         * @param commands Oldest first.
         */
        void accept(const std::vector<InputCommand>& commands);

        /**
         * @brief Take the command to run on the tick about to happen.
         *
         * A repeat claims the client tick it stands in for, and of a command that comes later than that only the edges are kept.
         *
         * @param tick The server's own tick, stamped on what comes back.
         * @return The oldest command not yet run, or a repeat. Its axes are zero before any command has arrived, and past the most repeats in a row.
         */
        InputCommand next(uint32_t tick);

        /**
         * @brief Skip what has waited through every tick since the last call beyond the most that may.
         *
         * Once a snapshot, which carries the answer.
         *
         * @return The fewest commands left waiting at any of those ticks, before it took its own. Zero means that a tick ran on a repeat. When no tick ran, how many wait now.
         */
        uint32_t settle();

        /// The newest client tick the server has run, with a command or a repeat; zero before any command has run.
        uint32_t newestRunTick() const { return m_ranTick; }

        /// The newest command tick that has arrived, run or not; zero until one arrives.
        uint32_t heardTick() const { return m_heardTick; }

        /**
         * @brief How many ticks ran on a repeat since clear().
         *
         * Those before the first command are not counted.
         */
        uint32_t repeatedTicks() const { return m_repeatedTicks; }

        /// How many commands were never run since clear(), because too many waited.
        uint32_t skippedCommands() const { return m_skippedCommands; }

        void clear() { *this = NetCommandBuffer{m_most, m_kept}; }

        /**
         * @brief Take the input out of every command that waits, and out of the repeats.
         *
         * The queue is as long as before, and each command still runs its tick.
         */
        void clearInput();

    private:
        static constexpr size_t NO_TICK = std::numeric_limits<size_t>::max();  ///< m_lowWater while no tick has run since settle().

    private:
        /**
         * @brief Skip the @p count oldest commands.
         *
         * Their edges go into the next one that runs.
         */
        void skip(size_t count);

    private:
        uint32_t m_most;
        uint32_t m_kept;

        std::vector<InputCommand> m_commands;             ///< Oldest first.
        InputCommand              m_last;                 ///< Repeated when nothing is waiting.
        uint32_t                  m_heardTick       = 0;
        uint32_t                  m_ranTick         = 0;
        uint32_t                  m_carriedPressed  = 0;  ///< Of commands skipped or too late. The next command carries them.
        uint32_t                  m_carriedReleased = 0;  ///< The same, for releases.
        uint32_t                  m_repeats         = 0;  ///< How many client ticks in a row a repeat has claimed.
        uint32_t                  m_repeatedTicks   = 0;
        uint32_t                  m_skippedCommands = 0;
        size_t                    m_lowWater        = NO_TICK;
};

} // namespace Vkm::Engine
