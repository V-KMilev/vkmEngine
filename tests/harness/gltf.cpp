#include "harness/gltf.h"

#include <algorithm>
#include <utility>

namespace Vkm::Test {

namespace {

std::string base64(const std::string& bytes) {
    static const char* const DIGITS = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < bytes.size(); i += 3) {
        uint32_t group  = static_cast<uint8_t>(bytes[i]) << 16;
        const size_t in = std::min<size_t>(3, bytes.size() - i);
        if (in > 1) group |= static_cast<uint8_t>(bytes[i + 1]) << 8;
        if (in > 2) group |= static_cast<uint8_t>(bytes[i + 2]);
        for (size_t k = 0; k < 4; ++k) out += k <= in ? DIGITS[(group >> (18 - 6 * k)) & 63] : '=';
    }
    return out;
}

void put(std::string& out, uint32_t value) {
    out.append(reinterpret_cast<const char*>(&value), sizeof(value));
}

} // namespace

Gltf::Gltf() {
    doc = {{"asset", {{"version", "2.0"}}}, {"scene", 0}};
}

int Gltf::view(const void* bytes, size_t size) {
    while (bin.size() % 4) bin += '\0';
    const size_t offset = bin.size();
    bin.append(static_cast<const char*>(bytes), size);
    return add("bufferViews", {{"buffer", 0}, {"byteOffset", offset}, {"byteLength", size}});
}

int Gltf::accessor(
    const void* bytes,
    size_t count,
    int componentType,
    const char* type,
    size_t elementBytes
) {
    const int at = view(bytes, count * elementBytes);
    return add(
        "accessors",
        {{"bufferView", at}, {"componentType", componentType}, {"count", count}, {"type", type}}
    );
}

int Gltf::floats(const std::vector<float>& values) {
    return accessor(values.data(), values.size(), 5126, "SCALAR", sizeof(float));
}
int Gltf::vec2s(const std::vector<glm::vec2>& values) {
    return accessor(values.data(), values.size(), 5126, "VEC2", sizeof(glm::vec2));
}
int Gltf::vec3s(const std::vector<glm::vec3>& values) {
    return accessor(values.data(), values.size(), 5126, "VEC3", sizeof(glm::vec3));
}
int Gltf::vec4s(const std::vector<glm::vec4>& values) {
    return accessor(values.data(), values.size(), 5126, "VEC4", sizeof(glm::vec4));
}
int Gltf::mat4s(const std::vector<glm::mat4>& values) {
    return accessor(values.data(), values.size(), 5126, "MAT4", sizeof(glm::mat4));
}
int Gltf::indices(const std::vector<uint32_t>& values) {
    return accessor(values.data(), values.size(), 5125, "SCALAR", sizeof(uint32_t));
}
int Gltf::joints(const std::vector<glm::u8vec4>& values) {
    return accessor(values.data(), values.size(), 5121, "VEC4", sizeof(glm::u8vec4));
}

int Gltf::add(const char* key, nlohmann::json value) {
    nlohmann::json& list = doc[key];
    if (list.is_null()) list = nlohmann::json::array();
    list.push_back(std::move(value));
    return static_cast<int>(list.size()) - 1;
}

std::string Gltf::text() const {
    nlohmann::json out    = doc;
    const std::string uri = "data:application/octet-stream;base64," + base64(bin);
    out["buffers"] = {{{"byteLength", bin.size()}, {"uri", uri}}};
    return out.dump(1);
}

std::string Gltf::binary(const std::string& buffer) const {
    nlohmann::json head = doc;
    head["buffers"] = {{{"byteLength", bin.size()}}};
    if (!buffer.empty()) head["buffers"][0]["uri"] = buffer;
    std::string json = head.dump();
    while (json.size() % 4) json += ' ';
    std::string chunk = buffer.empty() ? bin : std::string{};
    while (chunk.size() % 4) chunk += '\0';

    std::string out;
    put(out, 0x46546C67);  // "glTF"
    put(out, 2);
    const size_t binChunk = chunk.empty() ? 0 : 8 + chunk.size();
    put(out, static_cast<uint32_t>(12 + 8 + json.size() + binChunk));
    put(out, static_cast<uint32_t>(json.size()));
    put(out, 0x4E4F534A);  // "JSON"
    out += json;
    if (chunk.empty()) return out;
    put(out, static_cast<uint32_t>(chunk.size()));
    put(out, 0x004E4942);  // "BIN"
    out += chunk;
    return out;
}

int addMesh(Gltf& gltf, const std::vector<Face>& faces, int material) {
    std::vector<glm::vec3> positions, normals;
    std::vector<glm::vec2> uvs;
    std::vector<uint32_t>  indices;
    for (const Face& face : faces) {
        const auto first = static_cast<uint32_t>(positions.size());
        for (int k = 0; k < 4; ++k) {
            positions.push_back(face.corners[k]);
            normals.push_back(face.normal);
            uvs.push_back({face.uvs[k].x, 1.0f - face.uvs[k].y});
        }
        for (const uint32_t k : {0u, 1u, 2u, 0u, 2u, 3u}) indices.push_back(first + k);
    }
    nlohmann::json primitive = {
        {"attributes", {{"POSITION", gltf.vec3s(positions)}, {"NORMAL", gltf.vec3s(normals)},
                        {"TEXCOORD_0", gltf.vec2s(uvs)}}},
        {"indices", gltf.indices(indices)},
    };
    if (material >= 0) primitive["material"] = material;
    return gltf.add("meshes", {{"primitives", {primitive}}});
}

} // namespace Vkm::Test
