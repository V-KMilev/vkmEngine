#pragma once

// The textures and buffers the driver holds, for the tests of what was let go of and what is kept.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "vkm_opengl/core/gl.h"

namespace Vkm::Test {

constexpr GLuint OBJECT_NAMES = 1u << 14;  ///< The small names the driver hands out that the tests look through for an object, from 1.

/// The label of @p name, an object of @p kind, up to the length the tests' labels run to.
inline std::string labelOf(GLenum kind, GLuint name) {
    std::array<GLchar, 64> label{};
    glGetObjectLabel(kind, name, static_cast<GLsizei>(label.size()), nullptr, label.data());
    return label.data();
}

/**
 * @brief The objects of @p kind, GL_TEXTURE or GL_BUFFER, labeled @p label that the driver holds, among the small names it hands out.
 *
 * They are found by label, as the driver hands a freed name out again.
 */
inline std::vector<GLuint> objectsLabeled(GLenum kind, const std::string& label) {
    std::vector<GLuint> found;
    for (GLuint name = 1; name < OBJECT_NAMES; ++name) {
        if (!(kind == GL_BUFFER ? glIsBuffer(name) : glIsTexture(name))) continue;
        if (labelOf(kind, name) == label) found.push_back(name);
    }
    return found;
}

/// The textures and views labeled @p label that the driver holds, as objectsLabeled() finds them.
inline std::vector<GLuint> texturesLabeled(const std::string& label) {
    return objectsLabeled(GL_TEXTURE, label);
}

/// How many textures and views labeled @p label the driver holds, as texturesLabeled() finds them.
inline uint32_t texturesOf(const std::string& label) {
    return static_cast<uint32_t>(texturesLabeled(label).size());
}

/// How many buffers labeled @p label the driver holds, as objectsLabeled() finds them.
inline uint32_t buffersOf(const std::string& label) {
    return static_cast<uint32_t>(objectsLabeled(GL_BUFFER, label).size());
}

} // namespace Vkm::Test
