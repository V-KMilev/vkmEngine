#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace Vkm::Engine {

// 64-bit FNV-1a: the same bytes give the same hash in every run and on every platform.
constexpr uint64_t FNV1A_OFFSET_BASIS = 14695981039346656037ull;
constexpr uint64_t FNV1A_PRIME        = 1099511628211ull;

/**
 * @brief The FNV-1a hash of some bytes.
 *
 * Not an overload of fnv1a64(), where fnv1a64("tag", seed) would take the seed for a size.
 *
 * @param data The bytes to hash.
 * @param size In bytes.
 * @param seed A previous hash to continue, or the offset basis.
 * @return The hash.
 */
inline uint64_t fnv1a64Bytes(const void* data, std::size_t size, uint64_t seed = FNV1A_OFFSET_BASIS) {
    const auto* bytes = static_cast<const unsigned char*>(data);
    uint64_t hash     = seed;
    for (std::size_t i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= FNV1A_PRIME;
    }
    return hash;
}

/**
 * @brief A hash made as FNV-1a is, but from whole 64-bit words, so it differs from fnv1a64Bytes().
 *
 * The shift mixes the high bits down, as a multiplication carries a bit only upward.
 *
 * @param words Words to hash.
 * @param count How many.
 * @param seed  A previous hash to continue, or the offset basis.
 * @return The hash.
 */
inline uint64_t fnv1a64Words(const uint64_t* words, std::size_t count, uint64_t seed = FNV1A_OFFSET_BASIS) {
    uint64_t hash = seed;
    for (std::size_t i = 0; i < count; ++i) {
        hash ^= words[i];
        hash *= FNV1A_PRIME;
        hash ^= hash >> 32;
    }
    return hash;
}

/**
 * @brief The FNV-1a hash of a string.
 *
 * @param s    Hashed without a terminator.
 * @param seed A previous hash to continue, or the offset basis.
 * @return The hash.
 */
inline uint64_t fnv1a64(std::string_view s, uint64_t seed = FNV1A_OFFSET_BASIS) {
    return fnv1a64Bytes(s.data(), s.size(), seed);
}

// 32-bit FNV-1a.
constexpr uint32_t FNV1A32_OFFSET_BASIS = 2166136261u;
constexpr uint32_t FNV1A32_PRIME        = 16777619u;

/**
 * @brief The 32-bit FNV-1a hash of a string.
 *
 * @param s    Hashed without a terminator.
 * @param seed A previous hash to continue, or the offset basis.
 * @return The hash.
 */
inline uint32_t fnv1a32(std::string_view s, uint32_t seed = FNV1A32_OFFSET_BASIS) {
    uint32_t hash = seed;
    for (const char c : s) {
        hash ^= static_cast<unsigned char>(c);
        hash *= FNV1A32_PRIME;
    }
    return hash;
}

} // namespace Vkm::Engine
