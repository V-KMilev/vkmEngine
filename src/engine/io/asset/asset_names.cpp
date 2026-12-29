#include "io/asset/asset_names.h"

#include <algorithm>
#include <cctype>
#include <string>

#include "base/utf8.h"

namespace Vkm::Engine {

namespace {

template<typename List>
bool among(const List& list, const std::string& extension) {
    return std::find(list.begin(), list.end(), extension) != list.end();
}

bool isNumbered(const std::string& part, std::string_view word) {
    if (part.size() <= word.size() || part.compare(0, word.size(), word) != 0) return false;
    return std::isdigit(static_cast<unsigned char>(part[word.size()])) != 0;
}

std::optional<AssetType> kindOfPart(const std::string& part) {
    const std::string first = part.substr(0, part.find(':'));
    if (isNumbered(first, "mesh")) return AssetType::Mesh;
    // Only a mesh part can have a level after it.
    if (first != part) return std::nullopt;
    if (isNumbered(part, "mat")) return AssetType::Material;
    if (isNumbered(part, "clip")) return AssetType::AnimationClip;
    if (isNumbered(part, "img")) return AssetType::Texture;
    if (part == "skeleton") return AssetType::Skeleton;
    return std::nullopt;
}

} // namespace

std::string lowercase(std::string text) {
    std::transform(
        text.begin(),
        text.end(),
        text.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); }
    );
    return text;
}

std::string lowercaseExtension(const std::filesystem::path& path) {
    return lowercase(path.extension().string());
}

namespace AssetName {

namespace {

constexpr std::string_view LEVEL_MARK = ":lod";

} // namespace

std::string fileOf(const std::string& name) {
    return name.substr(0, name.find(':'));
}

std::string partOf(const std::string& name) {
    const size_t colon = name.find(':');
    return colon == std::string::npos ? std::string{} : name.substr(colon + 1);
}

std::optional<AssetType> kindOf(const std::string& name) {
    if (!Utf8::isValid(name)) return std::nullopt;
    const std::string extension = lowercaseExtension(fileOf(name));
    const std::string part      = partOf(name);
    if (among(MODEL_EXTENSIONS, extension)) return part.empty() ? std::nullopt : kindOfPart(part);
    if (!part.empty()) return std::nullopt;
    if (among(IMAGE_EXTENSIONS, extension)) return AssetType::Texture;
    if (among(AUDIO_EXTENSIONS, extension)) return AssetType::AudioClip;
    if (among(FONT_EXTENSIONS, extension)) return AssetType::Font;
    if (extension == MATERIAL_EXTENSION) return AssetType::Material;
    if (extension == TERRAIN_EXTENSION) return AssetType::Terrain;
    return std::nullopt;
}

bool isModel(const std::string& file) {
    return Utf8::isValid(file) && among(MODEL_EXTENSIONS, lowercaseExtension(file));
}

std::string mesh(const std::string& file, int index) {
    return file + ":mesh" + std::to_string(index);
}

std::string level(const std::string& full, uint32_t number) {
    return full + std::string(LEVEL_MARK) + std::to_string(number);
}

std::string_view levelSource(std::string_view name) {
    const size_t mark = name.find(LEVEL_MARK);
    return mark == std::string_view::npos ? std::string_view() : name.substr(0, mark);
}

std::string material(const std::string& file, int index) {
    return file + ":mat" + std::to_string(index);
}

std::string skeleton(const std::string& file) {
    return file + ":skeleton";
}

std::string clip(const std::string& file, int index) {
    return file + ":clip" + std::to_string(index);
}

std::string image(const std::string& file, int index) {
    return file + ":img" + std::to_string(index);
}

std::string settingsOf(const std::string& file) {
    return file + std::string(IMPORT_EXTENSION);
}

} // namespace AssetName

} // namespace Vkm::Engine
