#pragma once

// The textures the driver holds, for the tests of what was let go of.

#include <array>
#include <cstdint>
#include <string>

#include "vkm_opengl/core/gl.h"

namespace Vkm::Test {

/// How many textures and views labeled @p label the driver holds, among the small names it hands out. They are counted by label, as the driver hands a freed name out again.
inline uint32_t texturesOf(const std::string& label) {
    constexpr GLuint NAMES = 1u << 14;
    uint32_t count = 0;
    for (GLuint name = 1; name < NAMES; ++name) {
        if (!glIsTexture(name)) continue;
        std::array<GLchar, 64> held{};
        glGetObjectLabel(GL_TEXTURE, name, static_cast<GLsizei>(held.size()), nullptr, held.data());
        count += label == held.data();
    }
    return count;
}

} // namespace Vkm::Test
