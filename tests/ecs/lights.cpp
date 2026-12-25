// What a light is made with, and how many probes a volume gets.

#include "ecs/component/light/irradiance_volume.h"
#include "ecs/component/light/light.h"
#include "ecs/settings/sky_settings.h"

#include "harness/check.h"

using namespace Vkm::Engine;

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

TEST("a volume asked for more probes than the most is scaled down alike along every axis, and one within the most is as asked") {
    CHECK(gridOf({64.0f, 64.0f, 1.0f}, 1.0f) == glm::uvec3(64, 64, 1));
    CHECK(gridOf({64.0f, 64.0f, 2.0f}, 1.0f) == glm::uvec3(50, 50, 1));
    CHECK(gridOf(glm::vec3(1000.0f), 1.0f) == glm::uvec3(16, 16, 16));
}

TEST("a volume of any box and spacing that a file holds has a probe along each axis, and no more than the most") {
    for (const float spacing : {0.0f, -1.0f, 1e-30f, 1e30f}) {
        for (const float size : {0.0f, -1.0f, 1e-30f, 1e30f}) {
            const glm::uvec3 grid = gridOf({size, 10.0f, size}, spacing);
            CHECK(glm::min(grid.x, glm::min(grid.y, grid.z)) >= 1u);
            CHECK(grid.x * grid.y * grid.z <= IrradianceVolume::MAX_PROBES);
        }
    }
}
