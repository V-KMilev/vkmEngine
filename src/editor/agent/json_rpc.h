#pragma once

#include <optional>
#include <string>

#include <nlohmann/json_fwd.hpp>

namespace Vkm::Engine {

/**
 * @brief The messages of JSON-RPC 2.0, in which the editor speaks with AI agents: each is one line of JSON.
 *
 * What an agent wrote may be anything, so a value is read only when it has the type that it should have.
 */
namespace JsonRpc {

// The errors that the standard names.
inline constexpr int NOT_JSON     = -32700;
inline constexpr int NO_REQUEST   = -32600;
inline constexpr int NO_METHOD    = -32601;
inline constexpr int WRONG_PARAMS = -32602;

/// The object that @p from has as @p key, or an empty one.
const nlohmann::json& objectIn(const nlohmann::json& from, const char* key);

/// The list that @p from has as @p key, or an empty one.
const nlohmann::json& listIn(const nlohmann::json& from, const char* key);

/// The text that @p from has as @p key, or an empty one.
std::string textIn(const nlohmann::json& from, const char* key);

/// The whole number that @p from has as @p key, or 0.
int numberIn(const nlohmann::json& from, const char* key);

/// The number that @p from has as @p key, whole or not, or none.
std::optional<double> amountIn(const nlohmann::json& from, const char* key);

/// @p message on one line, with a sign in place of each byte that is not UTF-8.
std::string lineOf(const nlohmann::json& message);

/**
 * @brief Make a request, or a notification, which gets no answer.
 *
 * @param method What to do.
 * @param params With what.
 * @param id     The number that the answer names. 0 makes a notification.
 */
std::string requestLine(const std::string& method, nlohmann::json params, int id);

/// Answer the request @p id with @p result.
std::string resultLine(const nlohmann::json& id, nlohmann::json result);

/// Refuse the request @p id with an error, which has the keys `code`, `message` and, where there is more to say, `data`.
std::string errorLine(const nlohmann::json& id, nlohmann::json error);

} // namespace JsonRpc

} // namespace Vkm::Engine
