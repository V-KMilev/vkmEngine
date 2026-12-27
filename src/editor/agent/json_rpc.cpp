#include "agent/json_rpc.h"

#include <utility>

#include <nlohmann/json.hpp>

namespace Vkm::Engine::JsonRpc {

namespace {

using nlohmann::json;

constexpr const char* VERSION = "2.0";

template<typename Is>
const json* found(const json& from, const char* key, Is&& is) {
    if (!from.is_object()) return nullptr;
    const auto at = from.find(key);
    return at != from.end() && is(*at) ? &*at : nullptr;
}

} // namespace

const json& objectIn(const json& from, const char* key) {
    static const json s_none = json::object();
    const json* at = found(from, key, [](const json& value) { return value.is_object(); });
    return at ? *at : s_none;
}

const json& listIn(const json& from, const char* key) {
    static const json s_none = json::array();
    const json* at = found(from, key, [](const json& value) { return value.is_array(); });
    return at ? *at : s_none;
}

std::string textIn(const json& from, const char* key) {
    const json* at = found(from, key, [](const json& value) { return value.is_string(); });
    return at ? at->get<std::string>() : std::string();
}

int numberIn(const json& from, const char* key) {
    const json* at = found(from, key, [](const json& value) { return value.is_number_integer(); });
    return at ? at->get<int>() : 0;
}

std::optional<double> amountIn(const json& from, const char* key) {
    const json* at = found(from, key, [](const json& value) { return value.is_number(); });
    return at ? std::optional(at->get<double>()) : std::nullopt;
}

std::string lineOf(const json& message) {
    return message.dump(-1, ' ', false, json::error_handler_t::replace);
}

std::string requestLine(const std::string& method, json params, int id) {
    json message = {{"jsonrpc", VERSION}, {"method", method}, {"params", std::move(params)}};
    if (id != 0) message["id"] = id;
    return lineOf(message);
}

std::string resultLine(const json& id, json result) {
    return lineOf({{"jsonrpc", VERSION}, {"id", id}, {"result", std::move(result)}});
}

std::string errorLine(const json& id, json error) {
    return lineOf({{"jsonrpc", VERSION}, {"id", id}, {"error", std::move(error)}});
}

} // namespace Vkm::Engine::JsonRpc
