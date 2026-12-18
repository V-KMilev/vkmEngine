// The GPU copies follow the asset graph: an asset removed lets go of its copy, and what the graph keeps keeps its copy.

#include <cstdint>

#include <glm/glm.hpp>

#include "resource/asset/material_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"

#include "harness/check.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("a texture the graph lets go of lets go of its GPU copy, and the one it keeps keeps its copy") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    const auto white = [](uint32_t, uint32_t) { return glm::vec4(1.0f); };
    const TextureHandle kept = texture(r, "test:kept", 4, TextureUsage::Color, white);
    const TextureHandle gone = texture(r, "test:gone", 4, TextureUsage::Color, white);
    MaterialAsset look;
    look.albedoTexture = kept;
    addFloor(scene, shapes, r.add(std::move(look), "test:look"));
    addEye(scene, {0.0f, 2.0f, 6.0f}, {0.0f, 0.0f, 0.0f});

    // Both go up once the world is ready: the one the floor draws, and the one only the graph holds, ahead of need.
    const uint64_t keptVersion = r.get(kept).version();
    const uint64_t goneVersion = r.get(gone).version();
    bool heldBoth  = false;
    bool keptAfter = false;
    bool goneAfter = true;
    screen.play(4, [&](int frame) {
        if (frame == 1) {
            heldBoth = screen.backend().isUploaded(kept, keptVersion)
                && screen.backend().isUploaded(gone, goneVersion);
            r.remove(gone);
        }
        if (frame == 4) {
            keptAfter = screen.backend().isUploaded(kept, keptVersion);
            goneAfter = screen.backend().isUploaded(gone, goneVersion);
        }
    });
    CHECK(heldBoth);
    CHECK(keptAfter);
    CHECK(!goneAfter);
}
