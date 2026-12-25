#pragma once

// A glTF document written by code, for a test that needs more than harness/art.h's one box.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/type_precision.hpp>
#include <nlohmann/json.hpp>

#include "harness/art.h"

namespace Vkm::Test {

/**
 * @brief A glTF document and its one buffer.
 */
struct Gltf {
    nlohmann::json doc;
    std::string    bin;

    Gltf();

    /// Add a buffer view over a copy of @p bytes, aligned to 4, and return its index.
    int view(const void* bytes, size_t size);

    /// Add an accessor over a view of its own and return its index.
    int accessor(const void* bytes, size_t count, int componentType, const char* type, size_t elementBytes);

    int floats(const std::vector<float>& values);
    int vec2s(const std::vector<glm::vec2>& values);
    int vec3s(const std::vector<glm::vec3>& values);
    int vec4s(const std::vector<glm::vec4>& values);
    int mat4s(const std::vector<glm::mat4>& values);
    int indices(const std::vector<uint32_t>& values);
    int joints(const std::vector<glm::u8vec4>& values);

    /// Append @p value to the document's array @p key and return its index there.
    int add(const char* key, nlohmann::json value);

    /// Return the document as a .gltf, with its buffer inline as a data URI.
    std::string text() const;

    /**
     * @brief Return the document as a .glb.
     *
     * @param buffer The URI of the file with its buffer, which the caller writes. Empty puts the buffer in the BIN chunk.
     * @return The content of the file.
     */
    std::string binary(const std::string& buffer = {}) const;
};

/**
 * @brief Add @p faces as one mesh of one primitive, with V down, as glTF stores it.
 *
 * @param gltf     Receives the accessors and the mesh.
 * @param faces    The solid.
 * @param material The index of the primitive's material, or -1 for none.
 * @return The mesh's index.
 */
int addMesh(Gltf& gltf, const std::vector<Face>& faces, int material = -1);

} // namespace Vkm::Test
