#include "io/scene/scene_fingerprint.h"

#include <algorithm>
#include <filesystem>
#include <fstream>

#include "base/fnv1a.h"
#include "io/asset/byte_stream.h"
#include "io/project/roots.h"

namespace Vkm::Engine {

namespace {

// Without '\r', because a checkout on Windows can have CRLF line ends.
uint64_t hashText(std::string bytes, uint64_t seed) {
    bytes.erase(std::remove(bytes.begin(), bytes.end(), '\r'), bytes.end());
    return fnv1a64Bytes(bytes.data(), bytes.size(), seed);
}

std::string bytesOf(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::string bytes;
    if (!in || !readRest(in, bytes)) return {};
    return bytes;
}

} // namespace

uint64_t fingerprintWorld(const std::string& scene, const std::vector<std::string>& prefabs) {
    uint64_t hash = hashText(scene, FNV1A_OFFSET_BASIS);
    for (const std::string& prefab : prefabs) {
        hash = hashText(prefab, hash);
        hash = hashText(bytesOf(Roots::resolveProjectPath(prefab)), hash);
    }
    return hash == 0 ? 1 : hash;  // Zero means "no file".
}

} // namespace Vkm::Engine
