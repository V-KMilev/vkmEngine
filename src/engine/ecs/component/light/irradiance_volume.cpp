#include "ecs/component/light/irradiance_volume.h"

#include <limits>

#include "ecs/scene.h"
#include "ecs/component/scene/transform.h"

namespace Vkm::Engine {

glm::uvec3 IrradianceVolume::clampedResolution(const IrradianceVolume& volume) {
    static_assert(MAX_RESOLUTION * MAX_RESOLUTION <= MAX_PROBES, "an axis that is scaled down keeps a probe");
    glm::uvec3 grid(glm::min(unclampedResolution(volume), glm::vec3(MAX_RESOLUTION)));
    const uint64_t probes = uint64_t{grid.x} * grid.y * grid.z;
    // Each axis is scaled by the cube root of MAX_PROBES / probes, rounded down. In whole numbers, as std::cbrt() falls a hair short of some whole roots, and a cube of probes then loses one along each axis.
    const auto cubed = [](uint64_t n) { return n * n * n; };
    for (int axis = 0; axis < 3; ++axis) {
        const uint64_t most = cubed(grid[axis]) * MAX_PROBES;
        while (cubed(grid[axis]) * probes > most) --grid[axis];
    }
    return grid;
}

EntityId findIrradianceVolume(const Scene& scene) {
    return findLowestSlot<IrradianceVolume, Transform>(
        scene,
        [](EntityId, const IrradianceVolume&, const Transform&) { return true; }
    );
}

} // namespace Vkm::Engine
