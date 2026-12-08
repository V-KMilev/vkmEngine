#pragma once

// Compiled in front of xatlas.cpp (src/pipeline/CMakeLists.txt). Inside xatlas::internal, the calls to acosf, sinf, cosf, atan2f and qsort then find these functions before those of the C library, so that an unwrap is the same on every platform.

#include <cstddef>
#include <utility>

#include "portable_math.h"

namespace xatlas::internal {

inline float acosf(float x) { return static_cast<float>(Vkm::Engine::PortableMath::acos(x)); }
inline float sinf(float x) { return static_cast<float>(Vkm::Engine::PortableMath::sin(x)); }
inline float cosf(float x) { return static_cast<float>(Vkm::Engine::PortableMath::cos(x)); }
inline float atan2f(float y, float x) { return static_cast<float>(Vkm::Engine::PortableMath::atan2(y, x)); }

/**
 * @brief qsort, written as an insertion sort.
 *
 * xatlas passes a compare function that returns 1 or 0, but never a negative number. With such a function, the C libraries do not agree on the order.
 */
inline void qsort(void* base, size_t count, size_t size, int (*compare)(const void*, const void*)) {
    auto* bytes = static_cast<unsigned char*>(base);
    for (size_t i = 1; i < count; ++i) {
        for (size_t j = i; j > 0 && compare(bytes + (j - 1) * size, bytes + j * size) > 0; --j) {
            for (size_t b = 0; b < size; ++b) std::swap(bytes[(j - 1) * size + b], bytes[j * size + b]);
        }
    }
}

} // namespace xatlas::internal
