#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include "vkm_network/bit_stream.h"

namespace Vkm::Engine {

constexpr size_t NET_PROJECT_PATH_MAX = 200;  ///< The longest project path the wire carries, in bytes.

/**
 * @brief Whether a path can only name a JSON file inside the project.
 *
 * Every path that a server sends and a client opens must pass this, or a hostile server could name a network share.
 *
 * It must be relative, end in ".json" and have at most NET_PROJECT_PATH_MAX bytes, with no ".." component, backslash, colon, control character or name of a Windows device.
 *
 * @param path The path to check.
 * @return True when it can name nothing outside the project.
 */
bool isProjectJsonPath(std::string_view path);

/**
 * @brief Write a project path: its length, then its bytes.
 *
 * @param path One that isProjectJsonPath() refuses is written as an empty one.
 * @param out  The stream to write it to.
 */
void writeProjectPath(std::string_view path, Network::BitWriter& out);

/**
 * @brief Read a path that writeProjectPath() wrote.
 *
 * It is not checked here: whoever opens it must ask isProjectJsonPath().
 *
 * @param in The stream to read it from.
 * @return The path; empty or partial when the stream ran out (in.failed()).
 */
std::string readProjectPath(Network::BitReader& in);

} // namespace Vkm::Engine
