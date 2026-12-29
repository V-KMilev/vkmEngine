#pragma once

// The textures the driver holds, for the tests of what was let go of and what is kept.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "vkm_opengl/core/gl.h"

namespace Vkm::Test {

constexpr GLuint OBJECT_NAMES = 1u << 14;  ///< The small names the driver hands out that the tests look through for an object, from 1.

/**
 * @brief The textures and views labeled @p label that the driver holds, among the small names it hands out.
 *
 * They are found by label, as the driver hands a freed name out again.
 */
inline std::vector<GLuint> texturesLabeled(const std::string& label) {
    std::vector<GLuint> found;
    for (GLuint name = 1; name < OBJECT_NAMES; ++name) {
        if (!glIsTexture(name)) continue;

        std::array<GLchar, 64> held{};
        glGetObjectLabel(GL_TEXTURE, name, static_cast<GLsizei>(held.size()), nullptr, held.data());
        if (label == held.data()) found.push_back(name);
    }
    return found;
}

/// How many textures and views labeled @p label the driver holds, as texturesLabeled() finds them.
inline uint32_t texturesOf(const std::string& label) {
    return static_cast<uint32_t>(texturesLabeled(label).size());
}

} // namespace Vkm::Test
