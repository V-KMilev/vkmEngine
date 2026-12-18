#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace Vkm::Engine::Utf8 {

constexpr char32_t REPLACEMENT = 0xFFFD;  ///< Stands for a malformed sequence, and for a codepoint that cannot be encoded.

/**
 * @brief Decode the codepoint that starts at @p at, and move @p at past it. A malformed sequence gives REPLACEMENT and takes one byte.
 *
 * @param text The text. @p at must be inside it.
 * @param at   The byte where the codepoint starts, inside the text. Moved to the byte after it.
 * @return The codepoint.
 */
inline char32_t next(std::string_view text, std::size_t& at) {
    const unsigned char lead = static_cast<unsigned char>(text[at]);
    if (lead < 0x80) {
        ++at;
        return lead;
    }

    std::size_t length = 0;
    char32_t    value  = 0;
    char32_t    least  = 0;   // The smallest codepoint that a sequence of this length may hold.
    if ((lead & 0xE0) == 0xC0) {
        length = 2;
        value  = lead & 0x1F;
        least  = 0x80;
    } else if ((lead & 0xF0) == 0xE0) {
        length = 3;
        value  = lead & 0x0F;
        least  = 0x800;
    } else if ((lead & 0xF8) == 0xF0) {
        length = 4;
        value  = lead & 0x07;
        least  = 0x10000;
    } else {
        ++at;
        return REPLACEMENT;
    }

    if (at + length > text.size()) {
        ++at;
        return REPLACEMENT;
    }
    for (std::size_t i = 1; i < length; ++i) {
        const unsigned char byte = static_cast<unsigned char>(text[at + i]);
        if ((byte & 0xC0) != 0x80) {
            ++at;
            return REPLACEMENT;
        }
        value = (value << 6) | (byte & 0x3F);
    }
    if (value < least || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF)) {
        ++at;
        return REPLACEMENT;
    }
    at += length;
    return value;
}

/**
 * @brief Append a codepoint as UTF-8.
 *
 * @param text      The string to add to.
 * @param codepoint A surrogate, or a value past U+10FFFF, becomes REPLACEMENT.
 */
inline void append(std::string& text, char32_t codepoint) {
    if (codepoint > 0x10FFFF || (codepoint >= 0xD800 && codepoint <= 0xDFFF)) codepoint = REPLACEMENT;

    if (codepoint < 0x80) {
        text.push_back(static_cast<char>(codepoint));
    } else if (codepoint < 0x800) {
        text.push_back(static_cast<char>(0xC0 | (codepoint >> 6)));
        text.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    } else if (codepoint < 0x10000) {
        text.push_back(static_cast<char>(0xE0 | (codepoint >> 12)));
        text.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
        text.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    } else {
        text.push_back(static_cast<char>(0xF0 | (codepoint >> 18)));
        text.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F)));
        text.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
        text.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    }
}

/**
 * @brief Where the codepoint starts that ends just before @p at.
 *
 * @param text The text.
 * @param at   The byte after the codepoint.
 * @return The codepoint's first byte, or 0 when @p at is 0.
 */
inline std::size_t previous(std::string_view text, std::size_t at) {
    if (at == 0) return 0;
    if (at > text.size()) at = text.size();
    // A codepoint has at most three continuation bytes.
    std::size_t start = at - 1;
    for (int step = 0; step < 3 && start > 0; ++step) {
        if ((static_cast<unsigned char>(text[start]) & 0xC0) != 0x80) break;
        --start;
    }
    std::size_t end = start;
    next(text, end);
    return end == at ? start : at - 1;
}

/**
 * @brief How much of the start of a text fits into some bytes without cutting a character in two.
 *
 * @param text  UTF-8. A malformed byte counts as one character.
 * @param bytes The most bytes to keep.
 * @return The length to keep, in bytes.
 */
inline std::size_t fittingPrefix(std::string_view text, std::size_t bytes) {
    std::size_t kept = 0;
    for (std::size_t at = 0; at < text.size(); at = kept) {
        std::size_t after = at;
        next(text, after);
        if (after > bytes) break;
        kept = after;
    }
    return kept;
}

/**
 * @brief Put REPLACEMENT in place of each malformed byte, so that the text can be shown and written to JSON.
 *
 * @param text Any bytes.
 * @return Valid UTF-8.
 */
inline std::string mended(std::string_view text) {
    std::string whole;
    for (std::size_t at = 0; at < text.size();) append(whole, next(text, at));
    return whole;
}

/// Whether @p text is valid UTF-8, as JSON needs.
inline bool isValid(std::string_view text) {
    return mended(text) == text;
}

} // namespace Vkm::Engine::Utf8
