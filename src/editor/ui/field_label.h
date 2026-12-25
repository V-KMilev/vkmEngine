#pragma once

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

namespace Vkm::Engine {

/**
 * @brief Turn a reflected name into words: "degreesPerSecond" becomes "Degrees Per Second", and "fovY" becomes "FOV Y".
 *
 * @param name A field's or an enum value's, as VKM_F and VKM_ENUM_NAMES record them.
 * @return The words, space-separated.
 */
inline std::string fieldLabel(std::string_view name) {
    // A word as the loop below spells it, and as the label shows it.
    constexpr std::string_view WORDS[][2] = {
        {"Fov", "FOV"},   {"Lod", "LOD"},     {"Uv", "UV"},   {"Hdr", "HDR"},   {"Gi", "GI"},
        {"Ui", "UI"},     {"Id", "ID"},       {"Ao", "AO"},   {"Ior", "IOR"},   {"Fps", "FPS"},
        {"Gtao", "GTAO"}, {"Ssr", "SSR"},     {"Msaa", "MSAA"}, {"Lut", "LUT"}, {"Vsync", "VSync"},
        {"Cpu", "CPU"},   {"Gpu", "GPU"},     {"Low1", "1% Low"}, {"Low01", "0.1% Low"},
        {"Valign", "Vertical Align"},
    };
    // An enum's name can be the shown word already, which the loop would split.
    for (const auto& [spelled, spoken] : WORDS) {
        if (name == spoken) return std::string(name);
    }

    const auto isUpper = [](char c) { return std::isupper(static_cast<unsigned char>(c)) != 0; };
    const auto isLower = [](char c) { return std::islower(static_cast<unsigned char>(c)) != 0; };
    const auto isDigit = [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; };

    std::string label;
    label.reserve(name.size() + 4);
    bool wordStart = true;
    for (std::size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        if (c == '_') {
            wordStart = true;
            continue;
        }
        if (i > 0 && isUpper(c)) {
            const char before = name[i - 1];
            const bool afterWord   = isLower(before) || isDigit(before);
            const bool endsAcronym = isUpper(before) && i + 1 < name.size() && isLower(name[i + 1]);
            if (afterWord || endsAcronym) wordStart = true;
        }
        if (wordStart && !label.empty()) label += ' ';
        label += wordStart ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
        wordStart = false;
    }

    std::string said;
    said.reserve(label.size() + 8);
    std::size_t start = 0;
    while (start < label.size()) {
        const std::size_t end = std::min(label.find(' ', start), label.size());
        std::string_view  word(label.data() + start, end - start);
        for (const auto& [spelled, spoken] : WORDS) {
            if (word == spelled) word = spoken;
        }
        if (!said.empty()) said += ' ';
        said += word;
        start = end + 1;
    }
    return said;
}

/**
 * @brief Whether a vector field is edited as a color.
 *
 * Only its name can say so.
 *
 * @param name The field's name, as VKM_F records it.
 * @return True when the name ends in "color", in any case.
 */
inline bool namesAColor(std::string_view name) {
    constexpr std::string_view COLOR = "color";
    if (name.size() < COLOR.size()) return false;
    const std::string_view tail = name.substr(name.size() - COLOR.size());
    for (std::size_t i = 0; i < COLOR.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(tail[i])) != COLOR[i]) return false;
    }
    return true;
}

} // namespace Vkm::Engine
