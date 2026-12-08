#pragma once

// vkmTest's scratch.h with the folder of the build tree.

#include <filesystem>

#include "vkm_test/scratch.h"

#include "vkm_platform/process/this_process.h"

namespace Vkm::Test {

/**
 * @brief The folder above the running binary's bin/.
 *
 * It is found at run time, so a binary may run on another system than it was built on.
 */
inline std::filesystem::path buildDir() { return Platform::executableDir().parent_path(); }

} // namespace Vkm::Test
