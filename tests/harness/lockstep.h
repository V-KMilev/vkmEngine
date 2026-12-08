#pragma once

// A server and a client in one process. They take turns, one frame at a time, so every packet arrives in the same turn in every run.

#include <cstdint>
#include <deque>
#include <functional>
#include <vector>

#include "vkm_network/address.h"
#include "vkm_network/udp_socket.h"

namespace Vkm::Test {

class Game;

/**
 * @brief A link between a client and a server that loses, delays or damages datagrams in a fixed pattern.
 *
 * The client connects to address(). The server sees the relay's back socket as the client.
 */
class Relay {
    public:
        /**
         * @brief Decide what happens to one datagram.
         *
         * Returning false drops it, and the rule may change its bytes.
         *
         * @param index How many datagrams went the same way before it.
         * @param up    True from the client to the server.
         * @param bytes The datagram.
         */
        using Rule = std::function<bool(size_t index, bool up, std::vector<uint8_t>& bytes)>;

        explicit Relay(uint16_t serverPort, Rule rule = {}, int holdTurns = 0);
        ~Relay() = default;

        Relay(const Relay& other) = delete;
        Relay& operator=(const Relay& other) = delete;

        Relay(Relay && other) = delete;
        Relay& operator=(Relay && other) = delete;

    public:
        /// Where the client connects.
        Network::Address address() const;

        /// Pass on what has arrived and is due.
        void pump();

        /// Pass nothing on any more, in either direction.
        void cut() { m_cut = true; }

        /**
         * @brief Keep back what the relay has, and what still comes, until this is called with false.
         *
         * It then passes on in one go.
         */
        void stall(bool stalled) { m_stalled = stalled; }

        /// Choose whether every datagram from the client is passed on twice.
        void duplicateUp(bool twice) { m_twice = twice; }

        size_t passed() const { return m_passed; }

    private:
        struct Held {
            int                  due = 0;
            bool                 up  = false;
            std::vector<uint8_t> bytes;
        };

    private:
        Network::UdpSocket m_front;
        Network::UdpSocket m_back;
        Network::Address   m_server;
        Network::Address   m_client;
        Rule               m_rule;
        int                m_hold     = 0;
        int                m_turn     = 0;
        size_t             m_index[2] = {0, 0};
        size_t             m_passed   = 0;
        bool               m_cut      = false;
        bool               m_stalled  = false;
        bool               m_twice    = false;
        std::deque<Held>   m_held;
};

/**
 * @brief Run @p server and @p client in turn, with one tick a frame.
 *
 * A run is the same on any machine. With a collider on a mesh from a file, call awaitAsyncLoads for each end first.
 *
 * @param server The Game that serves. Call serve() on its session first.
 * @param client The Game that joins. Call connect() on its session first.
 * @param frames How many frames each runs.
 * @param each   Called after both ran a frame, with its number counted from 1.
 * @param relay  Pumped at every turn. Null when the client connects directly.
 */
void runLockstep(
    Game& server,
    Game& client,
    int frames,
    const std::function<void(int frame)>& each = {},
    Relay* relay = nullptr
);

/// Run a server, @p ends[0], and several clients in the same way, with @p ticks ticks a frame.
void runLockstep(
    const std::vector<Game*>& ends,
    int frames,
    const std::function<void(int frame)>& each = {},
    Relay* relay = nullptr,
    int ticks = 1
);

/**
 * @brief Run them as runLockstep() does, until @p done returns true.
 *
 * @param most The most frames each runs.
 * @param done Called as runLockstep() calls its `each`. It returns true to stop, and every end closes in the next frame.
 * @return The number of the frame in which @p done returned true, or -1 when it never did.
 */
int runLockstepUntil(
    const std::vector<Game*>& ends,
    int most,
    const std::function<bool(int frame)>& done,
    Relay* relay = nullptr,
    int ticks = 1
);

/// The address where a client reaches a server on this machine.
Network::Address loopback(uint16_t port);

} // namespace Vkm::Test
