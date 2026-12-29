// What a capture's box reads of the sun's view: which casters shade it, and the margin its map keeps (ShadedRegion).

#include <glm/glm.hpp>

#include "base/math/aabb.h"
#include "offline/gl_shaded_region.h"

#include "harness/check.h"

using namespace Vkm::Engine;

TEST("a caster shades a region from however far toward the sun over its footprint, and from behind it as far as a capture of it reads") {
    const ShadedRegion shaded = ShadedRegion::of({glm::vec3(-5.0f), glm::vec3(5.0f)}, {0.3f, -1.0f, 0.2f});
    const Math::AABB& over = shaded.receivers;
    const glm::vec3 size = over.max - over.min;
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
