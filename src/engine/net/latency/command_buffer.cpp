#include "net/latency/command_buffer.h"

#include <algorithm>
#include <utility>

namespace Vkm::Engine {

void NetCommandBuffer::accept(const std::vector<InputCommand>& commands) {
    for (const InputCommand& command : commands) {
        // Each packet reaches back to the newest command heard or as far as it has room, so one older than that was lost for good.
        if (command.tick <= m_heardTick) continue;
        m_heardTick = command.tick;

        if (command.tick > m_ranTick) {
            m_commands.push_back(command);
            continue;
        }
        // A repeat has already run this tick in the command's place, without its edges.
        m_carriedPressed  |= command.pressed;
        m_carriedReleased |= command.released;
    }
    if (m_commands.size() > m_kept) skip(m_commands.size() - m_kept);
}

void NetCommandBuffer::skip(size_t count) {
    const auto end = m_commands.begin() + static_cast<std::ptrdiff_t>(count);
    for (auto it = m_commands.begin(); it != end; ++it) {
        m_carriedPressed  |= it->pressed;
        m_carriedReleased |= it->released;
    }
    m_commands.erase(m_commands.begin(), end);
    m_skippedCommands += static_cast<uint32_t>(count);
}

InputCommand NetCommandBuffer::next(uint32_t tick) {
    m_lowWater = std::min(m_lowWater, m_commands.size());

    InputCommand next;
    if (!m_commands.empty()) {
        next = m_commands.front();
        next.pressed  |= std::exchange(m_carriedPressed, 0u);
        next.released |= std::exchange(m_carriedReleased, 0u);
        m_commands.erase(m_commands.begin());

        m_ranTick = next.tick;
        m_last    = next;
        m_repeats = 0;
    } else {
        next          = m_last;
        next.pressed  = 0;
        next.released = 0;
        if (m_ranTick > 0) ++m_repeatedTicks;
        if (m_ranTick > 0 && m_repeats < m_most) {
            ++m_repeats;
            ++m_ranTick;
        } else {
            next.axis.fill(0.0f);
        }
    }
    next.tick = tick;
    return next;
}

void NetCommandBuffer::clearInput() {
    for (InputCommand& command : m_commands) command.clearInput();
    m_last.clearInput();
    m_carriedPressed  = 0;
    m_carriedReleased = 0;
}

uint32_t NetCommandBuffer::settle() {
    size_t low = std::exchange(m_lowWater, NO_TICK);
    if (low == NO_TICK) low = m_commands.size();
    if (low > m_most) {
        skip(low - m_most);
        low = m_most;
    }
    return static_cast<uint32_t>(low);
}

} // namespace Vkm::Engine
