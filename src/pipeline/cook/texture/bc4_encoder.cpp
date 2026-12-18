#include "cook/texture/bc4_encoder.h"

#include <algorithm>
#include <cstdint>
#include <optional>

namespace Vkm::Engine::Cook {

namespace {

constexpr int64_t SCALE = 35;  ///< Values are compared in units of 1/35, in which the steps of both palettes, 1/7 and 1/5, are whole numbers.

// The error is in units of 1/35, squared.
struct Fit {
    int      e0          = 0;
    int      e1          = 0;
    uint8_t  indices[16] = {};
    uint64_t error       = 0;
};

int64_t divideRounded(int64_t numerator, int64_t denominator) {
    return numerator >= 0
        ? (numerator + denominator / 2) / denominator
        : -((-numerator + denominator / 2) / denominator);
}

// The result is in units of 1/35.
void decodePalette(int e0, int e1, int64_t out[8]) {
    out[0] = e0 * SCALE;
    out[1] = e1 * SCALE;
    if (e0 > e1) {
        for (int k = 2; k < 8; ++k) out[k] = ((8 - k) * e0 + (k - 1) * e1) * (SCALE / 7);
    } else {
        for (int k = 2; k < 6; ++k) out[k] = ((6 - k) * e0 + (k - 1) * e1) * (SCALE / 5);
        out[6] = 0;
        out[7] = 255 * SCALE;
    }
}

uint64_t assignIndices(const uint8_t values[16], int e0, int e1, uint8_t indices[16]) {
    int64_t palette[8];
    decodePalette(e0, e1, palette);

    uint64_t total = 0;
    for (int i = 0; i < 16; ++i) {
        const int64_t value = values[i] * SCALE;
        uint8_t best = 0;
        uint64_t bestError = UINT64_MAX;
        for (uint8_t k = 0; k < 8; ++k) {
            const int64_t difference = palette[k] - value;
            const uint64_t error     = static_cast<uint64_t>(difference * difference);
            if (error < bestError) {
                bestError = error;
                best      = k;
            }
        }
        indices[i] = best;
        total += bestError;
    }
    return total;
}

struct Endpoints {
    int e0 = 0;
    int e1 = 0;
};

std::optional<Endpoints> fitEndpoints(const uint8_t values[16], const uint8_t indices[16], int64_t steps) {
    int64_t aa = 0;
    int64_t ab = 0;
    int64_t bb = 0;
    int64_t av = 0;
    int64_t bv = 0;
    for (int i = 0; i < 16; ++i) {
        const int64_t index = indices[i];
        int64_t t = 0;
        if      (index == 0)     t = 0;
        else if (index == 1)     t = steps;
        else if (index <= steps) t = index - 1;
        else                     continue;

        const int64_t w0 = steps - t;
        aa += w0 * w0;
        ab += w0 * t;
        bb += t * t;
        av += w0 * values[i];
        bv += t * values[i];
    }

    const int64_t determinant = aa * bb - ab * ab;
    if (determinant == 0) return std::nullopt;
    const int64_t fit0 = divideRounded(steps * (bb * av - ab * bv), determinant);
    const int64_t fit1 = divideRounded(steps * (aa * bv - ab * av), determinant);
    return Endpoints{
        static_cast<int>(std::clamp<int64_t>(fit0, 0, 255)),
        static_cast<int>(std::clamp<int64_t>(fit1, 0, 255))
    };
}

Fit refine(const uint8_t values[16], int e0, int e1, bool eight) {
    Fit best;
    best.e0    = e0;
    best.e1    = e1;
    best.error = assignIndices(values, e0, e1, best.indices);

    // Each round lowers the error, so the rounds end.
    while (best.error > 0) {
        const std::optional<Endpoints> fitted = fitEndpoints(values, best.indices, eight ? 7 : 5);
        if (!fitted) break;
        Fit next;
        next.e0 = fitted->e0;
        next.e1 = fitted->e1;
        if (eight ? next.e0 < next.e1 : next.e0 > next.e1) std::swap(next.e0, next.e1);
        // With equal endpoints, the block would use the other palette.
        if (eight && next.e0 == next.e1) break;
        next.error = assignIndices(values, next.e0, next.e1, next.indices);
        if (next.error >= best.error) break;
        best = next;
    }
    return best;
}

void pack(const Fit& fit, uint8_t block[8]) {
    block[0] = static_cast<uint8_t>(fit.e0);
    block[1] = static_cast<uint8_t>(fit.e1);
    uint64_t bits = 0;
    for (int i = 0; i < 16; ++i) bits |= static_cast<uint64_t>(fit.indices[i]) << (3 * i);
    for (int b = 0; b < 6; ++b) block[2 + b] = static_cast<uint8_t>(bits >> (8 * b));
}

} // namespace

void encodeBC4Block(const uint8_t values[16], uint8_t block[8]) {
    const auto [low, high] = std::minmax_element(values, values + 16);

    // When all values are equal, both palettes give them exactly.
    Fit eight = refine(values, *high, *low, *high != *low);

    // The palette of six values already has 0 and 255, so its endpoints only need to cover the values between them.
    int innerLow  = 255;
    int innerHigh = 0;
    for (int i = 0; i < 16; ++i) {
        if (values[i] == 0 || values[i] == 255) continue;
        innerLow  = std::min<int>(innerLow, values[i]);
        innerHigh = std::max<int>(innerHigh, values[i]);
    }
    if (innerLow > innerHigh) innerLow = innerHigh = 0;
    const Fit six = refine(values, innerLow, innerHigh, false);

    pack(six.error < eight.error ? six : eight, block);
}

void encodeBC5Block(const uint8_t texels[32], uint8_t block[16]) {
    uint8_t red[16];
    uint8_t green[16];
    for (int i = 0; i < 16; ++i) {
        red[i]   = texels[i * 2 + 0];
        green[i] = texels[i * 2 + 1];
    }
    encodeBC4Block(red, block);
    encodeBC4Block(green, block + 8);
}

} // namespace Vkm::Engine::Cook
