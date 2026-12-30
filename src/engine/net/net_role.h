#pragma once

#include <cstdint>

namespace Vkm::Engine {

/**
 * @brief The part this process plays in a networked game.
 *
 * It changes only when a session opens or ends.
 */
enum class NetRole : uint8_t {
    Offline = 0,  ///< No session: single player, and the editor.
    Server,       ///< Decides everything and predicts nothing.
    Client,       ///< Predicts what it drives, and the server tells it the rest.

    /**
     * @brief A client whose server has gone or has refused it.
     *
     * Its world stands still until the game joins again or plays Offline, in a world of its own that it loads or in this one after NetSession::close().
     */
    Disconnected
};

/// Why a session ended or would not open (NetSession::ending).
enum class NetEnd : uint8_t {
    None,             ///< No session yet, or one open now.
    NoGame,           ///< This end was given no game to play (NetSession::setGame).
    OfflineOnly,      ///< This end never opens a session (NetSession::stayOffline).
    NoSeats,          ///< The project has no seats for players.
    NoPort,           ///< The port would not bind.
    NoAddress,        ///< The address to join named no place: it was null, or no lookup found its host.
    NoSocket,         ///< No socket would open to join from.
    NoAnswer,         ///< No server answered the join: none runs at the address, or none is reached there.
    Full,             ///< The server has no seat left.
    Declined,         ///< The server's game gave this player nothing to drive, as it joined or in a new world (NetSession::onSpawn).
    OtherBuild,       ///< The server is another build of the game: another version, other data or another engine. The two logs say what each end has.
    ServerClosed,     ///< The server said goodbye.
    ServerSilent,     ///< The server stopped answering.
    GivenUp,          ///< The server does not have this end any more, as this end was silent for too long, or the server was started again.
    BadWelcome,       ///< The server's welcome did not say who this end is.
    BadWorld,         ///< The server is in a world whose path names no scene inside the project.
    WorldFailed,      ///< The server's scene did not load here.
    LeftForOwnWorld,  ///< This end loaded a world of its own.
    NoServer,         ///< This program has no server of the game's, or it did not start (NetSession::host).
    ServerEnded,      ///< The server this end started beside it has ended.
};

/// Describe @p ending in words, for a log line or a message to the player.
const char* toString(NetEnd ending);

/// Whether an end with this role decides what happens in the world.
constexpr bool isAuthority(NetRole role) {
    return role == NetRole::Offline || role == NetRole::Server;
}

} // namespace Vkm::Engine
