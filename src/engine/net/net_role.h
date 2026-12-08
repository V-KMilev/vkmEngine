#pragma once

#include <cstdint>

namespace Vkm::Engine {

/**
 * @brief The part this process plays in a networked game. It changes only when a session opens or ends.
 */
enum class NetRole : uint8_t {
    Offline = 0,  ///< No session: single player, and the editor.
    Server,       ///< Decides everything and predicts nothing.
    Client,       ///< Predicts what it drives, and the server tells it the rest.

    /// A client whose server has gone or has refused it. Its world stands still until the game loads a world of its own, which it plays Offline.
    Disconnected
};

/// Why a session ended or would not open (NetSession::ending).
enum class NetEnd : uint8_t {
    None,             ///< No session yet, or one open now.
    NoGame,           ///< This end was given no game to play (NetSession::setGame).
    OfflineOnly,      ///< This end never hosts or joins (NetSession::stayOffline).
    NoSeats,          ///< The project has no seats for players.
    NoPort,           ///< The port would not bind.
    NoAddress,        ///< There was no address to join.
    NoSocket,         ///< No socket would open to join from.
    Refused,          ///< NetSession::refusal says why.
    OtherBuild,       ///< The server speaks another protocol.
    ServerClosed,     ///< The server said goodbye.
    ServerSilent,     ///< The server stopped answering.
    BadWelcome,       ///< The server's welcome did not say who this end is.
    BadSlot,          ///< The server named an entity for this end that this world cannot hold.
    BadWorld,         ///< The server moved to a world whose path names no scene inside the project.
    WrongWorld,       ///< The world this end loaded is not the one the server holds.
    WorldFailed,      ///< The world the server moved to did not load here.
    LeftForOwnWorld,  ///< This end loaded a world of its own.
};

/// Describe @p ending in words, for a log line or a message to the player.
const char* toString(NetEnd ending);

/// Whether an end with this role decides what happens in the world.
constexpr bool isAuthority(NetRole role) {
    return role == NetRole::Offline || role == NetRole::Server;
}

} // namespace Vkm::Engine
