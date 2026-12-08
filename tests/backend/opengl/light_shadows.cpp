// What each Light::shadows mode, None, Live and Baked, has the renderer draw.

#include <cstdint>
#include <vector>

#include "storage/light/gl_lightmaps.h"
#include "system/render/data/light_data.h"

#include "harness/check.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

LightData lightOf(LightType type, LightShadows shadows, uint32_t slot) {
    LightData light;
    light.type       = type;
    light.shadows    = shadows;
    light.entitySlot = slot;
    return light;
}

} // namespace

TEST("a baked light's shadows on fixed meshes go into the lightmaps, a channel each by slot, and a live or shadowless one's do not") {
    const std::vector<LightData> lights = {
        lightOf(LightType::Point, LightShadows::Live, 1),
        lightOf(LightType::Spot, LightShadows::Baked, 9),
        lightOf(LightType::Point, LightShadows::None, 2),
        lightOf(LightType::Directional, LightShadows::Baked, 4),
        lightOf(LightType::Directional, LightShadows::Live, 0),
    };
    std::vector<uint32_t> baked;
    GLLightmaps::bakedLights(lights, baked);
    CHECK(baked == std::vector<uint32_t>({3, 1}));
}

TEST("the sun a shadow is drawn for casts live or baked, and a shadowless one is passed over for the next") {
    std::vector<LightData> lights = {
        lightOf(LightType::Directional, LightShadows::None, 0),
        lightOf(LightType::Directional, LightShadows::Baked, 5),
        lightOf(LightType::Point, LightShadows::Live, 1),
    };
    CHECK(lowestSlotDirectionalCaster(lights) == &lights[1]);
    lights[1].shadows = LightShadows::None;
    CHECK(lowestSlotDirectionalCaster(lights) == nullptr);
}
