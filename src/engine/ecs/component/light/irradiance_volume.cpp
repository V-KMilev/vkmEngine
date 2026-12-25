#include "ecs/component/light/irradiance_volume.h"

#include <limits>

#include "ecs/scene.h"
#include "ecs/component/scene/transform.h"

namespace Vkm::Engine {

glm::vec3 IrradianceVolume::unclampedResolution(const IrradianceVolume& volume) {
    // A quotient that is whole as typed can come out above it, as the box, the spacing and the quotient are each rounded by up to half an epsilon.
    constexpr float UNROUNDED = 1.0f - 1.5f * std::numeric_limits<float>::epsilon();
    // A file may hold a box and a spacing of 0, whose quotient is no number: max() then gives its first argument.
    return glm::max(glm::vec3(1.0f), glm::ceil(UNROUNDED * (2.0f * volume.halfExtents / volume.spacing)));
}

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
