// What a light is made with, and how many probes a volume gets.

#include "ecs/component/light/irradiance_volume.h"
#include "ecs/component/light/light.h"
#include "ecs/settings/sky_settings.h"

#include "harness/check.h"

using namespace Vkm::Engine;

namespace {

glm::uvec3 gridOf(const glm::vec3& box, float spacing) {
    IrradianceVolume volume;
    volume.halfExtents = 0.5f * box;
    volume.spacing     = spacing;
    return IrradianceVolume::clampedResolution(volume);
}

} // namespace

TEST("a light made for one type shines as each of the others too, and a new lamp lights the floor 2 m below it as the default sun does") {
    for (int made = 0; made < static_cast<int>(LightType::Count); ++made) {
        const Light light = generateLight(static_cast<LightType>(made));
        CHECK(light.intensity > 0.0f);
        CHECK(light.radius > 0.0f);
        CHECK(light.outerConeAngle > light.innerConeAngle);
    }
    for (const LightType lamp : {LightType::Point, LightType::Spot}) {
        CHECK_NEAR(generateLight(lamp).intensity / (2.0f * 2.0f), SkySettings{}.lightIntensity, 1e-5f);
    }
}

TEST("a volume has the fewest probes that stand no farther apart than its spacing, and past the most they thin out alike") {
    CHECK(gridOf({20.0f, 10.0f, 20.0f}, 2.5f) == glm::uvec3(8, 4, 8));
    CHECK(gridOf({40.0f, 10.0f, 20.0f}, 2.5f) == glm::uvec3(16, 4, 8));
    CHECK(gridOf({20.5f, 10.0f, 2.0f}, 2.5f) == glm::uvec3(9, 4, 1));
    // Whole numbers of spacings, whose quotient a float rounds to above them.
    CHECK(gridOf({0.33f, 0.11f, 0.11f}, 0.11f) == glm::uvec3(3, 1, 1));
    CHECK(gridOf({130.21f, 4.49f, 4.49f}, 4.49f) == glm::uvec3(29, 1, 1));

    CHECK(gridOf({64.0f, 64.0f, 1.0f}, 1.0f) == glm::uvec3(64, 64, 1));
    CHECK(gridOf({64.0f, 64.0f, 2.0f}, 1.0f) == glm::uvec3(50, 50, 1));
    CHECK(gridOf(glm::vec3(1000.0f), 1.0f) == glm::uvec3(16, 16, 16));

    // A file may hold any box and spacing.
    for (const float spacing : {0.0f, -1.0f, 1e-30f, 1e30f}) {
        for (const float size : {0.0f, -1.0f, 1e-30f, 1e30f}) {
            const glm::uvec3 grid = gridOf({size, 10.0f, size}, spacing);
            CHECK(glm::min(grid.x, glm::min(grid.y, grid.z)) >= 1u);
            CHECK(grid.x * grid.y * grid.z <= IrradianceVolume::MAX_PROBES);
        }
    }
}
