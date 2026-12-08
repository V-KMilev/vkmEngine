// What a capture's box reads of the sun's view: which casters shade it, and the margin its map keeps (ShadedRegion).

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <glm/glm.hpp>

#include "base/math/aabb.h"
#include "ecs/component/light/light.h"
#include "offline/gl_shaded_region.h"

#include "harness/check.h"

using namespace Vkm::Engine;

TEST("a caster shades a region from however far toward the sun over its footprint, and from behind it as far as a capture of it reads") {
    const ShadedRegion shaded = ShadedRegion::of({glm::vec3(-5.0f), glm::vec3(5.0f)}, {0.3f, -1.0f, 0.2f});
    const Math::AABB& over    = shaded.receivers;
    const glm::vec3 size      = over.max - over.min;
    // A caster of the receivers' size, offset by @p by times that size.
    const auto shades = [&](const glm::vec3& by) {
        return shaded.isShadedBy({over.min + by * size, over.max + by * size});
    };
    for (const float side : {-1.0f, 1.0f}) {
        CHECK(shades({0.9f * side, 0.0f, 0.0f}));
        CHECK(!shades({1.1f * side, 0.0f, 0.0f}));
        CHECK(shades({0.0f, 0.9f * side, 0.0f}));
        CHECK(!shades({0.0f, 1.1f * side, 0.0f}));
    }
    CHECK(shades({0.0f, 0.0f, 100.0f}));
    CHECK(shades({0.0f, 0.0f, -0.9f}));
    CHECK(!shades({0.0f, 0.0f, -1.1f}));
}

TEST("the captures' sun map keeps the same few texels past its box whatever the box's size") {
    for (const float half : {0.05f, 8.0f, 500.0f}) {
        const ShadedRegion shaded = ShadedRegion::of({glm::vec3(-half), glm::vec3(half)}, {0.3f, -1.0f, 0.2f});
        const glm::vec3 across    = shaded.receivers.max - shaded.receivers.min;
        const float texels        = shaded.margin / std::max(across.x, across.y) * static_cast<float>(ShadedRegion::MAP_SIDE);
        std::printf("  a box of %.1f m: %.2f texels\n", 2.0f * half, texels);
        // Two for a 3x3 filter, and the normal offset.
        CHECK(std::abs(texels - (2.0f + Light::SHADOW_NORMAL_BIAS)) < 0.01f);
    }
}
