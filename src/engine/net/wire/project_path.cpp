#include "net/wire/project_path.h"

#include <algorithm>
#include <cctype>
#include <cstdint>

#include "io/scene/scene_file.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t PATH_BITS = 8;  ///< For a project path's length.

static_assert(NET_PROJECT_PATH_MAX < (1u << PATH_BITS), "a path has to be able to say how long it is");

// On Windows a device name opens the device in any directory and with any extension, and spaces before the extension do not count: "prefabs/con .json" opens the console.
bool isDeviceName(std::string_view component) {
    std::string_view stem = component.substr(0, component.find('.'));
    while (!stem.empty() && stem.back() == ' ') stem.remove_suffix(1);
    if (stem.size() < 3 || stem.size() > 5) return false;

    std::string lower(stem);
    for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (lower == "con" || lower == "prn" || lower == "aux" || lower == "nul") return true;
    if (lower.compare(0, 3, "com") != 0 && lower.compare(0, 3, "lpt") != 0) return false;

    // After "com" or "lpt" comes a digit, or a superscript one, two or three in UTF-8, which Windows reserves as well.
    const std::string_view port = std::string_view(lower).substr(3);
    if (port.size() == 1) return port[0] >= '0' && port[0] <= '9';
    return port == "\xC2\xB9" || port == "\xC2\xB2" || port == "\xC2\xB3";
}

} // namespace

bool isProjectJsonPath(std::string_view path) {
    if (path.empty() || path.size() > NET_PROJECT_PATH_MAX) return false;
    const std::string_view extension(SCENE_EXTENSION);
    if (path.size() <= extension.size() || path.substr(path.size() - extension.size()) != extension) {
        return false;
    }
    // These refuse the root, a drive, a network share and a file stream.
    if (path.front() == '/') return false;
    for (const char c : path) {
        const auto byte = static_cast<unsigned char>(c);
        if (c == '\\' || c == ':' || byte < 0x20 || byte == 0x7F) return false;
    }
    size_t begin = 0;
    while (begin <= path.size()) {
        const size_t end = std::min(path.find('/', begin), path.size());
        const std::string_view component = path.substr(begin, end - begin);
        if (component == ".." || isDeviceName(component)) return false;
        begin = end + 1;
    }
    return true;
}

void writeProjectPath(std::string_view path, Network::BitWriter& out) {
    const std::string_view said = isProjectJsonPath(path) ? path : std::string_view{};
    out.writeBits(static_cast<uint32_t>(said.size()), PATH_BITS);
    for (const char c : said) out.writeBits(static_cast<uint8_t>(c), 8);
}

std::string readProjectPath(Network::BitReader& in) {
    std::string path(in.readBits(PATH_BITS), '\0');
    for (char& c : path) c = static_cast<char>(in.readBits(8));
    return path;
}

} // namespace Vkm::Engine
